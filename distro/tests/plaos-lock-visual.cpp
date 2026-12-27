#include "lock_visual.h"
#include <QByteArray>
#include <QGuiApplication>
#include <cassert>

static void checkScanout(QSize size, int rotation, qreal scale, const QImage &moon)
{
    const int pitch = size.width() * 4 + 32;
    const int length = pitch * size.height() + 256;
    QByteArray reference(length, 0), actual(length, 0);
    QImage target(reinterpret_cast<uchar *>(reference.data()), size.width(), size.height(),
                  pitch, QImage::Format_RGB32);
    assert(!target.isNull());
    const auto compare = [&](int dots, const QString &message, bool initial) {
        QPainter painter(&target);
        const QString name = initial ? QStringLiteral("tester") : QString();
        const auto damage = PlanuxLock::paint(painter, target.rect(), rotation, scale,
                                              moon, name, dots, message, initial);
        assert(painter.end() && (initial ? damage == target.rect() : damage != target.rect()));
        assert(PlanuxLock::paintScanout(actual.data(), actual.size(), pitch, size,
                                        rotation, scale, moon, name, dots, message, initial));
        // Compare every pixel, including untouched rows, pitch and page padding.
        if (actual != reference) {
            auto i = 0;
            while (actual.at(i) == reference.at(i)) ++i;
            qFatal("Lock image mismatch %dx%d rotation %d scale %.2f initial %d image %d "
                   "pixel (%d,%d) component %d, got %02x expected %02x",
                   size.width(), size.height(), rotation, double(scale), initial, !moon.isNull(),
                   (i % pitch) / 4, i / pitch, i % 4,
                   uchar(actual.at(i)), uchar(reference.at(i)));
        }
    };
    compare(0, {}, true);
    compare(7, {}, false);
    compare(0, QStringLiteral("重试"), false);
    compare(0, {}, false);
    const auto before = actual;
    for (auto invalid : {0, size.width() * 4 - 4, pitch - 1, pitch + 8}) {
        assert(!PlanuxLock::paintScanout(actual.data(), actual.size(), invalid, size,
                                         rotation, scale, moon, {}, 3, {}, true));
    }
    assert(!PlanuxLock::paintScanout(actual.data(), size.height() * pitch - 1, pitch, size,
                                     rotation, scale, moon, {}, 3, {}, true));
    assert(actual == before);
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    const QImage moon(QString::fromLocal8Bit(argv[1]), "PNG");
    assert(!moon.isNull());
    for (const QSize size : {QSize(1920, 1080), QSize(1280, 800), QSize(1024, 768), QSize(800, 600)}) {
        checkScanout(size, 0, 1, moon);
        checkScanout(size, 0, 1.25, {});
    }
    for (int rotation : {0, 90, 180, 270}) {
        const QSize size = rotation % 180 ? QSize(720, 1280) : QSize(1280, 720);
        checkScanout(size, rotation, 1.5, moon);
        checkScanout(size, rotation, 1.25, {});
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
