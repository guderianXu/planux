#pragma once

#include <QByteArray>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>
#include <cstring>

namespace PlanuxKeychain {
enum class Status { Ok, NotFound, Unavailable, Error };

// Blocking, bounded request. Call from a worker. Application identity comes
// from the kernel, never from the account key supplied here.
inline Status exchange(char op, const QByteArray &account, QByteArray &value)
{
    constexpr int limit = 16384;
    if ((op != 'P' && op != 'g' && op != 's' && op != 'd')
        || (op == 'P') != account.isEmpty() || account.size() > 255
        || (op == 's') == value.isEmpty() || value.size() > limit) return Status::Error;
    const auto runtime = qgetenv("XDG_RUNTIME_DIR");
    const auto path = runtime + "/planux-keychain.sock";
    sockaddr_un addr{};
    struct stat st{};
    if (!runtime.startsWith('/') || path.size() >= qsizetype(sizeof(addr.sun_path))
        || lstat(runtime.constData(), &st) || !S_ISDIR(st.st_mode)
        || st.st_uid != getuid() || (st.st_mode & 077)) return Status::Unavailable;
    addr.sun_family = AF_UNIX;
    memcpy(addr.sun_path, path.constData(), path.size() + 1);
    const int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return Status::Unavailable;
    struct Guard { int fd; ~Guard() { close(fd); } } guard{fd};
    ucred peer{};
    socklen_t size = sizeof(peer);
    if (connect(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr))
        || getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size)
        || peer.uid != getuid()) return Status::Unavailable;
    char length = char(account.size());
    iovec parts[] = {{&op, 1}, {&length, 1}, {const_cast<char *>(account.constData()), size_t(account.size())},
                     {value.data(), size_t(value.size())}};
    msghdr message{};
    message.msg_iov = parts;
    message.msg_iovlen = op == 'P' ? 1 : 4;
    const auto bytes = op == 'P' ? 1 : 2 + account.size() + value.size();
    pollfd wait{fd, POLLIN, 0};
    if (sendmsg(fd, &message, MSG_NOSIGNAL) != bytes || poll(&wait, 1, 1500) != 1)
        return Status::Unavailable;
    char reply[limit + 1];
    const auto n = recv(fd, reply, sizeof(reply), MSG_TRUNC);
    if (n <= 0) return Status::Unavailable;
    Status status = Status::Error;
    if (n == 1 && op == 'g' && reply[0] == '?') status = Status::NotFound;
    if (reply[0] == '+' && n <= ssize_t(sizeof(reply))) {
        if (op == 'g' && n > 1) {
            value = QByteArray(reply + 1, n - 1);
            status = Status::Ok;
        } else if (op != 'g' && n == 1) status = Status::Ok;
    }
    explicit_bzero(reply, sizeof(reply));
    return status;
}
} // namespace PlanuxKeychain
