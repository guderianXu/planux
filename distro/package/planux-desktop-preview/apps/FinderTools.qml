import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import PlaosDesktop 1.0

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
    readonly property var diskRows: {
        if (!disks) return []
        const volumes = storage.volumes
        const mounted = planuxApps.volumes
        const rows = mounted.map(d => ({disk: d, volume: volumes.find(v => v.mountPoint === d.path)}))
        for (const v of volumes)
            if (!v.mounted || !mounted.some(d => d.path === v.mountPoint))
                rows.push({disk: null, volume: v})
        return rows
    }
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
        if (disks) { storage.refresh(); planuxApps.refreshVolumes() }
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
        function onVolumesChanged() { if (tools.visible && tools.disks) planuxApps.refreshVolumes() }
        function onOpenRequested(path) { if (tools.visible && tools.disks) tools.accept() }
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
        Switch {
            visible: tools.disks
            text: "自动挂载新接入的外接数据卷"
            checked: tools.storage.autoMount
            onToggled: tools.storage.autoMount = checked
        }
        ListView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            visible: tools.search || tools.disks
            model: tools.disks ? tools.diskRows : tools.results
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property var modelData
                width: ListView.view.width
                height: tools.disks ? 78 : 44
                readonly property var volume: tools.disks ? modelData.volume : null
                readonly property var disk: tools.disks ? modelData.disk : null
                readonly property bool protectedVolume: !!volume && !volume.mounted && (!volume.external || volume.system)
                enabled: !tools.disks || !tools.storage.busyVolume
                contentItem: RowLayout {
                    ColumnLayout {
                        Layout.fillWidth: true
                        Label {
                            Layout.fillWidth: true
                            text: !tools.disks ? String(row.modelData) : row.volume
                                ? [row.volume.name, row.volume.os, row.volume.kind, row.volume.device].filter(Boolean).join(" · ")
                                : row.disk.path
                            textFormat: Text.PlainText
                            elide: Text.ElideMiddle
                        }
                        Label {
                            Layout.fillWidth: true
                            visible: tools.disks
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            opacity: 0.75
                            text: row.disk ? row.disk.type + " · " + row.disk.space + (row.disk.readOnly ? " · 只读" : "")
                                : row.volume ? row.volume.fileSystem + " · " + Qt.locale().formattedDataSize(row.volume.size)
                                    + (row.volume.mounted ? " · 已挂载" : " · 未挂载") : ""
                        }
                        ProgressBar { visible: !!row.disk; Layout.fillWidth: true; value: row.disk ? row.disk.used : 0 }
                    }
                    Button {
                        visible: !!row.volume && !row.volume.mounted
                        text: row.protectedVolume ? "授权只读挂载" : "挂载并打开"
                        onClicked: tools.storage.openVolume(row.volume.id)
                    }
                    Button {
                        visible: !!row.disk
                        text: "分析磁盘空间"
                        onClicked: planuxApps.openCleaner(row.disk.path)
                    }
                    Button {
                        visible: !!row.volume && !!row.volume.canEject
                        enabled: tools.storage.busyVolume === ""
                        text: row.volume && !row.volume.external ? "卸载" : "弹出"
                        onClicked: tools.storage.ejectVolume(row.volume.id)
                    }
                }
                onClicked: {
                    if (row.volume) {
                        if (!row.protectedVolume) tools.storage.openVolume(row.volume.id)
                        return
                    }
                    if (tools.disks) tools.browser.setPath(row.disk.path)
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
                onClicked: {
                    if (tools.disks) { tools.storage.refresh(); planuxApps.refreshVolumes() }
                    else tools.run()
                }
            }
        }
    }
}
