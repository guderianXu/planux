import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

ColumnLayout {
    id: root
    required property QtObject theme
    spacing: 12

    readonly property bool available: !backend.busy
    readonly property bool replacing: backend.profiles.length > 0
    signal openHome
    signal openGroups

    FileDialog {
        id: picker
        title: backend.running ? '导入并切换到本地配置' : '导入并启动本地配置'
        nameFilters: ['YAML (*.yaml *.yml *.YAML *.YML)']
        onAccepted: backend.importLocal(selectedFile)
    }
    component Action: Button {
        id: act
        property bool primary: false
        implicitHeight: 38
        horizontalPadding: 16
        opacity: enabled ? 1 : 0.54
        background: Rectangle {
            radius: 7
            color: act.primary ? (act.hovered ? '#0062d6' : root.theme.primary) : act.hovered ? root.theme.selected : root.theme.hover
            border.color: act.visualFocus ? root.theme.accent : 'transparent'
        }
        contentItem: Label {
            text: act.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            color: act.primary ? 'white' : root.theme.accent
        }
    }
    RowLayout {
        spacing: 10
        TextField {
            id: address
            Layout.fillWidth: true
            Layout.preferredHeight: 40
            leftPadding: 14
            rightPadding: 76
            enabled: root.available
            placeholderText: '输入 HTTPS 订阅链接'
            placeholderTextColor: root.theme.muted
            echoMode: TextInput.Password
            selectByMouse: true
            background: Rectangle {
                color: root.theme.surface
                radius: 7
                border.color: address.activeFocus ? root.theme.accent : root.theme.line
            }
            Action {
                anchors.right: parent.right
                anchors.rightMargin: 5
                anchors.verticalCenter: parent.verticalCenter
                height: 30
                horizontalPadding: 12
                text: address.length ? '清空' : '粘贴'
                onClicked: {
                    address.forceActiveFocus();
                    if (address.length)
                        address.clear();
                    else
                        address.paste();
                }
            }
            onAccepted: if (submit.enabled)
                submit.clicked()
            Keys.onEscapePressed: clear()
        }
        Action {
            text: '本地文件'
            enabled: root.available
            onClicked: picker.open()
        }
        Action {
            id: submit
            primary: true
            enabled: address.enabled && address.text.trim().length > 0
            text: '导入'
            ToolTip.visible: hovered
            ToolTip.text: backend.running ? '导入并切换' : '导入并启动'
            onClicked: {
                backend.update(address.text.trim());
                if (backend.busy)
                    address.clear();
            }
        }
    }
    Item {
        Layout.fillHeight: true
        Layout.fillWidth: true
        visible: !root.replacing
        EmptyState { ink: root.theme.muted; text: "暂无订阅" }
    }
    function amount(n) {
        const unit = Math.min(4, Math.floor(Math.log2(Math.max(1, n)) / 10));
        return (n / Math.pow(1024, unit)).toFixed(unit ? 1 : 0) + ' ' + ['B', 'KB', 'MB', 'GB', 'TB'][unit];
    }
    GridView {
        id: grid
        objectName: 'profilesGrid'
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: backend.profiles
        cellWidth: Math.floor(width / Math.max(1, Math.floor(width / 296)))
        cellHeight: 202
        ScrollBar.vertical: ScrollBar {}
        delegate: Item {
            id: tile
            required property var modelData
            readonly property var info: modelData
            width: grid.cellWidth
            height: grid.cellHeight
            Rectangle {
                anchors.fill: parent
                anchors.rightMargin: 10
                anchors.bottomMargin: 12
                color: root.theme.surface
                radius: 10
                border.color: tile.info.current ? root.theme.accent : root.theme.line
                TapHandler {
                    acceptedButtons: Qt.RightButton
                    onTapped: options.popup()
                }
                ColumnLayout {
                    anchors.fill: parent
                    anchors.margins: 15
                    spacing: 7
                    RowLayout {
                        Glyph {
                            kind: "profiles"
                            ink: root.theme.accent
                            implicitWidth: 23
                            implicitHeight: 23
                            Layout.alignment: Qt.AlignHCenter
                        }
                        Label {
                            text: tile.info.name
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            font.pixelSize: 16
                            font.bold: true
                        }
                        Label {
                            visible: tile.info.current
                            text: backend.running ? '运行中' : '当前'
                            color: root.theme.accent
                        }
                        Action {
                            text: '•••'
                            Accessible.name: '管理订阅'
                            implicitHeight: 28
                            horizontalPadding: 8
                            onClicked: options.popup()
                            Menu {
                                id: options
                                MenuItem {
                                    text: '查看 YAML 原文'
                                    onTriggered: sourceDialog.showProfile(tile.info.id)
                                }
                                MenuItem {
                                    text: '订阅文件详情'
                                    onTriggered: details.showProfile(tile.info.id)
                                }
                                MenuSeparator {}
                                MenuItem {
                                    text: '重命名'
                                    enabled: !backend.busy
                                    onTriggered: root.manage(tile.info, false)
                                }
                                MenuItem {
                                    text: '移除订阅'
                                    enabled: !backend.busy && !tile.info.current
                                    onTriggered: root.manage(tile.info, true)
                                }
                            }
                        }
                    }
                    Label {
                        color: root.theme.muted
                        font.pixelSize: 12
                        text: tile.info.updated || ''
                    }
                    Item {
                        Layout.fillHeight: true
                    }
                    RowLayout {
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: tile.info.total ? root.theme.ink : root.theme.muted
                            text: tile.info.total ? root.amount(tile.info.used) + ' / ' + root.amount(tile.info.total) : ''
                        }
                        Label {
                            visible: !!tile.info.total
                            color: root.theme.accent
                            text: tile.info.total ? Math.round(100 * tile.info.used / tile.info.total) + '%' : ''
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
                        visible: !!tile.info.total
                        height: 5
                        radius: 3
                        color: root.theme.line
                        Rectangle {
                            width: parent.width * (tile.info.total ? Math.min(1, tile.info.used / tile.info.total) : 0)
                            height: parent.height
                            radius: 3
                            color: tile.info.used >= tile.info.total ? root.theme.error : root.theme.primary
                        }
                    }
                    Item {
                        Layout.fillHeight: true
                    }
                    RowLayout {
                        Label {
                            Layout.fillWidth: true
                            color: root.theme.muted
                            font.pixelSize: 12
                            elide: Text.ElideRight
                            text: tile.info.expiry ? tile.info.expiry + ' 到期' : ''
                        }
                        Action {
                            visible: tile.info.remote
                            enabled: root.available
                            implicitHeight: 32
                            horizontalPadding: 9
                            text: backend.running ? (tile.info.current ? '更新' : '更新并切换') : '更新并启动'
                            ToolTip.visible: hovered
                            ToolTip.text: text
                            onClicked: backend.useProfile(tile.info.id, true)
                        }
                        Action {
                            primary: tile.info.current
                            implicitHeight: 32
                            horizontalPadding: 10
                            enabled: root.available || (backend.running && tile.info.current)
                            text: tile.info.current ? (backend.running ? '代理' : '启动') : '切换'
                            onClicked: backend.running && tile.info.current ? root.openGroups() : backend.useProfile(tile.info.id, false)
                        }
                    }
                }
            }
        }
    }
    Dialog {
        id: sourceDialog
        objectName: 'profileSourceDialog'
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(920, parent.width - 32)
        height: Math.min(720, parent.height - 32)
        standardButtons: Dialog.Close
        function showProfile(id: string) {
            const selected = backend.profiles.find(p => p.id === id)
            if (!selected) return
            const result = backend.profileSource(id)
            title = 'YAML 原文 — ' + selected.name
            sourceText.text = result.text || ''
            sourceText.placeholderText = result.error || ''
            sourceText.cursorPosition = 0
            sourceScroll.contentItem.contentY = 0
            sourceScroll.contentItem.contentX = 0
            open()
            sourceText.forceActiveFocus()
        }
        onClosed: sourceText.clear()
        Connections {
            target: backend
            function onProfilesChanged() { sourceDialog.close() }
        }
        background: Rectangle { radius: 12; color: root.theme.surface; border.color: root.theme.line }
        contentItem: ColumnLayout {
            Label {
                text: '只读 · 原文可能包含节点密码和密钥，请勿公开分享。'
                color: root.theme.muted
            }
            ScrollView {
                id: sourceScroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                TextArea {
                    id: sourceText
                    objectName: 'profileSourceText'
                    readOnly: true
                    selectByMouse: true
                    textFormat: TextEdit.PlainText
                    wrapMode: TextEdit.NoWrap
                    font.family: 'monospace'
                    color: root.theme.ink
                    placeholderTextColor: root.theme.muted
                    background: Rectangle { color: root.theme.surface; border.color: root.theme.line }
                }
            }
        }
    }
    Dialog {
        id: details
        objectName: 'profileDetails'
        parent: Overlay.overlay
        anchors.centerIn: parent
        modal: true
        width: Math.min(500, parent.width - 32)
        height: Math.min(510, parent.height - 32)
        title: '订阅文件详情'
        standardButtons: Dialog.Close
        property string key
        property var card: ({})
        property var file: ({})
        function showProfile(id: string) {
            const selected = backend.profiles.find(p => p.id === id)
            if (!selected) return
            key = id
            card = selected
            file = backend.profileDetails(id)
            open()
        }
        Connections {
            target: backend
            function onProfilesChanged() { details.close() }
        }
        background: Rectangle { radius: 12; color: root.theme.surface; border.color: root.theme.line }
        contentItem: ScrollView {
            id: scroll
            clip: true
            contentWidth: availableWidth
            ColumnLayout {
                width: scroll.availableWidth - 14
                spacing: 10
                Repeater {
                    model: {
                        const c = details.card, f = details.file
                        const rows = [['名称', c.name], ['来源', c.remote ? (f.host || '远程订阅') : '本地导入'],
                                      ['上次更新', c.updated || '暂无记录']]
                        if (c.remote) {
                            rows.push(['已用 / 总量', c.total ? root.amount(c.used) + ' / ' + root.amount(c.total) : '未提供'])
                            if (c.total) rows.push(['剩余流量', root.amount(Math.max(0, c.total - c.used))])
                            rows.push(['到期日期', c.expiry || '未提供'])
                        }
                        if (f.status) rows.push(['文件状态', f.status])
                        else if (f.path) {
                            rows.push(['配置统计', f.proxies + ' 个节点 · ' + f['proxy-groups'] + ' 个策略组 · ' + f.rules + ' 条规则'],
                                      ['节点提供器', String(f['proxy-providers'])])
                        }
                        if (f.path) rows.push(['文件大小', root.amount(f.bytes)], ['修改时间', f.modified], ['本地路径', f.path])
                        return rows
                    }
                    delegate: RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Label { Layout.preferredWidth: 96; Layout.alignment: Qt.AlignTop; color: root.theme.muted; text: modelData[0] }
                        Label {
                            Layout.fillWidth: true
                            color: root.theme.ink
                            textFormat: Text.PlainText
                            wrapMode: Text.WrapAnywhere
                            text: modelData[1] || '—'
                        }
                    }
                }
                Action {
                    text: '在访达中显示'
                    visible: typeof planuxFinder !== 'undefined' && !!details.file.path
                    enabled: visible && !planuxFinder.pending
                    onClicked: {
                        const path = backend.profileDetails(details.key).path
                        details.close()
                        if (path) planuxFinder.reveal(path)
                    }
                }
            }
        }
    }
    function manage(item, remove) {
        editor.key = item.id;
        editor.removing = remove;
        titleField.text = item.name;
        editor.open();
    }
    Dialog {
        id: editor
        property string key
        property bool removing
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 360
        modal: true
        title: removing ? '从列表移除此订阅？' : '重命名订阅'
        background: Rectangle {
            radius: 10
            color: root.theme.surface
        }
        ColumnLayout {
            width: parent.width
            spacing: 14
            TextField {
                id: titleField
                Layout.fillWidth: true
                maximumLength: 48
                readOnly: editor.removing
                onAccepted: if (!editor.removing && confirm.enabled)
                    editor.accept()
            }
            RowLayout {
                Layout.alignment: Qt.AlignRight
                Action {
                    text: '取消'
                    onClicked: editor.reject()
                }
                Action {
                    id: confirm
                    text: editor.removing ? '移除' : '保存'
                    enabled: !backend.busy && titleField.text.trim().length > 0
                    primary: true
                    onClicked: editor.accept()
                }
            }
        }
        onAccepted: backend.editProfile(key, titleField.text, removing)
    }
}
