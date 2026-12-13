#include "workspaces.h"
#include <fcntl.h>
#include "media.h"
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
    // All samples fit in one disk block. Logical size, mtime and name
    // therefore need three distinct orderings, including across page 80.
    const QString root=h+"/sorted";
    QDir().mkpath(root);
    for (int i=0;i<83;++i) {
        QFile f(root+QString("/例 %1").arg(i,2,10,QChar('0')));
        if (!f.open(QIODevice::WriteOnly) || f.write(QByteArray(83-i,'x'))!=83-i || !f.flush()
            || !f.setFileTime(QDateTime::fromSecsSinceEpoch(1700000000+(i+1)%83),
                              QFileDevice::FileModificationTime)) return 16;
    }
    engine.request("scan",{{"view","map"},{"root",root}},c);
    QVariantList sample;
    for (const QString key:QStringList{"name","size","modified"}) {
        for (bool desc:{false,true}) {
            QVariantList sorted;
            for (int offset:{0,80}) {
                const auto result=engine.request("page",{{"view","map"},{"sort",key},
                    {"descending",desc},{"offset",offset}},c);
                sorted+=result.value("rows").toList();
            }
            if (sorted.size()!=83) return 17;
            for (int j=0;j<83;++j) {
                const int rank=desc?82-j:j;
                const int expected=key=="name"?rank:key=="size"?82-rank:(rank+82)%83;
                auto row=sorted[j].toMap();
                if (row["name"].toString().right(2).toInt()!=expected) return 18;
                if (expected==1 || expected==82) {
                    if (sample.size()<2) sample.append(row["id"]);
                    else if (!sample.contains(row["id"])) return 19;
                }
            }
        }
    }
    auto review=engine.request("plan",{{"view","review"},{"action","move"},
        {"ids",sample},{"sort","name"},{"descending",true}},c)["rows"].toList();
    if (review.size()!=2 || review.first().toMap()["name"]!="例 82") return 20;
    if (run("page","review")["rows"].toList().first().toMap()["name"]!="例 01") return 21;
    auto filtered=engine.request("page",{{"view","all"},{"search","例 0"},{"type","其他"}},c);
    if(filtered["count"].toInt()!=10) return 22;
    auto bulk=engine.request("bulk",{{"view","all"},{"search","例 0"},{"type","其他"}},c);
    if(bulk["selectionIds"].toList().size()!=10) return 23;
    auto inverted=engine.request("bulk",{{"view","all"},{"invert",true},{"ids",bulk["selectionIds"]}},c);
    if(inverted["selectionIds"].toList().size()!=73) return 24;
    auto dates=engine.request("page",{{"view","all"},{"after",1700000010},{"before",1700000020}},c);
    if(dates["count"].toInt()!=10) return 25;
    auto checkChart=[&](QString needle) {
        auto response=engine.request("page",{{"view","map"},{"search",needle},{"offset",80}},c);
        qint64 shown=0;
        for (auto &r:response["chart"].toList()) shown+=r.toMap()["bytes"].toLongLong();
        qInfo()<<"Chart bytes"<<shown<<"tiles"<<response["chart"].toList().size();
        return shown==83*original.st_blocks*512 && response["chart"].toList().size()<=49;
    };
    if(!checkChart("") || !checkChart("例 01"))return 26;
    auto incremental=[&](Control &cc){return engine.request("scan",{{"root",root},{"view","all"}},cc);};
    Control warm;
    if(incremental(warm)["count"].toInt()!=83 || !warm.reused) return 27;
    auto newPath=root+"/changed.txt";
    write(newPath);
    if(!engine.request("watch",{},c)["dirty"].toBool())return 28;
    Control changed;
    if(incremental(changed)["count"].toInt()!=84) return 29;
    QFile file(newPath);
    if(!file.resize(3145728))return 30;
    Control resized;
    incremental(resized);
    if(engine.request("page",{{"view","large"},{"largeMiB",2}},c)["count"].toInt()!=1) return 31;
    if(engine.request("page",{{"view","all"},{"min",3},{"max",4}},c)["count"].toInt()!=1) return 32;
    write(h+"/.config/Code/Cache/entry");
    write(h+"/.cache/thumbnails/normal/"+QString(32,'b')+".png");
    write(h+"/project/.git/objects/pack/data");
    write(h+"/project/sample.gguf");
    write(h+"/project/disk.vhdx");
    auto caches=run("scan","cache");
    if(caches["count"].toInt()!=3 || run("page","smart")["count"].toInt()!=2) return 33;
    auto selectedClean=engine.request("plan",{{"action","clean"},{"filtered",true},{"search","bbbb"},{"view","review"}},c);
    if(selectedClean["count"].toInt()!=1 || !selectedClean["rows"].toList().first().toMap()["name"].toString().startsWith("bbbb"))return 34;
    if(run("page","ai")["count"].toInt()!=1 || run("page","git")["count"].toInt()!=1 ||
       run("page","vhd")["count"].toInt()!=1) return 35;
    if(run("page","health")["health"].toMap()["fs"].toString().isEmpty()) return 36;
    // Use an isolated tree to exercise parallel ingestion and invalidation.
    const auto wide=h+"/wide";
    int dirs=qEnvironmentVariableIsSet("CLEANER_STRESS")?100:8;
    int files=dirs==100?1000:20;
    for(int n=0;n<dirs;++n)
        for(int k=0;k<files;++k) write(wide+"/"+QString::number(n)+"/"+QString::number(k)+".txt");
    auto sweep=[&](int count) {
        Control progress;
        QElapsedTimer timer;timer.start();
        auto result=engine.request("scan",{{"root",wide},{"view","all"}},progress);
        qInfo()<<"files"<<count<<"ms"<<timer.elapsed()<<"workers"<<progress.workers.load()<<"reused"<<progress.reused.load();
        return result["count"].toInt()==count;
    };
    if(!sweep(dirs*(files+1)) || !sweep(dirs*(files+1))) return 37;
    write(wide+"/0/new.txt");
    if(!sweep(dirs*(files+1)+1))return 38;
    Control fresh;
    Engine next;
    if(next.request("scan",{{"root",wide},{"view","all"}},fresh)["count"].toInt()!=dirs*(files+1)+1 || !fresh.reused)return 39;
    const auto testDir=h+"/media";
    QDir().mkpath(testDir);
    const auto photo=testDir+"/相册 #1 %?.png";
    QImage photoSample(320,240,QImage::Format_RGB32);
    photoSample.fill(Qt::cyan);
    if (!photoSample.save(photo)) return 40;
    Control media;
    auto page=engine.request("scan",{{"view","all"},{"root",testDir}},media);
    auto row=page["rows"].toList().value(0).toMap();
    auto token=row["thumb"].toString().section('/',-1);
    auto picture=Media::thumbnail(token);
    if (row["family"]!="image" || picture.size()!=QSize(160,120) || picture.pixelColor(0,0)!=QColor(Qt::cyan)) return 41;
    auto photoId=row["id"];
    if (engine.request("preview",{{"id",photoId}},media)["path"]!=photo ||
        !engine.request("preview",{{"id",photoId},{"system",false}},media).contains("image")) return 42;
    if (!QFile::remove(photo) || !QFile::link(unknown,photo) || !Media::thumbnail(token).isNull() ||
        engine.request("preview",{{"id",photoId}},media).contains("external")) return 43;
    if (const auto movie=qEnvironmentVariable("CLEANER_SAMPLE_MOV");!movie.isEmpty()) {
        if (!QFile::copy(movie,testDir+"/sample.mov")) return 44;
        Control video;
        auto movies=engine.request("scan",{{"view","all"},{"root",testDir},{"search","sample.mov"}},video);
        auto film=movies["rows"].toList().value(0).toMap();
        auto frame=Media::thumbnail(film["thumb"].toString().section('/',-1));
        qInfo()<<"Video thumbnail"<<frame.size();
        if (film["family"]!="video" || frame.size()!=QSize(160,120)) return 45;
    }
    const auto pairRoot=h+"/pairs";
    write(pairRoot+"/a");write(pairRoot+"/b");
    Control test;
    auto pairScan=[&](){return engine.request("scan",{{"root",pairRoot},{"view","all"}},test);};
    pairScan();
    auto pair=engine.request("hash",{{"view","duplicates"}},test)["rows"].toList();
    if(pair.size()!=2)return 46;
    auto choose=[&](){
        return engine.request("plan",{{"action","move"},{"view","review"},{"from","duplicates"},
            {"ids",QVariantList{pair.first().toMap()["id"]}}},test)["planned"].toInt();
    };
    if(choose()!=1||!QFile::remove(pair.last().toMap()["path"].toString()))return 47;
    run("execute","home");
    if(!QFile::exists(pair.first().toMap()["path"].toString()))return 48;
    write(pair.last().toMap()["path"].toString());pairScan();
    pair=engine.request("hash",{{"view","duplicates"}},test)["rows"].toList();
    if(pair.size()!=2 || choose()!=1)return 49;
    run("execute","home");
    auto audit=run("page","history")["audit"].toList();
    if(audit.isEmpty()||audit.first().toMap()["dest"].toString().isEmpty())return 50;
    auto undo=[&](){engine.request("restore",{{"job",audit.first().toMap()["job"]},{"view","history"}},test);};
    auto originalPath=pair.first().toMap()["path"].toString();
    if(QFile::exists(originalPath))return 51;
    write(originalPath);undo();
    if(!QFile::remove(originalPath))return 52;
    undo();if(!QFile::exists(originalPath))return 53;
    if(!photoSample.save(pairRoot+"/one.png")||!photoSample.save(pairRoot+"/two.png"))return 54;
    pairScan();
    if(run("similar","similar")["count"].toInt()!=2)return 55;
    write(pairRoot+"/more.txt");
    pairScan();
    if(run("page","growth")["growth"].toList().isEmpty())return 56;
    if(run("page","map")["slices"].toList().isEmpty())return 57;
    write(pairRoot+"/Cargo.toml");write(pairRoot+"/target/binary");pairScan();
    if(run("page","projects")["projects"].toList().isEmpty())return 58;
    QByteArray wav(44,0);
    wav.replace(0,4,"RIFF");wav.replace(8,8,"WAVEfmt ");wav.replace(36,4,"data");
    qToLittleEndian<quint16>(1,wav.data()+20);qToLittleEndian<quint16>(1,wav.data()+22);
    qToLittleEndian<quint16>(16,wav.data()+34);qToLittleEndian<quint32>(8000,wav.data()+24);
    for(int i=0;i<24;++i)wav+=QByteArray(1600,(i%2)?1:3);
    for(auto name:{"/a.wav","/b.wav"}){
        QFile audio(pairRoot+name);
        if(!audio.open(QIODevice::WriteOnly)||audio.write(wav)!=wav.size())return 59;
    }
    pairScan();
    if(run("similar","similar")["count"].toInt()!=4)return 60;
    auto candidate=pairRoot+"/a";
    QFile held(candidate);if(!held.open(QIODevice::ReadOnly))return 61;
    auto rowHeld=engine.request("page",{{"view","all"},{"search",candidate}},test)["rows"].toList();
    for(auto item:rowHeld)if(item.toMap()["path"]==candidate){
        auto proposal=engine.request("plan",{{"view","review"},{"action","move"},{"ids",QVariantList{item.toMap()["id"]}}},test);
        if(proposal["planned"].toInt()!=1)return 62;
        run("execute","home");
        if(!QFile::exists(candidate))return 63;
    }
    {
        Workspaces work;
        Control wc;
        auto ws=h+"/研发 #1 %?";
        auto second=h+"/second-workspace";
        auto cache=ws+"/src/__pycache__";
        auto seed=[&](const QString &path){
            struct timespec ts[2]{{1700000000,0},{1700000000,0}};
            return !utimensat(AT_FDCWD,QFile::encodeName(path),ts,0);
        };
        write(cache+"/a.pyc");
        if(!seed(cache+"/a.pyc")||!seed(cache))return 70;
        write(ws+"/train.py");write(ws+"/train.py.bak");
        write(ws+"/node_modules/example/package.json");
        write(ws+"/src/change.py");write(ws+"/src/change.py.orig");
        if(!QFile::resize(ws+"/src/change.py.orig",17))return 82;
        write(ws+"/checkpoint-200/model.safetensors");
        write(ws+"/wandb/run-1/run.log");
        write(ws+"/ignored/hidden.tmp");write(ws+"/secret/hidden.tmp");
        write(ws+"/debug_once.py");
        write(second+"/old.tmp");write(second+"/new.tmp");
        if(!seed(second+"/old.tmp"))return 71;
        write(h+"/.cache/pip/file.whl");
        auto args=QVariantMap{{"paths",QStringList{ws+"/src",second,ws,ws}},{"excluded",QStringList{ws+"/ignored"}},{"protect",ws+"/secret"}};
        auto report=work.request("wsScan",args,wc);
        if(report["summary"].toList().size()!=2)return 72;
        int tempId=-1,cacheId=-1,weightId=-1;
        bool verified=false,differ=false;
        for(auto v:report["summary"].toList()){
            auto row=v.toMap();
            if(row["path"]==ws && row["projects"].toInt()!=1)return 83;
        }
        for(auto row:report["rows"].toList()){
            auto m=row.toMap();
            QString path=m["path"].toString();
            if(path.contains("hidden.tmp")||path.contains("file.whl"))return 73;
            if(path==second+"/old.tmp"&&m["can"].toBool())tempId=m["id"].toInt();
            if(path==cache&&m["can"].toBool())cacheId=m["id"].toInt();
            if(path==ws+"/checkpoint-200"&&!m["can"].toBool())weightId=m["id"].toInt();
            if(path==ws+"/src/change.py.orig"&&m["name"]=="内容不同的备份"&&!m["can"].toBool())differ=true;
            if(path==ws+"/train.py.bak"&&m["name"]=="与原件相同的备份"&&!m["can"].toBool())verified=true;
            if(m["can"].toBool()&&path!=cache&&path!=second+"/old.tmp")return 74;
        }
        if(tempId<0||cacheId<0||weightId<0||!verified||!differ){qInfo()<<report;return 75;}
        auto review=work.request("wsPlan",{{"ids",QVariantList{tempId,weightId,tempId,cacheId}}},wc);
        if(review["count"].toInt()!=2||!review["review"].toBool())return 76;
        write(cache+"/brand-new.py");
        work.request("wsExecute",args,wc);
        if(QFileInfo::exists(second+"/old.tmp")||!QFileInfo::exists(cache+"/brand-new.py")||
            !QFileInfo::exists(ws+"/checkpoint-200/model.safetensors"))return 77;
        auto global=work.request("wsScan",{{"global",true}},wc);
        bool pip=false;
        for(auto row:global["rows"].toList()){
            QString path=row.toMap()["path"].toString();
            if(path==h+"/.cache/pip")pip=true;
            if(path.startsWith(ws)||path.startsWith(second))return 78;
        }
        if(!pip)return 79;
        auto single=work.request("wsScan",{{"paths",QVariantList{second}}},wc);
        if(single["count"].toInt()!=1||single["summary"].toList().size()!=1)return 80;
        wc.stop=true;
        if(work.request("wsScan",args,wc)["count"].toInt()!=0)return 81;
        qInfo()<<"Workspace and AI artifact checks passed";
    }
    qInfo()<<"Cleaner checks passed";
}
