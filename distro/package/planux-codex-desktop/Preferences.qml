import QtQuick
import QtQuick.Controls

FocusScope {
    id: prefs
    required property var session
    property string page: "account"
    property string authStep: ""
    property string pasteError: ""
    readonly property int rail: width < 820 ? 174 : 216
    readonly property bool canLogin: session.online && !session.busy && !session.loginPending
    readonly property var sections: [
        {id:"account", label:"账户与登录", icon:"person", detail:"管理本机 Codex 登录。桌面端与命令行共用此账户。"},
        {id:"providers", label:"模型服务", icon:"layers", detail:"将官方、第三方和本地模型添加到对话中的模型选择器。"},
        {id:"web", label:"网页访问", icon:"globe", detail:"在浏览器里独立使用 Codex。关闭桌面窗口后，网页仍可继续工作。"},
        {id:"desktop", label:"桌面控制", icon:"monitor", detail:"让 Codex 在独立的 Plaos 工作区中操作临时 Firefox 和便笺。"},
        {id:"appearance", label:"外观", icon:"appearance", detail:"选择应用的颜色和字体。更改会立即生效并自动保存。"}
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
    function clearAuth() {
        if (authStep === "paste") bridge.discardAuth()
        authStep = pasteError = ""
        keyInput.clear()
    }
    function pasteLogin() {
        if (authStep === "paste" && canLogin) pasteError = bridge.pasteAuth()
    }
    onPageChanged: {
        clearAuth()
        if (page !== "providers") providers.reset()
    }
    Shortcut { sequence: "Escape"; enabled: prefs.visible && !prefs.session.approvals.length; onActivated: prefs.goBack() }
    Shortcut {
        sequence: "Ctrl+V"
        enabled: prefs.visible && prefs.authStep === "paste" && prefs.canLogin
        onActivated: prefs.pasteLogin()
    }
    Rectangle {
        width: prefs.rail; height: parent.height
        radius: parent.parent.radius; color: look.sidebar
        Rectangle { width: 16; height: parent.height; anchors.right: parent.right; color: parent.color }
        Rectangle { width: 1; height: parent.height; anchors.right: parent.right; color: look.line }
        Tool {
            x: 12; y: 54; glyph: "back"; text: "返回对话"; help: "Esc"
            onClicked: { providers.reset(); prefs.clearAuth(); prefs.goBack() }
        }
        Text { font.family: look.family; anchors.right: parent.right; anchors.rightMargin: 22; y: 62; text: "Esc"; color: look.muted; font.pixelSize: 12 }
        Text { font.family: look.family; x: 23; y: 112; text: "设置"; color: look.fg; font.pixelSize: 21; font.weight: Font.DemiBold }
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
                Text { font.family: look.family; text: "Planux Codex"; font.pixelSize: 13; font.weight: Font.DemiBold; color: look.fg }
                Text { font.family: look.family; text: prefs.session.online ? "CLI 已连接" : prefs.session.connecting ? "连接中…" : "CLI 未连接"
                       font.pixelSize: 12; color: look.muted }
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
                Text { font.family: look.family; text: prefs.section.label; font.pixelSize: 25; font.weight: Font.DemiBold; color: look.fg }
                Hint { text: prefs.section.detail }
            }
            Hint {
                visible: !!prefs.session.error && ["account","desktop"].includes(prefs.page)
                warning: true; text: prefs.session.error; maximumLineCount: 3; elide: Text.ElideRight
            }
            Column {
                width: parent.width; spacing: 22; visible: prefs.page === "account"
                SettingGroup {
                    color: look.subtle; border.color: look.line
                    SettingRow {
                        glyph: "person"; interactive: false; height: 83
                        text: prefs.session.needsLogin ? "尚未登录" : prefs.session.account || "Codex"
                        detail: prefs.session.needsLogin ? "选择下方的一种方式登录" : "当前账户"
                        value: !prefs.session.online ? "未连接" : prefs.session.needsLogin ? "待登录" : "当前使用"
                        badge: true; valueColor: prefs.session.online && !prefs.session.needsLogin ? look.success : look.muted
                    }
                }
                Column {
                    visible: !prefs.session.loginPending && !prefs.authStep
                    width: parent.width; spacing: 10
                    Hint { heading: true; text: "登录方式" }
                    SettingGroup {
                        enabled: prefs.canLogin
                        SettingRow { glyph: "chat"; tint: look.success; text: "ChatGPT"
                            detail: "在浏览器中输入设备码，完成授权"
                            onClicked: prefs.session.login() }
                        SettingRow { glyph: "copy"; text: "粘贴 auth.json"; divider: true
                            detail: "使用完整的 JSON 文本登录"
                            onClicked: {
                                prefs.authStep = "paste"
                                prefs.scrollToTop()
                                pasteBox.forceActiveFocus()
                            } }
                        SettingRow { glyph: "key"; tint: look.violet; text: "OpenAI API Key"; divider: true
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
                    Column {
                        width: parent.width; spacing: 10
                        visible: prefs.authStep === "paste"
                        Hint { heading: true; text: "粘贴 auth.json" }
                        AbstractButton {
                            id: pasteBox
                            width: parent.width; height: 66
                            enabled: prefs.canLogin; hoverEnabled: true
                            Accessible.name: bridge.authReady ? "重新粘贴 auth.json" : "粘贴 auth.json 内容"
                            onClicked: prefs.pasteLogin()
                            background: Rectangle {
                                radius: 10
                                color: pasteBox.hovered ? look.tint : look.field
                                border.color: pasteBox.activeFocus ? look.accent : look.line
                            }
                            contentItem: Row {
                                leftPadding: 12; spacing: 10
                                Icon {
                                    name: bridge.authReady ? "check" : "copy"
                                    ink: bridge.authReady ? look.success : look.accent
                                    anchors.verticalCenter: parent.verticalCenter
                                }
                                Text {
                                    font.family: look.family
                                    anchors.verticalCenter: parent.verticalCenter
                                    text: bridge.authReady ? "内容已隐藏，点击可重新粘贴" : "点击此处或按 Ctrl+V 粘贴完整的 JSON 文本"
                                    font.pixelSize: 13; color: look.fg
                                }
                            }
                        }
                        Hint { visible: !!prefs.pasteError; warning: true; text: prefs.pasteError }
                        Hint { text: "请只使用自己的登录信息。确认后会替换本机 Codex 的登录信息，桌面端和命令行共用此账户。" }
                    }
                    Row {
                        spacing: 8
                        Tool { accent: true; text: prefs.authStep === "key" ? "登录" : "确认登录"
                               enabled: prefs.canLogin && (prefs.authStep === "paste" ? bridge.authReady : !!keyInput.text.trim())
                               onClicked: {
                                   if (prefs.authStep === "paste") {
                                       prefs.session.loginWithPaste()
                                       prefs.authStep = ""
                                   } else {
                                       prefs.session.loginKey(keyInput.text)
                                       prefs.clearAuth()
                                   }
                               } }
                        Tool { text: "取消"; onClicked: prefs.clearAuth() }
                    }
                }
                SettingGroup {
                    visible: prefs.session.loginPending
                    inset: 18; spacing: 12
                    TextEdit {
                        font.family: look.family
                        width: parent.width
                        readOnly: true
                        selectByMouse: true
                        activeFocusOnTab: true
                        textFormat: TextEdit.PlainText
                        wrapMode: TextEdit.Wrap
                        font.pixelSize: 13
                        color: look.muted
                        selectionColor: look.tint
                        selectedTextColor: look.fg
                        text: prefs.session.deviceCode
                              ? "在浏览器打开 " + prefs.session.verificationUrl + "，输入以下设备码。"
                              : "正在连接 Codex…"
                    }
                    Tool { visible: !!prefs.session.deviceCode; glyph: "copy"; outline: true
                           text: prefs.session.deviceCode; onClicked: bridge.copy(text); help: "复制设备码" }
                    Row {
                        spacing: 8; visible: !!prefs.session.loginId
                        Tool { text: "打开浏览器"; accent: true; onClicked: bridge.loginPage(prefs.session.verificationUrl) }
                        Tool {
                            visible: !!prefs.session.verificationUrl
                            glyph: copied.running ? "check" : "copy"
                            text: copied.running ? "已复制" : "复制网址"
                            width: 104
                            onClicked: {
                                bridge.copy(prefs.session.verificationUrl)
                                copied.restart()
                            }
                            onVisibleChanged: if (!visible) copied.stop()
                            Timer { id: copied; interval: 1600 }
                        }
                        Tool { text: "取消登录"; onClicked: prefs.session.cancelLogin() }
                    }
                }
                Hint { visible: web.ready; text: "切换账户后，请重新启动网页服务以更新登录状态。" }
            }
            Providers {
                id: providers; width: parent.width; visible: prefs.page === "providers"
                session: prefs.session; onPageReset: prefs.scrollToTop()
            }
            Loader {
                width: parent.width
                active: prefs.page === "appearance"
                visible: active
                sourceComponent: AppearancePanel {}
            }
            WebPanel { visible: prefs.page === "web"; width: parent.width }
            Column {
                visible: prefs.page === "desktop"; width: parent.width; spacing: 17
                SettingGroup {
                    SettingRow {
                        glyph: "monitor"; text: "Plaos 桌面控制"; interactive: false
                        detail: !bridge.hasDesktop ? "未检测到 Wayland 或本地服务" : prefs.session.desktop ? "允许操作独立工作区" : "已禁止访问工作区"
                        value: prefs.session.desktopStatus; badge: true
                        valueColor: prefs.session.desktopStatus === "已连接" ? look.success : look.muted
                    }
                    SettingRow {
                        visible: prefs.session.desktop; divider: true; interactive: false; glyph: "layers"; tint: look.violet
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
                            width: toolName.width + 20; height: 28; radius: 7; color: look.sidebar
                            Text { font.family: look.family; id: toolName; text: modelData; anchors.centerIn: parent; font.pixelSize: 12; color: look.fg }
                        }
                    }
                }
            }
        }
    }
}
