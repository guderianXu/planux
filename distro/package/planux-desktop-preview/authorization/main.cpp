#include <QGuiApplication>
#include <QFile>
#include <QRegularExpression>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QTimer>
#include <pwd.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <cstdio>
#include <cstring>

// sudo starts askpass as the requesting user and reads one line from a pipe.
int main(int argc, char **argv) {
    struct stat output{};
    if (getuid()==0 || geteuid()!=getuid() || argc!=2 ||
        fstat(STDOUT_FILENO,&output) || !S_ISFIFO(output.st_mode)) return 1;
    const auto account=getpwuid(getuid());
    if (!account) return 1;
    const auto user=QString::fromLocal8Bit(account->pw_name);
    const pid_t parent=getppid();
    QFile command(QString("/proc/%1/cmdline").arg(parent));
    if (!command.open(QIODevice::ReadOnly)) return 1;
    const auto args=command.read(4096).split('\0');
    if (args.size()!=8 || !args.last().isEmpty() ||
        args.mid(0,6)!=QList<QByteArray>{"/usr/bin/sudo","-A","-k","-p","planux","--"}) return 1;
    const auto match=QRegularExpression("^/usr/libexec/planux-actions/([a-z0-9][a-z0-9-]{0,63})\\z")
                         .match(QString::fromLatin1(args[6]));
    if (!match.hasMatch()) return 1;
    const auto id=match.captured(1);
    QFile description("/usr/share/planux/actions/"+id+".txt");
    if (!description.open(QIODevice::ReadOnly)) return 1;
    const auto detail=QString::fromUtf8(description.read(1024)).trimmed();
    if (detail.isEmpty() || detail.size()>200 || !description.atEnd()) return 1;
    QFile status(QString("/proc/%1/status").arg(parent));
    if (!status.open(QIODevice::ReadOnly)) return 1;
    bool trusted=false;
    for (const auto &line: status.readAll().split('\n')) {
        if (line.startsWith("Uid:")) {
            const auto ids=line.simplified().split(' ');
            trusted=ids.size()==5 && ids[2]=="0" && ids[4]=="0";
        }
    }
    if (!trusted) return 1;
    // Never interpret a caller-supplied password prompt as a Qt option or rich text.
    argc=1;
    argv[1]=nullptr;
    if (prctl(PR_SET_DUMPABLE,0)!=0) return 1;
    QGuiApplication app(argc,argv);
    app.setApplicationName("Planux Authorization");
    app.setQuitOnLastWindowClosed(false);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("accountName",user);

    engine.rootContext()->setContextProperty("actionDetail",detail);
    engine.rootContext()->setContextProperty("actionId",id);
    engine.load(QUrl("qrc:/Authorize.qml"));
    if (engine.rootObjects().isEmpty()) return 1;
    QTimer parentWatch;
    QObject::connect(&parentWatch,&QTimer::timeout,&app,[parent]{
        if (getppid()!=parent) QCoreApplication::exit(1);
    });
    parentWatch.start(500);
    QTimer::singleShot(90000,&app,[]{ QCoreApplication::exit(1); });
    auto *window=engine.rootObjects().first();
    auto *field=window->findChild<QObject*>("password");
    if (!field || app.exec()!=0 || !window->property("approved").toBool()) return 1;
    auto secret=field->property("text").toString().toUtf8();
    field->setProperty("text",QString());
    const bool valid=!secret.isEmpty() && secret.size()<=255 && !secret.contains('\n')
                     && !secret.contains('\r') && !secret.contains('\0');
    bool ok=false;
    if (valid) {
        secret.append('\n');
        ok=write(STDOUT_FILENO,secret.constData(),secret.size())==secret.size();
    }
    explicit_bzero(secret.data(),secret.size());
    return ok ? 0 : 1;
}
