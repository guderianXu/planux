import QtQuick
import QtQuick.Controls

FocusScope {
    id: viewer
    property var images: []
    property var ids: []
    property string caption: ""
    property int position: 0
    property bool expanded: false
    property real split: 0.49
    property real zoom: 0
    required property real available
    readonly property bool opened: images.length > 0
    readonly property bool ready: picture.status === Image.Ready
    readonly property real scaleFactor: zoom || Math.min(1,
        (viewport.width-24)/Math.max(1,picture.implicitWidth),
        (viewport.height-24)/Math.max(1,picture.implicitHeight))
    signal saveRequested(string photoId, string url)
    signal dismissed()
    anchors.right: parent.right
    height: parent.height
    width: !opened ? 0 : expanded ? parent.width : Math.min(available-390, Math.max(288,Math.round(available*split)))
    clip: true
    function show(urls, index, title, imageIds) {
        position = index
        zoom = 0
        caption = title || ""
        ids = imageIds || []
        images = urls.slice()
        forceActiveFocus()
    }
    function close() {
        if (!opened) return
        images = []
        ids = []
        expanded = false
        dismissed()
    }
    function step(delta) {
        position = (position+delta+images.length)%images.length
        zoom = 0
    }
    function resizeBy(factor) {
        zoom = Math.max(0.02, Math.min(16, scaleFactor*factor))
    }
    Keys.onLeftPressed: step(-1)
    Keys.onRightPressed: step(1)
    Keys.onEscapePressed: close()

    Rectangle { anchors.fill: parent; color: look.sidebar; radius: parent.parent.radius }
    Rectangle { width: 16; height: parent.height; color: look.sidebar }
    Rectangle { width: 1; height: parent.height; color: look.line }
    Rectangle { x: 1; y: 49; width: parent.width-1; height: 1; color: look.line }
    Icon { id: symbol; x: viewer.expanded ? 99 : 15; y: 17; width: 17; name: "image"; ink: look.muted }
    Text {
        x: symbol.x+24; y: (50-height)/2
        width: Math.max(0, actions.x-x-6)
        text: viewer.caption || ("图片 " + (viewer.position+1))
        textFormat: Text.PlainText; elide: Text.ElideMiddle
        font.family: look.family; font.pixelSize: look.uiSize; font.weight: Font.DemiBold; color: look.fg
    }
    Row {
        id: actions
        anchors.right: parent.right; anchors.rightMargin: 8; y: 9
        Tool {
            glyph: "download"; help: "保存图片"; enabled: viewer.ready
            onClicked: {
                const url = viewer.images[viewer.position]
                viewer.saveRequested(viewer.ids[viewer.position] || photos.remember(url),url)
            }
        }
        Tool { glyph: viewer.expanded ? "side" : "expand"; help: viewer.expanded ? "返回分栏" : "展开预览"
               onClicked: viewer.expanded = !viewer.expanded }
        Tool { glyph: "close"; help: "关闭预览  Esc"; onClicked: viewer.close() }
    }
    Flickable {
        id: viewport
        x: 1; y: 50; width: Math.max(1,parent.width-1); height: parent.height-y-54
        contentWidth: Math.max(width,picture.width+24)
        contentHeight: Math.max(height,picture.height+24)
        boundsBehavior: Flickable.StopAtBounds; clip: true
        onContentWidthChanged: contentX = (contentWidth-width)/2
        onContentHeightChanged: contentY = (contentHeight-height)/2
        ScrollBar.horizontal: ScrollBar {}
        ScrollBar.vertical: ScrollBar {}
        Image {
            id: picture
            width: Math.max(1,implicitWidth*viewer.scaleFactor)
            height: Math.max(1,implicitHeight*viewer.scaleFactor)
            x: (viewport.contentWidth-width)/2; y: (viewport.contentHeight-height)/2
            fillMode: Image.PreserveAspectFit; asynchronous: true; cache: false; autoTransform: true
            source: viewer.images[viewer.position] || ""
            MouseArea {
                anchors.fill: parent
                cursorShape: viewport.contentWidth > viewport.width || viewport.contentHeight > viewport.height
                             ? (pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor) : Qt.PointingHandCursor
                onPressed: viewer.forceActiveFocus()
                onDoubleClicked: viewer.zoom = viewer.zoom ? 0 : Math.max(1,viewer.scaleFactor*2)
            }
        }
    }
    Text {
        anchors.centerIn: parent; visible: viewer.opened && !viewer.ready
        text: picture.status === Image.Loading ? "正在加载图片…" : "图片不可用"
        color: look.muted; font.pixelSize: look.uiSize; font.family: look.family
    }
    Row {
        y: viewer.height-47; anchors.horizontalCenter: parent.horizontalCenter
        visible: viewer.ready
        Tool { visible: viewer.images.length > 1; glyph: "back"; help: "上一张"; onClicked: viewer.step(-1) }
        Tool { glyph: "minus"; help: "缩小"; onClicked: viewer.resizeBy(0.8) }
        Tool { width: 60; text: Math.round(viewer.scaleFactor*100)+"%"; help: "原始大小"; onClicked: viewer.zoom = 1 }
        Tool { glyph: "plus"; help: "放大"; onClicked: viewer.resizeBy(1.25) }
        Tool { glyph: "fit"; help: "适应窗口"; selected: viewer.zoom === 0; onClicked: viewer.zoom = 0 }
        Tool { visible: viewer.images.length > 1; glyph: "right"; help: "下一张"; onClicked: viewer.step(1) }
    }
    MouseArea {
        visible: !viewer.expanded; width: 8; height: parent.height
        cursorShape: Qt.SplitHCursor
        onPositionChanged: mouse => {
            if (!pressed) return
            const point = mapToItem(viewer.parent,mouse.x,0)
            viewer.split = Math.max(288/viewer.available, Math.min(1-390/viewer.available,
                           (viewer.parent.width-point.x)/viewer.available))
        }
        onDoubleClicked: viewer.split = 0.49
    }
}
