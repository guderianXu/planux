#pragma once

#include <QImage>
#include <QPainter>

namespace PlanuxLock {

// The caller supplies a fresh, cleared scanout buffer for the initial frame.
// Subsequent input only repaints the password and status area.
inline void paint(QPainter &painter, const QRect &frame, int rotation, qreal scale,
                  const QImage &moon, const QString &name, int dots,
                  const QString &message, bool initial)
{
    painter.save();
    painter.setRenderHints(QPainter::Antialiasing | QPainter::SmoothPixmapTransform);
    painter.translate(frame.width() / 2., frame.height() / 2.);
    painter.rotate(rotation);
    painter.scale(scale, scale);
    const QRectF viewport = painter.worldTransform().inverted().mapRect(QRectF(frame));
    const int width = qBound(1, int(viewport.width()) - 32, 320);
    const QRect field(-width / 2, -14, width, 46);
    if (!initial) {
        // Clip on whole device pixels even when the output scale is fractional.
        const auto transform = painter.worldTransform();
        painter.resetTransform();
        painter.setClipRect(transform.mapRect(QRectF(field.adjusted(-3, -3, 3, 54))).toAlignedRect());
        painter.setWorldTransform(transform);
    }

    if (moon.isNull()) {
        painter.fillRect(viewport, QColor(20, 26, 41));
    } else {
        const QSizeF crop = viewport.size().scaled(moon.size(), Qt::KeepAspectRatio);
        QRectF source(QPointF(), crop);
        source.moveCenter(QRectF(moon.rect()).center());
        painter.drawImage(viewport, moon, source);
        QLinearGradient shade(viewport.topLeft(), viewport.bottomLeft());
        shade.setColorAt(0, QColor(5, 16, 42, 10));
        shade.setColorAt(0.52, QColor(3, 16, 42, 75));
        shade.setColorAt(1, QColor(3, 12, 29, 48));
        painter.fillRect(viewport, shade);
    }
    if (initial) {
        painter.setPen(Qt::white);
        QFont title(QStringLiteral("Inter"));
        title.setPixelSize(28);
        title.setBold(true);
        painter.setFont(title);
        painter.drawText(QRect(-width / 2, -86, width, 52), Qt::AlignCenter,
                         painter.fontMetrics().elidedText(name, Qt::ElideRight, width));
    }
    painter.setPen(QColor(190, 218, 250, 145));
    painter.setBrush(QColor(11, 30, 59, 185));
    painter.drawRoundedRect(field, 12, 12);
    QFont body(QStringLiteral("Inter"));
    body.setPixelSize(16);
    painter.setFont(body);
    painter.setPen(Qt::white);
    painter.drawText(field, Qt::AlignCenter,
                     dots ? QString(qMin(dots, 18), QChar(0x2022)) : QStringLiteral("输入密码"));
    painter.setPen(QColor(228, 239, 255));
    painter.drawText(field.translated(0, 50), Qt::AlignCenter,
                     message.isEmpty() ? QStringLiteral("按回车键解锁") : message);
    painter.restore();
}

} // namespace PlanuxLock
