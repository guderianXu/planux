#include "files.h"
namespace Files {
bool within(const QString &path,const QString &base) {
    return !base.isEmpty() && (path==base || path.startsWith(base=="/" ? "/" : base+"/"));
}
int safeOpen(const QString &path, int flags) {
    open_how how{};
    how.flags = flags|O_CLOEXEC;
    how.resolve = RESOLVE_NO_SYMLINKS;
    return syscall(SYS_openat2,AT_FDCWD,QFile::encodeName(path).constData(),&how,sizeof(how));
}
bool inspect(int fd, const char *name, struct statx &s) {
    return !statx(fd,name,AT_NO_AUTOMOUNT|AT_SYMLINK_NOFOLLOW|AT_EMPTY_PATH,
                  STATX_BASIC_STATS|STATX_MNT_ID|STATX_BTIME,&s) && (s.stx_mask & STATX_MNT_ID);
}
bool same(const Entry &e, int fd, const char *name) {
    struct statx s{};
    const auto &a=e.stamp;
    return inspect(fd,name,s) && s.stx_mnt_id==a.stx_mnt_id && s.stx_ino==a.stx_ino &&
        s.stx_ctime.tv_sec==a.stx_ctime.tv_sec && s.stx_ctime.tv_nsec==a.stx_ctime.tv_nsec &&
        s.stx_mode==a.stx_mode && s.stx_size==a.stx_size && s.stx_nlink==a.stx_nlink;
}
qint64 deletionTime(const Entry &e) {
    auto path=TrashStore::homeRoot()+"/info/"+QFileInfo(e.path).fileName()+".trashinfo";
    QFile f;
    int fd=safeOpen(path,O_RDONLY|O_NONBLOCK);
    if (fd<0) return 0;
    if (!f.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)) { close(fd); return 0; }
    for (auto line:f.read(65536).split('\n')) if (line.startsWith("DeletionDate=")) {
        auto date=QDateTime::fromString(QString::fromUtf8(line.mid(13).trimmed()),Qt::ISODate);
        if (date.isValid()) return date.toSecsSinceEpoch();
    }
    return 0;
}
// Delete only the reviewed regular entry under the shared ownership lock.
// Directory trees may contain unreviewed files, mounts or links. Leave them to Finder.
bool purge(const Entry &e,int parent,const QByteArray &name) {
    if (!TrashStore::privateDirectory(TrashStore::ledgerRoot())) return false;
    QLockFile lock(TrashStore::ledgerRoot()+".lock");
    if (!lock.tryLock(1500)) return false;
    QString error;
    auto records=TrashStore::readLedger(&error);
    if (!error.isEmpty() || !TrashStore::isPrivateDirectory(TrashStore::homeRoot()+"/files")
        || e.directory() || !same(e,parent,name) || unlinkat(parent,name,0)) return false;
    const int info=safeOpen(TrashStore::homeRoot()+"/info",O_DIRECTORY|O_RDONLY);
    bool ok=false;
    if (info>=0) {
        ok=!unlinkat(info,name+".trashinfo",0) || errno==ENOENT;
        close(info);
    }
    records.remove(e.path);
    return TrashStore::saveLedger(records) && ok;
}
}
