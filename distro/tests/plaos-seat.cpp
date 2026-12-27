// Drive the packaged QPA bridge through a pollable fake seat. Never open a
// real display or input device. /dev/null and /dev/zero supply distinct dev_t.
#include "logind_bridge.h"
#include <QCoreApplication>
#ifdef PLANUX_TEST_DISPLAYS
#include <QGuiApplication>
#include <QElapsedTimer>
#include <algorithm>
#include <array>
#include <atomic>
#include <poll.h>
#include <pthread.h>
#endif
#include <QEventLoop>
#include <QTimer>
#include <cassert>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>
extern "C" {
#include <libseat.h>
#include <libudev.h>
}

struct udev {};
struct udev_device { dev_t number; };
struct libseat {
    const libseat_seat_listener *listener;
    void *user;
    int events[2];
    int opened = 0;
    int closed = 0;
    int acknowledged = 0;
    bool wrongDevice = false;
    int busy = 0;
    bool unplugged = false;
};
static libseat fake{};
static dev_t drm, input;
static bool disconnected;

#ifdef PLANUX_TEST_DISPLAYS
namespace {
int inputFd = -1, pollState;
bool rejectClose, failWorkers, measure;
std::array<int, 12> retired;
std::atomic<int> closing, peak, countClosed;
}
extern "C" int __real_poll(pollfd *, nfds_t, int);
extern "C" int __wrap_poll(pollfd *p, nfds_t n, int ms)
{
    if (measure && n == 1 && ms == 0 && p->events == 0 &&
        std::find(retired.begin(), retired.end(), p->fd) != retired.end()) {
        p->revents = POLLHUP | POLLERR;
        return 1;
    }
    if (n == 1 && ms == 0 && p->fd == inputFd && inputFd >= 0 && p->events == 0) {
        assert(fcntl(inputFd, F_GETFD) == FD_CLOEXEC);
        p->revents = short(pollState);
        return pollState ? 1 : 0;
    }
    return __real_poll(p, n, ms);
}
extern "C" int __real_pthread_create(pthread_t *, const pthread_attr_t *, void *(*)(void *), void *);
extern "C" int __wrap_pthread_create(pthread_t *t, const pthread_attr_t *a, void *(*run)(void *), void *data)
{
    if (measure && failWorkers) return EAGAIN;
    return __real_pthread_create(t, a, run, data);
}
extern "C" int __real_close(int);
extern "C" int __wrap_close(int fd)
{
    if (measure && std::find(retired.begin(), retired.end(), fd) != retired.end()) {
        const int total = ++closing;
        int old = peak.load();
        while (old < total && !peak.compare_exchange_weak(old, total)) {}
        usleep(20000); // deterministic slow close, no physical input nodes
        --closing;
        ++countClosed;
    }
    return __real_close(fd);
}
#endif

extern "C" {
udev *udev_new() { return new udev; }
udev *udev_unref(udev *u) { delete u; return nullptr; }
udev_device *udev_device_new_from_devnum(udev *, char, dev_t number) { return new udev_device{number}; }
udev_device *udev_device_unref(udev_device *d) { delete d; return nullptr; }
const char *udev_device_get_devnode(udev_device *d) {
    return d->number == drm ? "/dev/dri/card0" : "/dev/input/event1";
}
libseat *libseat_open_seat(const libseat_seat_listener *listener, void *user) {
    fake.listener = listener;
    fake.user = user;
    assert(pipe(fake.events) == 0);
    assert(write(fake.events[1], "e", 1) == 1);
    return &fake;
}
int libseat_get_fd(libseat *s) { return s->events[0]; }
const char *libseat_seat_name(libseat *) { return "seat0"; }
int libseat_dispatch(libseat *s, int) {
    char event;
    assert(read(s->events[0], &event, 1) == 1);
    if (event == 'x') return -1;
    if (event == 'e') s->listener->enable_seat(s, s->user);
    else s->listener->disable_seat(s, s->user);
    return 1;
}
int libseat_open_device(libseat *s, const char *path, int *fd) {
    if (s->unplugged && !strcmp(path, "/dev/input/event1")) {
        errno = ENODEV;
        return -1;
    }
    if (s->busy && !strcmp(path, "/dev/dri/card0")) {
        --s->busy;
        errno = EBUSY;
        return -1;
    }
    *fd = open(!s->wrongDevice && !strcmp(path, "/dev/dri/card0") ? "/dev/null" : "/dev/zero", O_RDWR);
    assert(*fd >= 0);
#ifdef PLANUX_TEST_DISPLAYS
    if (!strcmp(path, "/dev/input/event1")) inputFd = *fd;
#endif
    return ++s->opened;
}
int libseat_close_device(libseat *s, int) {
    ++s->closed;
#ifdef PLANUX_TEST_DISPLAYS
    if (rejectClose) return -1;
#endif
    return 0;
}
int libseat_disable_seat(libseat *s) {
    assert(s->closed == s->opened);
    ++s->acknowledged;
    return 0;
}
int libseat_close_seat(libseat *s) { close(s->events[0]); close(s->events[1]); return 0; }
}

