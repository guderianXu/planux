#include "engine.h"
#include <QtQuick>
#include <QtConcurrent>
#include <QtDBus>

class Service final: public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantMap data READ data NOTIFY changed)
    Q_PROPERTY(QString job READ job NOTIFY changed)
    Q_PROPERTY(QString initial READ initial CONSTANT)
    Q_PROPERTY(QString home READ home CONSTANT)
    Q_PROPERTY(QString protection READ protection NOTIFY changed)
    Q_PROPERTY(bool periodic READ periodic NOTIFY changed)
    Q_PROPERTY(QString appearance READ appearance NOTIFY changed)
    QFutureWatcher<QVariantMap> watcher;
    std::shared_ptr<Engine> engine=std::make_shared<Engine>();
    std::shared_ptr<Control> control;
    QVariantMap last;
    QString task;
    QSettings settings;
    bool notified=false;
    uint notificationId=0;
private slots:
    void handleAction(uint id, const QString &action) {
        if (notificationId && id==notificationId && action=="default") emit raiseRequested();
    }
public:
    Service() {
        QDBusConnection::sessionBus().connect("org.freedesktop.Notifications","/org/freedesktop/Notifications",
            "org.freedesktop.Notifications","ActionInvoked",this,SLOT(handleAction(uint,QString)));
        connect(&watcher,&QFutureWatcherBase::finished,this,[this]{
            auto result=watcher.result();
            task.clear();
            if (result.contains("previewText")) emit preview(result["previewText"].toString());
            else {
                last=result;
                auto free=last["free"].toLongLong();
                if (free>=0 && last["total"].toLongLong()>0 && free<last["total"].toLongLong()/20 && !notified) {
                    notified=true;
                    QDBusMessage msg=QDBusMessage::createMethodCall("org.freedesktop.Notifications","/org/freedesktop/Notifications",
                        "org.freedesktop.Notifications","Notify");
                    msg<<QString("Planux Cleaner")<<uint(0)<<QString("planux-cleaner")<<QString("磁盘可用空间不足 5%")
                       <<last["capacity"].toString()<<QStringList{"default","管理储存空间"}<<QVariantMap{}<<int(10000);
                    auto *response=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg),this);
                    connect(response,&QDBusPendingCallWatcher::finished,this,[this,response] {
                        QDBusPendingReply<uint> reply=*response;
                        if (!reply.isError()) notificationId=reply.value();
                        response->deleteLater();
                    });
                }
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
        watcher.setFuture(QtConcurrent::run([worker=engine,op,args,c=control]{return worker->request(op,args,*c);}));
        emit changed();
    }
    Q_INVOKABLE void pause(bool p){ if(control) control->paused=p; }
    Q_INVOKABLE void cancel(){ if(control) control->stop=true; }
    Q_INVOKABLE QString progress() const {
        if (!control) return {};
        auto text=QString("%1 项").arg(control->count.load());
        if (task=="scan") text+="  ·  已分析 "+sizeText(control->bytes.load())+"  ·  推荐 "+sizeText(control->recommended.load());
        return text;
    }
    Q_INVOKABLE void reveal(QString path) {
        if (!QDir::isAbsolutePath(path)) return;
        auto msg=QDBusMessage::createMethodCall("org.freedesktop.FileManager1","/org/freedesktop/FileManager1",
            "org.freedesktop.FileManager1","ShowItems");
        msg<<QStringList{QUrl::fromLocalFile(path).toString()}<<QString();
        auto *w=new QDBusPendingCallWatcher(QDBusConnection::sessionBus().asyncCall(msg,2000),this);
        connect(w,&QDBusPendingCallWatcher::finished,this,[path,w]{
            if(w->isError()) QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(path).absolutePath()));
            w->deleteLater();
        });
    }
signals:
    void changed();
    void raiseRequested();
    void preview(QString text);
};

int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    app.setOrganizationName("Planux");
    app.setApplicationName("Planux Cleaner");
    app.setDesktopFileName("planux-cleaner");
    app.setWindowIcon(QIcon(":/planux-cleaner.png"));
    Service service;
    QQmlApplicationEngine ui;
    ui.rootContext()->setContextProperty("cleaner",&service);
    ui.load(QUrl("qrc:/Main.qml"));
    if (ui.rootObjects().isEmpty()) return 1;
#ifdef CLEANER_CHECK_UI
    auto *window=qobject_cast<QQuickWindow*>(ui.rootObjects().first());
    int tick=0;
    QTimer capture;
    QObject::connect(&capture,&QTimer::timeout,&app,[&]{
        if (!service.job().isEmpty()) return;
        if (++tick==1) window->setProperty("testPage",qEnvironmentVariable("CLEANER_VIEW"));
        if (tick==3) app.exit(window->grabWindow().save(qEnvironmentVariable("CLEANER_FRAME"))?0:3);
    });
    if(qEnvironmentVariableIsSet("CLEANER_FRAME")) capture.start(400);
#endif
    return app.exec();
}
#include "main.moc"
