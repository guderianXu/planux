import QtQuick
import QtTest
import PlaosDesktop 1.0

Item {
    width: 320
    height: 180
    property var inputRouter: QtObject {
        function isPrimaryButton(button) { return button === Qt.LeftButton }
    }
    QtObject {
        id: backend
        property string inputSource: ""
        property int requests: 0
        function selectInputSource(source) {
            ++requests
            inputSource = source
            return true
        }
    }
    InputSourceTrigger {
        id: indicator
        controller: backend
        onTriggered: { menu.visible = true; menu.forceActiveFocus() }
    }
    InputSourcePopup {
        id: menu
        y: 36
        controller: backend
        visible: false
        onCloseRequested: visible = false
    }
    TestCase {
        name: "InputSources"
        when: windowShown
        function test_indicatorAndMenu() {
            let label = findChild(indicator, "inputSourceLabel")
            verify(indicator.visible)
            compare(label.text, "键盘")
            backend.inputSource = "pinyin"
            compare(label.text, "拼音")
            mouseClick(indicator)
            tryVerify(() => menu.visible)
            keyClick(Qt.Key_Down)
            keyClick(Qt.Key_Return)
            compare(backend.requests, 1)
            compare(label.text, "ABC")
            verify(!menu.visible)
            mouseClick(indicator)
            mouseClick(findChild(menu, "inputSourcePinyin"))
            compare(backend.requests, 2)
            compare(label.text, "拼音")
            backend.inputSource = "unavailable"
            verify(indicator.visible)
            verify(!menu.ready)
            menu.choose(1)
            compare(backend.requests, 2)
        }
    }
}
