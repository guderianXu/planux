import QtQuick
import QtQuick.Controls
import PlaosDesktop 1.0
import PlaosDesktop.WindowControls

Window {
    id: desktop
    width: 960
    height: 680
    visible: true
    property var applicationModel: QtObject {
        signal modelReset()
        property string launchMessage: ""
        function requestRefresh() {}
        function reportWindowActionFailure(message) {}
        function entriesForSearch(query) { return [] }
    }

    Window {
        id: panel
        width: desktop.width
        height: desktop.height
        visible: true
        flags: Qt.Tool | Qt.FramelessWindowHint
        Popup {
            id: competingPopup
            popupType: Popup.Item
            anchors.centerIn: parent
            width: 240
            height: 140
            z: 1000
            closePolicy: Popup.NoAutoClose
        }
        ApplicationsPopup {
            id: launcher
            shellRoot: desktop
            panelHost: panel.contentItem
            builtinItems: []
        }
    }
    Window {
        visible: false
        ApplicationsPopup {
            id: preview
            shellRoot: desktop
            builtinItems: []
        }
    }

    function check(condition, message) {
        if (!condition) {
            console.error(message)
            Qt.exit(1)
        }
    }
    Timer {
        interval: 20
        running: true
        repeat: true
        property int step: 0
        onTriggered: {
            if (step === 0) {
                WindowStyle.reduceMotion = true
                competingPopup.open()
                launcher.open()
            } else if (step === 1) {
                if (!launcher.opened) return
                desktop.check(launcher.contentItem.Window.window === panel, "Launcher escaped the Shell panel")
                desktop.check(launcher.modal && launcher.focus, "Launcher did not take modal focus")
                let front = launcher.contentItem.parent
                let back = competingPopup.contentItem.parent
                desktop.check(competingPopup.visible && front.parent === back.parent && front.z > back.z,
                              "Another popup covered the launcher")
                launcher.close()
            } else if (step === 2) {
                if (launcher.visible) return
                competingPopup.close()
                panel.hide()
                preview.open()
            } else if (step === 3) {
                if (!preview.opened) return
                let host = preview.contentItem.Window.window
                desktop.check(host && host.visible && host !== desktop && host.transientParent === desktop,
                              "Preview launcher was trapped in the desktop")
                preview.close()
            } else {
                if (preview.visible) return
                console.log("Launcher overlay checks passed")
                Qt.quit()
            }
            ++step
        }
    }
}
