#include "guest_gpu.h"
#include <QOpenGLFunctions>
#include <QOpenGLExtraFunctions>
#include <QOpenGLTexture>
#include <QScopeGuard>
#include <QtWaylandCompositor/QWaylandBufferRef>
#include <EGL/egl.h>

bool GuestGpu::initialize()
{
    if (!context.create()) return false;
    surface.setFormat(context.format());
    surface.create();
    if (!surface.isValid() || !context.makeCurrent(&surface)) return false;
    const auto done=qScopeGuard([this]{ context.doneCurrent(); });
    auto *native=context.nativeInterface<QNativeInterface::QEGLContext>();
    if (!native) return false;
    const QByteArray extensions=eglQueryString(native->display(),EGL_EXTENSIONS);
    return extensions.split(' ').contains("EGL_EXT_image_dma_buf_import")
        && context.getProcAddress("glEGLImageTargetTexture2DOES") && blitter.create();
}

GuestGpu::~GuestGpu()
{
    if (blitter.isCreated() && context.makeCurrent(&surface)) {
        target.reset();
        blitter.destroy();
        // Qt Wayland retires imported textures in aboutToBeDestroyed.
        // Keep the context current and its offscreen surface alive until then.
    }
}

QImage GuestGpu::read(const QWaylandBufferRef &buffer, QSize limit)
{
    const auto format = buffer.bufferFormatEgl();
    if (buffer.isNull() || buffer.isDestroyed() || buffer.hasProtectedContent() || buffer.size().isEmpty()
        || (format!=QWaylandBufferRef::BufferFormatEgl_RGB
            && format!=QWaylandBufferRef::BufferFormatEgl_RGBA
            && format!=QWaylandBufferRef::BufferFormatEgl_Null)
        || !context.makeCurrent(&surface)) return {};
    const auto done=qScopeGuard([this]{ context.doneCurrent(); });
    auto *gl=context.functions();
    auto *texture=buffer.toOpenGLTexture();
    if (!texture || !texture->isCreated() || texture->target()!=QOpenGLTexture::Target2D
        || gl->glGetError()!=GL_NO_ERROR) return {};
    if (format == QWaylandBufferRef::BufferFormatEgl_Null) {
        // Qt 6.12 omits XB4H from its DRM format table, although EGL can
        // import it. GLES may return an unsized GL_RGB internal format.
        // Check the actual channels before sampling an unclassified buffer.
        if (context.isOpenGLES() && context.format().version() < qMakePair(3, 1)) return {};
        texture->bind();
        const auto channel = [this](GLenum property) {
            GLint value = 0;
            context.extraFunctions()->glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, property, &value);
            return value;
        };
        const bool rgb16f = channel(GL_TEXTURE_RED_SIZE) == 16 && channel(GL_TEXTURE_GREEN_SIZE) == 16
                         && channel(GL_TEXTURE_BLUE_SIZE) == 16 && channel(GL_TEXTURE_RED_TYPE) == GL_FLOAT;
        texture->release();
        if (gl->glGetError() != GL_NO_ERROR || !rgb16f) return {};
    }
    const auto size=buffer.size().boundedTo(limit);
    if (!target || target->size()!=size)
        target=std::make_unique<QOpenGLFramebufferObject>(size);
    if (!target->isValid() || !target->bind()) return {};
    const auto release=qScopeGuard([this]{ target->release(); });
    gl->glViewport(0,0,size.width(),size.height());
    blitter.bind();
    blitter.blit(texture->textureId(),QMatrix4x4(),buffer.origin()==QWaylandSurface::OriginTopLeft
                 ? QOpenGLTextureBlitter::OriginTopLeft : QOpenGLTextureBlitter::OriginBottomLeft);
    blitter.release();
    if (gl->glGetError()!=GL_NO_ERROR) return {};
    auto image=target->toImage();
    if (gl->glGetError()!=GL_NO_ERROR) return {};
    return image;
}
