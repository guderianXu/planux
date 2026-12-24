#include "native_lock.h"
#include "../lock-pam.h"

#include <QFile>
#include <QString>
#include <atomic>
#include <pwd.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace {
constexpr char socketPath[] = "/run/planux-session/sleep-lock.sock";
constexpr int maxBytes = 511;

// Never block screen protection on a user service. No unlock secret crosses this socket.
void revokeKeychain()
{
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    const QByteArray path = qgetenv("XDG_RUNTIME_DIR") + "/planux-keychain.sock";
    if (!path.startsWith('/') || path.size() >= qsizetype(sizeof(address.sun_path))) return;
    memcpy(address.sun_path, path.constData(), path.size()+1);
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return;
    if (!connect(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)))
        send(fd, "L", 1, MSG_NOSIGNAL);
    close(fd);
}
}

PlanuxNativeLock::PlanuxNativeLock(Display display) : m_display(std::move(display))
{
    const passwd *pw = getpwuid(getuid());
    if (getuid() != 0 && pw && !strcmp(pw->pw_dir, "/home/planux"))
        m_account = pw->pw_name;
    m_secret.reserve(maxBytes + 1);
}

PlanuxNativeLock::~PlanuxNativeLock()
{
    discardInput();
    releaseLease();
    if (m_listener >= 0) {
        close(m_listener);
        unlink(socketPath);
    }
    if (m_worker) {
        m_worker->wait();
        delete m_worker;
    }
}

bool PlanuxNativeLock::listen()
{
    if (m_listener >= 0 || m_account.isEmpty() ||
        qgetenv("XDG_RUNTIME_DIR") != "/run/planux-session")
        return false;
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    memcpy(address.sun_path, socketPath, sizeof(socketPath));
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return false;
    unlink(socketPath);
    if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) || ::listen(fd, 4)) {
        close(fd);
        return false;
    }
    m_listener = fd;
    auto *incoming = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(incoming, &QSocketNotifier::activated, this, &PlanuxNativeLock::acceptClient);
    return true;
}

bool PlanuxNativeLock::available() const
{
    // A lock must never race the launcher's pre-ready renderer fallback.
    QFile status(QStringLiteral("/run/planux-session/renderer.status"));
    return m_active && m_listener >= 0 && access("/etc/planux-lock-enabled", F_OK) == 0
        && status.open(QIODevice::ReadOnly) && status.read(512).contains("\nreason=native-ready\n");
}

void PlanuxNativeLock::acceptClient()
{
    int fd = accept4(m_listener, nullptr, nullptr, SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (fd < 0) return;
    ucred peer{};
    socklen_t size = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 &&
        size == sizeof(peer) && peer.pid > 0 && available()) {
        if (peer.uid == 0 && request(fd)) return;
        if (peer.uid == getuid() && request(-1))
            send(fd, "L", 1, MSG_NOSIGNAL);
    }
    close(fd);
}

void PlanuxNativeLock::releaseLease()
{
    m_watch.reset();
    if (m_lease >= 0) close(m_lease);
    m_lease = -1;
}

void PlanuxNativeLock::discardInput()
{
    ++m_epoch;
    explicit_bzero(m_secret.data(), size_t(m_secret.size()));
    m_secret.clear();
    m_secret.reserve(maxBytes + 1);
    m_message.clear();
}

bool PlanuxNativeLock::request(int lease)
{
    if (!m_active || m_lease >= 0) return false;
    revokeKeychain();
    if (!m_locked) {
        m_locked = true;
        m_access(true);
        m_display.isolate(true);
    }
    discardInput();
    if (!paint(true)) return false;
    if (lease < 0) return true;
    if (send(lease, "L", 1, MSG_NOSIGNAL) != 1) return false;
    m_lease = lease;
    m_watch = std::make_unique<QSocketNotifier>(lease, QSocketNotifier::Read);
    connect(m_watch.get(), &QSocketNotifier::activated, this, [this] {
        // Both wakeup and cancelled sleep close the lease. Neither authorizes
        // unlock. Re-establish the KMS frame even if seatd never paused us.
        releaseLease();
        const bool active = m_active;
        changingDisplays();
        if (!active) return;
        // A dock may have changed without a seat disable/enable pair.
        // Keep input blocked until the new routes show a verified lock frame.
        if (m_display.wake) m_display.wake();
        else seatRestored();
    });
    return true;
}

void PlanuxNativeLock::seatLost()
{
    revokeKeychain();
    m_active = m_confirmed = false;
    releaseLease();
    discardInput();
}

void PlanuxNativeLock::seatRestored()
{
    if (m_active) return;
    m_active = true;
    if (m_locked) paint(true);
}

bool PlanuxNativeLock::paint(bool verify)
{
    int dots = 0;
    for (unsigned char c : std::as_const(m_secret))
        if ((c & 0xc0) != 0x80) ++dots;
    m_confirmed = m_active && m_display.paint(dots, m_message, verify);
    if (!m_confirmed) {
        releaseLease();
        m_display.fail();
    }
    return m_confirmed;
}

bool PlanuxNativeLock::filterKey(int key, Qt::KeyboardModifiers mods, bool down, const char *text)
{
    if (!m_locked) {
        if (!down || key != Qt::Key_L || mods != Qt::MetaModifier || !available()) return false;
        request(-1);
        return true;
    }
    if (!down || !m_active || !m_confirmed || m_lease >= 0) return true;
    if (key == Qt::Key_Escape) {
        discardInput();
    } else if (m_worker || !m_retry.hasExpired()) {
        return true;
    } else if (key == Qt::Key_Return || key == Qt::Key_Enter) {
        if (!m_secret.isEmpty()) submit();
        return true;
    } else if (key == Qt::Key_Backspace) {
        while (!m_secret.isEmpty()) {
            const unsigned char c = m_secret.back();
            m_secret.back() = 0;
            m_secret.chop(1);
            if ((c & 0xc0) != 0x80) break;
        }
        m_message.clear();
    } else if (!(mods & (Qt::ControlModifier | Qt::AltModifier | Qt::MetaModifier))
               && static_cast<unsigned char>(*text) >= 32 && *text != 127
               && size_t(m_secret.size()) + strlen(text) <= maxBytes) {
        m_secret.append(text);
        m_message.clear();
    } else {
        return true;
    }
    paint(false);
    return true;
}

void PlanuxNativeLock::submit()
{
    const auto epoch = m_epoch;
    auto result = std::make_shared<std::atomic_bool>(false);
    m_worker = QThread::create([result, account = m_account, secret = std::move(m_secret)]() mutable {
        *result = PlanuxPam::authenticate(account, secret.data());
        explicit_bzero(secret.data(), size_t(secret.size()));
    });
    m_secret.reserve(maxBytes + 1);
    connect(m_worker, &QThread::finished, this, [this, result, epoch] {
        m_worker->deleteLater();
        m_worker = nullptr;
        if (!m_locked || !m_confirmed || !m_active || m_lease >= 0 || epoch != m_epoch) return;
        if (!*result) {
            m_retry.setRemainingTime(1000);
            m_message = QStringLiteral("无法解锁，请稍后重试");
            paint(false);
            return;
        }
        discardInput();
        m_confirmed = m_locked = false;
        m_display.isolate(false);
        m_access(false);
    }, Qt::QueuedConnection);
    m_worker->start();
    m_message = QStringLiteral("正在验证…");
    paint(false);
}
