import QtQuick

// Small monochrome marks keep Dock commands aligned even when the UI font
// lacks symbol glyphs. Draw in a 16-point grid only on state changes.
Canvas {
    id: mark
    property string symbol: ""
    property color ink: "black"
    implicitWidth: 16
    implicitHeight: 16
    onSymbolChanged: requestPaint()
    onInkChanged: requestPaint()
    onPaint: {
        const c = getContext("2d")
        c.reset()
        c.scale(width / 16, height / 16)
        c.strokeStyle = ink
        c.lineWidth = 1.4
        c.lineCap = "round"
        c.lineJoin = "round"
        c.beginPath()
        switch (symbol) {
        case "check":
            c.lineWidth = 1.8
            c.moveTo(3, 8); c.lineTo(6.4, 11.3); c.lineTo(13, 4.5)
            break
        case "chevron":
            c.lineWidth = 1.8
            c.moveTo(6, 3); c.lineTo(11, 8); c.lineTo(6, 13)
            break
        case "minimized":
            c.lineWidth = 1.8
            c.moveTo(8, 1.5); c.lineTo(13, 8); c.lineTo(8, 14.5); c.lineTo(3, 8); c.closePath()
            break
        default:
            return
        }
        c.stroke()
    }
}
