// Run with a private session bus. Exercises both sides of the desktop protocol.
#include "desktopintegration.h"
#include "plaagent_status.h"
#include <QElapsedTimer>
#include <QDBusPendingReply>
#include <QThread>
#include <cassert>

class Notices : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface","org.freedesktop.Notifications")
public:
    int count=0;
    uint closed=0;
    QString title;
public slots:
    uint Notify(QString,uint,QString,QString summary,QString,QStringList actions,QVariantMap,int) {
        assert(actions.first()=="view");
        title=summary;
        return ++count;
    }
    void CloseNotification(uint id) {closed=id;emit NotificationClosed(id,3);}
signals:
    void ActionInvoked(uint id,QString action);
    void NotificationClosed(uint id,uint reason);
};
template<class Predicate> void waitFor(Predicate predicate) {
    QElapsedTimer limit; limit.start();
    while (!predicate() && limit.elapsed()<3000) {
        QCoreApplication::processEvents();
        QThread::msleep(3);
    }
    assert(predicate());
}
int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    QTemporaryDir config;
    assert(config.isValid());
    QCoreApplication::setOrganizationName("Test");
    QSettings::setPath(QSettings::NativeFormat,QSettings::UserScope,config.path());
    auto bus=QDBusConnection::sessionBus();
    Notices notices;
    assert(bus.registerObject("/org/freedesktop/Notifications",&notices,QDBusConnection::ExportAllSlots|QDBusConnection::ExportAllSignals));
    assert(bus.registerService("org.freedesktop.Notifications"));
    PlaAgentStatus shell;
    DesktopIntegration publisher(false,{});
    assert(publisher.start({"plaagent"})==-1);
    QString destination;
    QByteArray turn,batch;
    // A 1x1 PNG fixture also works with host Qt builds without image codecs.
    const auto blue=QByteArray::fromBase64("iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1PeAAAADElEQVR4nGNgYPgPAAEDAQAIicLsAAAAAElFTkSuQmCC");
    int selections=0, screenshots=0;
    QObject::connect(&publisher,&DesktopIntegration::received,[&](QString kind,QString id,QByteArray data){
        if(kind=="screenshot") {
            ++screenshots;
            assert(data==blue);
        }
        if(kind=="thread") {destination=id;turn=data;}
        if(kind=="tasks") batch=data;
        if(kind=="selection") { ++selections; assert(data=="example"); }
    });
    assert(!publisher.Deliver("screenshot","",QByteArray("text")));
    assert(!publisher.Deliver("project","relative",{}));
    assert(!publisher.Deliver("answer","",{}));
    QTemporaryFile selection;
    assert(selection.open() && selection.write("example")==7 && selection.flush());
    assert(!publisher.Compose("1","selection","",QDBusUnixFileDescriptor(selection.handle())));
    QFile readOnly(selection.fileName());
    assert(readOnly.open(QIODevice::ReadOnly) && selection.remove());
    QDBusUnixFileDescriptor fd(readOnly.handle());
    assert(publisher.Compose("1","selection","",fd));
    assert(publisher.Compose("1","selection","",fd) && selections==1);
    assert(!publisher.Compose("2","screenshot","",fd));
    QTemporaryFile png;
    assert(png.open() && png.write(blue)==blue.size() && png.flush());
    QFile source(png.fileName());
    assert(source.open(QIODevice::ReadOnly) && png.remove());
    const auto share=[&](QString request) {
        auto msg=QDBusMessage::createMethodCall("org.plaos.PlaAgent.Desktop","/org/plaos/PlaAgent",
                                                 "org.plaos.PlaAgent1","Compose");
        msg.setAutoStartService(false);
        msg << request << QStringLiteral("screenshot") << QString()
            << QVariant::fromValue(QDBusUnixFileDescriptor(source.handle()));
        QDBusPendingReply<bool> reply=bus.asyncCall(msg,2000);
        waitFor([&]{return reply.isFinished();});
        assert(!reply.isError());
        return reply.value();
    };
    assert(share("shot") && share("shot") && screenshots==1);
    publisher.setOption("screenshot",false);
    assert(!share("disabled-shot") && screenshots==1);
    publisher.setOption("screenshot",true);
    const QVariantMap first{{"key","a"},{"thread","one"},{"title","Planux"}};
    const QVariantMap second{{"key","b"},{"thread","two"},{"turn","t2"},{"request","42"},{"title","Project"}};
    const QVariantList quota{QVariantMap{{"remaining",26},{"label","每周"}}};
    publisher.update({first,second},quota);
    publisher.update({first,second},quota);
    waitFor([&]{return shell.tasks().size()==2 && notices.count==1;});
    assert(shell.badge() && shell.showStatus() && shell.waiting() && shell.quota()==quota);
    assert(shell.tasks().first().toMap()["key"]=="b");
    assert(!publisher.Snapshot().contains("two"));
    publisher.setOption("titles",false);
    assert(!publisher.Snapshot().contains("Planux"));
    publisher.setOption("selection",false);
    assert(!publisher.Compose("disabled","selection","",fd));
    publisher.setOption("titles",true);
    shell.reveal("org.plaos.PlaAgent.Desktop","a");
    waitFor([&]{return destination=="one";});
    emit notices.ActionInvoked(1,"view");
    waitFor([&]{return destination=="two" && turn=="t2";});
    publisher.update({first},quota);
    waitFor([&]{return !shell.waiting() && notices.closed==1;});
    publisher.setOption("badge",false);
    publisher.setOption("quota",false);
    waitFor([&]{return !shell.badge() && shell.quota().isEmpty();});
    publisher.update({},{});
    publisher.ended("a","one","completed",false);
    waitFor([&]{return !shell.showStatus() && notices.count==2;});
    publisher.ended("x","one","interrupted",false);
    publisher.ended("b","two","failed",true);
    waitFor([&]{return notices.count==3;});
    assert(notices.title.contains("失败"));
    publisher.ended("c","one","completed",false,"t3");
    publisher.ended("c","one","completed",false,"t3");
    publisher.ended("d","two","completed",false,"t4");
    publisher.ended("e","two","completed",true,"t5");
    waitFor([&]{return notices.count==4;});
    assert(notices.title.contains("2 项任务"));
    emit notices.ActionInvoked(4,"view");
    waitFor([&]{return !batch.isEmpty();});
    auto entries=QJsonDocument::fromJson(batch).array();
    assert(entries.size()==2 && entries.last().toObject()["turn"]=="t4");
    QString action;
    QObject::connect(&publisher,&DesktopIntegration::received,[&](QString kind,QString value,QByteArray) {
        if (kind=="background") action=value;
    });
    publisher.setBackground(true,true,"在线");
    waitFor([&]{return shell.showStatus() && shell.background()["cloud"].toString()=="在线";});
    publisher.setOption("status",false);
    waitFor([&]{return !shell.showStatus();});
    publisher.setWindowHidden(true);
    waitFor([&]{return shell.showStatus();});
    assert(!publisher.BackgroundAction("unknown"));
    for (const auto op:{"show","settings","browser","toggle","quit"}) {
        shell.backgroundAction(op);
        waitFor([&]{return action==op;});
    }
    qInfo()<<"PlaAgent status, privacy, background actions, notification actions and cleanup passed";
}
#include "plaagent-integration.moc"
