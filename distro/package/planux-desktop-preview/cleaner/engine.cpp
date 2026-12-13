#include "engine.h"
#include "src/finder/trash_store.h"
#include <dirent.h>
#include <linux/openat2.h>
#include <sys/statfs.h>
#include <linux/magic.h>

bool Control::proceed() {
    while (paused && !stop) QThread::msleep(40);
    return !stop;
}

namespace {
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
                  STATX_BASIC_STATS|STATX_MNT_ID,&s) && (s.stx_mask & STATX_MNT_ID);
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

bool Engine::walk(int index,int fd,Control &control) {
    QSet<quint64> links;
    const auto mount=items.first().stamp.stx_mnt_id;
    const auto now=QDateTime::currentSecsSinceEpoch();
    const QString trash=TrashStore::homeRoot();
    const QStringList guards={home+"/.ssh",home+"/.gnupg",home+"/.pki",home+"/.local/share/keyrings",
        TrashStore::ledgerRoot(),QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation),protection};
    std::function<bool(int,int,int)> visit=[&](int id,int handle,int depth) {
        DIR *dir=fdopendir(handle);
        if (!dir) { close(handle); ++skipped; return false; }
        bool complete=true;
        while (control.proceed()) {
            errno=0;
            auto *de=readdir(dir);
            if (!de) { if(errno) { ++skipped; complete=false; } break; }
            const QByteArray name(de->d_name);
            if (name=="." || name=="..") continue;
            // Bound snapshot memory on large volumes. Never execute from a truncated scan.
            if (items.size()>=600000) {
                message="文件数超过 60 万，请选择较小的目录分批分析";
                control.stop=true;
                break;
            }
            Entry e;
            e.path=QDir(items[id].path).filePath(QFile::decodeName(name));
            e.parent=id;
            auto &s=e.stamp;
            if (QFile::encodeName(QFile::decodeName(name))!=name || !inspect(handle,name,s)
                || s.stx_mnt_id!=mount || !(S_ISDIR(s.stx_mode)||S_ISREG(s.stx_mode))) {
                ++skipped;
                // A symlink itself moves safely with a directory; never visit its target.
                if (!S_ISLNK(s.stx_mode)) complete=false;
                continue;
            }
            if (!e.directory() && s.stx_nlink>1) {
                if (links.contains(s.stx_ino)) { complete=false; continue; }
                links.insert(s.stx_ino);
                e.locked=true;
            }
            e.locked |= !within(e.path,home) || e.path==home || s.stx_uid!=geteuid();
            for (const auto &g:guards) if (within(e.path,g) || within(g,e.path)) e.locked=true;
            e.rule=classify(e,home,now);
            if (e.rule.risk==0 && e.rule.name!="图片缩略图" && now-s.stx_mtime.tv_sec<86400) {
                e.rule.risk=1;
                e.rule.impact="最近 24 小时有更新，暂不推荐清理";
            }
            if (within(e.path,trash)) {
                if (e.rule.page=="trash") e.deleted=deletionTime(e);
                else { e.locked=true; e.rule={}; }
            }
            if (e.rule.page=="container" || e.rule.page=="residue") e.locked=true;
            // A container store must not expose individual layers as ordinary cleanable files.
            if (within(e.path,home+"/.local/share/docker") || within(e.path,home+"/.local/share/containers")
                || within(e.path,"/var/lib/docker")) e.locked=true;
            e.type=e.directory()?"目录":category(e.path);
            if (!e.directory()) e.bytes=qint64(s.stx_blocks)*512;
            const int child=items.size();
            items.append(e);
            ++control.count;
            if (e.directory()) {
                int next=depth>=160 ? -1 : openat(handle,name,O_RDONLY|O_DIRECTORY|O_NOFOLLOW|O_CLOEXEC);
                if (next<0 || !same(e,next,"")) {
                    if(next>=0) close(next);
                    ++skipped; items[child].locked=true; complete=false;
                } else if (!visit(child,next,depth+1)) {
                    items[child].locked=true; complete=false;
                }
            } else {
                control.bytes+=e.bytes;
                if (allowed(e,"clean")) control.recommended+=e.bytes;
            }
            items[id].bytes+=items[child].bytes;
        }
        closedir(dir);
        return complete && !control.stop;
    };
    return visit(index,fd,0);
}

