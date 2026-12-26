#include "LogBook.h"
#include <QClipboard>
#include <QGuiApplication>

namespace {
constexpr int limit = 5000;
constexpr int charLimit = 4 * 1024 * 1024;
constexpr int fileLimit = 4 * 1024 * 1024;
QString sanitize(QString s) {
    static const QRegularExpression ansi(R"(\x1b\[[0-9;]*[a-zA-Z])");
    static const QRegularExpression urls(R"((?i)\b(?:https?|ss|vmess|vless|trojan|hysteria2)://[^\s"']+)");
    static const QRegularExpression credentials(R"((?i)\b(authorization|password|token|secret|private-key|uuid)\b["']?\s*[:=]\s*(?:bearer\s+)?(?:"[^"]*"|'[^']*'|[^\s,}]+))");
    return s.remove(ansi).replace(urls, "[URL]").replace(credentials, "\\1=[hidden]");
}
}

LogBook::LogBook() {
    rows.setColumnCount(1);
    rows.setItemRoleNames({{Stamp,"stamp"},{Source,"origin"},{Level,"severity"},{Message,"message"}});
    setSourceModel(&rows);
    sort(0, Qt::DescendingOrder);
    batch.setSingleShot(true);
    batch.setInterval(180);
    connect(&batch, &QTimer::timeout, this, &LogBook::flush);
}

LogBook::~LogBook() { writeBatch(); }

void LogBook::initialize(const QString &path, bool enabled) {
    dir = path;
    disk = enabled;
    emit stateChanged();
}

void LogBook::attach(QProcess &process, const QString &name) {
    process.setProcessChannelMode(QProcess::MergedChannels);
    auto drain = [this, &process, name](bool final) {
        while (process.canReadLine() || process.bytesAvailable() >= 65536 || (final && process.bytesAvailable())) {
            auto data = process.readLine(65536);
            if (data.isEmpty()) break;
            append(name, QString::fromUtf8(data).trimmed());
        }
    };
    connect(&process, &QProcess::readyReadStandardOutput, this, [drain] { drain(false); });
    connect(&process, &QProcess::finished, this, [drain] { drain(true); });
}

void LogBook::append(QString name, QString text) {
    if (text.isEmpty()) return;
    static const QRegularExpression severity(R"((?i)(?:\blevel=|\[)(trace|debug|info|warn(?:ing)?|error|fatal|panic)\b)");
    text = sanitize(text);
    auto tag = severity.match(text).captured(1).toLower();
    if (tag.isEmpty() && (text.startsWith("panic:") || text.startsWith("fatal error:"))) tag = "fatal";
    if (tag.isEmpty()) tag = "info";
    if (tag == "warn") tag = "warning";
    const auto stamp = QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss.zzz");
    if (disk && !dir.isEmpty()) {
        outgoing.append((stamp + " [" + name + "] " + text + "\n").toUtf8());
        bytes += outgoing.last().size();
        if (bytes >= 262144) writeBatch();
    }
    while (!queue.isEmpty() && (queue.size() >= limit || queuedChars + text.size() > charLimit))
        queuedChars -= queue.takeFirst().message.size();
    queuedChars += text.size();
    queue.append({stamp,name,tag,text});
    if (!batch.isActive()) batch.start();
}

void LogBook::writeBatch() {
    if (outgoing.isEmpty()) return;
    const auto path = dir + "/mihomo.log";
    auto write = [&]() {
        if (!QDir().mkpath(dir) || QFileInfo(path).isSymLink()) return false;
        if (QFileInfo(path).size() + bytes > fileLimit) {
            if (QFile::exists(path + ".2") && !QFile::remove(path + ".2")) return false;
            if (QFile::exists(path + ".1") && !QFile::rename(path + ".1", path + ".2")) return false;
            if (!QFile::rename(path, path + ".1")) return false;
        }
        QFile output(path);
        if (!output.open(QIODevice::WriteOnly | QIODevice::Append, QFile::ReadOwner | QFile::WriteOwner)) return false;
        for (const auto &chunk : std::as_const(outgoing))
            if (output.write(chunk) != chunk.size()) return false;
        return output.flush();
    };
    if (!write()) {
        disk = false;
        info = "无法写入日志，已暂停保存到磁盘";
        emit stateChanged();
    }
    outgoing.clear();
    bytes = 0;
}

void LogBook::flush() {
    writeBatch();
    if (!hold && !queue.isEmpty()) {
        int remove = 0;
        while (remove < rows.rowCount() &&
               (rows.rowCount() + queue.size() - remove > limit || storedChars + queuedChars > charLimit)) {
            storedChars -= rows.index(remove++,0).data(Message).toString().size();
        }
        if (remove) rows.removeRows(0, remove);
        storedChars += queuedChars;
        queuedChars = 0;
        QList<QStandardItem *> items;
        for (const auto &l : std::as_const(queue)) {
            auto *item = new QStandardItem;
            item->setData(l.stamp, Stamp);
            item->setData(l.source, Source);
            item->setData(l.level, Level);
            item->setData(l.message, Message);
            items.append(item);
        }
        rows.invisibleRootItem()->appendRows(items);
        queue.clear();
    }
    emit stateChanged();
}

void LogBook::setPaused(bool value) {
    if (!hold) flush();
    hold = value;
    flush();
}

void LogBook::setRecording(bool value) {
    writeBatch();
    info.clear();
    disk = value;
    QSettings().setValue("logFiles", value);
    emit stateChanged();
}

bool LogBook::filterAcceptsRow(int row, const QModelIndex &) const {
    const auto idx = rows.index(row,0);
    return (source.isEmpty() || idx.data(Source) == source) &&
           (level.isEmpty() || idx.data(Level) == level ||
            (level == "error" && (idx.data(Level) == "fatal" || idx.data(Level) == "panic"))) &&
           (query.isEmpty() || idx.data(Message).toString().contains(query, Qt::CaseInsensitive));
}

void LogBook::filter(QString origin, QString severity, QString needle, bool newest) {
    source = origin;
    level = severity;
    query = needle.trimmed();
    invalidateFilter();
    sort(0, newest ? Qt::DescendingOrder : Qt::AscendingOrder);
}

QString LogBook::line(int row) const {
    const auto idx = index(row,0);
    return idx.data(Stamp).toString() + " [" + idx.data(Source).toString() + "] " + idx.data(Message).toString();
}

void LogBook::clear() {
    queue.clear();
    storedChars = queuedChars = 0;
    rows.removeRows(0, rows.rowCount());
    info.clear();
    emit stateChanged();
}

void LogBook::copy(int row) {
    if (row >= 0 && row < rowCount())
        QGuiApplication::clipboard()->setText(line(row));
}

bool LogBook::exportFile(const QUrl &url) {
    if (!url.isLocalFile()) return false;
    QSaveFile file(url.toLocalFile());
    if (!file.open(QIODevice::WriteOnly) || !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) return false;
    for (int i = 0; i < rowCount(); ++i) {
        const auto data = (line(i) + "\n").toUtf8();
        if (file.write(data) != data.size()) return false;
    }
    return file.commit();
}
