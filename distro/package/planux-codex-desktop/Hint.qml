import QtQuick

Text {
    font.family: look.family
    property bool heading: false
    property bool warning: false
    width: parent.width
    textFormat: Text.PlainText
    wrapMode: Text.Wrap
    lineHeight: 1.32
    font.pixelSize: heading ? 15 : 13
    font.weight: heading ? Font.DemiBold : Font.Normal
    color: warning ? look.warning : heading ? look.fg : look.muted
}
