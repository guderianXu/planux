import QtQuick
import QtQuick.Controls
import QtTest
import PlaosDesktop
import PlaosDesktop.WindowControls

Item {
    id: host
    width: 1280
    height: 800
    FinderFileActionDialog { id: rename; anchors.centerIn: parent }
    FinderOpenWithDialog { id: other; anchors.centerIn: parent }
    FinderInformationDialog { id: info; anchors.centerIn: parent }
    FinderDefaultApplicationDialog { id: defaults; anchors.centerIn: parent }
    Rectangle {
        id: wallpaper
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: "red" }
            GradientStop { position: 1; color: "blue" }
        }
    }
    PopupGlass { id: panel; anchors.fill: parent; visible: false; shadowEnabled: false }
    BrightnessOsd {
        id: hud
        controller: ({available:true, confirmed:true, actualPercent:63})
        darkMode: ThemeTokens.isDark
    }
    DockStackPreview {
        id: stack
        anchorX: host.width/2; anchorY: host.height-40
        items: [{title:"文档", folder:true}, {title:"Notes.txt"}]
    }
    TestCase {
        name: "GlassDialog"
        when: windowShown
        function test_frostedWallpaper() {
            host.width = host.Window.width
            host.height = host.Window.height
            ThemeTokens.mode = "light"
            panel.visible = true
            verify(panel.frosted)
            const size = Qt.size(16, 10)
            verify(wallpaper.grabToImage(result => ThemeTokens.frostSample = {grab: result, size: size}, size))
            tryVerify(() => ThemeTokens.frostSample !== null)
            // The original item is now hidden. A simple translucent tint
            // cannot account for the two different hues across this panel.
            wallpaper.visible = false
            tryVerify(function() {
                const pixels = grabImage(panel)
                return pixels.red(40, 120) > pixels.blue(40, 120) + 20
                    && pixels.blue(host.width - 40, 120) > pixels.red(host.width - 40, 120) + 20
            })
            const light = grabImage(panel)
            // The small sample must interpolate smoothly rather than showing
            // a nearest-neighbour colour step every 1/16 of the window.
            let largestStep = 0
            for (let x = 41; x < host.width - 40; ++x)
                largestStep = Math.max(largestStep, Math.abs(light.red(x, 120) - light.red(x - 1, 120)))
            verify(largestStep <= 2, "sample step: " + largestStep)
            ThemeTokens.mode = "dark"
            tryVerify(() => grabImage(panel).red(40, 120) < light.red(40, 120) - 60)
            ThemeTokens.reduceTransparency = true
            verify(!panel.frosted)
            tryVerify(function() {
                const pixels = grabImage(panel)
                return Math.abs(pixels.red(40, 120) - pixels.red(host.width - 40, 120)) < 3
            })
            ThemeTokens.frostSample = null
            ThemeTokens.reduceTransparency = false
            ThemeTokens.mode = "system"
            panel.visible = false
        }
        function test_hudAndStack() {
            const initial = WindowStyle.reduceMotion
            try {
                WindowStyle.reduceMotion = false
                stack.expanded = true
                hud.showForShortcut()
                tryVerify(() => hud.opacity > 0 && stack.opacity > 0)
                hud.hideHud()
                stack.expanded = false
                verify(!stack.enabled)
                const brightness = hud.opacity
                const folder = stack.opacity
                hud.showForShortcut()
                stack.expanded = true
                compare(hud.opacity, brightness)
                compare(stack.opacity, folder)
                WindowStyle.reduceMotion = true
                compare(stack.opacity, 1)
                compare(stack.scale, 1)
                compare(hud.opacity, 1)
                compare(hud.scale, 1)
                compare(hud.displayedPercent, 63)
                const backing = findChild(hud, "brightnessOsdPanel")
                verify(backing.visible)
                ThemeTokens.reduceTransparency = true
                tryCompare(backing, "opaque", true)
                compare(backing.color.a, 1)
                hud.compositorGlass = true
                verify(!backing.visible)
                verify(hud.visible)
                stack.listMode = true
                hud.hideHud()
                stack.expanded = false
                verify(!hud.visible && !stack.visible)
            } finally {
                hud.compositorGlass = false
                hud.hideHud()
                stack.expanded = false
                stack.listMode = false
                ThemeTokens.reduceTransparency = false
                WindowStyle.reduceMotion = initial
            }
        }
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