void Engine::findDuplicates(Control &control) {
    QHash<quint64,QVector<int>> sizes;
    for (int i=1;i<items.size();++i) {
        auto &e=items[i];
        e.group.clear();
        if (!e.directory() && !e.locked && e.stamp.stx_size && e.rule.page!="trash")
            sizes[e.stamp.stx_size].append(i);
    }
    int group=0;
    for (const auto &bucket:std::as_const(sizes)) {
        if (bucket.size()<2) continue;
        QHash<QByteArray,QVector<int>> hashes;
        for (int i:bucket) {
            if (!control.proceed()) return;
            auto &e=items[i];
            ++control.count;
            int fd=safeOpen(e.path,O_RDONLY|O_NONBLOCK);
            if (fd<0) continue;
            QCryptographicHash hash(QCryptographicHash::Sha256);
            char buf[65536];
            ssize_t n=-1;
            if (same(e,fd,"")) while (control.proceed() && (n=read(fd,buf,sizeof buf))>0)
                hash.addData(QByteArrayView(buf,n));
            if (!n && same(e,fd,"")) hashes[hash.result()].append(i);
            close(fd);
        }
        for (auto &g:std::as_const(hashes)) if (g.size()>1) {
            const auto key=QString("重复组 %1").arg(++group);
            for(int i:g) items[i].group=key;
        }
    }
    duplicates=true;
}

bool Engine::allowed(const Entry &e,QString mode) const {
    if (e.locked || e.path==root || e.path==home || !within(e.path,home)) return false;
    if (mode=="clean") return !e.directory() && !e.rule.risk && e.rule.page=="cache";
    if (mode=="purge") return e.rule.page=="trash" && !e.directory();
    return mode=="move" && !within(e.path,TrashStore::homeRoot()) && !within(TrashStore::homeRoot(),e.path);
}

void Engine::execute(Control &control) {
    QStorageInfo disk(root);
    qint64 before=disk.bytesAvailable(),processed=0;
    int done=0;
    for (int id:std::as_const(plan)) {
        if (!control.proceed()) break;
        ++control.count;
        const auto &e=items[id];
        if (!allowed(e,action)) continue;
        const QFileInfo file(e.path);
        const auto name=QFile::encodeName(file.fileName());
        int fd=safeOpen(file.absolutePath(),O_DIRECTORY|O_RDONLY);
        if (fd<0) continue;
        bool ok=false;
        if (same(e,fd,name) && (!e.deleted || action!="purge" || deletionTime(e)==e.deleted)) {
            if (action=="clean") ok=!unlinkat(fd,name,0);
            else if (action=="purge") ok=purge(e,fd,name);
            else ok=TrashStore::trash(e.path).success;
        }
        close(fd);
        if (ok) { ++done; processed+=e.bytes; }
    }
    disk.refresh();
    const auto after=disk.bytesAvailable();
    message=QString("%1 %2 项（%3） · 未完成 %4 项 · 可用空间变化 %5")
        .arg(action=="move"?"移入废纸篓":"永久删除").arg(done).arg(sizeText(processed)).arg(plan.size()-done)
        .arg(before<0||after<0?"未知":QString(after<before?"−":"+")+sizeText(qAbs(after-before)));
    log=history(root,after,message,true);
    plan.clear(); items.clear(); ready=false; duplicates=false;
}

