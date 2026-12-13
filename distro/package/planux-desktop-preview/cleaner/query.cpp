#include "media.h"
#include "engine.h"
namespace {
int valueScore(const Entry &e,qint64 now){
    qint64 age=qMax<qint64>(0,(now-e.stamp.stx_mtime.tv_sec)/86400);
    int base=e.rule.risk==0?55:e.rule.risk==1?20:0;
    return qBound(0,base+int(qMin<qint64>(20,age/5))+int(qMin<qint64>(15,e.bytes/(64*1024*1024)))+
        (now-e.stamp.stx_atime.tv_sec>=2592000?5:0)+(e.group.isEmpty()?0:5)-(age<7?15:0)-(e.rule.page=="ai"?25:0),100);
}
qint64 logicalSize(const Entry &e) {
    return e.directory()?e.bytes:qint64(e.stamp.stx_size);
}
bool matches(const Entry &e,const QString &term,const QString &type,qint64 min,qint64 max,qint64 after,qint64 before) {
    return (term.isEmpty() || e.path.contains(term,Qt::CaseInsensitive))
        && (type.isEmpty() || type==e.type)
        && logicalSize(e)>=min && (!max || logicalSize(e)<=max)
        && (!after || e.stamp.stx_mtime.tv_sec>=after)
        && (!before || e.stamp.stx_mtime.tv_sec<before);
}
}

