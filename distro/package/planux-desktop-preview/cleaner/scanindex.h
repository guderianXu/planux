#pragma once
#include <QtCore>
#include <linux/stat.h>
struct sqlite3;

// Cached names are hints only. Never restore identity or permissions from disk.
class ScanIndex {
    QString watchRoot;
    int fd=-1;
    QHash<int,QString> paths;
    QHash<QString,int> watches;
    QSet<QString> dirty;
    sqlite3 *db=nullptr;
    bool stale=false, overflow=false;
    void drain();
public:
    QString workspaceKey;
    ~ScanIndex();
    QByteArray digest(const QString &key,const QByteArray &value={});
    QSet<QString> changes(){drain();return dirty;}
    bool valid()const{return !overflow && fd>=0;}
    void ack(){dirty.clear();stale=false;}
    void invalidate(){overflow=true;}
    void begin(const QString &root);
    void finish(bool commit);
    bool changed();
    bool reusable(const QString &path);
    void watch(const QString &path);
    bool names(const QString &path,const struct statx &s,QByteArray &out);
    void store(const QString &path,const struct statx &s,const QByteArray &data);
    int watched() const {return paths.size();}
    bool persistent() const {return db!=nullptr;}
};
