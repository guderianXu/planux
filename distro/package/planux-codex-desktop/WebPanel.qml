import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs

Column {
    id: panel
    spacing: 18
    property string cert: ""
    property string pem: ""
    property bool network: false
    property bool pickingKey: false
    readonly property bool secure: web.ready ? web.address.startsWith("https:") : network
    FileDialog {
        id: files
        title: panel.pickingKey ? "选择 TLS 私钥" : "选择 TLS 证书链"
        nameFilters: panel.pickingKey ? ["私钥 (*.pem *.key *.PEM *.KEY)", "所有文件 (*)"]
                                      : ["证书链 (*.pem *.crt *.cer *.PEM *.CRT *.CER)", "所有文件 (*)"]
        onAccepted: {
            if (panel.pickingKey) panel.pem = bridge.localPath(selectedFile)
            else panel.cert = bridge.localPath(selectedFile)
        }
    }
    SettingGroup {
        SettingRow {
            glyph: "globe"; interactive: false
            text: web.ready ? (panel.secure ? "网络访问" : "本机访问") : "网页服务"
            detail: web.ready ? web.address : web.active ? "正在连接本机服务" : "启用后可在浏览器中访问本机项目和会话"
            value: web.ready ? "运行中" : web.active ? "启动中" : "已关闭"; badge: true
            valueColor: web.ready ? look.success : look.muted
        }
    }
    Column {
        visible: !web.active; width: parent.width; spacing: 12
        Hint { heading: true; text: "访问范围" }
        SettingGroup {
            SettingRow {
                glyph: "monitor"; text: "仅本机"; detail: "监听 127.0.0.1，可通过加密隧道远程使用"
                chosen: !panel.network; onClicked: panel.network = false
            }
            SettingRow {
                glyph: "lock"; tint: look.success; text: "网络访问 · HTTPS"; detail: "监听所有 IPv4 网卡，需配置证书和私钥"
                divider: !chosen; chosen: panel.network; onClicked: panel.network = true
            }
        }
        SettingGroup {
            visible: panel.network
            SettingRow { glyph: "file"; text: "证书链"; detail: panel.cert || "与访问主机名匹配的 PEM 文件"
                         onClicked: { panel.pickingKey = false; files.open() } }
            SettingRow { glyph: "key"; text: "私钥"; divider: true; detail: panel.pem || "选择无口令的 PEM 私钥"
                         onClicked: { panel.pickingKey = true; files.open() } }
        }
        Row {
            spacing: 12
            SettingField {
                id: port; label: "监听端口"; width: 138; text: String(web.port)
                placeholder: "1024–65535"; limit: 5
                validator: RegularExpressionValidator { regularExpression: /[0-9]{1,5}/ }
                hints: Qt.ImhDigitsOnly
                readonly property bool valid: acceptable && Number(text) >= 1024 && Number(text) <= 65535
            }
            Tool { text: "开启网页"; height: 37; accent: true; anchors.bottom: parent.bottom
                   enabled: port.valid && (!panel.network || (!!panel.cert && !!panel.pem))
                   onClicked: web.start(Number(port.text), panel.network, panel.cert, panel.pem) }
        }
        Hint { visible: !port.valid; warning: true; text: "端口范围为 1024 至 65535。" }
    }
    Column {
        width: parent.width; visible: web.ready; spacing: 13
        Hint { heading: true; text: "连接到网页" }
        Hint { text: panel.secure ? "请用证书对应的主机名替换地址中的占位文字，然后在浏览器中输入访问码。"
                                  : "在浏览器中打开上方地址，粘贴访问码即可连接。" }
        Row {
            spacing: 8
            Tool { glyph: "copy"; text: copied.running ? "已复制" : "复制访问码"; accent: true
                   onClicked: { web.copyKey(); copied.restart() }
                   Timer { id: copied; interval: 1800 } }
            Tool { visible: !panel.secure; text: copiedUrl.running ? "已复制地址" : "复制地址"; outline: true
                   onClicked: { bridge.copy(web.address); copiedUrl.restart() }
                   Timer { id: copiedUrl; interval: 1800 } }
            Tool { text: "停止服务"; ink: look.warning; onClicked: web.stop() }
        }
    }
    Hint { visible: !!web.error; text: web.error; warning: true }
    Hint { text: "持有访问码的人可以查看会话、发送任务和审批命令。请勿分享访问码。停止服务后，访问码随即失效。" }
}
