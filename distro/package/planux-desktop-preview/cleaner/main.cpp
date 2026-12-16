#include "PlanuxAppMenu.h"
#include "PlanuxFileDialogs.h"
#include "workspaces.h"
#include "PlanuxFinder.h"
#include "engine.h"
#include <QtQuick>
#include <QtConcurrent>
#include <QtDBus>

#include "media.h"

class ThumbnailProvider final : public QQuickImageProvider {
public:
    ThumbnailProvider() : QQuickImageProvider(Image,ForceAsynchronousImageLoading) {}
    QImage requestImage(const QString &id,QSize *size,const QSize &) override {
        QImage image=Media::thumbnail(id);
        // A transparent pixel leaves the file type badge in place for unsupported formats.
        if (image.isNull()) {
            image=QImage(1,1,QImage::Format_ARGB32);
            image.fill(Qt::transparent);
        }
        if (size) *size=image.size();
        return image;
    }
};

class Service final: public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap workspaceData READ workspaceData NOTIFY changed)
    Q_PROPERTY(QVariantMap data READ data NOTIFY changed)
    Q_PROPERTY(QString job READ job NOTIFY changed)
    Q_PROPERTY(QString initial READ initial CONSTANT)
    Q_PROPERTY(QString home READ home CONSTANT)
    Q_PROPERTY(QString protection READ protection NOTIFY changed)
    Q_PROPERTY(bool periodic READ periodic NOTIFY changed)
    Q_PROPERTY(QString appearance READ appearance NOTIFY changed)
    Q_PROPERTY(bool authorizing READ authorizing NOTIFY authorizationChanged)
    Q_PROPERTY(QString systemSpace READ systemSpace NOTIFY authorizationChanged)
    QProcess admin;
    QString spaceReport;
    QFutureWatcher<QVariantMap> watcher;
    std::shared_ptr<Engine> engine=std::make_shared<Engine>();
    std::shared_ptr<Control> control;
    QVariantMap last,workspaceReport;
    std::shared_ptr<Workspaces> workspaces=std::make_shared<Workspaces>();
    QString task;
    QSettings settings;
    bool notified=false;
    uint notificationId=0;
    QTimer capacityPoll;
    QFutureWatcher<QStorageInfo> volume;
    void notifyLow(qint64 available,qint64 total,const QString &capacity) {
        if (available<0 || total<=0) return;
        int threshold=settings.value("threshold",5).toInt();
        if (!threshold || available>=total*(threshold+2)/100) notified=false;
        if (!threshold || notified || available>=total*threshold/100) return;

                    notified=true;
                    QDBusMessage msg=QDBusMessage::createMethodCall("org.freedesktop.Notifications","/org/freedesktop/Notifications",
                        "org.freedesktop.Notifications","Notify");
                    msg<<QString("Planux Cleaner")<<uint(0)<<QString("planux-cleaner")<<QString("磁盘可用空间不足 %1%").arg(threshold)
                       <<capacity<<QStringList{"default","管理储存空间"}<<QVariantMap{}<<int(10000);
                    auto *response=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg),this);
                    connect(response,&QDBusPendingCallWatcher::finished,this,[this,response] {
                        QDBusPendingReply<uint> reply=*response;
                        if (!reply.isError()) notificationId=reply.value();
                        response->deleteLater();
                    });
    }
private slots:
    void handleAction(uint id, const QString &action) {
        if (notificationId && id==notificationId && action=="default") emit raiseRequested();
    }
