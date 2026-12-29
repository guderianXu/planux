import QtQuick
import QtQuick.Controls
import QtTest
import PlaosDesktop

Item {
    id: host
    width: 1280
    height: 800
    FinderFileActionDialog { id: rename; anchors.centerIn: parent }
    FinderOpenWithDialog { id: other; anchors.centerIn: parent }
    FinderInformationDialog { id: info; anchors.centerIn: parent }
    FinderDefaultApplicationDialog { id: defaults; anchors.centerIn: parent }
    TestCase {
        name: "GlassDialog"
        when: windowShown
        function test_layout() {
            for (const size of [Qt.size(1280, 800), Qt.size(1024, 768), Qt.size(800, 600)]) {
                ThemeTokens.mode = size.width === 1024 ? "dark" : "light"
                host.width = size.width
                host.height = size.height
                for (const sheet of [rename, other, info, defaults]) {
                    sheet.open()
                    tryCompare(sheet, "opened", true)
                    verify(sheet.width > 250 && sheet.width <= host.width, sheet.title + " width: " + sheet.width)
                    verify(sheet.height > 100 && sheet.height <= host.height, sheet.title + " height: " + sheet.height)
                    verify(sheet.footer.visible && sheet.header.visible)
                    verify(sheet.contentItem.height > 0)
                    verify(sheet.footer.y >= sheet.contentItem.y + sheet.contentItem.height - 1)
                    compare(sheet.background.backdropItem, host)
                    ThemeTokens.reduceTransparency = true
                    verify(!sheet.background.blurPopup)
                    ThemeTokens.reduceTransparency = false
                    sheet.close()
                    tryCompare(sheet, "visible", false)
                    compare(sheet.background.backdropItem, null)
                }
            }
            ThemeTokens.mode = "system"
            verify(rename.standardButton(Dialog.Ok) !== null)
            compare(info.standardButton(Dialog.Reset).text, "重新统计")
        }
    }
}