QVariantMap Engine::page(const QVariantMap &args,Control &control) {
    const auto view=args.value("view").toString();
    const int parent=args.value("parent").toInt();
    QHash<QString,qint64> sizes;
    const auto now=QDateTime::currentSecsSinceEpoch();
    QVector<int> ids;
    QMap<QString,qint64> totals;
    qint64 sum=0;
    const bool review=view=="review";
    const auto downloads=QStandardPaths::writableLocation(QStandardPaths::DownloadLocation);
    if (review) ids=plan;
    else for (int i=1; i<items.size() && !control.stop; ++i) {
        const auto &e=items[i];
        if (view=="home" && !e.directory()) totals[e.type]+=e.bytes;
        if (view=="home" && !e.rule.page.isEmpty()) {
            int ancestor=e.parent;
            while (ancestor>0 && items[ancestor].rule.page!=e.rule.page) ancestor=items[ancestor].parent;
            if (ancestor<=0) sizes[e.rule.page]+=e.bytes;
            if (allowed(e,"clean")) sizes["recommended"]+=e.bytes;
        }
        bool match=e.rule.page==view;
        if (view=="map") match=e.parent==parent;
        if (view=="smart") match=allowed(e,"clean");
        if (view=="large") match=!e.directory() && e.stamp.stx_size>=100*1024*1024;
        if (view=="old") match=!e.directory() && now-e.stamp.stx_mtime.tv_sec>180*86400;
        if (view=="downloads") match=QFileInfo(e.path).absolutePath()==downloads;
        if (view=="duplicates") match=duplicates && !e.group.isEmpty();
        if (view=="trash" && args.value("aged").toBool()) match=match && e.deleted && now-e.deleted>=30*86400;
        if (match && view=="dev") {
            int p=e.parent;
            while (p>0 && items[p].rule.page!="dev") p=items[p].parent;
            if (p>0) match=false;
        }
        if (match) ids.append(i);
    }
    for (int i:std::as_const(ids)) sum+=items[i].bytes;
    if (!review) std::sort(ids.begin(),ids.end(),[&](int a,int b){
        if (view=="duplicates" && items[a].group!=items[b].group) return items[a].group<items[b].group;
        return items[a].bytes>items[b].bytes;
    });
    QVariantList rows,bar;
    for (auto i=totals.begin();i!=totals.end();++i)
        bar << QVariantMap{{"name",i.key()},{"bytes",i.value()},{"size",sizeText(i.value())}};
    const int offset=qMax(0,args.value("offset").toInt());
    const auto mode=view=="trash"?"purge":view=="smart"?"clean":"move";
    for (int n=offset;n<ids.size() && n<offset+80;++n) {
        int i=ids[n];
        auto &e=items[i];
        auto date=QDateTime::fromSecsSinceEpoch(e.deleted?e.deleted:e.stamp.stx_mtime.tv_sec);
        QString detail=e.rule.name.isEmpty()?e.type:e.rule.name;
        if (view=="duplicates") detail=e.group;
        detail+=" · "+date.toString("yyyy-MM-dd hh:mm")+(e.deleted?" 入篓":" 修改");
        if (!e.rule.impact.isEmpty()) detail+=" · "+e.rule.impact;
        if (e.locked) detail+=" · 仅查看";
        rows << QVariantMap{{"id",i},{"name",QFileInfo(e.path).fileName()},{"path",e.path},
            {"dir",e.directory()},{"bytes",e.bytes},{"size",sizeText(e.bytes)},{"type",e.type},
            {"detail",detail},{"can",allowed(e,mode)},{"risk",e.rule.risk},
            {"preview",!e.directory() && !e.locked}};
    }
    QVariantMap result{{"rows",rows},{"bar",bar},{"count",ids.size()},{"sum",sizeText(sum)},
        {"history",log},{"ready",ready},{"duplicates",duplicates},{"message",message},{"root",root},
        {"skipped",skipped},{"planned",plan.size()},{"mode",action},{"view",view}};
    QVariantMap display;
    for(auto it=sizes.begin();it!=sizes.end();++it) display[it.key()]=sizeText(it.value());
    result["sizes"]=display;
    result["recommended"]=sizeText(sizes["recommended"]);
    if (ready && parent>=0 && parent<items.size()) {
        result["path"]=items[parent].path;
        result["up"]=items[parent].parent;
        result["analyzed"]=sizeText(items.first().bytes);
    }
    return result;
}

