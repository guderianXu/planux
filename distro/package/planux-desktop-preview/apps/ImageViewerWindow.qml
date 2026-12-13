import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import MacosDesktop 1.0
import MacosDesktop.WindowControls

AppWindow {
    id: viewer
    objectName: "imageViewerWindow"
    fixtureKind: "image-viewer"
    bundleIdentifier: "org.planux.ImageViewer"
    transientParent: null
    width: compositorManagedGeometry ? compositorGeometryWidth : Math.min(880, parentWindow.width - 48)
    height: compositorManagedGeometry ? compositorGeometryHeight : Math.min(640, parentWindow.height - 92)
    title: (path ? path.split("/").pop() + " — " : "") + "图片查看器"
    onClosing: function(event) { event.accepted = false; closeFixture() }
    property string path: ""
    property var siblings: []
    property var listing: null
    property string listingPath: ""
    property bool rescan: false
    property int turns: 0
    property real zoom: 0
    readonly property bool rotated: turns % 2 !== 0
    readonly property bool ready: photo.status === Image.Ready
    readonly property real iw: Math.max(1, rotated ? photo.implicitHeight : photo.implicitWidth)
    readonly property real ih: Math.max(1, rotated ? photo.implicitWidth : photo.implicitHeight)
    readonly property real factor: zoom || Math.min(1, viewport.width / iw, viewport.height / ih)
    function scan() {
        if (!listing) listing = planuxApps.createJob(viewer)
        if (listing.busy) { rescan = true; listing.cancel(); return }
        rescan = false
        listingPath = path
        listing.start("images", [path], "", false)
    }
    function openImage(file) {
        showFixture("image-viewer")
        if (file) {
            path = file
            siblings = []
            resetView()
            scan()
        } else if (!path) Qt.callLater(choose)
    }
    function resetView() { turns = 0; resizeView(0) }
    function resizeView(value) {
        zoom = value ? Math.max(0.02, Math.min(16, value)) : 0
        Qt.callLater(function() {
            viewport.contentX = Math.max(0, (viewport.contentWidth - viewport.width) / 2)
            viewport.contentY = Math.max(0, (viewport.contentHeight - viewport.height) / 2)
        })
    }
    function choose() { picker.choose(false, path) }
    function command(action) {
        if (action === "openImage") { choose(); return }
        if (action === "prevImage" || action === "nextImage") {
            const n = siblings.length
            if (n) {
                path = siblings[(siblings.indexOf(path) + (action === "nextImage" ? 1 : -1) + n) % n]
                resetView()
            }
            return
        }
        if (!ready) return
        if (action === "rotate") { turns = (turns + 1) % 4; resizeView(zoom) }
        if (action === "larger") resizeView(factor * 1.25)
        if (action === "smaller") resizeView(factor / 1.25)
        if (action === "fit") resizeView(0)
        if (action === "actual") resizeView(1)
    }
    Connections {
        target: viewer.listing
        function onFinished() {
            if (!viewer.path) return
            if (viewer.path !== viewer.listingPath || viewer.rescan) { viewer.scan(); return }
            viewer.siblings = viewer.listing.result.paths || []
        }
    }
    onFixtureVisibleChanged: if (!fixtureVisible) {
        picker.close()
        path = ""
        siblings = []
        if (listing) listing.cancel()
    }
    PlanuxFileDialog { id: picker; parent: viewer.contentItem; onChosen: function(path) { viewer.openImage(path) } }
    WindowFrame {
        anchors.fill: parent
        frameActive: viewer.active
        lightStyle: !ThemeTokens.isDark
        showTitle: false
        onCloseRequested: viewer.closeFixture()
        onMinimizeRequested: viewer.minimizeFixture()
        onMaximizeRequested: viewer.toggleWindowMaximized()
        onZoomRequested: viewer.toggleWindowMaximized()
        onFullscreenRequested: viewer.toggleWindowFullscreen()
        titleBarContent: Component {
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 94
                anchors.rightMargin: 10
                Label { text: viewer.title; textFormat: Text.PlainText; Layout.fillWidth: true; elide: Text.ElideMiddle; color: ThemeTokens.textStrong }
                Button { text: "打开…"; onClicked: viewer.choose() }
            }
        }
        contentItem: ColumnLayout {
            anchors.fill: parent
            spacing: 0
            Rectangle {
                Layout.fillWidth: true
                Layout.fillHeight: true
                color: "#202329"
                Flickable {
                    id: viewport
                    anchors.fill: parent
                    clip: true
                    boundsBehavior: Flickable.StopAtBounds
                    contentWidth: Math.max(width, viewer.iw * viewer.factor)
                    contentHeight: Math.max(height, viewer.ih * viewer.factor)
                    Image {
                        id: photo
                        anchors.centerIn: parent
                        asynchronous: true
                        cache: false
                        autoTransform: true
                        source: viewer.path ? planuxApps.fileUrl(viewer.path) : ""
                        width: implicitWidth * viewer.factor
                        height: implicitHeight * viewer.factor
                        rotation: viewer.turns * 90
                        smooth: true
                    }
                    WheelHandler {
                        onWheel: function(event) {
                            viewer.command(event.angleDelta.y > 0 ? "larger" : "smaller")
                            event.accepted = true
                        }
                    }
                }
                Label {
                    anchors.centerIn: parent
                    color: "#e6e9ef"
                    visible: !viewer.ready
                    text: !viewer.path ? "打开或拖入图片" : photo.status === Image.Error ? "无法读取此图片，请检查格式或文件大小" : "正在载入…"
                }
                DropArea {
                    anchors.fill: parent
                    onDropped: function(drop) {
                        if (!drop.hasUrls) return
                        const file = planuxApps.localPath(drop.urls[0])
                        if (file) { viewer.openImage(file); drop.accept(Qt.CopyAction) }
                    }
                }
            }
            RowLayout {
                Layout.alignment: Qt.AlignHCenter
                Layout.margins: 6
                Repeater {
                    model: [["prevImage", "上一张"], ["nextImage", "下一张"], ["smaller", "−"], ["larger", "+"],
                            ["fit", "适应"], ["actual", "原大"], ["rotate", "旋转"]]
                    Button {
                        required property var modelData
                        required property int index
                        text: modelData[1]
                        implicitWidth: index === 2 || index === 3 ? 34 : 62
                        enabled: index < 2 ? viewer.siblings.length > 1 : viewer.ready
                        onClicked: viewer.command(modelData[0])
                    }
                }
                Label {
                    visible: viewer.ready && viewer.width > 610
                    text: photo.implicitWidth + " × " + photo.implicitHeight + "   " + Math.round(viewer.factor * 100) + "%"
                    color: ThemeTokens.mutedText
                }
            }
        }
    }
    Shortcut { sequence: "Ctrl+O"; enabled: viewer.active && !picker.visible; onActivated: viewer.choose() }
    Shortcut { sequence: "Ctrl+W"; enabled: viewer.active && !picker.visible; onActivated: viewer.closeFixture() }
    Shortcut { sequence: "Left"; enabled: viewer.active && !picker.visible; onActivated: viewer.command("prevImage") }
    Shortcut { sequence: "Right"; enabled: viewer.active && !picker.visible; onActivated: viewer.command("nextImage") }
    Shortcut { sequence: "R"; enabled: viewer.active && !picker.visible; onActivated: viewer.command("rotate") }
    Shortcut { sequence: "Ctrl+0"; enabled: viewer.active && !picker.visible; onActivated: viewer.command("fit") }
}
