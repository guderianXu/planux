#pragma once
#include <sys/stat.h>
#include <QtCore>
#include <atomic>
#include <linux/stat.h>

struct Rule {
    QString page, name, impact;
    int risk = 2;
};
struct Entry {
    QString path;
    struct statx stamp{};
    qint64 bytes = 0;
    int parent = -1;
    Rule rule;
    QString type, group;
    bool locked = false;
    qint64 deleted = 0;
    bool directory() const { return S_ISDIR(stamp.stx_mode); }
};
struct Control {
    std::atomic_bool stop{false}, paused{false};
    std::atomic<qint64> count{0}, bytes{0}, recommended{0};
    bool proceed();
};
QString sizeText(qint64 bytes);
QString category(const QString &path);
Rule classify(const Entry &entry, const QString &home, qint64 now);
QVariantList history(const QString &root, qint64 free, const QString &note, bool store);

// Owned by a single serialized worker. Only snapshot indices cross into QML.
class Engine {
public:
    QVariantMap request(const QString &op, const QVariantMap &args, Control &control);
private:
    QVector<Entry> items;
    QString root, home, protection, message;
    int skipped = 0;
    bool ready = false, duplicates = false;
    QVariantList log;
    QVector<int> plan;
    QString action;
    bool walk(int index, int fd, Control &control);
    void findDuplicates(Control &control);
    bool allowed(const Entry &entry, QString mode) const;
    void execute(Control &control);
    QVariantMap page(const QVariantMap &args, Control &control);
};
