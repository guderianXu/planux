#include "files.h"
#include <QtConcurrent>
using namespace Files;

namespace {
struct Batch {
    QVector<Entry> children;
    QByteArray names;
    bool complete=true, reused=false, cached=false;
    int skipped=0;
};

bool memoryLow() {
    QFile f("/proc/meminfo");
    if (f.open(QIODevice::ReadOnly)) {
        for (auto line:f.read(2048).split('\n'))
            if (line.startsWith("MemAvailable:")) return line.simplified().split(' ').value(1).toLongLong()<196608;
    }
    return false;
}

// Each task owns one directory descriptor. No worker mutates the published
// snapshot, inode set, notification stream or SQLite connection.
Batch readFolder(Entry dir, bool cached, QByteArray names,Control *c) {
    Batch b;
    int fd=safeOpen(dir.path,O_RDONLY|O_DIRECTORY);
    if (fd<0 || !same(dir,fd,"")) {
        if (fd>=0) close(fd);
        b.skipped=1; b.complete=false; return b;
    }
    DIR *stream=fdopendir(fd);
    if (!stream) { close(fd); b.skipped=1; b.complete=false; return b; }
    auto add=[&](const QByteArray &name) {
        if (name=="." || name==".." || name.isEmpty() || name.contains('/')) return;
        Entry e;
        e.path=QDir(dir.path).filePath(QFile::decodeName(name));
        auto &s=e.stamp;
        if (QFile::encodeName(QFile::decodeName(name))!=name || !inspect(fd,name,s)
            || s.stx_mnt_id!=dir.stamp.stx_mnt_id || !(S_ISDIR(s.stx_mode)||S_ISREG(s.stx_mode))) {
            ++b.skipped;
            if (!S_ISLNK(s.stx_mode)) b.complete=false;
            else {
                // Report only provably broken sibling links. Never resolve or
                // traverse symlink targets outside the pinned directory.
                char dest[4096];
                ssize_t n=readlinkat(fd,name,dest,sizeof(dest));
                if (n>0 && n<ssize_t(sizeof dest)) {
                    QByteArray target(dest,n);
                    struct statx state{};
                    if (!target.contains('/') && !inspect(fd,target,state) && errno==ENOENT) {
                        e.rule={"junk","失效符号链接","仅展示，不跟随或删除链接"};
                        e.type="链接";e.locked=true;
                        b.children.append(std::move(e));
                    }
                }
            }
            return;
        }
        if (!e.directory()) e.bytes=qint64(s.stx_blocks)*512;
        e.type=e.directory()?"目录":category(e.path);
        b.children.append(std::move(e));
        if (b.children.size()%8192==0 && memoryLow()) c->stop=true;
    };
    b.cached=cached;
    if (cached) {
        // Even names from a previous session require fresh, no-follow statx.
        for (const auto &name:names.split('\0')) {
            if (!c->proceed()) break;
            add(name);
        }
    } else while (c->proceed()) {
        errno=0;
        auto *de=readdir(stream);
        if (!de) { if (errno) {++b.skipped;b.complete=false;} break; }
        QByteArray name(de->d_name);
        if (name=="." || name=="..") continue;
        if (b.names.size()<=8388608) {b.names+=name;b.names+='\0';}
        add(name);
    }
    if (!same(dir,fd,"")) b.complete=false;
    closedir(stream);
    return b;
}
}

