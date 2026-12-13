import QtQuick
import QtQuick.Controls

Rectangle {
    id: menu
    required property var editor
    required property var session
    required property real space
    signal command(string name)
    property string dismissed: ""
    readonly property string token: {
        if (!editor.activeFocus || !editor.enabled || editor.selectionStart !== editor.selectionEnd
            || editor.preeditText || session.busy) return ""
        const before = editor.text.slice(0,editor.cursorPosition)
        const skill = before.match(/(?:^|\s)(\$[^\s$]*)$/)
        if (skill) return skill[1]
        return /^\/[^\s/]*$/.test(before) && editor.cursorPosition === editor.length ? before : ""
    }
    readonly property bool skill: token.startsWith("$")
    readonly property var choices: {
        if (!token) return []
        const source = skill ? session.skillMenu : session.commands
        const term = token.slice(1).toLowerCase()
        if (!term) return source
        const matches = c => (c.name+" "+c.title).toLowerCase().includes(term)
        return source.filter(matches).concat(source.filter(c => !matches(c) && c.detail.toLowerCase().includes(term)))
    }
    onTokenChanged: { dismissed = ""; results.currentIndex = 0 }
    onChoicesChanged: results.currentIndex = 0
    function accept(index) {
        const choice = choices[index]
        if (!choice) return
        const start = editor.cursorPosition-token.length
        const insertion = skill ? "$"+choice.name+" " : choice.name === "skills" ? "$" : choice.prompt || ""
        editor.remove(start,editor.cursorPosition)
        editor.insert(start,insertion)
        editor.cursorPosition = start+insertion.length
        if (!insertion) command(choice.name)
    }
    function pick() {
        if (!visible || !choices.length) return false
        accept(Math.max(0,results.currentIndex))
        return true
    }
    function handle(event) {
        if (!visible || editor.preeditText) return false
        if (event.key === Qt.Key_Escape) { dismissed = token; return true }
        if (!choices.length) return false
        if (event.key === Qt.Key_Tab) return pick()
        if (event.key !== Qt.Key_Down && event.key !== Qt.Key_Up) return false
        const offset = event.key === Qt.Key_Down ? 1 : -1
        results.currentIndex = (results.currentIndex+offset+choices.length)%choices.length
        results.positionViewAtIndex(results.currentIndex,ListView.Contain)
        return true
    }
    visible: !!token && token !== dismissed && (choices.length > 0 || token.length === 1)
    radius: 15; color: look.bg; border.color: look.line
    height: Math.min(Math.max(45,space),Math.max(1,Math.min(9,choices.length))*38+14)
    Text {
        visible: menu.choices.length === 0; anchors.centerIn: parent
        color: look.muted; font.family: look.family; font.pixelSize: 13
        text: menu.session.skillStatus === "检查中" ? "正在读取技能…" :
              menu.session.skillStatus === "检查失败" ? "技能列表读取失败" : "当前项目没有可用技能"
    }
    ListView {
        id: results
        anchors.fill: parent; anchors.margins: 7; clip: true
        model: menu.choices; currentIndex: 0
        ScrollBar.vertical: ScrollBar {}
        delegate: AbstractButton {
            id: choice
            required property var modelData
            required property int index
            width: results.width-5; height: 38
            hoverEnabled: true; focusPolicy: Qt.NoFocus
            Accessible.name: modelData.title+" "+modelData.detail
            ToolTip.visible: hovered && !!modelData.detail; ToolTip.delay: 650; ToolTip.text: modelData.detail
            onClicked: menu.accept(index)
            HoverHandler { onPointChanged: if (hovered) results.currentIndex = choice.index }
            background: Rectangle { radius: 9; color: choice.index === results.currentIndex ? look.hover : "transparent" }
            contentItem: Item {
                Icon { x: 10; anchors.verticalCenter: parent.verticalCenter; width: 17; name: choice.modelData.icon; ink: look.muted }
                Text {
                    id: name
                    x: 36; width: Math.min(implicitWidth,(tail.x-x)*0.62); anchors.verticalCenter: parent.verticalCenter
                    text: choice.modelData.title; textFormat: Text.PlainText; elide: Text.ElideRight
                    font.family: look.family; font.pixelSize: look.uiSize; font.weight: Font.Medium; color: look.fg
                }
                Text {
                    x: name.x+name.width+10; width: Math.max(0,tail.x-x-10); anchors.verticalCenter: parent.verticalCenter
                    text: choice.modelData.detail; textFormat: Text.PlainText; elide: Text.ElideRight
                    font.family: look.family; font.pixelSize: 13; color: look.muted
                }
                Text {
                    id: tail
                    anchors.right: parent.right; anchors.rightMargin: 10; anchors.verticalCenter: parent.verticalCenter
                    font.family: look.family; font.pixelSize: 12; color: look.muted
                    text: choice.modelData.source || "/"+choice.modelData.name
                }
            }
        }
    }
}
