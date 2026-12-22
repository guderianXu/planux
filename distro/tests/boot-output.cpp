// Link only into the isolated splash test. Device paths point at ordinary files.
#include <cassert>
#include <cstdarg>
#include <linux/fb.h>
#include <linux/kd.h>
#include <linux/vt.h>
#include <unistd.h>

extern "C" int __wrap_ioctl(int fd, unsigned long request, ...)
{
    va_list args;
    va_start(args, request);
    switch (request) {
    case VT_GETSTATE:
        va_arg(args, vt_stat *)->v_active = access("inactive", F_OK) == 0 ? 2 : 1;
        break;
    case KDGETMODE:
        *va_arg(args, int *) = KD_TEXT;
        break;
    case KDSETMODE:
        assert(write(fd, va_arg(args, int) == KD_GRAPHICS ? "G" : "T", 1) == 1);
        break;
    case FBIOGET_VSCREENINFO: {
        auto &mode = *va_arg(args, fb_var_screeninfo *);
        mode.bits_per_pixel = 32;
        mode.red = {16, 8, 0};
        mode.green = {8, 8, 0};
        mode.blue = {0, 8, 0};
        mode.xres = 640;
        mode.yres = 360;
        mode.xres_virtual = 800;
        mode.yres_virtual = 480;
        mode.xoffset = 33;
        mode.yoffset = 47;
        break;
    }
    case FBIOGET_FSCREENINFO: {
        auto &layout = *va_arg(args, fb_fix_screeninfo *);
        layout.visual = FB_VISUAL_TRUECOLOR;
        layout.line_length = 800 * 4 + 16;
        layout.smem_len = layout.line_length * 480;
        break;
    }
    default:
        assert(false);
    }
    va_end(args);
    return 0;
}