public:
    bool authorizing() const { return admin.state()!=QProcess::NotRunning; }
    QString systemSpace() const { return spaceReport; }
    Q_INVOKABLE void measureSystemSpace() {
        if (authorizing()) return;
        spaceReport.clear();
        admin.start("/usr/bin/planux-admin",{"system-space"},QIODevice::ReadOnly);
        emit authorizationChanged();
    }
    Service() {
        connect(&admin,&QProcess::errorOccurred,this,[this](QProcess::ProcessError err) {
            if (err==QProcess::FailedToStart) {
                spaceReport="管理员授权组件不可用";
                emit authorizationChanged();
            }
        });
        connect(&admin,&QProcess::finished,this,[this](int exitCode,QProcess::ExitStatus state) {
            const auto result=QJsonDocument::fromJson(admin.readAllStandardOutput()).object();
            admin.readAllStandardError();
            if (exitCode || state!=QProcess::NormalExit || !result["logs"].isDouble() || !result["cache"].isDouble()) {
                spaceReport="授权已取消或统计失败，请确认账户已设置密码并具有管理员权限。";
            } else {
                auto fmt=[](qint64 bytes) { return bytes<0 ? QString("目录不可用") : QLocale().formattedDataSize(bytes); };
                spaceReport=QString("系统日志 %1   ·   系统缓存 %2").arg(fmt(result["logs"].toInteger()),fmt(result["cache"].toInteger()));
                if (result["partial"].toBool()) spaceReport+="（部分目录未统计）";
            }
            emit authorizationChanged();
        });
        connect(&volume,&QFutureWatcherBase::finished,this,[this] {
            const auto disk=volume.result();
            notifyLow(disk.bytesAvailable(),disk.bytesTotal(),disk.rootPath()+" · 可用 "+sizeText(disk.bytesAvailable()));
        });
        connect(&capacityPoll,&QTimer::timeout,this,[this] {
            if (!volume.isRunning() && task.isEmpty() && last.contains("root"))
                volume.setFuture(QtConcurrent::run([path=last["root"].toString()]{ return QStorageInfo(path); }));
        });
        capacityPoll.start(60000);
        if(settings.value("ui/background",false).toBool())background(true);
        QDBusConnection::sessionBus().connect("org.freedesktop.Notifications","/org/freedesktop/Notifications",
            "org.freedesktop.Notifications","ActionInvoked",this,SLOT(handleAction(uint,QString)));
        connect(&watcher,&QFutureWatcherBase::finished,this,[this]{
            auto result=watcher.result();
            task.clear();
            if (result.contains("opened")) { emit changed(); return; }
            if(result.contains("workspaces"))workspaceReport=result;
            else if (result.contains("external")) {
                const int id=result["id"].toInt();
                const QString path=result["path"].toString();
                if (result["external"]=="image") {
                    auto msg=QDBusMessage::createMethodCall("org.planux.ImageViewer1",
                        "/org/planux/ImageViewer","org.planux.ImageViewer1","OpenImage");
                    msg<<path;
                    task="viewer";
                    auto *reply=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg,1800),this);
                    connect(reply,&QDBusPendingCallWatcher::finished,this,[this,id,reply] {
                        QDBusPendingReply<bool> result=*reply;
                        reply->deleteLater();
                        task.clear();
                        if (result.isError() || !result.value()) submit("preview",{{"id",id},{"system",false}});
                        else emit changed();
                    });
                } else if (!QDesktopServices::openUrl(QUrl::fromLocalFile(path))) {
                    submit("preview",{{"id",id},{"system",false}});
                }
            }
            else if (result.contains("previewText")) emit preview(result["previewText"].toString(),result["image"].toString());
            else if (result.contains("dirty")) emit observed(result["dirty"].toBool());
            else if (result.contains("io")) emit ioSample(result["io"].toString(),result.value("read",-1).toDouble(),result.value("write",-1).toDouble());
            else if (result.contains("dockerNote")) emit dockerReport(result);
            else if (result.contains("selectionIds")) emit selection(result["selectionIds"].toList());
            else {
                last=result;
                if (last.contains("free")) notifyLow(last["free"].toLongLong(),last["total"].toLongLong(),last["capacity"].toString());
            }
            emit changed();
        });
    }
    ~Service(){ if(control) control->stop=true; watcher.waitForFinished(); }
    QString initial() const { return QCoreApplication::arguments().value(1); }
    QString home() const { return QDir::homePath(); }
    QString protection() const { return settings.value("protect").toString(); }
    bool periodic() const { return settings.value("periodic",false).toBool(); }
    QString appearance() const { return settings.value("appearance","system").toString(); }
    QString job() const { return task; }
    QVariantMap workspaceData() const {return workspaceReport;}
    Q_INVOKABLE QString workspacePath(const QUrl &url) const {
        if(!url.isLocalFile() || !url.host().isEmpty())return {};
        auto path=QDir::cleanPath(url.toLocalFile());
        return path.startsWith('/') && path!="/" && !path.contains(QChar::Null)?path:QString();
    }
    QVariantMap data() const { return last; }
    Q_INVOKABLE void configure(QString path,bool enabled,QString mode) {
        if (!task.isEmpty() || (!path.isEmpty() && !QDir::isAbsolutePath(path))) return;
        settings.setValue("protect",path);
        settings.setValue("periodic",enabled);
        settings.setValue("appearance",mode);
        emit changed();
    }
    // One request at a time. The worker never owns or invokes a QML object.
    Q_INVOKABLE void submit(QString op,QVariantMap args) {
        if (!task.isEmpty()) return;
        task=op;
        args["protect"]=protection();
        control=std::make_shared<Control>();
        if(op.startsWith("ws"))
            watcher.setFuture(QtConcurrent::run([worker=workspaces,op,args,c=control]{return worker->request(op,args,*c);}));
        else watcher.setFuture(QtConcurrent::run([worker=engine,op,args,c=control]{return worker->request(op,args,*c);}));
        emit changed();
    }
    Q_INVOKABLE QString caption(QString token){return Media::caption(token);}
    Q_INVOKABLE QVariant pref(QString key,QVariant fallback) const {return settings.value("ui/"+key,fallback);}
    Q_INVOKABLE void remember(QString key,QVariant value) {settings.setValue("ui/"+key,value);}
    Q_INVOKABLE bool background(bool enabled){
        const auto exe=QCoreApplication::applicationDirPath()+"/planux-maintenance";
        if(enabled&&!QFileInfo(exe).isExecutable())return false;
        settings.setValue("ui/background",enabled);settings.sync();
        if(!enabled)return true;
        if(QProcess::startDetached(exe,{}))return true;
        settings.setValue("ui/background",false);settings.sync();return false;
    }
    Q_INVOKABLE void maintenance(int threshold) {
        settings.setValue("threshold",qBound(0,threshold,25));notified=false;
    }
    Q_INVOKABLE void copyPath(QString path) {QGuiApplication::clipboard()->setText(path);}
    Q_INVOKABLE void openFile(QString path) {
        // Explicit user open only. Directory reveal always uses PlanuxFinder.
        if (path.startsWith('/') && !path.contains(QChar::Null)) QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    }
    Q_INVOKABLE QVariantList recent() {
        if (!control) return {};
        QMutexLocker guard(&control->mutex);
        return control->recent;
    }
    Q_INVOKABLE void pause(bool p){ if(control) control->paused=p; }
    Q_INVOKABLE void cancel(){ if(control) control->stop=true; }
    Q_INVOKABLE QString progress() const {
        if (!control) return {};
        auto text=QString("%1 项").arg(control->count.load());
        if (task=="scan" || task=="wsScan") text+=QString(" · %1 线程 · 复用 %2 目录 · 已分析 ").arg(control->workers.load()).arg(control->reused.load())+""+sizeText(control->bytes.load())+"  ·  推荐 "+sizeText(control->recommended.load());
        return text;
    }