void Engine::selectRows(const QVariantMap &args,Control &control) {
    const auto view=args.value("view").toString();
    const int parent=args.value("parent").toInt();
    auto key=args;
    for (const auto &name:{"invert","offset","ids","id","selection","full","action","from"}) key.remove(name);
    const auto now=QDateTime::currentSecsSinceEpoch();
    const QString order=args.value("sort","size").toString();
    const bool descending=args.value("descending",order!="name").toBool();
    const auto basename=[](const QString &path) {
        return QStringView(path).mid(path.lastIndexOf('/')+1);
    };
    auto compare=[&](int a,int b){
        const auto &x=items[a], &y=items[b];
        const auto &left=descending?y:x, &right=descending?x:y;
        if(order=="value" && valueScore(x,now)!=valueScore(y,now))
            return valueScore(left,now)<valueScore(right,now);
        if (order=="name") {
            int cmp=basename(left.path).compare(basename(right.path),Qt::CaseInsensitive);
            if (cmp) return cmp<0;
        } else if (order=="modified") {
            const auto &l=left.stamp.stx_mtime, &r=right.stamp.stx_mtime;
            if (l.tv_sec!=r.tv_sec) return l.tv_sec<r.tv_sec;
            if (l.tv_nsec!=r.tv_nsec) return l.tv_nsec<r.tv_nsec;
        } else if (logicalSize(left)!=logicalSize(right)) {
            return logicalSize(left)<logicalSize(right);
        }
        // Stable ties also keep page boundaries deterministic across requests.
        return x.path<y.path;
    };

    if(!patchIds.isEmpty() && queryKey==key && view=="all" && args["search"].toString().isEmpty() &&
        args["type"].toString().isEmpty() && !args["min"].toDouble() && !args["max"].toDouble() &&
        !args["before"].toDouble() && !args["after"].toDouble()){
        sorted.erase(std::remove_if(sorted.begin(),sorted.end(),[&](int i){return patchIds.contains(i);}),sorted.end());
        for(int i:std::as_const(patchIds))if(i)sorted.insert(std::lower_bound(sorted.begin(),sorted.end(),i,compare),i);
        totalMatched=items.first().bytes;patchIds.clear();return;
    }
    if (!queryKey.isEmpty() && queryKey==key && patchIds.isEmpty()) return;
    resetQuery();
    queryKey=key;
    const auto term=args.value("search").toString().trimmed();
    const auto type=args.value("type").toString();
    const auto min=qint64(args.value("min").toDouble()*1048576);
    const auto max=qint64(args.value("max").toDouble()*1048576);
    const auto after=args.value("after").toLongLong();
    const auto before=args.value("before").toLongLong();
    const auto large=qint64(args.value("largeMiB",100).toDouble()*1048576);
    auto &sizes=stats;

    auto &ids=sorted;
    totalMatched=0;
    auto &totals=categories;
    totals.clear();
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
        if (view=="large") match=!e.directory() && logicalSize(e)>=large;
        if (view=="old") match=!e.directory() && now-e.stamp.stx_mtime.tv_sec>180*86400;
        if (view=="downloads") match=QFileInfo(e.path).absolutePath()==downloads;
        if (view=="duplicates") match=duplicates && !e.group.isEmpty();
        if (view=="trash" && args.value("aged").toBool()) match=match && e.deleted && now-e.deleted>=30*86400;
        if (match && view=="dev") {
            int p=e.parent;
            while (p>0 && items[p].rule.page!="dev") p=items[p].parent;
            if (p>0) match=false;
        }
        if(view=="similar")match=similar.contains(i);
        if(view=="retry")match=failed.contains(e.path);
        if(view=="advice")match=!e.rule.page.isEmpty() && e.rule.page!="trash" && !e.locked;
        if(view=="all") match=true;
        if (match && matches(e,term,type,min,max,after,before)) ids.append(i);
    }
    // An all-files or model query can include parents and children together.
    // Sum only the outermost matches to avoid counting the same blocks twice.
    if (view=="advice" || view=="retry" || view=="all" || view=="ai" || view=="cache" || view=="junk") {
        QBitArray included(items.size());
        for (int i:std::as_const(ids)) included.setBit(i);
        for (int i:std::as_const(ids)) {
            int p=items[i].parent;
            while (p>0 && !included.testBit(p)) p=items[p].parent;
            if (p<=0) totalMatched+=items[i].bytes;
        }
    } else for (int i:std::as_const(ids)) totalMatched+=items[i].bytes;
    // Sort the complete filtered snapshot before paging. Only reorder this
    // local copy of the IDs, never the selection or the execution plan.
    std::sort(ids.begin(),ids.end(),compare);
    if (view=="duplicates") {
        // Keep copies adjacent, ranking groups by their first sorted member.
        QHash<QString,QVector<int>> groups;
        for (int i:std::as_const(ids)) groups[items[i].group].append(i);
        QVector<int> grouped;
        grouped.reserve(ids.size());
        for (int i:std::as_const(ids)) grouped+=groups.take(items[i].group);
        ids.swap(grouped);
    }
    if(view=="similar")std::stable_sort(ids.begin(),ids.end(),[&](int a,int b){return similar.value(a)<similar.value(b);});
    if (view=="map" && parent>=0 && parent<items.size()) {
        // Always use the full directory as denominator, even for a filtered page.
        auto top=ids;
        auto bySize=[&](int a,int b){return items[a].bytes>items[b].bytes;};
        int limit=qMin(qsizetype(48),top.size());
        std::partial_sort(top.begin(),top.begin()+limit,top.end(),bySize);
        qint64 other=items[parent].bytes;
        for (int i=0;i<limit;++i) {
            int id=top[i]; const auto &e=items[id];
            if (!e.bytes || (i>=8 && e.bytes<items[parent].bytes/400)) break;
            other-=e.bytes;
            chart<<QVariantMap{{"name",QFileInfo(e.path).fileName()},{"path",e.path},{"id",id},
                {"dir",e.directory()},{"type",e.type},{"bytes",e.bytes},{"size",sizeText(e.bytes)},
                {"age",int(qMax(qint64(0),now-e.stamp.stx_mtime.tv_sec)/86400)},
                {"can",allowed(e,"move")},{"rank",ids.indexOf(id)},
                {"preview",!e.directory() && !e.locked},
                {"detail",e.type+" · "+QDateTime::fromSecsSinceEpoch(e.stamp.stx_mtime.tv_sec).toString("yyyy-MM-dd hh:mm")}};
        }
        if (other>0) chart<<QVariantMap{{"name","其他项目"},{"id",-1},{"type","其他"},
            {"path","包含较小项目及被筛除的项目，点击查看完整列表"},{"bytes",other},{"size",sizeText(other)}};
    }
}

