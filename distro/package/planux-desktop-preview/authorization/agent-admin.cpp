// Unprivileged, single-seat sudo parent. No credential bytes or transferable
// authentication tokens cross the request socket. All decisions are one-shot.
#include "SudoRequest.h"
#include <QProcess>
#include <QScopeGuard>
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
    const bool inApp=!strcmp(argv[1],"--inline");
    const int start=inApp ? 3 : 2;
    if (!executable(getppid(),"/usr/libexec/plaagent-core") || argc<=start || argc>start+64) return 126;
    QByteArray data;
    for (int i=start;i<argc;++i) { data.append(argv[i]); data.append('\0'); }
    if (inApp) {
        if (strlen(argv[2])!=32 || data.size()>4096) return 126;
        data.prepend(QByteArray(1,'\0')+argv[2]);
    }
    if (data.size()>4096+33 || ::connect(fd,reinterpret_cast<const sockaddr*>(&address),sizeof address)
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

// The GUI connection is independent of Core. Its lifetime binds the first
// interactive authentication to one installed GUI instance. A matching ID in
// a Core packet alone is never evidence of user consent.
struct Reviews {
    int listener=-1, gui=-1;
    bool bound=false;
    bool connected() const {
        pollfd p{gui,0,0};
        return gui>=0 && poll(&p,1,0)==0;
    }
    bool consume(const QByteArray &id,const QString &preview,bool &policyOnly) {
        if (!connected()) {
            bound=false;
            if (gui>=0) close(gui);
            gui=-1;
            if (listener<0) return false;
            gui=accept4(listener,nullptr,nullptr,SOCK_CLOEXEC|SOCK_NONBLOCK);
            ucred who{};
            socklen_t n=sizeof who;
            if (gui<0 || getsockopt(gui,SOL_SOCKET,SO_PEERCRED,&who,&n) || n!=sizeof who
                || who.uid!=getuid() || !executable(who.pid,"/usr/libexec/plaagent")) {
                if (gui>=0) close(gui);
                gui=-1;
                return false;
            }
        }
        // Core can cancel a turn before its request arrives. Discard orphaned
        // clicks rather than letting the two queues stay one request apart.
        for (int i=0;i<16;++i) {
            char bytes[16384];
            const auto n=recv(gui,bytes,sizeof bytes,MSG_DONTWAIT|MSG_TRUNC);
            if (n<=34 || n>ssize_t(sizeof bytes)) return false;
            const QByteArray data(bytes,n);
            if (!data.startsWith(id+'\n')) continue;
            const auto sep=data.indexOf('\n',33);
            timespec now{};
            bool ok=false;
            const auto when=data.mid(33,sep-33).toLongLong(&ok);
            const auto payload=data.mid(sep+1);
            policyOnly=payload.startsWith("policy:");
            return ok && sep>33 && !clock_gettime(CLOCK_BOOTTIME,&now)
                && when<=now.tv_sec && when>=now.tv_sec-10
                && payload.mid(policyOnly ? 7 : 0)==preview.toUtf8() && connected();
        }
        return false;
    }
};

QByteArray diagnostic(const QStringList &args) {
    if (args==QStringList{"/usr/bin/planux-admin","deploy-pladesk"}) return "deploy-pladesk";
    if (args==QStringList{"/usr/bin/planux-update","status"}) return "update-status";
    if (args==QStringList{"/usr/bin/planux-admin","system-space"}) return "system-space";
    return {};
}

int receiveDiagnostic(int fd,int client,const Reviews &reviews) {
    for (;;) {
        pollfd fds[]={{0,POLLIN,0},{client,POLLIN,0},{fd,POLLIN,0}};
        const int ready=poll(fds,3,1000);
        if (ready<0 && errno==EINTR) continue;
        if (ready<0 || fds[0].revents || fds[1].revents || !reviews.connected()) return 126;
        if (!ready) continue; // A long-running command may legitimately be silent.
        if (!(fds[2].revents&POLLIN)) return 126;
        char bytes[16385];
        const auto n=recv(fd,bytes,sizeof bytes,MSG_TRUNC|MSG_DONTWAIT);
        if (n==2 && bytes[0]=='X') return static_cast<unsigned char>(bytes[1]);
        if (n<2 || n>ssize_t(sizeof bytes) || bytes[0]!='O' || !packet(client,QByteArray(bytes,n))) return 126;
    }
}

// A marker is only a routing hint. The root service checks its contents,
// ownership and the worker identity independently before each operation.
int diagnosticRequest(int client,const QByteArray &action,const Reviews &reviews) {
    sockaddr_un address{};
    address.sun_family=AF_UNIX;
    strcpy(address.sun_path,"/run/planux-agent-policy.sock");
    const int fd=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC,0);
    if (fd<0) return 126;
    const auto cleanup=qScopeGuard([fd]{ close(fd); });
    ucred who{};
    socklen_t size=sizeof who;
    if (::connect(fd,reinterpret_cast<const sockaddr*>(&address),sizeof address)
        || getsockopt(fd,SOL_SOCKET,SO_PEERCRED,&who,&size) || size!=sizeof who || who.uid!=0
        || !live(client) || !reviews.connected() || !packet(fd,action)) return 126;
    return receiveDiagnostic(fd,client,reviews);
}

