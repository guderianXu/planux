#include "lock_visual.h"
#include <QGuiApplication>
#include <cassert>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QImage moon(QString::fromLocal8Bit(argv[1]), "PNG");
    assert(!moon.isNull());
    for (int rotation : {0, 90, 180, 270}) {
        const QSize size = rotation % 180 ? QSize(720, 1280) : QSize(1280, 720);
        QImage frame(size, QImage::Format_RGB32);
        frame.fill(Qt::magenta);
        auto draw = [&](const QImage &source, int dots, bool initial) {
            QPainter painter(&frame);
            PlanuxLock::paint(painter, frame.rect(), rotation, rotation ? 1.5 : 1,
                              source, QStringLiteral("planux"), dots, {}, initial);
        };
        draw(moon, 0, true);
        assert(frame.pixel(0, 0) != qRgb(255, 0, 255));
        assert(frame.pixel(0, 0) != frame.pixel(frame.width() - 1, frame.height() - 1));
        if (!rotation && argc > 2)
            assert(frame.save(QString::fromLocal8Bit(argv[2])));
        // Compare identical clipped draws. Full-frame scaling can round the
        // source coordinates differently by a fraction of a pixel.
        draw(moon, 0, false);
        const QImage original = frame.copy();
        draw(moon, 6, false);
        assert(frame != original);
        draw(moon, 0, false);
        assert(frame == original);
        draw({}, 0, true);
        assert(frame.pixel(10, 10) == qRgb(20, 26, 41));
    }
}
