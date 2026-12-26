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
            text: '本地 YAML'
            enabled: root.available
            onClicked: picker.open()
        }
        Action {
            id: submit
            primary: true
            enabled: address.enabled && address.text.trim().length > 0
            text: backend.running ? '导入并切换' : '导入并启动'
            onClicked: {
                backend.update(address.text.trim());
                if (backend.busy)
                    address.clear();
            }
        }
    }
    Label {
        color: root.theme.muted
        font.pixelSize: 13
        text: backend.running ? '校验通过后直接切换，无需重启核心。仅支持内联节点的 YAML。' : '导入后自动启动。仅支持内联节点的 YAML，本地文件上限 8 MiB。'
    }
    Rectangle {
        color: root.theme.surface
        Layout.fillWidth: true
        Layout.preferredHeight: 252
        visible: !root.replacing
        radius: 10
        border.color: root.theme.line
        ColumnLayout {
            anchors.centerIn: parent
            visible: !root.replacing
            spacing: 12
            Glyph {
                kind: "profiles"
                ink: root.theme.accent
                implicitWidth: 46
                implicitHeight: 46
                Layout.alignment: Qt.AlignHCenter
            }
            Label {
                Layout.alignment: Qt.AlignHCenter
                text: '还没有订阅'
                font.pixelSize: 18
                font.bold: true
            }
            Label {
                text: '在上方粘贴服务商提供的订阅链接，导入后即可选择代理节点。'
                color: root.theme.muted
            }
            Action {
                Layout.alignment: Qt.AlignHCenter
                text: '输入订阅链接'
                enabled: root.available
                onClicked: address.forceActiveFocus()
            }
        }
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
                        text: (tile.info.remote ? 'HTTPS' : 'YAML') + (tile.info.updated ? '   ·   更新于 ' + tile.info.updated : '')
                    }
                    Item {
                        Layout.fillHeight: true
                    }
                    RowLayout {
                        Label {
                            Layout.fillWidth: true
                            elide: Text.ElideRight
                            color: tile.info.total ? root.theme.ink : root.theme.muted
                            text: tile.info.total ? root.amount(tile.info.used) + ' / ' + root.amount(tile.info.total) : tile.info.remote ? '未提供流量信息' : '本地 YAML 配置'
                        }
                        Label {
                            visible: !!tile.info.total
                            color: root.theme.accent
                            text: tile.info.total ? Math.round(100 * tile.info.used / tile.info.total) + '%' : ''
                        }
                    }
                    Rectangle {
                        Layout.fillWidth: true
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
                            text: !tile.info.remote ? '本地副本' : tile.info.expiry ? tile.info.expiry + ' 到期' : '到期时间未知'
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
