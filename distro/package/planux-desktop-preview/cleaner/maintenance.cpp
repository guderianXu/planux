#include <thread>
#include "engine.h"
#include <QtDBus>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <linux/ioprio.h>

static bool deferWork(){
    auto supplies=QDir("/sys/class/power_supply").entryList(QDir::Dirs|QDir::NoDotAndDotDot);
    for(auto &s:supplies){
        QFile f("/sys/class/power_supply/"+s+"/status");
        if(f.open(QIODevice::ReadOnly)&&f.readLine().trimmed()=="Discharging")return true;
    }
    double load=0;
    if(getloadavg(&load,1)==1 && load>0.75*qMax(1,QThread::idealThreadCount()))return true;
    for(auto &p:QDir("/proc").entryList(QDir::Dirs|QDir::NoDotAndDotDot)){
        if(!p.toInt())continue;
        QFile f("/proc/"+p+"/comm");
        if(f.open(QIODevice::ReadOnly) && QList<QByteArray>{"gamescope","steam-runtime","gamemoded"}.contains(f.readLine().trimmed()))return true;
    }
    return false;
}
int main(int argc,char **argv){
    QCoreApplication app(argc,argv);
    app.setOrganizationName("Planux");app.setApplicationName("Planux Cleaner");
    const auto dir=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if(!QDir().mkpath(dir))return 1;
    QLockFile lock(dir+"/maintenance.lock");
    if(!lock.tryLock())return 0;
    QSettings prefs;
    const bool once=app.arguments().contains("--once");
    setpriority(PRIO_PROCESS,0,18);
    syscall(SYS_ioprio_set,IOPRIO_WHO_PROCESS,0,IOPRIO_PRIO_VALUE(IOPRIO_CLASS_IDLE,0));
    Engine engine;
    bool warned=false;
    qint64 last=0;
    for(;;){
        prefs.sync();
        if(!once&&!prefs.value("ui/background",false).toBool())return 0;
        const auto root=QDir::homePath();
        QStorageInfo disk(root);
        auto low=prefs.value("threshold",5).toInt();
        bool alert=low>0 && disk.bytesTotal()>0 && disk.bytesAvailable()>=0 && disk.bytesAvailable()<disk.bytesTotal()*low/100;
        if(alert&&!warned&&!once){
            auto msg=QDBusMessage::createMethodCall("org.freedesktop.Notifications","/org/freedesktop/Notifications","org.freedesktop.Notifications","Notify");
            msg<<QString("Planux Cleaner")<<uint(0)<<QString("planux-cleaner")<<QString("可用空间不足")<<sizeText(disk.bytesAvailable())<<QStringList{}<<QVariantMap{}<<10000;
            QDBusConnection::sessionBus().send(msg);
        }
        warned=alert;
        auto now=QDateTime::currentSecsSinceEpoch();
        Control poll;
        if(once || (!deferWork() && (now-last>=qBound(15,prefs.value("ui/minutes",60).toInt(),1440)*60 ||
            (now-last>300&&engine.request("watch",{},poll)["dirty"].toBool())))){
            Control c;
            c.background=true;
            c.budget=qBound(0,prefs.value("ui/budget",0).toInt(),2);
            std::atomic_bool finished=false;
            std::thread guard([&]{
                if(once)return;
                QSettings live;
                while(!finished){
                    QThread::msleep(500);
                    if(finished)break;
                    live.sync();
                    if(!live.value("ui/background",false).toBool()){c.stop=true;break;}
                    c.paused=deferWork();
                }
            });
            auto report=engine.request("scan",{{"root",root},{"view","home"},{"protect",prefs.value("protect")}},c);
            finished=true;guard.join();last=now;
            if(once)return report["ready"].toBool()?0:2;
        }
        for(int i=0;i<12;++i){
            QThread::sleep(5);prefs.sync();
            if(!prefs.value("ui/background",false).toBool())return 0;
        }
    }
}