bool Engine::walk(int fd,Control &control) {
    close(fd);
    const QString data=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    const QString trash=TrashStore::homeRoot();
    const QStringList guards={home+"/.ssh",home+"/.gnupg",home+"/.pki",home+"/.local/share/keyrings",
        TrashStore::ledgerRoot(),data,protection};
    QSet<quint64> links;
    const auto now=QDateTime::currentSecsSinceEpoch();
    QElapsedTimer budget;
    budget.start();
    QHash<QString,int> old;
    QVector<QPair<int,int>> ranges(previous.size());
    // Siblings are contiguous. Only reuse a complete, continuously watched
    // directory. Hard links are deduplicated afresh across all batches.
    for (int i=0;i<previous.size();++i) {
        auto &e=previous[i];
        if (e.directory() && e.complete) old.insert(e.path,i);
        if (i) {
            auto &range=ranges[e.parent];
            if (!range.first) range.first=i;
            range.second=i+1;
        }
    }
    QThreadPool pool;
    int parallel=qBound(1,QThread::idealThreadCount()/2,4);
    auto fsType=QStorageInfo(root).fileSystemType();
    if (fsType=="9p"||fsType=="cifs"||fsType.startsWith("nfs")) parallel=2;
    QFile rotational("/sys/class/block/"+QFileInfo(QString::fromLocal8Bit(QStorageInfo(root).device())).fileName()+"/queue/rotational");
    if(!QFileInfo::exists("/proc/sys/fs/binfmt_misc/WSLInterop") && rotational.open(QIODevice::ReadOnly)&&rotational.read(4).trimmed()=="1")parallel=1;
    control.workers=parallel;
    if(control.background)parallel=qMin(parallel,control.budget==2?2:1);
    pool.setMaxThreadCount(parallel);
    QVector<int> queue{0};
    for (int pos=0;pos<queue.size() && control.proceed();) {
        if(control.background){QThread::msleep(5-2*control.budget);if(control.count>150000+control.budget*175000){control.stop=true;break;}}
        if (pos==0 || budget.elapsed()>150) {
            if (memoryLow()) { control.stop=true; message="可用内存不足，请缩小扫描范围";break; }
            budget.restart();
        }
        int end=qMin(qsizetype(pos+parallel),queue.size());
        QHash<int,QFuture<Batch>> tasks;
        QHash<int,int> reuse;
        for (int j=pos;j<end;++j) {
            auto &dir=items[queue[j]];
            int prior=old.value(dir.path,-1);
            // The parent listing can be unchanged while a child gained files.
            // Refresh its directory stamp before testing or reading that batch.
            if (prior>=0 && !index.reusable(dir.path)) {
                int current=safeOpen(dir.path,O_DIRECTORY|O_RDONLY);
                struct statx fresh{};
                if (current>=0) {
                    if (inspect(current,"",fresh) && fresh.stx_mnt_id==dir.stamp.stx_mnt_id
                        && fresh.stx_ino==dir.stamp.stx_ino) dir.stamp=fresh;
                    close(current);
                }
            }
            if (prior>=0 && index.reusable(dir.path)) {
                const auto &s=previous[prior].stamp;
                if (s.stx_ino==dir.stamp.stx_ino && s.stx_mnt_id==dir.stamp.stx_mnt_id &&
                    s.stx_ctime.tv_sec==dir.stamp.stx_ctime.tv_sec && s.stx_ctime.tv_nsec==dir.stamp.stx_ctime.tv_nsec) {
                    reuse.insert(j,prior);continue;
                }
            }
            if (!workspace && !within(dir.path,data)) index.watch(dir.path);
            QByteArray names;
            bool cached=!rebuild && prior<0 && !within(dir.path,data) && index.names(dir.path,dir.stamp,names);
            tasks.insert(j,QtConcurrent::run(&pool,readFolder,dir,cached,names,&control));
        }
        for (;pos<end && control.proceed();++pos) {
            int id=queue[pos];
            Batch batch;
            if (reuse.contains(pos)) {
                auto range=ranges[reuse[pos]];
                for (int n=range.first;n<range.second;++n) batch.children.append(std::move(previous[n]));
                batch.reused=true;
            } else batch=tasks[pos].takeResult();
            if (batch.cached || batch.reused) ++control.reused;
            else if (batch.complete && !batch.skipped && !within(items[id].path,data) && !control.stop)
                index.store(items[id].path,items[id].stamp,batch.names);
            items[id].complete=batch.complete && !batch.skipped;
            items[id].locked |= !batch.complete;
            skipped+=batch.skipped;
            for (auto &e:batch.children) {
                if (!control.proceed()) break;
                if(workspace){
                    if(!included.isEmpty() && std::none_of(included.cbegin(),included.cend(),
                       [&](const QString &p){return within(e.path,p)||within(p,e.path);}))continue;
                    if(excluded.contains(e.path)||within(e.path,trash)||within(e.path,data)){
                        items[id].locked=true;
                        items[id].complete=false;
                        ++skipped;
                        continue;
                    }
                }
                e.parent=id;
                if (S_ISLNK(e.stamp.stx_mode)) {items.append(std::move(e));++control.count;continue;}
                e.group.clear();
                // Plain files with no time-dependent rule keep their validated
                // classification. Protection changes always rebuild the snapshot.
                const bool stable=batch.reused && !e.directory() && e.stamp.stx_nlink==1 && e.rule.page.isEmpty()
                    && !e.path.contains("/.cache/") && !e.path.contains("/.local/state/")
                    && !e.path.contains("/Downloads/") && !within(e.path,trash)
                    && !e.path.startsWith("/tmp/") && !e.path.startsWith("/var/");
                if (stable) {
                    control.bytes+=e.bytes;
                    ++control.count;
                    items.append(std::move(e));
                    continue;
                }
                e.locked=false; e.deleted=0;
                auto &s=e.stamp;
                if (!e.directory() && s.stx_nlink>1) {
                    items[id].complete=false;
                    if (links.contains(s.stx_ino)) continue;
                    links.insert(s.stx_ino); e.locked=true;
                }
                e.locked |= !within(e.path,home) || e.path==home || s.stx_uid!=geteuid();
                for (const auto &g:guards) if (within(e.path,g) || within(g,e.path)) e.locked=true;
                e.rule=classify(e,home,now);
                if (e.rule.risk==0 && e.rule.name!="图片缩略图" && now-s.stx_mtime.tv_sec<86400) {
                    e.rule.risk=1; e.rule.impact="最近 24 小时有更新，暂不推荐清理";
                }
                if (within(e.path,trash)) {
                    if (e.rule.page=="trash") e.deleted=deletionTime(e);
                    else {e.locked=true;e.rule={};}
                }
                if (e.rule.page=="container" || e.rule.page=="residue" || e.rule.page=="git" || e.rule.page=="vhd" ||
                    within(e.path,home+"/.local/share/docker") || within(e.path,home+"/.local/share/containers")
                    || within(e.path,"/var/lib/docker") || e.path.contains("/.git/")) e.locked=true;
                if (e.directory()) {
                    e.bytes=0;
                    if (within(e.path,data)) {items[id].complete=false;continue;}
                    if (e.path.count('/')-root.count('/')<160) queue.append(items.size());
                    else {e.locked=true; e.complete=false; ++skipped;}
                } else {
                    control.bytes+=e.bytes;
                    if (allowed(e,"clean")) control.recommended+=e.bytes;
                }
                ++control.count;
                if (control.count<10 || control.count%512==0) {
                    QMutexLocker lock(&control.mutex);
                    control.recent.prepend(e.path);
                    if (control.recent.size()>6) control.recent.removeLast();
                }
                items.append(std::move(e));
            }
        }
    }
    pool.waitForDone();
    for (int i=items.size()-1;i>0;--i) {
        auto &e=items[i],&parent=items[e.parent];
        parent.bytes+=e.bytes;
        if (!e.complete) parent.locked=true;
        if (e.locked && (e.directory() || e.rule.page=="vhd" || e.stamp.stx_uid!=geteuid())) parent.locked=true;
        if (e.directory() && !e.bytes && e.complete && e.rule.page.isEmpty() && !within(e.path,trash)
            && QDir(e.path).isEmpty(QDir::AllEntries|QDir::Hidden|QDir::System|QDir::NoDotAndDotDot))
            e.rule={"junk","空目录","可能用于保留项目结构，请核实",2};
    }
    index.finish(!control.stop);
    watchCount=index.watched();diskIndex=index.persistent();
    previous.clear();
    return !control.stop;
}

