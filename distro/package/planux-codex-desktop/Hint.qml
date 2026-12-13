import QtQuick

Text {
    property bool heading: false
    property bool warning: false
    width: parent.width
    textFormat: Text.PlainText
    wrapMode: Text.Wrap
    lineHeight: 1.26
    font.pixelSize: heading ? 14 : 13
    font.weight: heading ? Font.DemiBold : Font.Normal
    color: warning ? "#b53b28" : heading ? "#242b38" : "#647084"
}
