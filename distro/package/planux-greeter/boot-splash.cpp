#include "boot-scene.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QThread>
#include <fcntl.h>
#include <linux/fb.h>
#include <memory>
#include <signal.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <unistd.h>

namespace {
// Open for one update at a time. The firmware framebuffer may disappear
// and be replaced by the native driver while udev is running.
struct Output {
    int fd = open("/dev/fb0", O_RDWR | O_CLOEXEC);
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
               mode.xoffset == 0 && mode.yoffset == 0 && layout.line_length >= mode.xres * 4 &&
               quint64(layout.line_length) * mode.yres <= layout.smem_len;
    }

    bool present(const QImage &frame, QRect area)
    {
        for (int y = area.top(); y <= area.bottom(); ++y) {
            auto data = frame.constScanLine(y) + area.left() * 4;
            const off_t offset = off_t(y) * layout.line_length + area.left() * 4;
            const int count = area.width() * 4;
            if (pwrite(fd, data, count, offset) != count) return false;
        }
        return true;
    }
};
} // namespace

int main(int argc, char **argv)
{
    if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() == 1) return 0;
    QCoreApplication app(argc, argv);
    QElapsedTimer clock;
    clock.start();
    QImage frame;
    double previous = -1;
    std::unique_ptr<BootScene> scene;
    QByteArray driver;
    // The launcher normally terminates us before starting the login compositor.
    while (clock.elapsed() < 30000) {
        const auto start = clock.elapsed();
        bool drawn = false;
        {
            Output output;
            if (output.available()) {
                const QSize size(output.mode.xres, output.mode.yres);
                const QByteArray id(output.layout.id, sizeof(output.layout.id));
                const bool reset = frame.size() != size || id != driver;
                if (reset) {
                    scene = std::make_unique<BootScene>(size, "/usr/share/planux/boot-mark.svg");
                    if (!scene->valid()) return 0;
                    driver = id;
                    frame = scene->firstFrame();
                    if (frame.isNull()) return 0;
                }
                const double t = start / 1000.;
                const QRect area = scene->paint(frame, t, reset ? -1 : previous);
                drawn = output.present(frame, reset ? frame.rect() : area);
                previous = t;
            }
        }
        if (!drawn) frame = {};
        const auto remaining = (drawn ? 33 : 100) - (clock.elapsed() - start);
        if (remaining > 0) QThread::msleep(remaining);
    }
    return 0;
}