void Engine::scan(const QString &op,const QVariantMap &args,Control &control) {
        root=QDir::cleanPath(args.value("root",home).toString());
        auto priorGuard=protection;
        protection=QDir::cleanPath(args.value("protect").toString());
        if (protection==".") protection.clear();
        rebuild=args.value("full").toBool() || priorGuard!=protection;
        if(op=="scan" && !control.stop && !rebuild && root==lastRoot && ready && incremental(control))return;
        similar.clear();witnesses.clear();digests.clear();fast=false;
        if (root==lastRoot && !rebuild && ready && !fastAppended) previous=std::move(items); else previous.clear();
        fastAppended=false;lastRoot=root;resetQuery();
        items.clear(); plan.clear(); ready=duplicates=false; skipped=0; message.clear();
        if (op=="scan") {
            if(rebuild)index.invalidate();
            index.begin(root);
        }
        int fd=QDir::isAbsolutePath(root)?safeOpen(root,O_RDONLY|O_DIRECTORY):-1;
        Entry top;
        top.path=root;
        top.locked=true;
        struct statfs fs{};
        const QSet<long> virtualFs={PROC_SUPER_MAGIC,SYSFS_MAGIC,CGROUP2_SUPER_MAGIC,DEBUGFS_MAGIC,DEVPTS_SUPER_MAGIC,TRACEFS_MAGIC};
        if (fd<0 || within(root,"/proc") || within(root,"/sys") || within(root,"/dev") ||
            !inspect(fd,"",top.stamp) || fstatfs(fd,&fs) || virtualFs.contains(fs.f_type)) {
            if (op=="scan") index.finish(false);
            message="无法安全读取此目录，请检查路径、权限和文件系统";
            if (fd>=0) close(fd);
            return;
        }
        if (op=="scan") {
            items.append(top);
            walk(fd,control);
            ready=!control.stop;
            if (!ready) { items.clear(); if (message.isEmpty()) message="扫描已停止，未更改文件"; }
        } else close(fd);
        lastScan=QDateTime::currentSecsSinceEpoch();
        if(workspace)return;
        if(ready || op=="init")snapshot(ready);
        log=history(root,QStorageInfo(root).bytesAvailable(),"已分析 "+sizeText(control.bytes.load()),ready);
}

