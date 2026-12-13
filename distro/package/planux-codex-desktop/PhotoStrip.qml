import QtQuick
import QtQuick.Controls

ListView {
    id: strip
    property bool editable: false
    signal removePhoto(int position)
    signal preview(int position)
    readonly property int pitch: 76
    height: count ? 78 : 0
    visible: count > 0
    orientation: ListView.Horizontal
    boundsBehavior: Flickable.StopAtBounds
    clip: true
    ScrollBar.horizontal: ScrollBar {}
    delegate: Item {
        id: tile
        required property string modelData
        required property int index
        width: strip.pitch; height: 72
        AbstractButton {
            width: 66; height: 64; y: 5; hoverEnabled: true
            Accessible.name: "预览图片 " + (tile.index+1)
            onClicked: strip.preview(tile.index)
            background: Rectangle {
                radius: 9; color: look.field
                border.color: parent.visualFocus || parent.hovered ? look.accent : look.line
            }
            contentItem: Image {
                source: tile.modelData; sourceSize: Qt.size(144,144)
                anchors.fill: parent; anchors.margins: 4
                cache: false; asynchronous: true; autoTransform: true
                fillMode: Image.PreserveAspectFit
                Text { font.family: look.family; anchors.centerIn: parent; visible: !tile.modelData || parent.status === Image.Error
                       text: "图片"; font.pixelSize: 12; color: look.muted }
            }
        }
        AbstractButton {
            width: 22; height: 22; x: 49; visible: strip.editable
            Accessible.name: "移除图片 " + (tile.index+1)
            onClicked: strip.removePhoto(tile.index)
            background: Rectangle { radius: 11; color: "#344158"; border.width: 1; border.color: "white" }
            contentItem: Icon { name: "close"; ink: "white"; weight: 2 }
        }
    }
}
