import QtQuick
import QtQuick.Controls

AbstractButton {
    id: button
    property string glyph: ""
    property bool accent: false
    property bool selected: false
    property bool outline: false
    property string help: ""
    property color ink: accent ? look.accentText : selected ? look.accent : look.fg
    property bool alignLeft: false
    property int iconSize: 17
    implicitWidth: row.implicitWidth + (text.length ? 22 : 14)
    implicitHeight: 32
    hoverEnabled: true
    opacity: enabled ? 1 : 0.4
    Accessible.name: text || help
    ToolTip.text: help
    ToolTip.visible: hovered && help !== ""
    ToolTip.delay: 600
    background: Rectangle {
        radius: 8
        color: button.accent ? (button.down ? Qt.darker(look.accent,1.12) : button.hovered ? Qt.lighter(look.accent,1.08) : look.accent)
             : button.down ? look.hover : button.selected ? look.tint
             : button.hovered ? look.hover : button.outline ? look.field : "transparent"
        border.width: button.visualFocus || button.outline ? 1 : 0
        border.color: button.visualFocus ? look.accent : look.line
    }
    contentItem: Item {
        Row {
            id: row
            x: button.alignLeft ? 10 : (parent.width-width)/2
            anchors.verticalCenter: parent.verticalCenter
            spacing: 8
            Icon {
                visible: button.glyph !== ""
                name: button.glyph
                width: button.iconSize
                ink: button.ink
                anchors.verticalCenter: parent.verticalCenter
            }
            Text {
                font.family: look.family
                visible: button.text !== ""
                text: button.text
                textFormat: Text.PlainText
                font.pixelSize: look.uiSize
                font.weight: Font.Medium
                color: button.ink
                anchors.verticalCenter: parent.verticalCenter
            }
        }
    }
}
