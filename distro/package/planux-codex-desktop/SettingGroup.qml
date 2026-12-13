import QtQuick

Rectangle {
    id: group
    default property alias rows: layout.data
    property int inset: 0
    property int spacing: 0
    width: parent.width
    implicitHeight: layout.implicitHeight + inset * 2 + 2
    radius: 13
    color: "white"
    border.color: "#dfe4ee"
    Column {
        id: layout
        x: group.inset + 1; y: x
        width: parent.width - 2*x
        spacing: group.spacing
    }
}
