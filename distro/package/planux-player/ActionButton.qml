import QtQuick
import QtQuick.Controls

AbstractButton {
    id: control
    property string glyph
    property string hint
    property bool accent: false
    property bool selected: false
    property color ink: accent ? "#17132b" : selected ? "#cfbeff" : "#f4f3fc"
    focusPolicy: Qt.TabFocus
    hoverEnabled: true
    implicitWidth: glyph ? 36 : Math.max(40, label.implicitWidth + 24)
    implicitHeight: 36
    opacity: enabled ? 1 : 0.36
    Accessible.name: hint || text
    ToolTip.visible: hovered && hint !== ""
    ToolTip.text: hint
    ToolTip.delay: 550
    onGlyphChanged: mark.requestPaint()
    onInkChanged: mark.requestPaint()
    background: Rectangle {
        radius: control.accent ? height / 2 : 9
        color: control.accent ? (control.down ? "#ad94ff" : control.hovered ? "#e0d8ff" : "#c7b6ff")
            : control.down ? "#36ffffff" : control.hovered || control.visualFocus ? "#21ffffff"
            : control.selected ? "#307d61ea" : "transparent"
        border.width: control.visualFocus ? 1 : 0
        border.color: "white"
    }
    contentItem: Item {
        Text {
            id: label
            anchors.centerIn: parent
            text: control.text
            color: control.ink
            font.pixelSize: 14
            font.weight: control.accent ? Font.DemiBold : Font.Medium
        }
        Canvas {
            id: mark
            anchors.centerIn: parent
            width: 24
            height: 24
            visible: control.glyph !== ""
            onPaint: {
                const pen = getContext("2d")
                pen.reset()
                pen.fillStyle = control.ink
                pen.strokeStyle = control.ink
                pen.lineWidth = 1.8
                pen.lineCap = "round"
                pen.lineJoin = "round"
                function draw(points, solid) {
                    pen.beginPath()
                    pen.moveTo(points[0],points[1])
                    for (let pos = 2; pos < points.length; pos += 2)
                        pen.lineTo(points[pos], points[pos+1])
                    if (solid) pen.fill()
                    else pen.stroke()
                }
                switch (control.glyph) {
                case "play": draw([6,3,21,12,6,21],true); break
                case "pause": pen.fillRect(5,4,5,16); pen.fillRect(14,4,5,16); break
                case "next":
                case "prev":
                    if (control.glyph === "prev") { pen.translate(24,0); pen.scale(-1,1) }
                    draw([5,5,16,12,5,19],true)
                    pen.fillRect(16,5,2.5,14)
                    break
                case "muted":
                case "volume":
                    draw([3,9,7,9,12,5,12,19,7,15,3,15],true)
                    if (control.glyph === "muted") {
                        draw([16,9,22,15]); draw([16,15,22,9])
                    } else {
                        for (const radius of [5,9]) {
                            pen.beginPath(); pen.arc(12,12,radius,-0.79,0.79); pen.stroke()
                        }
                    }
                    break
                case "list":
                    for (const row of [6,12,18]) {
                        draw([4,row,5,row]); draw([9,row,21,row])
                    }
                    break
                case "close": draw([6,6,18,18]); draw([6,18,18,6]); break
                case "expand":
                case "restore":
                    pen.translate(12,12)
                    for (let turn = 0; turn < 4; ++turn) {
                        draw(control.glyph === "expand" ? [-8,-3,-8,-8,-3,-8] : [-8,-3,-3,-3,-3,-8])
                        pen.rotate(Math.PI/2)
                    }
                    break
                }
            }
        }
    }
}
