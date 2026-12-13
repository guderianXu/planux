#include "boot-scene.h"

#include <QPainter>
#include <QPainterPath>
#include <QSvgRenderer>
#include <algorithm>
#include <cmath>

namespace {
double ease(double a, double b, double t)
{
    const double x = std::clamp((t - a) / (b - a), 0., 1.);
    return x * x * (3 - 2 * x);
}

void glow(QPainter &p, QPointF at, double rx, double ry, QColor color)
{
    p.save();
    p.translate(at);
    p.scale(rx, ry);
    QRadialGradient light(0, 0, 1);
    light.setColorAt(0, color);
    color.setAlphaF(color.alphaF() * .32);
    light.setColorAt(.38, color);
    color.setAlpha(0);
    light.setColorAt(1, color);
    p.fillRect(QRectF(-1, -1, 2, 2), light);
    p.restore();
}

// Draw the lettering with fixed geometry so early boot needs no font services.
void wordmark(QPainter &p)
{
    QPainterPath letters;
    letters.moveTo(0, 22); letters.lineTo(0, 0); letters.lineTo(9, 0);
    letters.cubicTo(18, 0, 18, 13, 9, 13); letters.lineTo(0, 13);
    letters.moveTo(33, 0); letters.lineTo(33, 22); letters.lineTo(47, 22);
    letters.moveTo(61, 22); letters.lineTo(71, 0); letters.lineTo(81, 22);
    letters.moveTo(64.5, 15); letters.lineTo(77.5, 15);
    letters.moveTo(98, 22); letters.lineTo(98, 0);
    letters.lineTo(115, 22); letters.lineTo(115, 0);
    letters.moveTo(134, 0); letters.lineTo(134, 13.5);
    letters.cubicTo(134, 25.4, 151, 25.4, 151, 13.5); letters.lineTo(151, 0);
    letters.moveTo(169, 0); letters.lineTo(186, 22);
    letters.moveTo(186, 0); letters.lineTo(169, 22);
    p.strokePath(letters, QPen(QColor(221, 239, 255), 2.45, Qt::SolidLine,
                               Qt::SquareCap, Qt::RoundJoin));
}
} // namespace

BootScene::BootScene(QSize size, const QString &svg)
    : background(size, QImage::Format_RGB32),
      scale(std::min(size.height() / 1080., size.width() / 780.))
{
    QSvgRenderer source(svg);
    if (!source.isValid() || background.isNull()) return;
    const int unit = int(std::ceil(scale * 2));
    mark = QImage(320 * unit, 192 * unit, QImage::Format_ARGB32_Premultiplied);
    mark.fill(Qt::transparent);
    QPainter art(&mark);
    source.render(&art);

    background.fill(QColor(2, 5, 11));
    QPainter sky(&background);
    sky.translate(size.width() * .5, size.height() * .5);
    sky.scale(scale, scale);
    glow(sky, {0, -70}, 830, 625, QColor(20, 59, 108, 106));
    glow(sky, {-12, -57}, 340, 235, QColor(22, 86, 158, 65));
}

void BootScene::paintIntro(QPainter &p, double t) const
{
    // The first spark sits on the reflection in the iris (144,104).
    p.save();
    p.translate(-160, -162);
    const QPointF iris(144, 104);
    const double flash = ease(0, .32, t) * (1 - ease(.32, 1.05, t));
    const double sweep = ease(.14, 1.46, t);
    if (t < 1.46) {
        p.setOpacity(flash);
        glow(p, iris, 145, 85, QColor(48, 143, 255, 142));
        glow(p, iris, 109, 2.4, QColor(152, 220, 255, 238));
        glow(p, iris, 12, 12, Qt::white);
        p.setOpacity(1);
    }
    if (sweep < 1) {
        // A soft radial wipe uncovers the original, unwarped artwork.
        QImage reveal = mark.copy();
        QPainter mask(&reveal);
        mask.scale(mark.width() / 320., mark.height() / 192.);
        mask.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        QRadialGradient light(iris, 1 + 275 * sweep);
        light.setColorAt(0, Qt::white);
        light.setColorAt(.63, Qt::white);
        light.setColorAt(1, Qt::transparent);
        mask.fillRect(QRectF(0, 0, 320, 192), light);
        mask.end();
        p.drawImage(QRectF(0, 0, 320, 192), reveal);
    } else {
        p.drawImage(QRectF(0, 0, 320, 192), mark);
    }

    // Trace the two outer ridges and let the upper glint leave the tip.
    if (t < 1.82) {
        QPainterPath upper({12.75, 99.66}), lower({13, 122});
        upper.cubicTo(36.71, 112.31, 71.73, 85.78, 116, 77.62);
        upper.cubicTo(167.78, 68.08, 229.32, 63.84, 315, 10);
        lower.cubicTo(43, 157, 92, 179, 151, 161);
        lower.cubicTo(214, 143, 270, 90, 315, 48);
        for (const auto *path : {&upper, &lower}) {
            const bool top = path == &upper;
            const double u = ease(top ? .42 : .54, top ? 1.32 : 1.47, t);
            const QPointF tip = path->pointAtPercent(u);
            p.setOpacity(ease(0, .23, u) * (1 - ease(1.34, 1.82, t)) * (top ? 1 : .65));
            glow(p, tip, 44, 27, QColor(42, 139, 255, 191));
            glow(p, tip, 22, 2, QColor(176, 230, 255));
            glow(p, tip, 5, 5, Qt::white);
        }
    }
    p.restore();

    p.save();
    const double label = ease(.85, 1.65, t);
    p.setOpacity(label);
    p.translate(-93, 76 + 6 * (1 - label));
    wordmark(p);
    p.restore();
}

QRect BootScene::paint(QImage &frame, double t, double previous) const
{
    const bool railOnly = previous >= 1.82 && t >= 1.82;
    const auto center = QPointF(frame.width() * .5, frame.height() * .5);
    QPainter p(&frame);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    QTransform transform;
    transform.translate(center.x(), center.y()).scale(scale, scale);
    const QRectF bounds = railOnly ? QRectF(-200, 145, 400, 35) : QRectF(-220, -200, 440, 380);
    const QRect area = transform.mapRect(bounds).toAlignedRect().intersected(frame.rect());
    p.drawImage(area, background, area);
    p.setTransform(transform);
    if (!railOnly) paintIntro(p, t);

    // Indeterminate, since device enumeration does not expose a percentage.
    const double phase = std::fmod(std::max(0., t - 1.2), 2.35) / 2.35;
    const double x = -178 + 356 * phase;
    p.setOpacity(ease(1.1, 1.68, t));
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(135, 193, 242, 54));
    const QRectF rail(-105, 161, 210, 2.5);
    p.drawRoundedRect(rail, 1.25, 1.25);
    QLinearGradient light(x - 74, 0, x + 74, 0);
    light.setColorAt(0, Qt::transparent);
    light.setColorAt(.42, QColor(78, 163, 255));
    light.setColorAt(.56, QColor(213, 246, 255));
    light.setColorAt(1, Qt::transparent);
    p.setBrush(light);
    p.drawRoundedRect(rail, 1.25, 1.25);
    p.setOpacity(ease(1.1, 1.68, t) * (1 - ease(85, 133, std::abs(x))));
    glow(p, {x, 162}, 62, 13, QColor(64, 150, 255, 64));
    return area;
}
