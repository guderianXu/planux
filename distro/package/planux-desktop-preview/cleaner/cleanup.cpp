#include "files.h"
using namespace Files;
bool Engine::allowed(const Entry &e,QString mode) const {
    if (e.locked || e.path==root || e.path==home || !within(e.path,home)) return false;
    if (mode=="clean") return !e.directory() && !e.rule.risk && e.rule.page=="cache";
    if (mode=="purge") return e.rule.page=="trash" && !e.directory();
    return mode=="move" && !within(e.path,TrashStore::homeRoot()) && !within(TrashStore::homeRoot(),e.path);
}

namespace {
QString journal(){
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/operations.jsonl";
}
bool openJournal(QFile &f){
    int fd=::open(QFile::encodeName(journal()),O_WRONLY|O_APPEND|O_CREAT|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600);
    if(fd<0)return false;
    struct stat s{};
    if(fstat(fd,&s)||!S_ISREG(s.st_mode)||s.st_uid!=geteuid()||s.st_nlink!=1||
        !f.open(fd,QIODevice::WriteOnly|QIODevice::Append,QFile::AutoCloseHandle)){close(fd);return false;}
    return true;
}
bool record(QFile &f,const QJsonObject &obj){
    auto bytes=QJsonDocument(obj).toJson(QJsonDocument::Compact)+'\n';
    return f.write(bytes)==bytes.size() && f.flush();
}
QSet<QString> opened(){
    QSet<QString> out;
    QDir proc("/proc");
    for(auto &pid:proc.entryList(QDir::Dirs|QDir::NoDotAndDotDot)){
        if(!pid.toInt() || QFileInfo("/proc/"+pid).ownerId()!=geteuid())continue;
        QDir dir("/proc/"+pid+"/fd");
        for(auto &name:dir.entryList(QDir::AllEntries|QDir::System|QDir::NoDotAndDotDot)){
            auto p=QFileInfo(dir.filePath(name)).symLinkTarget();
            if(p.startsWith('/'))out.insert(p);
        }
    }
    return out;
}
}
void Engine::loadAudit(){
    audit.clear();
    int fd=safeOpen(journal(),O_RDONLY|O_NONBLOCK);
    if(fd<0)return;
    struct stat st{};
    QFile f;
    if(fstat(fd,&st)||!S_ISREG(st.st_mode)||st.st_uid!=geteuid()||st.st_nlink!=1||
        !f.open(fd,QIODevice::ReadOnly,QFile::AutoCloseHandle)){close(fd);return;}
    if(f.size()>8388608){f.seek(f.size()-8388608);f.readLine();}
    while(!f.atEnd()){
        auto obj=QJsonDocument::fromJson(f.readLine()).object();
        if(!obj.isEmpty())audit.append(obj.toVariantMap());
    }
    std::reverse(audit.begin(),audit.end());
    QSet<QString> seen,restored;
    failed.clear();
    for(auto &v:audit){
        auto row=v.toMap();
        auto path=row["path"].toString();
        if(!seen.contains(path)&&row["failed"].toBool())failed.insert(path);
        seen<<path;
        auto key=row["job"].toString()+row["dest"].toString();
        if(row["undo"].toBool())restored.insert(key);
        if(restored.contains(key)){row.remove("meta");v=row;}
    }
}
void Engine::restore(const QString &job,Control &c){
    QFile f;
    if(job.isEmpty()||!openJournal(f)){message="无法打开恢复记录";return;}
    int ok=0,skip=0;
    auto rows=audit;
    QSet<QString> restored;
    for(auto &v:rows){
        auto m=v.toMap();
        if(m["job"]!=job)continue;
        auto dest=m["dest"].toString();
        if(m["undo"].toBool()){restored.insert(dest);continue;}
        if(dest.isEmpty()||restored.contains(dest)||m["meta"].toString().isEmpty())continue;
        if(!c.proceed())break;
        auto r=TrashStore::restore(dest,m["meta"].toString());
        r.success?++ok:++skip;
        record(f,{{"path",m["path"].toString()},{"job",job},{"dest",dest},{"undo",r.success},
            {"note",r.success?QString("已恢复"):r.error},{"time",QDateTime::currentDateTime().toString(Qt::ISODate)}});
    }
    message=QString("已恢复 %1 项，跳过 %2 项，请重新扫描").arg(ok).arg(skip);
    plan.clear();resetQuery();items.clear();ready=false;duplicates=false;similar.clear();loadAudit();
}
void Engine::execute(Control &control) {
    QStorageInfo disk(root);
    qint64 before=disk.bytesAvailable(),processed=0;
    int done=0;
    QFile f;
    if(!openJournal(f)){message="无法写入操作记录，已停止清理";plan.clear();return;}
    auto job=QUuid::createUuid().toString();
    auto active=opened();
    failed.clear();
    QSet<int> unsafe;
    QSet<int> selected(plan.begin(),plan.end());
    // Check nested children, including any directory that gained a new file.
    if(std::any_of(plan.cbegin(),plan.cend(),[&](int id){return items[id].directory();}))for(int i=1;i<items.size();++i){
        int top=items[i].parent;
        while(top>0 && !selected.contains(top))top=items[top].parent;
        if(!top||unsafe.contains(top))continue;
        auto &e=items[i];
        int fd=safeOpen(e.path,O_PATH);
        if(fd<0||!same(e,fd,"")||e.locked||active.contains(e.path))unsafe.insert(top);
        if(fd>=0)close(fd);
        if(!control.proceed())break;
    }
    bool journalOk=true;
    for(int id:std::as_const(plan)){
        if(!control.proceed())break;
        ++control.count;
        auto &e=items[id];
        QString reason;
        if(!allowed(e,action)||unsafe.contains(id))reason="保护规则或目录内容发生变化";
        else if(active.contains(e.path))reason="文件正被当前用户进程占用";
        else if(witnesses.contains(e.group)){
            const auto kept=witnesses.value(e.group);
            const auto hash=digests.value(e.group);
            if(hash.isEmpty()||fingerprint(items[kept],control,false)!=hash || fingerprint(e,control,false)!=hash)
                reason="保留副本或待移除副本已变化";
        }
        auto info=QFileInfo(e.path);
        auto name=QFile::encodeName(info.fileName());
        int fd=safeOpen(info.absolutePath(),O_DIRECTORY|O_RDONLY);
        bool ok=false;
        TrashStore::Reply reply;
        if(reason.isEmpty()){
            if(fd<0||!same(e,fd,name))reason="文件身份改变或无法访问";
            else if(action=="clean"){
                auto rule=classify(e,home,QDateTime::currentSecsSinceEpoch());
                ok=rule.page=="cache" && !rule.risk && same(e,fd,name) && !unlinkat(fd,name,0);
            }else if(action=="purge")ok=(!e.deleted||deletionTime(e)==e.deleted)&&purge(e,fd,name);
            else {reply=TrashStore::trash(e.path);ok=reply.success;reason=reply.error;}
        }
        if(fd>=0)close(fd);
        if(ok){++done;processed+=e.bytes;reason=action=="move"?"已移入废纸篓":"已永久删除";}
        else{failed.insert(e.path);if(reason.isEmpty())reason="校验失败或无权限";}
        journalOk=record(f,{{"path",e.path},{"job",job},{"dest",reply.destination},{"meta",reply.metadataIdentity},
            {"failed",!ok},{"time",QDateTime::currentDateTime().toString(Qt::ISODate)},{"note",reason}});
        if(!journalOk)break;
    }
    disk.refresh();
    const auto after=disk.bytesAvailable();
    message=QString("%1 %2 项（%3） · 未完成 %4 项 · 可用空间变化 %5")
        .arg(action=="move"?"移入废纸篓":"永久删除").arg(done).arg(sizeText(processed)).arg(plan.size()-done)
        .arg(before<0||after<0?"未知":QString(after<before?"−":"+")+sizeText(qAbs(after-before)));
    if(!journalOk)message+=" · 写入记录失败，任务中止";
    log=history(root,after,message,true);
    plan.clear();items.clear();ready=duplicates=false;loadAudit();
}

void Engine::makePlan(const QVariantMap &args,Control &control) {
        plan.clear();
        message.clear();witnesses.clear();
        action=args.value("action").toString();
        if (action=="clean") {
            if (args.value("filtered").toBool()) {
                auto scope=args;scope["view"]="smart";
                selectRows(scope, control);
                plan=sorted;resetQuery();return;
            }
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
                    if (!group.isEmpty() && !ids.contains(i)) {kept.insert(group);witnesses[group]=i;}
                }
                for (int i:std::as_const(ids)) {
                    if (!kept.contains(items[i].group)) {
                        message="每组重复文件至少需要保留一份，请返回重新选择";
                        return;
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
}
