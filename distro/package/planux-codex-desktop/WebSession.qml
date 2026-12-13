import QtQuick

// This client lives in its own process. Only Codex history and settings
// are shared with the native window, never the selection or the draft.
Item {
    id: session
    property int revision: 0
    Client {
        id: client
        onThreadChanged: ++session.revision
        onTurnChanged: ++session.revision
        onApprovalsChanged: ++session.revision
        onBusyChanged: ++session.revision
        onLoginRequired: error = "请先在本机登录，或选择已配置的模型服务"
    }
    function state() {
        let history = [], rows = [], projects = bridge.projects.slice()
        for (let i=0; i<client.threads.count; ++i) {
            const t = client.threads.get(i)
            history.push({id:t.tid, title:t.title, dir:t.directory})
            if (t.directory && !projects.includes(t.directory)) projects.push(t.directory)
        }
        for (let i=0; i<client.messages.count; ++i) {
            const m = client.messages.get(i)
            rows.push({kind:m.kind, body:m.body, status:m.progress})
        }
        let a = client.approvals[0]
        return {revision:String(revision), online:client.online, busy:client.busy, canStop:!!client.turn,
                thread:client.thread, title:client.caption, projects:projects, project:bridge.project,
                messages:rows, history:history, error:client.error, choices:client.choices,
                provider:client.provider, model:client.selectedModel, needsLogin:client.needsLogin,
                approval:a ? {title:a.question ? a.question.header : a.kind, detail:a.detail,
                              question:!!a.question, options:a.question ? a.question.options || [] : []} : null}
    }
    function perform(p) {
        if (p.action === "state") return state()
        if (p.revision !== String(revision) || !client.online) return {error:"当前会话已变化，请刷新后重试"}
        if (p.action === "stop" && client.turn) client.interrupt()
        else if (p.action === "answer" && client.approvals.length && typeof p.accept === "boolean") {
            if (p.accept && client.approvals[0].question && (typeof p.text !== "string" || !p.text.trim()))
                return {error:"请输入回答"}
            client.answer(p.accept, p.text || "")
        } else if (client.busy) return {error:"请等待任务完成"}
        else if (p.action === "new" && typeof p.project === "string" && p.project.startsWith("/")) {
            if (!bridge.setProject(p.project)) return {error:"项目目录已不可用"}
            client.newChat()
        } else if (p.action === "resume" && state().history.some(t => t.id === p.thread)) {
            client.resume(p.thread)
        } else if (p.action === "send" && typeof p.text === "string" && p.text.trim()) {
            if (p.provider !== client.provider && client.thread) return {error:"切换模型服务前请新建对话"}
            if (!client.selectModel(p.provider, p.model)) return {error:"请重新选择模型"}
            if (client.needsLogin && !client.provider) return {error:"请在本机登录 Codex"}
            client.send(p.text, "")
        } else return {error:"该操作当前不可用"}
        ++revision
        return {ok:true}
    }
    Connections {
        target: web
        function onRequest(id, body) { web.reply(id, session.perform(body)) }
    }
}
