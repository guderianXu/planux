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
    QTemporaryDir dir;
    assert(dir.isValid());
    QFile stub(dir.filePath("mock"));
    assert(stub.open(QIODevice::WriteOnly));
    stub.write(R"(#!/bin/dash
set -eu
cd "${0%/*}"
case "$1:$2" in
 --review:/usr/bin/id)
    echo review >>events
    test ! -e deny || exit 1
    if test -e hold; then exec /bin/sleep 3; fi
    echo approved;;
 -A:-p)
    test "$*" = '-A -p plaagent-session -v'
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
    touch("hold");
    std::thread lock([&]{ usleep(250000); close(lease[1]); });
    assert(run()==126);
    lock.join();
    assert(!live(-1));
    QFile events(dir.filePath("events"));
    assert(events.open(QIODevice::ReadOnly));
    assert(events.readAll()=="review\npassword\nexecute\nreview\nexecute\nreview\nreview\npassword\nreview\npassword\nexecute\nreview\n");
}
