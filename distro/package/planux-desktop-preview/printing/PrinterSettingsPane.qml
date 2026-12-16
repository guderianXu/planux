import QtQuick
import QtQuick.Layouts
import QtQuick.Controls as Controls
import MacosDesktop 1.0

Flickable {
    id: pane
    objectName: "printerSettingsPane"
    anchors.fill: parent
    anchors.leftMargin: SettingsLayout.contentLeft
    anchors.rightMargin: SettingsLayout.contentRight
    anchors.topMargin: SettingsLayout.contentTop
    clip: true
    contentWidth: width
    contentHeight: body.implicitHeight + 24
    boundsBehavior: Flickable.StopAtBounds
    readonly property var service: planuxPrinting
    readonly property var state: service.state
    readonly property bool online: state.running === true
    property bool adding: false
    property string pending: ""
    property string targetName: ""
    function refresh() { if (visible && !service.busy) service.request("list", {}) }
    function confirm(action, name) {
        pending = action
        targetName = name
    }
    Component.onCompleted: refresh()
    onVisibleChanged: if (service) refresh()
    Connections {
        target: pane.service
        function onChanged() {
            if (!pane.service.busy && pane.adding && pane.pending === "add") {
                if (pane.service.message === "操作已完成" && (pane.state.printers || []).some(p => p.name === queueName.text.trim())) {
                    pane.adding = false
                    queueName.clear()
                    address.clear()
                }
                pane.pending = ""
            }
        }
    }
    Timer {
        interval: 6000
        repeat: true
        running: pane.visible && pane.online && !pane.adding && !pane.pending
            && (pane.state.jobs || []).length > 0 && !pane.service.busy
        onTriggered: pane.refresh()
    }
    component Label: Text {
        color: ThemeTokens.textStrong
        textFormat: Text.PlainText
        font.pixelSize: 13
        elide: Text.ElideRight
    }
    component Hint: Label {
        color: ThemeTokens.mutedText
        font.pixelSize: 12
        wrapMode: Text.Wrap
    }
    component ActionButton: Controls.Button {
        enabled: !pane.service.busy
        implicitHeight: 28
        horizontalPadding: 12
        contentItem: Label {
            text: parent.text
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
        background: Rectangle {
            radius: 7
            color: parent.down || parent.hovered ? ThemeTokens.surfacePressed : ThemeTokens.windowBackground
            border.color: parent.visualFocus ? ThemeTokens.accent : "#32878787"
        }
    }
    component Card: Rectangle {
        default property alias rows: layout.data
        width: body.width
        implicitHeight: layout.implicitHeight + 24
        radius: SettingsLayout.groupRadius
        color: SettingsLayout.groupColor
        ColumnLayout { id: layout; x: 14; y: 12; width: parent.width - 28; spacing: 9 }
    }

    Column {
        id: body
        width: pane.width
        spacing: 12
        Card {
            RowLayout {
                Layout.fillWidth: true
                Rectangle {
                    width: 9; height: 9; radius: 5
                    color: pane.online ? "#35b86f" : "#999999"
                }
                Label {
                    Layout.fillWidth: true
                    text: pane.service.busy ? "正在处理…" : pane.online ? "打印服务已启动" :
                        pane.state.running === false ? "打印服务未启动" : "尚未连接打印服务"
                }
                ActionButton { text: "刷新"; onClicked: pane.refresh() }
                ActionButton {
                    visible: pane.state.running === false
                    text: "启动服务"; onClicked: pane.service.request("start", {})
                }
            }
            Hint { Layout.fillWidth: true; visible: !!text; text: pane.service.message }
        }
        RowLayout {
            width: parent.width
            Label { text: "打印机"; font.bold: true; Layout.fillWidth: true }
            ActionButton {
                text: pane.adding ? "收起" : "添加打印机…"
                visible: pane.online
                onClicked: {
                    pane.adding = !pane.adding
                    pane.pending = ""
                    if (pane.adding) pane.service.request("drivers", {})
                }
            }
        }
        Card {
            visible: pane.adding && pane.online
            RowLayout {
                Layout.fillWidth: true
                Controls.TextField {
                    id: queueName
                    Layout.fillWidth: true
                    placeholderText: "队列名称，例如 Office_1"
                    maximumLength: 127
                }
                ActionButton { text: "搜索设备"; onClicked: pane.service.request("discover", {}) }
            }
            Controls.ComboBox {
                Layout.fillWidth: true
                model: pane.state.devices || []
                visible: count > 0
                onActivated: address.text = currentText
            }
            Controls.TextField {
                id: address
                Layout.fillWidth: true
                placeholderText: "ipp://打印机地址/ipp/print"
                maximumLength: 512
            }
            Controls.ComboBox {
                id: driver
                Layout.fillWidth: true
                model: pane.state.drivers || [{id: "everywhere", label: "IPP Everywhere · 免驱动"}]
                textRole: "label"
                valueRole: "id"
            }
            Hint { Layout.fillWidth: true; text: "支持 IPP、IPPS、USB、Socket 和 LPD。搜索设备及添加队列需要管理员授权。" }
            ActionButton {
                text: "添加"
                Layout.alignment: Qt.AlignRight
                enabled: !pane.service.busy && !!queueName.text.trim() && !!address.text.trim() && !!driver.currentValue
                onClicked: {
                    pane.pending = "add"
                    pane.service.request("add", {name: queueName.text.trim(), uri: address.text.trim(), driver: driver.currentValue})
                }
            }
        }
        Card {
            visible: pane.online && !(pane.state.printers || []).length && !pane.adding
            Label { text: "尚未添加打印机" }
            Hint { Layout.fillWidth: true; text: "添加网络打印机，或搜索已连接到本机的设备。" }
        }
        Repeater {
            model: pane.state.printers || []
            delegate: Card {
                required property var modelData
                id: printer
                RowLayout {
                    Layout.fillWidth: true
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label { Layout.fillWidth: true; text: printer.modelData.name; font.bold: true }
                        Hint { text: printer.modelData.status + (pane.state.defaultName === printer.modelData.name ? " · 默认" : "") }
                    }
                    ActionButton {
                        visible: pane.state.defaultName !== printer.modelData.name
                        text: "设为默认"
                        onClicked: pane.service.request("default", {name: printer.modelData.name})
                    }
                    ActionButton { text: "移除…"; onClicked: pane.confirm("remove", printer.modelData.name) }
                }
            }
        }
        Label { text: "打印队列"; font.bold: true; visible: pane.online }
        Card {
            visible: pane.online && !(pane.state.jobs || []).length
            Hint { text: "没有等待中的打印任务" }
        }
        Repeater {
            model: pane.state.jobs || []
            delegate: Card {
                id: job
                required property var modelData
                RowLayout {
                    Layout.fillWidth: true
                    Label { Layout.fillWidth: true; text: job.modelData.id + " · " + job.modelData.owner }
                    ActionButton { text: "取消任务…"; onClicked: pane.confirm("cancel", job.modelData.id) }
                }
            }
        }
        Card {
            visible: pane.pending === "remove" || pane.pending === "cancel"
            onVisibleChanged: if (visible) Qt.callLater(() => pane.contentY = Math.max(0, pane.contentHeight - pane.height))
            Hint {
                Layout.fillWidth: true
                text: pane.pending === "remove" ? "移除 “" + pane.targetName + "”？未完成的任务可能丢失。"
                    : "取消打印任务 “" + pane.targetName + "”？"
            }
            RowLayout {
                ActionButton { text: "返回"; onClicked: pane.pending = "" }
                ActionButton {
                    text: pane.pending === "remove" ? "确认移除" : "确认取消任务"
                    onClicked: {
                        pane.service.request(pane.pending, {name: pane.targetName, id: pane.targetName})
                        pane.pending = ""
                    }
                }
            }
        }
    }
}
