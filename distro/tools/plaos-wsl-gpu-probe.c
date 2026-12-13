// Verify the same WSLg Wayland/EGL path used by Qt before starting Plaos.
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
#include <wayland-client.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    alarm(8);
    struct wl_display *wl = wl_display_connect(NULL);
    if (!wl) return 1;
    EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_WAYLAND_KHR, wl, NULL);
    const EGLint attributes[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                                  EGL_SURFACE_TYPE, EGL_WINDOW_BIT, EGL_NONE };
    const EGLint context[] = { EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE };
    EGLConfig config;
    EGLint count = 0;
    int status = 1;
    if (!eglInitialize(display, NULL, NULL)
        || !eglChooseConfig(display, attributes, &config, 1, &count) || !count)
        goto done;
    EGLContext ctx = eglCreateContext(display, config, EGL_NO_CONTEXT, context);
    if (ctx == EGL_NO_CONTEXT) goto done;
    if (eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) {
        const char *renderer = (const char *)glGetString(GL_RENDERER);
        if (renderer) {
            puts(renderer);
#ifdef PLANUX_NATIVE_EGL
            if (!strstr(renderer, "llvmpipe") && !strstr(renderer, "softpipe") && !strstr(renderer, "Software Rasterizer"))
                status = 0;
#else
            if (!strncmp(renderer, "D3D12 (", 7) && !strstr(renderer, "Basic Render")
                && !strstr(renderer, "WARP") && !strstr(renderer, "Unknown"))
                status = 0;
#endif
        }
        eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
    }
    eglDestroyContext(display, ctx);
done:
    if (status) fprintf(stderr, "WSLg hardware EGL unavailable (0x%x)\n", eglGetError());
    eglTerminate(display);
    wl_display_disconnect(wl);
    return status;
}
