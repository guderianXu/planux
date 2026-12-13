import QtQuick
import QtQuick.Controls

AbstractButton {
    id: row
    property string glyph: ""
    property string detail: ""
    property string value: ""
    property color tint: look.accent
    property color valueColor: look.muted
    property bool interactive: true
    property bool divider: false
    property bool chosen: false
    property bool badge: false
    width: parent.width
    implicitHeight: Math.max(66, labels.implicitHeight+26)
    hoverEnabled: interactive
    activeFocusOnTab: interactive
    focusPolicy: interactive ? Qt.StrongFocus : Qt.NoFocus
    opacity: enabled ? 1 : 0.54
    Accessible.name: text + " " + detail + " " + value
    background: Rectangle {
        radius: 12
        color: row.chosen ? look.subtle : row.hovered && row.interactive ? look.hover : "transparent"
        border.width: row.visualFocus || row.chosen ? 1 : 0
        border.color: row.visualFocus ? look.accent : look.accent
        Rectangle {
            visible: row.divider
            x: 16; width: parent.width-32; height: 1; color: look.hover
        }
    }
    contentItem: Item {
        Rectangle {
            id: mark
            visible: row.glyph !== ""
            x: 16; width: 35; height: width; radius: 10
            anchors.verticalCenter: parent.verticalCenter
            color: Qt.rgba(row.tint.r, row.tint.g, row.tint.b, 0.095)
            Icon { anchors.centerIn: parent; name: row.glyph; ink: row.tint; width: 19 }
        }
        Column {
            id: labels
            x: mark.visible ? 64 : 16; width: tail.x-x-12
            anchors.verticalCenter: parent.verticalCenter; spacing: 4
            Text {
                font.family: look.family
                width: parent.width; elide: Text.ElideRight; textFormat: Text.PlainText
                color: look.fg; font.pixelSize: 15; font.weight: Font.Medium; text: row.text
            }
            Text {
                font.family: look.family
                visible: !!row.detail
                width: parent.width; text: row.detail; textFormat: Text.PlainText
                color: look.muted; font.pixelSize: 13; wrapMode: Text.Wrap
                maximumLineCount: 2; elide: Text.ElideMiddle
            }
        }
        Row {
            id: tail
            anchors.right: parent.right; anchors.rightMargin: 16
            anchors.verticalCenter: parent.verticalCenter; spacing: 7
            Rectangle {
                visible: !!row.value
                implicitWidth: val.implicitWidth + (row.badge ? 20 : 0)
                implicitHeight: 25; radius: 12
                color: row.badge ? Qt.rgba(row.valueColor.r,row.valueColor.g,row.valueColor.b,0.09) : "transparent"
                anchors.verticalCenter: parent.verticalCenter
                Text { font.family: look.family; id: val; text: row.value; color: row.valueColor; anchors.centerIn: parent
                       font.pixelSize: 12; font.weight: Font.Medium; textFormat: Text.PlainText }
            }
            Icon { visible: row.interactive; width: 16; name: row.chosen ? "check" : "right"
                   ink: row.chosen ? look.accent : look.muted; anchors.verticalCenter: parent.verticalCenter }
        }
    }
}
