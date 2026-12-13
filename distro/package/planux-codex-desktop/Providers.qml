import QtQuick
import QtQuick.Controls

Column {
    id: panel
    required property var session
    spacing: 19
    signal pageReset()
    property string issue: ""
    property string editing: ""
    property bool form: false
    property string notice: ""
    readonly property var presets: [
        {title:"OpenAI", name:"OpenAI API", glyph:"chat", tint:look.success, url:"https://api.openai.com/v1", models:""},
        {title:"DeepSeek", name:"DeepSeek", glyph:"cloud", tint:look.accent, url:"https://api.deepseek.com", models:"deepseek-flash, deepseek-v4-pro"},
        {title:"Ollama", name:"Ollama", glyph:"terminal", tint:look.violet, url:"http://127.0.0.1:11434/v1", models:""},
        {title:"自定义服务", name:"", glyph:"plus", tint:look.muted, url:"", models:""}
    ]
    function populate(id, title, url, modelIds) {
        confirm.stop()
        issue = notice = ""
        editing = id
        nameField.text = title
        endpoint.text = url
        models.text = modelIds
        secret.clear()
        form = true
        pageReset()
        if (!title) nameField.focusInput()
        else if (!modelIds) models.focusInput()
        else secret.focusInput()
    }
    function openPreset(index) {
        const p = presets[index]
        populate("", p.name, p.url, p.models)
    }
    function reset() {
        confirm.stop()
        editing = issue = notice = ""
        form = false
        secret.clear()
        pageReset()
    }
    Timer { id: confirm; interval: 3600 }
    Timer { id: feedback; interval: 3000; onTriggered: panel.notice = "" }
    Hint { visible: !!panel.notice; text: panel.notice; color: look.success }
    Column {
        visible: !panel.form; width: parent.width; spacing: 11
        Hint { heading: true; text: "我的服务" }
        SettingGroup {
            SettingRow {
                glyph: "layers"; text: "Codex"; interactive: false
                detail: panel.session.needsLogin ? "请先在账户与登录中完成登录" : panel.session.account || "本机配置"
                value: panel.session.catalog.length + " 个模型"
            }
            Repeater {
                model: services.entries
                delegate: SettingRow {
                    required property var modelData
                    glyph: "server"; tint: look.violet; text: modelData.name
                    divider: true; detail: modelData.url
                    value: modelData.models.length + " 个模型"
                    enabled: !panel.session.busy
                    onClicked: panel.populate(modelData.id, modelData.name, modelData.url, modelData.models.join(", "))
                }
            }
        }
    }
    Column {
        visible: !panel.form; width: parent.width; spacing: 11
        Hint { heading: true; text: "添加服务" }
        Grid {
            width: parent.width; columns: 2; spacing: 10
            Repeater {
                model: panel.presets
                delegate: SettingGroup {
                    required property var modelData
                    required property int index
                    width: (parent.width-10)/2
                    SettingRow {
                        glyph: modelData.glyph; text: modelData.title; tint: modelData.tint
                        enabled: !panel.session.busy
                        onClicked: panel.openPreset(index)
                    }
                }
            }
        }
        Hint { text: panel.session.busy ? "请在任务结束后修改模型服务。" : "支持流式 Responses API。跨服务切换模型会新建对话，原会话仍可从历史记录打开。" }
    }
    Column {
        width: parent.width; visible: panel.form; spacing: 14
        Tool { glyph: "back"; text: panel.editing ? "编辑服务" : "添加服务"; help: "返回服务列表"; onClicked: panel.reset() }
        SettingField { id: nameField; label: "服务名称"; placeholder: "模型选择器中显示的名称"; readOnly: !!panel.editing; limit: 36 }
        SettingField { id: endpoint; label: "服务地址"; placeholder: "https://example.org/v1"; readOnly: !!panel.editing; limit: 1024 }
        SettingField { id: models; label: "模型 ID"; placeholder: "多个模型用逗号分隔"; limit: 1024 }
        SettingField { id: secret; label: "API Key"; secretMode: TextInput.Password; limit: 4096
                       placeholder: panel.editing ? "留空保留现有密钥" : "本机模型可留空" }
        Hint { warning: !!panel.issue; text: panel.issue || "任务和项目上下文将发送到此地址。请仅添加可信服务，密钥会保存在本机用户私有文件中。" }
        Row {
            spacing: 8
            Tool { text: "保存服务"; accent: true
                   enabled: !panel.session.busy && !!nameField.text.trim() && !!endpoint.text.trim() && !!models.text.trim()
                   onClicked: {
                       panel.issue = services.save(nameField.text, endpoint.text, models.text, secret.text)
                       if (!panel.issue) {
                           panel.reset()
                           panel.notice = "已保存，可在对话中选择新模型。"
                           feedback.restart()
                       }
                   } }
            Tool { text: "取消"; onClicked: panel.reset() }
            Tool { visible: !!panel.editing; enabled: !panel.session.busy
                   text: confirm.running ? "确认移除" : "移除服务"; ink: look.warning
                   onClicked: {
                       if (!confirm.running) { confirm.start(); return }
                       if (services.remove(panel.editing)) panel.reset()
                       else panel.issue = "无法移除服务"
                   } }
        }
    }
}
