#pragma once

#include <QBuffer>
#include <QCache>
#include <QClipboard>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QImageReader>
#include <QMimeData>
#include <QRegularExpression>
#include <QSaveFile>
#include <QUrl>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <webp/decode.h>

// Browser requests carry opaque IDs. Resolve assistant references on the host
// under the active project or the dedicated Codex output directories.
class Photos final : public QObject {
    Q_OBJECT
public:
    static constexpr int maxCount = 8;
    static constexpr int maxBytes = 16 * 1024 * 1024;

    Q_INVOKABLE QVariantMap files(const QList<QUrl> &urls, int slotsLeft, int remaining)
    {
        QStringList result;
        if (urls.size() > slotsLeft) return failure(tr("每条消息最多添加 8 张图片"));
        for (const auto &url : urls) {
            QFile file(url.toLocalFile());
            if (!url.isLocalFile() || !QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
                return failure(tr("请选择可读取的本地图片"));
            if (file.size() > remaining) return tooLarge();
            const auto data = file.read(remaining + 1);
            auto image = normalize(data);
            if (image.isEmpty()) return invalid();
            remaining -= bytes(image);
            if (remaining < 0) return tooLarge();
            result.append(image);
        }
        return {{"images",result}};
    }

    Q_INVOKABLE QVariantMap clipboard(int slotsLeft, int remaining)
    {
        const QMimeData *mime = QGuiApplication::clipboard()->mimeData();
        if (!mime) return {};
        if (mime->hasUrls()) {
            const auto urls = mime->urls();
            if (!urls.isEmpty() && urls.first().isLocalFile()) return files(urls, slotsLeft, remaining);
        }
        for (const auto &type : {"image/png", "image/jpeg", "image/webp"})
            if (mime->hasFormat(type)) return raw(mime->data(type), slotsLeft, remaining);
        if (!mime->hasImage()) return {}; // Let the editor handle text normally.
        const QImage image = QGuiApplication::clipboard()->image();
        if (!validSize(image.size())) return invalid();
        return raw(png(image), slotsLeft, remaining);
    }

    Q_INVOKABLE QVariantMap raw(const QByteArray &data, int slotsLeft, int remaining)
    {
        if (slotsLeft < 1) return failure(tr("每条消息最多添加 8 张图片"));
        if (data.size() > remaining) return tooLarge();
        auto image = normalize(data);
        if (image.isEmpty()) return invalid();
        if (bytes(image) > remaining) return tooLarge();
        return {{"images",QStringList{image}}};
    }

    Q_INVOKABLE int remaining(const QStringList &images) const
    {
        int left = maxBytes;
        for (const auto &image : images) left -= bytes(image);
        return left;
    }

    Q_INVOKABLE QVariantMap uploads(const QStringList &urls)
    {
        if (urls.size() > maxCount) return failure(tr("每条消息最多添加 8 张图片"));
        if (remaining(urls) < 0) return tooLarge();
        QStringList result;
        for (const auto &url : urls) {
            auto image = decode(url);
            if (image.isEmpty()) return invalid();
            result.append(image);
            if (remaining(result) < 0) return tooLarge();
        }
        return {{"images",result}};
    }

    // State polling carries opaque IDs rather than the entire image history.
    Q_INVOKABLE QString remember(const QString &url)
    {
        if (!url.startsWith("data:image/") || url.size() > maxEncoded) return {};
        const auto id = digest(url);
        if (!cache.contains(id)) {
            const auto image = decode(url);
            if (image.isEmpty()) return {};
            cache.insert(id,new QString(image),image.size());
        }
        return id;
    }
    Q_INVOKABLE QString generated(const QString &thread, QString path, const QString &result)
    {
        if (path.startsWith("sandbox:")) path.remove(0, 8);
        if (path.contains('%')) path = QUrl::fromPercentEncoding(path.toUtf8());
        const auto name = QFileInfo(path).fileName();
        static const QRegularExpression threadName(R"(\A[a-zA-Z0-9_-]+\z)");
        static const QRegularExpression imageName(R"(\A[^/\\\x00]+\.(png|jpe?g|webp)\z)",
                                                  QRegularExpression::CaseInsensitiveOption);
        const bool local = threadName.match(thread).hasMatch() && imageName.match(name).hasMatch()
            && path == generatedRoot() + "/" + thread + "/" + name;
        if (local && aliases.contains(path)) return aliases.value(path);

        QString url;
        if (!result.isEmpty() && result.size() <= maxEncoded) {
            url = result.startsWith("data:") ? decode(result)
                : normalize(QByteArray::fromBase64(result.toLatin1(), QByteArray::AbortOnBase64DecodingErrors));
        }
        if (url.isEmpty() && local) url = readImage(generatedRoot(),thread+"/"+name);
        if (url.isEmpty()) return {};
        const auto id = digest(url);
        cache.insert(id, new QString(url), url.size());
        if (local) {
            aliases.insert(path, id);
            originals.insert(id, {generatedRoot(), thread+"/"+name});
        }
        return id;
    }
    Q_INVOKABLE QString reference(const QString &thread, const QString &project, QString path, bool inlineImage)
    {
        if (path.startsWith("sandbox:")) path.remove(0, 8);
        if (path.startsWith("file:///")) path = QUrl(path).toLocalFile();
        else if (path.contains('%')) path = QUrl::fromPercentEncoding(path.toUtf8());
        if (path.isEmpty() || path.contains(QChar::Null) || path.contains('\\')
            || path.contains("://") || path.split('/').contains("..")) return {};
        static const QRegularExpression imageName(R"(\.(png|jpe?g|webp)\z)", QRegularExpression::CaseInsensitiveOption);
        if (!imageName.match(path).hasMatch()) return {};
        if (!path.startsWith('/')) path = QDir(project).absoluteFilePath(path);
        path = QDir::cleanPath(path);
        const auto home = QFileInfo(generatedRoot()).absolutePath();
        QString root;
        if (path.startsWith(generatedRoot() + "/")) {
            static const QRegularExpression validThread(R"(\A[a-zA-Z0-9_-]+\z)");
            if (!validThread.match(thread).hasMatch() ||
                path != generatedRoot() + "/" + thread + "/" + QFileInfo(path).fileName()) return {};
            if (aliases.contains(path)) return aliases.value(path);
            root = generatedRoot();
        } else if (path.startsWith(home + "/visualizations/")) {
            root = home + "/visualizations";
        } else {
            if (project == "/" || !project.startsWith('/') || !path.startsWith(project + "/")) return {};
            root = project;
        }
        const QString relative = path.mid(root.size()+1);
        for (const auto &part : relative.split('/'))
            if (part.isEmpty() || part.startsWith('.')) return {};

        // A plain link does not read or decode the file until the user opens it.
        const auto key = digest("ref:" + QString::fromLatin1(path.toUtf8().toHex()));
        if (!inlineImage) {
            references.insert(key, {root, relative});
            return key;
        }
        const auto url = readImage(root, relative);
        if (url.isEmpty()) return {};
        const auto id = digest(url);
        cache.insert(id,new QString(url),url.size());
        originals.insert(id,{root,relative});
        return id;
    }
    Q_INVOKABLE QString lookup(const QString &id)
    {
        if (const auto *s = cache.object(id)) return *s;
        if (references.contains(id)) {
            const auto ref = references.value(id);
            const auto url = readImage(ref.first,ref.second);
            if (!url.isEmpty()) cache.insert(id,new QString(url),url.size());
            return url;
        }
        if (!originals.contains(id)) return {};
        const auto source = originals.value(id);
        auto url = readImage(source.first, source.second);
        if (url.isEmpty() || digest(url) != id) return {};
        cache.insert(id, new QString(url), url.size());
        return url;
    }
    Q_INVOKABLE QString save(const QString &id, const QUrl &destination)
    {
        const auto url = lookup(id);
        if (url.isEmpty()) return tr("图片已不可用，请重新打开会话");
        const auto data = QByteArray::fromBase64(url.mid(url.indexOf(',') + 1).toLatin1());
        QSaveFile file(destination.toLocalFile());
        if (!destination.isLocalFile() || !file.open(QIODevice::WriteOnly)
            || file.write(data) != data.size() || !file.commit()) return tr("无法保存图片，请检查保存位置");
        return {};
    }
    Q_INVOKABLE void clear() { cache.clear(); originals.clear(); references.clear(); aliases.clear(); }

private:
    QHash<QString,QString> aliases;
    QHash<QString,QPair<QString,QString>> originals, references;
    static QString digest(const QString &url)
    {
        return QString::fromLatin1(QCryptographicHash::hash(url.toLatin1(), QCryptographicHash::Sha256).toHex());
    }
    static QString generatedRoot()
    {
        return QDir(qEnvironmentVariable("CODEX_HOME", QDir::homePath() + "/.codex")).absoluteFilePath("generated_images");
    }
    static QString readImage(const QString &base, const QString &relative)
    {
        // Open every component relative to the preceding directory and reject symlinks.
        constexpr int flags = O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK;
        int fd = ::open(QFile::encodeName(base).constData(), flags | O_DIRECTORY);
        if (fd < 0) return {};
        const auto parts = relative.split('/');
        for (int i = 0; i < parts.size(); ++i) {
            const int next = ::openat(fd, QFile::encodeName(parts[i]).constData(),
                                      flags | (i+1 < parts.size() ? O_DIRECTORY : 0));
            ::close(fd);
            if (next < 0) return {};
            fd = next;
        }
        QFile file;
        if (!file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
            ::close(fd);
            return {};
        }
        struct stat st{};
        if (::fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size > maxBytes) return {};
        return normalize(file.read(maxBytes + 1));
    }
    QCache<QString,QString> cache{64 * 1024 * 1024};
    static constexpr int maxEncoded = (maxBytes + 2) / 3 * 4 + 32;
    static QVariantMap failure(const QString &s) { return {{"error",s}}; }
    static QVariantMap tooLarge() { return failure(tr("图片合计不能超过 16 MiB")); }
    static QVariantMap invalid() { return failure(tr("请使用有效的 PNG、JPEG 或 WebP 图片，单张不超过 5000 万像素")); }
    static bool validSize(QSize size)
    {
        return !size.isEmpty() && size.width() <= 16384 && size.height() <= 16384
            && qint64(size.width()) * size.height() <= 50000000;
    }
    static int bytes(const QString &s)
    {
        return (s.size() - s.indexOf(',') - 1) / 4 * 3 - (s.endsWith("==") ? 2 : s.endsWith('=') ? 1 : 0);
    }
    static QByteArray png(const QImage &image)
    {
        QByteArray data;
        QBuffer buffer(&data);
        buffer.open(QIODevice::WriteOnly);
        return image.save(&buffer,"PNG") ? data : QByteArray();
    }
    static QString decode(const QString &url)
    {
        if (url.size() > maxEncoded) return {};
        for (const auto &type : {"png","jpeg","webp"}) {
            const QString prefix = QString("data:image/%1;base64,").arg(type);
            if (url.startsWith(prefix))
                return normalize(QByteArray::fromBase64(url.mid(prefix.size()).toLatin1(),
                    QByteArray::AbortOnBase64DecodingErrors),type);
        }
        return {};
    }
    static QString normalize(QByteArray data, QByteArray expected = {})
    {
        if (data.isEmpty() || data.size() > maxBytes) return {};
        QByteArray format;
        if (data.startsWith("\x89PNG\r\n\x1a\n")) format = "png";
        else if (data.startsWith("\xff\xd8\xff")) format = "jpeg";
        else if (data.startsWith("RIFF") && data.mid(8,4) == "WEBP") format = "webp";
        else return {};
        if (!expected.isEmpty() && expected != format) return {};
        if (format == "webp") {
            // The minimal Planux Qt install does not ship the WebP image plugin.
            const auto *src = reinterpret_cast<const uint8_t *>(data.constData());
            int w, h;
            if (!WebPGetInfo(src,data.size(),&w,&h) || !validSize({w,h})) return {};
            QImage image(w,h,QImage::Format_RGBA8888);
            if (image.isNull() || !WebPDecodeRGBAInto(src,data.size(),image.bits(),image.sizeInBytes(),image.bytesPerLine()))
                return {};
            data = png(image);
            if (data.isEmpty() || data.size() > maxBytes) return {};
            format = "png";
        } else {
            QBuffer b(&data);
            b.open(QIODevice::ReadOnly);
            QImageReader reader(&b,format);
            reader.setAutoDetectImageFormat(false);
            if (!validSize(reader.size()) || reader.read().isNull()) return {};
        }
        return QString::fromLatin1("data:image/" + format + ";base64," + data.toBase64());
    }
};
