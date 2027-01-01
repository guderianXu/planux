#include <QGuiApplication>
#include <QFile>
#include "SudoRequest.h"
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
    const bool review=argc>=3 && argc<=66 && !strcmp(argv[1],"--review");
    struct stat output{};
    if (getuid()==0 || geteuid()!=getuid() || (!review && argc!=2) ||
        fstat(STDOUT_FILENO,&output) || !S_ISFIFO(output.st_mode)) return 1;
    const auto account=getpwuid(getuid());
    if (!account) return 1;
    const auto user=QString::fromLocal8Bit(account->pw_name);
    const pid_t parent=getppid();
    QString id,detail,preview;
    if (review) {
        QByteArray args;
        for (int i=2;i<argc;++i) { args.append(argv[i]); args.append('\0'); }
        preview=SudoRequest::preview(args);
        if (preview.isEmpty()) return 1;
        id="PlaAgent · sudo";
        detail="以下命令将以 root 身份运行，输出会发给模型。只批准这一次。";
    } else {
        QFile command(QString("/proc/%1/cmdline").arg(parent));
        if (!command.open(QIODevice::ReadOnly)) return 1;
        const auto bytes=command.read(5600);
        const auto request=SudoRequest::parse(bytes);
        id=request.action;
        preview=request.command;
        if (bytes==QByteArrayLiteral("/usr/bin/sudo\0-A\0-p\0plaagent-session\0-v\0")) {
            id="PlaAgent · 会话认证";
            detail="本次解锁期间，PlaAgent 将保持管理员认证。每条命令仍需单独批准。锁屏或注销后需重新验证。";
        } else if (bytes.startsWith(QByteArrayLiteral("/usr/bin/sudo\0-A\0-p\0plaagent-inline:"))
                   && bytes.endsWith(QByteArrayLiteral("\0-v\0")) && bytes.count('\0')==5) {
            const auto payload=bytes.split('\0')[3].mid(int(strlen("plaagent-inline:")));
            preview=SudoRequest::preview(QByteArray::fromBase64(payload,QByteArray::AbortOnBase64DecodingErrors));
            if (preview.isEmpty()) return 1;
            id="PlaAgent · 启用应用内审批";
            detail="本次命令将以 root 执行。验证后，本机已确认完全访问的前台对话可自动执行 root 命令，其他模式仍逐条审批。锁屏或退出后需重新验证。";
        } else if (!id.isEmpty()) {
            QFile description("/usr/share/planux/actions/"+id+".txt");
            if (!description.open(QIODevice::ReadOnly)) return 1;
            detail=QString::fromUtf8(description.read(1024)).trimmed();
            if (detail.isEmpty() || detail.size()>200 || !description.atEnd()) return 1;
        } else if (!request.command.isEmpty()) {
            id="sudo";
            detail="以下命令将以 root 身份运行。请核对程序和每个参数，仅在确认操作安全时授权。";
        } else return 1;
        QFile status(QString("/proc/%1/status").arg(parent));
        if (!status.open(QIODevice::ReadOnly)) return 1;
        bool trusted=false;
        for (const auto &line: status.readAll().split('\n')) {
            if (line.startsWith("Uid:")) {
                const auto ids=line.simplified().split(' ');
                trusted=ids.size()==5 && ids[1]==QByteArray::number(getuid()) && ids[2]=="0" && ids[4]=="0";
            }
        }
        if (!trusted) return 1;
    }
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
    engine.rootContext()->setContextProperty("commandPreview",preview);
    engine.rootContext()->setContextProperty("reviewOnly",review);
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
    if (review) return getppid()==parent && write(1,"approved\n",9)==9 ? 0 : 1;
    auto secret=field->property("text").toString().toUtf8();
    field->setProperty("text",QString());
    const bool valid=!secret.isEmpty() && secret.size()<=255 && !secret.contains('\n')
                     && !secret.contains('\r') && !secret.contains('\0');
    bool ok=false;
    if (valid && getppid()==parent) {
        secret.append('\n');
        ok=write(STDOUT_FILENO,secret.constData(),secret.size())==secret.size();
    }
    explicit_bzero(secret.data(),secret.size());
    return ok ? 0 : 1;
}
