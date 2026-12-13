#include "gis_raster.h"
#include <placv/placv.h>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QTemporaryDir>
#include <algorithm>
#include <array>
#include <climits>
#include <cmath>
#include <limits>
#include <stdexcept>
#include <vector>

namespace Picture {
namespace {
using Reader = placv::ImageReader;
using Type = placv::PixelType;
constexpr int maxEdge = 3072;
constexpr qint64 maxBlock = 64LL << 20;
constexpr size_t headerBudget = 128ULL << 20;

std::filesystem::path localPath(const QString &path) {
    return QFile::encodeName(path).toStdString();
}

placv::ImageReadOptions options(size_t level = 0) {
    placv::ImageReadOptions result;
    result.maxHeaderBytes = headerBudget;
    result.maxDecodedBytes = maxBlock;
    result.maxInputBytes = maxBlock;
    result.maxWorkingBytes = 320ULL << 20;
    result.tiffOverview = level;
    return result;
}

int dimension(size_t value) {
    if (!value || value > INT_MAX) throw std::runtime_error("TIFF 尺寸超出显示范围");
    return int(value);
}

QSize dimensions(const Reader &reader) {
    return {dimension(reader.info().width), dimension(reader.info().height)};
}

int bytesPerPixel(const Reader &reader) {
    return int(reader.info().bands * placv::pixelTypeSize(reader.info().pixelType));
}

QSize block(const Reader &reader) {
    const auto &attrs = reader.metadata().attributes;
    return {dimension(std::stoull(attrs.at("tiff.blockWidth"))),
            dimension(std::stoull(attrs.at("tiff.blockHeight")))};
}

Reader openTiff(const QString &path, size_t level = 0) {
    if (!QDir::isAbsolutePath(path) || !QFileInfo(path).isFile())
        throw std::runtime_error("仅支持本地 TIFF 文件");
    Reader reader(localPath(path), options(level));
    const auto &format = reader.metadata().format;
    if (format != "TIFF" && format != "BigTIFF") throw std::runtime_error("文件不是 TIFF 影像");
    if (reader.info().bands > 1024) throw std::runtime_error("波段数量超过预览限制");
    dimensions(reader);
    return reader;
}

QString sourceId(const QString &path) {
    const QFileInfo info(path);
    return QString("%1:%2:%3").arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch()).arg(path);
}

QString cacheFile(const QString &path) {
    const auto hash = QCryptographicHash::hash(sourceId(path).toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
        + "/raster-placv-v2/" + QString::fromLatin1(hash) + ".tif";
}

qint64 area(QSize size) {
    return qint64(size.width()) * size.height();
}

qint64 estimatedCache(QSize original, int pixelBytes) {
    // PackBits overhead, edge padding and tile directories for all half-resolution levels.
    int edge = 256;
    while (edge > 16 && qint64(edge) * edge * pixelBytes > (4 << 20)) edge /= 2;
    double bytes = 0;
    int w = original.width(), h = original.height();
    do {
        w = w / 2 + w % 2;
        h = h / 2 + h % 2;
        bytes += double(1 + (w - 1) / edge) * (1 + (h - 1) / edge)
               * (double(edge) * edge * pixelBytes * 1.02 + 16) + 65536;
    } while (qMax(w, h) > 256);
    return qint64(qMin(bytes, 9.0e18));
}

QString pairText(double first, double second) {
    return QString::number(first, 'g', 12) + " × " + QString::number(second, 'g', 12);
}

void describe(Frame &frame, const Reader &reader, const QString &path) {
    const auto file = QFileInfo(path);
    const auto &meta = reader.metadata();
    const auto layout = block(reader);
    frame.size = dimensions(reader);
    frame.raster.bands = int(reader.info().bands);
    frame.raster.transform.clear();
    const auto compression = QString::fromStdString(meta.attributes.at("tiff.compression"));
    static const QMap<QString, QString> names{{"1","无"}, {"5","LZW"}, {"8","Deflate"},
                                              {"32946","Deflate"}, {"32773","PackBits"}};
    frame.info = {{"文件", file.fileName()}, {"位置", path}, {"大小", QLocale().formattedDataSize(file.size())},
                  {"格式", QString::fromStdString(meta.format) + (meta.geoTiff ? " · GeoTIFF" : "")},
                  {"压缩", names.value(compression, compression)}, {"可分区", true}, {"波段数", frame.raster.bands},
                  {"分辨率", pairText(frame.size.width(), frame.size.height())},
                  {"块大小", pairText(layout.width(), layout.height())},
                  {"修改", file.lastModified().toString("yyyy-MM-dd hh:mm:ss")}};
    frame.info["金字塔空间估算"] = QLocale().formattedDataSize(estimatedCache(frame.size, bytesPerPixel(reader)));
    if (!meta.geoTiff) return;
    const auto &geo = *meta.geoTiff;
    const auto &keys = geo.keyDirectory;
    bool point = false;
    int epsg = 0;
    for (size_t i = 4; i + 3 < keys.size() && i / 4 <= keys[3]; i += 4) {
        if (keys[i+1] != 0 || keys[i+2] != 1) continue;
        const auto value = keys[i+3];
        if (keys[i] == 1025) point = value == 2;
        if ((keys[i] == 3072 || (!epsg && keys[i] == 2048)) && value && value != 32767)
            epsg = value;
    }
    if (epsg) frame.info["坐标系"] = QString("EPSG:%1").arg(epsg);
    else if (!geo.asciiParams.empty())
        frame.info["坐标系"] = QString::fromUtf8(geo.asciiParams.c_str()).section('|', 0, 0);
    const auto &m = geo.modelTransformation;
    const auto &s = geo.modelPixelScale;
    const auto &t = geo.modelTiepoints;
    std::array<double, 6> a;
    if (m.size() == 16 && m[12] == 0 && m[13] == 0 && m[15] == 1)
        a = {m[3], m[0], m[1], m[7], m[4], m[5]};
    else if (s.size() == 3 && t.size() >= 6)
        a = {t[3] - t[0] * s[0], s[0], 0, t[4] + t[1] * s[1], 0, -s[1]};
    else return;
    if (point) {
        a[0] -= (a[1] + a[2]) * .5;
        a[3] -= (a[4] + a[5]) * .5;
    }
    for (auto value : a) frame.raster.transform << value;
    frame.info["像元大小（源坐标单位）"] = pairText(std::hypot(a[1], a[4]), std::hypot(a[2], a[5]));
    frame.info["左上角 X / Y"] = QString::number(a[0], 'g', 14) + " / " + QString::number(a[3], 'g', 14);
}

struct Level {
    QString path;
    QSize size;
    size_t index;
    bool cached;
};

// A broken optional overview must not prevent a full-resolution window from opening.
int collect(QList<Level> &levels, const QString &path, const Reader &base, bool sidecar, bool cached) {
    if (!QFileInfo(path).isFile()) return 0;
    const auto original = dimensions(base);
    const auto start = levels.size();
    auto add = [&](QSize size, size_t index) {
        if (size.width() <= original.width() && size.height() <= original.height() && size != original)
            levels.append({path, size, index, cached});
    };
    try {
        if (sidecar) {
            const auto root = openTiff(path);
            if (root.info().bands != base.info().bands || root.info().pixelType != base.info().pixelType) return 0;
            add(dimensions(root), 0);
            if (levels.size() == start) return 0;
        }
        size_t index = 0;
        for (auto size : placv::readTiffOverviews(localPath(path), headerBudget))
            add({dimension(size.width), dimension(size.height)}, ++index);
    } catch (const std::exception &) {
        levels.resize(start);
    }
    return int(levels.size() - start);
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

// Group output samples by source block so each intersecting block is decoded only once.
QVector<int> centers(int origin, int length, int count) {
    QVector<int> coords(count);
    for (int i = 0; i < count; ++i)
        coords[i] = origin + int((qint64(i) * length + length / 2) / count);
    return coords;
}

int groupEnd(const QVector<int> &coords, int begin, int step) {
    int end = begin + 1;
    while (end < coords.size() && coords[end] / step == coords[begin] / step) ++end;
    return end;
}

using Samples = std::vector<QVector<float>>;

template<class T>
bool sample(Reader &reader, QRect source, QSize grid, const QList<int> &bands, Samples &values,
            const Progress &meter) {
    const auto layout = block(reader);
    const auto xs = centers(source.x(), source.width(), grid.width());
    const auto ys = centers(source.y(), source.height(), grid.height());
    placv::Image window;
    for (int y = 0, bottom; y < grid.height(); y = bottom) {
        bottom = groupEnd(ys, y, layout.height());
        for (int x = 0, right; x < grid.width(); x = right) {
            if (meter->stop) return false;
            right = groupEnd(xs, x, layout.width());
            reader.readWindow(window, {size_t(xs[x]), size_t(ys[y]), size_t(xs[right-1] - xs[x] + 1),
                                       size_t(ys[bottom-1] - ys[y] + 1)});
            for (int row = y; row < bottom; ++row) {
                const auto line = window.row<T>(ys[row] - ys[y]);
                for (int col = x; col < right; ++col) {
                    const size_t offset = size_t(xs[col] - xs[x]) * window.bands();
                    for (int b = 0; b < bands.size(); ++b)
                        values[b][row * grid.width() + col] = float(line[offset + bands[b] - 1]);
                }
            }
        }
        meter->percent = bottom * 85 / grid.height();
    }
    return true;
}

bool sampleWindow(Reader &reader, QRect source, QSize grid, const QList<int> &bands, Samples &values,
                  const Progress &meter) {
    auto read = [&]<class T>() { return sample<T>(reader, source, grid, bands, values, meter); };
    switch (reader.info().pixelType) {
    case Type::UInt8: return read.operator()<uint8_t>();
    case Type::Int8: return read.operator()<int8_t>();
    case Type::UInt16: return read.operator()<uint16_t>();
    case Type::Int16: return read.operator()<int16_t>();
    case Type::UInt32: return read.operator()<uint32_t>();
    case Type::Int32: return read.operator()<int32_t>();
    case Type::Float32: return read.operator()<float>();
    case Type::Float64: return read.operator()<double>();
    }
    return false;
}

QPair<double, double> stretch(const QVector<float> &values, Type type, bool nodata, float invalid) {
    if (type == Type::UInt8) return {0, 255};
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
        if (type != Type::UInt16 && type != Type::Int16) return {low - 1, high + 1};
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
Frame readRaster(const QString &path, int edge, QRect tile, const Progress &progress, RasterStyle style, bool exact) try {
    Frame frame;
    auto fail = [&](const QString &reason) {
        frame.error = reason;
        frame.image = {};
        return frame;
    };
    if (progress->stop || edge <= 0) return {};
    auto ds = openTiff(path);
    frame.raster = std::move(style);
    describe(frame, ds, path);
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
    const auto &attrs = ds.metadata().attributes;
    const bool palette = attrs.at("tiff.photometric") == "3";
    const bool white = attrs.at("tiff.photometric") == "0";
    const bool alpha = attrs.contains("tiff.alpha") && (frame.raster.bands == 2 || frame.raster.bands == 4);
    const int selected = frame.raster.selected;
    const QList<int> indices = selected ? QList<int>{selected} :
        frame.raster.bands >= 3 ? QList<int>{1, 2, 3} : QList<int>{1};
    const double reduction = qMax(1., double(qMax(region.width(), region.height())) / edge);
    const QSize minimum(qMax(1, int(frame.size.width() / reduction)), qMax(1, int(frame.size.height() / reduction)));
    QList<Level> levels;
    const int internal = collect(levels, path, ds, false, false);
    const int external = collect(levels, path + ".ovr", ds, true, false);
    frame.info["源概览层数"] = QString::number(internal + external);
    frame.raster.cached = collect(levels, cacheFile(path), ds, true, true) > 0;
    std::stable_sort(levels.begin(), levels.end(), [](const Level &a, const Level &b) {
        return area(a.size) < area(b.size);
    });
    std::optional<Reader> reduced;
    QString layer = "原文件";
    for (const auto &level : levels) {
        if (level.size.width() < minimum.width() || level.size.height() < minimum.height()) continue;
        try {
            auto candidate = openTiff(level.path, level.index);
            if (candidate.info().bands != ds.info().bands || candidate.info().pixelType != ds.info().pixelType ||
                dimensions(candidate) != level.size) continue;
            reduced.emplace(std::move(candidate));
            layer = level.cached ? "本地金字塔" : "源概览";
            break;
        } catch (const std::exception &) {
            continue;
        }
    }
    auto &view = reduced ? *reduced : ds;
    const auto viewSize = dimensions(view);
    const QRect source = mapRect(region, frame.size, viewSize);
    const QSize layout = block(view);
    if (area(layout) > maxBlock / bytesPerPixel(view)) return fail("单个 TIFF 解压块超过 64 MiB，请先分块转换");
    const qint64 bytes = area(layout) * bytesPerPixel(view);
    const bool thumbnail = edge <= 256 && tile.isEmpty();
    const int blockBudget = int(qBound(1LL, (thumbnail ? 4LL << 20 : 96LL << 20) / bytes, 4096LL));
    const QSize grid = sampleGrid(target, source, layout, blockBudget);
    frame.raster.sparse = grid != target;
    if (frame.raster.sparse && exact) return fail("当前仅有稀疏概览，请先构建金字塔再导出");
    frame.info["读取层级"] = layer + " · " + pairText(viewSize.width(), viewSize.height());
    frame.info["预览"] = frame.raster.sparse ? "稀疏定位 · " + pairText(grid.width(), grid.height()) : "按显示尺寸采样";
    const auto type = ds.info().pixelType;
    frame.info["数据类型"] = QString::fromLatin1(placv::pixelTypeName(type));
    frame.info["显示波段"] = indices.size() == 1 ? QString::number(indices.first()) : "RGB 1 / 2 / 3";
    frame.image = QImage(grid, QImage::Format_RGBA8888);
    if (frame.image.isNull()) return fail("预览缓冲区分配失败");
    frame.image.fill(Qt::black);
    auto bands = indices;
    if (alpha && selected != frame.raster.bands) bands.append(frame.raster.bands);
    Samples data(size_t(bands.size()));
    for (auto &values : data) values.resize(area(grid));
    if (!sampleWindow(view, source, grid, bands, data, progress)) return {};
    for (int channel = 0; channel < indices.size(); ++channel) {
        const auto &values = data[channel];
        const auto &metadata = ds.metadata().bands;
        const auto invalid = metadata.empty() ? std::optional<double>{} : metadata[indices[channel]-1].noData;
        const bool hasNoData = invalid.has_value();
        const double nodata = invalid.value_or(0);
        if (hasNoData) frame.info[QString("NoData · %1").arg(indices[channel])] = QString::number(nodata, 'g', 14);
        if (channel >= frame.raster.ranges.size()) frame.raster.ranges.append(qMakePair(0., 0.));
        auto &limits = frame.raster.ranges[channel];
        if (limits.first == limits.second) {
            const int bits = std::stoi(attrs.at("tiff.bits"));
            if (palette) limits = {0., 65535.};
            else if (bits < 8) limits = {0., double((1 << bits) - 1)};
            else limits = stretch(values, type, hasNoData, float(nodata));
        }
        const auto range = limits.first < limits.second ? limits : qMakePair(0., 1.);
        if (type != Type::UInt8 && !palette)
            frame.info[QString("拉伸范围 · %1").arg(indices[channel])] =
                QString::number(range.first, 'g', 8) + " – " + QString::number(range.second, 'g', 8);
        const double scale = 255. / (range.second - range.first);
        for (int row = 0; row < grid.height(); ++row) {
            if (progress->stop) return {};
            auto *pixel = frame.image.scanLine(row);
            for (int col = 0; col < grid.width(); ++col, pixel += 4) {
                const auto value = values.at(row * grid.width() + col);
                if (channel == 0) pixel[3] = 0;
                if (!std::isfinite(value) || (hasNoData && value == float(nodata))) continue;
                pixel[3] = 255;
                int component = qRound(qBound(0., (value - range.first) * scale, 255.));
                if (white && indices[channel] == 1) component = 255 - component;
                if (indices.size() == 1) pixel[0] = pixel[1] = pixel[2] = component;
                else pixel[channel] = component;
            }
        }
    }
    if (bands.size() > indices.size()) {
        const double maxAlpha = type == Type::Float32 || type == Type::Float64 ? 1. :
            std::ldexp(1., std::stoi(attrs.at("tiff.bits"))) - 1;
        const bool premultiplied = attrs.at("tiff.alpha") == "associated";
        for (int row = 0; row < grid.height(); ++row) {
            auto *pixel = frame.image.scanLine(row);
            for (int col = 0; col < grid.width(); ++col, pixel += 4) {
                const double a = data.back()[row * grid.width() + col];
                if (pixel[3]) pixel[3] = std::isfinite(a) ? qRound(qBound(0., a / maxAlpha, 1.) * 255.) : 0;
                if (pixel[3] && premultiplied)
                    for (int c = 0; c < 3; ++c) pixel[c] = qMin(255, pixel[c] * 255 / pixel[3]);
            }
        }
    }
    frame.info["透明通道"] = "是";
    progress->percent = 100;
    return frame;
} catch (const std::exception &error) {
    Frame failed;
    failed.error = QString("读取 TIFF 失败 · %1").arg(QString::fromUtf8(error.what()));
    return failed;
}

QString buildPyramid(const QString &path, const Progress &progress) try {
    if (progress->stop) return "已取消";
    const auto destination = cacheFile(path);
    if (QFileInfo::exists(destination)) return {};
    const auto directory = QFileInfo(destination).absolutePath();
    if (!QDir().mkpath(directory)) return "无法创建本地缓存目录";
    QTemporaryDir temp(directory + "/building-XXXXXX");
    if (!temp.isValid()) return "无法创建临时文件";
    auto source = openTiff(path);
    if (area(block(source)) > maxBlock / bytesPerPixel(source)) return "单个 TIFF 解压块超过 64 MiB，请先分块转换";
    const auto estimate = estimatedCache(dimensions(source), bytesPerPixel(source));
    if (estimate + (512LL << 20) > QStorageInfo(directory).bytesAvailable())
        return "缓存盘可用空间不足（预计需要 " + QLocale().formattedDataSize(estimate) + "）";
    const auto staging = temp.filePath("level.tif");
    placv::TiffPyramidOptions config;
    config.readOptions = options();
    config.progress = [&](double ratio) {
        progress->percent = int(ratio * 99);
        return !progress->stop;
    };
    if (!placv::buildTiffPyramid(localPath(path), localPath(staging), config)) return "已取消";
    if (progress->stop || destination != cacheFile(path)) return "已取消或源文件发生变化";
    if (!QFile::rename(staging, destination)) return "无法提交本地金字塔";
    progress->percent = 100;
    return {};
} catch (const std::exception &error) {
    return QString("生成金字塔失败 · %1").arg(QString::fromUtf8(error.what()));
}

bool removePyramid(const QString &path) {
    return QFile::remove(cacheFile(path));
}
}
