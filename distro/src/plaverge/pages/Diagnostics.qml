import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: root
    required property var theme
    color: theme.surface
    radius: 10
    readonly property var names: visible ?
        Object.keys(backend.nodeInfo).filter(n => backend.nodeInfo[n].probeable) : []
    readonly property var filtered: names.filter(n => n.toLowerCase().includes(query.text.trim().toLowerCase()))
    readonly property bool probing: backend.probeTotal > 0
    component LabelText: Text {
        color: root.theme.ink
        elide: Text.ElideRight
        textFormat: Text.PlainText
        font.pixelSize: 14
    }
    component Action: Button {
        id: btn
        horizontalPadding: 15
        implicitHeight: 34
        opacity: enabled ? 1 : 0.45
        background: Rectangle { radius: 7; color: btn.hovered || btn.visualFocus ? root.theme.selected : root.theme.hover }
        contentItem: LabelText { text: btn.text; color: root.theme.accent; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 18
        spacing: 14
        RowLayout {
            spacing: 12
            LabelText {
                text: "节点延迟"
                font.bold: true
                font.pixelSize: 17
            }
            Item { Layout.fillWidth: true }
            TextField {
                id: query
                objectName: "diagnosticFilter"
                Layout.preferredWidth: 185
                placeholderText: "搜索节点"
                color: root.theme.ink
                background: Rectangle { radius: 6; color: root.theme.inset; border.color: query.activeFocus ? root.theme.accent : root.theme.line }
            }
            Action {
                text: root.probing ? "取消测试" : "全部测试"
                enabled: root.probing || (backend.running && !backend.busy && root.filtered.length > 0)
                onClicked: {
                    if (root.probing) backend.cancelProbe()
                    else backend.probe(root.filtered)
                }
            }
        }
        LabelText {
            Layout.fillWidth: true
            color: root.theme.muted
            font.pixelSize: 13
            text: root.probing ? "测试进度  " + backend.probeDone + " / " + backend.probeTotal :
                "通过节点访问 www.gstatic.com 测量延迟 · " + root.filtered.length + " 个节点"
        }
        ListView {
            id: list
            objectName: "diagnosticList"
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            model: root.filtered
            onModelChanged: positionViewAtBeginning()
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                width: list.width
                height: 50
                readonly property var node: backend.nodeInfo[modelData]
                readonly property int ms: backend.latency[modelData] ?? node?.delay ?? -1
                Rectangle { height: 1; width: parent.width; color: root.theme.line }
                RowLayout {
                    anchors.fill: parent
                    anchors.rightMargin: 12
                    spacing: 18
                    LabelText { Layout.fillWidth: true; text: modelData }
                    LabelText { text: node?.type ?? ""; color: root.theme.muted }
                    LabelText {
                        text: ms === -3 ? "检测中…" : ms === -1 ? "未测试" : ms === -2 ? "失败" : ms === 0 ? "超时" : ms + " ms"
                        color: ms === -3 ? root.theme.accent : ms === -1 ? root.theme.muted : ms <= 0 ? root.theme.error : ms < 150 ? root.theme.success : root.theme.warning
                    }
                    Action {
                        text: "测试"
                        enabled: backend.running && !backend.busy && !root.probing
                        onClicked: backend.probe([modelData])
                    }
                }
            }
            LabelText {
                anchors.centerIn: parent
                visible: list.count === 0
                color: root.theme.muted
                text: !backend.running ? "启动核心后可测试节点延迟" : "没有匹配的节点"
            }
        }
    }
}
