import QtQuick
import QtQuick.Window
import PlaosDesktop
import PlaosDesktop.WindowControls

Window {
    id: host
    width: 540
    height: 360
    visible: true
    property bool compositorManagedGeometry: false

    WindowFrame {
        id: frame
        anchors.fill: parent
        title: "窗口测试"
    }

    SystemTitleBar {
        id: systemBar
        width: parent.width
        height: WindowStyle.titleHeight
        windowObject: ({ active: true, title: "测试", maximized: false, fullscreen: false })
    }

    SystemResizeHandles {
        id: handles
        anchors.fill: parent
        windowObject: null
    }

    function check(condition, message) {
        if (!condition)
            throw new Error(message)
    }

    function findItem(item, name) {
        if (item.objectName === name)
            return item
        for (const child of item.children) {
            const match = findItem(child, name)
            if (match)
                return match
        }
        return null
    }

    Timer {
        interval: 120
        running: true
        onTriggered: {
            try {
                host.check(frame.titleBarHeight === WindowStyle.titleHeight, "title bar")
                const corner = WindowStyle.resizeCorner - 1
                const farRight = handles.width - 1
                const bottom = handles.height - 1
                for (const [posX, side] of [[corner, Qt.LeftEdge], [farRight - corner, Qt.RightEdge]]) {
                    host.check(handles.childAt(posX, corner).edge === (side | Qt.TopEdge), "upper corner")
                    host.check(handles.childAt(posX, bottom - corner).edge === (side | Qt.BottomEdge), "lower corner")
                }
                host.check(handles.childAt(0, 100).edge === Qt.LeftEdge, "left grip")
                host.check(handles.childAt(farRight, 100).edge === Qt.RightEdge, "right grip")
                host.check(handles.childAt(100, 0).edge === Qt.TopEdge, "top grip")
                host.check(handles.childAt(100, bottom).edge === Qt.BottomEdge, "bottom grip")
                host.check(!handles.childAt(WindowStyle.resizeGrip, 100), "content area")
                const commands = ["close", "minimize", "fullscreen"]
                for (let i = 0; i < 3; ++i) {
                    const button = host.findItem(frame, "traffic-light-" + i)
                    host.check(button && button.width === WindowStyle.buttonHit, "button hit area")
                    const glyph = host.findItem(button, "windowGlyph-" + i)
                    host.check(!!glyph, "shared button glyph " + i)
                    const ink = glyph.boundingRect
                    const actual = glyph.mapToItem(button, ink.x + ink.width / 2, ink.y + ink.height / 2)
                    host.check(Math.abs(actual.x - button.width / 2) < 0.01
                               && Math.abs(actual.y - button.height / 2) < 0.01, "glyph center " + i)
                    const center = button.mapToItem(frame, button.width / 2, button.height / 2)
                    const systemButton = host.findItem(systemBar, "systemTitleBar-" + commands[i])
                    host.check(systemButton.width === button.width && systemButton.height === button.height,
                               "shared hit area " + i)
                    const systemCenter = systemButton.mapToItem(systemBar, button.width / 2, button.height / 2)
                    host.check(center.x === systemCenter.x && Math.abs(center.y - systemCenter.y) <= 0.5,
                               "shared controls " + i)
                    const expected = WindowStyle.buttonInset + WindowStyle.buttonDiameter / 2
                                   + i * WindowStyle.buttonPitch
                    host.check(center.x === expected && Math.abs(center.y - frame.titleBarHeight / 2) <= 0.5,
                               "button alignment " + i)
                }
                host.check(frame.cornerRadius === WindowStyle.radius, "floating corners")
                host.check(frame.x === WindowStyle.shadowExtent, "shadow margin")
                const initialWidth = frame.width
                WindowStyle.reduceMotion = true
                frame.frameActive = false
                host.check(WindowStyle.transition === 0 && frame.emphasis === 0, "reduced motion")
                host.check(frame.width === initialWidth, "focus must preserve geometry")
                host.compositorManagedGeometry = true
                host.check(frame.flushEdges && !frame.cornerRadius && !frame.shadowMargin, "flush edges")
                host.check(frame.width === host.width && frame.height === host.height, "maximized bounds")
                host.compositorManagedGeometry = false
                host.check(frame.width === initialWidth && frame.cornerRadius === WindowStyle.radius, "restore")
                console.log("Window frame checks passed")
                Qt.quit()
            } catch (error) {
                console.error(error)
                Qt.exit(1)
            }
        }
    }
}
