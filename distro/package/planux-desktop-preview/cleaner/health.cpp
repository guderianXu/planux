#include "engine.h"
#include "tools.h"
#include <sqlite3.h>
#include <sys/sysmacros.h>

namespace {
QString readText(const QString &file) {
    QFile f(file);
    return f.open(QFile::ReadOnly)?QString::fromUtf8(f.read(1024)).simplified():QString();
}
QString trend(sqlite3 *db,const QString &root,int days,qint64 available,const QMap<QString,qint64> &dirs) {
    sqlite3_stmt *s=nullptr;
    if (sqlite3_prepare_v2(db,"SELECT ts,free,name,bytes FROM samples WHERE root=?1 AND ts="
        "(SELECT min(ts) FROM samples WHERE root=?1 AND ts>=unixepoch()-?2 AND ts<unixepoch())",-1,&s,nullptr))
        return "趋势暂不可用";
    sqlite3_bind_text(s,1,root.toUtf8(),-1,SQLITE_TRANSIENT);
    sqlite3_bind_int(s,2,days*86400);
    qint64 before=-1,when=0;
    QMap<QString,qint64> old;
    while (sqlite3_step(s)==SQLITE_ROW) {
        when=sqlite3_column_int64(s,0);before=sqlite3_column_int64(s,1);
        old[QString::fromUtf8(reinterpret_cast<const char*>(sqlite3_column_text(s,2)))]=sqlite3_column_int64(s,3);
    }
    sqlite3_finalize(s);
    if (before<0 || available<0) return "还需更多扫描记录";
    QString result="自 "+QDateTime::fromSecsSinceEpoch(when).toString("MM-dd hh:mm")+" 起，可用空间"+
        (before>available?"减少 ":"增加 ")+sizeText(qAbs(before-available));
    QMultiMap<qint64,QString> growth;
    for (auto i=dirs.begin();i!=dirs.end();++i)
        if (!i.key().isEmpty() && i.value()>old.value(i.key())) growth.insert(i.value()-old.value(i.key()),i.key());
    int n=0;
    for(auto i=growth.end();i!=growth.begin() && n<5;++n) {
        --i;
        result+="\n"+i.value()+"   +"+sizeText(i.key());
    }
    return result;
}
}

