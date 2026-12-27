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
    property bool initialized: false
    onGroupsChanged: {
        if (!groups.length) { initialized = false; return }
        if (!initialized || (opened.length && !groups.some(g => opened.includes(g.name)))) {
            const first = groups.find(g => g.name !== "GLOBAL" && g.type === "Selector") ||
                          groups.find(g => g.name !== "GLOBAL") || groups[0]
            opened = [first.name]
            initialized = true
        }
    }
    property var collapsedMatches: []
    onQueryChanged: collapsedMatches = []
    readonly property int columns: Math.max(2, Math.min(5, Math.floor(view.width / 312)))
    readonly property int rowCount: rows.length
    readonly property var groups: {
        const all = backend.groups
        if (backend.mode === "global") return all.filter(g => g.name === "GLOBAL").concat(all.filter(g => g.name !== "GLOBAL"))
        return all.length > 1 ? all.filter(g => g.name !== "GLOBAL") : all
    }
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
    spacing: 8
    property string selectedName: ''
    readonly property var detail: info[selectedName] || ({})
    function showDetails(n: string) {
        selectedName = n;
        details.open();
    }
    function delayText(ms) {
        return ms === -3 ? '检测中…' : ms === -2 ? '失败' : ms < 0 ? '检测' : ms === 0 ? '超时' : ms + ' ms';
    }
    function tint(ms) {
        return ms === -1 || ms === -3 ? theme.accent : ms <= 0 || ms > 300 ? theme.error : ms > 100 ? theme.warning : theme.success;
    }
    component Tag: Rectangle {
        id: tag
        required property string label
        property color ink: root.theme.ink
        implicitHeight: 18
        implicitWidth: caption.implicitWidth + 10
        color: "transparent"
        border.color: Qt.alpha(ink, 0.36)
        radius: 4
        LabelText { id: caption; anchors.centerIn: parent; text: tag.label; color: tag.ink; font.pixelSize: 11 }
    }
    component IconAction: ToolButton {
        id: action
        required property string glyph
        required property string description
        implicitHeight: 34
        implicitWidth: 34
        padding: 7
        hoverEnabled: true
        Accessible.name: description
        ToolTip.visible: hovered
        ToolTip.delay: 400
        ToolTip.text: description
        background: Rectangle { radius: 7; color: action.hovered || action.visualFocus ? root.theme.selected : "transparent" }
        contentItem: Glyph { kind: action.glyph; ink: action.enabled ? root.theme.ink : root.theme.muted }
    }
    function locate(group) {
        if (!group.now) return
        if (query.trim()) search.clear()
        if (!opened.includes(group.name)) opened = opened.concat([group.name])
        Qt.callLater(() => {
            const i = rows.findIndex(r => r.g.name === group.name && r.nodes && r.nodes.includes(group.now))
            if (i >= 0) view.positionViewAtIndex(i, ListView.Contain)
        })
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
                    text: backend.latency[root.selectedName] === -3 ? '检测中…' : '检测延迟'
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
            height: header ? 78 : 67
            Rectangle {
                visible: row.header
                width: parent.width
                height: 69
                radius: 9
                color: head.hovered ? root.theme.hover : root.theme.surface
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 10
                    spacing: 5
                    Button {
                        id: head
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        padding: 0
                        Accessible.name: row.group.name
                        onClicked: {
                            const n = row.group.name
                            if (search.text.trim())
                                root.collapsedMatches = row.modelData.expanded ? root.collapsedMatches.concat([n]) : root.collapsedMatches.filter(x => x !== n)
                            else
                                root.opened = row.modelData.expanded ? root.opened.filter(x => x !== n) : root.opened.concat([n])
                        }
                        background: Rectangle { color: "transparent"; border.color: head.visualFocus ? root.theme.accent : "transparent" }
                        contentItem: ColumnLayout {
                            spacing: 5
                            Item { Layout.fillHeight: true }
                            LabelText { text: row.group.name; font.bold: true; font.pixelSize: 17; Layout.fillWidth: true }
                            RowLayout {
                                spacing: 8
                                Tag { label: row.group.type; ink: root.theme.accent }
                                LabelText { text: row.group.now || "—"; color: root.theme.muted; Layout.fillWidth: true }
                            }
                            Item { Layout.fillHeight: true }
                        }
                    }
                    IconAction {
                        glyph: "target"
                        description: "定位当前节点"
                        enabled: !!row.group.now
                        onClicked: root.locate(row.group)
                    }
                    IconAction {
                        glyph: "gauge"
                        description: "检测组内 " + (row.modelData.targets?.length || 0) + " 个节点"
                        enabled: !!row.modelData.targets?.length && !backend.probeTotal
                        onClicked: backend.probe(row.modelData.targets)
                    }
                    IconAction {
                        glyph: "fold"
                        description: row.modelData.expanded ? "收起分组" : "展开分组"
                        rotation: row.modelData.expanded ? 90 : -90
                        onClicked: head.clicked()
                    }
                }
            }
            Row {
                x: 5
                spacing: 8
                Repeater {
                    model: row.modelData.nodes || []
                    Rectangle {
                        id: tile
                        required property string modelData
                        readonly property var meta: root.info[modelData] || ({})
                        readonly property bool selected: row.group.now === modelData
                        readonly property int ms: backend.latency[modelData] ?? meta.delay ?? -1
                        readonly property bool over: pointer.hovered || latencyButton.visualFocus
                        width: (row.width - 10 - 8 * (root.columns - 1)) / root.columns
                        height: 58
                        radius: 7
                        color: selected ? root.theme.selected : over ? root.theme.hover : root.theme.surface
                        border.color: choose.visualFocus ? root.theme.accent : "transparent"
                        HoverHandler { id: pointer }
                        Rectangle {
                            visible: tile.selected
                            width: 7; height: parent.height; radius: 6; color: root.theme.primary
                            Rectangle { anchors.right: parent.right; height: parent.height; width: 4; color: tile.color }
                        }
                        RowLayout {
                            anchors.fill: parent
                            anchors.leftMargin: 15
                            anchors.rightMargin: 6
                            spacing: 2
                            Button {
                                id: choose
                                Layout.fillHeight: true
                                Layout.fillWidth: true
                                Layout.minimumWidth: 40
                                padding: 0
                                Accessible.name: tile.modelData
                                Accessible.description: tile.selected ? "当前节点" : "切换节点"
                                ToolTip.visible: hovered && name.truncated
                                ToolTip.text: tile.modelData
                                background: Item {}
                                onClicked: {
                                    if (backend.running && row.group.type === "Selector" && !tile.selected)
                                        backend.choose(row.group.name, tile.modelData)
                                    else root.showDetails(tile.modelData)
                                }
                                contentItem: ColumnLayout {
                                    spacing: 3
                                    Item { Layout.fillHeight: true }
                                    LabelText { id: name; text: tile.modelData; font.pixelSize: 15; Layout.fillWidth: true; Layout.minimumWidth: 0 }
                                    RowLayout {
                                        spacing: 5
                                        Tag { label: tile.meta.type || "—" }
                                        Tag { visible: tile.meta.udp === true; label: "UDP" }
                                    }
                                    Item { Layout.fillHeight: true }
                                }
                            }
                            ToolButton {
                                id: more
                                Layout.preferredWidth: 25
                                Layout.preferredHeight: 34
                                opacity: tile.over || visualFocus || !tile.meta.probeable ? 1 : 0
                                text: "···"
                                Accessible.name: "节点详情"
                                ToolTip.visible: hovered
                                ToolTip.text: "节点详情"
                                onClicked: root.showDetails(tile.modelData)
                            }
                            Button {
                                id: latencyButton
                                objectName: "probe:" + tile.modelData
                                Layout.preferredWidth: 68
                                Layout.fillHeight: true
                                padding: 0
                                visible: !!tile.meta.probeable || tile.selected
                                enabled: !!tile.meta.probeable && !backend.probeTotal
                                Accessible.name: "检测延迟 " + tile.modelData
                                hoverEnabled: true
                                ToolTip.visible: hovered
                                ToolTip.delay: 400
                                ToolTip.text: "检测到 www.gstatic.com 的延迟，超时 5 秒"
                                onClicked: backend.probe([tile.modelData])
                                background: Rectangle { color: "transparent"; radius: 6; border.color: latencyButton.visualFocus ? root.theme.accent : "transparent" }
                                contentItem: Item {
                                    Glyph {
                                        visible: tile.selected && tile.ms === -1 && (!tile.over || !tile.meta.probeable)
                                        anchors.right: parent.right
                                        anchors.rightMargin: 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        width: 17; height: 17
                                        kind: "selected"; ink: root.theme.accent
                                    }
                                    LabelText {
                                        visible: !!tile.meta.probeable && (tile.ms !== -1 || tile.over)
                                        text: root.delayText(tile.ms)
                                        color: root.tint(tile.ms)
                                        anchors.right: parent.right
                                        anchors.rightMargin: 6
                                        anchors.verticalCenter: parent.verticalCenter
                                        font.pixelSize: 14
                                    }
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
