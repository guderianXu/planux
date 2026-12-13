#include "engine.h"
bool Control::proceed() {
    while (paused && !stop) QThread::msleep(40);
    return !stop;
}

QVariantMap Engine::request(const QString &op,const QVariantMap &args,Control &control) {
    home=QDir::homePath();
    if(op=="suggest")return {{"selectionIds",suggest(args,control)}};
    if(op=="restore"){restore(args["job"].toString(),control);}
    if(op=="similar"&&ready){message.clear();resetQuery();matchMedia(control);}
    if (op=="bulk") {
        selectRows(args,control);
        const auto source=args.value("view").toString();
        const QString mode=source=="trash"?"purge":source=="smart"?"clean":"move";
        QSet<int> selected;
        for (const auto &v:args.value("ids").toList()) selected.insert(v.toInt());
        QVariantList selection;
        for (int i:std::as_const(sorted))
            if (!(source=="all" && items[i].directory()) && allowed(items[i],mode) && (!args.value("invert").toBool() || !selected.contains(i))) selection.append(i);
        return {{"selectionIds",selection}};
    }
    if (op=="docker") return containers(args.value("kind").toString(),args.value("token").toString());
    if (op=="io") return ioSample();
    if (op=="watch") return {{"dirty",ready && index.changed()}};
    if (op=="hash" || op=="plan" || op=="execute" || op=="dismiss") resetQuery();
    if (op=="scan" || op=="init") {
        scan(op,args,control);
    } else if (op=="hash" && ready) {
        duplicates=false;
        findDuplicates(control);
        message=control.stop?"已停止重复检测":"";
    } else if (op=="plan" && ready) {
        makePlan(args,control);
    } else if (op=="execute" && ready && !plan.isEmpty()) execute(control);
    else if (op=="dismiss") { plan.clear(); if (ready) message.clear(); }
    else if (op=="preview" && ready) {
        return preview(args.value("id").toInt(),args.value("system",true).toBool());
    }
    if(args["view"]=="history" || args["view"]=="retry")loadAudit();
    if (op=="scan" || args.value("view")=="health") reportHealth(op=="scan");
    auto result=page(args,control);
    QStorageInfo disk(root);
    result["total"]=disk.bytesTotal();
    result["free"]=disk.bytesAvailable();
    result["capacity"]="已用 "+sizeText(disk.bytesTotal()-disk.bytesFree())+"  ·  "+sizeText(disk.bytesAvailable())+" 可用，共 "+sizeText(disk.bytesTotal());
    result["volume"]=disk.name().isEmpty()?disk.rootPath():disk.name();
    return result;
}
