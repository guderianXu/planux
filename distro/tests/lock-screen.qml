import QtQuick
import QtTest

Item {
    width: 1280
    height: 800
    LockPreview {
        id: preview
        accountName: "planux"
        reduceMotion: true
    }
    TestCase {
        name: "LockScreen"
        when: windowShown
        function test_background() {
            const wallpaper = findChild(preview, "lockWallpaper")
            compare(preview.wallpaperSource, Qt.resolvedUrl("tide-moon.png"))
            tryCompare(wallpaper, "status", Image.Ready)
            compare(wallpaper.fillMode, Image.PreserveAspectCrop)
            preview.wallpaperSource = Qt.resolvedUrl("dock-folder.svg")
            tryCompare(wallpaper, "status", Image.Ready)
            compare(wallpaper.source, preview.wallpaperSource)
            preview.wallpaperSource = Qt.resolvedUrl("tide-moon.png")
            tryCompare(wallpaper, "status", Image.Ready)
        }
        function test_moonveil() {
            preview.width = 1024
            preview.height = 768
            const logo = findChild(preview, "lockMoonveil")
            const sheet = findChild(preview, "lockMoonveilSheet")
            tryCompare(sheet, "status", Image.Ready)
            compare(logo.frame, 75)
            verify(logo.clip && logo.visible)
            compare(sheet.width, logo.width * 12)
            compare(sheet.height, logo.height * 10)
            preview.reduceMotion = false
            tryVerify(() => logo.frame > 2 && logo.frame < 75)
            const first = logo.frame
            tryVerify(() => logo.frame > first)
            preview.reduceMotion = true
            compare(logo.frame, 75)
            mouseClick(logo)
            tryCompare(preview, "showingPassword", true)
            keyClick(Qt.Key_Escape)
            verify(!preview.showingPassword)
        }
        function test_preview() {
            const wallpaper = findChild(preview, "lockWallpaper")
            const clock = findChild(preview, "lockClock")
            const account = findChild(preview, "lockAccount")
            const field = findChild(preview, "lockPassword")
            const error = findChild(preview, "lockError")
            const exit = findChild(preview, "closeLockPreview")
            for (const size of [Qt.size(1280, 800), Qt.size(1024, 768), Qt.size(800, 600)]) {
                preview.width = size.width
                preview.height = size.height
                waitForRendering(preview)
                tryCompare(wallpaper, "status", Image.Ready)
                compare(wallpaper.source, preview.wallpaperSource)
                compare(wallpaper.width, size.width)
                compare(wallpaper.height, size.height)
                verify(clock.y + clock.height < account.mapToItem(preview, 0, 0).y)
                verify(exit.visible && !field.visible)
                mouseClick(account)
                tryCompare(field, "activeFocus", true)
                verify(field.readOnly)
                keyClick(Qt.Key_Return)
                tryCompare(error, "visible", true)
                verify(error.mapToItem(preview, 0, error.height).y <= size.height)
                keyClick(Qt.Key_Escape)
                verify(!field.visible && !error.visible)
            }
            preview.secureMode = true
            verify(!exit.visible)
            preview.revealPassword()
            verify(!field.readOnly)
        }
    }
}
