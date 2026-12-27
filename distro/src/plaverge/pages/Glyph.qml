import QtQuick

Canvas {
    id: glyph
    required property string kind
    required property color ink
    implicitWidth: 24
    implicitHeight: 24
    onAvailableChanged: if (available) requestPaint()
    onVisibleChanged: if (visible) requestPaint()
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
        case "inbox":
            ctx.beginPath()
            ctx.moveTo(5,3)
            ctx.lineTo(19,3)
            ctx.quadraticCurveTo(21,3,21,5)
            ctx.lineTo(21,19)
            ctx.quadraticCurveTo(21,21,19,21)
            ctx.lineTo(5,21)
            ctx.quadraticCurveTo(3,21,3,19)
            ctx.lineTo(3,5)
            ctx.quadraticCurveTo(3,3,5,3)
            ctx.moveTo(5,5)
            ctx.lineTo(5,14)
            ctx.lineTo(9,14)
            ctx.bezierCurveTo(9,18,15,18,15,14)
            ctx.lineTo(19,14)
            ctx.lineTo(19,5)
            ctx.fill()
            break
        case "play": path([6,4,19,12,6,20,6,4]); break
        case "pause": ctx.fillRect(6,4,4,16); ctx.fillRect(14,4,4,16); break
        case "swap": path([4,8,8,4,12,8]); path([8,4,8,20]); path([12,16,16,20,20,16]); path([16,4,16,20]); break
        case "export": path([12,3,12,16]); path([7,11,12,16,17,11]); path([4,16,4,21,20,21,20,16]); break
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
        case "search": circle(10,10,6.8,false); path([15,15,21,21]); break
        case "sort": path([3,6,21,6]); path([3,12,16,12]); path([3,18,10,18]); break
        case "clock": circle(12,12,9,false); path([12,6,12,12,16,14]); break
        case "alphabet": path([2,18,6,6,10,18]); path([4,14,8,14]); path([14,6,22,6,14,18,22,18]); break
        case "eye":
            ctx.beginPath()
            ctx.moveTo(2,12)
            ctx.bezierCurveTo(7,3,17,3,22,12)
            ctx.bezierCurveTo(17,21,7,21,2,12)
            ctx.stroke()
            circle(12,12,3,false)
            break
        case "refresh":
            ctx.beginPath()
            ctx.arc(12,12,8,-0.6,Math.PI*1.3)
            ctx.stroke()
            path([14,7,20,7,20,1])
            break
        case "power":
            ctx.beginPath()
            ctx.arc(12,13,8,Math.PI*1.7,Math.PI*3.3)
            ctx.stroke()
            path([12,2,12,12])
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