struct Session {
    Reviews reviews;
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
        char bytes[4096+33];
        const auto size=recv(fd,bytes,sizeof bytes,MSG_TRUNC|MSG_DONTWAIT);
        if (size<=0 || size>ssize_t(sizeof bytes)) return 126;
        const bool inApp=bytes[0]==0;
        if (inApp && size<=33) return 126;
        const QByteArray data=inApp ? QByteArray(bytes+33,size-33) : QByteArray(bytes,size);
        const auto preview=SudoRequest::preview(data);
        if (preview.isEmpty()) return 126;
        bool policyOnly=false;
        if (inApp && !reviews.consume(QByteArray(bytes+1,32),preview,policyOnly)) return 126;
        QStringList args;
        for (const auto &arg:data.chopped(1).split('\0')) args<<QString::fromUtf8(arg);
        if (!inApp && !decision(fd,reviewPath,QStringList{"--review"}+args,true)) return 126;
        if (inApp) {
            // Explicit install-level full-root trust. Root rechecks the grant
            // and worker identity; failure must never fall back to a password.
            struct stat grant{};
            if (!lstat("/etc/planux-agent-admin-commands",&grant)) {
                validated.invalidate();
                reviews.bound=false;
                return diagnosticRequest(fd,QByteArrayLiteral("admin-commands\n")+data,reviews);
            }
            const auto action=diagnostic(args);
            struct stat st{};
            if (action=="deploy-pladesk" || (!action.isEmpty() && !lstat(("/etc/planux-agent-"+action).constData(),&st)))
                return diagnosticRequest(fd,action,reviews); // no retry on error
            if (policyOnly) return 126; // revoked or mismatched: never fall back to sudo
        }
        if (inApp && !reviews.bound) {
            // A new GUI cannot inherit another client's cached authentication.
            validated.invalidate();
            if (!decision(fd,sudoPath,{"-k"})) return 126;
        }
        if (!validated.isValid() || !decision(fd,sudoPath,{"-n","-v"})) {
            validated.invalidate();
            reviews.bound=false;
            const QString prompt=inApp ? "plaagent-inline:"+QString::fromLatin1(data.toBase64())
                                       : QStringLiteral("plaagent-session");
            if (!decision(fd,sudoPath,{"-A","-p",prompt,"-v"})) return 126;
            reviews.bound=inApp;
        }
        validated.start();
        if (!live(fd) || (inApp && !reviews.connected())) return 126;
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
    sockaddr_un reviewAddress{};
    reviewAddress.sun_family=AF_UNIX;
    strcpy(reviewAddress.sun_path,"/run/planux-session/agent-review.sock");
    const int listener=socket(AF_UNIX,SOCK_SEQPACKET|SOCK_CLOEXEC|SOCK_NONBLOCK,0);
    unlink(reviewAddress.sun_path);
    if (listener<0 || bind(listener,reinterpret_cast<const sockaddr*>(&reviewAddress),sizeof reviewAddress)
        || listen(listener,4)) return 126;
    seatPid=getppid();
    const pid_t worker=fork();
    if (worker<0) return 126;
    if (worker>0) {
        close(server);
        close(listener);
        int status=0;
        while (waitpid(worker,&status,0)<0) if (errno!=EINTR) return 126;
        return WIFEXITED(status) ? WEXITSTATUS(status) : 126;
    }
    if (prctl(PR_SET_DUMPABLE,0)) return 126;
    Session session("/usr/bin/sudo","/usr/libexec/planux-askpass");
    session.reviews.listener=listener;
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
    if (!strcmp(argv[1],"--request") || !strcmp(argv[1],"--inline")) return request(fd,address,argc,argv);
    return 126;
}
