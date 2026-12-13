import QtQuick
import QtQuick.Controls

Column {
    id: group
    required property string summary
    required property string progress
    required property var steps
    required property bool unfolded
    signal toggle()
    signal inspecting()
    spacing: 4

    AbstractButton {
        id: heading
        height: 28; width: Math.min(group.width, label.implicitWidth + 57)
        hoverEnabled: true
        Accessible.name: group.summary
        onClicked: group.toggle()
        background: Rectangle { radius: 7; color: heading.hovered || heading.visualFocus ? look.hover : "transparent" }
        contentItem: Item {
            Icon {
                x: 3; width: 16; anchors.verticalCenter: parent.verticalCenter
                name: group.steps?.count && group.steps.get(0)?.category === "file" ? "edit" : "terminal"
                ink: label.color
            }
            Text {
                font.family: look.family
                id: label
                x: 25; width: parent.width-47; anchors.verticalCenter: parent.verticalCenter
                font.pixelSize: look.uiSize; elide: Text.ElideRight; text: group.summary
                color: group.progress === "inProgress" ? look.accent : group.progress === "failed" ? look.warning : look.muted
            }
            Icon { anchors.right: parent.right; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter
                   name: group.unfolded ? "down" : "right"; width: 14; ink: label.color }
        }
    }
    Loader {
        active: group.unfolded
        visible: active && item !== null
        height: visible ? item.implicitHeight : 0
        width: group.width
        sourceComponent: Item {
            implicitHeight: items.implicitHeight
            Rectangle { x: 10; width: 1; height: parent.height; color: look.line }
            Column {
                id: items
                x: 19; width: parent.width-x; spacing: 3
                Repeater {
                    model: group.steps
                    delegate: Column {
                        id: step
                        required property var model
                        required property int index
                        width: items.width
                        AbstractButton {
                            id: operation
                            width: parent.width; height: 30; hoverEnabled: true
                            Accessible.name: step.model.title
                            onClicked: {
                                group.inspecting()
                                group.steps.setProperty(step.index,"opened",!step.model.opened)
                            }
                            background: Rectangle {
                                radius: 7; color: operation.hovered || operation.visualFocus ? look.hover : "transparent"
                            }
                            contentItem: Item {
                                Icon {
                                    x: 6; width: 15; anchors.verticalCenter: parent.verticalCenter
                                    name: step.model.category === "command" ? "terminal" : step.model.category === "file" ? "edit" : "monitor"
                                    ink: look.muted
                                }
                                Text {
                                    font.family: look.family
                                    x: 29; anchors.verticalCenter: parent.verticalCenter; width: Math.max(0,badge.x-x-8)
                                    font.pixelSize: look.uiSize; color: look.muted; textFormat: Text.PlainText
                                    text: step.model.title; elide: Text.ElideRight
                                }
                                Text {
                                    font.family: look.family
                                    id: badge
                                    anchors.right: parent.right; anchors.rightMargin: 25; anchors.verticalCenter: parent.verticalCenter
                                    font.pixelSize: 12
                                    text: ({inProgress:"运行中",failed:"失败",declined:"已拒绝",interrupted:"已停止"})[step.model.state]
                                          || step.model.note || "已完成"
                                    color: step.model.state === "inProgress" ? look.accent
                                           : step.model.state === "failed" || step.model.state === "declined" ? look.warning : look.muted
                                }
                                Icon { anchors.right: parent.right; anchors.rightMargin: 4; anchors.verticalCenter: parent.verticalCenter
                                       name: step.model.opened ? "down" : "right"; width: 14; ink: look.muted }
                            }
                        }
                        Loader {
                            active: step.model.opened
                            visible: active && item !== null
                            height: visible ? item.implicitHeight : 0
                            width: parent.width
                            sourceComponent: ScrollView {
                                implicitHeight: Math.min(215, output.implicitHeight)
                                clip: true
                                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                                background: Rectangle { color: look.sidebar; radius: 8 }
                                TextArea {
                                    id: output
                                    readOnly: true; selectByMouse: true; textFormat: TextEdit.PlainText
                                    font.family: "monospace"; font.pixelSize: look.codeSize; color: look.fg
                                    padding: 11; rightPadding: 18; wrapMode: TextEdit.Wrap
                                    text: step.model.detail + (step.model.output ? "\n\n" + step.model.output : "")
                                    background: Item {}
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
