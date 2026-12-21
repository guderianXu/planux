import QtQuick
import QtTest
import PlaosDesktop 1.0

Item {
    id: host
    width: 400
    height: 440
    property var commands: []

    SystemMenu {
        id: menu
        x: 8; y: 35
        router: QtObject {
            function isPrimaryButton(button) { return button === Qt.LeftButton }
            function publishSurfaceEvent() {}
        }
        onInvoked: command => host.commands.push(command)
    }
    TestCase {
        name: "SystemMenu"
        when: windowShown

        function init() {
            mouseMove(host, 390, 420)
            host.commands = []
            menu.canMonitor = menu.canRefresh = menu.canLock = menu.previewLock = false
            menu.canSuspend = false
            menu.canReboot = menu.canPowerOff = true
            menu.open()
            tryCompare(menu, "opened", true)
        }
        function cleanup() {
            menu.close()
            tryCompare(menu, "visible", false)
        }
        function test_keyboard() {
            keyClick(Qt.Key_Up)
            compare(menu.currentRow.command, "logout")
            keyClick(Qt.Key_Down)
            compare(menu.currentRow.command, "about")
            keyClick(Qt.Key_Down)
            compare(menu.currentRow.command, "settings")
            keyClick(Qt.Key_Down)
            compare(menu.currentRow.command, "reboot")
            keyClick(Qt.Key_Escape)
            tryCompare(menu, "visible", false)
            compare(host.commands.length, 0)
        }
        function test_dynamicRows() {
            const shortHeight = menu.height
            menu.previewLock = menu.canRefresh = true
            tryVerify(() => menu.height > shortHeight)
            keyClick(Qt.Key_Up)
            keyClick(Qt.Key_Up)
            compare(menu.currentRow.command, "lockPreview")
            menu.previewLock = false
            tryCompare(menu, "currentRow", null)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            tryCompare(menu, "visible", false)
            compare(host.commands, ["about"])
        }
        function test_pointer() {
            const settings = findChild(menu.contentItem, "appleMenuSettings")
            mouseMove(settings, 20, 10)
            tryCompare(menu, "currentRow", settings)
            mouseMove(host, 360, 390)
            tryCompare(menu, "currentRow", null)
            mouseClick(settings, 20, 10, Qt.RightButton)
            compare(host.commands.length, 0)
            mouseClick(settings, 20, 10)
            tryCompare(menu, "visible", false)
            compare(host.commands, ["settings"])
        }
    }
}
