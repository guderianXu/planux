import QtQuick

Canvas {
    id: glyph
    required property string kind
    required property color ink
    implicitWidth: 24
    implicitHeight: 24
    onInkChanged: requestPaint()
    onKindChanged: requestPaint()
    onPaint: {
        const ctx = getContext("2d")
        ctx.reset()
        ctx.clearRect(0, 0, width, height)
        ctx.scale(width / 24, height / 24)
        ctx.lineWidth = 2.1
        ctx.strokeStyle = ink
        ctx.fillStyle = ink
        ctx.lineJoin = "round"
        ctx.lineCap = "round"
        function path(p) {
            ctx.beginPath()
            ctx.moveTo(p[0], p[1])
            for (let i = 2; i < p.length; i += 2)
                ctx.lineTo(p[i], p[i+1])
            ctx.stroke()
        }
        function circle(x, y, r, fill) {
            ctx.beginPath()
            ctx.arc(x, y, r, 0, Math.PI * 2)
            if (fill) ctx.fill()
            else ctx.stroke()
        }
        switch (kind) {
        case "home":
            path([2,11,12,2,22,11])
            path([5,9,5,21,10,21,10,14,14,14,14,21,19,21,19,9])
            break
        case "proxies":
            for (let r of [14, 9.5, 5]) {
                ctx.beginPath()
                ctx.arc(12,20,r,Math.PI*1.255,Math.PI*1.745)
                ctx.stroke()
            }
            circle(12,20,1.6,true)
            break
        case "profiles":
            for (let y of [4, 14]) {
                ctx.strokeRect(3,y,18,6)
                circle(7,y+3,1.1,true)
            }
            break
        case "connections":
            circle(12,12,9.5,false)
            path([3,9,21,9])
            path([3,15,21,15])
            ctx.beginPath()
            ctx.moveTo(12,2.5)
            ctx.bezierCurveTo(6,7,6,17,12,21.5)
            ctx.bezierCurveTo(18,17,18,7,12,2.5)
            ctx.stroke()
            break
        case "rules":
            path([8,21,8,3,4,7])
            path([8,3,12,7])
            path([8,18,15,11,21,11,17,7])
            path([21,11,17,15])
            break
        case "logs":
            for (let y of [5,10,15,20]) path([3,y,y===20?14:21,y])
            break
        case "tests":
            ctx.strokeRect(5,10,14,11)
            ctx.beginPath()
            ctx.arc(12,9,4.5,Math.PI,2*Math.PI)
            ctx.stroke()
            path([12,14,12,17])
            break
        case "settings":
            const points = []
            for (let i = 0; i <= 32; ++i) {
                const a = (i-0.5)*Math.PI/16, r = i%4<2 ? 10 : 7.8
                points.push(12+r*Math.cos(a),12+r*Math.sin(a))
            }
            path(points)
            circle(12,12,3.2,false)
            break
        case "gauge":
            ctx.beginPath()
            ctx.arc(12,14,9,Math.PI*0.94,Math.PI*2.06)
            ctx.stroke()
            path([5,18,3,18,3,15])
            path([21,15,21,18,19,18])
            path([12,15,16,9])
            circle(12,15,1.6,true)
            break
        case "target":
            circle(12,12,7.5,false)
            circle(12,12,3,true)
            path([12,2,12,5]); path([12,19,12,22]); path([2,12,5,12]); path([19,12,22,12])
            break
        case "selected":
            circle(12,12,9,false)
            path([7,12,10.5,15.5,17,9])
            break
        case "traffic": path([2,13,6,13,9,5,14,20,17,11,22,11]); break
        case "chip":
            ctx.strokeRect(5,5,14,14)
            ctx.strokeRect(10,10,4,4)
            for (let x of [9,15]) {
                path([x,2,x,5]); path([x,19,x,22]); path([2,x,5,x]); path([19,x,22,x])
            }
            break
        case "fold": path([14,6,8,12,14,18]); break
        case "info": circle(12,12,9,false); circle(12,7.5,1.2,true); path([12,11,12,16]); break
        }
    }
}
