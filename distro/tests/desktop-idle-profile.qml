import QtQuick
import QtTest
import PlaosDesktop 1.0

Item {
    id: host
    width: 900
    height: 540
    property var assetProvider: ({"wallpaper/macos-forest-hires.png": Qt.resolvedUrl("245668.svg")})
    property QtObject inputRouter: QtObject { signal pointerPressed() }
    Rectangle { id: wall; anchors.fill: parent; color: "#163149" }
    GlassSurface { width: 180; height: 92; y: 80; backdropItem: wall }
    TrackpadSettingsPane { id: track; x: 245; y: 60; width: 500; height: 360 }
    TopBar { id: bar; width: parent.width; wallpaperViewportHeight: host.height }
    SignalSpy { id: paints; signalName: "painted" }
    TestCase {
        name: "IdleProfile"
        when: windowShown
        function test_sample() {
            compare(GraphicsInfo.api, GraphicsInfo.Vulkan)
            const preview = findChild(track, "trackpadGesturePreview")
            paints.target = preview
            tryVerify(() => paints.count > 0)
            for (const color of ["245668", "76436b"]) {
                const url = String(Qt.resolvedUrl(color + ".svg"))
                bar.wallpaperPresentation = {source: url, revision: bar.wallpaperRevision + 1}
                tryVerify(() => bar.wallpaperReady && String(bar.wallpaperImage.source) === url)
                compare(bar.wallpaperImage.sourceSize.width, 3840)
                wait(150)
            }
            const scroll = findChild(track, "trackpadScroll")
            scroll.contentY = preview.height + 1
            wait(350)
            verify(scroll.contentY > preview.height)
            paints.clear()
            console.log("sample-ready", GraphicsInfo.api)
            wait(1000)
            console.log("offscreen-paints", paints.count)
        }
    }
}
