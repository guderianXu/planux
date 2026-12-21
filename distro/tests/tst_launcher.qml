import QtQuick
import QtQuick.Controls
import QtTest
import PlaosDesktop 1.0
import PlaosDesktop.WindowControls

Item {
    id: host
    width: 1280
    height: 800
    property int underClicks: 0
    property var launches: []
    function showTerminal() {
        launches.push({id: "terminal", covered: launcher.visible})
    }
    property var applicationModel: QtObject {
        signal modelReset()
        property string launchMessage: ""
        property bool rejectLaunch: false
        function requestRefresh() {}
        function reportWindowActionFailure(message) { launchMessage = message }
        function entriesForSearch(query) {
            let result = []
            for (let n = 0; n < 70; ++n)
                result.push({name: "Test " + n, desktopId: "test-" + n + ".desktop",
                             iconSource: "data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='4' height='4'/%3E"})
            return result
        }
        function launchSelected(id) {
            host.launches.push({id: id, covered: launcher.visible})
            if (rejectLaunch) launchMessage = "Unavailable"
            return !rejectLaunch
        }
    }
    MouseArea {
        anchors.fill: parent
        onClicked: host.underClicks++
    }
    ApplicationsPopup {
        id: launcher
        panelHost: host
        shellRoot: host
        builtinItems: []
        displayArea: Qt.rect(320, 40, 960, 680)
    }
    TestCase {
        name: "LauncherInput"
        when: windowShown
        function init() {
            WindowStyle.reduceMotion = true
            host.underClicks = 0
            host.launches = []
            host.applicationModel.rejectLaunch = false
            launcher.listMode = false
            launcher.open()
            tryCompare(launcher, "opened", true)
            waitForRendering(launcher.contentItem)
        }
        function cleanup() {
            launcher.close()
            tryCompare(launcher, "visible", false)
            compare(host.underClicks, 0)
        }
        function view(list) {
            launcher.listMode = list
            let v = findChild(launcher.contentItem, list ? "applicationsList" : "applicationsGrid")
            tryCompare(v, "visible", true)
            v.positionViewAtBeginning()
            tryVerify(function() { return v.itemAtIndex(0) !== null })
            return v
        }
        function test_panelResize() {
            launcher.displayArea = Qt.rect(0, 0, 0, 0)
            tryCompare(launcher, "x", (host.width - launcher.width) / 2)
            tryCompare(launcher, "y", (host.height - launcher.height) / 2)
            compare(findChild(launcher.contentItem, "applicationsList").count, 0)
            const list = view(true)
            compare(findChild(launcher.contentItem, "applicationsGrid").count, 0)
            verify(list.count > 0)
            launcher.displayArea = Qt.rect(320, 40, 960, 680)
            tryCompare(launcher, "x", 400)
            tryCompare(launcher, "y", 100)
        }
        function test_center() {
            compare(launcher.x + launcher.width / 2, 800)
            compare(launcher.y + launcher.height / 2, 380)
            launcher.displayArea = Qt.rect(0, 0, 480, 400)
            tryCompare(launcher, "width", 448)
            compare(launcher.x, 16)
            compare(launcher.y, 40)
            compare(launcher.height, 320)
            launcher.displayArea = Qt.rect(320, 40, 960, 680)
        }
        function test_tap_data() { return [{tag:"grid",list:false}, {tag:"list",list:true}] }
        function test_tap(data) {
            let v = view(data.list)
            let item = v.itemAtIndex(0)
            let seq = touchEvent(item)
            seq.press(0, item, 30, 25).commit()
            seq.release(0, item, 30, 25).commit()
            tryCompare(launcher, "visible", false)
            tryVerify(function() { return host.launches.length > 0 })
            compare(host.launches.length, 1)
            compare(host.launches[0].id, "test-0.desktop")
            verify(!host.launches[0].covered)
        }
        function test_rejection() {
            host.applicationModel.rejectLaunch = true
            launcher.query = "Test"
            launcher.selectIndex(2)
            keyClick(Qt.Key_Return)
            tryVerify(function() { return host.launches.length === 1 })
            tryCompare(launcher, "opened", true)
            compare(launcher.query, "Test")
            compare(launcher.selectedIndex, 2)
            compare(host.applicationModel.launchMessage, "Unavailable")
        }
        function test_mouse() {
            mouseClick(view(false).itemAtIndex(0), 30, 25)
            tryVerify(function() { return host.launches.length === 1 })
            compare(host.launches[0].id, "test-0.desktop")
            verify(!host.launches[0].covered)
        }
        function test_keyboard() {
            keyClick(Qt.Key_Return)
            tryVerify(function() { return host.launches.length === 1 })
            compare(host.launches[0].id, "test-0.desktop")
            verify(!host.launches[0].covered)
        }
        function test_repeatedActivation() {
            WindowStyle.reduceMotion = false
            launcher.activate({builtin: "terminal"})
            launcher.activate({desktopId: "test-0.desktop"})
            tryVerify(function() { return host.launches.length > 0 })
            compare(host.launches.length, 1)
            compare(host.launches[0].id, "terminal")
            verify(!host.launches[0].covered)
        }
        function test_swipe_data() { return test_tap_data() }
        function test_swipe(data) {
            let v = view(data.list)
            let seq = touchEvent(v)
            seq.press(0, v, 43, 276).commit()
            for (let y = 256; y >= 56; y -= 20) {
                seq.move(0, v, 43, y).commit()
                wait(12)
            }
            seq.release(0, v, 43, 56).commit()
            tryVerify(function() { return v.contentY > v.originY + 50 })
            v.cancelFlick()
            verify(launcher.opened)
            compare(host.launches.length, 0)
        }
        function test_outside() {
            mouseClick(host, 12, 15)
            tryCompare(launcher, "visible", false)
            compare(host.launches.length, 0)
        }
    }
}
