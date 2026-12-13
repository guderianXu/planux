#include "compositor_window.h"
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
    };
    check("wsl-opengl", true);
    check("vulkan", true);
    check("vulkan-offscreen", true);
    check("software-raster", false);
    settings.setValue("dock/minimizeEffect", "scale");
    check("wsl-opengl", false);
    check("vulkan", false);
}
