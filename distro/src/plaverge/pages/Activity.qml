// Native list views adapted from Clash Verge Rev pages/{connections,rules}.tsx.
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ColumnLayout {
    id: root
    required property QtObject theme
    objectName: rulesPage ? "ruleList" : "sessionList"
    property alias filterText: search.text
    property alias sortIndex: order.currentIndex
    readonly property int resultCount: rows.length
    readonly property string firstLabel: rows[0]?.label || ""
    required property bool rulesPage
    signal activate
    spacing: 12
    readonly property bool connected: backend.running
    readonly property bool needRules: visible && rulesPage && connected
    onNeedRulesChanged: if (needRules)
        backend.loadRules()
    readonly property var sourceRows: !visible ? [] : rulesPage ? backend.rules : backend.sessions
    readonly property string query: search.text.trim().toLowerCase()
    readonly property var rows: {
        const items = sourceRows;
        const result = [];
        for (let i = 0; i < items.length; ++i) {
            const item = items[i];
            if (!item)
                continue;
            const meta = item.metadata || {};
            const label = rulesPage ? item.payload || item.type : meta.host || meta.destinationIP;
            const route = rulesPage ? item.proxy : (item.chains || []).join(' → ');
            const info = rulesPage ? item.type : [meta.network?.toUpperCase(), meta.process, item.rule].filter(Boolean).join('  ·  ');
            if (query && ![label, route, info, meta.destinationIP, meta.destinationPort].join(' ').toLowerCase().includes(query))
                continue;
            result.push({
                number: i + 1,
                label: label || '—',
                info: info || '',
                route: route || '—',
                up: item.upload || 0,
                down: item.download || 0
            });
        }
        if (!rulesPage && order.currentIndex) {
            const key = order.currentIndex === 1 ? 'down' : 'up';
            result.sort((a, b) => b[key] - a[key]);
        }
        return result;
    }
    function bytes(n) {
        const i = n > 0 ? Math.min(4, Math.floor(Math.log(n) / Math.log(1024))) : 0;
        return (n / Math.pow(1024, i)).toFixed(i ? 1 : 0) + [' B', ' KB', ' MB', ' GB', ' TB'][i];
    }
    component LabelText: Text {
        color: root.theme.ink
        font.pixelSize: 14
        textFormat: Text.PlainText
        elide: Text.ElideRight
    }
    component Action: Button {
        id: act
        property bool primary: false
        opacity: enabled ? 1 : 0.55
        horizontalPadding: 16
        implicitHeight: 38
        palette.buttonText: primary ? 'white' : root.theme.accent
        background: Rectangle {
            radius: 8
            color: act.primary ? (act.hovered ? '#005bbe' : root.theme.primary) : (act.hovered ? root.theme.selected : root.theme.surface)
            border.color: act.visualFocus ? root.theme.accent : act.primary ? 'transparent' : root.theme.line
        }
    }
    RowLayout {
        spacing: 10
        ComboBox {
            id: order
            leftPadding: 14
            background: Rectangle {
                radius: 8
                color: root.theme.surface
                border.color: order.hovered || order.visualFocus ? root.theme.accent : root.theme.line
            }
            visible: !root.rulesPage
            model: ['默认排序', '下载量优先', '上传量优先']
            implicitWidth: 132
            implicitHeight: 38
            onActivated: list.positionViewAtBeginning()
        }
        TextField {
            id: search
            Layout.fillWidth: true
            implicitHeight: 38
            leftPadding: 14
            placeholderText: root.rulesPage ? '搜索规则、类型或策略' : '搜索域名、IP、进程或代理链'
            selectByMouse: true
            onTextChanged: list.positionViewAtBeginning()
            Keys.onEscapePressed: clear()
            background: Rectangle {
                color: root.theme.surface
                radius: 8
                border.color: search.activeFocus ? root.theme.accent : root.theme.line
            }
        }
        Action {
            visible: root.rulesPage
            enabled: root.connected && backend.ruleState !== '读取中…'
            text: '刷新规则'
            implicitHeight: 38
            onClicked: backend.loadRules()
        }
    }
    Rectangle {
        color: root.theme.surface
        Layout.fillWidth: true
        Layout.fillHeight: true
        radius: 10
        border.color: root.theme.line
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: 12
            spacing: 6
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: 12
                Layout.rightMargin: 14
                Layout.preferredHeight: 32
                LabelText {
                    Layout.fillWidth: true
                    text: (root.rulesPage ? '匹配规则' : '活动连接') + '  ·  ' + root.rows.length
                    font.bold: true
                }
                LabelText {
                    Layout.preferredWidth: list.width * 0.30
                    text: root.rulesPage ? '策略' : '代理链'
                    color: root.theme.muted
                }
                LabelText {
                    visible: !root.rulesPage
                    Layout.preferredWidth: 104
                    text: '累计流量'
                    horizontalAlignment: Text.AlignRight
                    color: root.theme.muted
                }
            }
            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: root.theme.line
            }
            ListView {
                id: list
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                reuseItems: true
                model: root.rows.length
                ScrollBar.vertical: ScrollBar {}
                delegate: Rectangle {
                    id: row
                    required property int index
                    readonly property var record: root.rows[index] || {}
                    width: list.width
                    height: 62
                    radius: 6
                    color: hover.hovered ? root.theme.hover : index % 2 ? root.theme.inset : root.theme.surface
                    HoverHandler {
                        id: hover
                    }
                    ToolTip.visible: hover.hovered && (target.truncated || route.truncated || info.truncated)
                    ToolTip.delay: 450
                    ToolTip.text: [target.text, info.text, route.text].join('\n').replace(/&/g, '&amp;').replace(/</g, '&lt;')
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        anchors.rightMargin: 14
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 3
                            LabelText {
                                id: target
                                Layout.fillWidth: true
                                text: row.record.label || ''
                                font.weight: Font.DemiBold
                            }
                            LabelText {
                                id: info
                                Layout.fillWidth: true
                                text: (root.rulesPage ? '#' + row.record.number + '   ' : '') + (row.record.info || '')
                                font.pixelSize: 12
                                color: root.theme.muted
                            }
                        }
                        LabelText {
                            id: route
                            Layout.preferredWidth: list.width * 0.30
                            text: row.record.route || ''
                            color: root.theme.accent
                        }
                        ColumnLayout {
                            visible: !root.rulesPage
                            Layout.preferredWidth: 104
                            spacing: 3
                            LabelText {
                                Layout.alignment: Qt.AlignRight
                                text: '↓ ' + root.bytes(row.record.down || 0)
                                color: root.theme.accent
                            }
                            LabelText {
                                Layout.alignment: Qt.AlignRight
                                text: '↑ ' + root.bytes(row.record.up || 0)
                                color: root.theme.success
                            }
                        }
                    }
                }
                ColumnLayout {
                    anchors.centerIn: parent
                    visible: !list.count
                    spacing: 12
                    Glyph {
                        kind: root.rulesPage ? "rules" : "connections"
                        ink: root.theme.accent
                        implicitWidth: 46
                        implicitHeight: 46
                        Layout.alignment: Qt.AlignHCenter
                    }
                    LabelText {
                        Layout.alignment: Qt.AlignHCenter
                        text: !root.connected ? (root.rulesPage ? '启动核心后查看分流规则' : '启动核心后查看实时连接') : root.sourceRows.length ? '没有符合条件的结果' : root.rulesPage ? backend.ruleState || '暂无规则' : backend.stats.count === undefined ? '等待核心返回数据' : '暂无活动连接'
                        color: root.theme.muted
                    }
                    Action {
                        primary: true
                        Layout.alignment: Qt.AlignHCenter
                        visible: !root.connected || !!search.text
                        enabled: !backend.busy
                        text: root.connected ? '清除搜索' : backend.configured || backend.subscription ? '启动核心' : '添加订阅'
                        onClicked: root.connected ? search.clear() : root.activate()
                    }
                }
            }
        }
    }
}
