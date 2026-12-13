import QtQuick
import QtQuick.Controls

Tool {
    id: picker
    required property var session
    required property bool compact
    property bool confirming: false
    enabled: !session.busy
    glyph: session.accessMode.icon
    text: compact ? "" : session.accessMode.title
    help: session.accessMode.title + " · " + session.accessMode.detail
    ink: session.access === "full" ? look.warning : look.fg
    function show() { confirming = false; menu.open() }
    onClicked: show()
    onEnabledChanged: if (!enabled) menu.close()
    Popup {
        id: menu
        width: 334; y: -height-7; x: -32; padding: 10; focus: true
        background: Rectangle { radius: 14; color: look.bg; border.color: look.line }
        contentItem: Column {
            spacing: 3
            Hint {
                leftPadding: 10; topPadding: 4; bottomPadding: 6
                text: picker.confirming ? "允许完全访问？" : "访问权限 · 从下一条消息生效"
                heading: picker.confirming
            }
            Repeater {
                model: picker.confirming ? [] : picker.session.accessModes
                delegate: AbstractButton {
                    id: entry
                    required property var modelData
                    width: parent.width; height: 58; hoverEnabled: true
                    readonly property color tone: modelData.id === "full" ? look.warning : look.fg
                    Accessible.name: modelData.title+" "+modelData.detail
                    background: Rectangle {
                        radius: 9; color: entry.hovered || entry.visualFocus ? look.hover : "transparent"
                    }
                    contentItem: Item {
                        Icon { x: 8; y: 20; name: entry.modelData.icon; ink: entry.tone }
                        Column {
                            x: 36; anchors.verticalCenter: parent.verticalCenter; width: parent.width-64; spacing: 2
                            Text { text: entry.modelData.title; font.family: look.family; font.pixelSize: 14
                                   font.weight: Font.Medium; color: entry.tone }
                            Text { text: entry.modelData.detail; width: parent.width; wrapMode: Text.Wrap
                                   font.family: look.family; font.pixelSize: 12; color: look.muted }
                        }
                        Icon { anchors.right: parent.right; anchors.rightMargin: 6; y: 20; name: "check"
                               visible: picker.session.access === entry.modelData.id; ink: entry.tone }
                    }
                    onClicked: {
                        if (modelData.id === "full" && picker.session.access !== "full") picker.confirming = true
                        else { picker.session.access = modelData.id; menu.close() }
                    }
                }
            }
            Hint {
                visible: picker.confirming; leftPadding: 10; rightPadding: 10; bottomPadding: 12
                text: "Codex 可以联网、修改或删除当前系统用户可访问的文件，无需逐次批准。仅对当前对话生效，请只在可信项目中使用。"
            }
            Row {
                visible: picker.confirming; spacing: 10; leftPadding: 7
                Tool { text: "取消"; outline: true; onClicked: menu.close() }
                Tool { text: "允许完全访问"; ink: look.warning
                       onClicked: { picker.session.access = "full"; menu.close() } }
            }
        }
    }
}
