import QtQuick
import QtQuick.Controls
Item {
    id: root
    required property var slices
    signal activate(int node)
    property var hovered:null
    onSlicesChanged:{hovered=null;plot.requestPaint()}
    Canvas {
        id:plot
        anchors.fill:parent
        property real radius:Math.min(width,height)/2-6
        onPaint:{
            let c=getContext("2d")
            c.clearRect(0,0,width,height)
            if(radius<=0)return
            let colors=["#446fce","#16a393","#9362d3","#dd8c38","#cf648e","#2995c3"]
            for(let s of root.slices){
                let a=s.start*2*Math.PI,b=a+s.span*2*Math.PI,r=radius*(s.depth+1)/5
                c.beginPath()
                c.arc(width/2,height/2,r+radius/5-1,a,b,false)
                c.arc(width/2,height/2,r,a+(b-a),a,true)
                c.closePath()
                c.fillStyle=colors[s.id%colors.length]
                c.globalAlpha=root.hovered && root.hovered.id!==s.id?0.65:1
                c.fill()
            }
        }
        MouseArea {
            anchors.fill:parent
            hoverEnabled:true
            onPositionChanged:m=>{
                let x=m.x-width/2,y=m.y-height/2
                let depth=Math.floor(Math.sqrt(x*x+y*y)/plot.radius*5)-1
                let angle=(Math.atan2(y,x)/(2*Math.PI)+1)%1
                root.hovered=root.slices.find(s=>s.depth===depth&&angle>=s.start&&angle<s.start+s.span)||null
                plot.requestPaint()
            }
            onExited:{root.hovered=null;plot.requestPaint()}
            onClicked:if(root.hovered && root.hovered.dir)root.activate(root.hovered.id)
            ToolTip.visible:!!root.hovered
            ToolTip.text:root.hovered?root.hovered.path.replace(/</g,"&lt;")+" · "+root.hovered.size+" · "+(root.hovered.span*100).toFixed(1)+"%":""
        }
    }
}
