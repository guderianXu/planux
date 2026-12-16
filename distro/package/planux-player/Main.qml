import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Files
import Planux.Video 1.0

ApplicationWindow {
    id: root
    property bool systemMenuReady: false
    // Player emits a shared change signal even for playback position updates.
    // Only invalidate the exported menu when one of its states changes.
    readonly property bool menuReady: video.ready
    readonly property bool menuPaused: video.paused
    readonly property bool menuMuted: video.muted
    readonly property var systemMenus: [
        {label:"视频播放器", items:[
            {label:"播放设置…", enabled:!settings.visible, run:()=>settings.open()}
        ]},
        {label:"文件", items:[
            {label:"打开视频…", run:()=>root.browse(false)},
            {label:"添加视频…", run:()=>root.browse(true)}
        ]},
        {label:"播放", items:[
            {label:menuPaused ? "播放" : "暂停", enabled:menuReady, run:()=>video.toggle()},
            {label:"快退 5 秒", enabled:menuReady, run:()=>root.skip(-5)},
            {label:"快进 5 秒", enabled:menuReady, run:()=>root.skip(5)},
            {label:"提高音量", run:()=>root.adjustVolume(5)},
            {label:"降低音量", run:()=>root.adjustVolume(-5)},
            {label:"静音", checked:menuMuted, run:()=>{ video.muted = !video.muted; root.revealControls() }}
        ]},
        {label:"显示", items:[
            {label:"播放列表", checked:root.queueOpen, enabled:!root.empty, run:()=>{ root.queueOpen = !root.queueOpen }},
            {label:root.full ? "退出全屏" : "进入全屏", run:()=>root.fullscreen()}
        ]},
        {label:"窗口", items:[
            {label:"最小化", run:()=>root.showMinimized()},
            {label:"关闭窗口", run:()=>root.close()}
        ]}
    ]
    visible: true
    width: 1060
    height: 660
    minimumWidth: 680
    minimumHeight: 420
    color: "#07070b"
    title: video.path ? basename(video.path) + " — 视频播放器" : "视频播放器"
    readonly property bool full: visibility === Window.FullScreen
    readonly property bool empty: video.files.length === 0
    readonly property bool wide: width >= 1000
    property bool wasMaximized: false
    property bool queueOpen: false
    property bool controls: true
    readonly property bool showBars: !empty && (controls || !video.ready || video.paused || video.loading
        || queueOpen || settings.visible || seekBar.pressed || sound.pressed || overBar.hovered || overTop.hovered)

    function basename(path) { return path.split("/").pop() }
    function clock(seconds) {
        const total = Math.max(0, Math.floor(seconds))
        const hours = Math.floor(total / 3600)
        const minutes = Math.floor(total / 60) % 60
        function pair(value) { return (value < 10 ? "0" : "") + value }
        return (hours ? hours + ":" : "") + pair(minutes) + ":" + pair(total % 60)
    }
    function revealControls() {
        controls = true
        hide.restart()
    }
    function fullscreen() {
        if (full) {
            if (wasMaximized) showMaximized()
            else showNormal()
        } else {
            wasMaximized = visibility === Window.Maximized
            showFullScreen()
        }
        revealControls()
    }
    function message(value) {
        note.text = value
        expire.restart()
    }
    function browse(append) {
        picker.append = append
        picker.currentFolder = video.folder
        picker.open()
    }
    function skip(seconds) {
        video.seek(video.position + seconds)
        revealControls()
    }
    function adjustVolume(delta) {
        video.volume += delta
        revealControls()
    }

    onEmptyChanged: if (empty) queueOpen = false
    Timer { id: hide; interval: 2600; onTriggered: root.controls = false }
    Timer { id: expire; interval: 2800 }
    Timer { id: clickDelay; interval: 250; onTriggered: video.toggle() }
    Shortcut { sequence: "Ctrl+O"; onActivated: root.browse(false) }
    Shortcut { sequence: "Ctrl+L"; enabled: !root.empty; onActivated: root.queueOpen = !root.queueOpen }
    Shortcut { sequence: "Space"; enabled: !settings.visible; onActivated: { video.toggle(); root.revealControls() } }
    Shortcut { sequence: "Left"; enabled: !settings.visible; onActivated: root.skip(-5) }
    Shortcut { sequence: "Right"; enabled: !settings.visible; onActivated: root.skip(5) }
    Shortcut { sequence: "Up"; enabled: !settings.visible; onActivated: root.adjustVolume(5) }
    Shortcut { sequence: "Down"; enabled: !settings.visible; onActivated: root.adjustVolume(-5) }
    Shortcut { sequence: "M"; onActivated: { video.muted = !video.muted; root.revealControls() } }
    Shortcut { sequence: "."; onActivated: video.frameStep() }
    Shortcut { sequence: "F"; onActivated: root.fullscreen() }
    Shortcut { sequence: "Escape"; enabled: !settings.visible; onActivated: {
        if (root.queueOpen) root.queueOpen = false
        else if (root.full) root.fullscreen()
    } }
    Files.FileDialog {
        id: picker
        property bool append
        fileMode: Files.FileDialog.OpenFiles
        title: append ? "添加到播放列表" : "打开视频"
        nameFilters: ["视频文件 (*.mp4 *.mkv *.mov *.avi *.webm *.m4v *.mpeg *.mpg *.ts *.m2ts *.flv *.wmv *.ogv *.3gp)", "所有文件 (*)"]
        onAccepted: video.open(selectedFiles, append)
    }
    Files.FileDialog {
        id: subtitle
        title: "加载字幕"
        nameFilters: ["字幕文件 (*.srt *.ass *.ssa *.vtt *.sub)", "所有文件 (*)"]
        onAccepted: video.addSubtitle(selectedFile)
    }
    Connections {
        target: planuxFinder
        function onChanged() {
            if (planuxFinder.notice) {
                root.message(planuxFinder.notice)
                planuxFinder.dismiss()
            }
        }
    }

    Item {
        id: stage
        anchors { left: parent.left; top: parent.top; bottom: parent.bottom; right: parent.right }
        anchors.rightMargin: root.queueOpen && root.wide ? queue.width : 0
        VideoSurface {
            id: video
            anchors.fill: parent
            onNotice: function(text) { root.message(text) }
            onQueueChanged: { expire.stop(); clickDelay.stop(); root.revealControls() }
            onChanged: if (paused || loading) root.revealControls()
        }
        MouseArea {
            anchors.fill: parent
            enabled: !root.empty
            hoverEnabled: true
            cursorShape: root.showBars ? Qt.ArrowCursor : Qt.BlankCursor
            onPositionChanged: root.revealControls()
            onClicked: clickDelay.start()
            onDoubleClicked: { clickDelay.stop(); root.fullscreen() }
            onWheel: function(event) { root.adjustVolume(event.angleDelta.y > 0 ? 5 : -5) }
        }
        Rectangle {
            anchors.fill: parent
            visible: root.empty || video.error !== "" || video.ended
            gradient: Gradient {
                GradientStop { position: 0; color: "#222234" }
                GradientStop { position: 1; color: "#101016" }
            }
            Column {
                anchors.centerIn: parent
                spacing: 14
                Image {
                    visible: root.empty
                    anchors.horizontalCenter: parent.horizontalCenter
                    source: "qrc:/planux-player.svg"
                    sourceSize: Qt.size(92,92)
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    font.pixelSize: 26
                    font.weight: Font.DemiBold
                    color: "#f5f5fa"
                    text: video.error ? "播放失败" : video.ended ? "播放结束" : "视频播放器"
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: "#b1b0c4"
                    font.pixelSize: 15
                    textFormat: Text.PlainText
                    text: video.error || (video.ended ? root.basename(video.path) : "拖放视频到这里，或选择一个或多个文件")
                    width: stage.width - 80
                    horizontalAlignment: Text.AlignHCenter
                    elide: Text.ElideMiddle
                }
                Item { width: 1; height: 4 }
                ActionButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: root.empty ? "打开视频" : video.ended ? "重新播放" : "重试"
                    accent: true
                    width: 144
                    height: 42
                    onClicked: root.empty ? root.browse(false) : video.toggle()
                }
                Text {
                    visible: root.empty
                    anchors.horizontalCenter: parent.horizontalCenter
                    color: "#a4a2b6"
                    text: "Ctrl + O"
                    font.pixelSize: 13
                }
            }
        }
        BusyIndicator { anchors.centerIn: parent; running: video.loading }
        Rectangle {
            anchors { top: parent.top; left: parent.left; right: parent.right }
            height: 88
            visible: root.showBars
            gradient: Gradient {
                GradientStop { position: 0; color: "#e5101018" }
                GradientStop { position: 1; color: "#00101018" }
            }
            HoverHandler { id: overTop }
            RowLayout {
                anchors { left: parent.left; right: parent.right; top: parent.top; margins: 15 }
                spacing: 8
                ActionButton { text: "打开"; hint: "打开视频 (Ctrl+O)"; onClicked: root.browse(false) }
                Text {
                    Layout.fillWidth: true
                    text: root.basename(video.path)
                    color: "#fcfbff"
                    textFormat: Text.PlainText
                    elide: Text.ElideMiddle
                    font.pixelSize: 15
                    font.weight: Font.Medium
                }
                Text { visible: stage.width > 810; text: video.info; color: "#dddceb"; font.pixelSize: 12 }
                ActionButton {
                    text: planuxFinder.pending ? "定位中…" : "在访达中显示"
                    enabled: !planuxFinder.pending
                    onClicked: planuxFinder.reveal(video.path)
                }
                ActionButton {
                    glyph: "list"; hint: "播放列表 (Ctrl+L)"
                    selected: root.queueOpen
                    onClicked: root.queueOpen = !root.queueOpen
                }
            }
        }
        Rectangle {
            id: bottom
            anchors { bottom: parent.bottom; left: parent.left; right: parent.right }
            height: 132
            visible: root.showBars
            gradient: Gradient {
                GradientStop { position: 0; color: "#00090911" }
                GradientStop { position: 0.5; color: "#cb090911" }
                GradientStop { position: 1; color: "#fa090911" }
            }
            HoverHandler { id: overBar }
            Timeline {
                id: seekBar
                objectName: "timeline"
                anchors { left: parent.left; right: parent.right; top: parent.top; leftMargin: 19; rightMargin: 19; topMargin: 29 }
                enabled: video.ready && video.duration > 0
                to: video.duration > 0 ? video.duration : 1
                live: false
                value: video.position
                Accessible.name: "播放进度"
                onPressedChanged: if (!pressed && enabled) video.seek(position * to)
                HoverHandler { id: preview }
                ToolTip.visible: enabled && (pressed || hovered)
                ToolTip.text: root.clock(to * (pressed ? position : Math.min(1, Math.max(0, (preview.point.position.x - leftPadding) / availableWidth))))
            }
            RowLayout {
                anchors { left: parent.left; right: parent.right; bottom: parent.bottom; margins: 20 }
                spacing: 5
                ActionButton { glyph: "prev"; hint: "上一个"; enabled: video.files.length > 1; onClicked: video.step(-1) }
                ActionButton {
                    glyph: video.ready && !video.paused ? "pause" : "play"
                    hint: "播放或暂停 (Space)"
                    accent: true; implicitWidth: 44; implicitHeight: 44
                    onClicked: video.toggle()
                }
                ActionButton { glyph: "next"; hint: "下一个"; enabled: video.files.length > 1; onClicked: video.step(1) }
                Text {
                    Layout.leftMargin: 8
                    color: "white"
                    font.pixelSize: 14
                    text: root.clock(seekBar.pressed ? seekBar.position * seekBar.to : video.position)
                }
                Text { color: "#cdccda"; font.pixelSize: 14; text: "/  " + root.clock(video.duration) }
                Item { Layout.fillWidth: true }
                ActionButton {
                    glyph: video.muted || video.volume === 0 ? "muted" : "volume"
                    hint: "静音 (M)"
                    onClicked: video.muted = !video.muted
                }
                Timeline {
                    id: sound
                    Layout.preferredWidth: Math.max(65,Math.min(120,stage.width / 9))
                    to: 100; stepSize: 1; value: video.muted ? 0 : video.volume
                    Accessible.name: "音量"
                    onMoved: video.volume = Math.round(value)
                    ToolTip.visible: hovered || pressed
                    ToolTip.text: Math.round(value) + "%"
                }
                ActionButton {
                    objectName: "optionsButton"
                    text: video.speed + "×   音轨与字幕"
                    hint: "播放速度、音轨与字幕"
                    onClicked: settings.open()
                }
                ActionButton {
                    glyph: root.full ? "restore" : "expand"; hint: "全屏 (F)"
                    onClicked: root.fullscreen()
                }
            }
        }
        Popup {
            id: settings
            objectName: "playbackOptions"
            width: 304
            height: Math.min(stage.height - 105, options.implicitHeight + 32)
            x: stage.width - width - 16
            y: stage.height - height - 80
            padding: 16
            focus: true
            modal: true
            background: Rectangle { radius: 16; color: "#f523232d"; border.color: "#38ffffff" }
            contentItem: Flickable {
                clip: true
                contentHeight: options.implicitHeight
                boundsBehavior: Flickable.StopAtBounds
                ScrollBar.vertical: ScrollBar {}
                Column {
                    id: options
                    width: parent.width
                    spacing: 5
                    component Caption: Text { color: "#bcb7d2"; font.pixelSize: 13; topPadding: 6; leftPadding: 8 }
                    Caption { text: "播放速度" }
                    Row {
                        Repeater {
                            model: [0.5, 0.75, 1, 1.25, 1.5, 2]
                            ActionButton {
                                required property real modelData
                                width: 45
                                text: modelData + "×"
                                selected: video.speed === modelData
                                onClicked: video.speed = modelData
                            }
                        }
                    }
                    component Track: ItemDelegate {
                        required property var modelData
                        property bool sub: false
                        width: options.width
                        height: 34
                        highlighted: (sub ? video.subtitleId : video.audioId) === modelData.id
                        background: Rectangle { radius: 7; color: parent.highlighted ? "#4a386e" : parent.hovered ? "#20ffffff" : "transparent" }
                        contentItem: Text {
                            textFormat: Text.PlainText
                            color: "white"; text: parent.modelData.title
                            verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
                        }
                        onClicked: { video.chooseTrack(sub, modelData.id); settings.close() }
                    }
                    Caption { text: "音轨" }
                    Repeater { model: [{id:0,title:"关闭音轨"}].concat(Array.from(video.audioTracks)); Track {} }
                    Caption { text: "字幕" }
                    Repeater { model: [{id:0,title:"关闭字幕"}].concat(Array.from(video.subtitles)); Track { sub: true } }
                    ActionButton {
                        text: "加载外挂字幕…"
                        enabled: video.ready
                        onClicked: { settings.close(); subtitle.currentFolder = video.folder; subtitle.open() }
                    }
                }
            }
        }
        Rectangle {
            anchors { horizontalCenter: parent.horizontalCenter; bottom: parent.bottom; bottomMargin: 136 }
            visible: expire.running
            width: note.width + 32
            height: 40
            color: "#df23212e"
            radius: 12
            Text {
                id: note
                width: Math.min(implicitWidth,stage.width-70)
                anchors.centerIn: parent
                elide: Text.ElideRight
                color: "white"
                font.pixelSize: 14
            }
        }
    }

    MouseArea {
        visible: root.queueOpen && !root.wide
        anchors.fill: parent
        onClicked: root.queueOpen = false
    }
    Rectangle {
        id: queue
        visible: root.queueOpen
        width: 286
        anchors { top: parent.top; right: parent.right; bottom: parent.bottom }
        color: "#1a1a23"
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 10
            RowLayout {
                Text {
                    Layout.leftMargin: 8
                    Layout.fillWidth: true
                    text: "播放列表   " + video.files.length
                    font.pixelSize: 16
                    font.weight: Font.DemiBold
                    color: "white"
                }
                ActionButton { glyph: "close"; hint: "收起列表"; onClicked: root.queueOpen = false }
            }
            ListView {
                Layout.fillHeight: true
                Layout.fillWidth: true
                model: video.files
                currentIndex: video.index
                clip: true
                spacing: 3
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: row
                    required property int index
                    required property string modelData
                    width: ListView.view.width
                    height: 46
                    radius: 9
                    color: index === video.index ? "#433660" : hit.containsMouse ? "#2d2c37" : "transparent"
                    MouseArea {
                        id: hit
                        anchors.fill: parent
                        hoverEnabled: true
                        onClicked: video.playAt(row.index)
                        ToolTip.visible: containsMouse
                        ToolTip.delay: 800
                        ToolTip.text: row.modelData
                    }
                    Text {
                        anchors { left: parent.left; right: remove.left; leftMargin: 12; verticalCenter: parent.verticalCenter }
                        font.pixelSize: 14
                        color: row.index === video.index ? "#e3d8ff" : "#e0dfe8"
                        elide: Text.ElideMiddle
                        textFormat: Text.PlainText
                        text: (row.index + 1) + "   " + root.basename(row.modelData)
                    }
                    ActionButton {
                        id: remove
                        anchors { right: parent.right; verticalCenter: parent.verticalCenter }
                        glyph: "close"; hint: "从列表移除"
                        onClicked: video.removeAt(row.index)
                    }
                }
            }
            RowLayout {
                ActionButton {
                    text: ["顺序播放","单个循环","列表循环"][video.repeatMode]
                    hint: "切换播放模式"
                    onClicked: video.repeatMode = (video.repeatMode + 1) % 3
                }
                Item { Layout.fillWidth: true }
                ActionButton { text: "添加视频"; accent: true; onClicked: root.browse(true) }
            }
        }
    }
    DropArea {
        anchors.fill: parent
        onDropped: function(drop) {
            if (drop.hasUrls) {
                video.open(drop.urls, root.queueOpen && drop.x >= queue.x)
                drop.acceptProposedAction()
            }
        }
        Rectangle {
            anchors.fill: parent
            visible: parent.containsDrag
            color: "#60443871"
            border.color: "#bda6ff"
            border.width: 3
        }
    }
}
