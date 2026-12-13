import QtQuick
import QtQuick.Controls
import "."

Item {
    id: chart
    property var entries: []
    property bool rings: false
    property int scheme: 0
    property real zoom: 1
    property int focusId: -2
    signal enter(var entry)
    signal context(var entry)
    readonly property var colors: ["#325fc0","#7656bc","#14847b","#b85c39","#994885","#5573bc","#428092"]
    readonly property real total: entries.reduce((s,e)=>s+e.bytes,0)
    function tint(e,i) {
        if (e.id<0) return "#828899"
        if (scheme===1 && !e.dir) i=Math.max(0,["文档","应用","媒体","系统","其他"].indexOf(e.type))
        if (scheme===2) return e.age<7?"#14847b":e.age<90?"#3b71c5":e.age<365?"#9254b8":"#bc603a"
        return colors[i%colors.length]
    }
    function hint(e) { return e.path+" · "+e.size+" · "+(100*e.bytes/total).toFixed(2)+"%" }
    onEntriesChanged: { zoom=1; surface.contentX=0;surface.contentY=0; fade.restart() }
    NumberAnimation { id:fade;target:surface;property:"opacity";from:0.4;to:1;duration:150 }
    Flickable {
        id:surface
        anchors.fill:parent;clip:true
        contentWidth:width*chart.zoom;contentHeight:height*chart.zoom
        boundsBehavior:Flickable.StopAtBounds
        Mosaic {
            visible:!chart.rings; width:surface.contentWidth;height:surface.contentHeight
            rows:visible?chart.entries:[]
            focusId:chart.focusId
            tint:chart.tint
            onEnter:entry=>chart.enter(entry)
            onContext:entry=>chart.context(entry)
        }
        Canvas {
            id:wheel
            visible:chart.rings; width:surface.contentWidth;height:surface.contentHeight
            property var slices:chart.entries
            property int scheme:chart.scheme
            property int current:chart.focusId
            property int hovered:-1
            onSlicesChanged:{hovered=-1;requestPaint()}
            onSchemeChanged:requestPaint()
            onCurrentChanged:requestPaint()
            onVisibleChanged:requestPaint()
            onWidthChanged:requestPaint()
            onHeightChanged:requestPaint()
            function pick(x,y) {
                let u=x-width/2,v=y-height/2,d=Math.sqrt(u*u+v*v),r=Math.min(width,height)*0.46
                if (d<r*0.52 || d>r) return -1
                let a=(Math.atan2(v,u)+Math.PI*2.5)%(2*Math.PI)*chart.total/(2*Math.PI)
                for(let i=0;i<slices.length;++i) {a-=slices[i].bytes; if(a<0)return i}
                return -1
            }
            onPaint:{
                let ctx=getContext("2d"),angle=-Math.PI/2,r=Math.min(width,height)*0.46
                ctx.clearRect(0,0,width,height)
                for(let i=0;i<slices.length;++i) {
                    let e=slices[i],end=angle+2*Math.PI*e.bytes/chart.total
                    ctx.beginPath();ctx.arc(width/2,height/2,r,angle,end)
                    ctx.arc(width/2,height/2,r*0.52,end,angle,true);ctx.closePath()
                    ctx.fillStyle=chart.tint(e,i);ctx.fill()
                    ctx.strokeStyle=current===e.id?"#ffffff":Theme.windowBackground
                    ctx.lineWidth=current===e.id?3:1;ctx.stroke();angle=end
                }
            }
            Text {
                anchors.centerIn:parent;width:Math.min(parent.width,parent.height)*0.44
                horizontalAlignment:Text.AlignHCenter;elide:Text.ElideMiddle;color:Theme.textStrong
                textFormat:Text.PlainText
                text:wheel.hovered>=0 && wheel.slices[wheel.hovered]?wheel.slices[wheel.hovered].size:"目录占用"
            }
            MouseArea {
                anchors.fill:parent;hoverEnabled:true;acceptedButtons:Qt.LeftButton|Qt.RightButton
                onPositionChanged:m=>wheel.hovered=wheel.pick(m.x,m.y)
                onExited:wheel.hovered=-1
                onClicked:m=>{
                    const i=wheel.pick(m.x,m.y)
                    if(i>=0) m.button===Qt.RightButton?chart.context(wheel.slices[i]):chart.enter(wheel.slices[i])
                }
            }
            ToolTip.visible:hovered>=0 && !!slices[hovered]
            ToolTip.text:hovered>=0 && slices[hovered]?chart.hint(slices[hovered]):""
        }
        WheelHandler {
            onWheel:event=>{
                let old=chart.zoom
                chart.zoom=Math.min(3,Math.max(1,old+(event.angleDelta.y>0?0.25:-0.25)))
                surface.resizeContent(surface.width*chart.zoom,surface.height*chart.zoom,Qt.point(surface.contentX+event.x,surface.contentY+event.y))
                surface.returnToBounds()
            }
        }
        Label { visible:chart.total===0; anchors.centerIn:parent; text:"没有占用磁盘块的项目" }
    }
}
