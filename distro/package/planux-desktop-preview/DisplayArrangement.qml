import QtQuick
import MacosDesktop 1.0

Rectangle {
    id: panel
    objectName: "displayArrangement"
    required property var editor
    readonly property var heads: editor ? editor.outputs : []
    property int selected: 0
    readonly property var head: heads[selected] || heads[0] || null
    readonly property bool pending: !!editor && editor.seconds > 0
    readonly property bool editable: !!editor && !editor.mirror && !pending
    readonly property real desktopWidth: heads.reduce((w, h) => Math.max(w, h.x + h.width), 1)
    readonly property real desktopHeight: heads.reduce((v, h) => Math.max(v, h.y + h.height), 1)
    readonly property real factor: Math.max(0.001, Math.min((stage.width - 40) / desktopWidth, 138 / desktopHeight))
    implicitHeight: content.implicitHeight + 24
    radius: 12
    color: ThemeTokens.isDark ? "#303031" : "#f7f7f7"
    onHeadsChanged: if (selected >= heads.length) selected = 0
    function poll() {
        if (visible && editor && editor.enabled && !pending) editor.refresh()
    }
    onVisibleChanged: {
        if (!visible && pending) editor.reset()
        else poll()
    }
    Component.onCompleted: poll()
    Timer {
        interval: 1000
        running: panel.visible && !!panel.editor && panel.editor.enabled && !panel.pending
        repeat: true
        onTriggered: panel.poll()
    }

    Column {
        id: content
        x: 14
        y: 12
        width: parent.width - 28
        spacing: 10
        Item {
            width: parent.width
            height: 26
            Text {
                anchors.verticalCenter: parent.verticalCenter
                text: panel.editor && panel.editor.mirror ? "镜像显示" : "显示器排列"
                color: ThemeTokens.textStrong
                font.pixelSize: 13
                font.weight: Font.DemiBold
            }
            WifiSheetButton {
                anchors.right: parent.right
                visible: panel.heads.length > 1 && panel.editable
                text: "自动排列"
                onClicked: panel.editor.arrange()
            }
        }
        Rectangle {
            id: stage
            width: parent.width
            height: 174
            radius: 9
            clip: true
            color: ThemeTokens.isDark ? "#202124" : "#e7e9ee"
            Text {
                anchors.centerIn: parent
                visible: !panel.head
                text: "正在等待显示器信息…"
                color: ThemeTokens.mutedText
                font.pixelSize: 13
            }
            Repeater {
                model: panel.heads
                delegate: Rectangle {
                    id: screenTile
                    required property var modelData
                    required property int index
                    readonly property bool current: panel.selected === index
                    property real dx: 0
                    property real dy: 0
                    objectName: "displayTile-" + modelData.name
                    x: (stage.width - panel.desktopWidth * panel.factor) / 2 + modelData.x * panel.factor + dx + 2
                    y: (stage.height - panel.desktopHeight * panel.factor) / 2 + modelData.y * panel.factor + dy + 2
                    z: dragArea.pressed ? 2 : current ? 1 : 0
                    width: Math.max(6, modelData.width * panel.factor - 4)
                    height: Math.max(6, modelData.height * panel.factor - 4)
                    radius: 6
                    clip: true
                    border.width: current ? 3 : 1
                    border.color: current ? ThemeTokens.accent : "#637992"
                    gradient: Gradient {
                        GradientStop { position: 0; color: screenTile.current ? "#3879bf" : "#607995" }
                        GradientStop { position: 1; color: screenTile.current ? "#163e72" : "#37495f" }
                    }
                    Rectangle {
                        visible: screenTile.modelData.primary
                        x: 6; y: 6; width: Math.max(0, parent.width - 12); height: 4
                        radius: 2; color: "white"
                    }
                    Column {
                        anchors.centerIn: parent
                        width: parent.width - 8
                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: screenTile.index + 1
                            color: "white"
                            font.pixelSize: 18
                            font.weight: Font.DemiBold
                        }
                        Text {
                            visible: screenTile.height > 62 && screenTile.width > 70
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: screenTile.modelData.name.replace(/^card[0-9]+-/, "")
                            color: "white"
                            font.pixelSize: 11
                            elide: Text.ElideMiddle
                        }
                    }
                    MouseArea {
                        id: dragArea
                        anchors.fill: parent
                        enabled: panel.editable
                        preventStealing: true
                        property point start
                        cursorShape: pressed ? Qt.ClosedHandCursor : Qt.OpenHandCursor
                        onPressed: mouse => {
                            panel.selected = screenTile.index
                            start = mapToItem(stage, mouse.x, mouse.y)
                        }
                        onPositionChanged: mouse => {
                            if (!pressed || panel.heads.length < 2) return
                            const p = mapToItem(stage, mouse.x, mouse.y)
                            screenTile.dx = p.x - start.x
                            screenTile.dy = p.y - start.y
                        }
                        onCanceled: { screenTile.dx = 0; screenTile.dy = 0 }
                        onReleased: {
                            const x = screenTile.modelData.x + Math.round(screenTile.dx / panel.factor)
                            const y = screenTile.modelData.y + Math.round(screenTile.dy / panel.factor)
                            const moved = Math.abs(screenTile.dx) + Math.abs(screenTile.dy) > 3
                            screenTile.dx = 0; screenTile.dy = 0
                            if (moved) panel.editor.moveOutput(screenTile.index, x, y)
                        }
                    }
                }
            }
        }
        Text {
            width: parent.width
            visible: !!panel.head
            wrapMode: Text.Wrap
            color: ThemeTokens.mutedText
            font.pixelSize: 12
            text: !panel.editor ? "" : panel.editor.mirror ? "当前为镜像模式，切换为扩展模式后可排列显示器。"
                : panel.pending ? (panel.editor.ready ? "保留这个布局吗？" : "等待所有显示器出帧…")
                    + "  " + panel.editor.seconds + " 秒后自动还原"
                : panel.heads.length > 1 ? "拖动屏幕调整相对位置。顶部白条表示主显示器。" : "选择适合这块屏幕的缩放与方向。"
        }
        Item {
            width: parent.width
            height: 38
            visible: !!panel.head && !!panel.editor && !panel.editor.mirror
            Column {
                anchors.left: parent.left
                anchors.right: primaryButton.left
                spacing: 3
                Text {
                    width: parent.width
                    text: panel.head ? (panel.selected + 1) + "  " + panel.head.name + (panel.head.primary ? " · 主显示器" : "") : ""
                    font.pixelSize: 13
                    font.weight: Font.DemiBold
                    color: ThemeTokens.textStrong
                    elide: Text.ElideMiddle
                }
                Text {
                    width: parent.width
                    text: panel.head ? panel.head.pixelWidth + " × " + panel.head.pixelHeight
                        + "  ·  逻辑 " + panel.head.width + " × " + panel.head.height : ""
                    color: ThemeTokens.mutedText
                    font.pixelSize: 11
                    elide: Text.ElideRight
                }
            }
            WifiSheetButton {
                id: primaryButton
                anchors.right: parent.right
                visible: panel.editable && !!panel.head && !panel.head.primary
                text: "设为主显示器"
                onClicked: panel.editor.primary(panel.selected)
            }
        }
        Flow {
            visible: panel.editable && !!panel.head
            width: parent.width
            spacing: 12
            Row {
                spacing: 5
                Text { text: "缩放"; color: ThemeTokens.textStrong; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                WifiSheetButton {
                    text: "−"; width: 32
                    enabled: !!panel.head && panel.head.scale > 0.5
                    onClicked: panel.editor.transform(panel.selected, Math.max(0.5, panel.head.scale - 0.25), panel.head.rotation)
                }
                Text {
                    text: panel.head ? Math.round(panel.head.scale * 100) + "%" : ""
                    width: 43; horizontalAlignment: Text.AlignHCenter
                    anchors.verticalCenter: parent.verticalCenter
                    font.pixelSize: 13; color: ThemeTokens.textStrong
                }
                WifiSheetButton {
                    text: "+"; width: 32
                    enabled: !!panel.head && panel.head.scale < 4
                    onClicked: panel.editor.transform(panel.selected, Math.min(4, panel.head.scale + 0.25), panel.head.rotation)
                }
            }
            Row {
                spacing: 6
                Text { text: "旋转"; color: ThemeTokens.textStrong; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                WifiSheetButton {
                    text: panel.head ? "↻  " + panel.head.rotation + "°" : ""
                    onClicked: panel.editor.transform(panel.selected, panel.head.scale, (panel.head.rotation + 90) % 360)
                }
            }
        }
        Flow {
            width: parent.width
            spacing: 10
            visible: panel.editable && !!panel.head && !!panel.head.refreshHz
            Row {
                spacing: 6
                Text { text: "刷新率"; color: ThemeTokens.textStrong; font.pixelSize: 13; anchors.verticalCenter: parent.verticalCenter }
                WifiSheetButton {
                    objectName: "displayRefreshRate"
                    enabled: !!panel.head && !!panel.head.refreshRates && panel.head.refreshRates.length > 1
                    text: panel.head && panel.head.refreshHz
                        ? (panel.head.requestedHz ? "" : "自动 · ") + Number(panel.head.refreshHz.toFixed(2)) + " Hz" : ""
                    onClicked: panel.editor.cycleRate(panel.selected)
                }
            }
            WifiSheetButton {
                objectName: "displayVrr"
                visible: !!panel.head && !!panel.head.vrrCapable
                highlighted: !!panel.head && !!panel.head.vrr
                text: highlighted ? "可变刷新率 · 开" : "可变刷新率 · 关"
                onClicked: panel.editor.toggleVrr(panel.selected)
            }
        }
        Text {
            width: parent.width
            visible: panel.editable && !!panel.head && !!panel.head.refreshHz
            wrapMode: Text.Wrap
            color: ThemeTokens.mutedText
            font.pixelSize: 12
            text: "点击刷新率切换可用模式。确认后会记住这组显示器的设置。"
        }
        Text {
            width: parent.width
            text: panel.editor ? panel.editor.message : ""
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: ThemeTokens.textStrong
            font.pixelSize: 12
        }
        Row {
            anchors.right: parent.right
            visible: !!panel.editor && panel.editor.dirty
            spacing: 8
            WifiSheetButton { text: "还原"; onClicked: panel.editor.reset() }
            WifiSheetButton {
                highlighted: true
                enabled: !panel.pending || panel.editor.ready
                text: panel.pending ? "保留布局" : "应用"
                onClicked: panel.pending ? panel.editor.keep() : panel.editor.apply()
            }
        }
    }
}