QVariantMap Engine::page(const QVariantMap &args,Control &control) {
    selectRows(args,control);
    const auto &ids=sorted;
    const auto &totals=categories;
    const auto &sizes=stats;
    const auto view=args.value("view").toString();
    const int parent=args.value("parent").toInt();
    auto sum=totalMatched;
    QVariantList rows,bar;
    for (auto i=totals.begin();i!=totals.end();++i)
        bar << QVariantMap{{"name",i.key()},{"bytes",i.value()},{"size",sizeText(i.value())}};
    const int offset=qMax(0,args.value("offset").toInt());
    const auto mode=view=="trash"?"purge":view=="smart"?"clean":"move";
    for (int n=offset;n<ids.size() && n<offset+80;++n) {
        int i=ids[n];
        auto &e=items[i];
        auto date=QDateTime::fromSecsSinceEpoch(e.stamp.stx_mtime.tv_sec);
        QString detail=e.rule.name.isEmpty()?e.type:e.rule.name;
        if(view=="duplicates")detail=e.group+" · "+QString(e.stamp.stx_mask&STATX_BTIME?"创建 ":"以修改时间代替创建 ")+QDateTime::fromSecsSinceEpoch(e.stamp.stx_mask&STATX_BTIME?e.stamp.stx_btime.tv_sec:e.stamp.stx_mtime.tv_sec).toString("yyyy-MM-dd");
        if(view=="similar")detail=similar.value(i)+" · 请人工对比";
        if(view=="advice")detail=QString("优先级 %1/100 · %2 · %3 天未改").arg(valueScore(e,QDateTime::currentSecsSinceEpoch())).arg(e.rule.name)
            .arg(qMax<qint64>(0,(QDateTime::currentSecsSinceEpoch()-e.stamp.stx_mtime.tv_sec)/86400));
        detail+=" · "+date.toString("yyyy-MM-dd hh:mm")+" 修改";
        if (e.deleted) detail+=" · "+QDateTime::fromSecsSinceEpoch(e.deleted).toString("yyyy-MM-dd hh:mm")+" 入篓";
        if (logicalSize(e)!=e.bytes) detail+=" · 占用 "+sizeText(e.bytes);
        if (view=="dev" || view=="ai" || view=="git") {
            const auto accessed=QDateTime::fromSecsSinceEpoch(e.stamp.stx_atime.tv_sec);
            detail+=" · 文件系统访问时间 "+accessed.toString("yyyy-MM-dd hh:mm");
            if (e.path.contains("/.ollama/")) detail+=" · 模型仓库可能共享数据块";
        }
        if (!e.rule.impact.isEmpty()) detail+=" · "+e.rule.impact;
        if (e.locked) detail+=" · 仅查看";
        auto row=Media::describe(e);
        row.insert(QVariantMap{{"id",i},{"name",QFileInfo(e.path).fileName()},{"path",e.path},
            {"dir",e.directory()},{"bytes",e.bytes},{"size",sizeText(e.bytes)},{"fileSize",sizeText(logicalSize(e))},{"type",e.type},
            {"modified",date.toString("yyyy-MM-dd hh:mm")},{"project",QFileInfo(e.path).absolutePath()},
            {"detail",detail},{"can",allowed(e,mode)},{"risk",e.rule.risk},
            {"preview",!e.directory() && !e.locked}});
        rows << row;
    }
    QVariantMap result{{"rows",rows},{"bar",bar},{"count",ids.size()},{"sum",sizeText(sum)},
        {"history",log},{"ready",ready},{"duplicates",duplicates},{"message",message},{"root",root},
        {"skipped",skipped},{"planned",plan.size()},{"mode",action},{"view",view}};
    result["chart"]=chart;
    if(view=="history")result["audit"]=audit;
    if(view=="growth")result["growth"]=changes.mid(0,1000);
    if(view=="projects")result["projects"]=projects;
    if(view=="map" && ready)result.insert(tree(parent));
    if(view=="map"||view=="all"){
        QVariantList branches;
        if(ready && parent>=0 && parent<items.size()){
            for(int i=parent;i>=0;i=items[i].parent)
                branches.prepend(QVariantMap{{"id",i},{"name",i?QFileInfo(items[i].path).fileName():QString("起点")}});
            for(int n:direct.value(parent))if(items[n].directory())
                branches<<QVariantMap{{"id",n},{"name","   › "+QFileInfo(items[n].path).fileName()}};
        }
        result["branches"]=branches;
    }
    result["watched"]=watchCount;
    result["indexed"]=diskIndex;
    result["health"]=health;
    QVariantMap display;
    for(auto it=sizes.begin();it!=sizes.end();++it) display[it.key()]=sizeText(it.value());
    result["sizes"]=display;
    result["recommended"]=sizeText(sizes["recommended"]);
    if (ready && parent>=0 && parent<items.size()) {
        QVariantList crumbs;
        for (int i=parent;i>=0;i=items[i].parent)
            crumbs.prepend(QVariantMap{{"id",i},{"name",i?QFileInfo(items[i].path).fileName():QString("起点")}});
        result["crumbs"]=crumbs;
        result["path"]=items[parent].path;
        result["up"]=items[parent].parent;
        result["analyzed"]=sizeText(items.first().bytes);
    }
    return result;
}
