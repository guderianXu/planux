#include "scanindex.h"
#include <sys/inotify.h>
#include <unistd.h>
#include <sqlite3.h>

ScanIndex::~ScanIndex() {
    if (fd>=0) close(fd);
    sqlite3_close(db);
}
void ScanIndex::drain() {
    alignas(inotify_event) char buf[32768];
    if (fd<0) return;
    for (int batch=0;batch<32;++batch) {
        ssize_t n=read(fd,buf,sizeof buf);
        if (n<0 && errno==EAGAIN) return;
        if (n<=0) break;
        for (ssize_t pos=0;pos<n;) {
            auto *ev=reinterpret_cast<const inotify_event*>(buf+pos);
            pos+=sizeof(*ev)+ev->len;
            if (ev->mask&IN_Q_OVERFLOW) overflow=true;
            auto dir=paths.value(ev->wd);
            if (dir.isEmpty()) continue;
            dirty.insert(dir);
            stale=true;
            if (ev->mask&IN_IGNORED) {
                paths.remove(ev->wd);
                watches.remove(dir);
            }
        }
    }
    overflow=true;
}
bool ScanIndex::changed() { drain(); return stale || overflow; }
bool ScanIndex::reusable(const QString &path) {
    return !overflow && watches.contains(path) && !dirty.contains(path);
}
void ScanIndex::watch(const QString &path) {
    if (fd<0 || watches.contains(path)) return;
    int id=inotify_add_watch(fd,QFile::encodeName(path),IN_ONLYDIR|IN_DONT_FOLLOW|IN_CREATE|
          IN_DELETE|IN_MOVED_FROM|IN_MOVED_TO|IN_MODIFY|IN_ATTRIB|IN_DELETE_SELF|IN_MOVE_SELF);
    if (id>=0) { paths[id]=path; watches[path]=id; }
}
void ScanIndex::begin(const QString &root) {
    drain();
    if (fd<0 || root!=watchRoot || !watches.contains(root) || overflow) {
        watchRoot=root;
        if (fd>=0) close(fd);
        fd=inotify_init1(IN_NONBLOCK|IN_CLOEXEC);
        watches.clear(); paths.clear(); dirty.clear();
    }
    overflow=false; stale=false;
    if (!db) {
        const auto dir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
        if (dir.isEmpty() || !QDir().mkpath(dir)) return;
        auto file=dir+(workspaceKey.isEmpty()?"/file-index.sqlite":"/workspace-"+workspaceKey+".sqlite");
        if (sqlite3_open_v2(QFile::encodeName(file),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_NOFOLLOW,nullptr)
            || sqlite3_exec(db,"CREATE TABLE IF NOT EXISTS hashes(id TEXT PRIMARY KEY,digest BLOB,seen INTEGER);DELETE FROM hashes WHERE seen<unixepoch()-2592000;CREATE TABLE IF NOT EXISTS dirs(path TEXT PRIMARY KEY, stamp TEXT, names BLOB, seen INTEGER)",nullptr,nullptr,nullptr)) {
            sqlite3_close(db); db=nullptr;return;
        }
        QFile::setPermissions(file,QFile::ReadOwner|QFile::WriteOwner);
    }
    if (sqlite3_exec(db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)) {sqlite3_close(db);db=nullptr;}
}
void ScanIndex::finish(bool commit) {
    dirty.clear();
    if (!commit) overflow=true;
    if (!db) return;
    if (commit) sqlite3_exec(db,"DELETE FROM dirs WHERE seen<unixepoch()-2592000",nullptr,nullptr,nullptr);
    if (sqlite3_exec(db,commit?"COMMIT":"ROLLBACK",nullptr,nullptr,nullptr))
        sqlite3_exec(db,"ROLLBACK",nullptr,nullptr,nullptr);
}
static QByteArray key(const struct statx &s) {
    return QString("%1.%2.%3.%4.%5").arg(s.stx_mnt_id).arg(s.stx_ino)
        .arg(s.stx_ctime.tv_sec).arg(s.stx_ctime.tv_nsec).arg(s.stx_size).toLatin1();
}
bool ScanIndex::names(const QString &path,const struct statx &s,QByteArray &out) {
    sqlite3_stmt *q=nullptr;
    if (!db || sqlite3_prepare_v2(db,"SELECT names FROM dirs WHERE path=? AND stamp=? AND length(names)<=8388608",-1,&q,nullptr)) return false;
    sqlite3_bind_text(q,1,path.toUtf8(),-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(q,2,key(s),-1,SQLITE_TRANSIENT);
    bool ok=sqlite3_step(q)==SQLITE_ROW;
    if (ok) out=QByteArray(static_cast<const char*>(sqlite3_column_blob(q,0)),sqlite3_column_bytes(q,0));
    sqlite3_finalize(q);
    return ok;
}
void ScanIndex::store(const QString &path,const struct statx &s,const QByteArray &data) {
    sqlite3_stmt *q=nullptr;
    if (!db || data.size()>8388608 || sqlite3_prepare_v2(db,"INSERT OR REPLACE INTO dirs VALUES(?,?,?,unixepoch())",-1,&q,nullptr)) return;
    sqlite3_bind_text(q,1,path.toUtf8(),-1,SQLITE_TRANSIENT);
    sqlite3_bind_text(q,2,key(s),-1,SQLITE_TRANSIENT);
    sqlite3_bind_blob(q,3,data.constData(),data.size(),SQLITE_TRANSIENT);
    sqlite3_step(q);sqlite3_finalize(q);
}

QByteArray ScanIndex::digest(const QString &key,const QByteArray &value){
    if(!db)return {};
    sqlite3_stmt *st=nullptr;
    const char *sql=value.isEmpty()?"SELECT digest FROM hashes WHERE id=?":"INSERT OR REPLACE INTO hashes VALUES(?,?,unixepoch())";
    if(sqlite3_prepare_v2(db,sql,-1,&st,nullptr))return {};
    sqlite3_bind_text(st,1,key.toUtf8(),-1,SQLITE_TRANSIENT);
    if(!value.isEmpty())sqlite3_bind_blob(st,2,value.data(),value.size(),SQLITE_TRANSIENT);
    QByteArray out;
    if(sqlite3_step(st)==SQLITE_ROW)out=QByteArray(static_cast<const char*>(sqlite3_column_blob(st,0)),sqlite3_column_bytes(st,0));
    sqlite3_finalize(st);return out;
}
