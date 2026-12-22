import QtQuick
import QtTest
import PlaosDesktop 1.0

Item {
    id: host
    width: 900
    height: 540
    property var assetProvider: ({"wallpaper/macos-forest-hires.png": Qt.resolvedUrl("dock-folder.svg")})
    DockCatalog { id: catalog }
    property QtObject inputRouter: QtObject {
        signal pointerPressed()
        function isPrimaryButton(button) { return button === Qt.LeftButton }
        function publishSurfaceEvent() {}
    }
    property QtObject desktopSettings: QtObject {
        property int reads: 0
        property var state: ({})
        signal domainStateChanged(string domain)
        function domainState(domain) { if (domain === "trackpad") reads++; return ({}) }
        function refreshDomain(domain) { return true }
    }
    Rectangle { id: wall; anchors.fill: parent; color: "#163149" }
    DockTile {
        id: tile
        dockOwner: host
        title: "示例应用"
        x: 8
        y: 200
    }
    property real pointerX: -1
    property real pointerY: -1
    property real fitAxisTranslation: 0
    property real separatorSpan: 40
    property bool verticalDock: false
    function fishScale(axis) { return 1 }
    function fishRectWidth(axis) { return tile.tileSize }
    function fishRectTranslation(axis) { return 0 }
    GlassSurface { id: glass; width: 180; height: 92; y: 80; backdropItem: wall }
    TrackpadSettingsPane { id: track; x: 245; y: 60; width: 500; height: 360 }
    TopBar { id: bar; width: parent.width; height: 32; wallpaperViewportHeight: host.height }
    SignalSpy { id: failed; target: bar; signalName: "wallpaperLoadFailed" }
    SignalSpy { id: actions; target: bar; signalName: "systemActionRequested" }
    SignalSpy { id: paints; signalName: "painted" }

    TestCase {
        name: "DesktopIdle"
        when: windowShown
        function test_dockArtwork() {
            const icon = findChild(tile, "dockTileArtwork")
            const badge = findChild(tile, "dockMonogram")
            const backup = findChild(tile, "dockBuiltinBackup")
            verify(badge.visible)
            for (const [bundle, name] of [["com.apple.finder", "finder"],
                    ["com.apple.apps.launcher", "launcher"], ["com.apple.Terminal", "terminal"],
                    ["com.apple.ActivityMonitor", "monitor"], ["com.apple.systempreferences", "settings"]]) {
                tile.bundleIdentifier = bundle
                tryCompare(icon, "status", Image.Ready)
                compare(icon.source, Qt.resolvedUrl("dock-" + name + ".svg"))
                verify(!badge.visible)
            }
            tile.iconSource = Qt.resolvedUrl("dock-folder.svg")
            tryCompare(icon, "status", Image.Ready)
            compare(icon.source, Qt.resolvedUrl("dock-folder.svg"))
            verify(!backup.visible)
            tile.iconSource = "qrc:/assets/fallback/fallback.svg"
            tryCompare(icon, "status", Image.Ready)
            compare(icon.source, Qt.resolvedUrl("dock-settings.svg"))
            ignoreWarning(/.*Cannot open.*missing-dock-icon.*/)
            tile.iconSource = Qt.resolvedUrl("missing-dock-icon.svg")
            tryCompare(icon, "status", Image.Error)
            tryCompare(backup, "status", Image.Ready)
            verify(backup.visible)
            tile.bundleIdentifier = ""
            tile.iconSource = ""
            const original = host.assetProvider
            const files = {}
            for (const entry of catalog.persistent.concat(catalog.recent)) {
                verify(entry.asset.startsWith("dock/icons/macos27/"), entry.asset)
                files[entry.asset] = Qt.resolvedUrl("dock-folder.svg")
            }
            const terminal = catalog.persistent.find(entry => entry.bundleIdentifier === "com.apple.Terminal")
            compare(terminal.asset, "dock/icons/macos27/05-终端.png")
            host.assetProvider = files
            tile.bundleIdentifier = terminal.bundleIdentifier
            tile.assetPath = terminal.asset
            tryCompare(icon, "status", Image.Ready)
            compare(icon.source, Qt.resolvedUrl("dock-folder.svg"))
            tile.bundleIdentifier = ""
            host.assetProvider = original
            for (const full of [false, true]) {
                tile.assetPath = "dock-wave3/trash-" + (full ? "full" : "empty") + ".png"
                tryCompare(icon, "status", Image.Ready)
                compare(icon.source, Qt.resolvedUrl(full ? "dock-trash-full.svg" : "dock-trash.svg"))
                // Managed Dock passes its own fallback as an explicit icon source.
                tile.iconSource = tile.builtinArtwork
                host.assetProvider = ({[tile.assetPath]: Qt.resolvedUrl("dock-folder.svg")})
                tryCompare(icon, "status", Image.Ready)
                compare(icon.source, Qt.resolvedUrl("dock-folder.svg"))
                host.assetProvider = original
                tile.iconSource = ""
            }
            tile.assetPath = ""
            verify(badge.visible)
        }
        function test_clockCadence() {
            const tick = findChild(bar, "menuBarClockTick")
            const saved = bar.menuState
            try {
                bar.menuState = {showClock: true}
                verify(tick.running)
                compare(tick.interval, 60000 - bar.now.getTime() % 60000)
                bar.menuState = {showSeconds: true}
                compare(tick.interval, 1000)
                bar.menuState = {blinkSeparatorsKnown: true, blinkSeparators: true}
                compare(tick.interval, 1000)
                bar.menuState = {showClock: false}
                verify(!tick.running)
            } finally {
                bar.menuState = saved
            }
        }
        function test_lockMenu() {
            const menu = findChild(bar, "appleSessionMenu")
            const logo = findChild(bar, "systemMenuIcon")
            const row = findChild(bar, "appleMenuLock")
            const logout = findChild(bar, "appleMenuLogout")
            for (const preview of [true, false]) {
                desktopSettings.state = {systemActions: {backend: "Planux desktop service",
                    canLock: !preview, canPreviewLock: preview}}
                actions.clear()
                mouseClick(logo)
                tryCompare(menu, "opened", true)
                tryCompare(row, "visible", true)
                compare(row.label, preview ? "锁屏预览" : "锁屏")
                tryVerify(() => row.y + row.height === logout.y)
                if (preview) {
                    mouseClick(row)
                } else {
                    keyClick(Qt.Key_Up)
                    keyClick(Qt.Key_Up)
                    verify(row.selected)
                    keyClick(Qt.Key_Return)
                }
                tryCompare(menu, "visible", false)
                compare(actions.count, 1)
                compare(actions.signalArguments[0][0], preview ? "lockPreview" : "lock")
            }
            desktopSettings.state = ({})
        }
        function test_systemMenuIcon() {
            const logo = findChild(bar, "systemMenuIcon")
            verify(logo !== null)
            tryCompare(logo, "status", Image.Ready)
            compare(String(logo.source).split("/").pop(), "moonveil.svg")
            verify(logo.paintedWidth > logo.paintedHeight)
            verify(logo.width <= logo.parent.width && logo.height <= logo.parent.height)
        }
        function initTestCase() {
            compare(GraphicsInfo.api, GraphicsInfo.Vulkan)
        }
        function test_glass() {
            const capture = findChild(glass, "moduleBackdropTexture")
            verify(capture !== null)
            const gpu = GraphicsInfo.api !== GraphicsInfo.Software
            console.log("Qt graphics API", GraphicsInfo.api)
            if (gpu) compare(capture.sourceItem, wall)
            glass.visible = false
            compare(capture.sourceItem, null)
            compare(capture.live, false)
            glass.visible = true
            glass.fallback = true
            compare(capture.sourceItem, null)
            glass.fallback = false
            compare(capture.sourceItem, gpu ? wall : null)
            compare(capture.live, gpu)
            if (gpu) {
                // Resume with the current background, not the pre-hide texture.
                waitForRendering(glass)
                const before = grabImage(glass).pixel(90, 46)
                glass.visible = false
                wall.color = "#ffcc55"
                wait(60)
                glass.visible = true
                tryVerify(() => String(grabImage(glass).pixel(90, 46)) !== String(before))
            }
            glass.variant = "dock"
            const dockCapture = Array.from(glass.children).find(child => child.live !== undefined && child !== capture)
            verify(dockCapture !== undefined)
            compare(dockCapture.sourceItem, gpu ? wall : null)
            glass.visible = false
            compare(dockCapture.sourceItem, null)
            compare(dockCapture.live, false)
            glass.visible = true
            compare(dockCapture.sourceItem, gpu ? wall : null)
        }
        function test_panelImage() {
            glass.visible = true
            glass.variant = "module"
            const image = Array.from(glass.children).find(child => child.fillMode !== undefined && child.source !== undefined)
            verify(image !== undefined)
            compare(String(image.source), "")
            glass.variant = "dock"
            compare(String(image.source), "")
            glass.variant = "panel"
            tryCompare(image, "status", Image.Ready)
            glass.visible = false
            compare(String(image.source), "")
        }
        function test_wallpaper() {
            const a = String(Qt.resolvedUrl("dock-folder.svg"))
            const b = String(Qt.resolvedUrl("dock-file.svg"))
            bar.wallpaperPresentation = {source: a, revision: 1}
            tryVerify(() => bar.wallpaperReady && String(bar.wallpaperImage.source) === a)
            const old = bar.wallpaperImage
            bar.wallpaperPresentation = {source: b, revision: 2}
            tryVerify(() => bar.wallpaperReady && String(bar.wallpaperImage.source) === b)
            compare(old.status, Image.Null)
            ignoreWarning(/.*Cannot open: .*absent.svg/)
            bar.wallpaperPresentation = {source: String(Qt.resolvedUrl("absent.svg")), revision: 3}
            tryCompare(failed, "count", 1)
            compare(String(bar.wallpaperImage.source), b)
            compare(bar.wallpaperImage.status, Image.Ready)
            bar.wallpaperPresentation = {source: a, revision: 4}
            bar.wallpaperPresentation = {source: b, revision: 5}
            tryVerify(() => bar.wallpaperReady && String(bar.wallpaperImage.source) === b)
            compare(findChild(bar, "menuBarWallpaperCandidate").status, Image.Null)
        }
        function test_gesture() {
            const preview = findChild(track, "trackpadGesturePreview")
            const scroll = findChild(track, "trackpadScroll")
            verify(preview !== null && scroll !== null)
            paints.target = preview
            tryVerify(() => paints.count > 0)
            tryVerify(() => preview.phase > 0)
            scroll.contentY = preview.height + 1
            wait(100)
            const stopped = preview.phase
            paints.clear()
            wait(250)
            compare(preview.phase, stopped)
            compare(paints.count, 0)
            scroll.contentY = 0
            tryVerify(() => preview.phase > 0)
            track.hostPresented = false
            wait(100)
            const hidden = preview.phase
            const reads = desktopSettings.reads
            desktopSettings.domainStateChanged("trackpad")
            compare(desktopSettings.reads, reads)
            paints.clear()
            track.demo = "scroll"
            wait(220)
            compare(preview.phase, hidden)
            compare(paints.count, 0)
            track.hostPresented = true
            tryVerify(() => desktopSettings.reads > reads)
            tryVerify(() => preview.phase > 0)
            tryVerify(() => paints.count > 0)
        }
    }
}
