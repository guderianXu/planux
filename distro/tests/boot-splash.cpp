#include "boot-scene.h"

#include <QCoreApplication>
#include <cassert>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    assert(argc == 2 || argc == 3);
    for (QSize size : {QSize(1280, 720), QSize(800, 1280), QSize(1920, 1080)}) {
        BootScene scene(size, argv[1]);
        assert(scene.valid());
        QImage frame = scene.firstFrame();
        scene.paint(frame, 0);
        const QImage start = frame.copy();
        scene.paint(frame, .38);
        assert(frame != start);
        const auto area = scene.paint(frame, 2.2);
        const QImage lit = frame.copy();
        assert(lit != start);
        // The reflection at (144, 104) sits just above the dark iris.
        const double scale = qMin(size.height() / 1080., size.width() / 780.);
        const int x = qRound(size.width() * .5 - 16 * scale);
        const auto point = lit.pixelColor(x, qRound(size.height() * .5 - 58 * scale));
        const auto iris = lit.pixelColor(x, qRound(size.height() * .5 - 49 * scale));
        assert(point.blue() > 220 && point.blue() > iris.blue() + 60);
        const auto rail = scene.paint(frame, 3.0, 2.2);
        assert(rail.height() < area.height() / 8);
        assert(frame != lit);
        scene.paint(frame, 2.2 + 2.35, 3.0);
        assert(frame == lit);
        auto direct = scene.firstFrame();
        scene.paint(direct, 2.2);
        assert(direct == lit);
        for (int y = 0; y < size.height(); ++y)
            for (int x = 0; x < size.width(); ++x)
                if (!area.contains(x, y))
                    assert(start.pixel(x, y) == lit.pixel(x, y));
        if (argc == 3 && size == QSize(1920, 1080)) {
            for (int i = 0; i < 360; ++i) {
                scene.paint(frame, i / 60., (i - 1) / 60.);
                const QString path = QStringLiteral("%1/%2.bmp").arg(argv[2]).arg(i, 3, 10, QChar('0'));
                if (!frame.save(path)) {
                    qWarning("Cannot save %s", qPrintable(path));
                    return 1;
                }
            }
        }
    }
}
