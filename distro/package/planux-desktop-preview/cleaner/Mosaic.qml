import QtQuick
import QtQuick.Controls

Item {
    id: map
    property var rows: []
    property bool byType: true
    signal enter(var entry)
    signal reveal(string path)
    readonly property var colors: ["#365ebc","#7160cb","#118781","#bf6041","#9e508e","#4974cf","#437492"]
    // Split sorted weights along the long axis, preserving proportional area.
    function layout() {
        let cells=[], sum=0
        for (let e of rows) sum+=e.bytes
        function split(a,b,x,y,w,h,total) {
            if (!total || b<=a) return
            if (b-a===1) {
                cells.push({entry:rows[a],px:x,py:y,w:w,h:h,pct:(100*total/sum).toFixed(1)})
                return
            }
            let n=a, part=0
            do { part+=rows[n++].bytes } while(n<b-1 && part<total/2)
            let r=part/total
            if (w>=h) {
                split(a,n,x,y,w*r,h,part)
                split(n,b,x+w*r,y,w*(1-r),h,total-part)
            } else {
                split(a,n,x,y,w,h*r,part)
                split(n,b,x,y+h*r,w,h*(1-r),total-part)
            }
        }
        split(0,rows.length,0,0,width,height,sum)
        return cells
    }
    Repeater {
        model: map.layout()
        Rectangle {
            required property var modelData
            required property int index
            property var entry: modelData.entry
            x:modelData.px; y:modelData.py
            width:Math.max(0,modelData.w-3); height:Math.max(0,modelData.h-3)
            radius:Math.min(9,width/5,height/5)
            clip:true
            color:map.colors[map.byType && !entry.dir ? Math.max(0,["文档","应用","媒体","系统","其他"].indexOf(entry.type)) : index%7]
            border.width:hover.hovered?2:0; border.color:"#c9deff"
            HoverHandler { id:hover; cursorShape:Qt.PointingHandCursor }
            ToolTip.visible:hover.hovered
            ToolTip.text:entry.path+" · "+entry.size+" · 本页 "+modelData.pct+"%"
            Column {
                anchors.centerIn:parent
                width:Math.max(0,parent.width-14)
                visible:parent.width>48 && parent.height>38
                Text { width:parent.width; text:entry.name; textFormat:Text.PlainText; elide:Text.ElideMiddle; color:"white"; horizontalAlignment:Text.AlignHCenter; font.bold:true }
                Text { width:parent.width; text:entry.size; color:"#e8edff"; horizontalAlignment:Text.AlignHCenter; font.pixelSize:12 }
            }
            TapHandler { acceptedButtons:Qt.LeftButton; onTapped:map.enter(entry) }
            TapHandler { acceptedButtons:Qt.RightButton; onTapped:map.reveal(entry.path) }
        }
    }
}
