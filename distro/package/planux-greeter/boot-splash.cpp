#include "boot-scene.h"

#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QThread>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <map>
#include <memory>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace {
volatile sig_atomic_t stopping = 0;

void requestStop(int)
{
    stopping = 1;
}

// PID 1 puts the graphical launcher on tty1. Never take over another VT or
// change a console already owned by a compositor. Closing a VT alone does
// not undo KD_GRAPHICS, so SIGTERM must unwind through this guard.
struct BootConsole {
    int fd = open("/dev/tty1", O_RDWR | O_NOCTTY | O_CLOEXEC);
    bool owned = false;

    bool acquire()
    {
        if (owned) return true;
        vt_stat state{};
        int mode = -1;
        owned = fd >= 0 && ioctl(fd, VT_GETSTATE, &state) == 0 && state.v_active == 1 &&
                ioctl(fd, KDGETMODE, &mode) == 0 && mode == KD_TEXT &&
                ioctl(fd, KDSETMODE, KD_GRAPHICS) == 0;
        return owned;
    }

    ~BootConsole()
    {
        if (owned) {
            // fbcon redraws its text buffer when leaving graphics mode.
            constexpr char clear[] = "\033[2J\033[H";
            const auto written = write(fd, clear, sizeof(clear) - 1);
            (void)written;
            while (ioctl(fd, KDSETMODE, KD_TEXT) < 0 && errno == EINTR) {}
        }
        if (fd >= 0) close(fd);
    }
};

// Open for one update at a time. The firmware framebuffer may disappear
// and be replaced by the native driver while udev is running.
struct Output {
    explicit Output(const QByteArray &path) : fd(open(path.constData(), O_RDWR | O_CLOEXEC)) {}
    int fd;
    fb_var_screeninfo mode{};
    fb_fix_screeninfo layout{};

    ~Output() { if (fd >= 0) close(fd); }

    bool available()
    {
        return fd >= 0 && ioctl(fd, FBIOGET_VSCREENINFO, &mode) == 0 &&
               ioctl(fd, FBIOGET_FSCREENINFO, &layout) == 0 &&
               layout.type == FB_TYPE_PACKED_PIXELS && layout.visual == FB_VISUAL_TRUECOLOR &&
               mode.bits_per_pixel == 32 && mode.red.offset == 16 &&
               mode.green.offset == 8 && mode.blue.offset == 0 &&
               mode.red.length == 8 && mode.green.length == 8 && mode.blue.length == 8 &&
               mode.xres >= 320 && mode.yres >= 240 && mode.xres <= 8192 && mode.yres <= 8192 &&
               quint64(mode.xoffset) + mode.xres <= mode.xres_virtual &&
               quint64(mode.yoffset) + mode.yres <= mode.yres_virtual &&
               mode.xres_virtual <= layout.line_length / 4 &&
               quint64(layout.line_length) * mode.yres_virtual <= layout.smem_len;
    }

    bool present(const QImage &frame, QRect area, bool full)
    {
        // DRM can expose a smaller common console on a larger shared scanout.
        // Cover its margins too, without centering the mark on a hidden page.
        if (full && (mode.xres_virtual != mode.xres || mode.yres_virtual != mode.yres)) {
            QImage row(mode.xres_virtual, 1, QImage::Format_RGB32);
            if (row.isNull()) return false;
            row.fill(frame.pixel(0, 0));
            for (unsigned y = 0; y < mode.yres_virtual; ++y) {
                if (stopping) return false;
                if (y >= mode.yoffset && y < mode.yoffset + mode.yres)
                    std::memcpy(row.bits() + mode.xoffset * 4, frame.constScanLine(y - mode.yoffset),
                                mode.xres * 4);
                else if (y == mode.yoffset + mode.yres)
                    row.fill(frame.pixel(0, 0));
                if (pwrite(fd, row.constBits(), row.bytesPerLine(), off_t(y) * layout.line_length)
                    != row.bytesPerLine()) return false;
            }
            return true;
        }
        if (full) area = frame.rect();
        for (int y = area.top(); y <= area.bottom(); ++y) {
            if (stopping) return false;
            auto data = frame.constScanLine(y) + area.left() * 4;
            const off_t offset = off_t(y + mode.yoffset) * layout.line_length +
                                 off_t(area.left() + mode.xoffset) * 4;
            const int count = area.width() * 4;
            if (pwrite(fd, data, count, offset) != count) return false;
        }
        return true;
    }
};

struct Surface {
    QImage frame;
    std::unique_ptr<BootScene> scene;
    QByteArray driver;
    QRect viewport;
    QSize storage;
    unsigned pitch = 0;
    double previous = -1;
    qint64 lastFull = -1;

    bool update(Output &output, qint64 now, const QString &mark)
    {
        const auto &mode = output.mode;
        const QRect visible(mode.xoffset, mode.yoffset, mode.xres, mode.yres);
        const QSize buffer(mode.xres_virtual, mode.yres_virtual);
        const QByteArray id(output.layout.id, sizeof(output.layout.id));
        if (frame.size() != visible.size()) {
            scene = std::make_unique<BootScene>(visible.size(), mark);
            if (!scene->valid()) return false;
            frame = scene->firstFrame();
            if (frame.isNull()) return false;
        }
        // A modeset can clear the scanout without changing its name or size.
        const bool full = lastFull < 0 || now - lastFull >= 1000 || driver != id ||
                          viewport != visible || storage != buffer || pitch != output.layout.line_length;
        driver = id;
        viewport = visible;
        storage = buffer;
        pitch = output.layout.line_length;
        const double t = now / 1000.;
        const QRect area = scene->paint(frame, t, full ? -1 : previous);
        previous = t;
        if (!output.present(frame, area, full)) {
            lastFull = -1;
            return false;
        }
        if (full) lastFull = now;
        return true;
    }
};
} // namespace

int main(int argc, char **argv)
{
    struct sigaction action{};
    action.sa_handler = requestStop;
    sigemptyset(&action.sa_mask);
    for (int sig : {SIGTERM, SIGHUP, SIGINT})
        if (sigaction(sig, &action, nullptr) < 0) return 0;
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() == 1) return 0;
    QCoreApplication app(argc, argv);
    BootConsole console;
    QElapsedTimer clock;
    clock.start();
    std::map<QString, Surface> surfaces;
    // The launcher normally terminates us before starting the login compositor.
    while (!stopping && clock.elapsed() < 30000) {
        const auto start = clock.elapsed();
        bool drawn = false;
        const auto devices = QDir("/sys/class/graphics").entryList({"fb[0-9]*"}, QDir::Dirs);
        for (auto it = surfaces.begin(); it != surfaces.end();) {
            if (!devices.contains(it->first)) it = surfaces.erase(it);
            else ++it;
        }
        for (const auto &name : devices) {
            if (stopping) break;
            Output output(("/dev/" + name).toLocal8Bit());
            if (!output.available()) {
                surfaces.erase(name);
                continue;
            }
            if (!console.acquire()) return 0;
            drawn |= surfaces[name].update(output, start, "/usr/share/planux/boot-mark.svg");
        }
        const auto remaining = (drawn ? 33 : 100) - (clock.elapsed() - start);
        if (!stopping && remaining > 0) QThread::msleep(remaining);
    }
    return 0;
}
