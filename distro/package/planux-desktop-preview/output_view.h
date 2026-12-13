#pragma once
#include <QPainter>
#include <QQuickRenderControl>
#include <QSGTransformNode>

// Render the same logical scene through this monitor's viewport. Apply the
// transform to the render-thread node only, leaving input geometry untouched.
inline void renderOutputView(QQuickRenderControl *control, QSGTransformNode *root,
                             const QRect &logical, const QSize &upright)
{
    if (!root) { control->render(); return; }
    const auto original = root->matrix();
    QMatrix4x4 view;
    view.scale(float(upright.width()) / logical.width(), float(upright.height()) / logical.height());
    view.translate(-logical.x(), -logical.y());
    root->setMatrix(view * original);
    control->render();
    root->setMatrix(original);
}

// Only portal captures need a logical desktop image. Gaps between outputs
// have no pixels to read back and must stay opaque black.
inline bool appendOutputCapture(QImage &canvas, const QSize &desktop,
                                const QRect &logical, const QImage &upright)
{
    if (upright.isNull() || logical.isEmpty() || !QRect(QPoint(), desktop).contains(logical))
        return false;
    if (canvas.isNull()) {
        canvas = QImage(desktop, QImage::Format_ARGB32_Premultiplied);
        if (canvas.isNull()) return false;
        canvas.fill(Qt::black);
    }
    if (canvas.size() != desktop) return false;
    QPainter painter(&canvas);
    if (!painter.isActive()) return false;
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.drawImage(logical, upright);
    return true;
}
