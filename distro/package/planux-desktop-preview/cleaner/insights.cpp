#include "files.h"
#include <sqlite3.h>

static QString projectType(const QString &name){
    static const QHash<QString,QString> markers{
        {"package.json","Node.js"},{"Cargo.toml","Rust"},{"go.mod","Go"},{"pom.xml","Maven"},
        {"build.gradle","Gradle"},{"build.gradle.kts","Gradle"},{"pyproject.toml","Python"},
        {"requirements.txt","Python"},{"CMakeLists.txt","CMake"},{"Makefile","Make"},
        {"build.ninja","Ninja"},{"Config.in","Kconfig"},{"oe-init-build-env","Yocto"},
        {"buildroot","Buildroot"},{"AndroidManifest.xml","Android"},{".git","Git"}};
    return markers.value(name);
}

void Engine::snapshot(bool write,const QSet<int>*delta){
    changes.clear();
    if(!delta){
        folders.clear();direct.clear();projects.clear();
        auto fs=QStorageInfo(root).fileSystemType();
        fast=write && (fs=="ext4"||fs=="btrfs"||fs=="xfs"||fs=="tmpfs"||fs=="overlay");
        QMap<int,QStringList> markers;
        QHash<int,QStringList> components;
        for(int i=0;i<items.size();++i){
            const auto &e=items[i];
            if(e.directory()){
                folders[e.path]=i;
                if(!index.reusable(e.path))fast=false;
            }
            if(i)direct[e.parent]<<i;
            if(!e.directory() && !e.path.endsWith("Makefile") && !e.path.endsWith("CMakeLists.txt") &&
               !e.path.endsWith("requirements.txt") && !e.path.endsWith("oe-init-build-env") &&
               (e.path.endsWith(".txt") || e.path.endsWith(".jpg") || e.path.endsWith(".png")))continue;
            auto type=projectType(QStringView(e.path).mid(e.path.lastIndexOf('/')+1).toString());
            if(i&&!type.isEmpty())markers[e.parent]<<type;
        }
        static const QSet<QString> wanted{"dev","git","ai","container","vhd"};
        for(int i=1;i<items.size();++i){
            auto &e=items[i];
            if(!wanted.contains(e.rule.page))continue;
            int p=e.parent;
            while(p>0&&!markers.contains(p)&&!wanted.contains(items[p].rule.page))p=items[p].parent;
            if(wanted.contains(items[p].rule.page))continue;
            if(!markers.contains(p)){p=e.parent;markers[p]<<"工具缓存";}
            components[p]<<e.rule.name+"  "+sizeText(e.bytes);
        }
        for(auto it=markers.begin();it!=markers.end();++it){
            auto &e=items[it.key()];
            auto names=it.value();names.removeDuplicates();
            if(names.contains("Kconfig")&&names.contains("Make")&&QFileInfo::exists(e.path+"/package/busybox"))names<<"Buildroot";
            projects<<QVariantMap{{"id",it.key()},{"title",names.join(" / ")},{"path",e.path},
                {"size",sizeText(e.bytes)},{"info",components.value(it.key()).mid(0,12).join("  ·  ")}};
        }
    }else{
        for(auto &entry:projects){
            auto m=entry.toMap();m["size"]=sizeText(items[m["id"].toInt()].bytes);entry=m;
        }
    }
    const auto dir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(dir.isEmpty()||!QDir().mkpath(dir))return;
    sqlite3 *db=nullptr;
    auto name=dir+"/snapshots.sqlite";
    if(sqlite3_open_v2(QFile::encodeName(name),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_NOFOLLOW,nullptr)){
        sqlite3_close(db);return;
    }
    QFile::setPermissions(name,QFile::ReadOwner|QFile::WriteOwner);
    auto cleanup=qScopeGuard([&]{sqlite3_close(db);});
    auto sql=[&](const char*q){return sqlite3_exec(db,q,nullptr,nullptr,nullptr)==SQLITE_OK;};
    if(!sql("CREATE TABLE IF NOT EXISTS files(root TEXT,path TEXT,bytes INTEGER,logical INTEGER,mtime INTEGER,ino INTEGER,kind TEXT,metadata BLOB,PRIMARY KEY(root,path)) WITHOUT ROWID;"
            "CREATE TABLE IF NOT EXISTS totals(root TEXT PRIMARY KEY,bytes INTEGER,ts INTEGER);"))return;
    auto statement=[&](const char *q){
        sqlite3_stmt *s=nullptr;
        if(sqlite3_prepare_v2(db,q,-1,&s,nullptr))return s;
        sqlite3_bind_text(s,1,root.toUtf8(),-1,SQLITE_TRANSIENT);
        return s;
    };
    auto prior=statement("SELECT bytes,ts FROM totals WHERE root=?");
    bool baseline=prior && sqlite3_step(prior)==SQLITE_ROW;
    if(baseline && !write)message=QString("上次扫描 %1 · 已分析 %2，重新扫描可查看最新结果")
        .arg(QDateTime::fromSecsSinceEpoch(sqlite3_column_int64(prior,1)).toString("MM-dd hh:mm"),sizeText(sqlite3_column_int64(prior,0)));
    sqlite3_finalize(prior);
    if(!write || !sql("BEGIN IMMEDIATE"))return;
    auto rollback=qScopeGuard([&]{sql("ROLLBACK");});
    auto put=statement("INSERT OR REPLACE INTO files VALUES(?,?,?,?,?,?,?,?)");
    auto old=statement("SELECT bytes FROM files WHERE root=? AND path=?");
    auto finish=qScopeGuard([&]{sqlite3_finalize(old);sqlite3_finalize(put);});
    if(!old||!put)return;
    if(!delta && baseline && !sql("CREATE TEMP TABLE visited(path TEXT PRIMARY KEY) WITHOUT ROWID"))return;
    sqlite3_stmt *seen=nullptr;
    if(!delta && baseline && sqlite3_prepare_v2(db,"INSERT INTO visited VALUES(?)",-1,&seen,nullptr))return;
    auto closeSeen=qScopeGuard([&]{sqlite3_finalize(seen);});
    auto save=[&](int i){
        const auto &e=items[i];auto path=e.path.toUtf8();
        if(seen){
            sqlite3_bind_text(seen,1,path,-1,SQLITE_TRANSIENT);
            if(sqlite3_step(seen)!=SQLITE_DONE)return false;
            sqlite3_reset(seen);
        }
        if(baseline&&!e.directory()){
            sqlite3_bind_text(old,2,path,-1,SQLITE_TRANSIENT);
            auto rc=sqlite3_step(old);
            auto diff=e.bytes-(rc==SQLITE_ROW?sqlite3_column_int64(old,0):0);
            if(diff||rc==SQLITE_DONE)changes<<QVariantMap{{"path",e.path},{"delta",diff},
                {"label",QString(rc==SQLITE_DONE?"新增 ":diff>0?"增加 ":"减少 ")+sizeText(qAbs(diff))}};
            sqlite3_reset(old);
        }
        sqlite3_bind_text(put,2,path,-1,SQLITE_TRANSIENT);
        sqlite3_bind_int64(put,3,e.bytes);sqlite3_bind_int64(put,4,e.stamp.stx_size);
        sqlite3_bind_int64(put,5,e.stamp.stx_mtime.tv_sec);sqlite3_bind_int64(put,6,e.stamp.stx_ino);
        sqlite3_bind_text(put,7,e.directory()?"dir":"file",-1,SQLITE_STATIC);
        sqlite3_bind_blob(put,8,&e.stamp,sizeof e.stamp,SQLITE_TRANSIENT);
        bool ok=sqlite3_step(put)==SQLITE_DONE;sqlite3_reset(put);return ok;
    };
    if(delta){
        for(int i:*delta)if(!save(i))return;
    }else{
        for(int i=0;i<items.size();++i)if(!save(i))return;
        if(baseline){
        auto missing=statement("SELECT path,bytes FROM files WHERE root=? AND kind='file' AND path NOT IN visited");
        if(!missing)return;
        while(sqlite3_step(missing)==SQLITE_ROW){
            auto bytes=sqlite3_column_int64(missing,1);
            changes<<QVariantMap{{"path",QString::fromUtf8((const char*)sqlite3_column_text(missing,0))},{"delta",-bytes},{"label","本次未见 "+sizeText(bytes)}};
        }
        sqlite3_finalize(missing);
        auto remove=statement("DELETE FROM files WHERE root=? AND path NOT IN visited");
        if(!remove)return;
        auto rc=sqlite3_step(remove);sqlite3_finalize(remove);if(rc!=SQLITE_DONE)return;
        }
    }
    auto sum=statement("INSERT OR REPLACE INTO totals VALUES(?,?,unixepoch())");
    if(!sum)return;
    sqlite3_bind_int64(sum,2,items.first().bytes);
    auto rc=sqlite3_step(sum);sqlite3_finalize(sum);
    if(rc!=SQLITE_DONE || !sql("COMMIT"))return;
    rollback.dismiss();
    if(!delta)sql("DELETE FROM files WHERE root IN (SELECT root FROM totals WHERE ts<unixepoch()-2592000);DELETE FROM totals WHERE ts<unixepoch()-2592000;");
    std::sort(changes.begin(),changes.end(),[](const QVariant&a,const QVariant&b){
        return qAbs(a.toMap()["delta"].toLongLong())>qAbs(b.toMap()["delta"].toLongLong());});
}

QVariantMap Engine::tree(int parent){
    QVariantList slices;
    if(parent<0||parent>=items.size())return {};
    std::function<void(int,int,double,double)> add=[&](int id,int depth,double start,double span){
        if(depth>=4 || !items[id].bytes)return;
        double cursor=start;
        for(int i:direct.value(id)){
            const auto &e=items[i];
            double width=span*double(e.bytes)/items[id].bytes;
            if(width>=0.003){
                slices<<QVariantMap{{"id",i},{"depth",depth},{"start",cursor},{"span",width},
                    {"path",e.path},{"size",sizeText(e.bytes)},{"dir",e.directory()}};
                if(e.directory())add(i,depth+1,cursor,width);
            }
            cursor+=width;
        }
    };
    add(parent,0,0,1);
    return {{"slices",slices}};
}
