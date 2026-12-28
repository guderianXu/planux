import "pages"
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Native

ApplicationWindow {
    id: win
    visible: !testing && !(silentStartup && Qt.application.arguments.indexOf("--autostart") >= 0)
    title: "PlaVerge"
    width: 1060
    height: 716
    minimumWidth: 800
    minimumHeight: 620
    property alias themeMode: prefs.themeMode
    property alias keepRunning: prefs.background
    readonly property bool dark: ui.dark
    Theme { id: ui; mode: win.themeMode }
    color: ui.canvas
    font.pixelSize: 14
    palette.window: ui.surface
    palette.windowText: ink
    palette.text: ink
    palette.placeholderText: muted
    palette.base: ui.surface
    palette.button: ui.surface
    palette.buttonText: ink
    palette.highlight: ui.primary
    palette.highlightedText: "white"
    palette.mid: ui.line
    palette.light: ui.hover
    palette.dark: ui.line
    palette.toolTipBase: ui.surface
    palette.toolTipText: ink
    readonly property color ink: ui.ink
    readonly property color muted: ui.muted
    readonly property color blue: ui.accent
    readonly property bool live: backend.running
    readonly property bool canChangeTun: backend.tunAvailable && !backend.busy && !backend.recovering && (!live || !!backend.version)
    readonly property bool fresh: !live && !backend.configured && !backend.subscription
    readonly property var pages: ["首页", "代理", "订阅", "连接", "规则", "设置", "日志", "测试"]
    readonly property var icons: ["home", "proxies", "profiles", "connections", "rules", "settings", "logs", "tests"]
    readonly property var modes: ["rule", "global", "direct"]
    property int page: 0
    property alias compactSidebar: prefs.compact
    property alias trayAction: prefs.trayAction
    property alias silentStartup: prefs.silentStartup
    Component.onCompleted: if (!testing && prefs.startPage >= 0 && prefs.startPage < pages.length) page = prefs.startPage
    onClosing: function(event) {
        if (prefs.background && backend.backgroundAvailable && (live || backend.busy || backend.recovering)) {
            event.accepted = false
            win.hide()
        }
    }
    function activateCore() {
        if (fresh)
            page = 2;
        else
            backend.toggle();
    }
    property bool systemMenuReady: false
    readonly property var systemMenus: [
        {
            label: "PlaVerge",
            items: [
                {
                    label: "退出",
                    run: () => backend.quitApplication()
                }
            ]
        },
        {
            label: "连接",
            items: [
                {
                    label: power.text,
                    enabled: power.enabled,
                    run: () => win.activateCore()
                },
                {
                    label: "刷新节点",
                    enabled: live,
                    run: () => backend.reload()
                }
            ]
        }
    ]
    component Txt: Text {
        color: win.ink
        font.pixelSize: 14
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component Card: Rectangle {
        radius: 8
        color: ui.surface
        border.color: ui.dark ? ui.line : "transparent"
        Layout.fillWidth: true
    }
    component Act: Button {
        id: btn
        property bool white: false
        property bool soft: false
        horizontalPadding: 19
        implicitHeight: 40
        opacity: enabled ? 1 : 0.52
        contentItem: Txt {
            text: btn.text
            font.bold: true
            horizontalAlignment: Text.AlignHCenter
            color: btn.white || btn.soft ? win.blue : "white"
        }
        background: Rectangle {
            radius: 10
            color: btn.down ? (btn.white || btn.soft ? ui.selected : "#154699") : btn.white || btn.soft ? (btn.hovered ? "#dae8ff" : btn.white ? ui.surface : ui.hover) : btn.hovered ? "#194dc9" : ui.primary
        }
    }
    DesktopSettings {
        id: prefs
        category: "HomeCards"
        property int flags: 127
        property bool compact: false
        property int themeMode: 0
        property bool background: true
        property bool silentStartup: false
        property int trayAction: 0
        property int startPage: 0
        property int shellType: Qt.platform.os === "windows" ? 0 : 2
    }
    function showNotice(message) {
        toastLabel.text = message
        toast.open()
        toastTimer.restart()
    }
    Connections {
        target: backend
        function onNoticeChanged() { win.showNotice(backend.notice) }
        property string previous: ""
        function onChanged() {
            const message = backend.status
            if (message === previous) return
            previous = message
            if (message && !backend.busy && !message.startsWith("运行中") && !message.startsWith("正在") &&
                    !message.startsWith("已") && message !== "尚未启动") win.showNotice(message)
        }
    }
    Connections {
        target: typeof planuxFinder === "undefined" ? null : planuxFinder
        function onFinished(accepted, folderOnly) {
            if (!accepted) win.showNotice(planuxFinder.notice)
        }
    }
    function openDirectory(key) {
        if (typeof planuxFinder !== "undefined") planuxFinder.openFolder(backend.directory(key))
        else backend.openDirectory(key)
    }
    Popup {
        id: toast
        objectName: "noticeToast"
        parent: Overlay.overlay
        x: (parent.width - width) / 2
        y: parent.height - height - 22
        padding: 12
        focus: false
        background: Rectangle { color: ui.ink; radius: 8 }
        contentItem: Txt { id: toastLabel; color: ui.surface }
        Timer { id: toastTimer; interval: 2700; onTriggered: toast.close() }
    }
    Native.FileDialog {
        id: saveBackup
        title: "保存本地备份（含明文节点和订阅凭据）"
        fileMode: Native.FileDialog.SaveFile
        nameFilters: ["PlaVerge (*.json)"]
        defaultSuffix: "json"
        onAccepted: {
            const uiPrefs = { flags:prefs.flags, compact:prefs.compact, themeMode:prefs.themeMode, background:prefs.background,
                              trayAction:prefs.trayAction, startPage:prefs.startPage, shellType:prefs.shellType }
            win.showNotice(backend.backup(selectedFile,uiPrefs) ? "备份已保存，请妥善保管" : "备份失败，请检查订阅和保存位置")
        }
    }
    Native.FileDialog {
        id: importBackup
        title: "恢复可信备份，合并订阅并应用设置"
        nameFilters: ["PlaVerge (*.json)"]
        onAccepted: {
            const restored = backend.restore(selectedFile)
            if (!restored.restored) {
                win.showNotice("恢复失败，请检查文件格式、权限和核心状态")
                return
            }
            const maximum = { flags:127, themeMode:2, trayAction:1, startPage:7, shellType:2 }
            for (let key of Object.keys(maximum)) {
                const v = restored[key]
                if (Number.isInteger(v) && v >= (key === "flags" ? 1 : 0) && v <= maximum[key]) prefs[key] = v
            }
            for (let key of ["compact", "background"])
                if (typeof restored[key] === "boolean") prefs[key] = restored[key]
            win.showNotice(restored.saved ? "已合并订阅并恢复设置" : "已合并订阅，部分设置未能保存")
        }
    }
    Native.FileDialog {
        id: exportReport
        title: "导出诊断信息"
        fileMode: Native.FileDialog.SaveFile
        nameFilters: ["文本文件 (*.txt)"]
        defaultSuffix: "txt"
        onAccepted: win.showNotice(backend.exportDiagnostics(selectedFile) ? "已导出诊断信息" : "导出失败")
    }
    Popup {
        id: viewer
        objectName: "runtimeViewer"
        parent: Overlay.overlay
        anchors.centerIn: parent
        width: Math.min(win.width - 64, 790)
        height: Math.min(win.height - 70, 620)
        padding: 20
        modal: true
        property bool report: false
        function display(diagnostics) {
            report = diagnostics
            viewerText.text = report ? backend.diagnostics() : backend.runtimeYaml()
            viewerText.cursorPosition = 0
            open()
        }
        onClosed: viewerText.text = ""
        background: Rectangle { color: ui.surface; border.color: ui.line; radius: 12 }
        contentItem: ColumnLayout {
            spacing: 12
            RowLayout {
                Txt { text: viewer.report ? "诊断信息" : win.live ? "运行配置" : "启动配置预览"; font.bold: true; font.pixelSize: 18; Layout.fillWidth: true }
                Small { text: "复制"; enabled: !!viewerText.text; onClicked: backend.copyText(viewerText.text) }
                Small { text: "导出"; visible: viewer.report; onClicked: exportReport.open() }
                Small { text: "关闭"; onClicked: viewer.close() }
            }
            Txt {
                text: viewer.report ? "不含日志、订阅地址和节点详情" : "已省略节点凭据和控制密钥，仍包含服务器地址与规则。"
                color: win.muted
            }
            ScrollView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                TextArea {
                    id: viewerText
                    textFormat: TextEdit.PlainText
                    readOnly: true
                    selectByMouse: true
                    wrapMode: TextEdit.Wrap
                    placeholderText: "未能读取当前配置"
                    color: win.ink
                    font.pixelSize: 14
                    padding: 14
                    background: Rectangle { color: ui.inset; radius: 8 }
                }
            }
        }
    }
    readonly property var cardNames: ["当前订阅", "当前代理", "网络设置", "代理模式", "流量统计", "内核信息", "系统信息"]
    component Toggle: Switch {
        id: control
        padding: 4
        indicator: Rectangle {
            implicitWidth: 42
            implicitHeight: 26
            x: control.leftPadding
            y: (control.height - height) / 2
            radius: 13
            color: control.checked ? ui.primary : (ui.dark ? "#596374" : "#babfc9")
            opacity: control.enabled ? 1 : 0.45
            border.color: control.visualFocus ? win.ink : 'transparent'
            Rectangle {
                width: 22
                height: 22
                y: 2
                radius: 11
                x: control.checked ? 18 : 2
                Behavior on x {
                    NumberAnimation {
                        duration: 120
                    }
                }
                color: 'white'
            }
        }
    }
    component HeaderAction: ToolButton {
        id: tool
        required property string glyph
        implicitHeight: 34
        implicitWidth: 34
        padding: 6
        opacity: enabled ? 1 : 0.45
        Accessible.name: text
        ToolTip.visible: hovered
        ToolTip.text: text
        ToolTip.delay: 350
        contentItem: Glyph { kind: tool.glyph; ink: tool.glyph === "power" && win.live ? ui.success : win.ink }
        background: Rectangle { radius: 7; color: tool.hovered || tool.visualFocus ? ui.selected : "transparent" }
    }
    component Section: Card {
        id: section
        required property string heading
        default property alias rows: fields.data
        implicitHeight: fields.implicitHeight + 32
        Layout.minimumWidth: 0
        ColumnLayout {
            id: fields
            x: 16
            y: 16
            width: parent.width - 32
            spacing: 3
            Txt { text: section.heading; font.pixelSize: 17; font.bold: true; Layout.bottomMargin: 8 }
        }
    }
    component Setting: RowLayout {
        id: line
        required property string label
        Layout.fillWidth: true
        Layout.minimumHeight: 42
        spacing: 8
        property bool active: false
        property string help: ""
        Rectangle {
            visible: line.active
            implicitWidth: 8
            implicitHeight: 8
            radius: 4
            color: ui.success
            Rectangle {
                z: -1
                x: -13
                anchors.verticalCenter: parent.verticalCenter
                width: line.width + 26
                height: line.height
                radius: 7
                color: Qt.alpha(ui.success, ui.dark ? 0.16 : 0.08)
            }
        }
        Txt { text: line.label; font.pixelSize: 15; Layout.minimumWidth: 0 }
        ToolButton {
            id: infoButton
            visible: !!line.help
            implicitHeight: 22
            implicitWidth: 22
            padding: 3
            Accessible.name: line.help
            hoverEnabled: true
            ToolTip.visible: hovered || visualFocus || pressed
            ToolTip.text: line.help
            contentItem: Glyph { kind: "info"; ink: win.muted }
            background: Item {}
        }
        Item { Layout.fillWidth: true }
    }
    component Small: Act {
        implicitHeight: 32
        horizontalPadding: 10
        soft: true
    }
    component Choice: ComboBox {
        id: choice
        Layout.preferredWidth: 140
        implicitHeight: 36
        opacity: enabled ? 1 : 0.55
        background: Rectangle { radius: 5; color: ui.surface; border.color: choice.activeFocus || choice.hovered ? win.blue : ui.dark ? ui.line : "#c7c9ce" }
        contentItem: Txt { text: choice.displayText; leftPadding: 6; rightPadding: 20 }
        indicator: Item {
            width: 10
            height: 6
            x: choice.width - 21
            y: (choice.height - height) / 2
            Rectangle { x: 0; y: 2; width: 6; height: 1.5; color: win.muted; rotation: 45 }
            Rectangle { x: 4; y: 2; width: 6; height: 1.5; color: win.muted; rotation: -45 }
        }
    }
    component Panel: Card {
        id: panel
        property string heading
        property string symbol
        property color accent: win.blue
        property string link
        signal follow
        Layout.preferredWidth: 1
        Layout.preferredHeight: 120
        RowLayout {
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                margins: 14
            }
            spacing: 10
            Glyph {
                kind: ({"▤":"profiles","◎":"proxies","⇄":"settings","◇":"rules","↗":"traffic","M":"chip","i":"info"})[panel.symbol] || "info"
                ink: win.ink
                Layout.preferredWidth: 21
                Layout.preferredHeight: 21
            }
            Txt {
                text: panel.heading
                font.bold: true
                font.pixelSize: 16
                Layout.fillWidth: true
            }
            Act {
                visible: panel.link.length > 0
                text: panel.link
                soft: true
                implicitHeight: 30
                horizontalPadding: 9
                onClicked: panel.follow()
            }
        }
    }
    component Detail: Column {
        property string value
        property string hint
        anchors {
            left: parent.left
            right: parent.right
            bottom: parent.bottom
            margins: 16
        }
        spacing: 4
        Txt {
            width: parent.width
            text: parent.value
            font.bold: true
            font.pixelSize: 16
        }
        Txt {
            width: parent.width
            visible: !!parent.hint
            text: parent.hint
            color: win.muted
            font.pixelSize: 12
        }
    }
    property var history: []
    Connections {
        target: backend
        function onStatsChanged() {
            const s = backend.stats;
            win.history = s.down === undefined ? [] : win.history.slice(-59).concat([{up: Number(s.up), down: Number(s.down)}]);
            if (plot.visible) plot.requestPaint();
        }
    }
    function speed(n) {
        if (n === undefined)
            return "—";
        const i = n >= 1073741824 ? 3 : n >= 1048576 ? 2 : n >= 1024 ? 1 : 0;
        const value = n / Math.pow(1024, i);
        return Number(value.toFixed(!i || value >= 100 ? 0 : value >= 10 ? 1 : 2))
            + [" B/s", " KB/s", " MB/s", " GB/s"][i];
    }
    component Metric: Column {
        required property string label
        required property string reading
        required property color accent
        Layout.fillWidth: true
        spacing: 5
        Row {
            spacing: 8
            Rectangle {
                width: 9
                height: 9
                radius: 5
                color: accent
                anchors.verticalCenter: parent.verticalCenter
            }
            Txt {
                text: label
                color: win.muted
                font.pixelSize: 13
            }
        }
        Txt {
            text: reading
            font.pixelSize: 21
            font.weight: Font.DemiBold
        }
    }
    RowLayout {
        anchors.fill: parent
        spacing: 0
        Rectangle {
            Layout.fillHeight: true
            objectName: "sidebar"
            Layout.preferredWidth: prefs.compact ? 68 : win.width < 920 ? 154 : win.width < 1150 ? 184 : 200
            color: ui.rail
            Rectangle {
                anchors.right: parent.right
                width: 1
                height: parent.height
                color: ui.line
            }
            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 10
                spacing: 6
                RowLayout {
                    Layout.fillWidth: true
                    Layout.preferredHeight: 48
                    Layout.leftMargin: prefs.compact ? 4 : win.width < 920 ? 2 : 7
                    Layout.bottomMargin: 7
                    spacing: 8
                    Image {
                        source: "icons/plaverge.png"
                        mipmap: true
                        sourceSize: Qt.size(100,100)
                        Layout.preferredWidth: 36
                        Layout.preferredHeight: 36
                    }
                    Txt {
                        visible: !prefs.compact
                        text: "PlaVerge"
                        Layout.minimumWidth: 0
                        font.bold: true
                        font.pixelSize: win.width < 920 ? 17 : 20
                    }
                    Item { Layout.fillWidth: true }
                }
                Repeater {
                    model: [0,1,2,3,4,6,7,5]
                    Button {
                        id: nav
                        required property int modelData
                        readonly property string title: win.pages[modelData]
                        Layout.fillWidth: true
                        implicitHeight: win.height < 685 ? 39 : 47
                        readonly property bool active: win.page === modelData
                        Accessible.name: nav.title
                        ToolTip.visible: prefs.compact && hovered
                        ToolTip.text: nav.title
                        ToolTip.delay: 250
                        onClicked: win.page = nav.modelData
                        padding: 0
                        background: Rectangle {
                            radius: 9
                            border.color: nav.visualFocus ? win.blue : "transparent"
                            color: nav.active ? ui.selected : nav.hovered ? ui.hover : "transparent"
                        }
                        contentItem: Row {
                            leftPadding: prefs.compact ? (width - 23) / 2 : win.width < 920 ? 12 : 15
                            spacing: win.width < 920 ? 20 : 32
                            Glyph {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 23
                                height: 23
                                ink: win.ink
                                kind: win.icons[nav.modelData]
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: !prefs.compact
                                text: nav.title
                                font.bold: true
                                font.letterSpacing: 3
                                font.pixelSize: 16
                            }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
                Shortcut { sequence: "Ctrl+B"; onActivated: prefs.compact = !prefs.compact }
                Item {
                    clip: true
                    id: spark
                    objectName: "sidebarTraffic"
                    visible: !prefs.compact
                    Layout.fillWidth: true
                    Layout.leftMargin: 7
                    Layout.rightMargin: 7
                    Layout.preferredHeight: win.height < 685 ? 46 : 60
                    readonly property color guide: ui.line
                    readonly property color upload: ui.dark ? ui.upload : "#ff946f"
                    readonly property color download: ui.dark ? win.blue : ui.primary
                    readonly property var samples: win.history.slice(-33)
                    readonly property bool idle: samples.length > 0 && !samples.some(p => p.up > 0 || p.down > 0)
                    Text {
                        objectName: "trafficIdle"
                        anchors.horizontalCenter: parent.horizontalCenter
                        y: Math.round((spark.ordinate(spark.bands[3]) + spark.ordinate(spark.bands[6]) - height) / 2)
                        visible: spark.idle
                        text: "暂无代理流量"
                        color: win.muted
                        font.pixelSize: 11
                    }
                    // Paint once per sample. Translate the cached texture at frame rate,
                    // keeping two samples offscreen for jitter in the meter cadence.
                    readonly property bool reduced: backend.sessionReducedMotion ||
                        (!!Application.styleHints.accessibility &&
                         Application.styleHints.accessibility.motionPreference === Qt.MotionPreference.ReducedMotion)
                    readonly property bool canScroll: visible && win.visible && !reduced && !backend.lite
                    property real pendingSteps: 0
                    function settle() {
                        scroll.stop()
                        pendingSteps = 0
                    }
                    onCanScrollChanged: if (!canScroll) settle()
                    onSamplesChanged: {
                        const interval = backend.stats.sampleInterval || 0
                        if (canScroll && samples.length > 1 && !idle && interval > 0) {
                            scroll.stop()
                            pendingSteps = Math.min(2, pendingSteps + 1)
                            scroll.duration = interval
                            scroll.start()
                        } else {
                            settle()
                        }
                        trace.requestPaint()
                    }
                    NumberAnimation {
                        id: scroll
                        target: spark
                        property: "pendingSteps"
                        to: 0
                    }
                    onGuideChanged: trace.requestPaint()

                    // Fixed speed bands keep small transfers visible alongside large bursts.
                    readonly property var bands: [0, 10, 100, 1024, 10240, 102400, 1048576, 10485760]
                    function ordinate(rate) {
                        for (let i = 1; i < bands.length; ++i) {
                            if (rate <= bands[i]) {
                                const fraction = (rate - bands[i-1]) / (bands[i] - bands[i-1])
                                return height - 1 - (height - 2) * (i - 1 + fraction) / (bands.length - 1)
                            }
                        }
                        return 1
                    }
                    Canvas {
                        id: trace
                        objectName: "trafficTrace"
                        width: spark.width * 32 / 30
                        height: spark.height
                        x: spark.width - width + spark.pendingSteps * spark.width / 30
                        smooth: true
                        onVisibleChanged: if (visible) requestPaint()
                        onWidthChanged: requestPaint()
                        onHeightChanged: requestPaint()
                        onPaint: {
                            const c = getContext("2d"), points = spark.samples
                            c.clearRect(0, 0, width, height)
                            c.beginPath()
                            c.strokeStyle = spark.guide
                            c.lineWidth = 1
                            for (const band of [3, 6]) {
                                const y = Math.floor(spark.ordinate(spark.bands[band])) + 0.5
                                c.moveTo(0, y)
                                c.lineTo(width, y)
                            }
                            c.stroke()
                            if (!points.length) return
                            const step = spark.width / 30
                            for (const k of ["up", "down"]) {
                                // Interleave the two colours at zero without inventing traffic.
                                if (spark.idle) {
                                    c.beginPath()
                                    c.strokeStyle = k === "up" ? spark.upload : spark.download
                                    c.lineWidth = 2
                                    for (let x = k === "up" ? 0 : 6; x < width; x += 12) {
                                        c.moveTo(x, height - 1)
                                        c.lineTo(x + 6, height - 1)
                                    }
                                    c.stroke()
                                    continue
                                }
                                c.beginPath()
                                c.strokeStyle = k === "up" ? Qt.alpha(spark.upload, 0.6) : spark.download
                                c.lineWidth = 2
                                c.lineJoin = "round"
                                let x = width - points.length * step
                                let y = spark.ordinate(0)
                                c.moveTo(0, y)
                                c.lineTo(x, y)
                                for (const point of points) {
                                    const next = spark.ordinate(point[k])
                                    c.quadraticCurveTo(x, y, x + step / 2, (y + next) / 2)
                                    x += step
                                    y = next
                                }
                                c.lineTo(width, y)
                                c.stroke()
                            }
                        }
                    }
                }
                Repeater {
                    model: prefs.compact ? ["memory"] : ["up", "down", "memory"]
                    RowLayout {
                        id: readingRow
                        required property string modelData
                        readonly property bool memory: modelData === "memory"
                        readonly property color tint: memory ? win.ink : modelData === "down" ? spark.download : spark.upload
                        readonly property var reading: memory
                            ? [win.live && backend.stats.memory ? Math.round(backend.stats.memory / 1048576) : "—", "MiB"]
                            : win.speed(backend.stats[modelData]).split(" ")
                        Layout.leftMargin: prefs.compact ? 16 : 7
                        Layout.rightMargin: 7
                        Layout.bottomMargin: memory ? 4 : 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: win.height < 685 ? 21 : 24
                        spacing: 0
                        Glyph {
                            visible: readingRow.memory
                            kind: "chip"
                            ink: win.ink
                            Layout.preferredWidth: 16
                            Layout.preferredHeight: 16
                            Accessible.name: !win.live ? "内核未运行" : backend.stats.rss ? "内核常驻内存 (RSS)" : "内核上报内存"
                            HoverHandler { id: coreHover }
                            ToolTip.visible: coreHover.hovered
                            ToolTip.text: Accessible.name
                        }
                        Txt {
                            visible: !readingRow.memory
                            Layout.preferredWidth: 16
                            horizontalAlignment: Text.AlignHCenter
                            text: readingRow.modelData === "down" ? "↓" : "↑"
                            color: readingRow.tint
                            font.pixelSize: 18
                        }
                        Txt {
                            visible: !prefs.compact
                            text: readingRow.reading[0]
                            color: readingRow.tint
                            Layout.fillWidth: true
                            Layout.leftMargin: 16
                            horizontalAlignment: Text.AlignHCenter
                            font.pixelSize: 17
                        }
                        Txt {
                            visible: !prefs.compact
                            Layout.preferredWidth: 34
                            horizontalAlignment: Text.AlignRight
                            text: readingRow.reading[1] || "KB/s"
                            font.pixelSize: 12
                        }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: 11
            Layout.rightMargin: 11
            Layout.bottomMargin: 10
            spacing: 11
            Rectangle {
                Layout.fillWidth: true
                Layout.leftMargin: -11
                Layout.rightMargin: -11
                Layout.preferredHeight: 62
                color: ui.rail
                Rectangle { anchors.bottom: parent.bottom; width: parent.width; height: 1; color: ui.line }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 20
                    anchors.rightMargin: 16
                    spacing: 10
                    Txt {
                        text: win.page === 1 ? "代理组" : win.pages[win.page]
                        font.bold: true
                        font.pixelSize: 22
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                    BusyIndicator {
                        running: backend.busy && !backend.logPending
                        visible: running
                        Layout.preferredWidth: 23
                        Layout.preferredHeight: 23
                    }
                    Row {
                        visible: win.page === 1
                        spacing: -1
                        Repeater {
                            model: ["规则", "全局", "直连"]
                            Button {
                                id: modeBtn
                                required property string modelData
                                required property int index
                                readonly property bool chosen: backend.mode === win.modes[index]
                                implicitWidth: 60
                                implicitHeight: 34
                                enabled: win.live
                                contentItem: Txt {
                                    text: modeBtn.modelData
                                    horizontalAlignment: Text.AlignHCenter
                                    color: modeBtn.chosen ? "white" : win.blue
                                }
                                background: Rectangle {
                                    radius: modeBtn.index === 1 ? 0 : 4
                                    border.color: Qt.alpha(win.blue,0.6)
                                    color: modeBtn.chosen ? ui.primary : modeBtn.hovered ? ui.hover : ui.surface
                                    Rectangle {
                                        visible: modeBtn.index !== 1
                                        width: 5
                                        x: modeBtn.index === 0 ? parent.width - width : 0
                                        height: parent.height
                                        color: parent.color
                                        border.color: parent.border.color
                                        Rectangle { width: 2; x: modeBtn.index === 0 ? -1 : parent.width-1; y: 1; height: parent.height-2; color: parent.color }
                                    }
                                }
                                onClicked: backend.setMode(win.modes[index])
                            }
                        }
                    }
                    RowLayout {
                        visible: win.page === 6
                        spacing: 6
                        HeaderAction {
                            glyph: backend.logs.paused ? "play" : "pause"
                            text: backend.logs.paused ? "继续" : "暂停"
                            onClicked: backend.logs.paused = !backend.logs.paused
                        }
                        HeaderAction {
                            glyph: "swap"
                            text: logsPage.newest ? "最早在前" : "最新在前"
                            onClicked: { logsPage.newest = !logsPage.newest; logsPage.refresh() }
                        }
                        HeaderAction {
                            glyph: "export"
                            text: "导出"
                            enabled: logsPage.count > 0
                            onClicked: logsPage.exportLog()
                        }
                        Act { text: "清空"; implicitHeight: 32; horizontalPadding: 14; onClicked: backend.logs.clear() }
                    }
                    HeaderAction {
                        visible: win.page === 0
                        glyph: "settings"
                        text: "自定义首页"
                        onClicked: customize.open()
                        Menu {
                            id: customize
                            y: parent.height
                            Repeater {
                                model: win.cardNames
                                MenuItem {
                                    required property int index
                                    required property string modelData
                                    text: modelData
                                    checkable: true
                                    checked: !!(prefs.flags & (1 << index))
                                    enabled: prefs.flags !== (1 << index)
                                    onTriggered: prefs.flags ^= (1 << index)
                                }
                            }
                        }
                    }
                    HeaderAction {
                        id: power
                        glyph: "power"
                        visible: win.page === 0
                        text: backend.recovering ? "取消恢复" : live ? "停止核心" : win.fresh ? "添加订阅" : "启动核心"
                        enabled: !backend.busy
                        onClicked: win.activateCore()
                    }
                }
            }
            ScrollView {
                id: home
                visible: win.page === 0
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
                ColumnLayout {
                    width: home.availableWidth - 10
                    spacing: 12
                    GridLayout {
                        Layout.fillWidth: true
                        visible: !!(prefs.flags & 15)
                        columns: home.availableWidth >= 610 ? 2 : 1
                        columnSpacing: 12
                        rowSpacing: 12
                        Component.onCompleted: if ("uniformCellWidths" in this) this.uniformCellWidths = true
                        Panel {
                            visible: !!(prefs.flags & 1)
                            heading: "当前订阅"
                            symbol: "▤"
                            link: "管理"
                            onFollow: win.page = 2
                            Detail {
                                value: backend.profileName || "暂无订阅"
                                hint: backend.profiles.find(p => p.current)?.updated || ""
                            }
                        }
                        Panel {
                            visible: !!(prefs.flags & 2)
                            heading: "当前代理"
                            symbol: "◎"
                            accent: ui.success
                            link: "切换"
                            onFollow: win.page = 1
                            readonly property var selectedGroup: live ? backend.groups.find(g => backend.mode === "global" ? g.name === "GLOBAL" : g.name !== "GLOBAL") || backend.groups[0] : null
                            Detail {
                                value: parent.selectedGroup?.now || "暂无节点"
                                hint: parent.selectedGroup?.name || ""
                            }
                        }
                        Panel {
                            visible: !!(prefs.flags & 4)
                            heading: "网络设置"
                            symbol: "⇄"
                            accent: ui.warning
                            link: "设置"
                            onFollow: win.page = 5
                            RowLayout {
                                anchors {
                                    left: parent.left
                                    right: parent.right
                                    bottom: parent.bottom
                                    margins: 15
                                }
                                Txt {
                                    text: "系统代理"
                                }
                                Toggle {
                                    Accessible.name: "系统代理"
                                    enabled: !backend.busy && (backend.systemProxy || (win.live && !!backend.version))
                                    checked: backend.systemProxy
                                    onClicked: {
                                        backend.setSystemProxy(checked)
                                        checked = Qt.binding(() => backend.systemProxy)
                                    }
                                }
                                Item { Layout.fillWidth: true }
                                Txt {
                                    text: "TUN 模式"
                                }
                                Toggle {
                                    enabled: win.canChangeTun
                                    checked: backend.tun
                                    onClicked: {
                                        backend.toggleTun(checked)
                                        checked = Qt.binding(() => backend.tun)
                                    }
                                }
                            }
                        }
                        Panel {
                            visible: !!(prefs.flags & 8)
                            heading: "代理模式"
                            symbol: "◇"
                            accent: ui.violet
                            RowLayout {
                                anchors {
                                    left: parent.left
                                    right: parent.right
                                    bottom: parent.bottom
                                    margins: 16
                                }
                                spacing: 4
                                Repeater {
                                    model: ["规则", "全局", "直连"]
                                    Act {
                                        required property int index
                                        required property string modelData
                                        Layout.fillWidth: true
                                        text: modelData
                                        enabled: live
                                        soft: backend.mode !== win.modes[index]
                                        onClicked: backend.setMode(win.modes[index])
                                    }
                                }
                            }
                        }
                    }
                    Panel {
                        visible: !!(prefs.flags & 16)
                        heading: "流量统计"
                        symbol: "↗"
                        accent: ui.violet
                        Layout.preferredHeight: Math.max(250, home.height - 264)
                        ColumnLayout {
                            anchors.fill: parent
                            anchors.margins: 16
                            anchors.topMargin: 64
                            spacing: 10
                            RowLayout {
                                Layout.fillWidth: true
                                Metric {
                                    label: "下载速率"
                                    reading: win.speed(backend.stats.down)
                                    accent: win.blue
                                }
                                Metric {
                                    label: "上传速率"
                                    reading: win.speed(backend.stats.up)
                                    accent: ui.upload
                                }
                                Metric {
                                    label: "活跃连接"
                                    reading: backend.stats.count ?? "—"
                                    accent: ui.violet
                                }
                            }
                            Canvas {
                                id: plot
                                onVisibleChanged: if (visible) requestPaint()
                                Connections {
                                    target: win
                                    function onDarkChanged() { plot.requestPaint(); trace.requestPaint() }
                                }
                                Layout.fillWidth: true
                                Layout.fillHeight: true
                                onPaint: {
                                    const c = getContext("2d"), points = win.history;
                                    c.clearRect(0, 0, width, height);
                                    if (points.length < 2)
                                        return;
                                    c.strokeStyle = ui.line;
                                    c.lineWidth = 1;
                                    for (let j = 0; j <= 4; j++) {
                                        const y = 1 + (height - 2) * j / 4;
                                        c.beginPath();
                                        c.moveTo(0, y);
                                        c.lineTo(width, y);
                                        c.stroke();
                                    }
                                    const peak = 1.1 * Math.max(1, ...points.map(p => Math.max(p.up, p.down)));
                                    for (const key of ["down", "up"]) {
                                        c.beginPath();
                                        c.lineWidth = 2;
                                        c.strokeStyle = key === "down" ? ui.accent : ui.upload;
                                        const left = width * (60 - points.length) / 59;
                                        points.forEach((p, i) => {
                                            const x = left + width * i / 59, y = (height - 3) * (1 - p[key] / peak) + 1;
                                            if (i)
                                                c.lineTo(x, y);
                                            else
                                                c.moveTo(x, y);
                                        });
                                        c.stroke();
                                        c.lineTo(width, height);
                                        c.lineTo(left, height);
                                        c.closePath();
                                        const g = c.createLinearGradient(0, 0, 0, height);
                                        g.addColorStop(0, Qt.alpha(key === "down" ? ui.accent : ui.upload, 0.28));
                                        g.addColorStop(1, "transparent");
                                        c.fillStyle = g;
                                        c.fill();
                                    }
                                }
                                Rectangle {
                                    anchors.fill: parent
                                    color: ui.inset
                                    radius: 8
                                    visible: win.history.length < 2
                                }
                                Txt {
                                    anchors.centerIn: parent
                                    visible: win.history.length < 2
                                    text: "暂无数据"
                                    color: win.muted
                                    font.pixelSize: 13
                                }
                            }
                        }
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: home.availableWidth >= 610 ? 2 : 1
                        columnSpacing: 12
                        rowSpacing: 12
                        Component.onCompleted: if ("uniformCellWidths" in this) this.uniformCellWidths = true
                        visible: !!(prefs.flags & 96)
                        Panel {
                            visible: !!(prefs.flags & 32)
                            heading: "内核信息"
                            symbol: "M"
                            accent: ui.success
                            link: "连接"
                            onFollow: win.page = 3
                            Detail {
                                value: "Mihomo  " + (backend.version || (win.live ? "启动中" : "未运行"))
                                hint: "混合端口  " + backend.mixedPort + (win.live ? "    ·    已运行 " + Math.floor((backend.stats.uptime || 0) / 60) + " 分钟" : "")
                            }
                        }
                        Panel {
                            visible: !!(prefs.flags & 64)
                            heading: "系统信息"
                            symbol: "i"
                            link: "设置"
                            onFollow: win.page = 5
                            Detail {
                                value: backend.systemInfo
                                hint: backend.tunAvailable ? "TUN" : ""
                            }
                        }
                    }
                }
            }
            Proxies {
                theme: ui
                visible: win.page === 1
                Layout.fillWidth: true
                Layout.fillHeight: true
            }
            Profiles {
                theme: ui
                visible: win.page === 2
                Layout.fillWidth: true
                Layout.fillHeight: true
                onOpenHome: win.page = 0
                onOpenGroups: win.page = 1
            }
            Activity {
                theme: ui
                visible: win.page === 3
                rulesPage: false
                Layout.fillWidth: true
                Layout.fillHeight: true
            }
            Activity {
                theme: ui
                visible: win.page === 4
                rulesPage: true
                Layout.fillWidth: true
                Layout.fillHeight: true
            }
            Logs {
                id: logsPage
                onFeedback: message => win.showNotice(message)
                theme: ui
                visible: win.page === 6
                Layout.fillWidth: true
                Layout.fillHeight: true
            }
            Diagnostics {
                theme: ui
                visible: win.page === 7
                Layout.fillWidth: true
                Layout.fillHeight: true
            }
            ScrollView {
                id: settingsView
                objectName: "settingsView"
                visible: win.page === 5
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                readonly property bool editable: !win.live && !backend.busy && !backend.recovering
                GridLayout {
                    objectName: "settingsGrid"
                    width: settingsView.availableWidth - 6
                    columns: width >= 800 ? 2 : 1
                    columnSpacing: 14
                    rowSpacing: 14
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: 14
                        Section {
                            heading: "系统设置"
                            Setting {
                                label: "虚拟网卡模式"
                                active: backend.tun && win.live && !!backend.version
                                Small {
                                    objectName: "tunElevation"
                                    visible: Qt.platform.os === "windows" && !backend.tunAvailable
                                    text: win.live ? "请先停止核心" : backend.systemProxy ? "请先恢复系统代理" : "以管理员身份重启"
                                    enabled: settingsView.editable && !backend.systemProxy
                                    onClicked: backend.restartForTun()
                                }
                                Txt {
                                    visible: !backend.tunAvailable && Qt.platform.os !== "windows"
                                    text: "缺少 TUN 权限"
                                    color: win.muted
                                    font.pixelSize: 12
                                }
                                Toggle {
                                    Accessible.name: "虚拟网卡模式"
                                    enabled: win.canChangeTun
                                    checked: backend.tun
                                    onClicked: {
                                        backend.toggleTun(checked)
                                        checked = Qt.binding(() => backend.tun)
                                    }
                                }
                            }
                            Setting {
                                label: "系统代理"
                                active: backend.systemProxy
                                Toggle {
                                    Accessible.name: "系统代理"
                                    checked: backend.systemProxy
                                    enabled: !backend.busy && (backend.systemProxy || (win.live && !!backend.version))
                                    onClicked: {
                                        backend.setSystemProxy(checked)
                                        checked = Qt.binding(() => backend.systemProxy)
                                    }
                                }
                            }
                            Setting {
                                label: "开机自启"
                                Toggle {
                                    Accessible.name: "开机自启"
                                    checked: backend.autostart
                                    enabled: !backend.busy
                                    onClicked: {
                                        backend.setAutostart(checked)
                                        checked = Qt.binding(() => backend.autostart)
                                    }
                                }
                            }
                            Setting {
                                label: "自启时隐藏窗口"
                                Toggle {
                                    Accessible.name: "自启时隐藏窗口"
                                    enabled: backend.autostart
                                    checked: prefs.silentStartup
                                    onClicked: prefs.silentStartup = checked
                                }
                            }
                            Setting {
                                label: "关闭窗口后继续运行"
                                Toggle {
                                    Accessible.name: "关闭窗口后继续运行"
                                    enabled: backend.backgroundAvailable
                                    checked: enabled && prefs.background
                                    onClicked: prefs.background = checked
                                }
                            }
                        }
                        Section {
                            heading: "内核设置"
                            Setting {
                                label: "DNS 覆盖"
                                TextField {
                                    id: dns
                                    Accessible.name: "DNS 服务器 IPv4 地址"
                                    placeholderText: "默认 DNS"
                                    text: backend.options.resolver
                                    enabled: settingsView.editable
                                    Layout.preferredWidth: 136
                                    maximumLength: 15
                                    color: win.ink
                                    background: Rectangle { color: ui.inset; radius: 6; border.color: dns.activeFocus ? win.blue : ui.line }
                                    onAccepted: dnsSave.clicked()
                                }
                                Small {
                                    id: dnsSave
                                    text: dns.text === backend.options.resolver && dns.text ? "清除" : "保存"
                                    enabled: settingsView.editable && !!(dns.text || backend.options.resolver)
                                    onClicked: {
                                        backend.setOption("resolver", dns.text === backend.options.resolver ? "" : dns.text.trim())
                                        dns.text = Qt.binding(() => backend.options.resolver)
                                    }
                                }
                            }
                            Setting {
                                label: "IPv6"
                                Toggle {
                                    objectName: "ipv6Switch"
                                    Accessible.name: "IPv6"
                                    enabled: settingsView.editable
                                    checked: backend.options.ipv6
                                    onClicked: {
                                        backend.setOption("ipv6", checked)
                                        checked = Qt.binding(() => backend.options.ipv6)
                                    }
                                }
                            }
                            Setting {
                                label: "统一延迟"
                                Toggle {
                                    Accessible.name: "统一延迟"
                                    enabled: settingsView.editable
                                    checked: backend.options["unified-delay"]
                                    onClicked: {
                                        backend.setOption("unified-delay", checked)
                                        checked = Qt.binding(() => backend.options["unified-delay"])
                                    }
                                }
                            }
                            Setting {
                                label: "日志级别"
                                help: "日志级别即时生效，其他内核设置在停止核心后修改"
                                Choice {
                                    Accessible.name: "日志级别"
                                    enabled: !backend.busy && !backend.logPending && !backend.recovering && (!win.live || !!backend.version)
                                    model: ["silent", "error", "warning", "info", "debug"]
                                    currentIndex: model.indexOf(backend.options["log-level"])
                                    onActivated: backend.setLogLevel(currentText)
                                }
                            }
                            Setting {
                                label: "混合代理端口"
                                Txt { text: "127.0.0.1:" + backend.mixedPort; color: win.muted }
                                Small { text: "修改"; enabled: settingsView.editable; onClicked: portEditor.open() }
                            }
                            Setting {
                                label: "TCP 并发连接"
                                Toggle {
                                    Accessible.name: "TCP 并发连接"
                                    enabled: settingsView.editable
                                    checked: backend.options["tcp-concurrent"]
                                    onClicked: {
                                        backend.setOption("tcp-concurrent", checked)
                                        checked = Qt.binding(() => backend.options["tcp-concurrent"])
                                    }
                                }
                            }
                            Setting {
                                label: "进程匹配"
                                Choice {
                                    Accessible.name: "进程匹配"
                                    enabled: settingsView.editable
                                    readonly property var keys: ["strict","always","off"]
                                    model: ["按规则需要","始终匹配","关闭"]
                                    currentIndex: keys.indexOf(backend.options["find-process-mode"])
                                    onActivated: backend.setOption("find-process-mode", keys[currentIndex])
                                }
                            }
                            Setting {
                                label: "虚拟网卡协议栈"
                                Choice {
                                    Accessible.name: "虚拟网卡协议栈"
                                    enabled: settingsView.editable
                                    readonly property var keys: ["default","gvisor","mixed","system"]
                                    model: ["平台默认","gVisor","Mixed","System"]
                                    currentIndex: keys.indexOf(backend.options.stack)
                                    onActivated: backend.setOption("stack", keys[currentIndex])
                                }
                            }
                            Setting {
                                label: "虚拟网卡 MTU"
                                Choice {
                                    Accessible.name: "虚拟网卡 MTU"
                                    enabled: settingsView.editable
                                    model: ["自动","1280","1400","1500","9000"]
                                    currentIndex: backend.options.mtu === "auto" ? 0 : model.indexOf(backend.options.mtu)
                                    onActivated: backend.setOption("mtu", currentIndex ? currentText : "auto")
                                }
                            }
                        }
                    }
                    ColumnLayout {
                        Layout.alignment: Qt.AlignTop
                        Layout.fillWidth: true
                        Layout.preferredWidth: 1
                        spacing: 14
                        Section {
                            heading: "PlaVerge 基础设置"
                            Setting {
                                label: "主题模式"
                                Rectangle {
                                    implicitWidth: 153
                                    implicitHeight: 33
                                    color: ui.surface
                                    border.color: Qt.alpha(win.blue,0.65)
                                    radius: 5
                                    Row {
                                        anchors.fill: parent
                                        Repeater {
                                            model: ["浅色","深色","系统"]
                                            Button {
                                                id: scheme
                                                required property string modelData
                                                required property int index
                                                readonly property int key: (index + 1) % 3
                                                objectName: "themeChoice" + key
                                                width: 51
                                                height: 33
                                                checked: win.themeMode === key
                                                onClicked: win.themeMode = key
                                                background: Rectangle {
                                                    radius: scheme.index === 1 ? 0 : 5
                                                    color: scheme.checked ? ui.primary : scheme.hovered ? ui.hover : "transparent"
                                                    border.color: scheme.visualFocus ? win.ink : "transparent"
                                                    Rectangle { visible: scheme.index === 1; width: 1; height: parent.height; color: win.blue }
                                                    Rectangle { visible: scheme.index === 1; anchors.right: parent.right; width: 1; height: parent.height; color: win.blue }
                                                }
                                                contentItem: Txt {
                                                    text: scheme.modelData
                                                    horizontalAlignment: Text.AlignHCenter
                                                    color: scheme.checked ? "white" : win.blue
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                            Setting {
                                label: "托盘单击"
                                Choice {
                                    Accessible.name: "托盘单击"
                                    model: ["显示主窗口", "显示或隐藏"]
                                    currentIndex: prefs.trayAction
                                    onActivated: prefs.trayAction = currentIndex
                                }
                            }
                            Setting {
                                label: "启动页面"
                                Choice {
                                    Accessible.name: "启动页面"
                                    model: win.pages
                                    currentIndex: prefs.startPage
                                    onActivated: prefs.startPage = currentIndex
                                }
                            }
                            Setting {
                                label: "代理环境变量"
                                Choice {
                                    id: shell
                                    Accessible.name: "环境变量类型"
                                    model: ["PowerShell", "CMD", "Bash / Zsh"]
                                    currentIndex: prefs.shellType
                                    onActivated: prefs.shellType = currentIndex
                                }
                                Small {
                                    text: copied.running ? "已复制" : "复制"
                                    onClicked: { backend.copyEnvironment(shell.currentText); copied.restart() }
                                    Timer { id: copied; interval: 1500 }
                                }
                            }
                            Setting {
                                label: "紧凑侧栏"
                                Toggle {
                                    objectName: "compactSwitch"
                                    Accessible.name: "紧凑侧栏"
                                    checked: prefs.compact
                                    onClicked: prefs.compact = checked
                                }
                            }
                            Setting {
                                label: "首页卡片"
                                Small { visible: expand.checked; text: "恢复默认"; enabled: prefs.flags !== 127; onClicked: prefs.flags = 127 }
                                Small { id: expand; checkable: true; text: checked ? "收起" : "自定义" }
                            }
                            GridLayout {
                                Layout.fillWidth: true
                                columns: 3
                                visible: expand.checked
                                Component.onCompleted: if ("uniformCellWidths" in this) this.uniformCellWidths = true
                                columnSpacing: 8
                                rowSpacing: 8
                                Repeater {
                                    model: win.cardNames
                                    Button {
                                        id: chip
                                        required property string modelData
                                        required property int index
                                        Layout.fillWidth: true
                                        implicitHeight: 36
                                        checkable: true
                                        checked: !!(prefs.flags & (1 << index))
                                        enabled: prefs.flags !== (1 << index)
                                        onClicked: prefs.flags ^= (1 << index)
                                        background: Rectangle {
                                            radius: 7
                                            color: chip.checked ? ui.hover : ui.inset
                                            border.color: chip.hovered || chip.visualFocus ? win.blue : 'transparent'
                                        }
                                        contentItem: Txt {
                                            text: (chip.checked ? '✓  ' : '+  ') + chip.modelData
                                            color: chip.checked ? ui.accent : win.muted
                                            horizontalAlignment: Text.AlignHCenter
                                        }
                                    }
                                }
                            }
                        }
                        Section {
                            objectName: "advancedSettings"
                            heading: "PlaVerge 高级设置"
                            Setting {
                                label: "本地备份"
                                help: "备份含明文订阅和节点凭据。停止核心后恢复并合并订阅。"
                                Small { text: "备份"; enabled: !backend.busy; onClicked: saveBackup.open() }
                                Small { text: "恢复"; enabled: settingsView.editable && !backend.systemProxy; onClicked: importBackup.open() }
                            }
                            Setting {
                                label: win.live ? "运行配置" : "启动配置"
                                Small { text: backend.configured ? "查看 YAML" : "添加订阅"; enabled: !backend.busy; onClicked: { if (backend.configured) viewer.display(false); else win.page = 2 } }
                            }
                            Setting {
                                label: "打开目录"
                                Small { text: "配置"; onClicked: win.openDirectory("config") }
                                Small { text: "内核"; onClicked: win.openDirectory("core") }
                                Small { text: "日志"; onClicked: win.openDirectory("logs") }
                            }
                            Setting {
                                label: "轻量模式"
                                help: "每 5 秒采样"
                                Toggle { Accessible.name: "轻量模式"; checked: backend.lite; onClicked: backend.setLite(checked) }
                            }
                            Setting {
                                label: "保存日志到磁盘"
                                help: "保留 3 个 4 MB 文件，可能包含域名和 IP。关闭后保留已有文件。"
                                Toggle { Accessible.name: "保存日志到磁盘"; checked: backend.logs.recording; onClicked: backend.logs.recording = checked }
                            }
                            Txt { visible: !!backend.logs.notice; text: backend.logs.notice; color: ui.error }
                            Setting {
                                label: "诊断信息"
                                Small { text: "查看"; onClicked: viewer.display(true) }
                                Small { text: "导出"; onClicked: exportReport.open() }
                            }
                            Setting {
                                label: "订阅自动刷新"
                                help: "仅在核心运行时刷新当前远程订阅"
                                Choice {
                                    id: period
                                    Accessible.name: "当前订阅自动刷新间隔"
                                    readonly property var periods: [0, 15, 60, 360, 720, 1440, 10080]
                                    model: ["关闭", "每 15 分钟", "每小时", "每 6 小时", "每 12 小时", "每天", "每周"]
                                    enabled: !!backend.subscription && !backend.busy
                                    currentIndex: periods.indexOf(backend.interval)
                                    displayText: !backend.subscription ? "关闭" : currentIndex < 0 ? backend.interval + " 分钟" : currentText
                                    onActivated: index => backend.setIntervalMinutes(periods[index])
                                }
                            }
                            Setting {
                                label: "旧版订阅"
                                Small { text: "导入"; enabled: !backend.busy; onClicked: backend.importLegacy() }
                            }
                        }
                        Small { Layout.alignment: Qt.AlignRight; text: "停止并退出"; onClicked: backend.quitApplication() }
                    }
                }
                        Popup {
                            id: portEditor
                            objectName: "portEditor"
                            anchors.centerIn: Overlay.overlay
                            parent: Overlay.overlay
                            width: 348
                            padding: 22
                            modal: true
                            onOpened: {
                                field.text = String(backend.mixedPort)
                                field.forceActiveFocus()
                                field.selectAll()
                            }
                            background: Rectangle { color: ui.surface; radius: 14; border.color: ui.line }
                            contentItem: ColumnLayout {
                                spacing: 14
                                Txt { text: "修改混合代理端口"; font.bold: true; font.pixelSize: 17 }
                                TextField {
                                    id: field
                                    Layout.fillWidth: true
                                    validator: IntValidator { bottom: 1024; top: 65535; locale: "C" }
                                    maximumLength: 5
                                    color: win.ink
                                    font.pixelSize: 16
                                    padding: 10
                                    background: Rectangle { color: ui.inset; radius: 7; border.color: field.activeFocus ? win.blue : ui.line }
                                    onAccepted: if (applyPort.enabled) applyPort.clicked()
                                }
                                RowLayout {
                                    Layout.fillWidth: true
                                    Txt { text: "1024 – 65535"; color: win.muted; Layout.fillWidth: true }
                                    Act { text: "取消"; soft: true; onClicked: portEditor.close() }
                                    Act {
                                        id: applyPort
                                        text: "保存"
                                        enabled: field.acceptableInput && /^\d+$/.test(field.text) && !win.live && !backend.busy
                                        onClicked: {
                                            backend.setPort(Number(field.text))
                                            portEditor.close()
                                        }
                                    }
                                }
                            }
                        }
            }
        }
    }
}
