// Exercise the actual request handler with a private lease and no real sudo.
#define main brokerEntry
#include <agent-admin.cpp>
#undef main
#include <QTemporaryDir>
#include <QFile>
#include <cassert>
#include <thread>
#include <fcntl.h>

int main() {
    assert(diagnostic({"/usr/bin/planux-update","status"})=="update-status");
    assert(diagnostic({"/usr/bin/planux-admin","system-space"})=="system-space");
    assert(diagnostic({"/usr/bin/planux-admin","system-logs"}).isEmpty());
    assert(diagnostic({"/usr/bin/planux-update","status",""}).isEmpty());
    assert(diagnostic({"/usr/bin/planux-update","trial"}).isEmpty());
    assert(diagnostic({"/bin/planux-update","status"}).isEmpty());
    assert(diagnostic({"/usr/bin/planux-admin","deploy-pladesk"})=="deploy-pladesk");
    assert(diagnostic({"/usr/bin/planux-admin","deploy-pladesk","extra"}).isEmpty());
    assert(diagnostic({"/usr/bin/install","deploy-pladesk"}).isEmpty());
    QTemporaryDir dir;
    assert(dir.isValid());
    QFile stub(dir.filePath("mock"));
    assert(stub.open(QIODevice::WriteOnly));
    stub.write(R"(#!/bin/dash
set -eu
cd "${0%/*}"
if test "$1" = -k; then rm -f timestamp; exit 0; fi
case "$1:$2" in
 --review:/usr/bin/id)
    echo review >>events
    test ! -e deny || exit 1
    if test -e hold; then exec /bin/sleep 3; fi
    echo approved;;
 -A:-p)
    case "$3" in
      plaagent-inline:*) test "$4" = -v;;
      *) test "$*" = '-A -p plaagent-session -v';;
    esac
    echo password >>events
    test ! -e cancel || exit 1
    : > timestamp;;
 -n:-v) test -f timestamp;;
 -n:--)
    test -f timestamp && test "$#" -eq 5 && test "$3" = /usr/bin/id && test "$4" = '空 格' && test -z "$5" || exit 70
    echo execute >>events
    echo result;;
 *) exit 71;;
esac
)");
    stub.close();
    assert(stub.setPermissions(QFile::ReadOwner|QFile::ExeOwner));
    int lease[2];
    assert(pipe2(lease,O_CLOEXEC)==0 && dup2(lease[0],0)==0);
    close(lease[0]);
    Session session(stub.fileName(),stub.fileName());
    auto run=[&](QByteArray args=QByteArrayLiteral("/usr/bin/id\0空 格\0\0")) {
        int pair[2];
        assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,pair));
        assert(packet(pair[0],args));
        const int code=session.handle(pair[1]);
        close(pair[1]);
        char out[32];
        auto n=recv(pair[0],out,sizeof out,0);
        assert(code ? n==0 : QByteArray(out,n)=="Oresult\n");
        close(pair[0]);
        return code;
    };
    auto touch=[&](const char *name){ QFile f(dir.filePath(name)); assert(f.open(QIODevice::WriteOnly)); };
    assert(run(QByteArrayLiteral("/tmp/invalid\0"))==126);
    assert(run()==0 && run()==0);
    session.refresh(0);
    assert(session.validated.isValid());
    touch("deny"); assert(run()==126);
    assert(QFile::remove(dir.filePath("deny")) && QFile::remove(dir.filePath("timestamp")));
    session.refresh(0);
    assert(!session.validated.isValid());
    touch("cancel"); assert(run()==126);
    assert(QFile::remove(dir.filePath("cancel")) && run()==0);
    // Core alone must not bypass the system review, even after validation.
    const auto args=QByteArrayLiteral("/usr/bin/id\0空 格\0\0");
    const auto id=QByteArray(32,'a');
    const auto request=QByteArray(1,'\0')+id+args;
    assert(run(request)==126);
    int gui[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,gui));
    session.reviews.gui=gui[1];
    int service[2],client[2];
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,service));
    assert(!socketpair(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0,client));
    assert(packet(service[0],"Ostatus") && packet(service[0],QByteArrayLiteral("X\0")));
    assert(receiveDiagnostic(service[1],client[1],session.reviews)==0);
    char response[16];
    assert(recv(client[0],response,sizeof response,0)==7 && QByteArray(response,7)=="Ostatus");
    assert(packet(service[0],"invalid"));
    assert(receiveDiagnostic(service[1],client[1],session.reviews)==126);
    close(service[0]);
    assert(receiveDiagnostic(service[1],client[1],session.reviews)==126);
    close(service[1]); close(client[0]); close(client[1]);
    timespec now{};
    assert(!clock_gettime(CLOCK_BOOTTIME,&now));
    // Even a valid policy-only receipt cannot run a non-diagnostic through sudo.
    assert(packet(gui[0],id+'\n'+QByteArray::number(qint64(now.tv_sec))+"\npolicy:"+SudoRequest::preview(args).toUtf8()));
    assert(run(request)==126);
    auto approve=[&](int age=0) {
        assert(packet(gui[0],id+'\n'+QByteArray::number(qint64(now.tv_sec)-age)+'\n'+SudoRequest::preview(args).toUtf8()));
    };
    approve(30); assert(run(request)==126);
    approve(); assert(run(request+QByteArrayLiteral("extra\0"))==126);
    assert(packet(gui[0],QByteArray(32,'b')+"\n0\nold"));
    approve(); assert(run(request)==0);
    assert(run(request)==126); // consumed, never replayable
    approve(); assert(run(request)==0);
    close(gui[0]);
    assert(run(request)==126);
    touch("hold");
    std::thread lock([&]{ usleep(250000); close(lease[1]); });
    assert(run()==126);
    lock.join();
    assert(!live(-1));
    QFile events(dir.filePath("events"));
    assert(events.open(QIODevice::ReadOnly));
    assert(events.readAll()=="review\npassword\nexecute\nreview\nexecute\nreview\nreview\npassword\nreview\npassword\nexecute\npassword\nexecute\nexecute\nreview\n");
}
