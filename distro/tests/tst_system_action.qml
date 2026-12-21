import QtQuick
import QtTest
import PlaosDesktop 1.0

Item {
    id: host
    width: 480
    height: 400
    property int requests: 0

    SystemActionDialog {
        id: dialog
        parent: host
        actionName: "powerOff"
        onConfirmed: {
            host.requests++
            awaiting = true
        }
    }

    TestCase {
        name: "SystemActionDialog"
        when: windowShown
        property Item cancelButton
        property Item confirmButton

        function init() {
            host.requests = 0
            dialog.actionName = "powerOff"
            dialog.errorText = ""
            dialog.awaiting = dialog.busy = false
            dialog.open()
            tryCompare(dialog, "opened", true)
            cancelButton = findChild(dialog.contentItem, "systemActionCancel")
            confirmButton = findChild(dialog.contentItem, "systemActionConfirm")
            verify(cancelButton.activeFocus)
            compare(confirmButton.text, "关机")
        }
        function cleanup() {
            dialog.close()
            tryCompare(dialog, "visible", false)
        }
        function test_cancelByDefault() {
            keyClick(Qt.Key_Return)
            tryCompare(dialog, "visible", false)
            compare(host.requests, 0)
        }
        function test_escape() {
            mouseClick(host, 5, 5)
            verify(dialog.opened)
            keyClick(Qt.Key_Escape)
            tryCompare(dialog, "visible", false)
            compare(host.requests, 0)
        }
        function test_keyboard() {
            keyClick(Qt.Key_Right)
            verify(confirmButton.activeFocus)
            keyClick(Qt.Key_Left)
            verify(cancelButton.activeFocus)
            keyClick(Qt.Key_Tab)
            verify(confirmButton.activeFocus)
            keyClick(Qt.Key_Return)
            compare(host.requests, 1)
            verify(!cancelButton.enabled && !confirmButton.enabled)
            keyClick(Qt.Key_Return)
            keyClick(Qt.Key_Escape)
            compare(host.requests, 1)
            verify(dialog.opened)
        }
        function test_retry() {
            const normalHeight = dialog.height
            dialog.busy = true
            verify(!confirmButton.enabled && cancelButton.enabled)
            dialog.busy = false
            mouseClick(confirmButton)
            compare(host.requests, 1)
            mouseClick(confirmButton)
            compare(host.requests, 1)
            dialog.awaiting = false
            dialog.errorText = "失败详情 ".repeat(32)
            tryVerify(() => dialog.height > normalHeight)
            verify(dialog.height < host.height)
            verify(cancelButton.activeFocus)
            compare(confirmButton.text, "重试")
            mouseClick(confirmButton)
            compare(host.requests, 2)
        }
        function test_otherActions() {
            for (const [action, label] of [["suspend", "睡眠"], ["reboot", "重新启动"]]) {
                mouseClick(cancelButton)
                tryCompare(dialog, "visible", false)
                dialog.actionName = action
                dialog.open()
                tryCompare(dialog, "opened", true)
                compare(confirmButton.text, label)
                verify(cancelButton.activeFocus)
            }
            compare(host.requests, 0)
        }
    }
}
