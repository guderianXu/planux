import QtQuick
import QtTest
import PlaosDesktop
import PlaosDesktop.WindowControls

Item {
    id: host
    width: 540
    height: 360
    property bool ownedShellFrame: true
    property rect normalGeometry: Qt.rect(40, 60, width, height)
    property int shape: -1
    property var owner: null
    property int edges: 0
    property point delta
    property int finishes: 0
    function frameCursor(item, cursor) {
        if (cursor < 0 && owner !== item) return
        owner = cursor < 0 ? null : item
        shape = cursor
    }
    function activateWindowObject(window) { return window === host }
    function isPrimaryButton(button) { return button === Qt.LeftButton }
    function publishSurfaceEvent() {}
    function resizeDecoratedWindow(window, start, distance, sides) {
        edges = sides
        delta = distance
    }
    function finishFrameResize() { finishes++ }

    SystemResizeHandles {
        id: handles
        anchors.fill: parent
        anchors.margins: frameInset
        windowObject: host
        registry: host
        router: host
    }

    TestCase {
        name: "FrameResize"
        when: windowShown
        function test_shellAndStandalone() {
            for (const shell of [true, false]) {
                host.ownedShellFrame = shell
                const inset = shell ? WindowStyle.shadowExtent : 0
                const right = host.width - inset - 1
                const bottom = host.height - inset - 1
                const x = host.width / 2
                const y = host.height / 2
                for (const [px, py, edge, cursor] of [
                    [inset, y, Qt.LeftEdge, Qt.SizeHorCursor],
                    [right, y, Qt.RightEdge, Qt.SizeHorCursor],
                    [x, inset, Qt.TopEdge, Qt.SizeVerCursor],
                    [x, bottom, Qt.BottomEdge, Qt.SizeVerCursor],
                    [inset, inset, Qt.TopEdge | Qt.LeftEdge, Qt.SizeFDiagCursor],
                    [right, inset, Qt.TopEdge | Qt.RightEdge, Qt.SizeBDiagCursor],
                    [inset, bottom, Qt.BottomEdge | Qt.LeftEdge, Qt.SizeBDiagCursor],
                    [right, bottom, Qt.BottomEdge | Qt.RightEdge, Qt.SizeFDiagCursor]
                ]) {
                    host.edges = 0
                    const before = host.finishes
                    mouseMove(host, px, py)
                    compare(host.shape, cursor)
                    mousePress(host, px, py)
                    mouseMove(host, x, y, 1, Qt.LeftButton)
                    compare(host.shape, cursor)
                    mouseRelease(host, x, y)
                    compare(host.edges, edge)
                    compare(host.delta, Qt.point(x - px, y - py))
                    compare(host.finishes, before + 1)
                    mouseMove(host, x + 1, y)
                    compare(host.shape, -1)
                }
                if (shell) {
                    mouseMove(host, 0, y)
                    compare(host.shape, -1)
                }
            }
        }
    }
}
