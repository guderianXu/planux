#pragma once
#include <sys/stat.h>
#include <QtCore>
#include <atomic>
#include "scanindex.h"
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
    bool locked = false, complete = true;
    qint64 deleted = 0;
    bool directory() const { return S_ISDIR(stamp.stx_mode); }
};
struct Control {
    bool background=false;
    int budget=0;
    std::atomic_bool stop{false}, paused{false};
    std::atomic<qint64> count{0}, bytes{0}, recommended{0};
    std::atomic<int> reused{0},workers{1};
    QMutex mutex;
    QVariantList recent;
    bool proceed();
};
QByteArray fingerprint(const Entry &,Control &,bool);
QString sizeText(qint64 bytes);
QString category(const QString &path);
Rule classify(const Entry &entry, const QString &home, qint64 now);
QVariantList history(const QString &root, qint64 free, const QString &note, bool store);

// Owned by a single serialized worker. Only snapshot indices cross into QML.
class Engine {
    friend class Workspaces;
    bool workspace=false;
    QStringList excluded, included;
public:
    QVariantMap request(const QString &op, const QVariantMap &args, Control &control);
private:
    QVector<Entry> items;
    QHash<QString,int> witnesses;
    QHash<QString,QByteArray> digests;
    QHash<int,QString> similar;
    void matchMedia(Control &);
    QVariantList suggest(const QVariantMap &,Control &);
    QVariantList audit, changes, projects;
    void snapshot(bool write, const QSet<int> *delta=nullptr);
    bool incremental(Control &);
    QHash<QString,int> folders;
    QHash<int,QVector<int>> direct;
    qint64 lastScan=0;
    bool fast=false,fastAppended=false;
    void loadAudit();
    void restore(const QString &,Control &);
    QString listPath;
    QSet<QString> failed;
    QVariantMap tree(int parent);
    ScanIndex index;
    QString lastRoot;
    QVariantMap queryKey,health;
    QVector<int> sorted;
    QVariantList chart;
    QMap<QString,qint64> stats,categories;
    qint64 totalMatched=0;
    bool rebuild=true;
    QSet<int> patchIds;
    void resetQuery() { patchIds.clear(); queryKey.clear(); sorted.clear(); chart.clear(); stats.clear(); }
    void selectRows(const QVariantMap &args, Control &control);
    void reportHealth(bool snapshot);
    QElapsedTimer clock;
    qint64 lastRead=0,lastWrite=0;
    QVariantMap ioSample();
    QSet<QString> candidates;
    QVariantMap containers(QString,QString);
    QVariantMap preview(int id,bool system);
    void makePlan(const QVariantMap &args,Control &control);
    void scan(const QString &op,const QVariantMap &args,Control &control);
    QVector<Entry> previous;
    int watchCount=0;
    bool diskIndex=false;
    QString root, home, protection, message;
    int skipped = 0;
    bool ready = false, duplicates = false;
    QVariantList log;
    QVector<int> plan;
    QString action;
    bool walk(int fd, Control &control);
    void findDuplicates(Control &control);
    bool allowed(const Entry &entry, QString mode) const;
    void execute(Control &control);
    QVariantMap page(const QVariantMap &args, Control &control);
};
