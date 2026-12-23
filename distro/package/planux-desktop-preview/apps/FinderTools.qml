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
    property var ntfsVolume: null
    property string ntfsState: ""
    readonly property bool ntfsBusy: ntfsState === "checking" || ntfsState === "repairing"
    readonly property bool ntfsPresent: !!ntfsVolume && storage.volumes.some(v =>
        v.id === ntfsVolume.id && v.diskSequence === ntfsVolume.diskSequence)
    readonly property var ntfsCopy: ({
        start: ["检测 NTFS", "检查卷状态、主文件表和日志。可写卷会短暂卸载，检测后尝试重新挂载。请先关闭正在使用该磁盘的文件。"],
        checking: ["正在检测", "请完成系统授权，并保持磁盘连接。检测不会修复文件系统。"],
        clean: ["基础检查通过", "未发现异常卷标记、休眠状态或待处理日志。此检测不包含坏扇区扫描。"],
        dirty: ["卷未正常关闭", "发现 Dirty 标记，基础结构和日志检查通过。修复会卸载此卷、修改 NTFS 元数据并复查，成功后尝试恢复读写。请先备份重要文件，修复期间不要拔出磁盘。"],
        repairing: ["正在修复", "请完成系统授权，并保持磁盘连接。修复后会自动复查。"],
        repaired: ["已修复并恢复读写", "文件系统复查通过。下次断开硬盘前，请先在访达中弹出。"],
        locked: ["硬件写保护", "请检查设备的写保护开关和连接状态。"],
        busy: ["磁盘正在使用中", "请关闭正在访问此卷的文件和终端，再重新检测。不会强制卸载。"],
        hibernated: ["检测到休眠或缓存状态", "请在 Windows 中恢复会话并完全关机，再重新连接硬盘。"],
        journal: ["日志中有未完成的操作", "为保留未写回的数据，未清除日志。请连接 Windows 并使用 chkdsk 检查修复。"],
        windows: ["此卷需要进一步检查", "不支持自动修复此状态。请先备份重要数据，再使用 Windows 的 chkdsk 检查。"],
        unreadable: ["无法验证文件系统", "请检查硬盘连接，备份可读取的数据，再使用 Windows 的 chkdsk 检查。"],
        changed: ["磁盘连接已变化", "请返回列表，确认卷标和设备后重新选择。"],
        protected: ["此卷不支持修复", "仅支持未受系统管理的外接 NTFS 数据分区。"],
        readonly: ["仍为只读", "文件系统检查通过，但系统未能以读写方式挂载。请检查磁盘和写保护状态。"],
        unmounted: ["无法重新挂载", "请返回磁盘列表重新挂载，若仍失败请在 Windows 中检查此卷。"],
        cancelled: ["未完成授权", "授权已取消或磁盘工具不可用。请重新检测。"],
        failed: ["修复未通过复查", "请备份可读取的数据，并使用 Windows 的 chkdsk 继续检查。"]
    })
    readonly property var ntfsDetail: ntfsCopy[!ntfsPresent && !ntfsBusy ? "changed" : ntfsState] || ntfsCopy.failed
    function selectNtfs(volume) {
        ntfsVolume=volume
        ntfsState="start"
    }
    function runNtfs() {
        if (!ntfsPresent || ntfsBusy || storage.busyVolume) return
        if (ntfsState==="dirty") {
            ntfsState="repairing"
            storage.repairNtfs(ntfsVolume.id)
        } else {
            ntfsState="checking"
            storage.checkNtfs(ntfsVolume.id)
        }
    }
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
    width: Math.min(disks ? 704 : 630, parent.width - 24)
    height: Math.min(search || disks ? 430 : 238, parent.height - 24)
    title: disks ? "磁盘与卷" : search ? "搜索当前目录及子目录" : mode === "zip" ? "创建 ZIP 压缩包" : "解压到同名新文件夹"
    function showMode(action) {
        if (!browser || running || ntfsBusy) return
        ntfsVolume=null
        ntfsState=""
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
    closePolicy: ntfsBusy ? Popup.NoAutoClose : Popup.CloseOnEscape | Popup.CloseOnPressOutside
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
        function onNtfsFinished(id,status) {
            if (tools.ntfsVolume?.id !== id) return
            tools.ntfsState=status
            planuxApps.refreshVolumes()
        }
        function onChanged() {
            if (tools.ntfsBusy && !tools.storage.available) tools.ntfsState="changed"
        }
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
            visible: tools.disks && !tools.ntfsVolume
            text: "自动挂载新接入的外接数据卷"
            checked: tools.storage.autoMount
            onToggled: tools.storage.autoMount = checked
        }
        ListView {
            Layout.fillHeight: true
            Layout.fillWidth: true
            clip: true
            visible: tools.search || (tools.disks && !tools.ntfsVolume)
            model: tools.disks ? tools.diskRows : tools.results
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                id: row
                required property var modelData
                width: ListView.view.width
                height: tools.disks ? 78 : 44
                readonly property var volume: tools.disks ? modelData.volume : null
                readonly property var disk: tools.disks ? modelData.disk : null
                readonly property bool protectedVolume: !!volume && !volume.mounted && (!volume.external || !!volume.system)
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
                        visible: !!row.volume?.ntfsTools
                        text: "检测 NTFS"
                        Accessible.name: "检测 NTFS · " + (row.volume?.name || "")
                        onClicked: tools.selectNtfs(row.volume)
                    }
                    Button {
                        visible: !!row.volume && !row.volume.mounted
                        text: row.protectedVolume ? "授权只读挂载" : "挂载并打开"
                        onClicked: tools.storage.openVolume(row.volume.id)
                    }
                    Button {
                        visible: !!row.disk
                        text: row.volume?.ntfsTools ? "空间分析" : "分析磁盘空间"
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
        ColumnLayout {
            visible: !!tools.ntfsVolume
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 14
            spacing: 12
            Label {
                Layout.fillWidth: true
                font.bold: true
                text: tools.ntfsVolume?.name || ""
                textFormat: Text.PlainText
                elide: Text.ElideMiddle
            }
            Label {
                Layout.fillWidth: true
                text: tools.ntfsVolume ? [tools.ntfsVolume.device,"NTFS",Qt.locale().formattedDataSize(tools.ntfsVolume.size)].join(" · ") : ""
                textFormat: Text.PlainText
                opacity: 0.72
            }
            Item { Layout.fillHeight: true }
            Label { text: tools.ntfsDetail[0]; font.pixelSize: 19; font.bold: true }
            Label {
                Layout.fillWidth: true
                text: tools.ntfsDetail[1]
                wrapMode: Text.Wrap
                lineHeight: 1.25
            }
            ProgressBar { visible: tools.ntfsBusy; indeterminate: true; Layout.fillWidth: true }
            Item { Layout.fillHeight: true }
            RowLayout {
                Layout.fillWidth: true
                Button {
                    text: "返回磁盘列表"
                    enabled: !tools.ntfsBusy
                    onClicked: { tools.ntfsVolume=null; tools.ntfsState=""; tools.storage.refresh() }
                }
                Item { Layout.fillWidth: true }
                Button {
                    visible: tools.ntfsPresent && !tools.ntfsBusy && ["start","dirty","cancelled","busy"].includes(tools.ntfsState)
                    enabled: !tools.storage.busyVolume
                    text: tools.ntfsState==="dirty" ? "修复并恢复读写" : "开始检测"
                    highlighted: true
                    onClicked: tools.runNtfs()
                }
            }
        }
        RowLayout {
            visible: !tools.ntfsVolume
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
