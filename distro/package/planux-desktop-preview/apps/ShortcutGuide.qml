import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts
import MacosDesktop 1.0
import MacosDesktop.WindowControls

AppWindow {
    id: guide
    objectName: "shortcutGuideWindow"
    fixtureKind: "shortcut-guide"
    bundleIdentifier: "com.apple.systempreferences"
    title: "键盘快捷键"
    minimumWidth: 560
    minimumHeight: 360
    width: compositorManagedGeometry ? compositorGeometryWidth : Math.max(minimumWidth, Math.min(760, Screen.width - 40))
    height: compositorManagedGeometry ? compositorGeometryHeight : Math.max(minimumHeight, Math.min(560, Screen.height - 76))
    x: compositorManagedGeometry ? compositorGeometryX : Math.round(Screen.virtualX + (Screen.width - width) / 2)
    y: compositorManagedGeometry ? compositorGeometryY : Math.round(Screen.virtualY + (Screen.height - height) / 2)
    onClosing: function(event) { event.accepted = false; closeFixture() }

    // Keep shortcuts with different meanings in separate application scopes.
    readonly property var groups: [
        { name: "系统与窗口", entries: [
            ["打开应用菜单", "Ctrl F2"],
            ["搜索系统设置或本窗口", "Ctrl F"],
            ["切换窗口", "Alt Tab", "Plaos 原生桌面"],
            ["反向切换窗口", "Alt Shift Tab", "Plaos 原生桌面"],
            ["打开窗口概览", "Super ↑", "Plaos 原生桌面"],
            ["切换到左侧工作区", "Super ←", "Plaos 原生桌面"],
            ["切换到右侧工作区", "Super →", "Plaos 原生桌面"],
            ["切换全屏", "Ctrl Super F", "Plaos 原生桌面"],
            ["切换全屏", "Super F", "Sway 会话"],
            ["恢复最小化的窗口", "Super -", "Sway 会话"],
            ["锁定屏幕", "Super L", "Sway 会话"]
        ]},
        { name: "桌面", entries: [
            ["新建文件夹", "Ctrl Shift N"],
            ["打开所选项目", "Enter"],
            ["重命名", "F2"],
            ["显示简介", "Ctrl I"],
            ["全选", "Ctrl A"],
            ["复制", "Ctrl C"],
            ["剪切", "Ctrl X"],
            ["粘贴", "Ctrl V"],
            ["移到废纸篓", "Delete"],
            ["撤销移到废纸篓", "Ctrl Z"],
            ["取消选择", "Esc"]
        ]},
        { name: "访达", entries: [
            ["筛选当前目录", "Ctrl F"],
            ["搜索当前目录及子目录", "Ctrl Shift F"],
            ["前往文件夹", "Ctrl Shift G"],
            ["切换隐藏文件的显示状态", "Ctrl Shift ."],
            ["新建窗口", "Ctrl N"],
            ["新建标签页", "Ctrl T"],
            ["关闭当前标签页", "Ctrl W"],
            ["下一个标签页", "Ctrl Tab"],
            ["上一个标签页", "Ctrl Shift Tab"],
            ["打开所选项目", "Ctrl O"],
            ["重命名所选项目", "Enter"],
            ["快速查看", "空格"],
            ["全选", "Ctrl A"],
            ["复制", "Ctrl C"],
            ["剪切", "Ctrl X"],
            ["粘贴", "Ctrl V"],
            ["将剪贴板中的项目移到此处", "Ctrl Shift V"],
            ["创建副本", "Ctrl D"],
            ["移到废纸篓", "Delete"],
            ["图标视图", "Ctrl 1"],
            ["列表视图", "Ctrl 2"],
            ["分栏视图", "Ctrl 3"],
            ["画廊视图", "Ctrl 4"],
            ["切换图标预览", "Ctrl Alt P"]
        ]},
        { name: "终端", entries: [
            ["打开或收起左右分屏", "Ctrl Shift D", "收起后保留两个会话"],
            ["查找输出和回滚记录", "Ctrl Shift F"],
            ["新建窗口", "Ctrl Shift N"],
            ["新建标签页", "Ctrl Shift T"],
            ["关闭当前标签页", "Ctrl Shift W"],
            ["下一个标签页", "Ctrl Tab"],
            ["上一个标签页", "Ctrl Shift Tab"],
            ["复制所选文本", "Ctrl Shift C"],
            ["粘贴", "Ctrl Shift V"],
            ["放大字体", "Ctrl +", "也可按 Ctrl + ="],
            ["缩小字体", "Ctrl -"],
            ["恢复默认字号", "Ctrl 0"],
            ["关闭查找栏", "Esc"]
        ]},
        { name: "文本编辑", entries: [
            ["新建文稿", "Ctrl N"],
            ["打开文件", "Ctrl O"],
            ["保存", "Ctrl S"],
            ["另存为", "Ctrl Alt S", "使用新文件名"],
            ["查找", "Ctrl F"],
            ["查找和替换", "Ctrl H"],
            ["关闭查找栏", "Esc"],
            ["打开文本编辑设置", "Ctrl ,"],
            ["关闭文稿", "Ctrl W"]
        ]},
        { name: "图片查看器", entries: [
            ["打开图片", "Ctrl O"],
            ["上一张", "←"],
            ["下一张", "→"],
            ["顺时针旋转 90°", "R", "只旋转视图，保留原图"],
            ["适应窗口", "Ctrl 0"],
            ["关闭查看器", "Ctrl W"]
        ]},
        { name: "截图", note: "Plaos 原生和 WSL 桌面", entries: [
            ["开始截图", "Ctrl Shift S", "拖动框选，未框选时截取整屏"],
            ["选择窗口范围", "Space", "移动指针后点击确认，再按空格返回框选"],
            ["微调选区", "方向键", "按住 Shift 每次移动 10 像素"],
            ["查看最近截图", "H", "点击缩略图或用方向键切换，回车重新编辑"],
            ["移除历史缩略图", "Delete", "仅移除历史记录，保留已保存的文件"],
            ["保存并尝试复制", "Enter"],
            ["仅保存到文件", "Ctrl S"],
            ["长截图续接", "Space", "选择长截图后手动向下滚动，保留重叠区域，回车结束拼接"],
            ["仅复制到剪贴板", "Ctrl C", "不保存文件"],
            ["撤销标注", "Ctrl Z"],
            ["重做标注", "Ctrl Shift Z"],
            ["取消截图", "Esc"]
        ]}
    ]

    property int category: 0
    readonly property var categories: ["全部"].concat(groups.map(group => group.name))
    property alias query: search.text
    function normalized(text) {
        return text.toLowerCase().replace(/control/g, "ctrl").replace(/win(dows)?|meta/g, "super")
            .replace(/space/g, "空格").replace(/escape/g, "esc").replace(/return/g, "enter")
            .replace(/＋/g, "+").replace(/−/g, "-").replace(/\s/g, "")
    }
    readonly property var matches: {
        const result = []
        const needle = normalized(query)
        for (let i = 0; i < groups.length; ++i) {
            if (category && category !== i + 1) continue
            const group = groups[i]
            let first = true
            for (const entry of group.entries) {
                const keys = entry[1].split(" ")
                const chord = keys.join("+")
                const words = [group.name, group.note || "", entry[0], entry[2] || "", chord, keys.join("")].join("|")
                if (needle && !normalized(words).includes(needle)) continue
                result.push({scope: group.name, note: group.note || "", first: first,
                             action: entry[0], detail: entry[2] || "", keys: keys})
                first = false
            }
        }
        return result
    }
    function focusMenuSearch() { search.forceActiveFocus(); search.selectAll() }
    function resetFilters() { category = 0; search.clear(); focusMenuSearch() }
    function present() {
        if (!fixtureVisible) resetFilters()
        showFixture("shortcut-guide")
        Qt.callLater(focusMenuSearch)
    }
    Shortcut { sequence: "Ctrl+F"; enabled: guide.active; onActivated: guide.focusMenuSearch() }
    Shortcut { sequence: "Ctrl+W"; enabled: guide.active; onActivated: guide.closeFixture() }
    Shortcut {
        sequence: "Escape"
        enabled: guide.active
        onActivated: if (guide.query) search.clear(); else guide.closeFixture()
    }
    WindowFrame {
        anchors.fill: parent
        title: guide.title
        frameActive: guide.active
        lightStyle: !ThemeTokens.isDark
        onCloseRequested: guide.closeFixture()
        onMinimizeRequested: guide.minimizeFixture()
        onMaximizeRequested: guide.toggleWindowMaximized()
        onZoomRequested: guide.toggleWindowMaximized()
        onFullscreenRequested: guide.toggleWindowFullscreen()
        contentItem: RowLayout {
            anchors.fill: parent
            spacing: 0
            Rectangle {
                Layout.fillHeight: true
                Layout.preferredWidth: guide.width < 660 ? 132 : 158
                color: ThemeTokens.sidebarBackground
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 10
                    spacing: 3
                    Label {
                        text: "适用范围"
                        font.pixelSize: WindowStyle.detailSize
                        color: ThemeTokens.mutedText
                        Layout.margins: 6
                    }
                    Repeater {
                        model: guide.categories
                        delegate: ItemDelegate {
                            id: choice
                            required property int index
                            required property string modelData
                            Layout.fillWidth: true
                            Layout.preferredHeight: Math.min(34, Math.max(26, (guide.height - 170) / 8))
                            objectName: "shortcutScope" + index
                            checked: guide.category === index
                            text: modelData
                            onClicked: guide.category = index
                            background: Rectangle {
                                radius: 7
                                color: choice.checked ? ThemeTokens.accent : choice.hovered ? ThemeTokens.surfaceHover : "transparent"
                                border.width: choice.visualFocus ? 2 : 0
                                border.color: ThemeTokens.textStrong
                            }
                            contentItem: Label {
                                text: choice.text
                                verticalAlignment: Text.AlignVCenter
                                leftPadding: 5
                                color: choice.checked ? ThemeTokens.selectedText : ThemeTokens.textStrong
                                font.pixelSize: WindowStyle.bodySize
                            }
                        }
                    }
                    Item { Layout.fillHeight: true }
                }
            }
            Rectangle { Layout.fillHeight: true; Layout.preferredWidth: 1; color: ThemeTokens.divider }
            ColumnLayout {
                Layout.fillHeight: true
                Layout.fillWidth: true
                Layout.margins: 16
                spacing: 8
                RowLayout {
                    TextField {
                        id: search
                        objectName: "shortcutSearch"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 100
                        Layout.preferredHeight: 34
                        placeholderText: "搜索功能、应用或组合键"
                        Accessible.name: "搜索快捷键"
                        selectByMouse: true
                        leftPadding: 11
                        rightPadding: 32
                        color: ThemeTokens.textStrong
                        placeholderTextColor: ThemeTokens.mutedText
                        font.pixelSize: WindowStyle.bodySize
                        background: Rectangle {
                            radius: 8
                            color: ThemeTokens.surfaceElevated
                            border.color: search.activeFocus ? ThemeTokens.accent : ThemeTokens.divider
                        }
                        ToolButton {
                            anchors.right: parent.right
                            anchors.verticalCenter: parent.verticalCenter
                            width: 32; height: 32
                            visible: search.text.length > 0
                            text: "×"
                            Accessible.name: "清空搜索"
                            palette.buttonText: ThemeTokens.textStrong
                            onClicked: { search.clear(); search.forceActiveFocus() }
                        }
                    }
                    Label {
                        text: guide.matches.length + " 项"
                        color: ThemeTokens.mutedText
                        font.pixelSize: WindowStyle.detailSize
                    }
                }
                ListView {
                    id: shortcuts
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    clip: true
                    model: guide.matches
                    onModelChanged: positionViewAtBeginning()
                    boundsBehavior: Flickable.StopAtBounds
                    ScrollBar.vertical: ScrollBar {}
                    delegate: Column {
                        id: row
                        required property var modelData
                        width: ListView.view.width - 12
                        RowLayout {
                            width: parent.width
                            height: 36
                            visible: row.modelData.first
                            Label {
                                text: row.modelData.scope
                                font.pixelSize: WindowStyle.bodySize
                                font.weight: Font.DemiBold
                                color: ThemeTokens.accent
                            }
                            Label {
                                text: row.modelData.note
                                font.pixelSize: WindowStyle.detailSize
                                color: ThemeTokens.mutedText
                            }
                            Item { Layout.fillWidth: true }
                        }
                        RowLayout {
                            width: parent.width
                            height: Math.max(44, summary.implicitHeight + 16)
                            spacing: 10
                            Accessible.role: Accessible.ListItem
                            Accessible.name: row.modelData.scope + "，" + row.modelData.action + "，" + row.modelData.keys.join(" + ") + " " + row.modelData.detail
                            ColumnLayout {
                                id: summary
                                Layout.fillWidth: true
                                Layout.minimumWidth: 0
                                spacing: 2
                                Label {
                                    Layout.fillWidth: true
                                    text: row.modelData.action
                                    wrapMode: Text.Wrap
                                    font.pixelSize: WindowStyle.bodySize
                                    color: ThemeTokens.textStrong
                                }
                                Label {
                                    Layout.fillWidth: true
                                    visible: !!text
                                    text: row.modelData.detail
                                    wrapMode: Text.Wrap
                                    font.pixelSize: WindowStyle.detailSize
                                    color: ThemeTokens.mutedText
                                }
                            }
                            Row {
                                spacing: 4
                                Repeater {
                                    model: row.modelData.keys
                                    Rectangle {
                                        required property string modelData
                                        width: Math.max(27, keyLabel.implicitWidth + 16)
                                        height: 25
                                        radius: 5
                                        color: ThemeTokens.surfaceElevated
                                        border.color: ThemeTokens.divider
                                        Label {
                                            id: keyLabel
                                            anchors.centerIn: parent
                                            text: parent.modelData
                                            color: ThemeTokens.textStrong
                                            font.pixelSize: 13
                                            font.weight: Font.Medium
                                        }
                                    }
                                }
                            }
                        }
                        Rectangle { width: parent.width; height: 1; color: ThemeTokens.divider }
                    }
                    Column {
                        anchors.centerIn: parent
                        spacing: 12
                        visible: !shortcuts.count
                        Label { text: "没有匹配的快捷键"; color: ThemeTokens.mutedText }
                        Button { anchors.horizontalCenter: parent.horizontalCenter; text: "查看全部"; onClicked: guide.resetFilters() }
                    }
                }
            }
        }
    }
}
