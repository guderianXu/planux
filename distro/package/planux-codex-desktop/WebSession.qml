import QtQuick

// This client lives in its own process. Only Codex history and settings
// are shared with the native window, never the selection or the draft.
Item {
    id: session
    // Send resolved colors only. The browser chooses its own system variant.
    Appearance { id: light; systemDark: false }
    Appearance { id: dark; systemDark: true; options: light.options }
    Connections {
        target: bridge
        function onProjectsUpdated() { light.options = bridge.appearanceSettings() }
    }
    function paletteFor(style) {
        const result = {dark:style.dark}
        for (const key of ["bg","fg","sidebar","field","hover","line","accent","accentText",
                           "tint","muted","warning","success","violet"])
            result[key] = String(style[key])
        return result
    }
    readonly property var appearance: ({light:paletteFor(light),dark:paletteFor(dark),
                                        family:light.options.family || "",chatSize:light.chatSize,codeSize:light.codeSize})
    property int revision: 0
    property int pendingUpload: 0
    function finishUpload(result) {
        if (pendingUpload) web.reply(pendingUpload, result)
        pendingUpload = 0
    }
    Client {
        id: client
        onThreadChanged: ++session.revision
        onTurnChanged: ++session.revision
        onApprovalsChanged: ++session.revision
        onBusyChanged: {
            ++session.revision
            if (!busy) session.finishUpload({error:error || "发送失败，请重试"})
        }
        onSubmitted: session.finishUpload({ok:true})
        onLoginRequired: error = "请先在本机登录，或选择已配置的模型服务"
    }
    function state() {
        const history = client.sidebar.recent.map(t => ({id:t.id, title:t.title, dir:t.dir, pinned:!!t.pinned}))
        const groups = client.sidebar.groups.map(g => ({dir:g.dir, name:g.name, pinned:!!g.pinned, ids:g.chats.map(t => t.id)}))
        const projects = Array.from(new Set([bridge.project].concat(groups.map(g => g.dir).filter(d => !!d))))
        const rows = []
        for (let i=0; i<client.messages.count; ++i) {
            const m = client.messages.get(i)
            const steps = []
            for (let j=0; j<m.steps.count; ++j) {
                const s = m.steps.get(j)
                steps.push({id:s.sourceId, kind:s.category, title:s.title, status:s.state,
                            note:s.note, detail:s.detail, output:s.output})
            }
            rows.push({id:m.uid, kind:m.kind, body:m.body, status:m.progress, steps:steps,
                       duration:m.durationLabel, timeDetails:m.timeDetails, completed:m.completedLabel,
                       images:m.photoIds ? m.photoIds.split(",") : []})
        }
        let a = client.approvals[0]
        return {appearance:appearance, revision:String(revision), online:client.online, busy:client.busy, canStop:!!client.turn,
                runningSince:client.runningSince, quota:client.quota.status, skills:client.skillMenu,
                commands:client.commands, accessModes:client.accessModes,
                servers:client.serverList, serverNote:client.serverNote,
                thread:client.thread, title:client.caption, projects:projects, project:bridge.project,
                messages:rows, history:history, groups:groups, error:client.error, choices:client.choices,
                archivedProjects:client.sidebar.archivedProjects,
                archivedChats:client.sidebar.archivedChats.map(t => ({id:t.id, title:t.title, dir:t.dir})),
                loadingArchive:client.sidebar.loadingArchive, finderPending:planuxFinder.pending,
                provider:client.provider, model:client.selectedModel, needsLogin:client.needsLogin,
                effort:client.effort, fast:client.fast,
                approval:a ? {title:a.question ? a.question.header : a.kind, detail:a.detail,
                              question:!!a.question, options:a.question ? a.question.options || [] : []} : null}
    }
    function perform(p) {
        if (p.action === "state") return state()
        if (p.action === "image") {
            const url = client.thread && p.thread === client.thread && typeof p.id === "string"
                        ? photos.lookup(p.id) : ""
            return url ? {url:url} : {error:"图片已不可用，请重新打开对话"}
        }
        if (p.revision !== String(revision) || !client.online) return {error:"当前会话已变化，请刷新后重试"}
        if (p.action === "usage") { client.quota.refresh(); return {ok:true} }
        if (p.action === "servers") { client.listServers(); return {ok:true} }
        if (p.action === "compact" && !client.busy && client.thread) {
            client.compactThread()
            return client.error ? {error:client.error} : {ok:true}
        }
        if (p.action === "archiveList") {
            client.sidebar.loadArchive()
            return {ok:true}
        }
        if (p.action === "manage") {
            const error = client.sidebar.manage(p.kind, p.target, p.op, p.name)
            if (error) return {error:error}
            ++revision
            return {ok:true}
        }
        if (p.action === "stop" && client.turn) client.interrupt()
        else if (p.action === "answer" && client.approvals.length && typeof p.accept === "boolean") {
            if (p.accept && client.approvals[0].question && (typeof p.text !== "string" || !p.text.trim()))
                return {error:"请输入回答"}
            client.answer(p.accept, p.text || "")
        } else if (client.busy) return {error:"请等待任务完成"}
        else if (p.action === "new" && typeof p.project === "string" && p.project.startsWith("/")) {
            if (!bridge.setProject(p.project)) return {error:"项目目录已不可用"}
            client.newChat()
        } else if (p.action === "resume" && client.sidebar.chats.some(t => t.id === p.thread)) {
            client.resume(p.thread)
        } else if (p.action === "send" && typeof p.text === "string" && (p.text.trim() || p.images?.length)) {
            if (p.provider !== client.provider && client.thread) return {error:"切换模型服务前请新建对话"}
            const access = p.access === undefined ? "ask" : p.access
            if (!client.accessModes.some(mode => mode.id === access) || (access === "full" && p.confirmFull !== true))
                return {error:"请确认当前对话的访问权限"}
            const result = photos.uploads(p.images || [])
            if (result.error) return {error:result.error}
            if (!client.selectModel(p.provider, p.model, p.effort, p.fast))
                return {error:"请重新选择模型、思考强度或 Fast 模式"}
            if (client.needsLogin && !client.provider) return {error:"请在本机登录 Codex"}
            client.access = access
            client.send(p.text, Array.from(result.images))
            if (!client.busy) return {error:client.error || "发送失败，请重试"}
        } else return {error:"该操作当前不可用"}
        ++revision
        return {ok:true}
    }
    Connections {
        target: web
        function onRequest(id, body) {
            const result = session.perform(body)
            if (body.images?.length && result.ok) session.pendingUpload = id
            else web.reply(id, result)
        }
    }
}