QVariantMap Engine::request(const QString &op,const QVariantMap &args,Control &control) {
    home=QDir::homePath();
    if (op=="scan" || op=="init") {
        root=QDir::cleanPath(args.value("root",home).toString());
        protection=QDir::cleanPath(args.value("protect").toString());
        if (protection==".") protection.clear();
        items.clear(); plan.clear(); ready=duplicates=false; skipped=0; message.clear();
        int fd=QDir::isAbsolutePath(root)?safeOpen(root,O_RDONLY|O_DIRECTORY):-1;
        Entry top;
        top.path=root;
        top.locked=true;
        struct statfs fs{};
        const QSet<long> virtualFs={PROC_SUPER_MAGIC,SYSFS_MAGIC,CGROUP2_SUPER_MAGIC,DEBUGFS_MAGIC,DEVPTS_SUPER_MAGIC,TRACEFS_MAGIC};
        if (fd<0 || within(root,"/proc") || within(root,"/sys") || within(root,"/dev") ||
            !inspect(fd,"",top.stamp) || fstatfs(fd,&fs) || virtualFs.contains(fs.f_type)) {
            message="无法安全读取此目录，请检查路径、权限和文件系统";
            if (fd>=0) close(fd);
            return page(args,control);
        }
        if (op=="scan") {
            items.append(top);
            walk(0,fd,control);
            ready=!control.stop;
            if (!ready) { items.clear(); if (message.isEmpty()) message="扫描已停止，未更改文件"; }
        } else close(fd);
        log=history(root,QStorageInfo(root).bytesAvailable(),"已分析 "+sizeText(control.bytes.load()),ready);
    } else if (op=="hash" && ready) {
        duplicates=false;
        findDuplicates(control);
        message=control.stop?"已停止重复检测":"";
    } else if (op=="plan" && ready) {
        plan.clear();
        message.clear();
        action=args.value("action").toString();
        if (action=="clean") {
            for (int i=1;i<items.size();++i) if (allowed(items[i],action)) plan.append(i);
        } else {
            if (action=="selected") action="clean";
            QSet<int> ids;
            for (auto v:args.value("ids").toList()) {
                int i=v.toInt();
                if (i>0 && i<items.size() && allowed(items[i],action)) ids.insert(i);
            }
            // A duplicate group always retains at least one unselected copy.
            if (args.value("from").toString()=="duplicates") {
                QSet<QString> kept;
                for (int i=1;i<items.size();++i) {
                    const auto &group=items[i].group;
                    if (!group.isEmpty() && !ids.contains(i)) kept.insert(group);
                }
                for (int i:std::as_const(ids)) {
                    if (!kept.contains(items[i].group)) {
                        message="每组重复文件至少需要保留一份，请返回重新选择";
                        return page(args,control);
                    }
                }
            }
            // Avoid double counting a directory and one of its descendants.
            for (int i:std::as_const(ids)) {
                int p=items[i].parent;
                while (p>0 && !ids.contains(p)) p=items[p].parent;
                if (p<=0) plan.append(i);
            }
        }
    } else if (op=="execute" && ready && !plan.isEmpty()) execute(control);
    else if (op=="dismiss") { plan.clear(); if (ready) message.clear(); }
    else if (op=="preview" && ready) {
        int i=args.value("id").toInt();
        QString text="无法预览此文件";
        if (i>0 && i<items.size() && !items[i].locked && !items[i].directory()) {
            auto &e=items[i];
            int fd=safeOpen(e.path,O_RDONLY|O_NONBLOCK);
            if (fd>=0) {
                char data[4096];
                auto n=same(e,fd,"")?read(fd,data,sizeof data):-1;
                if (n>=0) text=QByteArrayView(data,n).contains('\0')?"二进制文件 · "+sizeText(e.stamp.stx_size):QString::fromUtf8(data,n);
                close(fd);
            }
        }
        return {{"previewText",text}};
    }
    auto result=page(args,control);
    QStorageInfo disk(root);
    result["total"]=disk.bytesTotal();
    result["free"]=disk.bytesAvailable();
    result["capacity"]="已用 "+sizeText(disk.bytesTotal()-disk.bytesFree())+"  ·  "+sizeText(disk.bytesAvailable())+" 可用，共 "+sizeText(disk.bytesTotal());
    result["volume"]=disk.name().isEmpty()?disk.rootPath():disk.name();
    return result;
}
