import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

FocusScope {
    id: prefs
    required property var session
    property string page: "account"
    property string authStep: ""
    readonly property int rail: width < 820 ? 174 : 216
    readonly property bool canLogin: session.online && !session.busy && !session.loginPending
    readonly property var sections: [
        {id:"account", label:"账户与登录", icon:"person", detail:"管理本机 Codex 登录。桌面端与命令行共用此账户。"},
        {id:"providers", label:"模型服务", icon:"layers", detail:"将官方、第三方和本地模型添加到对话中的模型选择器。"},
        {id:"web", label:"网页访问", icon:"globe", detail:"在浏览器里独立使用 Codex。关闭桌面窗口后，网页仍可继续工作。"},
        {id:"desktop", label:"桌面控制", icon:"monitor", detail:"让 Codex 在独立的 Plaos 工作区中操作临时 Firefox 和便笺。"}
    ]
    readonly property var section: sections.find(s => s.id === page)
    visible: false
    signal dismissed()
    function scrollToTop() { if (view.contentItem) view.contentItem.contentY = 0 }
    function show(which) {
        if (which) page = which
        visible = true
        forceActiveFocus()
        services.reload()
        web.reconnect()
        if (page === "desktop") session.checkDesktop()
        scrollToTop()
    }
    function goBack() {
        if (page === "providers" && providers.form) { providers.reset(); return }
        if (page === "account" && authStep) { clearAuth(); return }
        visible = false
        providers.reset()
        clearAuth()
        dismissed()
    }
    function clearAuth() { authStep = ""; keyInput.clear() }
    onPageChanged: {
        clearAuth()
        if (page !== "providers") providers.reset()
    }
    Shortcut { sequence: "Escape"; enabled: prefs.visible && !prefs.session.approvals.length; onActivated: prefs.goBack() }
    FileDialog {
        id: authPicker
        title: "选择自己的 Codex 登录文件"
        nameFilters: ["Codex 登录文件 (*.json)"]
        onAccepted: { prefs.authStep = "import"; prefs.scrollToTop() }
    }
    Rectangle {
        width: prefs.rail; height: parent.height
        radius: parent.parent.radius; color: "#f4f6fa"
        Rectangle { width: 16; height: parent.height; anchors.right: parent.right; color: parent.color }
        Rectangle { width: 1; height: parent.height; anchors.right: parent.right; color: "#e4e8ef" }
        Tool {
            x: 12; y: 54; glyph: "back"; text: "返回对话"; help: "Esc"
            onClicked: { providers.reset(); prefs.clearAuth(); prefs.goBack() }
        }
        Text { anchors.right: parent.right; anchors.rightMargin: 22; y: 62; text: "Esc"; color: "#7c879a"; font.pixelSize: 12 }
        Text { x: 23; y: 112; text: "设置"; color: "#1e2739"; font.pixelSize: 21; font.weight: Font.DemiBold }
        Column {
            x: 12; y: 157; width: parent.width-24; spacing: 5
            Repeater {
                model: prefs.sections
                delegate: Tool {
                    required property var modelData
                    width: parent.width; height: 39; alignLeft: true
                    selected: prefs.page === modelData.id
                    glyph: modelData.icon; text: modelData.label
                    onClicked: prefs.show(modelData.id)
                    Rectangle {
                        visible: modelData.id === "web" ? web.ready : modelData.id === "desktop"
                                 && prefs.session.desktop && prefs.session.desktopStatus === "已连接"
                        color: "#21a571"; width: 7; height: 7; radius: 4
                        anchors.right: parent.right; anchors.rightMargin: 13; anchors.verticalCenter: parent.verticalCenter
                    }
                }
            }
        }
        Row {
            x: 19; y: parent.height-62; spacing: 10
            Image { width: 34; height: width; source: "planux-codex.svg"; sourceSize.width: 96; sourceSize.height: 96 }
            Column {
                spacing: 2
                Text { text: "Planux Codex"; font.pixelSize: 13; font.weight: Font.DemiBold; color: "#293347" }
                Text { text: prefs.session.online ? "CLI 已连接" : prefs.session.connecting ? "连接中…" : "CLI 未连接"
                       font.pixelSize: 12; color: "#68748a" }
            }
        }
    }
    ScrollView {
        id: view
        x: prefs.rail; y: 50
        width: parent.width-x; height: parent.height-y-8
        clip: true; contentWidth: availableWidth
        contentHeight: body.implicitHeight + body.y + 30
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        Column {
            id: body
            width: Math.min(658, view.availableWidth - (prefs.width < 820 ? 44 : 88))
            x: (view.availableWidth-width)/2; y: prefs.height < 580 ? 4 : 19; spacing: 22
            Column {
                width: parent.width; spacing: 7
                Text { text: prefs.section.label; font.pixelSize: 25; font.weight: Font.DemiBold; color: "#182034" }
                Hint { text: prefs.section.detail }
            }
            Hint {
                visible: !!prefs.session.error && ["account","desktop"].includes(prefs.page)
                warning: true; text: prefs.session.error; maximumLineCount: 3; elide: Text.ElideRight
            }
            Column {
                width: parent.width; spacing: 22; visible: prefs.page === "account"
                SettingGroup {
                    color: "#f4f7ff"; border.color: "#dce6ff"
                    SettingRow {
                        glyph: "person"; interactive: false; height: 83
                        text: prefs.session.needsLogin ? "尚未登录" : prefs.session.account || "Codex"
                        detail: prefs.session.needsLogin ? "选择下方的一种方式登录" : "当前账户"
                        value: !prefs.session.online ? "未连接" : prefs.session.needsLogin ? "待登录" : "当前使用"
                        badge: true; valueColor: prefs.session.online && !prefs.session.needsLogin ? "#137451" : "#69738b"
                    }
                }
                Column {
                    visible: !prefs.session.loginPending && !prefs.authStep
                    width: parent.width; spacing: 10
                    Hint { heading: true; text: "登录方式" }
                    SettingGroup {
                        enabled: prefs.canLogin
                        SettingRow { glyph: "chat"; tint: "#128364"; text: "ChatGPT"
                            detail: "在浏览器中输入设备码，完成授权"
                            onClicked: prefs.session.login() }
                        SettingRow { glyph: "file"; text: "导入 auth.json"; divider: true
                            detail: "选择这台设备上的 Codex 登录文件"
                            onClicked: authPicker.open() }
                        SettingRow { glyph: "key"; tint: "#8553c9"; text: "OpenAI API Key"; divider: true
                            detail: prefs.session.needsLogin ? "使用个人 API 密钥登录" : "保留当前登录，单独添加 OpenAI 服务"
                            onClicked: {
                                if (prefs.session.needsLogin) {
                                    prefs.authStep = "key"
                                    prefs.scrollToTop()
                                    keyInput.focusInput()
                                } else {
                                    prefs.show("providers")
                                    providers.openPreset(0)
                                }
                            }
                        }
                    }
                    Hint { visible: prefs.session.busy; text: "任务结束后即可更换登录方式。" }
                }
                SettingGroup {
                    visible: !!prefs.authStep && !prefs.session.loginPending
                    inset: 18; spacing: 13
                    SettingField {
                        id: keyInput; visible: prefs.authStep === "key"; limit: 4096
                        label: "OpenAI API Key"; secretMode: TextInput.Password; placeholder: "输入你的 API Key"
                    }
                    Hint {
                        visible: prefs.authStep === "import"
                        text: "将用所选文件替换本机 Codex 的登录信息，并重新连接服务。请确认文件属于你本人。\n" + bridge.localPath(authPicker.selectedFile)
                    }
                    Row {
                        spacing: 8
                        Tool { accent: true; text: prefs.authStep === "key" ? "登录" : "确认导入"
                               enabled: prefs.canLogin && (prefs.authStep === "import" || !!keyInput.text.trim())
                               onClicked: {
                                   if (prefs.authStep === "import") prefs.session.importFile(authPicker.selectedFile)
                                   else prefs.session.loginKey(keyInput.text)
                                   prefs.clearAuth()
                               } }
                        Tool { text: "取消"; onClicked: prefs.clearAuth() }
                    }
                }
                SettingGroup {
                    visible: prefs.session.loginPending
                    inset: 18; spacing: 12
                    Hint { text: prefs.session.deviceCode ? "在浏览器打开 " + prefs.session.verificationUrl + "，输入以下设备码。" : "正在连接 Codex…" }
                    Tool { visible: !!prefs.session.deviceCode; glyph: "copy"; outline: true
                           text: prefs.session.deviceCode; onClicked: bridge.copy(text); help: "复制设备码" }
                    Row {
                        spacing: 8; visible: !!prefs.session.loginId
                        Tool { text: "打开浏览器"; accent: true; onClicked: bridge.loginPage(prefs.session.verificationUrl) }
                        Tool { text: "取消登录"; onClicked: prefs.session.cancelLogin() }
                    }
                }
                Hint { visible: web.ready; text: "切换账户后，请重新启动网页服务以更新登录状态。" }
            }
            Providers {
                id: providers; width: parent.width; visible: prefs.page === "providers"
                session: prefs.session; onPageReset: prefs.scrollToTop()
            }
            WebPanel { visible: prefs.page === "web"; width: parent.width }
            Column {
                visible: prefs.page === "desktop"; width: parent.width; spacing: 17
                SettingGroup {
                    SettingRow {
                        glyph: "monitor"; text: "Plaos 桌面控制"; interactive: false
                        detail: !bridge.hasDesktop ? "未检测到 Wayland 或本地服务" : prefs.session.desktop ? "允许操作独立工作区" : "已禁止访问工作区"
                        value: prefs.session.desktopStatus; badge: true
                        valueColor: prefs.session.desktopStatus === "已连接" ? "#15805b" : "#69738b"
                    }
                    SettingRow {
                        visible: prefs.session.desktop; divider: true; interactive: false; glyph: "layers"; tint: "#8352c8"
                        text: "桌面操作技能"; detail: "$" + prefs.session.skillName
                        value: prefs.session.skillStatus
                    }
                }
                Row {
                    spacing: 8
                    Tool {
                        text: prefs.session.desktop ? "关闭控制" : "启用控制"
                        enabled: bridge.hasDesktop && !prefs.session.busy && !prefs.session.connecting && !prefs.session.loginPending
                        outline: prefs.session.desktop; accent: !prefs.session.desktop
                        onClicked: {
                            bridge.setDesktopEnabled(!prefs.session.desktop)
                            prefs.session.start(!prefs.session.desktop)
                        }
                    }
                    Tool { text: "刷新"; glyph: "refresh"; visible: prefs.session.desktop
                           enabled: prefs.session.online; onClicked: prefs.session.checkDesktop(true) }
                }
                Hint { text: "开启后，工作区画面可发送给模型。你可以在预览窗暂停或接管。切换控制会重连服务，并关闭当前临时工作区。" }
                Hint { heading: true; visible: !!prefs.session.tools.length; text: "可用工具  ·  " + prefs.session.tools.length }
                Flow {
                    width: parent.width; spacing: 7
                    Repeater {
                        model: prefs.session.tools
                        delegate: Rectangle {
                            required property string modelData
                            width: toolName.width + 20; height: 28; radius: 7; color: "#f0f3f9"
                            Text { id: toolName; text: modelData; anchors.centerIn: parent; font.pixelSize: 12; color: "#41516e" }
                        }
                    }
                }
            }
        }
    }
}
