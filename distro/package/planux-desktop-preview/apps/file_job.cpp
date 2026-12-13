#include "planux_apps.h"
#include "file_tasks.h"
#include <QDirIterator>
#include <QCollator>
#include <QFile>
#include <QFutureWatcher>
#include <QImageReader>
#include <QTemporaryDir>
#include <archive.h>
#include <archive_entry.h>
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {
constexpr int entryLimit = 50000;
constexpr qint64 byteLimit = 8LL << 30;
const QString cancelled = QStringLiteral("已取消");
const QString tooLarge = QStringLiteral("超出限制（5 万项或 8 GiB）");
QVariantMap error(const QString &message) { return {{"error", message}}; }

QString compress(const QStringList &paths, const QString &output, const FileJob::Stop &stop)
{
    std::unique_ptr<archive, decltype(&archive_write_free)> writer(archive_write_new(), archive_write_free);
    auto *a = writer.get();
    if (!a || archive_write_set_format_zip(a) != ARCHIVE_OK ||
        archive_write_open_filename(a, QFile::encodeName(output)) != ARCHIVE_OK)
        return QStringLiteral("无法创建 ZIP 文件");
    int count = 0;
    qint64 total = 0;
    auto add = [&](const QFileInfo &info, const QString &name) -> QString {
        if (*stop) return cancelled;
        if (++count > entryLimit || (info.isFile() && (total += info.size()) > byteLimit)) return tooLarge;
        if (info.isSymLink() || (!info.isFile() && !info.isDir()) || !info.isReadable() || name.contains('\\'))
            return QStringLiteral("无法压缩链接、特殊文件或不可读项目：%1").arg(name);
        std::unique_ptr<archive_entry, decltype(&archive_entry_free)> entry(archive_entry_new(), archive_entry_free);
        archive_entry_set_pathname_utf8(entry.get(), name.toUtf8());
        archive_entry_set_filetype(entry.get(), info.isDir() ? AE_IFDIR : AE_IFREG);
        archive_entry_set_perm(entry.get(), info.isDir() ? 0755 : 0644);
        archive_entry_set_size(entry.get(), info.isDir() ? 0 : info.size());
        if (archive_write_header(a, entry.get()) != ARCHIVE_OK) return QStringLiteral("无法写入：%1").arg(name);
        if (info.isDir()) return {};
        QFile file;
        const int fd = ::open(QFile::encodeName(info.filePath()), O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
        if (fd < 0 || !file.open(fd, QIODevice::ReadOnly, QFileDevice::AutoCloseHandle)) {
            if (fd >= 0) ::close(fd);
            return QStringLiteral("读取失败：%1").arg(name);
        }
        for (qint64 left = info.size(); left > 0;) {
            if (*stop) return cancelled;
            const auto chunk = file.read(qMin<qint64>(left, 65536));
            if (chunk.isEmpty() || archive_write_data(a, chunk.data(), chunk.size()) != chunk.size())
                return QStringLiteral("压缩失败：%1").arg(name);
            left -= chunk.size();
        }
        return {};
    };
    for (const auto &path : paths) {
        const QFileInfo root(path);
        if (root.absolutePath() != QFileInfo(paths.first()).absolutePath() || root.fileName().isEmpty())
            return QStringLiteral("请选取同一目录中的文件");
        if (const auto why = add(root, root.fileName()); !why.isEmpty()) return why;
        if (!root.isDir()) continue;
        QDirIterator it(path, QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot,
                        QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto info = it.nextFileInfo();
            if (const auto why = add(info, root.dir().relativeFilePath(info.filePath())); !why.isEmpty()) return why;
        }
    }
    return archive_write_close(a) == ARCHIVE_OK ? QString() : QStringLiteral("ZIP 写入失败");
}

QString extract(const QString &path, const QString &output, const FileJob::Stop &stop)
{
    std::unique_ptr<archive, decltype(&archive_read_free)> reader(archive_read_new(), archive_read_free);
    auto *a = reader.get();
    if (!a || !QFileInfo(path).isFile() || !QDir().mkdir(output)) return QStringLiteral("无法打开压缩包");
    archive_read_support_filter_gzip(a);
    archive_read_support_format_zip(a);
    archive_read_support_format_tar(a);
    if (archive_read_open_filename(a, QFile::encodeName(path), 65536) != ARCHIVE_OK)
        return QStringLiteral("请选取 ZIP、TAR 或 TAR.GZ 压缩包");
    archive_entry *entry = nullptr;
    int status, count = 0;
    qint64 remaining = byteLimit;
    while ((status = archive_read_next_header(a, &entry)) == ARCHIVE_OK) {
        if (*stop) return cancelled;
        if (++count > entryLimit || archive_entry_size(entry) > remaining) return tooLarge;
        const auto name = QString::fromUtf8(archive_entry_pathname(entry));
        const auto type = archive_entry_filetype(entry);
        if (name.isEmpty() || name.startsWith('/') || name.contains('\\') || name.split('/').contains("..")
            || name.contains(QChar::ReplacementCharacter) || (name.size() > 1 && name.at(1) == ':')
            || archive_entry_symlink(entry) || archive_entry_hardlink(entry)
            || (type != AE_IFDIR && type != AE_IFREG))
            return QStringLiteral("拒绝不安全的路径、链接或特殊文件：%1").arg(name);
        const auto target = QDir(output).filePath(name);
        if (!QDir().mkpath(type == AE_IFDIR ? target : QFileInfo(target).absolutePath()))
            return QStringLiteral("无法创建目录");
        if (type == AE_IFDIR) continue;
        QFile file(target);
        if (!file.open(QIODevice::WriteOnly | QIODevice::NewOnly))
            return QStringLiteral("重名或无法创建：%1").arg(name);
        char block[65536];
        for (;;) {
            if (*stop) return cancelled;
            const auto n = archive_read_data(a, block, sizeof block);
            if (n == 0) break;
            if (n < 0) return QStringLiteral("文件损坏或已加密");
            if ((remaining -= n) < 0) return tooLarge;
            if (file.write(block, n) != n) return file.errorString();
        }
        if (!file.flush()) return file.errorString();
    }
    return status == ARCHIVE_EOF ? QString() : QStringLiteral("压缩包损坏或格式不支持");
}
}

QVariantMap FileJob::run(const QString &task, const QStringList &paths, const QString &name,
                         bool hidden, const Stop &stop)
{
    if (paths.isEmpty() || !QDir::isAbsolutePath(paths.first())) return error("请选择项目");
    const QFileInfo first(paths.first());
    if (task == "search" || task == "images") {
        const bool images = task == "images";
        const auto root = images ? first.absolutePath() : first.filePath();
        if (!QFileInfo(root).isReadable() || !QFileInfo(root).isDir()) return error("目录不可读");
        auto filters = QDir::NoDotAndDotDot | QDir::Files | QDir::Readable;
        if (hidden) filters |= QDir::Hidden;
        if (!images) filters |= QDir::Dirs;
        QDirIterator it(root, filters, images ? QDirIterator::NoIteratorFlags : QDirIterator::Subdirectories);
        QStringList found;
        auto formats = QImageReader::supportedImageFormats();
        formats.append("webp");
        formats.append({"tif", "tiff", "btf"});
        const int maximum = images ? 50000 : 500;
        while (it.hasNext()) {
            if (*stop) return error(cancelled);
            const auto info = it.nextFileInfo();
            if (images ? formats.contains(info.suffix().toLower().toLatin1())
                       : info.fileName().contains(name, Qt::CaseInsensitive)) found.append(info.filePath());
            if (found.size() == maximum) break;
        }
        if (images) {
            if (!found.contains(first.absoluteFilePath())) found.append(first.absoluteFilePath());
            QCollator order(QLocale(QLocale::English));
            order.setNumericMode(true);
            order.setCaseSensitivity(Qt::CaseInsensitive);
            std::sort(found.begin(), found.end(), [&order](const QString &left, const QString &right) {
                const int compared = order.compare(left, right);
                return compared ? compared < 0 : left < right;
            });
        } else found.sort(Qt::CaseInsensitive);
        return {{"paths", found}, {"limited", found.size() == maximum}};
    }
    const bool zip = task == "zip";
    if (!zip && task != "extract") return error("不支持的操作");
    QString stem = zip ? name.trimmed() : first.completeBaseName();
    if (stem.isEmpty() || stem == "." || stem == ".." || stem.contains('/')) return error("名称无效");
    if (zip && stem.endsWith(".zip", Qt::CaseInsensitive)) stem.chop(4);
    if (!zip && stem.endsWith(".tar", Qt::CaseInsensitive)) stem.chop(4);
    if (stem.isEmpty() || stem == "." || stem == "..") return error("名称无效");
    QTemporaryDir temp(first.dir().filePath(".planux-XXXXXX"));
    if (!temp.isValid()) return error(temp.errorString());
    const auto output = temp.filePath("content");
    const auto why = zip ? compress(paths, output, stop) : extract(first.filePath(), output, stop);
    if (!why.isEmpty() || *stop) return error(*stop ? cancelled : why);
    for (int index = 1; index <= 999; ++index) {
        auto path = first.dir().filePath(stem + (index == 1 ? QString() : QString(" (%1)").arg(index))
                                         + (zip ? ".zip" : ""));
        if (::syscall(SYS_renameat2, AT_FDCWD, QFile::encodeName(output).constData(),
                      AT_FDCWD, QFile::encodeName(path).constData(), RENAME_NOREPLACE) == 0)
            return {{"path", path}};
        if (errno != EEXIST) break;
    }
    return error("无法保存，请检查权限及磁盘空间");
}

void FileJob::start(const QString &task, const QStringList &paths, const QString &name, bool hidden)
{
    if (busy()) return;
    stop_ = std::make_shared<std::atomic_bool>(false);
    result_.clear();
    auto *watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcherBase::finished, this, [this, watcher] {
        result_ = watcher->result();
        watcher->deleteLater();
        stop_.reset();
        emit changed();
        emit finished();
    });
    watcher->setFuture(fileTask([task, paths, name, hidden, stop = stop_] {
        return run(task, paths, name, hidden, stop);
    }));
    emit changed();
}
