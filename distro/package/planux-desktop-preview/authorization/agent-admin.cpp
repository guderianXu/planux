// Unprivileged, single-seat sudo parent. No credential bytes or transferable
// authentication tokens cross the request socket. All decisions are one-shot.
#include "SudoRequest.h"
#include <QProcess>
#include <QElapsedTimer>
#include <sys/wait.h>
#include <algorithm>
#include <poll.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
constexpr char program[]="/usr/libexec/planux-agent-admin";
constexpr char compositor[]="/usr/bin/plaos-desktop-compositor";
constexpr char runtime[]="/run/planux-session";
pid_t seatPid=0;
constexpr int refreshMs=180000; // Shorter than the installed five-minute timestamp window.

bool executable(pid_t pid,const char *path) {
    struct stat actual{},expected{};
    auto proc=QByteArray("/proc/")+QByteArray::number(pid)+"/exe";
    return pid>1 && !stat(proc.constData(),&actual) && !stat(path,&expected)
        && !expected.st_uid && !(expected.st_mode&0022)
        && actual.st_dev==expected.st_dev && actual.st_ino==expected.st_ino;
}

bool peer(int fd) {
    ucred who{};
    socklen_t size=sizeof who;
    return !getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&who,&size) && size==sizeof who
        && who.uid==getuid() && executable(who.pid,program);
}

// stdin is the compositor's pipe. EOF, any byte, or a failed poll revokes
// permission. A second packet or disconnected requester cancels the decision.
bool live(int client) {
    pollfd fds[]={{0,POLLIN,0},{client,POLLIN,0}};
    return poll(fds,2,0)==0;
}

bool packet(int fd,const QByteArray &data) {
    return send(fd,data.constData(),data.size(),MSG_NOSIGNAL)==data.size();
}

int request(int fd,const sockaddr_un &address,int argc,char **argv) {
    if (!executable(getppid(),"/usr/libexec/plaagent-core") || argc<3 || argc>66) return 126;
    QByteArray data;
    for (int i=2;i<argc;++i) { data.append(argv[i]); data.append('\0'); }
    if (data.size()>4096 || ::connect(fd,reinterpret_cast<const sockaddr*>(&address),sizeof address)
        || !peer(fd) || !packet(fd,data)) return 126;
    for (;;) {
        char buf[16385];
        auto n=recv(fd,buf,sizeof buf,MSG_TRUNC);
        if (n==2 && buf[0]=='X') return static_cast<unsigned char>(buf[1]);
        if (n<2 || n>ssize_t(sizeof buf) || buf[0]!='O') return 126;
        for (ssize_t i=1;i<n;) {
            const auto written=write(1,buf+i,n-i);
            if (written<=0) return 126;
            i+=written;
        }
    }
}

// All children inherit the same short allowlist, never the requester's Qt,
// loader, proxy, or askpass settings. The seat service has no controlling tty.
void prepare(QProcess &process) {
    QProcessEnvironment env;
    env.insert("HOME","/home/planux");
    env.insert("USER","planux");
    env.insert("LANG","C.UTF-8");
    env.insert("PATH","/usr/sbin:/usr/bin:/sbin:/bin");
    env.insert("XDG_RUNTIME_DIR",runtime);
    env.insert("WAYLAND_DISPLAY","wayland-"+QString::number(seatPid));
    env.insert("QT_QPA_PLATFORM","wayland");
    env.insert("SUDO_ASKPASS","/usr/libexec/planux-askpass");
    process.setProcessEnvironment(env);
    process.setWorkingDirectory("/");
    process.setStandardInputFile(QProcess::nullDevice());
}

bool decision(int fd,const QString &exe,const QStringList &args,bool review=false) {
    if (!live(fd)) return false;
    QProcess p;
    prepare(p);
    p.start(exe,args);
    QElapsedTimer elapsed;
    elapsed.start();
    while (!p.waitForFinished(100)) {
        if (p.state()==QProcess::NotRunning || !live(fd) || elapsed.elapsed()>100000) {
            p.kill();
            p.waitForFinished(1000);
            return false;
        }
    }
    return live(fd) && p.exitStatus()==QProcess::NormalExit && !p.exitCode()
        && (!review || p.readAllStandardOutput()=="approved\n");
}

struct Session {
    const QString sudoPath,reviewPath;
    Session(QString sudoCommand,QString reviewer) : sudoPath(sudoCommand),reviewPath(reviewer) {}
    QElapsedTimer validated;
    void refresh(int interval=refreshMs) {
        if (!validated.isValid() || validated.elapsed()<interval) return;
        if (decision(-1,sudoPath,{"-n","-v"})) validated.start();
        else validated.invalidate(); // No prompt or reauthentication in the background.
    }

