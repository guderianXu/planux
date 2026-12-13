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
    Appearance { id: look }
    font.family: look.family
    palette.window: look.bg
    palette.windowText: look.fg
    palette.base: look.bg
    palette.alternateBase: look.sidebar
    palette.text: look.fg
    palette.placeholderText: look.muted
    palette.button: look.field
    palette.buttonText: look.fg
    palette.highlight: look.accent
    palette.highlightedText: look.accentText
    palette.link: look.accent
    palette.dark: look.line
    palette.mid: look.line
    palette.light: look.hover
    palette.toolTipBase: look.fg
    palette.toolTipText: look.bg
    font.pixelSize: 14
    property bool showSidebar: width >= 760
    property var attachments: []
    readonly property int slotsLeft: 8 - attachments.length
    function addPictures(result) {
        if (result.error) { client.error = result.error; return true }
        if (!result.images || !result.images.length) return false
        client.error = ""
        attachments = attachments.concat(Array.from(result.images))
        edit.forceActiveFocus()
        Qt.callLater(() => attachmentRow.positionViewAtEnd())
        return true
    }
    function addFiles(urls) {
        addPictures(photos.files(urls, slotsLeft, photos.remaining(attachments)))
    }
    function savePhoto(id, url) {
        saveImage.imageId = id
        saveImage.jpeg = url.startsWith("data:image/jpeg")
        saveImage.open()
    }
    function toggleSidebar() {
        if (photoViewer.opened && !sidebarVisible) {
            photoViewer.close()
            showSidebar = true
        } else showSidebar = !showSidebar
    }
    Component.onCompleted: { bridge.watchComposer(edit); edit.forceActiveFocus() }
    Connections {
        target: bridge
        function onProjectChanged() { photoViewer.close() }
        function onComposerReturn(newline) {
            if (!edit.activeFocus || !edit.enabled) return
            if (!newline) { if (!suggestionMenu.pick()) root.submit(); return }
            const start = edit.selectionStart
            edit.remove(start, edit.selectionEnd)
            edit.insert(start, "\n")
            edit.cursorPosition = start + 1
        }
    }
    readonly property bool wide: visibility === Window.FullScreen || visibility === Window.Maximized
    readonly property bool empty: !client.thread && !client.busy && client.messages.count === 0
    readonly property string folder: bridge.project.split("/").pop() || "/"
    readonly property bool compact: width < 900 || photoViewer.opened
    readonly property bool sidebarVisible: showSidebar && (!photoViewer.opened || (width >= 1160 && !photoViewer.expanded))
    readonly property int sidebarWidth: !sidebarVisible ? 0 : compact ? 194 : 232

    function newChat() {
        if (client.busy) return
        photoViewer.close()
        client.newChat()
        attachments = []
        edit.clear()
        edit.forceActiveFocus()
    }
    function chooseProject() {
        if (!client.busy && !chooser.visible) {
            chooser.currentFolder = bridge.fileUrl(bridge.project)
            chooser.open()
        }
    }
    function submit() {
        if (!client.busy && !client.approvals.length) { feed.follow = true; client.send(edit.text, attachments) }
    }
    function toggleMax() { if (wide) showNormal(); else showMaximized() }
    Shortcut { sequence: "Ctrl+N"; enabled: !modal.opened && !settings.visible; onActivated: root.newChat() }
    Shortcut { sequence: "Ctrl+O"; enabled: !modal.opened && !settings.visible; onActivated: root.chooseProject() }
    Shortcut { sequence: "Ctrl+,"; enabled: !modal.opened; onActivated: settings.show() }
    Shortcut { sequence: "Ctrl+B"; enabled: !settings.visible && !modal.opened; onActivated: root.toggleSidebar() }
    Shortcut { sequence: "Ctrl+K"; enabled: !settings.visible && !modal.opened; onActivated: { photoViewer.close(); root.showSidebar = true; search.forceActiveFocus() } }
    Shortcut { sequence: "Ctrl+."; enabled: !!client.turn; onActivated: client.interrupt() }
    Shortcut { sequence: "F11"; onActivated: root.visibility === Window.FullScreen ? root.showNormal() : root.showFullScreen() }
    Shortcut { sequence: "Ctrl+W"; onActivated: root.close() }

    Client {
        id: client
        onThreadChanged: photoViewer.close()
        onSubmitted: { edit.clear(); root.attachments = [] }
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
        fileMode: FileDialog.OpenFiles
        nameFilters: ["图片 (*.png *.jpg *.jpeg *.webp *.PNG *.JPG *.JPEG *.WEBP)"]
        onAccepted: root.addFiles(selectedFiles)
    }
    FileDialog {
        id: saveImage
        property string imageId
        property bool jpeg
        title: "保存图片"
        fileMode: FileDialog.SaveFile
        defaultSuffix: jpeg ? "jpg" : "png"
        nameFilters: jpeg ? ["JPEG 图片 (*.jpg *.jpeg)"] : ["PNG 图片 (*.png)"]
        onAccepted: client.error = photos.save(imageId, selectedFile)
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
        color: look.bg
        radius: root.wide ? 0 : 13
        Rectangle {
            anchors.left: parent.left
            width: root.sidebarWidth
            height: parent.height
            radius: surface.radius
            visible: root.sidebarVisible && !settings.visible
            color: look.sidebar
            Rectangle { anchors.right: parent.right; width: 14; height: parent.height; color: parent.color }
            Rectangle { anchors.right: parent.right; width: 1; height: parent.height; color: look.line }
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
            x: root.sidebarVisible ? root.sidebarWidth - width - 12 : 83
            visible: !settings.visible && !photoViewer.expanded
            y: 9; glyph: "side"; iconSize: 19
            help: "切换侧栏  Ctrl+B"
            onClicked: root.toggleSidebar()
        }
        Item {
            id: sidebar
            y: 57; height: parent.height-y; width: root.sidebarWidth
            visible: root.sidebarVisible && !settings.visible
            Tool {
                id: create
                x: 12; width: parent.width-24; height: 36
                glyph: "edit"; text: "新对话"; alignLeft: true
                selected: root.empty; enabled: !client.busy
                onClicked: root.newChat()
                Text { font.family: look.family; anchors.right: parent.right; anchors.rightMargin: 12; anchors.verticalCenter: parent.verticalCenter
                       text: "Ctrl N"; color: look.muted; font.pixelSize: look.captionSize }
            }
            Rectangle {
                x: 12; y: 45; width: parent.width-24; height: 34; radius: 8
                color: search.activeFocus ? look.bg : look.hover
                border.color: search.activeFocus ? look.accent : "transparent"
            }
            Icon { x: 23; y: 54; name: "search"; ink: look.muted; width: 16 }
            TextField {
                id: search
                x: 47; y: 45; height: 34; width: parent.width-x-42
                placeholderText: "搜索项目和对话"
                placeholderTextColor: look.muted; color: look.fg
                font.pixelSize: look.uiSize; selectByMouse: true; leftPadding: 0
                background: Item {}
            }
            Tool { x: parent.width-45; y: 46; visible: !!search.text; iconSize: 14; glyph: "close"; help: "清空搜索"
                   onClicked: { search.clear(); search.forceActiveFocus() } }
            ProjectHistory {
                x: 12; y: 89; width: parent.width-24; height: parent.height-y-68
                session: client; query: search.text
                onOpenChat: tid => { feed.follow = true; edit.clear(); root.attachments = []; client.resume(tid) }
                onNewInProject: directory => {
                    if (bridge.setProject(directory)) root.newChat()
                    else client.error = "项目目录已不可用"
                }
                onChooseFolder: root.chooseProject()
            }
            Rectangle { x: 15; y: parent.height-62; width: parent.width-30; height: 1; color: look.line }
            UsageMeter {
                id: quotaButton
                quota: client.quota
                anchors.right: parent.right; anchors.rightMargin: 10
                anchors.bottom: parent.bottom; anchors.bottomMargin: 12
            }
            AbstractButton {
                id: profile
                anchors.bottom: parent.bottom; anchors.bottomMargin: 9
                x: 11; height: 45; width: quotaButton.x-x-2
                hoverEnabled: true
                onClicked: settings.show("account")
                background: Rectangle { radius: 9; color: profile.hovered ? look.hover : "transparent" }
                contentItem: Row {
                    leftPadding: 9; spacing: 10
                    Rectangle {
                        width: 30; height: 30; radius: 15; color: look.hover
                        anchors.verticalCenter: parent.verticalCenter
                        Icon { anchors.centerIn: parent; name: "person"; ink: look.muted }
                    }
                    Column {
                        anchors.verticalCenter: parent.verticalCenter; spacing: 2
                        Text { font.family: look.family; text: client.account || "Codex"; textFormat: Text.PlainText; width: profile.width-57
                               elide: Text.ElideRight; color: look.fg; font.pixelSize: look.uiSize; font.weight: Font.Medium }
                        Text { font.family: look.family; width: profile.width-53; elide: Text.ElideRight; text: client.online ? "CLI 已连接" : client.connecting ? "连接中…" : "未连接"
                               color: look.muted; font.pixelSize: look.captionSize }
                    }
                }
            }
        }

        Item {
            id: main
            visible: !settings.visible
            enabled: !photoViewer.expanded
            x: root.sidebarWidth; width: parent.width-x-(photoViewer.expanded ? 0 : photoViewer.width); height: parent.height
            clip: photoViewer.opened
            readonly property real bodyWidth: Math.min(width - (root.compact ? 40 : 80), 740)
            Tool {
                id: projectButton
                x: root.sidebarVisible ? 16 : 125; y: 9
                width: Math.min(natural.width+56, main.width-x-actions.width-38)
                help: bridge.project + "   Ctrl+O"; enabled: !client.busy
                onClicked: root.chooseProject()
                contentItem: Item {
                    Icon { x: 6; name: "folder"; anchors.verticalCenter: parent.verticalCenter }
                    Text { font.family: look.family; id: natural; visible: false; text: root.folder; font.pixelSize: 15; font.weight: Font.Medium }
                    Text { font.family: look.family; x: 32; width: parent.width-50; elide: Text.ElideMiddle; text: root.folder
                           textFormat: Text.PlainText; anchors.verticalCenter: parent.verticalCenter
                           font.pixelSize: 15; font.weight: Font.Medium; color: look.fg }
                    Icon { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                           name: "down"; width: 15; ink: look.muted }
                }
            }
            Row {
                id: actions
                anchors.right: parent.right; anchors.rightMargin: 15; y: 9; spacing: 5
                Tool { visible: !root.sidebarVisible; glyph: "edit"; help: "新对话"; enabled: !client.busy; onClicked: root.newChat() }
                Tool { visible: !root.sidebarVisible; glyph: "person"; help: "账户"; onClicked: settings.show("account") }
                Tool { glyph: "settings"; text: root.compact ? "" : "设置"; help: "设置  Ctrl+,"; onClicked: settings.show()
                    Rectangle { visible: web.ready; x: 20; y: 5; width: 7; height: 7; radius: 4; color: "#1aa06b" }
                }
                Tool {
                    glyph: "monitor"; text: photoViewer.opened ? "" : "桌面控制"; outline: true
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
                color: look.blend(look.warning,0.10); radius: 9
                Text {
                    font.family: look.family
                    id: errorText
                    x: 13; y: 9; width: parent.width - (retry.visible ? 118 : 56)
                    text: client.error; textFormat: Text.PlainText; font.pixelSize: 12
                    color: look.warning; maximumLineCount: 3; wrapMode: Text.Wrap; elide: Text.ElideRight
                }
                Tool { id: retry; visible: !client.online && !client.connecting; text: "重连"
                       anchors.right: dismiss.left; onClicked: client.start(client.desktop) }
                Tool { id: dismiss; anchors.right: parent.right; glyph: "close"; onClicked: client.error = "" }
            }
            Column {
                id: welcome
                visible: root.empty && y > alert.y + alert.height
                anchors.horizontalCenter: parent.horizontalCenter
                y: composer.y - height - (root.height < 560 ? 14 : 26)
                spacing: root.height < 560 ? 6 : 14
                Image {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: root.height < 560 ? 40 : 60; height: width
                    source: "planux-codex.svg"; sourceSize.width: 128; sourceSize.height: 128
                }
                Text {
                    font.family: look.family
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "今天想做什么？"; font.pixelSize: root.compact ? 24 : 28
                    font.weight: Font.DemiBold; color: look.fg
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
                    required property string photoIds
                    required property string durationLabel
                    required property string timeDetails
                    required property string completedLabel
                    readonly property var imageUrls: photoIds && !imageLink ? photoIds.split(",").map(id => photos.lookup(id)) : []
                    property bool mine: kind === "user"
                    readonly property bool generated: kind === "generated"
                    readonly property bool imageLink: kind === "imageLink"
                    required property int index
                    required property var steps
                    required property bool unfolded
                    readonly property bool activity: kind === "activity"
                    width: feed.width-10
                    readonly property real messageHeight: activity ? activityBox.height : generated ? illustration.height : imageLink ? link.height : bubble.height
                    height: timing.height + messageHeight + completion.height
                    Column {
                        id: timing
                        height: visible ? implicitHeight + 6 : 0
                        visible: !!message.durationLabel
                        Tool {
                            id: elapsed
                            property bool showDetails: false
                            height: 24
                            ink: look.muted
                            text: message.durationLabel
                            glyph: !message.timeDetails ? "" : showDetails ? "down" : "right"
                            iconSize: 14
                            onClicked: if (message.timeDetails) showDetails = !showDetails
                        }
                        Text {
                            font.family: look.family
                            x: 10; visible: elapsed.showDetails; text: message.timeDetails
                            font.pixelSize: 12; color: look.muted; lineHeight: 1.35
                        }
                    }
                    Text {
                        font.family: look.family
                        id: completion
                        y: timing.height + message.messageHeight
                        visible: !!message.completedLabel
                        height: visible ? 25 : 0
                        verticalAlignment: Text.AlignBottom
                        text: message.completedLabel; font.pixelSize: look.captionSize; color: look.muted
                    }
                    AbstractButton {
                        id: link
                        visible: message.imageLink
                        width: Math.min(parent.width, linkLabel.implicitWidth+28); height: Math.max(26,look.chatSize*1.6)
                        y: timing.height; hoverEnabled: true
                        Accessible.name: message.body
                        background: Item {}
                        contentItem: Item {
                            Icon { y: (parent.height-height)/2; width: 16; ink: look.accent; name: "image" }
                            Text {
                                id: linkLabel
                                x: 22; width: parent.width-x; anchors.verticalCenter: parent.verticalCenter
                                text: message.body; textFormat: Text.PlainText; elide: Text.ElideMiddle
                                color: look.accent; font.family: look.family; font.pixelSize: look.chatSize
                                font.underline: link.hovered || link.visualFocus
                            }
                        }
                        HoverHandler { cursorShape: Qt.PointingHandCursor }
                        onClicked: photoViewer.show([photos.lookup(message.photoIds)],0,message.body,[message.photoIds])
                    }
                    Loader {
                        id: illustration
                        y: timing.height
                        active: message.generated
                        width: parent.width
                        sourceComponent: Column {
                            id: figure
                            spacing: 5
                            readonly property string url: message.imageUrls[0] || ""
                            readonly property bool ready: picture.status === Image.Ready
                            Rectangle {
                                width: parent.width
                                height: figure.ready ? Math.min(420, width * picture.implicitHeight / Math.max(1,picture.implicitWidth)) : 108
                                radius: 12; color: look.sidebar
                                Image {
                                    id: picture
                                    anchors.fill: parent
                                    source: figure.url
                                    sourceSize.width: 1440; sourceSize.height: 1050
                                    fillMode: Image.PreserveAspectFit; asynchronous: true; cache: false; autoTransform: true
                                }
                                Text {
                                    font.family: look.family
                                    anchors.centerIn: parent; visible: !figure.ready
                                    text: picture.status === Image.Loading ? "正在加载图片…" : "图片不可用"
                                    color: look.muted; font.pixelSize: look.uiSize
                                }
                                MouseArea {
                                    anchors.fill: parent; enabled: figure.ready
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: photoViewer.show([figure.url],0,message.body,[message.photoIds])
                                }
                            }
                            RowLayout {
                                width: parent.width
                                Text {
                                    font.family: look.family
                                    Layout.fillWidth: true; elide: Text.ElideRight; text: message.body
                                    textFormat: Text.PlainText; font.pixelSize: look.uiSize; color: look.muted
                                }
                                Tool {
                                    glyph: "side"; text: "预览"; enabled: figure.ready
                                    onClicked: photoViewer.show([figure.url],0,message.body,[message.photoIds])
                                }
                                Tool {
                                    glyph: "download"; text: "保存图片"; enabled: figure.ready
                                    onClicked: root.savePhoto(message.photoIds, figure.url)
                                }
                            }
                        }
                    }
                    Loader {
                        id: activityBox
                        y: timing.height; width: parent.width
                        active: message.activity
                        height: active && item ? item.implicitHeight : 0
                        sourceComponent: ActivityGroup {
                            summary: message.body; progress: message.progress
                            steps: message.steps; unfolded: message.unfolded
                            onInspecting: feed.follow = false
                            onToggle: {
                                feed.follow = false
                                client.messages.setProperty(message.index,"unfolded",!message.unfolded)
                            }
                        }
                    }
                    Rectangle {
                        id: bubble
                        y: timing.height
                        visible: !message.generated && !message.activity && !message.imageLink
                        width: message.mine ? Math.min(message.width*0.87, Math.max(userMeasure.advanceWidth+32, message.imageUrls.length*76+28)) : message.width
                        x: message.mine ? message.width-width : 0
                        height: sentPhotos.height + (message.body ? content.implicitHeight : 0) + (message.mine ? 20 : 0)
                        color: message.mine ? look.hover : "transparent"
                        radius: 16
                        TextMetrics {
                            id: userMeasure; font: content.font
                            text: message.mine ? (message.body.includes("\n") ? "M".repeat(150) : message.body) : ""
                        }
                        PhotoStrip {
                            id: sentPhotos
                            x: 14; y: 9; width: parent.width-28
                            model: message.mine ? message.imageUrls : []
                            onPreview: i => photoViewer.show(message.imageUrls,i,"",message.photoIds.split(","))
                        }
                        TextEdit {
                            font.family: look.family
                            id: content
                            function reflow() {
                                if (message.kind === "agent" || (message.mine && lineCount > 1))
                                    bridge.styleReply(textDocument,font.pixelSize)
                            }
                            Component.onCompleted: Qt.callLater(reflow)
                            onTextChanged: Qt.callLater(reflow)
                            onFontChanged: Qt.callLater(reflow)
                            x: message.mine ? 14 : 1
                            y: message.mine ? 10 + sentPhotos.height : 0
                            width: parent.width-2*x
                            readOnly: true; selectByMouse: true
                            // Treat embedded HTML and image references as plain text. A
                            // message must not automatically load local or remote images.
                            textFormat: message.kind === "agent" && !/[<!]/.test(message.body)
                                        ? TextEdit.MarkdownText : TextEdit.PlainText
                            text: message.body
                            font.pixelSize: message.kind === "notice" ? 12 : look.chatSize
                            color: look.fg
                            wrapMode: TextEdit.Wrap
                        }
                    }
                }
            }
            Row {
                visible: client.busy
                x: composer.x; y: composer.y-27; spacing: 7
                BusyIndicator { width: 16; height: 16; running: client.busy }
                Text {
                    font.family: look.family
                    id: liveTimer
                    property double now: Date.now()
                    Timer { interval: 1000; running: !!client.runningSince; triggeredOnStart: true; repeat: true; onTriggered: liveTimer.now = Date.now() }
                    text: (client.approvals.length ? "等待你确认" : "Codex 正在处理…")
                        + (client.runningSince ? "  ·  " + client.durationText(now - client.runningSince) : "")
                    font.pixelSize: 12; color: look.muted
                }
            }
            Rectangle {
                id: composer
                anchors.horizontalCenter: parent.horizontalCenter
                width: main.bodyWidth
                height: editScroll.height + 66 + attachmentRow.height
                y: root.empty ? Math.min(main.height-height-15, Math.max(alert.y + alert.height + welcome.height+30, (main.height-height)/2+48))
                              : main.height-height-25
                radius: 19
                color: look.bg
                border.width: 1
                border.color: edit.activeFocus ? look.accent : look.line
                Rectangle {
                    anchors.fill: parent; anchors.topMargin: 3; anchors.bottomMargin: -4; z: -1
                    radius: parent.radius; color: "#08152a55"
                }
                PhotoStrip {
                    id: attachmentRow
                    x: 14; y: 10; width: parent.width-28
                    model: root.attachments
                    editable: !client.busy
                    onRemovePhoto: index => {
                        root.attachments = root.attachments.filter((_,i) => i !== index)
                        edit.forceActiveFocus()
                    }
                    onPreview: index => photoViewer.show(root.attachments,index)
                }
                ScrollView {
                    id: editScroll
                    x: 17; y: 15+attachmentRow.height; width: parent.width-34
                    height: Math.max(root.height < 560 ? 42 : 57, Math.min(root.height*0.23, edit.contentHeight+6))
                    ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                    TextArea {
                        id: edit
                        EnterKey.type: Qt.EnterKeySend
                        focus: true
                        enabled: !client.busy
                        padding: 1; font.pixelSize: look.chatSize; color: look.fg
                        placeholderText: width < 465 ? "输入消息，$ 选技能，/ 看命令" : "给 Codex 一个任务，输入 $ 选择技能，/ 查看命令"
                        placeholderTextColor: look.muted
                        wrapMode: TextEdit.Wrap; selectByMouse: true; background: Item {}
                        Keys.onPressed: event => {
                            if (suggestionMenu.handle(event)) { event.accepted = true; return }
                            if (event.matches(StandardKey.Paste) && root.addPictures(
                                    photos.clipboard(root.slotsLeft, photos.remaining(root.attachments)))) {
                                event.accepted = true
                                return
                            }
                        }
                    }
                }
                Row {
                    x: 10; anchors.bottom: parent.bottom; anchors.bottomMargin: 10; spacing: 4
                    Tool { glyph: "plus"; help: "添加图片，也可粘贴或拖放图片"; enabled: !client.busy; onClicked: imagePicker.open() }
                    AccessPicker {
                        id: accessPicker
                        session: client
                        compact: composer.width < (root.empty ? 655 : 490)
                    }
                    Tool {
                        id: workspace
                        visible: root.empty; glyph: "folder"
                        text: composer.width < 690 ? "" : folderMetrics.elidedText
                        TextMetrics {
                            id: folderMetrics
                            text: root.folder; font.family: look.family; font.pixelSize: look.uiSize; font.weight: Font.Medium
                            elide: Text.ElideRight; elideWidth: 95
                        }
                        help: "选择工作文件夹 · " + bridge.project + "   Ctrl+O"
                        selected: true
                        onClicked: root.chooseProject()
                    }
                    Tool {
                        visible: workspace.visible
                        glyph: "down"; iconSize: 14; help: "最近工作区和 Codex Cloud"
                        onClicked: { bridge.refreshProjects(); folders.open() }
                        Popup {
                            id: folders
                            x: workspace.x - parent.x
                            width: Math.min(355, main.bodyWidth-55); y: -height-6; padding: 9
                            background: Rectangle { color: look.bg; radius: 12; border.color: look.line }
                            contentItem: Column {
                                spacing: 3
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
                        text: modelMetrics.elidedText
                        TextMetrics {
                            id: modelMetrics
                            text: client.modelLabel; font.family: look.family; font.pixelSize: look.uiSize; font.weight: Font.Medium
                            elide: Text.ElideRight
                            elideWidth: Math.max(24, Math.min(228, optionsRow.x-modelTool.x-64))
                        }
                        help: client.modelLabel + (client.service ? "\n"+client.service.url : "")
                        iconSize: 14; glyph: "down"
                        enabled: !client.busy
                        ink: look.muted
                        onClicked: modelPicker.open()
                        Popup {
                            id: modelPicker
                            width: 288; height: Math.min(265, root.height/2, client.choices.length*35+54)
                            x: Math.min(0, composer.width-modelTool.x-width-15)
                            y: -height - 6; padding: 8
                            background: Rectangle { border.color: look.line; radius: 12; color: look.bg }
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
                                    onClicked: { client.selectModel(modelData.id,modelData.model); modelPicker.close(); edit.forceActiveFocus() }
                                }
                            }
                        }
                    }
                }
                Row {
                    id: optionsRow
                    anchors.right: sendButton.left; anchors.rightMargin: 6
                    anchors.verticalCenter: sendButton.verticalCenter
                    spacing: 2
                    enabled: !client.busy
                    Tool {
                        id: effortTool
                        visible: client.choice.efforts.length > 0
                        glyph: "settings"; iconSize: 15
                        readonly property string level: client.choice.efforts.find(e => e.id === client.effort)?.label || "默认"
                        text: (composer.width < 540 ? "" : "思考 · ") + level
                        help: "思考强度 · " + level
                        onClicked: effortPicker.open()
                        Popup {
                            id: effortPicker
                            width: 176; x: Math.min(0, composer.width-optionsRow.x-width-10)
                            height: Math.min(286, composer.y + optionsRow.y - 16, client.choice.efforts.length*35+16)
                            y: -height-6; padding: 8
                            background: Rectangle { border.color: look.line; radius: 12; color: look.bg }
                            contentItem: ListView {
                                clip: true; model: client.choice.efforts
                                ScrollBar.vertical: ScrollBar {}
                                delegate: Tool {
                                    required property var modelData
                                    width: ListView.view.width; height: 35; alignLeft: true
                                    selected: client.effort === modelData.id
                                    text: modelData.label + (modelData.id === modelData.label ? "" : " · " + modelData.id)
                                    glyph: selected ? "check" : ""
                                    onClicked: {
                                        client.requestedEffort = modelData.id
                                        effortPicker.close()
                                        edit.forceActiveFocus()
                                    }
                                }
                            }
                        }
                    }
                    Tool {
                        visible: !!client.choice.fastTier
                        glyph: "bolt"; iconSize: 15; text: composer.width < 475 ? "" : "Fast"
                        selected: client.fast; outline: true
                        Accessible.checkable: true; Accessible.checked: client.fast
                        help: client.fast ? "关闭 Fast 模式" : "开启 Fast 模式，可能增加用量"
                        onClicked: { client.requestedFast = !client.fast; edit.forceActiveFocus() }
                    }
                }
                AbstractButton {
                    id: sendButton
                    width: 34; height: 34; anchors.right: parent.right; anchors.rightMargin: 11
                    anchors.bottom: parent.bottom; anchors.bottomMargin: 10
                    enabled: client.busy ? !!client.turn : client.online && (edit.text.trim().length > 0 || root.attachments.length > 0)
                    Accessible.name: client.busy ? "停止任务" : "发送消息"
                    ToolTip.visible: hovered && !client.busy
                    ToolTip.delay: 500
                    ToolTip.text: "Enter 发送 · Shift+Enter 换行"
                    onClicked: client.busy ? client.interrupt() : root.submit()
                    background: Rectangle { radius: 17; color: sendButton.enabled ? look.accent : look.hover }
                    contentItem: Item {
                        Icon { anchors.centerIn: parent; name: "up"; weight: 2.3; width: 20
                               visible: !client.busy; ink: sendButton.enabled ? look.accentText : look.muted }
                        Rectangle { visible: client.busy; anchors.centerIn: parent; width: 12; height: 12; radius: 2; color: look.accentText }
                    }
                }
            }
            ComposerMenu {
                id: suggestionMenu
                editor: edit; session: client
                x: composer.x; width: composer.width; space: composer.y-64
                y: composer.y-height-6; z: 3
                onCommand: name => {
                    if (name === "usage") {
                        if (!root.sidebarVisible) { photoViewer.close(); root.showSidebar = true }
                        Qt.callLater(() => quotaButton.clicked())
                    } else if (name === "mcp") { client.listServers(); servers.open() }
                    else if (name === "permissions") accessPicker.show()
                    else if (name === "model") modelPicker.open()
                    else if (name === "new") root.newChat()
                    else if (name === "compact") client.compactThread()
                    else if (name === "archive") client.error = client.sidebar.manage("chat",client.thread,"archive")
                }
            }
            Popup {
                id: servers
                x: composer.x; y: composer.y-height-6; padding: 14; focus: true
                width: Math.min(410,composer.width)
                background: Rectangle { radius: 14; color: look.bg; border.color: look.line }
                contentItem: Column {
                    spacing: 9
                    Hint { heading: true; text: "MCP 服务器" }
                    Hint { text: client.serverNote; visible: !!text }
                    ListView {
                        clip: true; model: client.serverList; width: parent.width
                        height: Math.min(235,composer.y-105,count*32)
                        ScrollBar.vertical: ScrollBar {}
                        delegate: Text {
                            required property var modelData
                            width: ListView.view.width; height: 32; elide: Text.ElideRight
                            textFormat: Text.PlainText; text: modelData.name + "    " + modelData.status + " · " + modelData.count + " 个工具"
                            font.family: look.family; font.pixelSize: look.uiSize; color: look.fg
                        }
                    }
                }
            }
            Row {
                id: suggestions
                visible: root.empty && !edit.text && !root.attachments.length && y+height < main.height-6
                anchors.horizontalCenter: parent.horizontalCenter; y: composer.y+composer.height+16; spacing: 10
                width: composer.width
                readonly property bool dense: width < 600 || root.height < 560
                Repeater {
                    model: [
                        {glyph:"layers", label:"了解项目", hint:"梳理目录和核心模块", tint:look.accent, prompt:"帮我梳理这个项目的目录结构、核心模块和运行方式。"},
                        {glyph:"branch", label:"审查改动", hint:"检查未提交的代码", tint:look.violet, prompt:"审查当前未提交的改动，按优先级列出问题和验证建议。"},
                        {glyph:"terminal", label:"运行测试", hint:"查找并运行相关测试", tint:look.success, prompt:"找出这个项目的测试入口，运行相关测试并总结结果。"}
                    ]
                    delegate: AbstractButton {
                        id: suggestion
                        required property var modelData
                        width: (suggestions.width - 20)/3; height: suggestions.dense ? 40 : 64
                        hoverEnabled: true; Accessible.name: modelData.label
                        background: Rectangle {
                            color: suggestion.hovered ? look.tint : look.field; radius: 11
                            border.color: suggestion.visualFocus ? look.accent : look.line
                        }
                        contentItem: Item {
                            Icon { width: 19; x: 15; y: suggestions.dense ? 10 : 12
                                   name: suggestion.modelData.glyph; ink: suggestion.modelData.tint }
                            Column {
                                x: 43; anchors.verticalCenter: parent.verticalCenter; spacing: 4
                                Text { font.family: look.family; text: suggestion.modelData.label; font.pixelSize: look.uiSize; font.weight: Font.Medium; color: look.fg }
                                Text { font.family: look.family; visible: !suggestions.dense; text: suggestion.modelData.hint; font.pixelSize: 12; color: look.muted }
                            }
                        }
                        onClicked: { edit.text = modelData.prompt; edit.cursorPosition = edit.text.length; edit.forceActiveFocus() }
                    }
                }
            }
        }
        PhotoViewer {
            id: photoViewer
            available: surface.width-root.sidebarWidth
            visible: opened && !settings.visible
            onSaveRequested: (photoId, url) => root.savePhoto(photoId,url)
            onDismissed: if (!settings.visible) edit.forceActiveFocus()
        }
        Shortcut {
            sequence: "Escape"
            enabled: photoViewer.visible && !suggestionMenu.visible && !modal.visible && !saveImage.visible && !imagePicker.visible && !chooser.visible
            onActivated: photoViewer.close()
        }
        DropArea {
            id: dropTarget
            anchors.fill: main; z: 2
            enabled: !settings.visible && !client.busy && !modal.visible && !photoViewer.expanded
            readonly property var types: ["image/png", "image/jpeg", "image/webp"]
            onEntered: drag => { drag.accepted = drag.hasUrls || types.some(t => drag.formats.includes(t)) }
            onDropped: drop => {
                const type = types.find(t => drop.formats.includes(t))
                if (drop.hasUrls && drop.urls.length && (!type || drop.urls[0].toString().startsWith("file:")))
                    root.addFiles(drop.urls)
                else if (type)
                    root.addPictures(photos.raw(drop.getDataAsArrayBuffer(type),root.slotsLeft,photos.remaining(root.attachments)))
                drop.accept(Qt.CopyAction)
            }
            Rectangle {
                anchors.fill: parent; anchors.margins: 16; radius: 16
                visible: dropTarget.containsDrag
                color: look.subtle; border.color: look.accent; border.width: 2
                Text { font.family: look.family; anchors.centerIn: parent; text: "松开以添加图片"; font.pixelSize: 20; color: look.accent }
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
        background: Rectangle { color: look.bg; radius: 16; border.color: look.line }
        Overlay.modal: Rectangle { color: "#3517223a" }
        contentItem: Column {
            spacing: 15
            Text {
                font.family: look.family
                width: parent.width; wrapMode: Text.Wrap; textFormat: Text.PlainText
                font.pixelSize: 18; font.weight: Font.DemiBold; color: look.fg
                text: modal.question ? modal.question.header || "需要你的补充"
                    : modal.current ? "允许本次" + modal.current.kind + "？" : ""
            }
            ScrollView {
                visible: !!modal.current
                width: parent.width; height: Math.min(root.height*(modal.question ? 0.2 : 0.45), approvalText.contentHeight+18)
                TextArea {
                    id: approvalText
                    readOnly: true; selectByMouse: true; wrapMode: TextEdit.Wrap
                    textFormat: TextEdit.PlainText; color: look.fg; font.pixelSize: look.uiSize
                    text: modal.current ? modal.current.detail : ""
                    background: Rectangle { color: look.sidebar; radius: 8 }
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
