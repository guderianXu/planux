import QtQuick
import "."

Rectangle {
    id: panel
    required property var samples // [read B/s, write B/s, timestamp ms]
    required property string status
    implicitHeight: 308
    radius: 14
    color: Theme.surfaceElevated
    readonly property bool darkMode: color.hslLightness < 0.5
    readonly property color blue: darkMode ? "#76baff" : "#256be5"
    readonly property color teal: darkMode ? "#48dfbc" : "#00866c"
    readonly property int count: samples.length
    readonly property var latest: samples.length ? samples[samples.length-1] : null
    readonly property var peaks: {
        let high = [0,0]
        for (let p of samples)
            for (let j=0; j<2; j++) high[j] = Math.max(high[j],p[j])
        return high
    }
    readonly property real peak: Math.max(peaks[0],peaks[1])
    readonly property int power: peak >= 1073741824 ? 3 : peak >= 1048576 ? 2 : peak >= 1024 || !peak ? 1 : 0
    readonly property real unit: Math.pow(1024,power)
    readonly property real step: {
        const raw = Math.max(1,peak/unit)/4
        const base = Math.pow(10,Math.floor(Math.log10(raw)))
        for (let n of [1,1.5,2,2.5,3,4,5,6,8,10])
            if (n*base >= raw) return n*base
        return raw
    }
    function fmt(v) {
        const i = v>=1073741824 ? 3 : v>=1048576 ? 2 : v>=1024 ? 1 : 0
        const n = v/Math.pow(1024,i)
        return n.toFixed(!i || n>=100 ? 0 : n>=10 ? 1 : 2)+" "+units[i]
    }
    readonly property var units: ["B/s","KiB/s","MiB/s","GiB/s"]
    function stamp(ms) { return Qt.formatTime(new Date(ms),"hh:mm:ss") }
    function px(i) {
        if (samples.length<2 || !samples[i]) return plot.width
        return plot.width*(samples[i][2]-samples[0][2])/(samples[samples.length-1][2]-samples[0][2])
    }
    function py(i,j) { if (!samples[i]) return plot.height; return plot.height*(1-samples[i][j]/(4*step*unit)) }
    component Caption: Text { font.pixelSize: 12; color: Theme.mutedText }
    Text {
        x:20; y:16; text:"磁盘读写"; font.pixelSize:16; font.weight:Font.DemiBold; color:Theme.textStrong
    }
    Caption {
        anchors.right:parent.right; anchors.rightMargin:20; y:20
        text:panel.count>1 && panel.latest && panel.samples.length ? "最近 "+Math.round((panel.latest[2]-panel.samples[0][2])/1000)+" 秒   ·   "+panel.count+" 次采样" : "实时速率"
    }
    Repeater {
        model:2
        Item {
            x:20+index*width+(index ? 14 : 0); y:52; width:(panel.width-40)/2; height:48
            Rectangle { y:5; width:9; height:9; radius:5; color:index ? panel.teal : panel.blue }
            Caption { x:15; text:index ? "写入" : "读取" }
            Text {
                y:19; text:panel.latest ? panel.fmt(panel.latest[index]) : "—"
                font.pixelSize:panel.width<500 ? 17 : 21; font.weight:Font.DemiBold; color:Theme.textStrong
            }
            Caption {
                anchors.right:parent.right; anchors.rightMargin:index ? 14 : 24; y:26
                visible:panel.width>=665 && !!panel.latest
                text:"峰值 "+panel.fmt(panel.peaks[index])
            }
        }
    }
    Rectangle { x:parent.width/2-2; y:56; width:1; height:40; color:Theme.divider }
    Item {
        id:plot
        anchors { fill:parent; leftMargin:66; rightMargin:36; topMargin:133; bottomMargin:39 }
        Caption { x:-48; y:-25; text:panel.units[panel.power]; visible:panel.count>0 }
        Repeater {
            model:5
            Item {
                width:plot.width; y:Math.round(index*plot.height/4)
                Rectangle { width:parent.width; height:1; color:Theme.divider; opacity:index===4 ? 1 : 0.62 }
                Caption {
                    anchors.right:parent.left; anchors.rightMargin:10; y:-height/2
                    visible:panel.count>0; text:Number(((4-index)*panel.step).toFixed(3))
                }
            }
        }
        Repeater {
            model:panel.count<2 ? 0 : Math.min(panel.count,plot.width<410 ? 3 : 5)
            Caption {
                x:plot.width*index/(parentTicks-1)-width/2; y:plot.height+10
                readonly property int parentTicks: Math.max(2,Math.min(panel.count,plot.width<410 ? 3 : 5))
                text:panel.latest && panel.samples.length ? panel.stamp(panel.samples[0][2]+(panel.latest[2]-panel.samples[0][2])*index/(parentTicks-1)) : ""
            }
        }
        Canvas {
            anchors.fill:parent
            antialiasing:true
            property var points: panel.samples
            property color readInk: panel.blue
            property color writeInk: panel.teal
            onPointsChanged:requestPaint()
            onReadInkChanged:requestPaint()
            onWriteInkChanged:requestPaint()
            onWidthChanged:requestPaint()
            onHeightChanged:requestPaint()
            onPaint:{
                const ctx=getContext("2d")
                ctx.clearRect(0,0,width,height)
                if (panel.count<2 || width<=0) return
                ctx.lineJoin="round"
                ctx.lineWidth=2.3
                for (let j=0;j<2;j++) {
                    const ink=j ? writeInk : readInk
                    // Monotone cubic Hermite interpolation preserves measured extrema.
                    const xs=[], ys=[], slopes=[], tangents=[]
                    for(let i=0;i<panel.count;i++) {
                        xs.push(panel.px(i))
                        ys.push(panel.py(i,j))
                        if(i) slopes.push((ys[i]-ys[i-1])/(xs[i]-xs[i-1]))
                    }
                    tangents.push(slopes[0])
                    for(let i=1;i<slopes.length;i++) {
                        const a=slopes[i-1], b=slopes[i]
                        tangents.push(a*b<=0 ? 0 : 2*a*b/(a+b))
                    }
                    tangents.push(slopes[slopes.length-1])
                    ctx.beginPath()
                    ctx.moveTo(xs[0],ys[0])
                    for(let i=1;i<panel.count;i++) {
                        const d=(xs[i]-xs[i-1])/3
                        ctx.bezierCurveTo(xs[i-1]+d,ys[i-1]+d*tangents[i-1],
                                          xs[i]-d,ys[i]-d*tangents[i],xs[i],ys[i])
                    }
                    ctx.strokeStyle=ink
                    ctx.stroke()
                    ctx.lineTo(width,height)
                    ctx.lineTo(0,height)
                    ctx.closePath()
                    const wash=ctx.createLinearGradient(0,0,0,height)
                    wash.addColorStop(0,Qt.rgba(ink.r,ink.g,ink.b,0.24))
                    wash.addColorStop(1,Qt.rgba(ink.r,ink.g,ink.b,0.015))
                    ctx.fillStyle=wash
                    ctx.fill()
                }
            }
        }
        Caption {
            anchors.centerIn:parent; visible:panel.count<2
            text:panel.count ? "等待下一次采样…" : panel.status
            padding:8; Rectangle { anchors.fill:parent; radius:6; color:panel.color; z:-1 }
        }
        HoverHandler { id:cursor }
        readonly property int selected: {
            if (!cursor.hovered) return panel.count-1
            let best=-1,dist=Infinity
            for(let i=0;i<panel.count;i++) {
                const d=Math.abs(panel.px(i)-cursor.point.position.x)
                if(d<dist) { best=i; dist=d }
            }
            return best
        }
        Item {
            visible:plot.selected>=0
            x:visible ? panel.px(plot.selected) : 0
            Rectangle { visible:cursor.hovered; width:1; height:plot.height; color:Theme.mutedText; opacity:0.6 }
            Repeater {
                model:2
                Rectangle {
                    width:10; height:10; radius:5; x:-5
                    y:plot.selected>=0 ? panel.py(plot.selected,index)-5 : 0
                    color:index ? panel.teal : panel.blue
                    border.width:2; border.color:panel.color
                }
            }
            Rectangle {
                id:tip
                visible:cursor.hovered && plot.selected>=0
                x:parent.x+width+14>plot.width ? -width-12 : 12
                y:4; width:158; height:84; radius:9; color:Theme.surfaceElevated; border.color:Theme.border
                readonly property var point:visible ? panel.samples[plot.selected] : null
                Column {
                    x:12; y:10; spacing:5
                    Caption { text:tip.point ? panel.stamp(tip.point[2]) : "" }
                    Caption { color:panel.blue; text:tip.point ? "读取   "+panel.fmt(tip.point[0]) : "" }
                    Caption { color:panel.teal; text:tip.point ? "写入   "+panel.fmt(tip.point[1]) : "" }
                }
            }
        }
    }
}