void Engine::reportHealth(bool snapshot) {
    clock.invalidate();
    QStorageInfo disk(root);
    health.clear();
    health["fs"]=QString::fromLocal8Bit(disk.device())+" · "+QString::fromLatin1(disk.fileSystemType())+" · "+disk.rootPath();
    health["device"]="物理磁盘信息不可用";
    health["smart"]="无可用的设备或 SMART 读取权限";
    struct stat st{};
    if (!::stat(QFile::encodeName(root),&st)) {
        auto dir=QFileInfo(QString("/sys/dev/block/%1:%2").arg(major(st.st_dev)).arg(minor(st.st_dev))).canonicalFilePath();
        if (!dir.isEmpty()) {
            if (QFileInfo::exists(dir+"/partition")) dir=QFileInfo(dir).absolutePath();
            const auto node=QFileInfo(dir).fileName();
            const auto model=readText(dir+"/device/model");
            auto rot=readText(dir+"/queue/rotational");
            const bool virt=readText("/proc/version").contains("microsoft",Qt::CaseInsensitive)
                || model.contains("Virtual",Qt::CaseInsensitive) || dir.contains("/virtual/");
            health["device"]=node+" · "+model+" · "+(virt?"虚拟磁盘":rot=="0"?"非旋转设备":rot=="1"?"HDD":"介质未知");
            health["stat"]=dir+"/stat";
            auto discard=readText(dir+"/queue/discard_max_bytes");
            if(!discard.isEmpty())health["device"]=health["device"].toString()+(discard.toLongLong()>0?" · 支持块丢弃":" · 未报告 TRIM 支持");
            if (!virt && !snapshot && QFileInfo("/dev/"+node).isReadable()) {
                auto tool=QFileInfo::exists("/usr/sbin/smartctl")?"/usr/sbin/smartctl":"/usr/bin/smartctl";
                auto data=QJsonDocument::fromJson(runTool(tool,{"-a","-j","-n","standby","/dev/"+node},4000,true)).object();
                QStringList report;
                auto passed=data["smart_status"].toObject()["passed"];
                if (passed.isBool()) report<<(passed.toBool()?"SMART 检查通过":"SMART 报警，请备份");
                auto hours=data["power_on_time"].toObject()["hours"];
                if(hours.isDouble())report<<QString("通电 %1 小时").arg(hours.toInt());
                auto temp=data["temperature"].toObject()["current"];
                if (temp.isDouble()) report<<QString::number(temp.toInt())+" °C";
                const auto nvme=data["nvme_smart_health_information_log"].toObject();
                if (nvme["percentage_used"].isDouble()) report<<QString("估计剩余耐久度 %1%").arg(qMax(0,100-nvme["percentage_used"].toInt()));
                if (nvme["data_units_read"].isDouble()) report<<"累计读取 "+sizeText(nvme["data_units_read"].toDouble()*512000);
                if (nvme["data_units_written"].isDouble()) report<<"累计写入 "+sizeText(nvme["data_units_written"].toDouble()*512000);
                if (!report.isEmpty()) health["smart"]=report.join(" · ");
            }
        }
    }
    if (!ready) return;
    QMap<QString,qint64> dirs;
    dirs[""]=items.first().bytes;
    for (const auto &e:std::as_const(items)) if (e.parent==0 && e.directory()) dirs[e.path]=e.bytes;
    sqlite3 *db=nullptr;
    auto path=QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)+"/usage.sqlite";
    if (!sqlite3_open_v2(QFile::encodeName(path),&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_NOFOLLOW,nullptr)) {
        sqlite3_busy_timeout(db,500);
        sqlite3_exec(db,"CREATE TABLE IF NOT EXISTS samples(root TEXT,ts INTEGER,free INTEGER,name TEXT,bytes INTEGER,PRIMARY KEY(root,ts,name))",nullptr,nullptr,nullptr);
        const QString key=root+"\n"+QString::fromLocal8Bit(disk.device());
        if (snapshot && sqlite3_exec(db,"BEGIN IMMEDIATE",nullptr,nullptr,nullptr)==SQLITE_OK) {
            sqlite3_stmt *s=nullptr;
            bool ok=!sqlite3_prepare_v2(db,"INSERT OR REPLACE INTO samples VALUES(?,?,?,?,?)",-1,&s,nullptr);
            const auto now=QDateTime::currentSecsSinceEpoch();
            for(auto i=dirs.begin();i!=dirs.end() && ok;++i) {
                sqlite3_bind_text(s,1,key.toUtf8(),-1,SQLITE_TRANSIENT);
                sqlite3_bind_int64(s,2,now);
                sqlite3_bind_int64(s,3,disk.bytesAvailable());
                sqlite3_bind_text(s,4,i.key().toUtf8(),-1,SQLITE_TRANSIENT);
                sqlite3_bind_int64(s,5,i.value());
                ok=sqlite3_step(s)==SQLITE_DONE;
                sqlite3_reset(s);
            }
            sqlite3_finalize(s);
            sqlite3_exec(db,ok?"DELETE FROM samples WHERE ts<unixepoch()-2678400;COMMIT":"ROLLBACK",nullptr,nullptr,nullptr);
        }
        sqlite3_stmt *series=nullptr;
        health["forecast"]="至少需要跨越 72 小时的 4 个日期样本";
        if(!sqlite3_prepare_v2(db,"SELECT avg(ts),avg(free) FROM samples WHERE root=? AND name='' AND free>=0 AND ts>=unixepoch()-2592000 GROUP BY ts/86400 ORDER BY 1",-1,&series,nullptr)){
            sqlite3_bind_text(series,1,key.toUtf8(),-1,SQLITE_TRANSIENT);
            double x=0,y=0,xx=0,xy=0,start=0,t=0;
            int n=0;
            while(sqlite3_step(series)==SQLITE_ROW){
                if(!n)start=sqlite3_column_double(series,0);
                t=(sqlite3_column_double(series,0)-start)/86400;
                double bytes=sqlite3_column_double(series,1);
                ++n;x+=t;y+=bytes;xx+=t*t;xy+=t*bytes;
            }
            if(n>=4 && t>=3 && n*xx>x*x){
                double growth=(x*y-n*xy)/(n*xx-x*x);
                health["forecast"]=growth>1 && disk.bytesAvailable()>=0?
                    QString("近 %1 个采样日平均每天增加 %2，按此趋势约剩 %3 天").arg(n).arg(sizeText(growth)).arg(qint64(double(disk.bytesAvailable())/growth)):
                    QString("未观察到持续占用增长");
            }
        }
        sqlite3_finalize(series);
        for(int days:{7,30}) health[QString::number(days)]=trend(db,key,days,disk.bytesAvailable(),dirs);
    }
    sqlite3_close(db);
}

// Linux block statistics report sectors of 512 bytes, independent of hardware block size.
QVariantMap Engine::ioSample() {
    if (health.value("stat").toString().isEmpty()) return {{"io","此挂载点未提供块设备计数器"}};
    auto fields=readText(health.value("stat").toString()).split(' ');
    double read=-1,write=-1;
    QString text="实时读写数据不可用";
    if (fields.size()>=7) {
        qint64 r=fields[2].toLongLong()*512,w=fields[6].toLongLong()*512;
        text="正在采样…";
        if (clock.isValid() && clock.elapsed()>0 && r>=lastRead && w>=lastWrite) {
            const double dt=clock.elapsed()/1000.;
            read=(r-lastRead)/dt;write=(w-lastWrite)/dt;
            text="读取 "+sizeText((r-lastRead)/dt)+"/s   ·   写入 "+sizeText((w-lastWrite)/dt)+"/s";
        }
        lastRead=r;lastWrite=w;clock.start();
    }
    if (read<0) return {{"io",text}};
    return {{"io",text},{"read",read},{"write",write}};
}
