import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Files
import MacosDesktop 1.0
import MacosDesktop.WindowControls

AppWindow {
    id: viewer
    objectName: "imageViewerWindow"
    fixtureKind: "image-viewer"
    bundleIdentifier: "org.planux.ImageViewer"
    transientParent: null
    width: compositorManagedGeometry ? compositorGeometryWidth : Math.min(1080, parentWindow.width - 48)
    height: compositorManagedGeometry ? compositorGeometryHeight : Math.min(760, parentWindow.height - 92)
    title: (dirty ? "• " : "") + (path ? path.split("/").pop() + " — " : "") + "图片查看器"
    onClosing: function(event) { event.accepted = false; requestClose() }
    property var session: planuxApps.createViewer(viewer)
    property string path: ""
    property var siblings: []
    property var listing: null
    property string listingPath: ""
    property bool rescan: false
    property int page: 1
    property real zoom: 0
    property bool toolsVisible: true
    property bool strip: true
    property bool inspector: false
    property bool editing: false
    property bool checker: true
    property string tool: ""
    property string ink: "#ff564a"
    property var history: []
    property var future: []
    property var pendingAction: null
    property string failure: ""
    property var trashModel: null
    property string trashPending: ""
    property var batchPaths: []
    property bool clipboardPicture: false
    readonly property bool dirty: history.length > 0 || clipboardPicture
    readonly property bool rotated: history.filter(item => item.kind === "rotate").length % 2 !== 0
    readonly property bool ready: photo.status === Image.Ready
    readonly property bool busy: !!session && !!session.task
    readonly property bool pdf: path.toLowerCase().endsWith(".pdf")
    readonly property bool raster: !!session && session.bands > 0
    readonly property bool tiffPath: /\.(tiff?|btf)$/i.test(path)
    readonly property bool immersive: visibility === Window.FullScreen || compositorState.fullscreen === true
    readonly property int current: siblings.indexOf(path)
    readonly property int iw: Math.max(1, session ? session.dimensions.width : 1)
    readonly property int ih: Math.max(1, session ? session.dimensions.height : 1)
    readonly property real factor: zoom || Math.min(1, viewport.width / iw, viewport.height / ih)
    readonly property bool shortcuts: active && !session.choosing && !picker.visible && !destination.visible && !folder.visible
        && !discard.visible && !saveOptions.visible && !tone.visible && !recognition.visible
        && !overwrite.visible && !trashConfirm.visible && !caption.activeFocus && !more.visible
        && !pyramid.visible && !pixelJump.visible
    onReadyChanged: if (ready) { warm.restart(); details.restart() }
    onBusyChanged: if (!busy && ready && raster) details.restart()
    onSiblingsChanged: warm.restart()
    onImmersiveChanged: wake()
    onFixtureVisibleChanged: if (!fixtureVisible) {
        picker.close()
        destination.close()
        folder.close()
        slideshow.stop()
        if (listing) listing.cancel()
        listingPath = ""
        path = ""
        siblings = []
        clearEdits()
        if (session) { session.dismissChooser(); session.reset() }
    }

    function wake() { toolsVisible = true; idle.restart() }
    function coordinates(col, row) {
        if (col < 0 || row < 0 || col >= iw || row >= ih) return "移动指针查看像元坐标"
        const pixel = "列 " + col + "   行 " + row
        const affine = session.affine
        if (affine.length !== 6) return pixel
        const east = affine[0] + (col + 0.5) * affine[1] + (row + 0.5) * affine[2]
        const north = affine[3] + (col + 0.5) * affine[4] + (row + 0.5) * affine[5]
        return pixel + "    X " + east.toFixed(6) + "   Y " + north.toFixed(6)
    }
    function jumpTo(col, row) {
        resizeView(1)
        viewport.contentX = Math.max(0, Math.min(viewport.contentWidth - viewport.width, col + 0.5 - viewport.width / 2))
        viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height, row + 0.5 - viewport.height / 2))
        details.restart()
    }
    function tell(message) { toast.text = message; toastTimer.restart() }
    function guard(action) {
        if (busy && session.task !== "正在载入") { tell("请等待当前操作完成，或先取消"); return }
        if (!dirty) { action(); return }
        pendingAction = action
        discard.open()
    }
    function requestClose() { guard(function() { viewer.closeFixture() }) }
    function trashFinished() {
        if (!trashPending || trashModel.operationBusy) return
        const previous = trashPending
        trashPending = ""
        if (trashModel.errorMessage) { tell(trashModel.errorMessage); return }
        const index = siblings.indexOf(previous)
        siblings = siblings.filter(item => item !== previous)
        if (path !== previous) return
        if (siblings.length) loadFile(siblings[Math.min(Math.max(index, 0), siblings.length - 1)], 1)
        else { session.reset(); path = ""; clearEdits() }
        tell("已移入废纸篓")
    }
    Connections {
        target: viewer.trashModel
        function onOperationBusyChanged() { Qt.callLater(viewer.trashFinished) }
    }
    function clearEdits() {
        history = []
        future = []
        clipboardPicture = false
        tool = ""
        editing = false
        failure = ""
        zoom = 0
        toastTimer.stop()
        page = 1
    }
    function scan() {
        if (!listing) listing = planuxApps.createJob(viewer)
        if (listing.busy) { rescan = true; listing.cancel(); return }
        rescan = false
        listingPath = path
        listing.start("images", [path], "", false)
    }
    function loadFile(file, number) {
        clearEdits()
        path = file
        page = number
        wake()
        const edge = Math.ceil(Math.max(width, height) * Screen.devicePixelRatio / 512) * 512
        session.load(file, pdf ? 2400 : Math.max(1536, edge), page)
    }
    function openPaths(files) {
        if (!files.length) return
        guard(function() {
            slideshow.stop()
            listingPath = ""
            if (listing) listing.cancel()
            siblings = files
            loadFile(files[0], 1)
            if (files.length === 1 && !pdf) scan()
        })
    }
    function openImage(file) {
        showFixture("image-viewer")
        if (file) openPaths([file])
        else if (!path && !ready) Qt.callLater(choose)
    }
    function choose() {
        slideshow.stop()
        if (session.choose("open", path, "")) return
        if (path) picker.currentFolder = planuxApps.fileUrl(path.slice(0, path.lastIndexOf("/")) || "/")
        picker.open()
    }
    function go(index) {
        if (index < 0 || index >= siblings.length || index === current) return
        guard(function() { loadFile(siblings[index], 1) })
    }
    function step(amount) {
        if (pdf && page + amount >= 1 && page + amount <= session.pages) {
            guard(function() { loadFile(path, page + amount) })
        } else if (siblings.length > 1) go((current + amount + siblings.length) % siblings.length)
    }
    function resizeView(value, px, py) {
        const anchorX = px === undefined ? viewport.width / 2 : px
        const anchorY = py === undefined ? viewport.height / 2 : py
        const oldFactor = Math.max(0.00001, factor)
        const imageX = (viewport.contentX + anchorX - picture.x) / oldFactor
        const imageY = (viewport.contentY + anchorY - picture.y) / oldFactor
        zoom = value ? Math.max(0.00001, Math.min(32, value)) : 0
        viewport.contentX = Math.max(0, Math.min(viewport.contentWidth - viewport.width, imageX * factor + picture.x - anchorX))
        viewport.contentY = Math.max(0, Math.min(viewport.contentHeight - viewport.height, imageY * factor + picture.y - anchorY))
        details.restart()
        wake()
    }
    function edit(operation) {
        if (!ready || busy || session.animated || raster) return
        if (history.length >= 60) { tell("已达到 60 步，请先另存"); return }
        slideshow.stop()
        history = history.concat([operation])
        future = []
        session.render(history)
        if (["crop", "rotate"].includes(operation.kind)) resizeView(0)
        tool = ""
    }
    function undo(redo) {
        if (busy || (redo ? !future.length : !history.length)) return
        if (redo) {
            history = history.concat([future[future.length - 1]])
            future = future.slice(0, -1)
        } else {
            future = future.concat([history[history.length - 1]])
            history = history.slice(0, -1)
        }
        session.render(history)
        resizeView(0)
    }
    function saveAs(batch) {
        if (busy || !ready) return
        slideshow.stop()
        batchPaths = batch ? siblings.slice() : []
        limit.value = batch ? 2048 : raster ? 3072 : 0
        saveOptions.open()
    }
    function command(action) {
        switch (action) {
        case "openImage": choose(); break
        case "prevImage": step(-1); break
        case "nextImage": step(1); break
        case "rotate": edit({kind:"rotate"}); break
        case "larger": resizeView(factor * 1.25); break
        case "smaller": resizeView(factor / 1.25); break
        case "fit": resizeView(0); break
        case "actual": resizeView(1); break
        case "pictureInfo": case "info": inspector = !inspector; break
        case "savePicture":
            if (ready && !busy && dirty && !session.animated && /\.(png|jpe?g|bmp)$/i.test(path)) overwrite.open()
            else saveAs(false)
            break
        case "exportPicture": saveAs(false); break
        case "copyPicture": session.copy(); break
        case "pastePicture": guard(function() { session.paste() }); break
        case "readText": slideshow.stop(); session.ocr(); break
        case "play":
            if (session.animated) session.toggleAnimation()
            else if ((siblings.length > 1 || session.pages > 1) && !dirty) slideshow.running = !slideshow.running
            wake()
            break
        }
    }
    Connections {
        target: viewer.listing
        function onFinished() {
            if (!viewer.path || !viewer.listingPath) return
            if (viewer.rescan) { viewer.scan(); return }
            if (viewer.path !== viewer.listingPath) return
            const result = viewer.listing.result
            if (result.paths && result.paths.length) viewer.siblings = result.paths
            if (result.limited) viewer.tell("目录过大，仅列出前 5 万张和当前图片")
            if (result.error) viewer.tell(result.error)
        }
    }
    Connections {
        target: viewer.session
        function onChosen(mode, paths) {
            if (!viewer.fixtureVisible) return
            if (mode === "open") viewer.openPaths(paths)
            else if (mode === "folder") viewer.session.batch(viewer.batchPaths, paths[0], format.currentText, limit.value, quality.value)
            else if (mode === "save") viewer.session.exportTo(paths[0], limit.value, quality.value, true)
        }
        function onFailed(error) { viewer.failure = error; slideshow.stop() }
        function onNotice(message) { viewer.tell(message) }
        function onSaved(target) {
            if (target === viewer.path) viewer.loadFile(target, 1)
            viewer.tell("已保存到 " + target)
        }
        function onPasted() {
            viewer.clearEdits()
            viewer.path = ""
            viewer.siblings = []
            viewer.clipboardPicture = true
            slideshow.stop()
        }
        function onRecognized(text) { recognizedText.text = text || "未识别到文字"; recognition.open() }
    }
    Timer {
        id: idle; interval: 2600
        onTriggered: if (viewer.ready && !viewer.editing && !barHover.hovered && !more.visible) viewer.toolsVisible = false
    }
    Timer { id: toastTimer; interval: 4200 }
    Timer {
        id: warm; interval: 140
        onTriggered: {
            const count = viewer.siblings.length, index = viewer.current
            if (!viewer.ready || viewer.raster || count < 2 || index < 0) return
            const paths = [viewer.siblings[(index + 1) % count]]
            if (count > 2) paths.push(viewer.siblings[(index + count - 1) % count])
            viewer.session.preload(paths)
        }
    }
    Timer {
        id: details; interval: viewer.raster ? 90 : 150
        onTriggered: {
            if (!viewer.ready || !viewer.session.canDetail) return
            const scale = viewer.factor
            const edge = Math.ceil(Math.max(viewport.width, viewport.height) * Screen.devicePixelRatio)
            if ((viewer.raster && !viewer.zoom) || (picture.width * Screen.devicePixelRatio <= photo.implicitWidth && picture.height * Screen.devicePixelRatio <= photo.implicitHeight))
                viewer.session.zoomRegion(Qt.rect(0, 0, 0, 0), 0)
            else viewer.session.zoomRegion(Qt.rect((viewport.contentX - picture.x) / scale, (viewport.contentY - picture.y) / scale,
                                                   viewport.width / scale, viewport.height / scale), edge)
        }
    }
    Timer {
        id: slideshow; interval: 3500; repeat: true
        onTriggered: {
            if (viewer.busy) return
            if (viewer.pdf && viewer.page === viewer.session.pages && viewer.siblings.length === 1) stop()
            else viewer.step(1)
        }
    }
    component Tool: ToolButton {
        id: control
        property string tip: ""
        property bool chosen: false
        implicitHeight: 32
        implicitWidth: Math.max(34, label.implicitWidth + 16)
        Accessible.name: tip || text
        ToolTip.text: tip
        ToolTip.visible: tip !== "" && hovered
        ToolTip.delay: 500
        contentItem: Text {
            id: label
            text: control.text
            font.pixelSize: 14
            color: control.chosen ? "#8dbaff" : "#f0f3fa"
            opacity: control.enabled ? 1 : 0.36
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 7
            color: control.chosen ? "#414f6a" : control.hovered || control.down ? "#495261" : "transparent"
            border.color: control.visualFocus ? "#99c7ff" : "transparent"
        }
    }
    WindowFrame {
        anchors.fill: parent
        frameActive: viewer.active
        lightStyle: !ThemeTokens.isDark
        showTitle: false
        titleBarHeight: viewer.immersive && !viewer.toolsVisible ? 0 : 48
        onCloseRequested: viewer.requestClose()
        onMinimizeRequested: viewer.minimizeFixture()
        onMaximizeRequested: viewer.toggleWindowMaximized()
        onZoomRequested: viewer.toggleWindowMaximized()
        onFullscreenRequested: viewer.toggleWindowFullscreen()
        titleBarContent: Component {
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 94
                anchors.rightMargin: 10
                visible: height > 0
                Label {
                    text: viewer.title; textFormat: Text.PlainText; Layout.fillWidth: true
                    elide: Text.ElideMiddle; font.bold: true; color: ThemeTokens.textStrong
                }
                Label {
                    visible: viewer.width > 540 && (viewer.pdf || viewer.siblings.length > 1)
                    text: viewer.pdf ? "第 " + viewer.page + " / " + viewer.session.pages + " 页"
                                     : (viewer.current + 1) + " / " + viewer.siblings.length
                    color: ThemeTokens.mutedText
                }
                ToolButton { text: "打开"; onClicked: viewer.choose() }
                ToolButton { text: "信息"; visible: viewer.width > 490; enabled: viewer.ready; checked: viewer.inspector; onClicked: viewer.inspector = !viewer.inspector }
                ToolButton {
                    visible: !viewer.tiffPath
                    text: viewer.editing ? "完成" : "编辑"; enabled: viewer.ready && !viewer.session.animated
                    onClicked: { viewer.tool = ""; viewer.editing = !viewer.editing; slideshow.stop(); viewer.wake() }
                }
                ToolButton { text: "•••"; Accessible.name: "更多操作"; onClicked: more.popup(viewer.contentItem, Math.max(0, viewer.width - more.width - 10), 42) }
            }
        }
        contentItem: ColumnLayout {
            anchors.fill: parent
            spacing: 0
            Rectangle {
                Layout.fillWidth: true; implicitHeight: editor.implicitHeight + 12
                visible: viewer.editing
                color: "#282f39"
                Flow {
                    id: editor
                    width: parent.width - 16
                    anchors.centerIn: parent
                    spacing: 3
                    Repeater {
                        model: [["crop","裁剪"],["pen","画笔"],["arrow","箭头"],["rect","矩形"],["ellipse","椭圆"],["mosaic","马赛克"],["text","文字"]]
                        Tool {
                            required property var modelData
                            text: modelData[1]; chosen: viewer.tool === modelData[0]
                            onClicked: { viewer.tool = chosen ? "" : modelData[0]; if (viewer.tool === "text") caption.forceActiveFocus() }
                        }
                    }
                    TextField { id: caption; width: 132; height: 32; visible: viewer.tool === "text"; placeholderText: "填写后点击图片"; maximumLength: 120 }
                    Repeater {
                        model: ["#ff564a","#ffcc33","#58c6ff","#ffffff","#191919"]
                        ToolButton {
                            required property string modelData
                            width: 24; height: 32; Accessible.name: "画笔颜色 " + modelData
                            contentItem: Item {
                                Rectangle {
                                    anchors.centerIn: parent; width: 17; height: 17; radius: 9
                                    color: modelData; border.color: "#98c7ff"; border.width: viewer.ink === modelData ? 3 : 0
                                }
                            }
                            onClicked: viewer.ink = modelData
                        }
                    }
                    Tool { text: "翻转"; onClicked: viewer.edit({kind:"flip"}) }
                    Tool { text: "调色"; onClicked: tone.open() }
                    Tool { text: "撤销"; enabled: viewer.history.length > 0; onClicked: viewer.undo(false) }
                    Tool { text: "重做"; enabled: viewer.future.length > 0; onClicked: viewer.undo(true) }
                    Tool { text: "另存…"; onClicked: viewer.saveAs(false) }
                }
            }
            RowLayout {
                Layout.fillWidth: true; Layout.fillHeight: true; spacing: 0
                Rectangle {
                    id: stage
                    Layout.fillWidth: true; Layout.fillHeight: true
                    color: "#15181e"; clip: true
                    HoverHandler { id: pointer; onPointChanged: viewer.wake() }
                    ProgressBar {
                        z: 1; anchors.left: parent.left; anchors.right: parent.right
                        anchors.top: parent.top; height: 4
                        visible: viewer.raster && viewer.session.readingDetail
                        indeterminate: visible
                    }
                    Image {
                        x: Math.max(0, picture.x - viewport.contentX)
                        y: Math.max(0, picture.y - viewport.contentY)
                        width: Math.min(viewport.width, picture.width)
                        height: Math.min(viewport.height, picture.height)
                        visible: viewer.ready && viewer.checker && viewer.session.info["透明通道"] === "是"
                        source: visible ? "image://planuxpreview/checker" : ""
                        fillMode: Image.Tile
                    }
                    Flickable {
                        id: viewport
                        objectName: "photoViewport"
                        anchors.fill: parent
                        clip: true
                        boundsBehavior: Flickable.StopAtBounds
                        interactive: !viewer.tool && !pinch.active
                        contentWidth: Math.max(width, picture.width)
                        contentHeight: Math.max(height, picture.height)
                        onContentXChanged: details.restart()
                        onContentYChanged: details.restart()
                        onWidthChanged: details.restart()
                        onHeightChanged: details.restart()
                        Item {
                            id: picture
                            anchors.centerIn: parent
                            width: viewer.iw * viewer.factor; height: viewer.ih * viewer.factor
                            Image {
                                id: photo
                                objectName: "previewImage"
                                anchors.fill: parent
                                source: viewer.session ? viewer.session.source : ""
                                cache: false
                                smooth: viewer.factor < 6
                            }
                            Image {
                                visible: viewer.raster && detailImage.visible
                                x: detailImage.x; y: detailImage.y
                                width: detailImage.width; height: detailImage.height
                                source: visible && viewer.checker ? "image://planuxpreview/checker" : ""
                                fillMode: Image.Tile
                                Rectangle { anchors.fill: parent; visible: !viewer.checker; color: stage.color }
                            }
                            Image {
                                id: detailImage
                                source: viewer.session ? viewer.session.detail : ""
                                cache: false
                                visible: source.toString().length > 0
                                x: viewer.session.region.x * viewer.factor
                                y: viewer.session.region.y * viewer.factor
                                width: viewer.session.region.width * viewer.factor
                                height: viewer.session.region.height * viewer.factor
                                smooth: viewer.factor < 6
                            }
                        }
                    }
                    WheelHandler {
                        onWheel: function(event) {
                            const delta = event.angleDelta.y || event.pixelDelta.y
                            if (!viewer.ready || !delta) return
                            viewer.resizeView(viewer.factor * Math.pow(1.2, Math.max(-2, Math.min(2, delta / 120))), event.x, event.y)
                            event.accepted = true
                        }
                    }
                    TapHandler {
                        enabled: !viewer.tool && viewer.ready
                        onDoubleTapped: function(eventPoint) {
                            viewer.resizeView(viewer.zoom === 1 ? 0 : 1, eventPoint.position.x, eventPoint.position.y)
                        }
                    }
                    PinchHandler {
                        id: pinch
                        target: null
                        enabled: !viewer.tool && viewer.ready
                        property real startScale: 1
                        onActiveChanged: if (active) startScale = viewer.factor
                        onActiveScaleChanged: if (active) viewer.resizeView(startScale * activeScale, centroid.position.x, centroid.position.y)
                    }
                    Canvas {
                        id: outline
                        anchors.fill: parent
                        visible: mark.pressed
                        onPaint: {
                            const ctx = getContext("2d")
                            ctx.clearRect(0, 0, width, height)
                            ctx.strokeStyle = viewer.tool === "crop" ? "#ffffff" : viewer.ink
                            ctx.lineWidth = 2
                            const from = mark.start
                            const dx = mark.mouseX - from.x, dy = mark.mouseY - from.y
                            ctx.beginPath()
                            if (viewer.tool === "pen") {
                                ctx.moveTo(from.x, from.y)
                                for (const point of mark.points) ctx.lineTo(point.x, point.y)
                            } else if (viewer.tool === "arrow") {
                                ctx.moveTo(from.x, from.y)
                                ctx.lineTo(mark.mouseX, mark.mouseY)
                            } else if (viewer.tool === "ellipse") ctx.ellipse(from.x, from.y, dx, dy)
                            else ctx.rect(from.x, from.y, dx, dy)
                            ctx.stroke()
                        }
                    }
                    MouseArea {
                        id: mark
                        anchors.fill: parent
                        enabled: !!viewer.tool && !viewer.busy
                        cursorShape: Qt.CrossCursor
                        property point start
                        property var points: []
                        function relative(point) {
                            return {x: Math.max(0, Math.min(1, (point.x + viewport.contentX - picture.x) / picture.width)),
                                    y: Math.max(0, Math.min(1, (point.y + viewport.contentY - picture.y) / picture.height))}
                        }
                        onPressed: function(mouse) { start = Qt.point(mouse.x, mouse.y); points = [start]; outline.requestPaint() }
                        onPositionChanged: function(mouse) {
                            if (viewer.tool === "pen" && points.length < 4096) points.push(Qt.point(mouse.x, mouse.y))
                            outline.requestPaint()
                        }
                        onReleased: function(mouse) {
                            const from = relative(start), to = relative(mouse)
                            if (viewer.tool === "text" && !caption.text.trim()) { viewer.tell("请输入标注文字"); return }
                            if (viewer.tool !== "text" && viewer.tool !== "pen" && Math.abs(mouse.x - start.x) + Math.abs(mouse.y - start.y) < 4) return
                            if (viewer.tool === "crop" && (from.x === to.x || from.y === to.y)) return
                            viewer.edit({kind:viewer.tool, x:from.x, y:from.y, w:to.x-from.x, h:to.y-from.y,
                                         color:viewer.ink, text:caption.text, points:points.map(point => relative(point))})
                        }
                    }
                    DropArea {
                        anchors.fill: parent
                        onDropped: function(drop) {
                            if (!drop.hasUrls) return
                            const paths = []
                            for (const url of drop.urls) {
                                const file = planuxApps.localPath(url)
                                if (file && !paths.includes(file)) paths.push(file)
                            }
                            if (paths.length) { viewer.openPaths(paths); drop.accept(Qt.CopyAction) }
                        }
                    }
                    Rectangle {
                        visible: loading.visible; anchors.fill: loading; anchors.margins: -14; radius: 14; color: "#e0232933"
                    }
                    Column {
                        id: loading
                        anchors.centerIn: parent
                        spacing: 12
                        visible: viewer.busy || !viewer.ready
                        width: Math.min(parent.width - 32, 352)
                        Label {
                            width: parent.width; wrapMode: Text.Wrap; horizontalAlignment: Text.AlignHCenter
                            color: "#e8edf7"; textFormat: Text.PlainText
                            text: viewer.busy ? (viewer.session.progress >= 100 && viewer.session.task === "正在载入" ? "正在解码…" :
                                  viewer.session.task + (progressBar.indeterminate ? "…" : "  " + viewer.session.progress + "%"))
                                 : viewer.failure || "打开图片或 PDF，或将文件拖到这里"
                        }
                        ProgressBar {
                            id: progressBar
                            objectName: "imageLoadProgress"
                            width: parent.width; visible: viewer.busy
                            from: 0; to: 100
                            indeterminate: viewer.session.progress < 0 || viewer.session.progress >= 100
                            value: Math.max(0, viewer.session.progress)
                        }
                        Button {
                            anchors.horizontalCenter: parent.horizontalCenter
                            text: viewer.busy ? "取消" : "打开文件…"
                            visible: !viewer.busy || viewer.session.task !== "应用编辑"
                            onClicked: {
                                if (!viewer.busy) viewer.choose()
                                else { viewer.session.cancel(); slideshow.stop(); if (!viewer.ready) viewer.failure = "加载已取消" }
                            }
                        }
                    }
                    Repeater {
                        model: [-1, 1]
                        Tool {
                            required property int modelData
                            visible: viewer.toolsVisible && !viewer.tool && (viewer.siblings.length > 1 || viewer.session.pages > 1)
                            enabled: viewer.siblings.length > 1 || (viewer.page + modelData > 0 && viewer.page + modelData <= viewer.session.pages)
                            anchors.verticalCenter: parent.verticalCenter
                            x: modelData < 0 ? 12 : parent.width - width - 12
                            height: 52; width: 38
                            text: modelData < 0 ? "❮" : "❯"
                            tip: modelData < 0 ? "上一张" : "下一张"
                            background: Rectangle { radius: 15; color: parent.hovered ? "#d94a5060" : "#a920242c" }
                            onClicked: viewer.step(modelData)
                        }
                    }
                    Rectangle {
                        id: bar
                        anchors.horizontalCenter: parent.horizontalCenter
                        anchors.bottom: parent.bottom; anchors.bottomMargin: 16
                        color: "#ed252a34"; border.color: "#536071"; radius: 16
                        width: Math.min(parent.width - 12, commands.implicitWidth + 16)
                        height: commands.height + 12
                        visible: viewer.ready && viewer.toolsVisible && !viewer.tool && !viewer.busy
                        HoverHandler { id: barHover; onHoveredChanged: viewer.wake() }
                        Row {
                            id: commands
                            anchors.centerIn: parent; spacing: 2
                            Tool { text: "−"; tip: "缩小"; onClicked: viewer.command("smaller") }
                            Tool { text: Math.round(viewer.factor * 1000) / 10 + "%"; tip: "原始大小"; onClicked: viewer.command("actual") }
                            Tool { text: "+"; tip: "放大"; onClicked: viewer.command("larger") }
                            Tool { text: "适应"; tip: "适应窗口"; chosen: !viewer.zoom; onClicked: viewer.command("fit") }
                            Tool { text: "↻"; tip: "向右旋转"; visible: !viewer.raster && !viewer.session.animated && stage.width > 300; onClicked: viewer.command("rotate") }
                            Tool {
                                text: slideshow.running || viewer.session.playing ? "暂停" : "播放"
                                visible: viewer.session.animated || (stage.width > 410 && (viewer.siblings.length > 1 || viewer.session.pages > 1))
                                onClicked: viewer.command("play")
                            }
                            Tool { text: viewer.immersive ? "退出" : "全屏"; visible: stage.width > 360; onClicked: viewer.toggleWindowFullscreen() }
                        }
                    }
                    Label {
                        id: toast; visible: toastTimer.running; anchors.top: parent.top; anchors.topMargin: 14
                        anchors.horizontalCenter: parent.horizontalCenter; width: Math.min(implicitWidth, parent.width - 32)
                        horizontalAlignment: Text.AlignHCenter; wrapMode: Text.Wrap; padding: 10
                        textFormat: Text.PlainText; color: "white"
                        background: Rectangle { color: "#eb334053"; radius: 9 }
                    }
                }
                Rectangle {
                    visible: viewer.inspector
                    Layout.fillHeight: true; Layout.preferredWidth: Math.min(276, viewer.width * 0.4)
                    color: ThemeTokens.windowBackground
                    ColumnLayout {
                        anchors.fill: parent; anchors.margins: 14
                        RowLayout {
                            Label { Layout.fillWidth: true; text: "文件信息"; font.bold: true; color: ThemeTokens.textStrong }
                            ToolButton { text: "×"; Accessible.name: "关闭信息"; onClicked: viewer.inspector = false }
                        }
                        ListView {
                            Layout.fillHeight: true; Layout.fillWidth: true; clip: true; spacing: 14
                            model: Object.keys(viewer.session.info).filter(key => key !== "可分区" && !!viewer.session.info[key])
                            delegate: Column {
                                required property string modelData
                                width: ListView.view.width; spacing: 3
                                Label { color: ThemeTokens.mutedText; text: modelData; font.pixelSize: 12 }
                                Label {
                                    width: parent.width; textFormat: Text.PlainText; wrapMode: Text.Wrap
                                    text: viewer.session.info[modelData] || ""; color: ThemeTokens.textStrong
                                }
                            }
                        }
                        Label {
                            visible: viewer.raster && viewer.session.bands > 1
                            text: "显示波段 · 0 为自动合成"; color: ThemeTokens.mutedText
                        }
                        SpinBox {
                            visible: viewer.raster && viewer.session.bands > 1
                            Layout.fillWidth: true; enabled: !viewer.busy
                            from: 0; to: viewer.session.bands; value: viewer.session.selectedBand
                            onValueModified: { slideshow.stop(); viewer.session.selectBand(value) }
                        }
                        Button { text: "识别文字"; Layout.fillWidth: true; enabled: viewer.ready && !viewer.busy && !viewer.session.sparse; onClicked: viewer.command("readText") }
                        Button {
                            text: "在访达中显示"; Layout.fillWidth: true; enabled: !!viewer.path
                            onClicked: if (!viewer.parentWindow.openExternalFinder("items", [viewer.path])) viewer.tell("访达暂时无法定位文件")
                        }
                    }
                }
            }
            Rectangle {
                visible: viewer.raster && viewer.ready
                Layout.fillWidth: true; implicitHeight: 40; color: "#212936"
                RowLayout {
                    anchors.fill: parent; anchors.leftMargin: 12; anchors.rightMargin: 8; spacing: 10
                    Label {
                        font.pixelSize: 12; font.bold: true
                        color: viewer.session.readingDetail ? "#86b9ff" : viewer.session.sparse ? "#ffcb75" : "#7ee0c0"
                        text: viewer.session.readingDetail ? "读取视口…" : viewer.session.sparse ? "稀疏概览 · 仅定位" : "GIS · 只读"
                    }
                    Label {
                        Layout.fillWidth: true; font.pixelSize: 12; color: "#dce6f5"; elide: Text.ElideRight
                        text: !viewer.raster || !pointer.hovered ? viewer.session.info["坐标系"] || "未声明坐标系"
                            : viewer.coordinates(Math.floor((pointer.point.position.x + viewport.contentX - picture.x) / viewer.factor),
                                                 Math.floor((pointer.point.position.y + viewport.contentY - picture.y) / viewer.factor))
                    }
                    Tool {
                        text: "定位…"; tip: "按原始影像行列号定位"; enabled: !viewer.busy
                        onClicked: {
                            slideshow.stop()
                            pixelCol.value = Math.floor((viewport.contentX + viewport.width / 2 - picture.x) / viewer.factor)
                            pixelRow.value = Math.floor((viewport.contentY + viewport.height / 2 - picture.y) / viewer.factor)
                            pixelJump.open()
                        }
                    }
                    Tool { text: "波段"; chosen: viewer.inspector; onClicked: viewer.inspector = !viewer.inspector }
                    Tool {
                        text: viewer.session.hasPyramid ? "清理金字塔…" : "建金字塔…"
                        enabled: !viewer.busy
                        onClicked: { slideshow.stop(); pyramid.open() }
                    }
                }
            }
            Rectangle {
                Layout.fillWidth: true; implicitHeight: 86; color: "#20242c"
                visible: viewer.strip && viewer.siblings.length > 1 && !viewer.immersive && !viewer.editing
                ListView {
                    id: thumbs
                    objectName: "photoStrip"
                    anchors.fill: parent; anchors.margins: 8
                    model: parent.visible ? viewer.siblings : []
                    orientation: ListView.Horizontal
                    clip: true; spacing: 6; cacheBuffer: 220
                    currentIndex: viewer.current
                    onCurrentIndexChanged: if (currentIndex >= 0) positionViewAtIndex(currentIndex, ListView.Contain)
                    delegate: ItemDelegate {
                        required property int index
                        required property string modelData
                        width: 84; height: 70; padding: 4
                        Accessible.name: modelData.split("/").pop()
                        background: Rectangle {
                            color: "#171a21"; radius: 8
                            border.color: viewer.current === index ? "#86b9ff" : "#454c57"
                            border.width: viewer.current === index ? 2 : 1
                        }
                        contentItem: Image {
                            source: "image://planuxpreview/thumb/" + encodeURIComponent(modelData)
                            asynchronous: true; fillMode: Image.PreserveAspectFit
                        }
                        onClicked: viewer.go(index)
                    }
                }
            }
        }
    }
    Menu {
        id: more
        MenuItem { text: "打开文件…"; onTriggered: viewer.choose() }
        MenuItem { text: "文件信息"; checkable: true; checked: viewer.inspector; onTriggered: viewer.command("info") }
        MenuItem { text: "显示缩略图"; checkable: true; checked: viewer.strip; onTriggered: viewer.strip = !viewer.strip }
        MenuItem { text: "透明区域棋盘格"; checkable: true; checked: viewer.checker; onTriggered: viewer.checker = !viewer.checker }
        MenuSeparator {}
        MenuItem { text: "复制图片"; enabled: viewer.ready; onTriggered: viewer.session.copy() }
        MenuItem { text: "从剪贴板打开"; onTriggered: viewer.command("pastePicture") }
        MenuItem { text: "识别文字…"; enabled: viewer.ready && !viewer.busy; onTriggered: viewer.command("readText") }
        MenuItem {
            text: "将原图设为墙纸"
            enabled: viewer.ready && !!viewer.path && !viewer.pdf && !viewer.raster && typeof desktopSettings !== "undefined" && !!desktopSettings
            onTriggered: {
                const url = String(planuxApps.fileUrl(viewer.path))
                const result = desktopSettings.setPreference("wallpaper.selection", {lightPath:url, darkPath:url, pairRole:"static", dynamic:false, variant:"light"})
                viewer.tell(result.accepted ? "已提交墙纸设置" : result.error || "无法设置墙纸")
            }
        }
        MenuItem { text: "移入废纸篓…"; enabled: !!viewer.path && !viewer.tiffPath && !viewer.dirty && !viewer.busy && !viewer.trashPending; onTriggered: trashConfirm.open() }
        MenuSeparator {}
        MenuItem { text: "保存修改…"; enabled: viewer.dirty; onTriggered: viewer.command("savePicture") }
        MenuItem { text: "另存或转换格式…"; enabled: viewer.ready; onTriggered: viewer.saveAs(false) }
        MenuItem { text: "批量导出…"; enabled: viewer.siblings.length > 1; onTriggered: viewer.saveAs(true) }
    }
    Files.FileDialog {
        id: picker
        title: "打开图片或 PDF"
        fileMode: Files.FileDialog.OpenFiles
        nameFilters: ["图片和文档 (*.jpg *.jpeg *.png *.webp *.gif *.bmp *.svg *.ico *.pdf *.tif *.tiff *.TIF *.TIFF *.btf)", "所有文件 (*)"]
        onAccepted: {
            const paths = []
            for (const url of selectedFiles) {
                const file = planuxApps.localPath(url)
                if (file) paths.push(file)
            }
            viewer.openPaths(paths)
        }
    }
    Files.FileDialog {
        id: destination
        title: "导出图片"
        fileMode: Files.FileDialog.SaveFile
        defaultSuffix: format.currentText
        nameFilters: ["图片 (*." + format.currentText + ")"]
        onAccepted: viewer.session.exportTo(planuxApps.localPath(selectedFile), limit.value, quality.value, true)
    }
    Files.FolderDialog {
        id: folder
        title: "选择批量导出位置"
        onAccepted: viewer.session.batch(viewer.batchPaths, planuxApps.localPath(selectedFolder), format.currentText, limit.value, quality.value)
    }
    component Sheet: Dialog {
        parent: viewer.contentItem; anchors.centerIn: parent; modal: true
        width: Math.min(400, parent.width - 20)
        standardButtons: Dialog.Ok | Dialog.Cancel
    }
    Sheet {
        id: pixelJump; title: "像素定位 · 从 0 开始"
        ColumnLayout {
            width: parent.width
            Label { text: "列号（X）" }
            SpinBox { id: pixelCol; Layout.fillWidth: true; editable: true; from: 0; to: viewer.iw - 1 }
            Label { text: "行号（Y）" }
            SpinBox { id: pixelRow; Layout.fillWidth: true; editable: true; from: 0; to: viewer.ih - 1 }
        }
        onAccepted: viewer.jumpTo(pixelCol.value, pixelRow.value)
    }
    Sheet {
        id: pyramid
        title: viewer.session.hasPyramid ? "删除本地金字塔？" : "生成本地金字塔？"
        implicitHeight: 242
        contentItem: Label {
            wrapMode: Text.Wrap
            text: viewer.session.hasPyramid ? "仅删除本机为这份影像生成的预览缓存。原图和已有概览不受影响。"
                : "预计预留 " + (viewer.session.info["金字塔空间估算"] || "本地缓存空间")
                  + "。首次生成可能读取大量数据，适合没有概览或概览不完整的影像。可随时取消，不会改写原图。"
        }
        onAccepted: viewer.session.changePyramid(viewer.session.hasPyramid)
    }
    Sheet {
        id: trashConfirm; title: "移入废纸篓？"
        Label { width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText; text: viewer.path }
        onAccepted: {
            slideshow.stop()
            if (!viewer.trashModel) viewer.trashModel = planuxApps.createBrowser(viewer)
            viewer.trashPending = viewer.path
            if (!viewer.trashModel.trashPath(viewer.path)) {
                viewer.trashPending = ""
                viewer.tell(viewer.trashModel.errorMessage || "无法移入废纸篓")
            } else Qt.callLater(viewer.trashFinished)
        }
    }
    Sheet {
        id: discard; title: "放弃未保存的修改？"
        Label { width: parent.width; wrapMode: Text.Wrap; text: "继续将放弃本次编辑。要保留修改，请取消并另存。" }
        onAccepted: { const action = viewer.pendingAction; viewer.pendingAction = null; if (action) action() }
        onRejected: viewer.pendingAction = null
    }
    Sheet {
        id: overwrite; title: "覆盖原文件？"
        Label { width: parent.width; wrapMode: Text.Wrap; text: "重新编码可能丢失原有元数据。需要保留原图时，请改用另存。" }
        onAccepted: viewer.session.exportTo(viewer.path, 0, 95, true)
    }
    Sheet {
        id: saveOptions; title: viewer.batchPaths.length ? "批量转换 " + viewer.batchPaths.length + " 个原文件" : "导出当前图像"
        ColumnLayout {
            width: parent.width
            Label { text: "格式" }
            ComboBox { id: format; model: ["png", "jpg", "bmp"]; Layout.fillWidth: true }
            Label { text: viewer.raster ? "预览最长边（像素，不保留地理信息）" : "最长边（像素，0 为原尺寸）" }
            SpinBox { id: limit; from: viewer.raster ? 1 : 0; to: viewer.raster ? 3072 : 32000; editable: true; stepSize: 100; Layout.fillWidth: true }
            Label { text: "JPEG 质量 " + Math.round(quality.value); visible: format.currentIndex === 1 }
            Slider { id: quality; from: 1; to: 100; value: 92; stepSize: 1; Layout.fillWidth: true; visible: format.currentIndex === 1 }
            Label {
                Layout.fillWidth: true; wrapMode: Text.Wrap
                text: viewer.batchPaths.length ? "按列表顺序处理原图，不应用当前编辑。输出加“‑导出”，跳过重名。PDF 和动图只取第一页或首帧。"
                    : viewer.raster ? "导出当前波段的全图预览，不含地理配准或原始数据值。稀疏概览不可导出。"
                                    : "只导出静态图像，不保留原始 EXIF。"
            }
        }
        onAccepted: {
            if (viewer.session.choose(viewer.batchPaths.length ? "folder" : "save", viewer.path, format.currentText)) return
            const directory = viewer.path.slice(0, viewer.path.lastIndexOf("/")) || "/"
            if (viewer.batchPaths.length) {
                folder.currentFolder = planuxApps.fileUrl(directory)
                folder.open()
            } else {
                const name = (viewer.path.split("/").pop() || "剪贴板").replace(/\.[^.]+$/, "")
                destination.currentFolder = planuxApps.fileUrl(directory)
                destination.selectedFile = planuxApps.fileUrl(directory + "/" + name + "-导出." + format.currentText)
                destination.open()
            }
        }
    }
    Sheet {
        id: tone; title: "调整色彩"
        ColumnLayout {
            width: parent.width
            Label { text: "亮度 " + Math.round(light.value) }
            Slider { id: light; from: -100; to: 100; value: 0; Layout.fillWidth: true }
            Label { text: "对比度 " + Math.round(contrast.value) + "%" }
            Slider { id: contrast; from: 0; to: 200; value: 100; Layout.fillWidth: true }
            Label { text: "饱和度 " + Math.round(saturation.value) + "%" }
            Slider { id: saturation; from: 0; to: 200; value: 100; Layout.fillWidth: true }
        }
        onAccepted: viewer.edit({kind:"tone", light:light.value, contrast:contrast.value, saturation:saturation.value})
    }
    Sheet {
        id: recognition
        title: "识别结果 · 中英文"
        standardButtons: Dialog.Close
        ColumnLayout {
            width: parent.width
            ScrollView {
                Layout.fillWidth: true; Layout.preferredHeight: Math.min(340, viewer.height * 0.55)
                TextArea { id: recognizedText; readOnly: true; selectByMouse: true; wrapMode: TextEdit.Wrap; textFormat: TextEdit.PlainText }
            }
            Button { text: "复制文字"; onClicked: { recognizedText.selectAll(); recognizedText.copy() } }
        }
    }
    Shortcut { sequence: "Ctrl+O"; enabled: viewer.shortcuts; onActivated: viewer.choose() }
    Shortcut { sequence: "Delete"; enabled: viewer.shortcuts && !!viewer.path && !viewer.tiffPath && !viewer.dirty && !viewer.busy && !viewer.trashPending; onActivated: trashConfirm.open() }
    Shortcut { sequence: "Ctrl+W"; enabled: viewer.shortcuts; onActivated: viewer.requestClose() }
    Shortcut { sequence: "Left"; enabled: viewer.shortcuts; onActivated: viewer.step(-1) }
    Shortcut { sequence: "Right"; enabled: viewer.shortcuts; onActivated: viewer.step(1) }
    Shortcut { sequence: "R"; enabled: viewer.shortcuts; onActivated: viewer.command("rotate") }
    Shortcut { sequence: "Ctrl+0"; enabled: viewer.shortcuts; onActivated: viewer.command("fit") }
    Shortcut { sequence: "Ctrl+1"; enabled: viewer.shortcuts; onActivated: viewer.command("actual") }
    Shortcut { sequence: "Ctrl+I"; enabled: viewer.shortcuts; onActivated: viewer.command("info") }
    Shortcut { sequence: "Ctrl+C"; enabled: viewer.shortcuts; onActivated: viewer.command("copyPicture") }
    Shortcut { sequence: "Ctrl+V"; enabled: viewer.shortcuts; onActivated: viewer.command("pastePicture") }
    Shortcut { sequence: "Ctrl+S"; enabled: viewer.shortcuts; onActivated: viewer.command("savePicture") }
    Shortcut { sequence: "Ctrl+Alt+S"; enabled: viewer.shortcuts; onActivated: viewer.saveAs(false) }
    Shortcut { sequence: "Ctrl+Z"; enabled: viewer.shortcuts; onActivated: viewer.undo(false) }
    Shortcut { sequence: "Ctrl+Shift+Z"; enabled: viewer.shortcuts; onActivated: viewer.undo(true) }
    Shortcut { sequence: "Space"; enabled: viewer.shortcuts; onActivated: viewer.command("play") }
    Shortcut { sequence: "Escape"; enabled: viewer.shortcuts; onActivated: {
        if (viewer.tool) viewer.tool = ""
        else if (viewer.editing) viewer.editing = false
        else if (viewer.immersive) viewer.toggleWindowFullscreen()
        else viewer.inspector = false
    } }
}
