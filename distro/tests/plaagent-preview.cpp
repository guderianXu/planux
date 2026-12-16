// Run inside a private D-Bus and Wayland session with the target viewer path.
// Only opens the disposable notes guest. Never connects to the user's session.
#include <QtCore>
#include <QtDBus>
#include <sys/socket.h>
#include <unistd.h>
#include <cassert>

int main(int argc,char **argv) {
    QCoreApplication app(argc,argv);
    assert(argc==2);
    auto bus=QDBusConnection::sessionBus();
    const QString tag="p"+QUuid::createUuid().toString(QUuid::Id128);
    const QString service="org.plaos.Preview."+tag+".w1";
    int fd[2];
    assert(socketpair(AF_UNIX,SOCK_STREAM,0,fd)==0);
    auto env=QProcessEnvironment::systemEnvironment();
    env.insert("PLAAGENT_PREVIEW",tag);
    env.insert("PLAAGENT_OWNER",bus.baseService());
    QProcess preview;
    preview.setProcessEnvironment(env);
    preview.setProcessChannelMode(QProcess::ForwardedChannels);
    preview.setChildProcessModifier([&]{close(fd[0]);});
    preview.start(argv[1],{"notes",QString::number(fd[1]),"1","--auto-approve"});
    assert(preview.waitForStarted());
    close(fd[1]);
    auto request=[&](QString op, int epoch, QDBusConnection connection) {
        auto msg=QDBusMessage::createMethodCall(service,"/Preview","org.plaos.Preview1",
                                               op.isEmpty()?"Thumbnail":"Control");
        if (!op.isEmpty()) msg<<op;
        msg<<epoch;
        return connection.call(msg,QDBus::Block,1500);
    };
    auto view=[&](int last=-1) {
        QDBusReply<QString> reply=request({},last,bus);
        return QJsonDocument::fromJson(reply.value().toUtf8()).object();
    };
    QJsonObject initial;
    for (int i=0;i<100 && !preview.waitForFinished(100);++i) {
        initial=view();
        if (initial.contains("image")) break;
    }
    assert(initial["image"].toString().startsWith("data:image/png;base64,"));
    assert(initial["state"]=="running");
    auto other=QDBusConnection::connectToBus(QDBusConnection::SessionBus,"unrelated");
    assert(other.isConnected() && other.baseService()!=bus.baseService());
    QDBusReply<QString> denied=request({},-1,other);
    assert(denied.isValid() && denied.value().isEmpty());
    auto control=[&](QString op,int epoch,QDBusConnection sender) {
        QDBusReply<bool> reply=request(op,epoch,sender);
        return reply.isValid() && reply.value();
    };
    const int epoch=initial["epoch"].toInt();
    assert(!control("pause",epoch,other));
    assert(control("pause",epoch,bus));
    assert(!control("resume",epoch,bus));
    auto paused=view();
    assert(paused["state"]=="paused");
    assert(control("take",paused["epoch"].toInt(),bus));
    auto manual=view();
    assert(manual["state"]=="manual");
    assert(control("resume",manual["epoch"].toInt(),bus));
    auto running=view();
    assert(running["state"]=="running");
    assert(control("stop",running["epoch"].toInt(),bus));
    assert(preview.waitForFinished(4000));
    close(fd[0]);
    qInfo()<<"Real notes preview, owner isolation, stale control, takeover and stop passed";
}
