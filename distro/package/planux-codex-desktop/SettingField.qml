import QtQuick
import QtQuick.Controls

Column {
    id: field
    property string label
    property alias text: entry.text
    property alias placeholder: entry.placeholderText
    property alias readOnly: entry.readOnly
    property alias secretMode: entry.echoMode
    property alias limit: entry.maximumLength
    property alias validator: entry.validator
    property alias acceptable: entry.acceptableInput
    property alias hints: entry.inputMethodHints
    function clear() { entry.clear() }
    function focusInput() { entry.forceActiveFocus() }
    width: parent.width
    spacing: 6
    Text { font.family: look.family; text: field.label; color: look.fg; font.pixelSize: look.uiSize; font.weight: Font.Medium }
    TextField {
        id: entry
        width: parent.width; height: 37; font.pixelSize: look.uiSize
        leftPadding: 11; rightPadding: 11; selectByMouse: true
        color: readOnly ? look.muted : look.fg; placeholderTextColor: look.muted
        background: Rectangle {
            radius: 8; color: entry.readOnly ? look.sidebar : look.bg
            border.color: entry.activeFocus ? look.accent : look.line
        }
        Accessible.name: field.label
    }
}
