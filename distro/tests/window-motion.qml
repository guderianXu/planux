import QtQuick
import QtQuick.Window
import PlaosDesktop
import PlaosDesktop.WindowControls

Window {
    id: host
    visible: true
    width: 800
    height: 600
    property int closes: 0
    AppWindow {
        id: fixture
        onClosingFixture: host.closes++
    }
    MotionPopup { id: popup; width: 200; height: 100 }
    DesktopContextMenu { id: contextMenu }
    function verify(condition, message) {
        if (!condition) throw new Error(message)
    }
    Timer {
        property int step: 0
        interval: 20
        running: true
        repeat: true
        onTriggered: {
            try {
                switch (step) {
                case 0:
                    WindowStyle.reduceMotion = false
                    const times = [WindowStyle.pressDuration, WindowStyle.menuDuration, WindowStyle.contextMenuDuration,
                                   WindowStyle.windowOpenDuration, WindowStyle.windowCloseDuration, WindowStyle.dockItemDuration,
                                   WindowStyle.minimizeDuration, WindowStyle.fullscreenDuration, WindowStyle.spaceDuration,
                                   WindowStyle.launcherDuration]
                    host.verify(times.join() === "100,160,140,220,180,255,380,450,350,280", "motion tokens")
                    fixture.showFixture("test")
                    popup.open()
                    contextMenu.opened = true
                    break
                case 1:
                    if (!popup.opened || fixture.fixtureProgress !== 1 || contextMenu.opacity !== 1) return
                    host.verify(popup.opacity === 1, "popup did not open")
                    fixture.closeFixture()
                    popup.close()
                    contextMenu.close()
                    break
                case 2:
                    if (fixture.fixtureProgress >= 0.98 || popup.opacity >= 0.98) return
                    const phase = fixture.fixtureProgress
                    const alpha = popup.opacity
                    host.verify(phase > 0 && alpha > 0 && !contextMenu.enabled, "close must animate")
                    fixture.showFixture("test")
                    popup.open()
                    contextMenu.opened = true
                    host.verify(fixture.fixtureProgress === phase && popup.opacity === alpha, "reversal jumped")
                    break
                case 3:
                    if (!popup.opened || fixture.fixtureProgress !== 1 || contextMenu.opacity !== 1) return
                    host.verify(fixture.visible && host.closes === 0, "stale close callback")
                    fixture.closeFixture()
                    WindowStyle.reduceMotion = true
                    host.verify(WindowStyle.launcherDuration === 0 && WindowStyle.menuDuration === 0, "reduce motion")
                    contextMenu.close()
                    popup.close()
                    break
                case 4:
                    host.verify(!fixture.visible && host.closes === 1, "interrupted close")
                    host.verify(!popup.visible && !contextMenu.visible, "reduced menus")
                    console.log("Window motion checks passed")
                    Qt.quit()
                }
                ++step
            } catch (error) {
                console.error(error)
                Qt.exit(1)
            }
        }
    }
}
