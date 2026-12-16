#include "compositor_window.h"
#include "motion_helper.h"
#include <QEventLoop>
#include <QGuiApplication>
#include <QSettings>
#include <cassert>

int main(int argc, char **argv)
{
    QGuiApplication app(argc, argv);
    QSettings settings("MacOSDesktopResearch", "MacOS Desktop");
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
        qputenv("MACOS_DESKTOP_RENDER_MODE", renderer);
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
    check("software-raster", false);
    settings.setValue("dock/minimizeEffect", "scale");
    check("wsl-opengl", false);
    check("vulkan", false);
}