static void sendEvent(char event) {
    assert(write(fake.events[1], &event, 1) == 1);
    QCoreApplication::processEvents();
}

#ifdef PLANUX_TEST_DISPLAYS
static void checkGreeterInputRelease(bool serial)
{
    LogindBridge seat;
    QString error;
    assert(seat.acquire("plaos-linux-wayland", &error));
    const auto retire = [&](int state, bool failed, bool collected) {
        LogindDevice device;
        assert(seat.acquireDevice(major(input), minor(input), true, &device, &error));
        const int base = inputFd;
        pollState = state;
        rejectClose = failed;
        assert(!seat.discardDevice(device)); // still borrowed
        assert(seat.releaseDevice(&device));
        assert(seat.discardDevice(device));
        assert(!seat.discardDevice(device)); // never submit the same close twice
        rejectClose = false;
        if (collected) assert(fcntl(base, F_GETFD) == FD_CLOEXEC);
        else assert(fcntl(base, F_GETFD) == -1 && errno == EBADF);
        return base;
    };
    const int revoked = POLLHUP | POLLERR;
    retire(revoked, false, false); // ordinary session
    seat.beginGreeterShutdown();
    retire(revoked, true, false);
    for (int state : {0, POLLHUP, POLLERR, POLLNVAL}) retire(state, false, false);
    for (int &fd : retired) fd = retire(revoked, false, true);
    failWorkers = serial;
    closing = peak = countClosed = 0;
    measure = true;
    QElapsedTimer timer;
    timer.start();
    assert(seat.release());
    const auto elapsed = timer.elapsed();
    measure = false;
    failWorkers = false;
    assert(!closing && countClosed == int(retired.size()));
    assert(serial ? peak == 1 : (peak > 1 && peak <= 6));
    for (int fd : retired) assert(fcntl(fd, F_GETFD) == -1 && errno == EBADF);
    assert(seat.release() && fake.opened == fake.closed);
    qInfo("Simulated 12 retired inputs: peak=%d elapsed=%lld ms", peak.load(), (long long)elapsed);
}

static void checkResumeInputRelease()
{
    LogindBridge seat;
    QString error;
    assert(seat.acquire("plaos-linux-wayland", &error));
    LogindDevice display;
    assert(seat.acquireDevice(major(drm), minor(drm), false, &display, &error));
    std::array<LogindDevice, 12> devices;
    QVector<LogindDevice *> inputs;
    for (size_t i = 0; i < devices.size(); ++i) {
        auto &d = devices[i];
        assert(seat.acquireDevice(major(input), minor(input), true, &d, &error));
        retired[i] = d.fd;
        inputs.append(&d);
    }
    const auto before = devices;
    sendEvent('d');
    assert(!seat.refreshInputDevices(inputs, &error));
    sendEvent('e');
    assert(seat.allDevicesAvailable());
    assert(!seat.refreshInputDevices({&display}, &error));
    assert(seat.refreshDevice(&display, &error));
    auto forged = before[6];
    ++forged.openFileGeneration;
    auto partial = inputs;
    partial[6] = &forged;
    closing = peak = countClosed = 0;
    measure = true;
    assert(!seat.refreshInputDevices(partial, &error));
    assert(!closing && countClosed == 6);
    for (int i = 0; i < 12; ++i) {
        assert(seat.isCurrentDevice(devices[i]) == (i < 6));
        assert((fcntl(retired[i], F_GETFD) < 0) == (i < 6));
    }
    assert(seat.refreshInputDevices(inputs, &error));
    assert(!closing && countClosed == 12 && peak > 1 && peak <= 6);
    assert(seat.refreshInputDevices(inputs, &error) && countClosed == 12);
    measure = false;
    for (auto stale : before) assert(!seat.releaseDevice(&stale));
    for (auto &d : devices) assert(seat.isCurrentDevice(d) && seat.releaseDevice(&d));
    assert(seat.isCurrentDevice(display) && seat.releaseDevice(&display));
    assert(seat.release() && fake.opened == fake.closed);
    qInfo("Resume retired only revoked inputs, drained partial failure, preserved DRM and fresh tickets");
}
#endif

