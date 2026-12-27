import QtQuick

Column {
    id: empty
    required property color ink
    required property string text
    anchors.centerIn: parent
    opacity: 0.75
    spacing: 5
    Glyph {
        anchors.horizontalCenter: parent.horizontalCenter
        kind: "inbox"
        ink: empty.ink
        implicitWidth: 54
        implicitHeight: 54
    }
    Text {
        anchors.horizontalCenter: parent.horizontalCenter
        color: empty.ink
        text: empty.text
        font.pixelSize: 18
        textFormat: Text.PlainText
    }
}