    int handle(int fd) {
        pollfd pending[]={{0,POLLIN,0},{fd,POLLIN,0}};
        if (poll(pending,2,2000)!=1 || pending[0].revents) return 126;
        char bytes[4096];
        const auto size=recv(fd,bytes,sizeof bytes,MSG_TRUNC|MSG_DONTWAIT);
        if (size<=0 || size>ssize_t(sizeof bytes)) return 126;
        const QByteArray data(bytes,size);
        if (SudoRequest::preview(data).isEmpty()) return 126;
        QStringList args;
        for (const auto &arg:data.chopped(1).split('\0')) args<<QString::fromUtf8(arg);
        // Never use the chat decision or a cached timestamp as command approval.
        if (!decision(fd,reviewPath,QStringList{"--review"}+args,true)) return 126;
        if (!validated.isValid() || !decision(fd,sudoPath,{"-n","-v"})) {
            validated.invalidate();
            if (!decision(fd,sudoPath,{"-A","-p","plaagent-session","-v"})) return 126;
        }
        validated.start();
        if (!live(fd)) return 126;
        QProcess p;
        prepare(p);
        p.setProcessChannelMode(QProcess::MergedChannels);
        p.start(sudoPath,QStringList{"-n","--"}+args);
        if (!p.waitForStarted()) return 126;
        // Never replay an ambiguous failure. An already started update may
        // finish after a lock, but this parent can then accept no new work.
        bool connected=true;
        do {
            p.waitForReadyRead(500);
            while (p.bytesAvailable()) {
                const auto part=p.read(16384);
                if (connected) connected=packet(fd,"O"+part);
            }
            if (live(fd)) refresh();
            else validated.invalidate();
        } while (p.state()!=QProcess::NotRunning);
        return p.exitStatus()==QProcess::NormalExit ? p.exitCode() : 126;
    }
};

int serve(int server,const sockaddr_un &address) {
    struct stat lease{};
    if (!executable(getppid(),compositor) || fstat(0,&lease) || !S_ISFIFO(lease.st_mode)
        || setsid()<0 || !live(-1) || chdir("/")) return 126;
    umask(0077);
    unlink(address.sun_path);
    if (bind(server,reinterpret_cast<const sockaddr*>(&address),sizeof address) || listen(server,4)) return 126;
    // SO_PEERCRED records the listener at listen(). Keep that identity
    // inspectable via /proc/exe, but never let it acquire a timestamp.
    // Only the non-dumpable worker below may start sudo.
    seatPid=getppid();
    const pid_t worker=fork();
    if (worker<0) return 126;
    if (worker>0) {
        close(server);
        int status=0;
        while (waitpid(worker,&status,0)<0) if (errno!=EINTR) return 126;
        return WIFEXITED(status) ? WEXITSTATUS(status) : 126;
    }
    if (prctl(PR_SET_DUMPABLE,0)) return 126;
    Session session("/usr/bin/sudo","/usr/libexec/planux-askpass");
    while (live(-1)) {
        pollfd fds[]={{0,POLLIN,0},{server,POLLIN,0}};
        const int timeout=session.validated.isValid() ? std::max(0,refreshMs-int(session.validated.elapsed())) : -1;
        int rc=poll(fds,2,timeout);
        if (rc<0 && errno==EINTR) continue;
        if (rc<0 || fds[0].revents) break;
        if (!rc) { session.refresh(); continue; }
        const int fd=accept4(server,nullptr,nullptr,SOCK_CLOEXEC);
        if (fd<0) continue;
        timeval limit{2,0};
        setsockopt(fd,SOL_SOCKET,SO_SNDTIMEO,&limit,sizeof limit);
        const int code=peer(fd) ? session.handle(fd) : 126;
        packet(fd,QByteArray("X")+char(code));
        close(fd);
    }
    // The session timestamp is scoped to this tty-less parent and its start
    // time. Do not clear unrelated terminals or a successor's socket here.
    return 0;
}
}

int main(int argc,char **argv) {
    if (argc<2 || !getuid() || getuid()!=geteuid()) return 126;
    sockaddr_un address{};
    address.sun_family=AF_UNIX;
    strcpy(address.sun_path,"/run/planux-session/agent-admin.sock");
    int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
    if (fd<0) return 126;
    if (argc==2 && !strcmp(argv[1],"--seat")) return serve(fd,address);
    if (!strcmp(argv[1],"--request")) return request(fd,address,argc,argv);
    return 126;
}
