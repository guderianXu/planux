#include "gis_raster.h"
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <cpl_conv.h>
#include <cpl_string.h>
#include <gdal.h>
#include <gdal_utils.h>
#include <ogr_srs_api.h>
#include <algorithm>
#include <cmath>
#include <mutex>

namespace Picture {
namespace {
using Dataset = std::unique_ptr<void, decltype(&GDALClose)>;
constexpr int maxEdge = 3072;
constexpr qint64 maxBlock = 64LL << 20;

Dataset openTiff(const QString &path) {
    static std::once_flag init;
    std::call_once(init, [] {
        GDALAllRegister();
        GDALSetCacheMax64(96LL << 20);
    });
    const char *drivers[] = {"GTiff", nullptr};
    const char *options[] = {"NUM_THREADS=2", nullptr};
    if (!QDir::isAbsolutePath(path) || !QFileInfo(path).isFile() || path.startsWith("/vsi"))
        return Dataset(nullptr, GDALClose);
    return Dataset(GDALOpenEx(QFile::encodeName(path), GDAL_OF_RASTER | GDAL_OF_READONLY,
                              drivers, options, nullptr), GDALClose);
}

QString sourceId(const QString &path) {
    const QFileInfo info(path);
    return QString("%1:%2:%3").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch()).arg(path);
}

QString cacheFile(const QString &path) {
    const auto hash = QCryptographicHash::hash(sourceId(path).toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + "/raster-v1/" + QString::fromLatin1(hash) + ".tif";
}

struct Phase {
    Meter *meter;
    double start;
    double span;
};

int CPL_STDCALL update(double ratio, const char *, void *opaque) {
    auto &phase = *static_cast<Phase *>(opaque);
    phase.meter->percent = qBound(0, int(phase.start + phase.span * ratio), 100);
    return !phase.meter->stop;
}

QSize dimensions(GDALRasterBandH band) {
    return {GDALGetRasterBandXSize(band), GDALGetRasterBandYSize(band)};
}

QSize block(GDALRasterBandH band) {
    int width = 0, height = 0;
    GDALGetBlockSize(band, &width, &height);
    return {width, height};
}

qint64 area(QSize size) {
    return qint64(size.width()) * size.height();
}

int bytesPerPixel(GDALDatasetH ds) {
    int total = 0;
    for (int index = 1; index <= GDALGetRasterCount(ds); ++index)
        total += GDALGetDataTypeSizeBytes(GDALGetRasterDataType(GDALGetRasterBand(ds, index)));
    return qMax(1, total);
}

qint64 estimatedCache(QSize original, int pixelBytes) {
    const double bytes = qMax(1, original.width() / 4) * double(qMax(1, original.height() / 4)) * pixelBytes * 1.5;
    return qint64(qMin(bytes, 9.0e18));
}

QString pairText(double first, double second) {
    return QString::number(first, 'g', 12) + " × " + QString::number(second, 'g', 12);
}

void describe(Frame &frame, GDALDatasetH ds, const QString &path) {
    auto first = GDALGetRasterBand(ds, 1);
    const auto file = QFileInfo(path);
    const auto layout = block(first);
    frame.size = dimensions(first);
    frame.raster.bands = GDALGetRasterCount(ds);
    frame.info = {{"文件", file.fileName()}, {"位置", path}, {"大小", QLocale().formattedDataSize(file.size())},
                  {"格式", "TIFF / GDAL"}, {"可分区", true}, {"波段数", frame.raster.bands},
                  {"分辨率", pairText(frame.size.width(), frame.size.height())},
                  {"块大小", pairText(layout.width(), layout.height())},
                  {"源概览层数", QString::number(GDALGetOverviewCount(first))},
                  {"修改", file.lastModified().toString("yyyy-MM-dd hh:mm:ss")}};
    const auto spatial = GDALGetSpatialRef(ds);
    QFile header(path);
    if (header.open(QIODevice::ReadOnly)) {
        const auto signature = header.read(4).toHex();
        const bool big = signature == "49492b00" || signature == "4d4d002b";
        QString format = big ? "BigTIFF" : "TIFF";
        if (spatial) format += " · GeoTIFF";
        if (const auto *kind = GDALGetMetadataItem(ds, "LAYOUT", "IMAGE_STRUCTURE"))
            format += " · " + QString::fromUtf8(kind);
        frame.info["格式"] = format;
    }
    if (const auto *compression = GDALGetMetadataItem(ds, "COMPRESSION", "IMAGE_STRUCTURE"))
        frame.info["压缩"] = QString::fromUtf8(compression);
    frame.info["金字塔空间估算"] = QLocale().formattedDataSize(estimatedCache(frame.size, bytesPerPixel(ds)));
    if (spatial) {
        const auto authority = OSRGetAuthorityName(spatial, nullptr);
        const auto code = OSRGetAuthorityCode(spatial, nullptr);
        QString name = QString::fromUtf8(OSRGetName(spatial));
        if (authority && code)
            name.prepend(QString::fromUtf8(authority) + ":" + QString::fromUtf8(code) + " · ");
        frame.info["坐标系"] = name;
    }
    double affine[6];
    if (GDALGetGeoTransform(ds, affine) == CE_None) {
        for (const auto value : affine) frame.raster.transform << value;
        frame.info["像元大小（源坐标单位）"] = pairText(std::hypot(affine[1], affine[4]), std::hypot(affine[2], affine[5]));
        frame.info["左上角 X / Y"] = QString::number(affine[0], 'g', 14) + " / " + QString::number(affine[3], 'g', 14);
    }
}

QList<int> channels(GDALDatasetH ds, int selected) {
    if (selected) return {selected};
    QMap<int, int> colors;
    for (int index = 1; index <= GDALGetRasterCount(ds); ++index)
        colors.insert(GDALGetRasterColorInterpretation(GDALGetRasterBand(ds, index)), index);
    if (colors.contains(GCI_RedBand) && colors.contains(GCI_GreenBand) && colors.contains(GCI_BlueBand))
        return {colors[GCI_RedBand], colors[GCI_GreenBand], colors[GCI_BlueBand]};
    if (colors.contains(GCI_GrayIndex) || colors.contains(GCI_PaletteIndex) || GDALGetRasterCount(ds) < 3)
        return {1};
    return {1, 2, 3};
}

struct View {
    GDALDatasetH ds;
    int level;
    QSize size;
    GDALRasterBandH band(int index) const {
        const auto base = GDALGetRasterBand(ds, index);
        return level < 0 ? base : GDALGetOverview(base, level);
    }
};

void chooseLevel(View &view, GDALDatasetH ds, const QList<int> &indices, QSize minimum) {
    const auto first = GDALGetRasterBand(ds, indices.first());
    for (int level = -1; level < GDALGetOverviewCount(first); ++level) {
        const auto test = level < 0 ? first : GDALGetOverview(first, level);
        if (!test) continue;
        const QSize size = dimensions(test);
        if (size.width() < minimum.width() || size.height() < minimum.height() || area(size) >= area(view.size))
            continue;
        View candidate{ds, level, size};
        const bool aligned = std::all_of(indices.cbegin(), indices.cend(), [&](int index) {
            auto band = candidate.band(index);
            return band && dimensions(band) == size;
        });
        if (aligned) view = candidate;
    }
}

QRect mapRect(QRect region, QSize original, QSize level) {
    auto scale = [](int coord, int from, int to, bool end) {
        return int((qint64(coord) * to + (end ? from - 1 : 0)) / from);
    };
    return QRect(QPoint(scale(region.left(), original.width(), level.width(), false),
                        scale(region.top(), original.height(), level.height(), false)),
                 QPoint(scale(region.right() + 1, original.width(), level.width(), true) - 1,
                        scale(region.bottom() + 1, original.height(), level.height(), true) - 1));
}

QSize sampleGrid(QSize target, QRect source, QSize layout, int limit) {
    const int across = source.right() / layout.width() - source.left() / layout.width() + 1;
    const int down = source.bottom() / layout.height() - source.top() / layout.height() + 1;
    if (qint64(across) * down <= limit) return target;
    if (across == 1) return QSize(qMin(target.width(), 512), qMin(target.height(), limit));
    if (down == 1) return QSize(qMin(target.width(), limit), qMin(target.height(), 512));
    const int cols = qBound(1, int(std::sqrt(double(limit) * source.width() / source.height())), limit);
    return {qMin(target.width(), cols), qMin(target.height(), qMax(1, limit / cols))};
}

bool sample(GDALRasterBandH band, QRect source, QSize output, bool sparse, float *values, Phase phase) {
    if (!band || phase.meter->stop) return false;
    if (!sparse) {
        GDALRasterIOExtraArg args;
        INIT_RASTERIO_EXTRA_ARG(args);
        args.pfnProgress = update;
        args.pProgressData = &phase;
        return GDALRasterIOEx(band, GF_Read, source.x(), source.y(), source.width(), source.height(),
                              values, output.width(), output.height(), GDT_Float32, 0, 0, &args) == CE_None;
    }
    const auto layout = block(band);
    const bool oneStrip = layout.width() == GDALGetRasterBandXSize(band);
    for (int row = 0; row < output.height(); ++row) {
        const int line = source.y() + int((row + .5) * source.height() / output.height());
        float *dest = values + row * output.width();
        if (!update(double(row) / output.height(), nullptr, &phase)) return false;
        if (oneStrip) {
            if (GDALRasterIO(band, GF_Read, source.x(), line, source.width(), 1, dest, output.width(),
                             1, GDT_Float32, 0, 0) != CE_None) return false;
            continue;
        }
        for (int col = 0; col < output.width(); ++col) {
            const int column = source.x() + int((col + .5) * source.width() / output.width());
            if (phase.meter->stop || GDALRasterIO(band, GF_Read, column, line, 1, 1, dest + col, 1, 1,
                                                   GDT_Float32, 0, 0) != CE_None) return false;
        }
    }
    return true;
}

QPair<double, double> stretch(const QVector<float> &values, GDALDataType type, bool nodata, float invalid) {
    if (type == GDT_Byte) return {0, 255};
    QVector<float> samples;
    for (qsizetype index = 0; index < values.size(); index += qMax<qsizetype>(1, values.size() / 65536)) {
        const float value = values[index];
        if (std::isfinite(value) && (!nodata || value != invalid)) samples.append(value);
    }
    if (!samples.isEmpty()) {
        std::sort(samples.begin(), samples.end());
        const auto tail = samples.size() / 50;
        const double low = samples.at(tail), high = samples.at(samples.size() - 1 - tail);
        if (high > low) return {low, high};
        if (samples.last() > samples.first()) return {samples.first(), samples.last()};
        if (type != GDT_UInt16 && type != GDT_Int16) return {low - 1, high + 1};
    }
    return {0., 0.};
}
}

bool isRaster(const QString &path) {
    const auto extension = QFileInfo(path).suffix().toLower();
    return extension == "tif" || extension == "tiff" || extension == "btf";
}

QString rasterKey(const QString &path) {
    return sourceId(path + ".ovr") + sourceId(cacheFile(path));
}
Frame readRaster(const QString &path, int edge, QRect tile, const Progress &progress, RasterStyle style, bool exact) {
    Frame frame;
    auto fail = [&](const QString &reason) {
        frame.error = reason;
        frame.image = {};
        return frame;
    };
    if (progress->stop || edge <= 0) return {};
    CPLConfigOptionSetter noScan("GDAL_DISABLE_READDIR_ON_OPEN", "TRUE", false);
    auto ds = openTiff(path);
    if (!ds || GDALGetRasterCount(ds.get()) < 1) return fail("无法打开 TIFF 影像");
    if (GDALGetRasterCount(ds.get()) > 1024) return fail("波段数量超过预览限制");
    frame.raster = std::move(style);
    describe(frame, ds.get(), path);
    if (frame.raster.selected < 0 || frame.raster.selected > frame.raster.bands) return fail("波段不存在");
    const QRect bounds(QPoint(), frame.size);
    const QRect region = tile.isEmpty() ? bounds : bounds.intersected(tile);
    if (region.isEmpty()) return fail("超出影像范围");
    QSize target = region.size();
    if (exact && edge > maxEdge && qMin(edge, qMax(target.width(), target.height())) > maxEdge)
        return fail("GIS 预览导出最长边为 3072 像素，不支持整图重编码");
    edge = qMin(maxEdge, edge);
    if (target.width() > edge || target.height() > edge)
        target = target.scaled(edge, edge, Qt::KeepAspectRatio).expandedTo({1, 1});
    const auto indices = channels(ds.get(), frame.raster.selected);
    const double reduction = qMax(1., double(qMax(region.width(), region.height())) / edge);
    const QSize minimum(qMax(1, int(frame.size.width() / reduction)), qMax(1, int(frame.size.height() / reduction)));
    View view{ds.get(), -1, frame.size};
    chooseLevel(view, ds.get(), indices, minimum);
    const auto cache = cacheFile(path);
    Dataset local(nullptr, GDALClose);
    if (QFileInfo::exists(cache)) {
        local = openTiff(cache);
        if (local && GDALGetRasterCount(local.get()) == frame.raster.bands)
            chooseLevel(view, local.get(), indices, minimum);
    }
    frame.raster.cached = bool(local);
    auto first = view.band(indices.first());
    const QRect source = mapRect(region, frame.size, view.size);
    const QSize layout = block(first);
    const qint64 bytes = area(layout) * bytesPerPixel(view.ds);
    if (bytes <= 0 || bytes > maxBlock) return fail("单个 TIFF 解压块超过 64 MiB，请先分块转换");
    const bool thumbnail = edge <= 256 && tile.isEmpty();
    const int blockBudget = int(qBound(1LL, (thumbnail ? 4LL << 20 : 96LL << 20) / bytes, 4096LL));
    const QSize grid = sampleGrid(target, source, layout, blockBudget);
    frame.raster.sparse = grid != target;
    if (frame.raster.sparse && exact) return fail("当前仅有稀疏概览，请先构建金字塔再导出");
    frame.info["读取层级"] = (view.ds == ds.get() ? QString("原文件") : QString("本地金字塔"))
        + " · " + pairText(view.size.width(), view.size.height());
    frame.info["预览"] = frame.raster.sparse ? "稀疏定位 · " + pairText(grid.width(), grid.height()) : "按显示尺寸采样";
    frame.info["数据类型"] = QString::fromLatin1(GDALGetDataTypeName(GDALGetRasterDataType(first)));
    frame.info["显示波段"] = indices.size() == 1 ? QString::number(indices.first()) :
        QString("RGB %1 / %2 / %3").arg(indices[0]).arg(indices[1]).arg(indices[2]);
    const auto table = indices.size() == 1 ? GDALGetRasterColorTable(first) : nullptr;
    const bool useMask = !(GDALGetMaskFlags(first) & (GMF_ALL_VALID | GMF_NODATA));
    const double span = 100. / (indices.size() + int(useMask));
    frame.image = QImage(grid, QImage::Format_RGBA8888);
    if (frame.image.isNull()) return fail("预览缓冲区分配失败");
    frame.image.fill(Qt::black);
    QVector<float> values(area(grid));
    for (int channel = 0; channel < indices.size(); ++channel) {
        auto band = view.band(indices[channel]);
        const auto type = GDALGetRasterDataType(band);
        if (GDALDataTypeIsComplex(type)) return fail("暂不支持复数影像");
        if (!sample(band, source, grid, frame.raster.sparse, values.data(), {progress.get(), span * channel, span}))
            return fail("读取影像窗口失败");
        int hasNoData = 0;
        const double nodata = GDALGetRasterNoDataValue(band, &hasNoData);
        if (hasNoData) frame.info[QString("NoData · %1").arg(indices[channel])] = QString::number(nodata, 'g', 14);
        if (channel >= frame.raster.ranges.size()) frame.raster.ranges.append(qMakePair(0., 0.));
        auto &limits = frame.raster.ranges[channel];
        if (limits.first == limits.second) limits = stretch(values, type, hasNoData, float(nodata));
        const auto range = limits.first < limits.second ? limits : qMakePair(0., 1.);
        if (type != GDT_Byte && !table)
            frame.info[QString("拉伸范围 · %1").arg(indices[channel])] =
                QString::number(range.first, 'g', 8) + " – " + QString::number(range.second, 'g', 8);
        const double scale = 255. / (range.second - range.first);
        for (int row = 0; row < grid.height(); ++row) {
            if (progress->stop) return {};
            auto *pixel = frame.image.scanLine(row);
            for (int col = 0; col < grid.width(); ++col, pixel += 4) {
                const auto value = values.at(row * grid.width() + col);
                const bool valid = std::isfinite(value) && (!hasNoData || value != float(nodata));
                if (channel == 0) pixel[3] = 0;
                if (!valid) continue;
                pixel[3] = 255;
                if (table) {
                    GDALColorEntry entry{};
                    if (value < 0 || value >= GDALGetColorEntryCount(table)
                        || !GDALGetColorEntryAsRGB(table, int(value), &entry)) {
                        pixel[3] = 0;
                        continue;
                    }
                    pixel[0] = entry.c1;
                    pixel[1] = entry.c2;
                    pixel[2] = entry.c3;
                    pixel[3] = entry.c4;
                } else {
                    const auto component = qRound(qBound(0., (value - range.first) * scale, 255.));
                    if (indices.size() == 1) pixel[0] = pixel[1] = pixel[2] = component;
                    else pixel[channel] = component;
                }
            }
        }
    }
    if (useMask) {
        if (!sample(GDALGetMaskBand(first), source, grid, frame.raster.sparse, values.data(),
                    {progress.get(), indices.size() * span, span})) return fail("读取透明掩膜失败");
        for (int row = 0; row < grid.height(); ++row) {
            auto *pixel = frame.image.scanLine(row);
            for (int col = 0; col < grid.width(); ++col, pixel += 4)
                pixel[3] = qMin(int(pixel[3]), int(values.at(row * grid.width() + col)));
        }
    }
    frame.info["透明通道"] = "是";
    progress->percent = 100;
    return frame;
}

QString buildPyramid(const QString &path, const Progress &progress) {
    if (progress->stop) return "已取消";
    const auto destination = cacheFile(path);
    if (QFileInfo::exists(destination)) return {};
    const auto directory = QFileInfo(destination).absolutePath();
    if (!QDir().mkpath(directory)) return "无法创建本地缓存目录";
    QTemporaryDir temp(directory + "/building-XXXXXX");
    if (!temp.isValid()) return "无法创建临时文件";
    auto source = openTiff(path);
    if (!source || GDALGetRasterCount(source.get()) < 1) return "无法打开源影像";
    const int width = GDALGetRasterXSize(source.get()), height = GDALGetRasterYSize(source.get());
    const QSize base(qMax(1, width / 4), qMax(1, height / 4));
    const auto estimate = estimatedCache({width, height}, bytesPerPixel(source.get()));
    if (estimate + (512LL << 20) > QStorageInfo(directory).bytesAvailable())
        return "缓存盘可用空间不足（预计需要 " + QLocale().formattedDataSize(estimate) + "）";
    const auto staging = temp.filePath("level.tif");
    CPLStringList args;
    for (const auto &arg : QStringList{"-of", "GTiff", "-outsize", QString::number(base.width()),
             QString::number(base.height()), "-r", "nearest", "-co", "TILED=YES", "-co", "BIGTIFF=YES",
             "-co", "COMPRESS=DEFLATE", "-co", "NUM_THREADS=2", "-co", "SPARSE_OK=YES"})
        args.AddString(arg.toUtf8());
    auto *options = GDALTranslateOptionsNew(args.List(), nullptr);
    if (!options) return "无法初始化概览参数";
    Phase basePhase{progress.get(), 0, 75};
    GDALTranslateOptionsSetProgress(options, update, &basePhase);
    Dataset reduced(GDALTranslate(QFile::encodeName(staging), source.get(), options, nullptr), GDALClose);
    GDALTranslateOptionsFree(options);
    if (!reduced || progress->stop) return "生成本地缩略层失败";
    QVector<int> factors;
    for (int factor = 2; qMax(base.width(), base.height()) / factor >= 128; factor *= 2)
        factors << factor;
    Phase overviewPhase{progress.get(), 75, 24};
    const char *settings[] = {"COMPRESS=DEFLATE", "NUM_THREADS=2", nullptr};
    if (!factors.isEmpty() && GDALBuildOverviewsEx(reduced.get(), "NEAREST", factors.size(), factors.data(),
        0, nullptr, update, &overviewPhase, settings) != CE_None) return "构建概览层失败";
    reduced.reset();
    auto verify = openTiff(staging);
    if (!verify || GDALGetRasterCount(verify.get()) != GDALGetRasterCount(source.get())
        || dimensions(GDALGetRasterBand(verify.get(), 1)) != base
        || GDALGetOverviewCount(GDALGetRasterBand(verify.get(), 1)) != factors.size())
        return "本地金字塔校验失败";
    verify.reset();
    if (progress->stop || destination != cacheFile(path)) return "已取消或源文件发生变化";
    if (!QFile::rename(staging, destination)) return "无法提交本地金字塔";
    progress->percent = 100;
    return {};
}

bool removePyramid(const QString &path) {
    return QFile::remove(cacheFile(path));
}
}
