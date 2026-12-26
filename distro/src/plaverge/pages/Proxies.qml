// Native counterpart of Clash Verge Rev's proxy group view (GPL-3.0).
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property QtObject theme
    objectName: "proxyPage"
    required property string actionText
    signal activate
    property alias query: search.text
    property var opened: []
    property var collapsedMatches: []
    onQueryChanged: collapsedMatches = []
    readonly property int columns: Math.max(2, Math.floor(view.width / 205))
    readonly property int rowCount: rows.length
    readonly property var groups: backend.groups
    readonly property var info: backend.nodeInfo
    readonly property var rows: {
        const key = query.trim().toLowerCase(), out = [];
        for (const g of groups) {
            let nodes = g.all;
            if (key && !g.name.toLowerCase().includes(key)) {
                nodes = nodes.filter(n => n.toLowerCase().includes(key) || (info[n]?.type || '').toLowerCase().includes(key));
                if (!nodes.length)
                    continue;
            }
            const expanded = key ? !collapsedMatches.includes(g.name) : opened.includes(g.name);
            out.push({
                g,
                expanded,
                count: nodes.length,
                targets: nodes.filter(n => info[n]?.probeable)
            });
            if (!expanded)
                continue;
            if (sort.currentIndex === 1) {
                const rank = n => info[n]?.delay > 0 ? info[n].delay : Infinity;
                nodes = nodes.slice().sort((a, b) => rank(a) - rank(b));
            }
            for (let i = 0; i < nodes.length; i += columns)
                out.push({
                    g,
                    nodes: nodes.slice(i, i + columns)
                });
        }
        return out;
    }
    spacing: 12
    property string selectedName: ''
    readonly property var detail: info[selectedName] || ({})
    function showDetails(n: string) {
        selectedName = n;
        details.open();
    }
    function delayText(ms) {
        return ms === -2 ? '失败' : ms < 0 ? '测延迟' : ms === 0 ? '超时' : ms + ' ms';
    }
    function tint(ms) {
        return ms === -1 ? theme.accent : ms <= 0 || ms > 300 ? theme.error : ms > 100 ? theme.warning : theme.success;
    }
    component Chip: Button {
        id: chip
        implicitHeight: 28
        horizontalPadding: 10
        verticalPadding: 2
        property color tone: root.theme.accent
        contentItem: LabelText {
            text: chip.text
            font.pixelSize: 12
            font.weight: Font.DemiBold
            color: chip.tone
            horizontalAlignment: Text.AlignHCenter
        }
        background: Rectangle {
            radius: 7
            color: Qt.alpha(chip.tone, chip.down ? 0.24 : chip.hovered ? 0.17 : 0.09)
            border.color: chip.activeFocus ? chip.tone : 'transparent'
        }
    }
    Popup {
        id: details
        objectName: 'nodeDetails'
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: 420
        padding: 22
        modal: true
        onOpened: if (!root.detail.type)
            close()
        background: Rectangle {
            color: root.theme.surface
            border.color: root.theme.line
            radius: 14
        }
        contentItem: ColumnLayout {
            spacing: 16
            RowLayout {
                LabelText {
                    text: root.selectedName
                    font.pixelSize: 18
                    font.bold: true
                    Layout.fillWidth: true
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 3
                }
                Chip {
                    text: '关闭'
                    tone: root.theme.muted
                    onClicked: details.close()
                }
            }
            RowLayout {
                LabelText {
                    text: root.detail.type || '—'
                    Layout.fillWidth: true
                }
                LabelText {
                    text: root.detail.udp === true ? 'UDP 支持' : root.detail.udp === false ? 'UDP 不支持' : 'UDP 未知'
                    color: root.theme.muted
                }
            }
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: 1
                color: root.theme.line
            }
            LabelText {
                text: '最近延迟  ·  从旧到新'
                color: root.theme.muted
            }
            GridLayout {
                columns: 4
                columnSpacing: 8
                rowSpacing: 8
                LabelText {
                    visible: !root.detail.recent?.length
                    text: '暂无记录'
                }
                Repeater {
                    model: root.detail.recent || []
                    Rectangle {
                        id: sample
                        required property int modelData
                        implicitWidth: 87
                        implicitHeight: 36
                        radius: 7
                        color: Qt.alpha(root.tint(modelData), 0.1)
                        LabelText {
                            anchors.centerIn: parent
                            text: root.delayText(sample.modelData)
                            color: root.tint(sample.modelData)
                            font.pixelSize: 13
                        }
                    }
                }
            }
            RowLayout {
                visible: !!root.detail.probeable
                LabelText {
                    text: 'www.gstatic.com  ·  5 秒超时'
                    Layout.fillWidth: true
                    color: root.theme.muted
                    font.pixelSize: 12
                }
                Chip {
                    text: backend.probeTotal ? '测试中' : '测试延迟'
                    enabled: backend.running && !backend.probeTotal
                    onClicked: backend.probe([root.selectedName])
                }
            }
        }
    }
    RowLayout {
        visible: backend.probeTotal > 0
        LabelText {
            text: '测试延迟   ' + backend.probeDone + ' / ' + backend.probeTotal
        }
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 5
            radius: 3
            color: root.theme.line
            Rectangle {
                height: parent.height
                width: parent.width * backend.probeDone / Math.max(1, backend.probeTotal)
                radius: 3
                color: root.theme.accent
            }
        }
        Chip {
            text: '取消'
            onClicked: backend.cancelProbe()
        }
    }
    component LabelText: Text {
        textFormat: Text.PlainText
        elide: Text.ElideRight
        font.pixelSize: 14
        color: root.theme.ink
        verticalAlignment: Text.AlignVCenter
    }
    RowLayout {
        spacing: 8
        visible: root.groups.length > 0
        TextField {
            id: search
            Layout.fillWidth: true
            Layout.minimumWidth: 100
            implicitHeight: 36
            placeholderText: '搜索策略组、节点或协议'
            leftPadding: 14
            rightPadding: 34
            background: Rectangle {
                color: root.theme.surface
                radius: 8
                border.color: search.activeFocus ? root.theme.accent : root.theme.line
            }
            ToolButton {
                visible: search.length > 0
                anchors.right: parent.right
                text: '×'
                onClicked: search.clear()
            }
        }
        ComboBox {
            id: sort
            model: ['默认排序', '延迟优先']
            implicitHeight: 36
            implicitWidth: 124
            leftPadding: 14
            background: Rectangle {
                color: root.theme.surface
                radius: 8
                border.color: sort.hovered ? root.theme.accent : root.theme.line
            }
        }
        Button {
            id: expandAll
            implicitHeight: 36
            horizontalPadding: 16
            background: Rectangle {
                radius: 8
                color: expandAll.hovered ? root.theme.selected : root.theme.surface
                border.color: root.theme.line
            }
            visible: !search.text.trim()
            readonly property bool expanded: root.groups.every(g => root.opened.includes(g.name))
            text: expanded ? '全部收起' : '全部展开'
            onClicked: root.opened = expanded ? [] : root.groups.map(g => g.name)
        }
    }
    ListView {
        id: view
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        model: root.rows
        ScrollBar.vertical: ScrollBar {}
        delegate: Item {
            id: row
            required property var modelData
            readonly property var group: modelData.g
            readonly property bool header: !modelData.nodes
            width: view.width - 10
            height: header ? 78 : 80
            Button {
                id: head
                visible: row.header
                width: parent.width
                height: 68
                padding: 0
                Accessible.name: row.group.name
                onClicked: {
                    if (search.text.trim()) {
                        const name = row.group.name;
                        root.collapsedMatches = row.modelData.expanded ? root.collapsedMatches.concat([name]) : root.collapsedMatches.filter(x => x !== name);
                        return;
                    }
                    const n = row.group.name;
                    root.opened = row.modelData.expanded ? root.opened.filter(x => x !== n) : root.opened.concat([n]);
                }
                background: Rectangle {
                    radius: 10
                    color: head.hovered ? root.theme.hover : root.theme.surface
                    border.color: root.theme.line
                }
                contentItem: RowLayout {
                    spacing: 14
                    LabelText {
                        Layout.leftMargin: 16
                        text: '›'
                        font.pixelSize: 26
                        rotation: row.modelData.expanded ? 90 : 0
                        color: root.theme.muted
                    }
                    ColumnLayout {
                        spacing: 3
                        Layout.fillWidth: true
                        LabelText {
                            text: row.group.name
                            Layout.fillWidth: true
                            font.pixelSize: 16
                            font.weight: Font.DemiBold
                        }
                        LabelText {
                            text: row.group.type + '   ›   ' + (row.group.now || '—')
                            Layout.fillWidth: true
                            color: root.theme.muted
                            font.pixelSize: 13
                        }
                    }
                    LabelText {
                        text: row.group.type === 'Selector' ? '手动选择' : '自动策略'
                        color: root.theme.muted
                        font.pixelSize: 12
                    }
                    Rectangle {
                        Layout.rightMargin: row.modelData.targets?.length ? 0 : 16
                        implicitWidth: countLabel.implicitWidth + 20
                        implicitHeight: 26
                        radius: 13
                        color: root.theme.hover
                        LabelText {
                            id: countLabel
                            anchors.centerIn: parent
                            color: root.theme.accent
                            text: row.modelData.count ?? ''
                        }
                    }
                    Chip {
                        visible: !!row.modelData.targets?.length
                        Layout.rightMargin: 14
                        text: root.query.trim() ? '测匹配项' : '整组测速'
                        enabled: backend.running && !backend.probeTotal
                        ToolTip.visible: hovered
                        ToolTip.text: '测试 ' + (row.modelData.targets?.length || 0) + ' 个节点到 www.gstatic.com 的延迟'
                        onClicked: backend.probe(row.modelData.targets)
                    }
                }
            }
            Row {
                spacing: 8
                Repeater {
                    model: row.modelData.nodes || []
                    Button {
                        id: tile
                        required property string modelData
                        readonly property var meta: root.info[modelData] || ({})
                        readonly property bool selected: row.group.now === modelData
                        width: (row.width - 8 * (root.columns - 1)) / root.columns
                        height: 70
                        padding: 12
                        Accessible.name: modelData
                        ToolTip.visible: hovered && name.truncated
                        ToolTip.text: modelData
                        onClicked: if (backend.running && row.group.type === 'Selector' && !selected)
                            backend.choose(row.group.name, modelData)
                        background: Rectangle {
                            radius: 9
                            color: tile.selected ? root.theme.selected : tile.hovered ? root.theme.hover : root.theme.surface
                            border.color: tile.selected ? root.theme.accent : root.theme.line
                        }
                        contentItem: ColumnLayout {
                            spacing: 3
                            RowLayout {
                                LabelText {
                                    id: name
                                    text: (tile.selected ? '✓  ' : '') + tile.modelData
                                    Layout.fillWidth: true
                                    font.weight: Font.DemiBold
                                    color: tile.selected ? root.theme.accent : root.theme.ink
                                }
                                Chip {
                                    implicitHeight: 23
                                    horizontalPadding: 6
                                    tone: root.theme.muted
                                    text: '•••'
                                    Accessible.name: '节点详情'
                                    ToolTip.visible: hovered
                                    ToolTip.text: '节点详情'
                                    onClicked: root.showDetails(tile.modelData)
                                }
                            }
                            RowLayout {
                                LabelText {
                                    text: tile.meta.type || '—'
                                    Layout.fillWidth: true
                                    color: root.theme.muted
                                    font.pixelSize: 12
                                }
                                Chip {
                                    visible: !!tile.meta.probeable
                                    readonly property int ms: tile.meta.delay ?? -1
                                    text: root.delayText(ms)
                                    tone: root.tint(ms)
                                    implicitHeight: 23
                                    enabled: backend.running && !backend.probeTotal
                                    ToolTip.visible: hovered
                                    ToolTip.text: '点击测试延迟 · www.gstatic.com'
                                    onClicked: backend.probe([tile.modelData])
                                }
                            }
                        }
                    }
                }
            }
        }
        Column {
            anchors.centerIn: parent
            visible: !root.rowCount
            spacing: 12
            Glyph {
                kind: "proxies"
                ink: root.theme.accent
                implicitWidth: 46
                implicitHeight: 46
                anchors.horizontalCenter: parent.horizontalCenter
            }
            LabelText {
                anchors.horizontalCenter: parent.horizontalCenter
                font.pixelSize: 18
                font.bold: true
                text: root.groups.length ? '没有匹配的节点' : backend.running ? '暂无策略组' : '尚未加载代理'
            }
            LabelText {
                anchors.horizontalCenter: parent.horizontalCenter
                color: root.theme.muted
                text: root.groups.length ? '试试其他名称或协议' : backend.running ? '请刷新节点或检查配置' : '导入订阅并启动内核后，在这里切换节点'
            }
            Button {
                id: primary
                implicitHeight: 38
                horizontalPadding: 20
                palette.buttonText: 'white'
                background: Rectangle {
                    radius: 8
                    color: primary.hovered ? '#0064db' : root.theme.primary
                }
                anchors.horizontalCenter: parent.horizontalCenter
                visible: !backend.running || root.groups.length > 0
                enabled: !backend.busy
                text: root.groups.length ? '清除搜索' : root.actionText
                onClicked: root.groups.length ? search.clear() : root.activate()
            }
        }
    }
}
