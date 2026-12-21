// Planux transport for the native QPA's device leases. Keep the upstream
// generation checks and borrowed-fd ownership in logind_bridge.cpp.
#include "logind_bridge.h"

#include <QElapsedTimer>
#include <QSocketNotifier>
#include <QTimer>
#include <utility>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
extern "C" {
#include <libseat.h>
#include <libudev.h>
}

namespace {
bool failed(QString *error, const char *operation)
{
    if (error)
        *error = QString::fromLatin1(operation) + ": " + QString::fromLocal8Bit(strerror(errno));
    return false;
}
}

bool LogindBridge::acquire(const QString &role, QString *error)
{
    if (role != QStringLiteral("plaos-linux-wayland") || m_nativeSeat || m_closing
        || geteuid() == 0 || qgetenv("LIBSEAT_BACKEND") != "seatd") {
        errno = EPERM;
        return failed(error, "invalid Planux seat session");
    }
    static const libseat_seat_listener callbacks{
        [](libseat *, void *user) { static_cast<LogindBridge *>(user)->enableSeat(); },
        [](libseat *, void *user) { static_cast<LogindBridge *>(user)->disableSeat(); }
    };
    m_nativeSeat = libseat_open_seat(&callbacks, this);
    if (!m_nativeSeat) return failed(error, "libseat_open_seat");
    // seatd may queue the initial enable during open. Dispatch it before
    // the QPA asks for the first DRM device, before Qt's event loop runs.
    QElapsedTimer timer;
    timer.start();
    while (!m_enabled) {
        const auto remaining = 5000 - timer.elapsed();
        if (remaining <= 0) {
            errno = ETIMEDOUT;
            return failed(error, "seat activation");
        }
        if (libseat_dispatch(m_nativeSeat, int(remaining)) < 0)
            return failed(error, "initial seat dispatch");
    }
    const int fd = libseat_get_fd(m_nativeSeat);
    if (fd < 0) return failed(error, "libseat_get_fd");
    m_seat = QString::fromLocal8Bit(libseat_seat_name(m_nativeSeat));
    if (m_seat.isEmpty()) {
        errno = ENODEV;
        return failed(error, "seat name");
    }
    m_controlled = true;
    m_state = QStringLiteral("seatd-active");
    m_seatEvents = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(m_seatEvents, &QSocketNotifier::activated, this, [this] {
        if (libseat_dispatch(m_nativeSeat, 0) < 0) {
            m_seatEvents->setEnabled(false);
            m_controlled = false;
            emit deviceGone(0, 0);
        }
    });
    return true;
}

bool LogindBridge::openSeatDevice(Lease &lease, QString *error)
{
    // Resolve dev_t through the same udev database as the input backend.
    // A replug between enumeration and open must not grant a different node.
    const dev_t number = makedev(lease.major, lease.minor);
    udev *context = udev_new();
    udev_device *device = context ? udev_device_new_from_devnum(context, 'c', number) : nullptr;
    const QByteArray path = device ? udev_device_get_devnode(device) : nullptr;
    if (device) udev_device_unref(device);
    if (context) udev_unref(context);
    if (!m_enabled || !path.startsWith(lease.input ? "/dev/input/event" : "/dev/dri/card")) {
        errno = ENODEV;
        return failed(error, "seat device unavailable");
    }
    lease.seatDevice = libseat_open_device(m_nativeSeat, path.constData(), &lease.baseFd);
    if (lease.seatDevice < 0) {
        lease.baseFd = -1;
        return failed(error, "libseat_open_device");
    }
    struct stat info{};
    if (fstat(lease.baseFd, &info) || !S_ISCHR(info.st_mode) || info.st_rdev != number
        || fcntl(lease.baseFd, F_SETFD, FD_CLOEXEC) < 0) {
        closeSeatDevice(lease);
        errno = EINVAL;
        return failed(error, "unexpected seat descriptor");
    }
    return true;
}

void LogindBridge::closeSeatDevice(Lease &lease)
{
    if (lease.baseFd >= 0) close(lease.baseFd);
    if (lease.seatDevice >= 0) libseat_close_device(m_nativeSeat, lease.seatDevice);
    lease.baseFd = lease.seatDevice = -1;
}

void LogindBridge::disableSeat()
{
    ++m_seatActivation;
    m_enabled = false;
    // seatd deactivates the whole seat before delivering disable. Quiesce
    // input and KMS via the existing forced-pause path before the single ACK.
    for (const auto &key : m_leases.keys()) {
        auto it = m_leases.find(key);
        if (it == m_leases.end()) continue;
        onPauseDevice(it->major, it->minor, QStringLiteral("force"));
        it = m_leases.find(key);
        if (it != m_leases.end()) closeSeatDevice(*it);
    }
    if (libseat_disable_seat(m_nativeSeat) < 0) {
        m_controlled = false;
        emit deviceGone(0, 0);
    }
}

void LogindBridge::enableSeat()
{
    if (m_enabled || m_closing) return;
    m_enabled = true;
    reopenSeatDevices(++m_seatActivation, 0);
}

void LogindBridge::reopenSeatDevices(quint64 activation, int attempt)
{
    if (activation != m_seatActivation || !m_enabled || m_closing || !m_controlled) return;
    for (const auto &key : m_leases.keys()) {
        auto it = m_leases.find(key);
        if (it == m_leases.end() || !it->paused || it->baseFd >= 0) continue;
        if (!openSeatDevice(*it, nullptr)) {
            // seatd may enable the seat before udev recreates a dock node.
            // Preserve the successful leases. A later disable cancels this batch.
            const int code = errno;
            if (attempt < 4 && (code == ENOENT || code == ENODEV || code == EBUSY ||
                                code == EAGAIN || code == EINTR)) {
                QTimer::singleShot(100 << attempt, this, [this, activation, attempt] {
                    reopenSeatDevices(activation, attempt + 1);
                });
                return;
            }
            if ((code == ENODEV || code == ENOENT) && (it->input || !hasBorrows(it->instance))) {
                // libinput is suspended and the old seat fd is closed. Its
                // outstanding tickets can only be released, never refreshed.
                // A DRM card still in use must instead fail closed.
                m_leases.erase(it);
                continue;
            }
            m_controlled = false;
            emit deviceGone(it->major, it->minor);
            return;
        }
        // onResumeDevice replaces the base fd, advances the generation and
        // queues native resume. The QPA waits until every lease is current.
        onResumeDevice(it->major, it->minor, QDBusUnixFileDescriptor(it->baseFd));
        if (activation != m_seatActivation || !m_enabled || m_closing || !m_controlled) return;
    }
    if (allDevicesAvailable()) emit seatReactivated();
}

LogindPauseCompletion LogindBridge::completePause(const LogindPauseRequest &, QString *)
{
    // No per-device cooperative pauses are sent by seatd.
    return LogindPauseCompletion::Superseded;
}

bool LogindBridge::release(QString *error)
{
    if (m_closing) return true;
    m_closing = true;
    m_controlled = false;
    if (m_seatEvents) m_seatEvents->setEnabled(false);
    for (const auto &borrow : std::as_const(m_borrows)) close(borrow.fd);
    m_borrows.clear();
    for (auto &lease : m_leases) closeSeatDevice(lease);
    m_leases.clear();
    auto *seat = m_nativeSeat;
    m_nativeSeat = nullptr;
    m_state = QStringLiteral("released");
    return !seat || libseat_close_seat(seat) == 0 || failed(error, "libseat_close_seat");
}