signals:
    void authorizationChanged();
    void changed();
    void raiseRequested();
    void preview(QString text,QString image);
    void observed(bool dirty);
    void ioSample(QString text,double read,double write);
    void dockerReport(QVariantMap report);
    void selection(QVariantList ids);
};

int main(int argc,char **argv) {
    PlanuxFileDialogs::configure();
    QGuiApplication app(argc,argv);
    app.setOrganizationName("Planux");
    app.setApplicationName("Planux Cleaner");
    app.setDesktopFileName("planux-cleaner");
    app.setWindowIcon(QIcon(":/planux-cleaner.png"));
    Service service;
    PlanuxFinder finder;
    QQmlApplicationEngine ui;
    ui.addImageProvider("cleanerthumb",new ThumbnailProvider);
    ui.rootContext()->setContextProperty("cleaner",&service);
    ui.rootContext()->setContextProperty("planuxFinder",&finder);
    ui.load(QUrl("qrc:/Main.qml"));
    if (ui.rootObjects().isEmpty()) return 1;
    Planux::attachAppMenu(ui.rootObjects().first());
#ifdef CLEANER_CHECK_UI
    auto *window=qobject_cast<QQuickWindow*>(ui.rootObjects().first());
    int tick=0;
    QTimer capture;
    QObject::connect(&capture,&QTimer::timeout,&app,[&]{
        if (!service.job().isEmpty()) return;
        if (++tick==1) {window->setProperty("testPage",qEnvironmentVariable("CLEANER_VIEW"));window->setProperty("testVariant",qEnvironmentVariable("CLEANER_VARIANT"));}
        if(tick==2 && qEnvironmentVariable("CLEANER_VIEW")=="ws" && qEnvironmentVariableIsSet("CLEANER_SAMPLE_ROOT"))
            service.submit("wsScan",{{"paths",QStringList{qEnvironmentVariable("CLEANER_SAMPLE_ROOT")}}});
        if (tick==4) app.exit(window->grabWindow().save(qEnvironmentVariable("CLEANER_FRAME"))?0:3);
    });
    if(qEnvironmentVariableIsSet("CLEANER_FRAME")) capture.start(400);
#endif
    return app.exec();
}
#include "main.moc"
