import QtQuick
import QtQuick.Controls
import QtQuick.Shapes

AbstractButton {
    id: meter
    required property var quota
    readonly property var current: quota.selected
    readonly property color ink: current && current.remaining <= 10 ? look.warning : look.fg
    width: 38; height: 38; hoverEnabled: true
    Accessible.name: "使用额度，" + quota.summary
    ToolTip.visible: hovered && !details.visible
    ToolTip.delay: 200
    ToolTip.text: quota.summary
    background: Rectangle {
        radius: 10
        color: meter.hovered || meter.visualFocus || details.visible ? look.hover : "transparent"
    }
    contentItem: Item {
        Rectangle {
            anchors.centerIn: parent; width: 24; height: 24; radius: 12
            color: "transparent"; border.width: 2; border.color: look.line
        }
        Shape {
            width: 24; height: 24; anchors.centerIn: parent
            visible: !!meter.current && meter.current.remaining > 0
            ShapePath {
                strokeColor: meter.ink; strokeWidth: 2; capStyle: ShapePath.RoundCap
                fillColor: "transparent"
                PathAngleArc {
                    centerX: 12; centerY: 12; radiusX: 11; radiusY: 11
                    startAngle: -90; sweepAngle: meter.current ? meter.current.remaining*3.6 : 0
                }
            }
        }
        Rectangle {
            width: 8; height: 8; radius: 2; rotation: 45; anchors.centerIn: parent
            color: meter.current ? look.muted : look.line
        }
    }
    onClicked: {
        if (details.visible) { details.close(); return }
        details.open()
        if (Date.now()-quota.updatedAt > 60000) quota.refresh()
    }
    onVisibleChanged: if (!visible) details.close()
    Popup {
        id: details
        x: 0; y: -implicitHeight-8
        width: 272; padding: 16; focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
        background: Rectangle { radius: 14; color: look.bg; border.color: look.line }
        contentItem: Column {
            spacing: 13
            Item {
                width: parent.width; height: 26
                Text {
                    text: "Codex 使用额度"; font.family: look.family; font.pixelSize: 15
                    font.weight: Font.DemiBold; color: look.fg; anchors.verticalCenter: parent.verticalCenter
                }
                Tool {
                    anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                    visible: meter.quota.available; enabled: !meter.quota.loading
                    glyph: "refresh"; help: "刷新额度"; onClicked: meter.quota.refresh()
                }
            }
            Hint { visible: !meter.current; text: meter.quota.reason }
            Repeater {
                model: meter.quota.windows
                delegate: Column {
                    id: entry
                    required property var modelData
                    width: parent.width; spacing: 6
                    Item {
                        width: parent.width; height: 21
                        Text {
                            font.family: look.family; font.pixelSize: 14; color: look.fg
                            text: entry.modelData.label
                        }
                        Text {
                            anchors.right: parent.right; font.family: look.family; font.pixelSize: 14
                            font.weight: Font.Medium; color: look.fg; text: "剩余 "+entry.modelData.remaining+"%"
                        }
                    }
                    Rectangle {
                        width: parent.width; height: 5; radius: 2.5; color: look.hover
                        Rectangle {
                            width: parent.width*entry.modelData.remaining/100; height: parent.height
                            radius: parent.radius; color: entry.modelData.remaining <= 10 ? look.warning : look.accent
                        }
                    }
                    Hint {
                        text: entry.modelData.reset ? Qt.formatDateTime(new Date(entry.modelData.reset*1000),
                              "M 月 d 日 HH:mm")+" 重置" : "重置时间未知"
                        font.pixelSize: 12
                    }
                }
            }
            Hint {
                visible: !!meter.current && (meter.quota.loading || meter.quota.failed)
                text: meter.quota.loading ? "正在更新…" : "刷新失败，显示上次查询结果"
                font.pixelSize: 12
            }
        }
    }
}
