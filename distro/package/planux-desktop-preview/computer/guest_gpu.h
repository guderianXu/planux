#pragma once
#include <QOffscreenSurface>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QOpenGLTextureBlitter>
#include <memory>

class QWaylandBufferRef;

// This context only imports buffers submitted to the private Wayland display.
// Its FBO never contains the host screen, preview controls or other windows.
class GuestGpu {
public:
    bool initialize();
    ~GuestGpu();
    QImage read(const QWaylandBufferRef &buffer, QSize limit);
private:
    QOffscreenSurface surface;
    QOpenGLContext context;
    QOpenGLTextureBlitter blitter;
    std::unique_ptr<QOpenGLFramebufferObject> target;
};
