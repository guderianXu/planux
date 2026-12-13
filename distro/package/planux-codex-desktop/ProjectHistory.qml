import QtQuick
import QtQuick.Controls

Item {
    id: panel
    required property var session
    required property string query
    signal openChat(string tid)
    signal newInProject(string directory)
    signal chooseFolder()
    property bool grouped: true
    property bool archived: false
    readonly property var store: session.sidebar
    property var target: ({})
    function showMenu(data, source, x, y) {
        if (session.busy || (data.header && !data.dir)) return
        target = data
        const p = source.mapToItem(menu.parent,x,y)
        menu.x = Math.max(5,Math.min(p.x, menu.parent.width-menu.width-5))
        menu.y = Math.max(5,Math.min(p.y, menu.parent.height-menu.implicitHeight-5))
        menu.open()
    }
    function manage(op, data, name) {
        const problem = store.manage(data.header ? "project" : "chat",data.header ? data.dir : data.id,op,name)
        session.error = problem
    }
    function rename() {
        renameField.text = target.title
        renamePopup.open()
    }
    property var folded: ({})
    readonly property string filter: query.trim().toLowerCase()
    function toggle(dir, expand) {
        const y = list.contentY - list.originY
        const next = Object.assign({}, folded)
        next[dir] = !expand
        folded = next
        list.forceLayout()
        list.contentY = list.originY + Math.max(0, Math.min(y, list.contentHeight-list.height))
    }
    function matches(t) {
        return !filter || t.title.toLowerCase().includes(filter) || t.dir.toLowerCase().includes(filter)
    }
    readonly property var rows: {
        if (archived) {
            const projects = store.archivedProjects.map(g => ({dir:g.dir,title:g.name,header:true,count:g.count}))
            return projects.concat(store.archivedChats).filter(matches)
        }
        if (!grouped) return store.recent.filter(matches)
        const list = []
        for (const group of store.groups) {
            const byName = group.name.toLowerCase().includes(filter)
            const chats = byName ? group.chats : group.chats.filter(matches)
            if (filter && !byName && !chats.length && !group.dir.toLowerCase().includes(filter)) continue
            const open = !!filter || !folded[group.dir]
            list.push({header:true, dir:group.dir, title:group.name, count:chats.length, open:open,pinned:group.pinned})
            if (open) for (const t of chats) list.push(t)
        }
        return list
    }
    function startChat(dir) {
        if (!dir || session.busy) return
        if (folded[dir]) toggle(dir, true)
        newInProject(dir)
    }
    onFilterChanged: list.positionViewAtBeginning()
    onGroupedChanged: list.positionViewAtBeginning()
    Rectangle {
        id: modes
        y: 2; width: parent.width-60; height: 29; radius: 8; color: look.hover
        Row {
            anchors.fill: parent; anchors.margins: 2
            Repeater {
                model: ["项目", "最近对话"]
                delegate: AbstractButton {
                    id: mode
                    required property int index
                    required property string modelData
                    readonly property bool active: !panel.archived && panel.grouped === (index === 0)
                    width: index === 0 ? Math.floor(parent.width*0.41) : parent.width-Math.floor(parent.width*0.41)
                    height: parent.height; hoverEnabled: true
                    text: modelData
                    Accessible.checkable: true; Accessible.checked: active
                    onClicked: { panel.archived = false; panel.grouped = index === 0 }
                    background: Rectangle {
                        radius: 6; color: mode.active ? look.bg : mode.hovered ? look.hover : "transparent"
                        border.color: mode.visualFocus ? look.accent : "transparent"
                    }
                    contentItem: Text {
                        font.family: look.family
                        text: mode.text; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter
                        font.pixelSize: 13; font.weight: mode.active ? Font.Medium : Font.Normal
                        color: mode.active ? look.fg : look.muted
                    }
                }
            }
        }
    }
    Tool {
        x: parent.width-58; glyph: "plus"; iconSize: 16; help: "选择文件夹并新建项目对话"
        enabled: !panel.session.busy; onClicked: panel.chooseFolder()
    }
    Tool {
        x: parent.width-28; glyph: "refresh"; iconSize: 14; ink: look.muted
        help: "刷新对话"; enabled: panel.session.online && !panel.session.listing
        onClicked: { panel.session.refresh(); if (panel.archived) panel.store.loadArchive() }
    }
    ListView {
        id: list
        y: 39; width: parent.width; height: parent.height-y-37
        clip: true; boundsBehavior: Flickable.StopAtBounds
        model: panel.rows
        ScrollBar.vertical: ScrollBar {}
        delegate: Item {
            id: entry
            required property var modelData
            readonly property bool header: !!modelData.header
            readonly property bool active: header ? modelData.dir === bridge.project
                                                   : modelData.id === panel.session.thread
            width: list.width; height: panel.archived ? 46 : header ? 36 : panel.grouped ? 32 : 48
            MouseArea {
                anchors.fill: parent; z: 2; acceptedButtons: Qt.RightButton
                onClicked: mouse => panel.showMenu(entry.modelData,entry,mouse.x,mouse.y)
            }
            AbstractButton {
                id: action
                Keys.onMenuPressed: panel.showMenu(entry.modelData,entry,10,height)
                width: parent.width - (compose.visible ? compose.width : 0); height: parent.height
                hoverEnabled: true
                enabled: entry.header || (!panel.session.busy && panel.session.online)
                Accessible.name: entry.modelData.title
                ToolTip.visible: hovered; ToolTip.delay: 650
                ToolTip.text: entry.header ? (entry.modelData.dir || "无工作目录") + " · " + entry.modelData.count + " 个对话"
                                          : entry.modelData.title + "\n" + entry.modelData.dir
                onClicked: {
                    const t = entry.modelData
                    if (panel.archived) panel.showMenu(t,entry,10,height)
                    else if (!entry.header) panel.openChat(t.id)
                    else if (!t.count) panel.startChat(t.dir)
                    else if (!panel.filter) panel.toggle(t.dir, !t.open)
                }
                background: Rectangle {
                    radius: 8
                    color: !entry.header && entry.active ? look.tint : action.hovered ? look.hover : "transparent"
                    border.color: action.visualFocus ? look.accent : "transparent"
                }
                contentItem: Item {
                    Icon {
                        x: 2; width: 14; anchors.verticalCenter: parent.verticalCenter
                        visible: entry.header && !panel.archived && entry.modelData.count > 0 && !panel.filter
                        name: entry.modelData.open ? "down" : "right"; ink: look.muted
                    }
                    Icon {
                        visible: entry.header || panel.archived; x: panel.archived ? 7 : 18; width: 16; anchors.verticalCenter: parent.verticalCenter
                        name: entry.header ? "folder" : "chat"; ink: entry.active ? look.accent : look.muted
                    }
                    Icon {
                        id: pinnedIcon
                        visible: !!entry.modelData.pinned && !panel.archived
                        x: count.visible ? count.x-18 : parent.width-20
                        y: panel.grouped ? (parent.height-height)/2 : 7; width: 13; name: "pin"; ink: look.accent
                    }
                    Text {
                        font.family: look.family
                        x: panel.archived ? 30 : panel.grouped ? (entry.header ? 41 : 42) : 10
                        y: panel.grouped && !panel.archived ? (parent.height-height)/2 : 5
                        width: parent.width-x-(count.visible ? count.width+11 : 8)-(pinnedIcon.visible ? 17 : 0)
                        text: entry.modelData.title; textFormat: Text.PlainText; elide: entry.header ? Text.ElideMiddle : Text.ElideRight
                        font.pixelSize: look.uiSize; font.weight: entry.header || entry.active ? Font.Medium : Font.Normal
                        color: entry.active ? look.accent : look.fg
                    }
                    Text {
                        font.family: look.family
                        id: count
                        visible: entry.header && !panel.archived; anchors.verticalCenter: parent.verticalCenter
                        anchors.right: parent.right; anchors.rightMargin: 5; font.pixelSize: look.captionSize
                        text: entry.header ? entry.modelData.count : ""; color: look.muted
                    }
                    Text {
                        font.family: look.family
                        visible: !panel.grouped || panel.archived; x: panel.archived ? 30 : 10; y: 25
                        width: parent.width-(panel.archived ? 38 : 66); elide: Text.ElideMiddle
                        text: panel.archived ? entry.modelData.dir : entry.modelData.dir ? entry.modelData.dir.split("/").pop() || "/" : "未分组"
                        textFormat: Text.PlainText; color: look.muted; font.pixelSize: look.captionSize
                    }
                    Text {
                        font.family: look.family
                        visible: !panel.grouped && !panel.archived; y: 25; anchors.right: parent.right; anchors.rightMargin: 10
                        text: entry.modelData.updated ? Qt.formatDateTime(new Date(entry.modelData.updated*1000),"MM/dd") : ""
                        color: look.muted; font.pixelSize: look.captionSize
                    }
                }
            }
            Tool {
                id: compose
                visible: panel.archived || (entry.header && !!entry.modelData.dir)
                anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                iconSize: 14; glyph: panel.archived ? "back" : "edit"; ink: hovered ? look.accent : look.muted
                enabled: !panel.session.busy; help: panel.archived ? "恢复" : "在 " + entry.modelData.dir + " 中新建对话"
                onClicked: panel.archived ? panel.manage("restore",entry.modelData) : panel.startChat(entry.modelData.dir)
            }
        }
    }
    Text {
        font.family: look.family
        visible: !list.count
        x: 10; y: 48; color: look.muted; font.pixelSize: 12
        text: !panel.session.online ? "等待连接…" : panel.session.listing ? "正在加载…"
              : panel.filter ? "没有匹配的结果" : panel.archived ? (panel.store.loadingArchive ? "正在加载…" : "暂无归档") : "还没有对话"
    }
    Tool {
        anchors.bottom: parent.bottom; width: parent.width; alignLeft: true
        glyph: "archive"; text: "已归档"; selected: panel.archived
        onClicked: { panel.archived = !panel.archived; if (panel.archived) panel.store.loadArchive() }
    }
    Popup {
        id: menu
        parent: Overlay.overlay; width: 188; padding: 6; focus: true
        background: Rectangle { color: look.bg; border.color: look.line; radius: 12 }
        contentItem: Column {
            spacing: 2
            Tool {
                width: parent.width; alignLeft: true; visible: !panel.archived
                text: panel.target.pinned ? "取消置顶" : "置顶"; glyph: "pin"
                onClicked: { menu.close(); panel.manage(panel.target.pinned ? "unpin" : "pin",panel.target) }
            }
            Tool {
                width: parent.width; alignLeft: true; visible: !panel.archived; text: "重命名"; glyph: "edit"
                onClicked: { menu.close(); panel.rename() }
            }
            Tool {
                width: parent.width; alignLeft: true; visible: !!panel.target.header && !panel.archived
                enabled: !planuxFinder.pending
                text: planuxFinder.pending ? "正在打开访达…" : "在访达中打开"; glyph: "folder"
                onClicked: { menu.close(); panel.manage("finder",panel.target) }
            }
            Rectangle { width: parent.width-12; x: 6; height: 1; color: look.line; visible: !panel.archived }
            Tool {
                width: parent.width; alignLeft: true
                text: panel.archived ? "恢复" : "归档"; glyph: panel.archived ? "back" : "archive"
                onClicked: { menu.close(); panel.manage(panel.archived ? "restore" : "archive",panel.target) }
            }
        }
    }
    Popup {
        id: renamePopup
        parent: Overlay.overlay; anchors.centerIn: parent
        width: 370; padding: 20; focus: true; modal: true
        background: Rectangle { color: look.bg; radius: 14; border.color: look.line }
        Overlay.modal: Rectangle { color: "#3517223a" }
        onOpened: { renameField.forceActiveFocus(); renameField.selectAll() }
        contentItem: Column {
            spacing: 12
            Text { font.family: look.family; text: panel.target.header ? "重命名项目" : "重命名对话"; font.pixelSize: 17; font.weight: Font.DemiBold; color: look.fg }
            Text { font.family: look.family; visible: !!panel.target.header; text: "仅修改显示名称，磁盘上的文件夹保持原名。"; font.pixelSize: 12; color: look.muted }
            TextField {
                id: renameField
                width: parent.width; maximumLength: 100; selectByMouse: true; height: 36; padding: 9
                background: Rectangle { color: look.field; radius: 7; border.color: look.accent }
                onAccepted: if (saveName.enabled) saveName.clicked()
            }
            Row {
                anchors.right: parent.right; spacing: 8
                Tool { text: "取消"; onClicked: renamePopup.close() }
                Tool {
                    id: saveName; text: "保存"; accent: true; enabled: !!renameField.text.trim()
                    onClicked: { renamePopup.close(); panel.manage("rename",panel.target,renameField.text) }
                }
            }
        }
    }
}