int main(int argc, char **argv) {
#ifdef PLANUX_TEST_DISPLAYS
    // Real lock painting uses fonts. Never claim the test machine's seat.
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
#else
    QCoreApplication app(argc, argv);
#endif
    struct stat st{};
    assert(stat("/dev/null", &st) == 0);
    drm = st.st_rdev;
    assert(stat("/dev/zero", &st) == 0);
    input = st.st_rdev;
    LogindBridge bridge;
    QString error;
    qputenv("LIBSEAT_BACKEND", "seatd");
    assert(bridge.acquire("plaos-linux-wayland", &error));
    assert(bridge.seat() == "seat0");
    LogindDevice display, keyboard, copy;
    fake.wrongDevice = true;
    assert(!bridge.acquireDevice(major(drm), minor(drm), false, &display, &error));
    fake.wrongDevice = false;
    assert(bridge.acquireDevice(major(drm), minor(drm), false, &display, &error));
#ifdef PLANUX_TEST_DISPLAYS
    extern void exerciseDisplays(LogindBridge &, const LogindDevice &);
    exerciseDisplays(bridge, display);
#endif
    assert(bridge.acquireDevice(major(input), minor(input), true, &keyboard, &error));
    assert(bridge.duplicateDevice(display, &copy, &error));
    assert(fcntl(copy.fd, F_GETFD) & FD_CLOEXEC);
    assert(!bridge.discardDevice(display));
    int pauses = 0;
    QObject::connect(&bridge, &LogindBridge::pauseRequested, [&](const LogindPauseRequest &request) {
        assert(request.kind == "force" && bridge.isCurrentPause(request));
        ++pauses;
    });
    QObject::connect(&bridge, &LogindBridge::deviceGone, [] { disconnected = true; });
    sendEvent('d');
    assert(pauses == 2 && fake.acknowledged == 1 && !bridge.allDevicesAvailable());
    assert(!bridge.isCurrentDevice(display) && !bridge.refreshDevice(&keyboard, &error));
    fake.busy = 1;
    sendEvent('e');
    assert(!bridge.allDevicesAvailable() && !disconnected);
    sendEvent('d');
    const auto opened = fake.opened;
    auto drain = [](int ms) {
        QEventLoop loop;
        QTimer::singleShot(ms, &loop, &QEventLoop::quit);
        loop.exec();
    };
    drain(180);
    assert(fake.opened == opened && !bridge.allDevicesAvailable() && !disconnected);
    fake.busy = 2;
    sendEvent('e');
    assert(!bridge.allDevicesAvailable());
    drain(500);
    assert(!disconnected && fake.opened == opened + 2);
    assert(bridge.allDevicesAvailable() && !bridge.isCurrentDevice(copy));
    assert(bridge.refreshDevice(&display, &error) && bridge.refreshDevice(&keyboard, &error));
    assert(bridge.isCurrentDevice(display) && bridge.isCurrentDevice(keyboard));
    int restored = 0;
    QObject::connect(&bridge, &LogindBridge::seatReactivated, [&] { ++restored; });
    sendEvent('d');
    fake.unplugged = true;
    sendEvent('e');
    assert(!bridge.allDevicesAvailable() && !restored);
    drain(1850);
    assert(!disconnected && restored == 1 && bridge.allDevicesAvailable());
    assert(bridge.refreshDevice(&display, &error));
    assert(!bridge.isInputDevice(major(input), minor(input)));
    assert(!bridge.refreshDevice(&keyboard, &error));
    assert(bridge.releaseDevice(&keyboard));
    fake.unplugged = false;
    assert(bridge.acquireDevice(major(input), minor(input), true, &keyboard, &error));
    assert(bridge.releaseDevice(&copy) && bridge.releaseDevice(&display));
    assert(bridge.discardDevice(display));
    sendEvent('x');
    assert(disconnected && !bridge.valid());
    assert(bridge.releaseDevice(&keyboard));
    assert(bridge.release() && fake.opened == fake.closed);
#ifdef PLANUX_TEST_DISPLAYS
    checkGreeterInputRelease(true);
    checkGreeterInputRelease(false);
    checkResumeInputRelease();
#endif
}
