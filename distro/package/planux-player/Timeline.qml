import QtQuick
import QtQuick.Controls

Slider {
    id: bar
    focusPolicy: Qt.NoFocus
    hoverEnabled: true
    implicitHeight: 26
    leftPadding: 6
    rightPadding: 6
    background: Rectangle {
        x: bar.leftPadding
        y: (bar.height - height) / 2
        width: bar.availableWidth
        height: bar.hovered || bar.pressed ? 6 : 4
        color: "#55ffffff"
        radius: 3
        Rectangle {
            width: bar.visualPosition * parent.width
            height: parent.height
            radius: parent.radius
            color: "#c6afff"
        }
    }
    handle: Rectangle {
        x: bar.leftPadding + bar.visualPosition * bar.availableWidth - width / 2
        y: (bar.height - height) / 2
        width: bar.hovered || bar.pressed ? 14 : 10
        height: width
        radius: width / 2
        color: "white"
    }
}