// Only complete local trees with continuous notification coverage qualify.
// Additions and edits are staged before touching the live snapshot.
bool Engine::incremental(Control &control){
    auto now=QDateTime::currentSecsSinceEpoch();
    if(!fast || now-lastScan>=300 || now<lastScan || duplicates || !similar.isEmpty())return false;
    auto dirty=index.changes();
    if(!index.valid()||dirty.size()>24 || !index.reusable(root) && !dirty.contains(root))return false;
    QHash<int,Entry> updates;
    QSet<int> changed;
    int next=items.size();
    auto retry=qScopeGuard([&]{index.invalidate();});
    index.ack();
    for(const auto &path:dirty){
        int id=folders.value(path,-1);
        if(id<0 || !items[id].complete || !items[id].rule.page.isEmpty())return false;
        auto dir=items[id];
        int fd=safeOpen(path,O_DIRECTORY|O_RDONLY);
        if(fd<0)return false;
        auto old=dir.stamp;
        bool valid=inspect(fd,"",dir.stamp) && old.stx_ino==dir.stamp.stx_ino &&
            old.stx_mnt_id==dir.stamp.stx_mnt_id && old.stx_mode==dir.stamp.stx_mode && old.stx_uid==dir.stamp.stx_uid;
        close(fd);
        if(!valid)return false;
        auto batch=readFolder(dir,false,{},&control);
        if(!batch.complete||batch.skipped||control.stop)return false;
        if(id && items[id].directory() && !items[id].bytes && batch.children.isEmpty())return false;
        QHash<QString,int> existing;
        for(int n:direct.value(id))existing[items[n].path]=n;
        updates[id]=dir;
        for(auto &e:batch.children){
            int n=existing.value(e.path,-1);
            existing.remove(e.path);
            if(e.directory()){
                if(n<0||!items[n].directory()||items[n].stamp.stx_ino!=e.stamp.stx_ino)return false;
                continue;
            }
            if(e.stamp.stx_nlink!=1||e.stamp.stx_uid!=geteuid()||!within(e.path,home)||
                within(e.path,protection)||within(e.path,TrashStore::homeRoot())||e.path.contains("/.")||
                e.path.endsWith("/Cargo.toml")||e.path.endsWith("/CMakeCache.txt")||e.path.endsWith("/pyvenv.cfg"))return false;
            if(n<0 && QStringList{"package.json","Cargo.toml","Makefile","go.mod","pyproject.toml","pom.xml","build.gradle","CMakeLists.txt","build.ninja","requirements.txt","Config.in","AndroidManifest.xml"}.contains(QFileInfo(e.path).fileName()))return false;
            if(n>=0){
                const auto &a=items[n];
                if(a.directory()||a.locked||!a.rule.page.isEmpty())return false;
                if(a.stamp.stx_ino==e.stamp.stx_ino && a.stamp.stx_ctime.tv_sec==e.stamp.stx_ctime.tv_sec &&
                   a.stamp.stx_ctime.tv_nsec==e.stamp.stx_ctime.tv_nsec)continue;
            }else n=next++;
            e.parent=id;e.rule=classify(e,home,now);
            if(!e.rule.page.isEmpty())return false;
            updates[n]=e;
        }
        if(!existing.isEmpty())return false;
    }
    plan.clear();message.clear();
    if(!dirty.isEmpty()){
        auto keys=updates.keys();std::sort(keys.begin(),keys.end());
        for(int n:keys){
            auto e=updates.value(n);
            auto delta=e.bytes-(n<items.size()?items[n].bytes:0);
            if(n==items.size()){fastAppended=true;items<<e;direct[e.parent]<<n;}else items[n]=e;
            changed<<n;
            if(!e.directory())for(int p=e.parent;p>=0;p=items[p].parent){items[p].bytes+=delta;changed<<p;}
        }
        if(changed.size()<100)patchIds=changed;else resetQuery();snapshot(true,&changed);
    }else changes.clear();
    retry.dismiss();
    control.reused=folders.size()-dirty.size();control.count=items.size()-1;control.bytes=items.first().bytes;
    return true;
}
