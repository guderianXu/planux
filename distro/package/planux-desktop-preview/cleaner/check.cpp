#include "engine.h"
#include <unistd.h>
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir temp;
    if (!temp.isValid()) return 1;
    const auto h=temp.path();
    qputenv("HOME",h.toUtf8());
    qputenv("XDG_DATA_HOME",(h+"/.local/share").toUtf8());
    if (QDir::homePath()!=h) return 2;
    auto write=[](QString path){
        QDir().mkpath(QFileInfo(path).absolutePath());
        QFile f(path);
        if (!f.open(QFile::WriteOnly) || f.write("hello")!=5) qFatal("fixture");
    };
    auto thumb=h+"/.cache/thumbnails/normal/"+QString(32,'a')+".png";
    auto unknown=h+"/.cache/unknown";
    write(thumb); write(unknown); write(h+"/copy");
    QFile::link(h,h+"/cycle");
    if (link(QFile::encodeName(unknown),QFile::encodeName(h+"/alias"))) return 3;
    Control c;
    Engine engine;
    auto run=[&](QString op,QString view){ return engine.request(op,{{"view",view},{"action","clean"}},c); };
    auto scan=run("scan","smart");
    struct stat original{};
    if (stat(QFile::encodeName(unknown),&original) || scan["count"].toInt()!=1
        || !scan["skipped"].toInt() || c.bytes!=3*original.st_blocks*512) return 4;
    if (run("plan","review")["planned"].toInt()!=1) return 5;
    QFile::remove(thumb); QFile::link(unknown,thumb);
    run("execute","home");
    if (!QFileInfo(thumb).isSymLink() || !QFile::exists(unknown)) return 6;
    QFile::remove(thumb); write(thumb);
    run("scan","smart");run("plan","review");run("execute","home");
    if (QFile::exists(thumb) || !QFile::exists(unknown)) return 7;
    c.stop=true;
    if (run("scan","home")["ready"].toBool()) return 8;
    c.stop=false;
    write(h+"/second");
    write(thumb);
    auto guarded=engine.request("scan",{{"view","smart"},{"root",h},{"protect",h+"/.cache"}},c);
    if (guarded["count"].toInt()) return 9;
    auto dup=run("hash","duplicates")["rows"].toList();
    if (dup.size()!=2) return 10;
    QVariantList ids;
    for(auto r:dup) ids<<r.toMap()["id"];
    auto move=[&] {return engine.request("plan",{{"view","review"},{"from","duplicates"},{"action","move"},{"ids",ids}},c);};
    if (move()["planned"].toInt()) return 11;
    ids.removeLast();
    if (move()["planned"].toInt()!=1) return 12;
    run("execute","home");
    auto trash=run("scan","trash")["rows"].toList();
    if (trash.size()!=1 || !trash[0].toMap()["can"].toBool()) return 13;
    auto id=trash[0].toMap()["id"];
    engine.request("plan",{{"view","review"},{"action","purge"},{"ids",QVariantList{id}}},c);
    run("execute","home");
    if (run("scan","trash")["count"].toInt() || !QFile::exists(thumb)) return 14;
    if (run("page","history")["history"].toList().size()<3) return 15;
    qInfo()<<"Cleaner checks passed";
}
