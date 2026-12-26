// Exercise the packaged display policy directly with an isolated DRM inventory.
#include "drm_mode_selection.h"
namespace PlaosLinuxDrm = MacosLinuxDrm;
#include "../package/planux-desktop-preview/display_layout.h"
#include <QTemporaryDir>
#include <cassert>

int main()
{
    using namespace PlanuxDisplay;
    QTemporaryDir tree;
    assert(tree.isValid());
    auto connect = [&](const QString &port, bool attached) {
        const auto dir = tree.filePath(port);
        assert(QDir().mkpath(dir));
        QFile status(dir + "/status");
        assert(status.open(QFile::WriteOnly | QFile::Truncate));
        assert(status.write(attached ? "connected\n" : "disconnected\n") > 0);
    };
    connect("card1-eDP-1", true);
    const auto panel = fingerprint(tree.path());
    assert(!panel.isEmpty());
    connect("card1-eDP-1", false);
    const auto gap = fingerprint(tree.path());
    assert(gap.isEmpty() && !stableProbe(panel, gap, {}, {}, false));
    assert(stableProbe(gap, gap, {}, {}, false));
    ProbeRetry retry;
    for (int delay : {80, 160, 320, 0, 0}) assert(retry.missingPanelDelay() == delay);
    retry.reset();
    assert(retry.missingPanelDelay() == 80);
    connect("card1-eDP-1", true);
    connect("card0-DP-1", true);
    const auto dock = fingerprint(tree.path());
    assert(dock != panel && !stableProbe(panel, dock, {}, {}, true));
    assert(stableProbe(dock, dock, {}, {}, true));
    retry.reset();
    for (int delay : {150, 300, 600, 1200, 0}) assert(retry.nextDelay() == delay);
    assert(!retry.afterHotplug(1000));
    for (int delay : {80, 160, 320, 640, 1200, 1600, 2000, 2000, 0, 0})
        assert(retry.nextDelay(true) == delay);
    assert(!retry.afterHotplug(30));
    assert(retry.afterHotplug(600) == 80);
    for (int i = 0; i < 100; ++i) assert(!retry.afterHotplug(600));
    retry.reset();
    assert(retry.nextDelay(true) == 80);
    assert(retry.afterHotplug(600) == 80);
    assert(retry.nextDelay() == 150);
}
