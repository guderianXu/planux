import QtQuick
import QtQuick.Controls

Item {
    id: tile
    required property var entry
    signal activated()
    readonly property string family: entry.family || "unknown"
    readonly property color ink: ({
        image:"#239f85", video:"#7555cb", audio:"#d64a84", pdf:"#dc4851",
        archive:"#c28125", document:"#347ad9", sheet:"#199565", code:"#3e66be",
        script:"#3e66be", slides:"#e57336", text:"#507faa", config:"#66738c"
    })[family] || "#73859f"
    readonly property bool loaded: thumb.status===Image.Ready && thumb.sourceSize.width>1
    Rectangle {
        visible:tile.family==="folder"
        width:parent.width-2; height:width*0.66; radius:5
        anchors.centerIn:parent; anchors.verticalCenterOffset:2
        color:"#388ae4"
        Rectangle { width:parent.width*0.46; height:9; y:-4; radius:4; color:parent.color }
        Rectangle { anchors.fill:parent; anchors.topMargin:4; radius:4
            gradient: Gradient {
                GradientStop { position:0; color:"#86d6ff" }
                GradientStop { position:1; color:"#419bfa" }
            }
        }
    }
    Item {
        visible:tile.family!=="folder" && !tile.loaded
        anchors.centerIn:parent; width:parent.width*0.77; height:parent.width*0.95
        Rectangle {
            anchors.fill:parent; radius:5; color:"#f5f8fd"; border.color:"#bac8dc"
            Rectangle { width:parent.width*0.48; height:2; x:5; y:7; color:"#bccbdc" }
            Rectangle { width:parent.width*0.63; height:2; x:5; y:12; color:"#bccbdc" }
        }
        Rectangle {
            width:parent.width+4; height:parent.height*0.41; x:-2; radius:3
            anchors.bottom:parent.bottom; anchors.bottomMargin:4; color:tile.ink
            Text {
                anchors.fill:parent; anchors.margins:1
                text:tile.entry.badge || "FILE"; textFormat:Text.PlainText; color:"white"
                font.bold:true; font.pixelSize:10; minimumPixelSize:6; fontSizeMode:Text.Fit
                horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter
            }
        }
    }
    Image {
        id:thumb
        anchors.fill:parent; asynchronous:true; fillMode:Image.PreserveAspectFit
        source:tile.entry.thumb || ""
    }
    Rectangle {
        visible:tile.loaded && tile.family==="video"
        anchors.centerIn:parent; width:19; height:19; radius:10; color:"#a0000000"
        Text { anchors.centerIn:parent; text:"▶"; color:"white"; font.pixelSize:10 }
    }
    Rectangle {
        visible:!!label.text && tile.width>70
        anchors.right:parent.right;anchors.bottom:parent.bottom
        radius:4;color:"#b0202734";width:label.implicitWidth+8;height:label.implicitHeight+5
        Text { id:label;anchors.centerIn:parent;color:"white";font.pixelSize:10
            text:thumb.status===Image.Ready ? cleaner.caption(tile.entry.thumb||"") : "" }
    }
    MouseArea {
        anchors.fill:parent; enabled:!!tile.entry.preview || !!tile.entry.dir
        cursorShape:Qt.PointingHandCursor
        onClicked:tile.activated()
    }
}
