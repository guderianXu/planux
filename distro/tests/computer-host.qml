// Isolated test display only. Stack workspace previews in creation order.
import QtQuick
import QtWayland.Compositor
import QtWayland.Compositor.XdgShell

WaylandCompositor {
    id: host
    socketName: "plaos-test"
    useHardwareIntegrationExtension: false
    WaylandOutput {
        id: displayOutput
        sizeFollowsWindow: true
        window: Window {
            id: screen
            flags: Qt.FramelessWindowHint
            visibility: Window.FullScreen
            color: "black"
        }
    }
    Component {
        id: preview
        ShellSurfaceItem {
            output: displayOutput
            onSurfaceDestroyed: destroy()
            onSurfaceChanged: if (surface) takeFocus()
        }
    }
    XdgShell {
        onToplevelCreated: (toplevel, surface) => {
            const item = preview.createObject(screen.contentItem, {shellSurface: surface})
            toplevel.sendFullscreen(Qt.size(screen.width, screen.height))
            item.takeFocus()
        }
    }
}
