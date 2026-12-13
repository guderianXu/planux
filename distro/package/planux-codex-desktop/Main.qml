import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Window

ApplicationWindow {
    id: root
    title: (client.caption ? client.caption.slice(0,50) + " · " : "") + "Planux Codex"
    visible: true
    width: Math.min(1120, Screen.width - 48)
    height: Math.min(760, Screen.height - 48)
    minimumWidth: 680
    minimumHeight: 475
    flags: Qt.Window | Qt.FramelessWindowHint
    color: "transparent"
    font.pixelSize: 14
    property bool showSidebar: width >= 760
    property string attachment: ""
    readonly property bool wide: visibility === Window.FullScreen || visibility === Window.Maximized
    readonly property bool empty: !client.thread && !client.busy && client.messages.count === 0
    readonly property string folder: bridge.project.split("/").pop() || "/"
    readonly property bool compact: width < 900
    readonly property int sidebarWidth: !showSidebar ? 0 : compact ? 194 : 232

    function newChat() {
        if (client.busy) return
        client.newChat()
        attachment = ""
        edit.clear()
        edit.forceActiveFocus()
    }
    function chooseProject() {
        if (!client.busy) {
            chooser.currentFolder = bridge.fileUrl(bridge.project)
            chooser.open()
        }
    }
    function submit() {
        if (!client.busy && !client.approvals.length) client.send(edit.text, attachment)
    }
    function toggleMax() { if (wide) showNormal(); else showMaximized() }
    Shortcut { sequence: "Ctrl+N"; enabled: !modal.opened && !settings.visible; onActivated: root.newChat() }
    Shortcut { sequence: "Ctrl+O"; enabled: !modal.opened && !settings.visible; onActivated: root.chooseProject() }
    Shortcut { sequence: "Ctrl+,"; enabled: !modal.opened; onActivated: settings.show() }
    Shortcut { sequence: "Ctrl+B"; enabled: !settings.visible && !modal.opened; onActivated: root.showSidebar = !root.showSidebar }
    Shortcut { sequence: "Ctrl+K"; enabled: !settings.visible && !modal.opened; onActivated: { root.showSidebar = true; search.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+."; enabled: !!client.turn; onActivated: client.interrupt() }
    Shortcut { sequence: "F11"; onActivated: root.visibility === Window.FullScreen ? root.showNormal() : root.showFullScreen() }
    Shortcut { sequence: "Ctrl+W"; onActivated: root.close() }

    Client {
        id: client
        onSubmitted: { edit.clear(); root.attachment = "" }
        onChanged: if (feed.follow) scrollEnd.restart()
        onLoginRequired: settings.show("account")
        onApprovalsChanged: {
            if (approvals.length) modal.open()
            else modal.close()
        }
    }
    Timer { id: scrollEnd; interval: 35; onTriggered: feed.positionViewAtEnd() }
    FileDialog {
        id: imagePicker
        title: "附加图片"
        nameFilters: ["图片 (*.png *.jpg *.jpeg *.webp)"]
        onAccepted: {
            root.attachment = bridge.localPath(selectedFile)
            edit.forceActiveFocus()
        }
    }
    FolderDialog {
        id: chooser
        title: "选择项目文件夹"
        onAccepted: {
            if (bridge.setProject(bridge.localPath(selectedFolder))) client.newChat()
            else client.error = "无法打开这个目录"
        }
    }

    Rectangle {
        id: surface
        anchors.fill: parent
        color: "white"
        radius: root.wide ? 0 : 13
        Rectangle {
            anchors.left: parent.left
            width: root.sidebarWidth
            height: parent.height
            radius: surface.radius
            visible: root.showSidebar && !settings.visible
            color: "#f4f5f8"
            Rectangle { anchors.right: parent.right; width: 14; height: parent.height; color: parent.color }
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: "#e8e9ed" }
        }
        MouseArea {
            z: settings.visible ? 2 : 0
            width: parent.width; height: 50
            onPressed: mouse => { if (inputRouter.isPrimaryButton(mouse.button)) root.startSystemMove() }
            onDoubleClicked: mouse => { if (inputRouter.isPrimaryButton(mouse.button)) root.toggleMax() }
        }
        WindowControls {
            z: 3
            x: 14; y: 18
            fullscreen: root.visibility === Window.FullScreen
            isPrimaryButton: b => inputRouter.isPrimaryButton(b)
            onCloseRequested: root.close()
            onMinimizeRequested: root.showMinimized()
            onMaximizeRequested: root.toggleMax()
            onFullscreenRequested: fullscreen ? root.showNormal() : root.showFullScreen()
        }
        Tool {
            x: root.showSidebar ? root.sidebarWidth - width - 12 : 83
            visible: !settings.visible
            y: 9; glyph: "side"; iconSize: 19
            help: "切换侧栏  Ctrl+B"
            onClicked: root.showSidebar = !root.showSidebar
        }
        Item {
            id: sidebar
            y: 57; height: parent.height-y; width: root.sidebarWidth
            visible: root.showSidebar && !settings.visible
            Tool {
                id: create
                x: 12; width: parent.width-24; height: 36
                glyph: "edit"; text: "新对话"; alignLeft: true
                selected: root.empty; enabled: !client.busy
                onClicked: root.newChat()
                Text { anchors.right: parent.right; anchors.rightMargin: 12; anchors.verticalCenter: parent.verticalCenter
                       text: "Ctrl N"; color: "#7986a2"; font.pixelSize: 11 }
            }
            Rectangle {
                x: 12; y: 45; width: parent.width-24; height: 34; radius: 8
                color: search.activeFocus ? "white" : "#edeff4"
                border.color: search.activeFocus ? "#94abe4" : "transparent"
            }
            Icon { x: 23; y: 54; name: "search"; ink: "#747985"; width: 16 }
            TextField {
                id: search
                x: 47; y: 45; height: 34; width: parent.width-x-42
                placeholderText: "搜索最近对话"
                placeholderTextColor: "#6b707b"; color: "#282d38"
                font.pixelSize: 13; selectByMouse: true; leftPadding: 0
                background: Item {}
            }
            Tool { x: parent.width-45; y: 46; visible: !!search.text; iconSize: 14; glyph: "close"; help: "清空搜索"
                   onClicked: { search.clear(); search.forceActiveFocus() } }
            Text { x: 22; y: 98; color: "#808590"; text: "最近对话"; font.pixelSize: 12 }
            Tool { x: parent.width-43; y: 90; iconSize: 14; glyph: "refresh"; ink: "#757b87"
                   help: "刷新对话"; enabled: client.online; onClicked: client.refresh() }
            ListView {
                id: threads
                x: 12; y: 124; width: parent.width-24; height: parent.height-y-68
                clip: true; model: client.threads; boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                delegate: AbstractButton {
                    id: chatRow
                    required property string title
                    required property string tid
                    required property string directory
                    required property double updated
                    width: threads.width
                    height: visible ? 48 : 0
                    visible: (title+" "+directory).toLowerCase().includes(search.text.toLowerCase())
                    hoverEnabled: true
                    enabled: !client.busy && client.online
                    onClicked: { feed.follow = true; edit.clear(); root.attachment = ""; client.resume(tid) }
                    background: Rectangle {
                        radius: 8
                        color: chatRow.tid === client.thread ? "#e3e7ef" : chatRow.hovered ? "#e9ebf0" : "transparent"
                    }
                    contentItem: Item {
                        Text {
                            x: 10; y: 5; width: parent.width-19; elide: Text.ElideRight
                            text: chatRow.title; textFormat: Text.PlainText; color: "#282e3a"; font.pixelSize: 13
                        }
                        Text {
                            x: 10; y: 25; width: parent.width-66; elide: Text.ElideMiddle
                            text: chatRow.directory.split("/").pop() || "/"; textFormat: Text.PlainText
                            color: "#878c96"; font.pixelSize: 11
                        }
                        Text {
                            y: 25; anchors.right: parent.right; anchors.rightMargin: 10
                            text: Qt.formatDateTime(new Date(chatRow.updated*1000),"MM/dd")
                            color: "#878c96"; font.pixelSize: 11
                        }
                    }
                }
            }
            Text {
                visible: !threads.count || (threads.contentHeight === 0 && !!search.text)
                x: 23; y: 135; color: "#888d98"; font.pixelSize: 12
                text: !client.online ? "等待连接…" : search.text ? "没有匹配的对话" : "还没有对话"
            }
            Rectangle { x: 15; y: parent.height-62; width: parent.width-30; height: 1; color: "#e1e4ea" }
            AbstractButton {
                id: profile
                anchors.bottom: parent.bottom; anchors.bottomMargin: 9
                x: 11; height: 45; width: parent.width-22
                hoverEnabled: true
                onClicked: settings.show("account")
                background: Rectangle { radius: 9; color: profile.hovered ? "#e7eaf0" : "transparent" }
                contentItem: Row {
                    leftPadding: 9; spacing: 10
                    Rectangle {
                        width: 30; height: 30; radius: 15; color: "#e0e5f0"
                        anchors.verticalCenter: parent.verticalCenter
                        Icon { anchors.centerIn: parent; name: "person"; ink: "#586584" }
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter; spacing: 2
                        Text { text: client.account || "Codex"; textFormat: Text.PlainText; width: profile.width-57
                               elide: Text.ElideRight; color: "#242b38"; font.pixelSize: 13; font.weight: Font.Medium }
                        Text { text: client.online ? "Codex CLI 已连接" : client.connecting ? "连接中…" : "未连接"
                               color: "#777e8a"; font.pixelSize: 11 }
                    }
                }
            }
        }

        Item {
            id: main
            visible: !settings.visible
            x: root.sidebarWidth; width: parent.width-x; height: parent.height
            readonly property real bodyWidth: Math.min(width - (root.compact ? 40 : 80), 740)
            Tool {
                id: projectButton
                x: root.showSidebar ? 16 : 125; y: 9
                width: Math.min(natural.width+56, main.width-x-actions.width-38)
                help: bridge.project + "   Ctrl+O"; enabled: !client.busy
                onClicked: root.chooseProject()
                contentItem: Item {
                    Icon { x: 6; name: "folder"; anchors.verticalCenter: parent.verticalCenter }
                    Text { id: natural; visible: false; text: root.folder; font.pixelSize: 14 }
                    Text { x: 32; width: parent.width-50; elide: Text.ElideMiddle; text: root.folder
                           textFormat: Text.PlainText; anchors.verticalCenter: parent.verticalCenter
                           font.pixelSize: 14; font.weight: Font.Medium; color: "#2b3038" }
                    Icon { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                           name: "down"; width: 15; ink: "#7f8690" }
                }
            }
            Row {
                id: actions
                anchors.right: parent.right; anchors.rightMargin: 15; y: 9; spacing: 5
                Tool { visible: !root.showSidebar; glyph: "edit"; help: "新对话"; enabled: !client.busy; onClicked: root.newChat() }
                Tool { visible: !root.showSidebar; glyph: "person"; help: "账户"; onClicked: settings.show("account") }
                Tool { glyph: "settings"; text: root.compact ? "" : "设置"; help: "设置  Ctrl+,"; onClicked: settings.show()
                    Rectangle { visible: web.ready; x: 20; y: 5; width: 7; height: 7; radius: 4; color: "#1aa06b" }
                }
                Tool {
                    glyph: "monitor"; text: "桌面控制"; outline: true
                    help: client.desktopStatus
                    rightPadding: client.desktop ? 16 : 0
                    Rectangle {
                        visible: client.desktop
                        anchors.right: parent.right; anchors.rightMargin: 11; anchors.verticalCenter: parent.verticalCenter
                        width: 7; height: 7; radius: 4; color: client.desktopStatus === "已连接" ? "#20a16c" : "#de9839"
                    }
                    width: implicitWidth+rightPadding
                    onClicked: settings.show("desktop")
                }
            }
            Rectangle {
                id: alert
                visible: !!client.error
                anchors.horizontalCenter: parent.horizontalCenter; width: main.bodyWidth; y: 53; z: 1
                height: visible ? errorText.height + 18 : 0
                color: "#fff1e9"; radius: 9
                Text {
                    id: errorText
                    x: 13; y: 9; width: parent.width - (retry.visible ? 118 : 56)
                    text: client.error; textFormat: Text.PlainText; font.pixelSize: 12
                    color: "#993c16"; maximumLineCount: 3; wrapMode: Text.Wrap; elide: Text.ElideRight
                }
                Tool { id: retry; visible: !client.online && !client.connecting; text: "重连"
                       anchors.right: dismiss.left; onClicked: client.start(client.desktop) }
                Tool { id: dismiss; anchors.right: parent.right; glyph: "close"; onClicked: client.error = "" }
            }
            Column {
                id: welcome
                visible: root.empty
                anchors.horizontalCenter: parent.horizontalCenter
                y: composer.y - height - (root.height < 560 ? 14 : 26)
                spacing: root.height < 560 ? 6 : 14
                Image {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: root.height < 560 ? 40 : 60; height: width
                    source: "planux-codex.svg"; sourceSize.width: 128; sourceSize.height: 128
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "今天想做什么？"; font.pixelSize: root.compact ? 24 : 28
                    font.weight: Font.DemiBold; color: "#1c202b"
                }
            }

            ListView {
                id: feed
                visible: !root.empty
                anchors.horizontalCenter: parent.horizontalCenter
                y: alert.y+alert.height+8; width: main.bodyWidth
                height: Math.max(0, composer.y-y-36)
                property bool follow: true
                onMovementEnded: follow = atYEnd
                onContentHeightChanged: if (follow) scrollEnd.restart()
                onCountChanged: if (!count) follow = true
                clip: true; spacing: 17
                boundsBehavior: Flickable.StopAtBounds
                model: client.messages
                ScrollBar.vertical: ScrollBar { onPressedChanged: feed.follow = !pressed && feed.atYEnd }
                delegate: Item {
                    id: message
                    required property string body
                    required property string kind
                    required property string progress
                    property bool mine: kind === "user"
                    property bool info: !mine && kind !== "agent"
                    property bool expanded: false
                    width: feed.width-10
                    height: bubble.height
                    Rectangle {
                        id: bubble
                        width: message.mine ? Math.min(message.width*0.87, userMeasure.advanceWidth+32) : message.width
                        x: message.mine ? message.width-width : 0
                        height: (message.info ? 35 : 0) + (message.info && !message.expanded
                                ? 0 : content.implicitHeight + (message.kind === "agent" ? 0 : 20))
                        color: message.mine ? "#eff2f7" : message.info ? "#f7f8fa" : "transparent"
                        radius: message.mine ? 16 : 9
                        TextMetrics {
                            id: userMeasure; font: content.font
                            text: message.mine ? (message.body.includes("\n") ? "M".repeat(150) : message.body) : ""
                        }
                        Tool {
                            visible: message.info
                            x: 2; width: parent.width-4; height: 35
                            onClicked: message.expanded = !message.expanded
                            contentItem: Item {
                                Icon { x: 10; anchors.verticalCenter: parent.verticalCenter
                                       name: message.kind === "command" ? "terminal" : message.kind === "file" ? "file" : "monitor" }
                                Text {
                                    x: 36; anchors.verticalCenter: parent.verticalCenter; width: parent.width-150
                                    font.pixelSize: 12; color: "#4c5463"; elide: Text.ElideRight
                                    text: message.body.split("\n")[0]; textFormat: Text.PlainText
                                }
                                Text {
                                    anchors.right: parent.right; anchors.rightMargin: 32; anchors.verticalCenter: parent.verticalCenter
                                    width: 98; elide: Text.ElideRight; horizontalAlignment: Text.AlignRight
                                    textFormat: Text.PlainText
                                    font.pixelSize: 11; color: message.progress === "failed" ? "#b03f2e" : "#687280"
                                    text: ({inProgress:"运行中", completed:"已完成", failed:"失败", declined:"已拒绝"})[message.progress] || message.progress
                                }
                                Icon { anchors.right: parent.right; anchors.rightMargin: 9; anchors.verticalCenter: parent.verticalCenter
                                       name: message.expanded ? "down" : "right"; width: 14 }
                            }
                        }
                        TextEdit {
                            id: content
                            visible: !message.info || message.expanded
                            x: message.kind === "agent" ? 1 : 14
                            y: message.info ? 39 : message.mine ? 10 : 0
                            width: parent.width-2*x
                            readOnly: true; selectByMouse: true
                            // Treat embedded HTML and image references as plain text. A
                            // message must not automatically load local or remote images.
                            textFormat: message.kind === "agent" && !/[<!]/.test(message.body)
                                        ? TextEdit.MarkdownText : TextEdit.PlainText
                            text: message.body
                            font.pixelSize: message.info ? 12 : 15
                            color: "#222733"
                            wrapMode: TextEdit.Wrap
                        }
                    }
                }
            }
            Row {
                visible: client.busy
                x: composer.x; y: composer.y-27; spacing: 7
                BusyIndicator { width: 16; height: 16; running: client.busy }
                Text { text: client.approvals.length ? "等待你确认" : "Codex 正在处理…"; font.pixelSize: 12; color: "#687280" }
            }
            Rectangle {
                id: composer
                anchors.horizontalCenter: parent.horizontalCenter
                width: main.bodyWidth
                height: editScroll.height + 66 + attachmentRow.height
                y: root.empty ? Math.max(alert.y + alert.height + welcome.height+30, (main.height-height)/2+48)
                              : main.height-height-25
                radius: 19
                color: "white"
                border.width: 1
                border.color: edit.activeFocus ? "#94ade3" : "#d7dfe9"
                Rectangle {
                    anchors.fill: parent; anchors.topMargin: 3; anchors.bottomMargin: -4; z: -1
                    radius: parent.radius; color: "#08152a55"
                }
                Row {
                    id: attachmentRow
                    x: 14; y: 9; height: root.attachment ? 33 : 0
                    visible: !!root.attachment
                    spacing: 6
                    Icon { name: "file"; anchors.verticalCenter: parent.verticalCenter }
                    Text {
                        text: root.attachment.split("/").pop()
                        width: Math.min(implicitWidth, composer.width-110); elide: Text.ElideMiddle
                        textFormat: Text.PlainText; font.pixelSize: 13; color: "#3553a2"
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    Tool { glyph: "close"; help: "移除图片"; enabled: !client.busy; onClicked: root.attachment = "" }
                }
                ScrollView {
                    id: editScroll
                    x: 17; y: 15+attachmentRow.height; width: parent.width-34
                    height: Math.max(root.height < 560 ? 42 : 57, Math.min(root.height*0.23, edit.contentHeight+6))
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    TextArea {
                        id: edit
                        focus: true
                        enabled: !client.busy
                        padding: 1; font.pixelSize: 15; color: "#252b39"
                        placeholderText: "给 Codex 一个任务，或询问项目中的代码…"
                        placeholderTextColor: "#888f9e"
                        wrapMode: TextEdit.Wrap; selectByMouse: true; background: Item {}
                        Keys.onPressed: event => {
                            if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                                    && !(event.modifiers & Qt.ShiftModifier) && !inputMethodComposing) {
                                event.accepted = true
                                root.submit()
                            }
                        }
                    }
                }
                Row {
                    x: 10; anchors.bottom: parent.bottom; anchors.bottomMargin: 10; spacing: 4
                    Tool { glyph: "plus"; help: "附加图片"; enabled: !client.busy; onClicked: imagePicker.open() }
                    Tool {
                        id: workspace
                        visible: root.empty; glyph: "folder"; text: root.folder.length > 13 ? root.folder.slice(0,11)+"…" : root.folder
                        help: "选择工作区 · " + bridge.project
                        selected: true
                        onClicked: { bridge.refreshProjects(); folders.open() }
                        Popup {
                            id: folders
                            width: Math.min(355, main.bodyWidth-55); y: -height-6; padding: 9
                            background: Rectangle { color: "white"; radius: 12; border.color: "#dce1ec" }
                            contentItem: Column {
                                spacing: 3
                                Tool { glyph: "folder"; text: "选择工作文件夹…"; alignLeft: true; width: parent.width
                                       onClicked: { folders.close(); root.chooseProject() } }
                                ListView {
                                    width: parent.width; height: Math.min(count*32,root.height*0.19)
                                    model: bridge.projects; clip: true
                                    ScrollBar.vertical: ScrollBar {}
                                    delegate: Tool {
                                        required property string modelData
                                        width: ListView.view.width; alignLeft: true
                                        text: modelData.length > 36 ? "…"+modelData.slice(-35) : modelData
                                        clip: true; help: modelData; selected: bridge.project === modelData
                                        onClicked: { if (bridge.setProject(modelData)) client.newChat(); folders.close() }
                                    }
                                }
                                Tool { glyph: "cloud"; text: "Codex Cloud  ↗"; width: parent.width; alignLeft: true
                                       help: "在浏览器中选择云环境，云端历史单独管理"
                                       onClicked: { folders.close(); bridge.openCloud() } }
                            }
                        }
                    }
                    Tool {
                        id: modelTool
                        text: client.modelLabel.length > (root.compact ? 14 : 26) ? client.modelLabel.slice(0,root.compact ? 12 : 24)+"…" : client.modelLabel
                        help: client.modelLabel + (client.service ? "\n"+client.service.url : "")
                        iconSize: 14; glyph: "down"
                        enabled: !client.busy
                        ink: "#596274"
                        onClicked: modelPicker.open()
                        Popup {
                            id: modelPicker
                            width: 288; height: Math.min(265, root.height/2, client.choices.length*35+54)
                            x: Math.min(0, composer.width-modelTool.x-width-15)
                            y: -height - 6; padding: 8
                            background: Rectangle { border.color: "#dcdfe5"; radius: 12; color: "white" }
                            contentItem: ListView {
                                clip: true; model: client.choices
                                footer: Tool { width: ListView.view.width; text: "添加或管理模型服务"; glyph: "plus"; alignLeft: true
                                               onClicked: { modelPicker.close(); settings.show("providers") } }
                                ScrollBar.vertical: ScrollBar {}
                                delegate: Tool {
                                    required property var modelData
                                    width: ListView.view.width; height: 35
                                    text: modelData.name+" · "+modelData.model; alignLeft: true; clip: true
                                    help: client.thread && client.provider !== modelData.id ? "切换服务将新建对话，保留原会话" : text
                                    selected: client.provider === modelData.id && client.selectedModel === modelData.model
                                    onClicked: { client.selectModel(modelData.id,modelData.model); modelPicker.close() }
                                }
                            }
                        }
                    }
                }
                AbstractButton {
                    id: sendButton
                    width: 34; height: 34; anchors.right: parent.right; anchors.rightMargin: 11
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 10
                    enabled: client.busy ? !!client.turn : client.online && edit.text.trim().length > 0
                    Accessible.name: client.busy ? "停止任务" : "发送消息"
                    onClicked: client.busy ? client.interrupt() : root.submit()
                    background: Rectangle { radius: 17; color: sendButton.enabled ? "#254dc2" : "#e6e9ef" }
                    contentItem: Item {
                        Icon { anchors.centerIn: parent; name: "up"; weight: 2.3; width: 20
                               visible: !client.busy; ink: sendButton.enabled ? "white" : "#8d96a8" }
                        Rectangle { visible: client.busy; anchors.centerIn: parent; width: 12; height: 12; radius: 2; color: "white" }
                    }
                }
            }
            Row {
                id: suggestions
                visible: root.empty && !edit.text && !root.attachment && y+height < main.height-6
                anchors.horizontalCenter: parent.horizontalCenter; y: composer.y+composer.height+16; spacing: 10
                width: composer.width
                readonly property bool dense: width < 600 || root.height < 560
                Repeater {
                    model: [
                        {glyph:"layers", label:"了解项目", hint:"梳理目录和核心模块", tint:"#3b63d2", prompt:"帮我梳理这个项目的目录结构、核心模块和运行方式。"},
                        {glyph:"branch", label:"审查改动", hint:"检查未提交的代码", tint:"#8855bd", prompt:"审查当前未提交的改动，按优先级列出问题和验证建议。"},
                        {glyph:"terminal", label:"运行测试", hint:"查找并运行相关测试", tint:"#14816c", prompt:"找出这个项目的测试入口，运行相关测试并总结结果。"}
                    ]
                    delegate: AbstractButton {
                        id: suggestion
                        required property var modelData
                        width: (suggestions.width - 20)/3; height: suggestions.dense ? 40 : 64
                        hoverEnabled: true; Accessible.name: modelData.label
                        background: Rectangle {
                            color: suggestion.hovered ? "#f0f4fd" : "#f8f9fc"; radius: 11
                            border.color: suggestion.visualFocus ? "#4879e2" : "#e9edf5"
                        }
                        contentItem: Item {
                            Icon { width: 19; x: 15; y: suggestions.dense ? 10 : 12
                                   name: suggestion.modelData.glyph; ink: suggestion.modelData.tint }
                            Column {
                                x: 43; anchors.verticalCenter: parent.verticalCenter; spacing: 4
                                Text { text: suggestion.modelData.label; font.pixelSize: 13; font.weight: Font.Medium; color: "#303d56" }
                                Text { visible: !suggestions.dense; text: suggestion.modelData.hint; font.pixelSize: 12; color: "#6c7890" }
                            }
                        }
                        onClicked: { edit.text = modelData.prompt; edit.cursorPosition = edit.text.length; edit.forceActiveFocus() }
                    }
                }
            }
        }
        Preferences {
            id: settings
            session: client
            anchors.fill: parent
            onDismissed: edit.forceActiveFocus()
        }
        Rectangle { anchors.fill: parent; z: 4; color: "transparent"; border.color: "#270f162d"; radius: parent.radius }
    }

    Popup {
        id: modal
        readonly property var current: client.approvals.length ? client.approvals[0] : null
        readonly property var question: current && current.question ? current.question : null
        onCurrentChanged: { if (answerInput) answerInput.clear() }
        anchors.centerIn: parent
        modal: true; focus: true; padding: 22; width: Math.min(456, root.width-48)
        closePolicy: Popup.NoAutoClose
        background: Rectangle { color: "#ffffff"; radius: 16; border.color: "#d7dce7" }
        Overlay.modal: Rectangle { color: "#3517223a" }
        contentItem: Column {
            spacing: 15
            Text {
                width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText
                font.pixelSize: 18; font.weight: Font.DemiBold; color: "#242935"
                text: modal.question ? modal.question.header || "需要你的补充"
                    : modal.current ? "允许本次" + modal.current.kind + "？" : ""
            }
            ScrollView {
                visible: !!modal.current
                width: parent.width; height: Math.min(root.height*(modal.question ? 0.2 : 0.45), approvalText.contentHeight+18)
                TextArea {
                    id: approvalText
                    readOnly: true; selectByMouse: true; wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText; color: "#303640"; font.pixelSize: 13
                    text: modal.current ? modal.current.detail : ""
                    background: Rectangle { color: "#f2f4f8"; radius: 8 }
                }
            }
            ListView {
                visible: count > 0
                width: parent.width; height: Math.min(root.height*0.21, count*33)
                model: modal.question ? (modal.question.options || []) : []
                clip: true
                ScrollBar.vertical: ScrollBar {}
                delegate: Tool {
                    required property var modelData
                    width: ListView.view.width; height: 33
                    text: modelData.label; help: modelData.description || ""
                    alignLeft: true; clip: true; selected: answerInput.text === text
                    onClicked: answerInput.text = text
                }
            }
            TextField {
                id: answerInput
                visible: !!modal.question
                width: parent.width; height: 36
                placeholderText: "输入你的回答"
                selectByMouse: true
            }
            Row {
                anchors.right: parent.right; spacing: 8
                Tool { text: modal.question ? "跳过" : "拒绝"; onClicked: client.answer(false) }
                Tool {
                    accent: true; text: modal.question ? "确认回答" : "仅允许这一次"
                    enabled: !modal.question || !!answerInput.text.trim()
                    onClicked: client.answer(true, answerInput.text)
                }
            }
        }
    }
    Repeater {
        model: [Qt.LeftEdge, Qt.TopEdge, Qt.RightEdge, Qt.BottomEdge,
                Qt.LeftEdge|Qt.TopEdge, Qt.LeftEdge|Qt.BottomEdge, Qt.RightEdge|Qt.TopEdge, Qt.RightEdge|Qt.BottomEdge]
        delegate: MouseArea {
            required property int modelData
            readonly property bool horizontal: (modelData & (Qt.LeftEdge | Qt.RightEdge)) !== 0
            readonly property bool vertical: (modelData & (Qt.TopEdge | Qt.BottomEdge)) !== 0
            visible: !root.wide
            x: modelData & Qt.RightEdge ? root.width-width : 0
            y: modelData & Qt.BottomEdge ? root.height-height : 0
            width: horizontal ? (vertical ? 9 : 4) : root.width
            height: vertical ? (horizontal ? 9 : 4) : root.height
            cursorShape: !horizontal ? Qt.SizeVerCursor : !vertical ? Qt.SizeHorCursor
                         : (modelData === (Qt.TopEdge|Qt.LeftEdge) || modelData === (Qt.BottomEdge|Qt.RightEdge))
                           ? Qt.SizeFDiagCursor : Qt.SizeBDiagCursor
            onPressed: mouse => { if (inputRouter.isPrimaryButton(mouse.button)) root.startSystemResize(modelData) }
        }
    }
}
