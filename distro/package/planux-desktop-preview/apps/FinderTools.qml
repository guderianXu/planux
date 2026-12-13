import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MacosDesktop 1.0

Dialog {
    id: tools
    required property var browser
    required property var storage
    property string mode: ""
    property var job: null
    property var targets: []
    property var results: []
    property string message: ""
    readonly property bool running: !!job && job.busy
    readonly property bool disks: mode === "volumes"
    readonly property bool search: mode === "search"
    modal: true
    anchors.centerIn: parent
    width: Math.min(630, parent.width - 24)
    height: Math.min(search || disks ? 430 : 238, parent.height - 24)
    title: disks ? "磁盘与卷" : search ? "搜索当前目录及子目录" : mode === "zip" ? "创建 ZIP 压缩包" : "解压到同名新文件夹"
    function showMode(action) {
        if (!browser || running) return
        if (!job) job = planuxApps.createJob(tools)
        mode = action
        results = []
        targets = search ? [browser.currentPath] : browser.selectedPaths
        message = search ? "按文件名搜索，最多显示 500 个结果" : disks ? "" : "如遇重名会自动编号，保留已有文件"
        field.text = mode === "zip" ? (targets.length === 1 ? targets[0].split("/").pop() : "归档") + ".zip" : ""
        if (disks) planuxApps.refreshVolumes()
        open()
        if (field.visible) { field.forceActiveFocus(); field.selectAll() }
    }
    function run() {
        if (!execute.enabled) return
        results = []
        message = search ? "正在搜索…" : "正在处理…"
        job.start(mode, targets, field.text.trim(), browser.showHidden)
    }
    onRejected: if (job) job.cancel()
    Connections {
        target: tools.job
        function onFinished() {
            if (!tools.visible) return
            const data = tools.job.result
            if (data.error) { tools.message = data.error; return }
            if (tools.search) {
                tools.results = data.paths
                tools.message = data.limited ? "已显示前 500 项，请缩小搜索范围" : "找到 " + data.paths.length + " 项"
            } else {
                tools.browser.revealPath(data.path)
                tools.accept()
            }
        }
    }
    Connections {
        target: tools.storage
        function onChanged() { if (tools.visible && tools.disks) planuxApps.refreshVolumes() }
    }
    contentItem: ColumnLayout {
        Label {
            Layout.fillWidth: true
            visible: !tools.disks
            text: tools.targets.length > 1 ? "已选 " + tools.targets.length + " 项" : tools.targets[0] || ""
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
        }
        TextField {
            id: field
            visible: tools.search || tools.mode === "zip"
            Layout.fillWidth: true
            enabled: !tools.running
            placeholderText: tools.search ? "输入文件名的一部分" : "压缩包名称"
            onAccepted: tools.run()
        }
        ListView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            visible: tools.search || tools.disks
            model: tools.disks ? planuxApps.volumes : tools.results
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property var modelData
                width: ListView.view.width
                height: tools.disks ? 72 : 44
                property var volume: tools.disks ? tools.storage.volumes.find(v => v.mountPoint === modelData.path) : null
                contentItem: RowLayout {
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            text: tools.disks ? row.modelData.path + "   " + row.modelData.type + " · " + row.modelData.space + (row.modelData.readOnly ? " · 只读" : "") : String(row.modelData)
                            textFormat: Text.PlainText
                            elide: Text.ElideMiddle
                        }
                        ProgressBar { visible: tools.disks; Layout.fillWidth: true; value: row.modelData.used || 0 }
                    }
                    Button {
                        visible: tools.disks
                        text: "分析磁盘空间"
                        onClicked: planuxApps.openCleaner(row.modelData.path)
                    }
                    Button {
                        visible: !!row.volume && row.volume.canEject
                        enabled: tools.storage.busyVolume === ""
                        text: "弹出"
                        onClicked: tools.storage.ejectVolume(row.volume.id)
                    }
                }
                onClicked: {
                    if (tools.disks) tools.browser.setPath(modelData.path)
                    else tools.browser.revealPath(modelData)
                    tools.accept()
                }
            }
        }
        RowLayout {
            Label {
                Layout.fillWidth: true
                text: tools.disks ? tools.storage.errorMessage || "点击卷以打开" : tools.message
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
                ToolTip.visible: hover.hovered && truncated
                ToolTip.text: text
                HoverHandler { id: hover }
            }
            Button { text: tools.running ? "取消任务" : "关闭"; onClicked: tools.running ? tools.job.cancel() : tools.reject() }
            Button {
                id: execute
                text: tools.disks ? "刷新" : tools.search ? "搜索" : tools.mode === "zip" ? "压缩" : "解压"
                enabled: !tools.running && (!field.visible || !!field.text.trim())
                onClicked: tools.disks ? planuxApps.refreshVolumes() : tools.run()
            }
        }
    }
}
