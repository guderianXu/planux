import "pages"
import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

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
    readonly property var pages: ["首页", "代理", "订阅", "连接", "规则", "设置"]
    readonly property var icons: ["home", "proxies", "profiles", "connections", "rules", "settings"]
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
        border.color: ui.line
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
    readonly property var cardNames: ["当前订阅", "当前代理", "网络设置", "代理模式", "流量统计", "内核信息", "系统信息"]
    component Toggle: Switch {
        id: control
        padding: 4
        indicator: Rectangle {
            implicitWidth: 38
            implicitHeight: 22
            x: control.leftPadding
            y: (control.height - height) / 2
            radius: 11
            color: control.checked ? ui.primary : (ui.dark ? "#596374" : "#babfc9")
            opacity: control.enabled ? 1 : 0.45
            border.color: control.visualFocus ? win.ink : 'transparent'
            Rectangle {
                width: 18
                height: 18
                y: 2
                radius: 9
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
        Txt { text: line.label; Layout.fillWidth: true; Layout.minimumWidth: 0 }
    }
    component Small: Act {
        implicitHeight: 32
        horizontalPadding: 10
        soft: true
    }
    component Choice: ComboBox {
        id: choice
        Layout.preferredWidth: 140
        implicitHeight: 34
        opacity: enabled ? 1 : 0.55
        background: Rectangle { radius: 6; color: ui.inset; border.color: choice.activeFocus ? win.blue : ui.line }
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
            Rectangle {
                implicitWidth: 38
                implicitHeight: 38
                radius: 7
                color: Qt.alpha(panel.accent, 0.09)
                Image {
                    visible: ["▤", "◎", "⇄", "◇"].includes(panel.symbol)
                    anchors.centerIn: parent
                    width: 29
                    height: 29
                    mipmap: true
                    source: visible ? "icons/" + ({
                            "▤": "profiles",
                            "◎": "proxies",
                            "⇄": "settings",
                            "◇": "rules"
                        })[panel.symbol] + ".png" : ""
                }
                Txt {
                    visible: !["▤", "◎", "⇄", "◇"].includes(panel.symbol)
                    anchors.centerIn: parent
                    text: panel.symbol
                    color: panel.accent
                    font.pixelSize: 21
                }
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
            win.history = s.down === undefined ? [] : win.history.slice(-59).concat([s]);
            plot.requestPaint();
        }
    }
    function speed(n) {
        if (n === undefined)
            return "—";
        const i = n >= 1048576 ? 2 : n >= 1024 ? 1 : 0;
        return (n / Math.pow(1024, i)).toFixed(i ? 1 : 0) + [" B/s", " KB/s", " MB/s"][i];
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
            Layout.preferredWidth: prefs.compact ? 76 : win.width < 920 ? 146 : 170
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
                Image {
                    Layout.alignment: Qt.AlignHCenter
                    Layout.topMargin: 10
                    Layout.bottomMargin: 2
                    source: "icons/plaverge.png"
                    mipmap: true
                    sourceSize: Qt.size(128, 128)
                    Layout.preferredWidth: prefs.compact ? 44 : 62
                    Layout.preferredHeight: prefs.compact ? 44 : 62
                }
                Txt {
                    Layout.alignment: Qt.AlignHCenter
                    visible: !prefs.compact
                    text: "PlaVerge"
                    font.bold: true
                    font.pixelSize: 16
                    Layout.bottomMargin: 12
                }
                Repeater {
                    model: win.pages
                    Button {
                        id: nav
                        required property int index
                        required property string modelData
                        Layout.fillWidth: true
                        implicitHeight: 44
                        readonly property bool active: win.page === index
                        Accessible.name: modelData
                        ToolTip.visible: prefs.compact && hovered
                        ToolTip.text: modelData
                        ToolTip.delay: 250
                        onClicked: win.page = index
                        background: Rectangle {
                            radius: 11
                            color: nav.active ? ui.selected : nav.hovered ? ui.hover : "transparent"
                        }
                        contentItem: Row {
                            leftPadding: prefs.compact ? (width - 27) / 2 : win.width < 920 ? 7 : 13
                            spacing: 14
                            Image {
                                anchors.verticalCenter: parent.verticalCenter
                                width: 27
                                height: 27
                                mipmap: true
                                source: "icons/" + win.icons[nav.index] + ".png"
                            }
                            Txt {
                                anchors.verticalCenter: parent.verticalCenter
                                visible: !prefs.compact
                                text: nav.modelData
                                font.bold: nav.active
                                color: nav.active ? win.blue : win.ink
                                font.pixelSize: 15
                            }
                        }
                    }
                }
                Item { Layout.fillHeight: true }
                ToolButton {
                    id: fold
                    Layout.fillWidth: true
                    implicitHeight: 32
                    Accessible.name: prefs.compact ? "展开侧栏" : "收起侧栏"
                    ToolTip.visible: hovered
                    ToolTip.text: Accessible.name + "  Ctrl+B"
                    ToolTip.delay: 400
                    onClicked: prefs.compact = !prefs.compact
                    background: Rectangle {
                        radius: 8
                        color: fold.hovered || fold.visualFocus ? ui.hover : "transparent"
                    }
                    contentItem: Txt {
                        text: prefs.compact ? "»" : "«   收起侧栏"
                        font.pixelSize: prefs.compact ? 20 : 13
                        horizontalAlignment: Text.AlignHCenter
                        color: fold.hovered ? win.blue : win.muted
                    }
                    Shortcut { sequence: "Ctrl+B"; onActivated: fold.clicked() }
                }
                Rectangle {
                    Layout.fillWidth: true
                    color: ui.line
                    height: 1
                }
                Repeater {
                    model: prefs.compact ? [] : ["down", "up"]
                    Txt {
                        required property string modelData
                        Layout.leftMargin: 12
                        color: modelData === "down" ? win.blue : ui.success
                        text: (modelData === "down" ? "↓   " : "↑   ") + win.speed(backend.stats[modelData])
                    }
                }
                Txt {
                    Layout.leftMargin: 12
                    visible: !prefs.compact
                    text: "Mihomo"
                    font.bold: true
                }
                Txt {
                    Layout.leftMargin: 12
                    Layout.bottomMargin: 13
                    text: prefs.compact ? "●" : live ? "●  运行中" : "●  未运行"
                    Layout.alignment: prefs.compact ? Qt.AlignHCenter : Qt.AlignLeft
                    Layout.rightMargin: 12
                    color: live ? ui.success : win.muted
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: win.width < 920 ? 14 : 18
            spacing: 12
            RowLayout {
                Txt {
                    text: win.page === 1 ? "代理组" : win.pages[win.page]
                    font.bold: true
                    font.pixelSize: 22
                }
                Item {
                    Layout.fillWidth: true
                }
                Txt {
                    visible: win.page !== 1
                    text: backend.status
                    color: win.muted
                    Layout.maximumWidth: 300
                    Layout.minimumWidth: 0
                }
                Row {
                    visible: win.page === 1
                    spacing: 2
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
                                color: modeBtn.chosen ? win.blue : win.muted
                            }
                            background: Rectangle {
                                radius: 8
                                color: modeBtn.chosen ? ui.selected : modeBtn.hovered ? ui.hover : "transparent"
                            }
                            onClicked: backend.setMode(win.modes[index])
                        }
                    }
                }
                Act {
                    visible: win.page === 1
                    text: "刷新节点"
                    soft: true
                    enabled: live
                    onClicked: backend.reload()
                }
                Act {
                    white: true
                    horizontalPadding: 12
                    visible: win.page === 0
                    text: "自定义首页 ▾"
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
                Act {
                    id: power
                    visible: win.page === 0
                    text: backend.recovering ? "取消恢复" : live ? "停止核心" : win.fresh ? "添加订阅" : "启动核心"
                    enabled: !backend.busy
                    onClicked: win.activateCore()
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
                                hint: backend.configured ? "配置已就绪" : "导入订阅链接或本地 YAML"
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
                                hint: parent.selectedGroup?.name || (live ? "没有可选策略组" : "核心未运行")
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
                                    text: backend.systemProxy ? "系统代理已开启" : "系统代理已关闭"
                                    font.pixelSize: 12
                                    color: win.muted
                                    Layout.fillWidth: true
                                }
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
                                    accent: ui.success
                                }
                                Metric {
                                    label: "活跃连接"
                                    reading: backend.stats.count ?? "—"
                                    accent: ui.violet
                                }
                            }
                            Canvas {
                                id: plot
                                Connections {
                                    target: win
                                    function onDarkChanged() { plot.requestPaint() }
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
                                        c.strokeStyle = key === "down" ? ui.accent : ui.success;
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
                                        g.addColorStop(0, Qt.alpha(key === "down" ? ui.accent : ui.success, 0.28));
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
                                    text: live ? "等待核心返回流量数据" : "启动核心后显示流量曲线"
                                    color: win.muted
                                    font.pixelSize: 13
                                }
                            }
                            Txt {
                                visible: win.history.length >= 2
                                text: "最近 60 次采样"
                                color: win.muted
                                font.pixelSize: 12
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
                                hint: backend.tunAvailable ? "支持 TUN" : Qt.platform.os === "windows" ? "可在设置中以管理员身份重启" : "未检测到可用的 TUN 服务"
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
                actionText: power.text
                onActivate: win.activateCore()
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
                onActivate: win.activateCore()
            }
            Activity {
                theme: ui
                visible: win.page === 4
                rulesPage: true
                Layout.fillWidth: true
                Layout.fillHeight: true
                onActivate: win.activateCore()
            }
            ScrollView {
                id: settingsView
                visible: win.page === 5
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: availableWidth
                readonly property bool editable: !win.live && !backend.busy && !backend.recovering
                GridLayout {
                    objectName: "settingsGrid"
                    width: settingsView.availableWidth - 10
                    columns: width >= 820 ? 2 : 1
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
                                Txt {
                                    visible: backend.tunAvailable && backend.tun && !win.live
                                    text: "启动核心后生效"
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
                                Txt { visible: !win.live && !backend.systemProxy; text: "需先启动核心"; font.pixelSize: 12; color: win.muted }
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
                            Txt { text: settingsView.editable ? "下次启动核心时生效" : "停止核心后可修改"; color: win.muted; font.pixelSize: 12 }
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
                                Choice {
                                    Accessible.name: "日志级别"
                                    enabled: settingsView.editable
                                    model: ["silent", "error", "warning", "info", "debug"]
                                    currentIndex: model.indexOf(backend.options["log-level"])
                                    onActivated: backend.setOption("log-level", currentText)
                                }
                            }
                            Setting {
                                label: "混合代理端口"
                                Txt { text: "127.0.0.1:" + backend.mixedPort; color: win.muted }
                                Small { text: "修改"; enabled: settingsView.editable; onClicked: portEditor.open() }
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
                                RowLayout {
                                    spacing: 3
                                    Repeater {
                                        model: ["跟随系统", "浅色", "深色"]
                                        Small {
                                            required property string modelData
                                            required property int index
                                            objectName: "themeChoice" + index
                                            text: modelData
                                            soft: win.themeMode !== index
                                            onClicked: win.themeMode = index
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
                            heading: "订阅管理"
                            Setting {
                                label: "当前订阅自动刷新"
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
                            Txt { text: backend.subscription ? "核心运行时按所选周期更新" : "选择远程订阅后可设置刷新周期"; font.pixelSize: 12; color: win.muted }
                            Setting {
                                label: "从旧版迁移"
                                Small { text: "导入旧版订阅"; enabled: !backend.busy; onClicked: backend.importLegacy() }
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
                                Txt { text: "仅本机可用，HTTP 和 SOCKS5 共用。"; color: win.muted }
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
            Txt {
                visible: win.live
                text: prefs.background && backend.backgroundAvailable ? "关闭窗口后继续运行，可从启动器唤回，在设置中停止并退出" : "关闭窗口将停止本程序启动的代理核心"
                color: win.muted
                font.pixelSize: 12
            }
        }
    }
}
