#include "compositor_window.h"
#include "motion_helper.h"
#include "software_genie_paint.h"
#include <QEventLoop>
#include <QGuiApplication>
#include <QSettings>
#include <cassert>

// Rendering must actually taper the window, not merely report Genie in the
// model. Distinct top and bottom halves detect reversed scanline order.
static void checkRaster(int edge, const QRect &dock)
{
    const QRect frame(40, 30, 160, 120);
    QImage layer(frame.size(), QImage::Format_ARGB32_Premultiplied);
    layer.fill(Qt::blue);
    QPainter top(&layer);
    top.fillRect(0, 0, frame.width(), frame.height() / 2, Qt::red);
    top.end();
    QImage scratch;
    auto render = [&](qreal progress) {
        QImage out(280, 240, layer.format());
        out.fill(Qt::transparent);
        QPainter p(&out);
        SoftwareGeniePaint::draw(p, layer, frame, dock, edge, progress,
                                 frame.united(dock), scratch);
        p.end();
        return out;
    };
    assert(render(0).copy(frame) == layer);
    const QImage middle = render(0.5);
    const QImage end = render(1);
    assert(end.pixelColor(dock.x() + 5, dock.y() + 3) == Qt::red);
    assert(end.pixelColor(dock.x() + 5, dock.bottom() - 3) == Qt::blue);
    assert(end.pixelColor(frame.center()).alpha() == 0);
    assert(middle == render(0.5));
    QList<int> runs;
    for (int i = 0; i < (edge ? middle.width() : middle.height()); ++i) {
        int count = 0;
        for (int j = 0; j < (edge ? middle.height() : middle.width()); ++j) {
            if (qAlpha(edge ? middle.pixel(i, j) : middle.pixel(j, i))) ++count;
        }
        if (count) runs.append(count);
    }
    assert(runs.size() > 20);
    if (edge < 0) assert(runs.last() > 2 * runs.first());
    else assert(runs.first() > 2 * runs.last());
}

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    checkRaster(0, QRect(146, 204, 20, 20));
    checkRaster(-1, QRect(5, 170, 20, 20));
    checkRaster(1, QRect(230, 170, 20, 20));
    QSettings settings("Plaos", "Plaos Desktop");
    const QRect frame(70, 60, 590, 410);
    const QRect icon(490, 530, 48, 48);
    MotionSpringState motion;
    MotionSpring::seed(motion, 0, 0, 0, 2);
    MotionSpring::retarget(motion, 1, 0, 2);
    assert(MotionSpring::advance(motion, 0.10));
    const auto before = motion;
    MotionSpring::retarget(motion, 0, 0, 2);
    assert(motion.position == before.position && motion.velocity == before.velocity);
    assert(!MotionSpring::advance(motion, PlanuxFrame::spaceDuration / 1000.0));
    assert(motion.position == 0 && motion.velocity == 0);
    MotionSpring::retarget(motion, 2, 0, 2, 0);
    assert(!motion.running && motion.position == 2);
    auto check = [&](const char *renderer, bool genie) {
        qputenv("PLAOS_DESKTOP_RENDER_MODE", renderer);
        CompositorWindow window("test", 1, nullptr, nullptr);
        window.setDisplayGeometry(frame);
        window.setDockTarget(icon, "BOTTOM", "default");
        QEventLoop loop;
        bool intermediate = false;
        QObject::connect(&window, &CompositorWindow::animationProgressChanged, [&] {
            if (!window.animationRunning()) {
                loop.quit();
                return;
            }
            if (window.animationProgress() > 0.2 && window.animationProgress() < 0.8) {
                intermediate = true;
                // Only the mesh should change shape during a Genie transition.
                assert((window.displayGeometry() == frame) == genie);
                assert(window.animationBufferGeometry() == frame);
            }
        });
        for (bool minimize : {true, false}) {
            intermediate = false;
            if (minimize) window.startMinimizeAnimation();
            else window.startRestoreAnimation(frame);
            assert(window.animationRunning() && window.animationGenie() == genie);
            assert(window.genieDockGeometry() == icon);
            loop.exec();
            assert(intermediate && window.minimized() == minimize);
            assert(window.displayGeometry() == (minimize && !genie ? icon : frame));
        }
        QObject::connect(&window, &CompositorWindow::animationProgressChanged, &loop, [&] {
            if (window.animationRunning() && window.animationProgress() < 0.8) loop.quit();
        });
        window.startMinimizeAnimation();
        loop.exec();
        const auto position = window.displayGeometry();
        const auto progress = window.animationProgress();
        assert(progress > 0 && progress < 0.8);
        window.startRestoreAnimation(frame);
        assert(window.animationProgress() == progress && window.displayGeometry() == position);
        window.setReduceMotion(true);
        assert(!window.animationRunning() && !window.minimized() && window.displayGeometry() == frame);
        window.startMinimizeAnimation();
        assert(window.minimized() && !window.animationRunning() && window.animationProgress() == 0);
        window.startRestoreAnimation(frame);
        assert(!window.minimized() && !window.animationRunning() && window.animationProgress() == 1);
    };
    check("wsl-opengl", true);
    check("vulkan", true);
    check("vulkan-offscreen", true);
    settings.setValue("dock/minimizeEffect", "genie");
    check("software-raster", true);
    CompositorWindow noTarget("missing", 2, nullptr, nullptr);
    noTarget.setDisplayGeometry(frame);
    noTarget.startMinimizeAnimation();
    assert(noTarget.animationRunning() && !noTarget.animationGenie());
    noTarget.setReduceMotion(true);
    noTarget.startRestoreAnimation(frame);
    assert(noTarget.displayGeometry() == frame && !noTarget.minimized());
    settings.setValue("dock/minimizeEffect", "scale");
    check("wsl-opengl", false);
    check("vulkan", false);
    check("software-raster", false);
}
