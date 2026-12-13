#include "image_decode.h"
#include "gis_raster.h"

#include <QBuffer>
#include <QColorSpace>
#include <QDateTime>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QImageReader>
#include <QImageWriter>
#include <QLocale>
#include <QPainter>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTemporaryDir>
#include <libexif/exif-data.h>
#include <png.h>
#include <webp/demux.h>

namespace Picture {
namespace {
constexpr qint64 animationBudget = 64LL << 20;
constexpr qint64 pixelLimit = 32000000;

class Input final : public QFile {
public:
    Input(const QString &path, Progress meter) : QFile(path), progress(meter) {}
protected:
    qint64 readData(char *buffer, qint64 count) override {
        if (progress->stop) return -1;
        const auto bytes = QFile::readData(buffer, count);
        if (bytes > 0 && size() > 0)
            progress->percent = qBound(progress->percent.load(), int(100.0 * (pos() + bytes) / size()), 100);
        return bytes;
    }
private:
    Progress progress;
};

QSize fitted(QSize size, int edge) {
    return size.width() > edge || size.height() > edge
        ? size.scaled(edge, edge, Qt::KeepAspectRatio).expandedTo({1, 1}) : size;
}

QImage pngRegion(const QString &path, QSize sourceSize, QRect region, QSize output, const Progress &progress) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    auto *decoder = png_create_read_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    if (!decoder) return {};
    auto *info = png_create_info_struct(decoder);
    QImage result(output, QImage::Format_RGBA8888);
    QByteArray line(sourceSize.width() * 4, Qt::Uninitialized);
    if (!info || result.isNull() || line.isEmpty() || setjmp(png_jmpbuf(decoder))) {
        png_destroy_read_struct(&decoder, &info, nullptr);
        return {};
    }
    png_set_read_fn(decoder, &file, [](png_structp reader, png_bytep data, png_size_t length) {
        auto *input = static_cast<QFile *>(png_get_io_ptr(reader));
        if (input->read(reinterpret_cast<char *>(data), length) != qint64(length))
            png_error(reader, "Incomplete PNG");
    });
    png_read_info(decoder, info);
    const int width = png_get_image_width(decoder, info);
    const int height = png_get_image_height(decoder, info);
    if (sourceSize != QSize(width, height) || !QRect(0, 0, width, height).contains(region)
        || png_get_interlace_type(decoder, info) != PNG_INTERLACE_NONE) {
        png_destroy_read_struct(&decoder, &info, nullptr);
        return {};
    }
    const int color = png_get_color_type(decoder, info);
    if (png_get_bit_depth(decoder, info) == 16) png_set_strip_16(decoder);
    png_set_expand(decoder);
    if (!(color & PNG_COLOR_MASK_COLOR)) png_set_gray_to_rgb(decoder);
    if (!(color & PNG_COLOR_MASK_ALPHA) && !png_get_valid(decoder, info, PNG_INFO_tRNS))
        png_set_add_alpha(decoder, 255, PNG_FILLER_AFTER);
    png_read_update_info(decoder, info);
    if (png_get_rowbytes(decoder, info) != size_t(width * 4)) {
        png_destroy_read_struct(&decoder, &info, nullptr);
        return {};
    }
    int target = 0;
    for (int row = 0; row <= region.bottom() && !progress->stop; ++row) {
        png_read_row(decoder, reinterpret_cast<png_bytep>(line.data()), nullptr);
        progress->percent = int(100LL * (row + 1) / (region.bottom() + 1));
        if (target >= output.height() || row != region.top() + qint64(target) * region.height() / output.height()) continue;
        auto *dest = result.scanLine(target++);
        for (int col = 0; col < output.width(); ++col) {
            int source = region.left() + qint64(col) * region.width() / output.width();
            memcpy(dest + 4 * col, line.constData() + 4 * source, 4);
        }
    }
    png_destroy_read_struct(&decoder, &info, nullptr);
    return progress->stop || target != output.height() ? QImage() : result;
}

void addExif(const QString &path, QVariantMap &info) {
    auto *data = exif_data_new_from_file(QFile::encodeName(path).constData());
    if (!data) return;
    auto value = [data](ExifIfd group, ExifTag tag) {
        auto *entry = exif_content_get_entry(data->ifd[group], tag);
        char text[256] = {};
        return entry ? QString::fromUtf8(exif_entry_get_value(entry, text, sizeof text)).trimmed() : QString();
    };
    info["相机"] = value(EXIF_IFD_0, EXIF_TAG_MODEL);
    for (const auto &pair : QList<QPair<QString, ExifTag>>{
             {"拍摄时间", EXIF_TAG_DATE_TIME_ORIGINAL}, {"镜头", ExifTag(0xa434)},
             {"ISO", EXIF_TAG_ISO_SPEED_RATINGS}, {"光圈", EXIF_TAG_FNUMBER},
             {"快门", EXIF_TAG_EXPOSURE_TIME}, {"焦距", EXIF_TAG_FOCAL_LENGTH}})
        info[pair.first] = value(EXIF_IFD_EXIF, pair.second);
    auto latitude = value(EXIF_IFD_GPS, ExifTag(2)), longitude = value(EXIF_IFD_GPS, ExifTag(4));
    if (!latitude.isEmpty() && !longitude.isEmpty())
        info["GPS"] = latitude + value(EXIF_IFD_GPS, ExifTag(1)) + "  " + longitude + value(EXIF_IFD_GPS, ExifTag(3));
    exif_data_unref(data);
}

bool tool(const QString &name, const QStringList &args, const Progress &meter, QByteArray &output) {
    QProcess process;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("LC_ALL", "C");
    process.setProcessEnvironment(env);
    process.start(name, args);
    process.closeWriteChannel();
    if (!process.waitForStarted(3000)) return false;
    QElapsedTimer clock;
    clock.start();
    while (!process.waitForFinished(100) && process.state() != QProcess::NotRunning) {
        if (meter->stop || clock.elapsed() > 45000 || process.bytesAvailable() > (8 << 20)) {
            process.kill();
            process.waitForFinished();
            return false;
        }
    }
    output = process.readAllStandardOutput();
    return process.exitStatus() == QProcess::NormalExit && !process.exitCode() && !meter->stop;
}

void pdf(Frame &result, const QString &path, int page, int edge, const Progress &meter) {
    QTemporaryDir temp;
    QByteArray meta;
    result.error = "无法预览 PDF，请检查文件、密码或 Poppler 工具";
    if (!temp.isValid() || !tool("pdfinfo", {path}, meter, meta)) return;
    const auto pages = QRegularExpression("(?m)^Pages:\\s+(\\d+)").match(QString::fromUtf8(meta));
    result.pages = pages.captured(1).toInt();
    if (page < 1 || page > result.pages) return;
    const auto prefix = temp.filePath("page");
    QByteArray ignored;
    if (!tool("pdftoppm", {"-singlefile", "-f", QString::number(page), "-l", QString::number(page),
                            "-scale-to", QString::number(qMin(4096, edge)), path, prefix}, meter, ignored)) return;
    result.image.load(prefix + ".ppm");
    result.size = result.image.size();
    if (!result.image.isNull()) result.error.clear();
}

bool append(Frame &frame, const QImage &image, int delay) {
    if (image.isNull()) return false;
    if (image.sizeInBytes() * (1 + frame.animation.size()) > animationBudget || frame.animation.size() >= 500) {
        frame.info["动画"] = "动画超过缓存上限，仅显示首帧";
        frame.animation.clear();
        frame.delays.clear();
        return false;
    }
    frame.animation.append(image);
    frame.delays.append(qMax(20, delay));
    return true;
}

void webp(Frame &frame, Input &input, int edge, QRect tile, const Progress &meter) {
    if (input.size() > (128LL << 20)) return;
    const auto bytes = input.readAll();
    WebPData data{reinterpret_cast<const uint8_t *>(bytes.constData()), size_t(bytes.size())};
    int width = 0, height = 0;
    if (!WebPGetInfo(data.bytes, data.size, &width, &height) || qint64(width) * height > pixelLimit) return;
    frame.size = {width, height};
    auto *decoder = WebPAnimDecoderNew(&data, nullptr);
    if (!decoder) return;
    int previous = 0, timestamp = 0;
    uint8_t *pixels = nullptr;
    while (!meter->stop && WebPAnimDecoderGetNext(decoder, &pixels, &timestamp)) {
        QImage image(pixels, width, height, QImage::Format_RGBA8888);
        auto sample = image.copy(tile);
        sample = sample.scaled(fitted(sample.size(), edge), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (frame.image.isNull()) frame.image = sample;
        if (!tile.isEmpty() || edge <= 256 || !append(frame, sample, timestamp - previous)) break;
        previous = timestamp;
    }
    WebPAnimDecoderDelete(decoder);
}
}

qsizetype Frame::bytes() const {
    qsizetype total = image.sizeInBytes();
    for (int index = 1; index < animation.size(); ++index) total += animation[index].sizeInBytes();
    return total;
}

Frame read(const QString &path, int edge, int page, QRect tile, const Progress &meter) {
    if (isRaster(path)) return readRaster(path, edge, tile, meter);
    Frame frame;
    const QFileInfo file(path);
    Input input(path, meter);
    if (meter->stop || !file.isAbsolute() || !file.isFile() || !input.open(QIODevice::ReadOnly)) {
        frame.error = "文件不存在或不可读";
        return frame;
    }
    auto suffix = file.suffix().toLower();
    if (edge <= 0) return {};
    frame.info = {{"文件", file.fileName()}, {"位置", path}, {"大小", QLocale().formattedDataSize(file.size())},
                  {"创建", file.birthTime().toString("yyyy-MM-dd hh:mm:ss")},
                  {"修改", file.lastModified().toString("yyyy-MM-dd hh:mm:ss")}, {"格式", suffix.toUpper()}};
    if (suffix == "pdf") {
        pdf(frame, path, page, edge, meter);
    } else if (suffix == "webp") {
        webp(frame, input, edge, tile, meter);
    } else {
        QImageReader reader(&input);
        reader.setAutoTransform(true);
        const auto format = reader.format();
        const auto raw = reader.size();
        const auto orientation = reader.transformation();
        frame.size = orientation & QImageIOHandler::TransformationRotate90 ? raw.transposed() : raw;
        const QRect region = tile.isEmpty() ? QRect(QPoint(), raw) : tile.intersected(QRect(QPoint(), raw));
        const auto target = fitted(region.size(), edge);
        const bool oversized = qint64(raw.width()) * raw.height() > pixelLimit;
        const bool png = format == "png";
        if (!raw.isValid() || region.isEmpty() || raw.width() > 1000000 || raw.height() > 1000000
            || qint64(target.width()) * target.height() > pixelLimit) {
            frame.error = "尺寸超出限制或文件头无效，请使用缩小导出";
        } else if (png && (oversized || !tile.isEmpty() || raw.width() * qint64(raw.height()) > 16000000)
                   && !orientation) {
            frame.image = pngRegion(path, raw, region, target, meter);
        } else if (oversized && !reader.supportsOption(QImageIOHandler::ScaledSize)) {
            frame.error = "此格式不能安全地缩小解码";
        } else {
            if (!tile.isEmpty()) reader.setClipRect(region);
            if (region.size() != target) reader.setScaledSize(target);
            frame.image = reader.read();
            if (frame.image.isNull()) frame.error = reader.errorString();
            if (edge > 256 && tile.isEmpty() && reader.supportsAnimation() && !frame.image.isNull()) {
                append(frame, frame.image, reader.nextImageDelay());
                while (!meter->stop && reader.canRead()) {
                    const auto next = reader.read();
                    if (!append(frame, next, reader.nextImageDelay())) break;
                }
            }
        }
        frame.info["格式"] = QString::fromLatin1(format.toUpper());
        frame.info["可分区"] = !orientation && (png || reader.supportsOption(QImageIOHandler::ClipRect));
        if (edge > 256 && tile.isEmpty() && (format == "jpeg" || format == "jpg") && !meter->stop)
            addExif(path, frame.info);
    }
    if (meter->stop) return {};
    if (frame.image.isNull() && frame.error.isEmpty()) frame.error = "无法解码该图片或超出安全内存限制";
    if (!frame.image.isNull()) {
        frame.info["分辨率"] = QString("%1 × %2").arg(frame.size.width()).arg(frame.size.height());
        if (frame.size.height() > 0)
            frame.info["宽高比"] = QString::number(double(frame.size.width()) / frame.size.height(), 'f', 3) + " : 1";
        frame.info["色彩空间"] = frame.image.colorSpace().description();
        frame.info["透明通道"] = frame.image.hasAlphaChannel() ? "是" : "否";
    }
    return frame;
}

QString recognize(const QImage &image, const Progress &meter, QString &error) {
    QTemporaryDir temp;
    const auto input = temp.filePath("input.png");
    QByteArray text;
    if (!temp.isValid() || !image.save(input) ||
        !tool("tesseract", {input, "stdout", "-l", "chi_sim+eng"}, meter, text)) {
        error = "文字识别失败，请检查 Tesseract 和中英文语言包";
        return {};
    }
    return QString::fromUtf8(text).trimmed();
}

QImage apply(QImage image, const QVariantList &edits) {
    for (const auto &item : edits) {
        if (image.isNull()) break;
        const auto edit = item.toMap();
        const auto kind = edit.value("kind").toString();
        if (kind == "rotate") {
            image = image.transformed(QTransform().rotate(90));
            continue;
        }
        if (kind == "flip" || kind == "vertical") {
            image = image.mirrored(kind == "flip", kind == "vertical");
            continue;
        }
        if (kind == "tone") {
            const int light = edit.value("light").toInt();
            const double contrast = edit.value("contrast", 100).toDouble() / 100;
            const double saturation = edit.value("saturation", 100).toDouble() / 100;
            image = image.convertToFormat(QImage::Format_ARGB32);
            for (int row = 0; row < image.height(); ++row) {
                auto *pixels = reinterpret_cast<QRgb *>(image.scanLine(row));
                for (int col = 0; col < image.width(); ++col) {
                    const QRgb pixel = pixels[col];
                    const int gray = qGray(pixel);
                    auto channel = [&](int value) {
                        return qBound(0, qRound(((value - gray) * saturation + gray - 128) * contrast + 128 + light), 255);
                    };
                    pixels[col] = qRgba(channel(qRed(pixel)), channel(qGreen(pixel)), channel(qBlue(pixel)), qAlpha(pixel));
                }
            }
            continue;
        }
        const QPointF start(edit.value("x").toDouble() * image.width(), edit.value("y").toDouble() * image.height());
        const QPointF end = start + QPointF(edit.value("w").toDouble() * image.width(), edit.value("h").toDouble() * image.height());
        const QRect rect = QRectF(start, end).normalized().toAlignedRect().intersected(image.rect());
        if (kind == "crop") {
            if (!rect.isEmpty()) image = image.copy(rect);
            continue;
        }
        if (image.format() != QImage::Format_ARGB32_Premultiplied)
            image = image.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        const double unit = qMax(1.0, qMin(image.width(), image.height()) / 300.0);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.setPen(QPen(QColor(edit.value("color", "#ff524d").toString()), unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        if (kind == "rect") painter.drawRect(rect);
        if (kind == "ellipse") painter.drawEllipse(rect);
        if (kind == "arrow") {
            painter.drawLine(start, end);
            QLineF wing(end, start);
            wing.setLength(unit * 6);
            wing.setAngle(wing.angle() + 26);
            painter.drawLine(wing);
            wing.setAngle(wing.angle() - 52);
            painter.drawLine(wing);
        }
        if (kind == "mosaic" && !rect.isEmpty()) {
            const QSize blocks(qMax(1, int(rect.width() / (unit * 5))), qMax(1, int(rect.height() / (unit * 5))));
            painter.drawImage(rect, image.copy(rect).scaled(blocks, Qt::IgnoreAspectRatio, Qt::SmoothTransformation));
        }
        if (kind == "text") {
            QFont font;
            font.setPixelSize(qRound(unit * 9));
            painter.setFont(font);
            painter.drawText(start, edit.value("text").toString());
        }
        if (kind == "pen") {
            QPolygonF points;
            for (const auto &position : edit.value("points").toList()) {
                const auto point = position.toMap();
                points << QPointF(point.value("x").toDouble() * image.width(), point.value("y").toDouble() * image.height());
            }
            painter.drawPolyline(points);
        }
    }
    return image;
}

QString save(const QImage &image, const QString &path, int quality, bool replace) {
    const auto suffix = QFileInfo(path).suffix().toLower().toLatin1();
    if (image.isNull() || !QDir::isAbsolutePath(path) ||
        (suffix != "png" && suffix != "jpg" && suffix != "jpeg" && suffix != "bmp"))
        return "请选择 PNG、JPEG 或 BMP 文件";
    QSaveFile atomic(path);
    QFile fresh(path);
    QFileDevice &file = replace ? static_cast<QFileDevice &>(atomic) : static_cast<QFileDevice &>(fresh);
    if (!file.open(replace ? QIODevice::WriteOnly : QIODevice::WriteOnly | QIODevice::NewOnly))
        return file.errorString();
    QImageWriter writer(&file, suffix);
    if (suffix != "png") writer.setQuality(qBound(1, quality, 100));
    if (!writer.write(image)) {
        if (!replace) fresh.remove();
        return writer.errorString();
    }
    if (replace && !atomic.commit()) return atomic.errorString();
    return {};
}
}
