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
    Text { text: field.label; color: "#374359"; font.pixelSize: 13; font.weight: Font.Medium }
    TextField {
        id: entry
        width: parent.width; height: 37; font.pixelSize: 13
        leftPadding: 11; rightPadding: 11; selectByMouse: true
        color: readOnly ? "#61708a" : "#1c273a"; placeholderTextColor: "#8490a3"
        background: Rectangle {
            radius: 8; color: entry.readOnly ? "#f5f7fb" : "white"
            border.color: entry.activeFocus ? "#426de1" : "#d5dcea"
        }
        Accessible.name: field.label
    }
}
