import QtQuick

Window {
    visible: true
    width: 1024
    height: 640
    title: "临时便笺"
    color: "#fffdf6"
    Rectangle {
        width: parent.width
        height: 58
        color: "#f9edc5"
        Text {
            x: 30
            anchors.verticalCenter: parent.verticalCenter
            text: "临时便笺    /    仅本次工作区可见"
            color: "#775820"
            font.pixelSize: 21
            font.weight: Font.Medium
        }
    }
    Flickable {
        id: page
        anchors.fill: parent
        anchors.margins: 28
        anchors.topMargin: 80
        clip: true
        contentHeight: Math.max(height, edit.contentHeight)
        TextEdit {
            id: edit
            width: page.width
            height: page.contentHeight
            focus: true
            selectByMouse: true
            wrapMode: TextEdit.Wrap
            font.pixelSize: 24
            color: "#292722"
            onCursorRectangleChanged: {
                if (cursorRectangle.y < page.contentY) page.contentY = cursorRectangle.y
                if ((cursorRectangle.y + cursorRectangle.height) > page.contentY + page.height)
                    page.contentY = (cursorRectangle.y + cursorRectangle.height) - page.height
            }
        }
    }
}
