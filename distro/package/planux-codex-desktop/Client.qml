import QtQuick

Item {
    id: client
    visible: false
    property bool online: false
    property bool connecting: false
    property bool busy: false
    property bool desktop: false
    property bool loginPending: false
    property string loginId: ""
    property string deviceCode: ""
    property string verificationUrl: ""
    property string account: ""
    property alias quota: usage
    Quota { id: usage; session: client }
    property int accountRevision: 0
    property bool needsLogin: false
    property string error: ""
    property string thread: ""
    property string turn: ""
    property string caption: ""
    property string selectedModel: ""
    property string provider: ""
    property string access: "ask"
    property bool readOnlyWorkspace: false
    readonly property var accessModes: [
        {id:"ask", title:"请求批准", detail:"需要额外文件或网络权限时向你申请", icon:"shield"},
        {id:"auto", title:"帮我批准", detail:"由 Codex 自动审查权限请求，可能批准或拒绝", icon:"terminal"},
        {id:"full", title:"完全访问", detail:"无需询问即可联网和读写本机文件", icon:"warning"}
    ]
    readonly property var accessMode: accessModes.find(m => m.id === access) || accessModes[0]
    function turnAccess() {
        const full = access === "full"
        return {approvalPolicy:full ? "never" : "on-request",
                approvalsReviewer:access === "auto" ? "auto_review" : "user",
                sandboxPolicy:full ? {type:"dangerFullAccess"} :
                    {type:readOnlyWorkspace ? "readOnly" : "workspaceWrite", networkAccess:false}}
    }
    property var catalog: []
    readonly property var choices: {
        let list = catalog.slice()
        for (let s of services.entries)
            for (let m of s.models) list.push({id:s.id, name:s.name, model:m, efforts:[], fastTier:""})
        return list
    }
    readonly property var choice: choices.find(c => c.id === provider && c.model === selectedModel)
                                  || {efforts:[], fastTier:""}
    property string requestedEffort: ""
    property bool requestedFast: false
    readonly property string effort: choice.efforts.some(e => e.id === requestedEffort)
                                    ? requestedEffort : choice.defaultEffort || ""
    readonly property bool fast: !!choice.fastTier && requestedFast
    readonly property var service: services.entries.find(s => s.id === provider)
    readonly property string modelLabel: provider ? (service ? service.name : "服务已移除") + " · " + selectedModel
                                               : selectedModel || "默认模型"
    onBusyChanged: if (!busy) { runningSince = 0; bridge.release() }
    function selectModel(id, model, level, speed) {
        const target = choices.find(c => c.id === id && c.model === model)
        if (busy || !target) return false
        if (level !== undefined && level !== "" && !target.efforts.some(e => e.id === level)) return false
        if (speed !== undefined && (typeof speed !== "boolean" || (speed && !target.fastTier))) return false
        // Never route a previous provider's conversation to another endpoint.
        if (thread && id !== provider) newChat()
        if (provider !== id || selectedModel !== model) {
            requestedEffort = ""
            requestedFast = false
        }
        provider = id
        selectedModel = model
        if (level !== undefined) requestedEffort = level
        if (speed !== undefined) requestedFast = speed
        return true
    }
    property string desktopStatus: "已关闭"
    readonly property string skillName: "plaos-computer-use"
    readonly property string skillFile: "/etc/codex/skills/" + skillName + "/SKILL.md"
    property string skillStatus: ""
    property string skillProject: ""
    property int skillRevision: 0
    property var skills: []
    property var skillMenu: []
    property var serverList: []
    property string serverNote: ""
    readonly property var commands: [
        {name:"skills", title:"技能", detail:"选择当前项目的技能", icon:"layers"},
        {name:"usage", title:"使用额度", detail:"查看剩余比例和重置时间", icon:"gauge"},
        {name:"mcp", title:"MCP", detail:"查看 MCP 服务器状态", icon:"server"},
        {name:"review", title:"代码审查", detail:"准备审查当前项目更改的请求", icon:"branch",
         prompt:"请审查当前项目尚未提交的更改，按严重程度列出问题、文件位置和建议。"},
        {name:"init", title:"初始化", detail:"准备创建或完善 AGENTS.md 的请求", icon:"file",
         prompt:"请检查当前项目，为项目创建或完善 AGENTS.md，保留已有约定，补充构建、测试和代码规范。"},
        {name:"permissions", title:"访问权限", detail:"设置文件与网络操作的审批方式", icon:"shield"},
        {name:"model", title:"切换模型", detail:"选择本次对话使用的模型", icon:"layers"},
        {name:"new", title:"新对话", detail:"在当前工作目录中开始新对话", icon:"edit"},
        {name:"compact", title:"压缩上下文", detail:"压缩当前对话的上下文", icon:"chat", needsThread:true},
        {name:"archive", title:"归档", detail:"将当前对话移到已归档", icon:"archive", needsThread:true}
    ].filter(c => !c.needsThread || !!thread)
    property var tools: []
    property var approvals: []
    property var generatedInTurn: ({})
    property var streaming: ({})
    property double runningSince: 0
    property int turnOffset: 0
    property string lastReply: ""
    function durationText(ms) {
        const seconds = Math.floor(Math.max(0, ms)/1000)
        return (seconds >= 3600 ? Math.floor(seconds/3600)+"小时" : "")
            + (seconds >= 60 ? Math.floor(seconds/60)%60+"分" : "") + seconds%60+"秒"
    }
    function beginTiming(start) {
        runningSince = start
        turnOffset = transcript.count
        lastReply = ""
        generatedInTurn = ({}); streaming = ({})
    }
    function finishTiming(entry, live) {
        activities.finish(entry.status)
        const start = entry.startedAt ? entry.startedAt*1000 : runningSince
        const end = entry.completedAt ? entry.completedAt*1000 : live ? Date.now() : 0
        runningSince = 0
        let first = -1, last = -1
        for (let i = turnOffset; i < transcript.count; ++i) {
            const m = transcript.get(i)
            if (m.kind !== "agent" && m.kind !== "generated" && m.kind !== "imageLink") continue
            if (first < 0 || m.uid === lastReply) first = i
            last = i
        }
        if (first < 0) return
        const elapsed = typeof entry.durationMs === "number" ? entry.durationMs
                      : start && end ? end-start : -1
        if (elapsed >= 0) {
            transcript.setProperty(first, "durationLabel", "用时 " + (elapsed < 1000 ? "不到 1 秒" : durationText(elapsed)))
            const detail = []
            if (start) detail.push("开始于 " + Qt.formatDateTime(new Date(start),"yyyy-MM-dd HH:mm:ss"))
            if (end) detail.push("完成于 " + Qt.formatDateTime(new Date(end),"yyyy-MM-dd HH:mm:ss"))
            transcript.setProperty(first, "timeDetails", detail.join("\n"))
        }
        if (end) {
            const today = new Date(end).toDateString() === new Date().toDateString()
            transcript.setProperty(last, "completedLabel", Qt.formatDateTime(new Date(end),today ? "HH:mm" : "yyyy-MM-dd HH:mm"))
        }
    }
    property var calls: ({})
    property int sequence: 0
    property int listRevision: 0
    property int mcpRevision: 0
    property var threads: []
    property alias sidebar: sidebarState
    SidebarState { id: sidebarState; session: client }
    Connections {
        target: planuxFinder
        function onFinished(accepted, folderOnly) {
            if (!accepted) client.error = planuxFinder.notice
        }
    }
    property var projectPaths: []
    property bool listing: false
    property string firstPageKey: ""
    // The server returns most recently updated threads first. Keep that order
    // both between projects and within each project, keyed by the entire cwd.
    readonly property var projectGroups: {
        const byPath = new Map(), names = new Map(), groups = []
        function group(dir) {
            if (!byPath.has(dir)) {
                const name = dir ? dir.split("/").pop() || "/" : "未分组"
                const g = {dir:dir, name:name, chats:[]}
                byPath.set(dir, g)
                groups.push(g)
                names.set(name, (names.get(name) || 0) + 1)
            }
            return byPath.get(dir)
        }
        for (const t of threads) group(t.dir).chats.push(t)
        for (const dir of projectPaths) group(dir)
        for (const g of groups) {
            if (!g.dir || names.get(g.name) < 2) continue
            const parts = g.dir.split("/")
            let depth = 2
            while (depth < parts.length && groups.some(other => other !== g
                   && other.dir.split("/").slice(-depth).join("/") === parts.slice(-depth).join("/"))) ++depth
            g.name = parts.slice(-depth).join("/")
        }
        return groups
    }
    property alias messages: transcript
    signal loginRequired()
    signal submitted()
    signal changed()

    ListModel { id: transcript }
    ActivityLog { id: activities; session: client }
    Connections {
        target: bridge
        function onOpened() {
            client.call("initialize", {clientInfo: {name:"planux_codex", title:"Planux Codex",
                        version:"0.1.0"}, capabilities:{}}, function() {
                bridge.send({method:"initialized", params:{}})
                client.connecting = false
                client.online = true
                client.refresh()
                client.readAccount()
                client.loadModels()
                client.checkSkill()
                client.checkDesktop()
                if (client.thread) client.resume(client.thread)
            })
        }
        function onOffline(reason) {
            client.reset()
            client.error = reason
        }
        function onProjectChanged() { client.access = "ask"; client.checkSkill() }
        function onProjectsUpdated() { client.syncProjects() }
        function onMessage(packet) { client.dispatch(packet) }
    }
    Timer {
        interval: 1000
        repeat: true
        running: true
        onTriggered: {
            for (let id in client.calls)
                if (client.calls[id].deadline < Date.now())
                    client.dispatch({id:id, error:{message:"服务响应超时"}})
        }
    }
    Component.onCompleted: { syncProjects(); start(bridge.desktopEnabled()) }
    Timer {
        interval: 8000; running: client.online && !client.busy && !client.loginPending; repeat: true
        onTriggered: { services.reload(); bridge.refreshProjects(); if (!client.listing) client.refresh(true) }
    }

    function reset() {
        ++listRevision
        access = "ask"
        sidebarState.reset()
        listing = false
        firstPageKey = ""
        bridge.discardAuth()
        ++accountRevision
        usage.accountType = ""
        online = false
        connecting = false
        busy = false
        calls = ({})
        approvals = []
        tools = []
        ++skillRevision
        skillProject = skillStatus = serverNote = ""
        skills = []; skillMenu = []; serverList = []
        turn = ""
        loginPending = false
        loginId = deviceCode = verificationUrl = ""
    }
    function start(enable) {
        if (busy || connecting || loginPending) return
        reset()
        error = ""
        connecting = true
        desktop = enable && bridge.hasDesktop
        desktopStatus = desktop ? "检查中" : "已关闭"
        bridge.start(desktop)
    }
    function call(method, params, done, failed) {
        let id = ++sequence
        calls[id] = {method:method, done:done, failed:failed, deadline:Date.now()+45000}
        bridge.send({method:method, id:id, params:params})
    }
    function dispatch(msg) {
        if (msg.method !== undefined) {
            if (msg.id !== undefined) request(msg)
            else notify(msg.method, msg.params || {})
            return
        }
        let task = calls[msg.id]
        if (!task) return
        delete calls[msg.id]
        if (msg.error) {
            if (task.failed) task.failed(msg.error.message)
            else error = task.method + " · " + msg.error.message
            if (task.method === "initialize") connecting = false
        } else if (task.done) task.done(msg.result || {})
    }
    function readAccount() {
        const revision = ++accountRevision
        usage.accountType = ""
        call("account/read", {refreshToken:false}, function(r) {
            if (revision !== accountRevision) return
            usage.accountType = r.account?.type || ""
            needsLogin = !r.account && r.requiresOpenaiAuth
            account = r.account ? (r.account.email || (r.account.type === "apiKey" ? "API Key" : r.account.type))
                                : needsLogin ? "登录 ChatGPT" : "本地配置"
        })
    }
    function login() {
        if (loginPending || !online) return
        loginPending = true
        call("account/login/start", {type:"chatgptDeviceCode"}, function(r) {
            deviceCode = r.userCode
            verificationUrl = r.verificationUrl
            loginId = r.loginId
        }, function(message) { loginPending = false; error = message })
    }
    function loginKey(key) {
        if (loginPending || !online || !key.trim() || busy) return
        error = ""
        loginPending = true
        call("account/login/start", {type:"apiKey", apiKey:key.trim()}, function() {
            loginPending = false
            readAccount()
        }, function() { loginPending = false; error = "API Key 登录失败，请检查密钥和账户设置" })
    }
    function loginWithPaste() {
        if (loginPending || !online || busy || !bridge.authReady) return
        error = ""
        loginPending = true
        call("config/read", {}, function(r) {
            loginPending = false
            const store = r.config.cli_auth_credentials_store
            if (store && store !== "file") {
                bridge.discardAuth()
                error = "当前凭据存储方式不支持用 auth.json 登录"
                return
            }
            error = bridge.applyPastedAuth()
            if (!error) { newChat(); provider = selectedModel = ""; start(desktop) }
        }, function() {
            bridge.discardAuth()
            loginPending = false
            error = "无法确认本机凭据存储设置"
        })
    }
    function cancelLogin() {
        if (loginId) call("account/login/cancel", {loginId:loginId})
        loginPending = false
        deviceCode = verificationUrl = loginId = ""
    }
    function loadModels() {
        call("model/list", {}, function(r) {
            let visible = r.data.filter(m => !m.hidden)
            const labels = {none:"关闭", minimal:"最低", low:"低", medium:"中", high:"高",
                            xhigh:"极高", max:"最高", ultra:"超高", persistent:"持续"}
            catalog = visible.map(m => {
                const efforts = (m.supportedReasoningEfforts || []).map(e => {
                    const id = e.reasoningEffort
                    return {id:id, label:labels[id] || id}
                })
                const tier = (m.serviceTiers || []).find(t => t.id === "priority" || t.id === "fast")
                const fastTier = tier ? tier.id : (m.additionalSpeedTiers || []).includes("fast") ? "priority" : ""
                const def = efforts.find(e => e.id === m.defaultReasoningEffort)
                return {id:"", name:"Codex", model:m.model, efforts:efforts,
                        defaultEffort:def ? def.id : "", fastTier:fastTier}
            })
            let def = visible.find(m => m.isDefault)
            if (!provider && !catalog.some(c => c.model === selectedModel)) {
                selectedModel = def ? def.model : (catalog[0]?.model || "")
                requestedEffort = ""
                requestedFast = false
            }
        })
    }
    // Skills are scoped to a project. Match the system copy, not just a
    // repository skill with the same name. A disabled skill stays disabled.
    function checkSkill(reload) {
        if (!online) return
        const cwd = bridge.project
        const revision = ++skillRevision
        skillStatus = "检查中"
        if (skillProject !== cwd) { skills = []; skillMenu = []; skillProject = "" }
        call("skills/list", {cwds:[cwd], forceReload:!!reload}, function(r) {
            if (revision !== skillRevision || cwd !== bridge.project) return
            const entry = (r.data || []).find(e => e.cwd === cwd)
            const records = entry?.skills || []
            const system = records.find(s => s.name === skillName && s.scope === "admin" && s.path === skillFile)
            skillStatus = !system ? "未找到" : system.enabled ? "已启用" : "已停用"
            const names = new Set()
            skills = records.filter(s => {
                if (!s.enabled || !s.name || !s.path || names.has(s.name)) return false
                if (s.name === skillName && (!desktop || s !== system)) return false
                names.add(s.name)
                return true
            }).sort((a,b) => a.name.localeCompare(b.name))
            skillMenu = skills.map(s => ({
                name:s.name, title:s.interface?.displayName || s.name,
                detail:(s.interface?.shortDescription || s.shortDescription || s.description || "").slice(0,220).replace(/\s+/g," "),
                source:s.pluginId ? "插件" : ({repo:"项目",admin:"系统",system:"内置"})[s.scope] || "本地文件",
                icon:"cube"
            }))
            skillProject = cwd
        }, function() {
            if (revision !== skillRevision) return
            skillStatus = "检查失败"
            skills = []; skillMenu = []; skillProject = ""
        })
    }
    function listServers() {
        const params = {limit:100}
        if (thread) params.threadId = thread
        serverList = []
        serverNote = "正在读取服务器状态…"
        call("mcpServerStatus/list", params, function(r) {
            serverList = (r.data || []).map(s => ({
                name:s.name, count:Object.keys(s.tools || {}).length,
                status:s.toolsError || s.runtimeStatus === "failed" ? "不可用"
                       : s.runtimeStatus === "starting" ? "启动中" : Object.keys(s.tools || {}).length ? "已连接" : "暂无工具"
            }))
            serverNote = serverList.length ? "" : "未配置 MCP 服务器"
        }, function() { serverNote = "无法读取服务器状态" })
    }
    function compactThread() {
        if (busy || !thread || !online) return
        if (!bridge.acquire(thread)) { error = "另一端正在处理这个会话"; return }
        busy = true
        error = ""
        // The acknowledgement only queues compaction. Keep the thread lock until turn/completed.
        call("thread/compact/start", {threadId:thread}, function() {}, failed)
    }
    function checkDesktop(reload) {
        if (!desktop || !online) return
        if (reload) checkSkill(true)
        let revision = ++mcpRevision
        let params = {limit:100}
        if (thread) params.threadId = thread
        call("mcpServerStatus/list", params, function(r) {
            if (revision !== mcpRevision) return
            let srv = r.data.find(s => s.name === "plaos")
            tools = srv ? Object.keys(srv.tools || {}) : []
            desktopStatus = tools.length ? "已连接" : srv && srv.runtimeStatus === "starting" ? "启动中" : "未就绪"
            if (srv && srv.toolsError) error = srv.toolsError
        }, function(e) {
            if (revision !== mcpRevision) return
            tools = []
            desktopStatus = "不可用"
            error = e
        })
    }
    function syncProjects() {
        sidebarState.reload()
        const paths = bridge.projects.slice()
        if (JSON.stringify(paths) !== JSON.stringify(projectPaths)) projectPaths = paths
    }
    function refresh(periodic) {
        const version = ++listRevision
        listing = true
        fetchThreads(false, () => version === listRevision, periodic ? firstPageKey : null, function(result,key) {
            listing = false
            if (!result) return
            firstPageKey = key
            const current = thread && result.find(t => t.id === thread)
            if (current && current.title) caption = current.title
            if (JSON.stringify(result) !== JSON.stringify(threads)) threads = result
        }, function(reason) {
            listing = false
            error = "无法刷新对话 · " + reason
        })
        if (periodic && sidebarState.archivesLoaded) sidebarState.loadArchive()
    }
    function fetchThreads(archived, valid, previous, done, failedList) {
        const result = [], seen = new Set(), cursors = new Set()
        let key = ""
        function page(cursor) {
            const params = {limit:60, sortKey:"updated_at", sourceKinds:["cli","appServer","vscode"],
                            archived:archived, currentAccountOnly:true, modelProviders:[]}
            if (cursor) params.cursor = cursor
            call("thread/list", params, function(r) {
                if (!valid()) return
                for (const t of r.data) {
                    if (seen.has(t.id)) continue
                    seen.add(t.id)
                    result.push({id:t.id, title:(t.name || t.preview || "未命名对话").split("\n")[0],
                                 dir:t.cwd ? bridge.projectPath(t.cwd) : "", updated:t.updatedAt, providerId:t.modelProvider || ""})
                }
                if (!cursor) {
                    key = JSON.stringify([result, r.nextCursor])
                    if (key === previous) { done(null,key); return }
                }
                if (r.nextCursor) {
                    if (cursors.has(r.nextCursor)) { failedList("分页信息重复"); return }
                    cursors.add(r.nextCursor)
                    page(r.nextCursor)
                    return
                }
                done(result,key)
            }, failedList)
        }
        page("")
    }
    function newChat() {
        if (busy) return
        access = "ask"
        thread = turn = caption = error = ""
        transcript.clear(); photos.clear()
        generatedInTurn = ({}); streaming = ({})
        approvals = []
    }
    function failed(reason) {
        error = reason
        busy = false
        turn = ""
    }
    function options(id) {
        // Inherit the local sandbox policy, including any stricter managed settings.
        let params = {approvalPolicy:"on-request", approvalsReviewer:"user"}
        if (id) { params.modelProvider = id; params.config = services.config(id) }
        return params
    }
    function resume(id) {
        if (busy || !online) return
        let route = id === thread ? provider : ""
        const saved = threads.find(t => t.id === id)
        if (saved && saved.providerId.startsWith("planux_")) route = saved.providerId
        if (route && !services.entries.some(s => s.id === route)) {
            error = "请先重新添加这个会话使用的模型服务"
            return
        }
        if (!bridge.acquire(id)) { error = "另一端正在处理这个会话，请稍后再打开"; return }
        busy = true
        error = ""
        // Setting modelProvider on resume also overrides Codex's persisted model.
        // Supply the definition only, so both the route and model are restored.
        let params = Object.assign(options(route), {threadId:id})
        delete params.modelProvider
        call("thread/resume", params, function(r) {
            let t = r.thread
            if (!bridge.setProject(t.cwd)) {
                busy = false
                newChat()
                error = "项目目录已不可用"
                return
            }
            access = "ask"
            readOnlyWorkspace = r.sandbox?.type === "readOnly"
            thread = t.id
            caption = t.name || t.preview || "对话"
            transcript.clear(); photos.clear()
            turn = ""
            for (let entry of t.turns) {
                beginTiming(entry.startedAt ? entry.startedAt*1000 : 0)
                for (let item of entry.items) display(item)
                if (entry.status === "inProgress") turn = entry.id
                else finishTiming(entry, false)
            }
            busy = turn !== ""
            provider = route
            selectedModel = r.model || (service ? service.models[0] : catalog[0]?.model || "")
            requestedEffort = r.reasoningEffort || ""
            requestedFast = r.serviceTier === "priority" || r.serviceTier === "fast"
            checkDesktop()
            changed()
        }, function(e) { failed(e); thread = ""; transcript.clear(); photos.clear(); caption = "" })
    }
    function send(text, images) {
        if (busy || !online || (!text.trim() && !images.length)) return
        if (needsLogin && !provider) { loginRequired(); return }
        if (provider && (!service || !service.models.includes(selectedModel))) {
            error = "请重新选择有效的模型服务"; return
        }
        busy = true
        error = ""
        beginTiming(Date.now())
        if (thread) runTurn(text, images)
        else {
            let params = Object.assign(options(provider), {cwd:bridge.project})
            if (selectedModel) params.model = selectedModel
            call("thread/start", params, function(r) {
                if (sidebarState.projectArchived(bridge.project))
                    sidebarState.save("archive:"+bridge.project, "")
                readOnlyWorkspace = r.sandbox?.type === "readOnly"
                thread = r.thread.id
                caption = text.trim() ? text.split("\n")[0].slice(0,80) : "图片 · " + images.length
                checkDesktop()
                runTurn(text, images)
            }, failed)
        }
    }
    function runTurn(text, images) {
        if (!bridge.acquire(thread)) { failed("另一端正在处理这个会话，请稍后再试"); return }
        let params = Object.assign({threadId:thread, input:[]},turnAccess())
        if (text.trim()) params.input.push({type:"text", text:text, text_elements:[]})
        // Resolve explicit mentions against this project's enabled CLI records.
        // No path supplied by the editor or the browser is trusted.
        if (skillProject === bridge.project && text.includes("$")) {
            const plain = text.replace(/```[\s\S]*?(?:```|$)|`[^`\n]*`/g," ")
            const tokens = new Set(plain.split(/[\s，。！？、；：,!?;()（）]+/).map(t => t.replace(/\.$/,"")))
            for (const s of skills) {
                if (tokens.has("$"+s.name))
                    params.input.push({type:"skill", name:s.name, path:s.path})
            }
        }
        for (const url of images) params.input.push({type:"image", url:url})
        if (selectedModel) params.model = selectedModel
        if (effort) params.effort = effort
        // Explicitly reset a previous priority turn when switching Fast off.
        if (choice.fastTier) params.serviceTier = fast ? choice.fastTier : "default"
        call("turn/start", params, function(r) {
            turn = r.turn.id
            submitted()
        }, failed)
    }
    function interrupt() {
        if (turn) call("turn/interrupt", {threadId:thread, turnId:turn})
    }

    function messageRow(id, kind, body, status, photoIds) {
        return {uid:id, kind:kind, body:body, progress:status || "", photoIds:photoIds || "",
                durationLabel:"", timeDetails:"", completedLabel:"", steps:[], unfolded:false}
    }
    function row(id, kind, body, status, delta, photoIds) {
        for (let i = transcript.count-1; i >= 0; --i) {
            if (transcript.get(i).uid !== id) continue
            if (transcript.get(i).kind !== kind) transcript.setProperty(i, "kind", kind)
            transcript.setProperty(i, "body", delta ? transcript.get(i).body + body : body)
            if (!delta) transcript.setProperty(i, "photoIds", photoIds || "")
            transcript.setProperty(i, "progress", status || "")
            return
        }
        transcript.append(messageRow(id, kind, body, status, photoIds))
    }
    // Split completed replies in reading order. Resolve local image targets
    // through Photos only, never by passing a model-provided URL to Qt.
    function reply(id, text) {
        lastReply = id
        delete streaming[id]
        // A full message may be delivered more than once for the same item.
        // Replace all its fragments together, including a former image-only reply.
        const prefix = id+"#image-part-"
        for (let i = transcript.count-1; i >= turnOffset; --i) {
            const uid = transcript.get(i).uid
            if (uid === id) break
            if (uid.startsWith(prefix)) transcript.remove(i)
        }
        if (!text.includes("](")) { row(id, "agent", text); return }
        const links = /```[\s\S]*?(?:```|$)|~~~[\s\S]*?(?:~~~|$)|`[^`\n]*`|(!?)\[([^\]\n]*)\]\(<?((?:[^\n()<>]|\([^()\n]*\))+?\.(?:png|jpe?g|webp))>?\)/gi
        let parts = [], offset = 0, match
        function addText(s) {
            if (s.trim()) parts.push({kind:"agent", body:s.trim(), photoIds:""})
        }
        while ((match = links.exec(text)) !== null) {
            if (!match[3] || text[match.index-1] === "\\") continue
            const target = match[3]
            if (/^[a-z][\w+.-]*:/i.test(target) && !/^(sandbox:|file:\/\/\/)/i.test(target)) continue
            const embedded = !!match[1]
            const image = photos.reference(thread, bridge.project, target, embedded)
            addText(text.slice(offset, match.index))
            offset = links.lastIndex
            if (image && generatedInTurn[image]) {
                // Move the tool result into the reply instead of showing it twice.
                for (let i = transcript.count-1; i >= 0; --i) {
                    if (transcript.get(i).uid === generatedInTurn[image]) {
                        transcript.remove(i); break
                    }
                }
                delete generatedInTurn[image]
            }
            const label = match[2] || target.split("/").pop() || "图片"
            const kind = embedded ? "generated" : "imageLink"
            parts.push({kind:image ? kind : "agent", body:image ? label : label+"（图片不可用）", photoIds:image})
        }
        if (!offset) { row(id, "agent", text); return }
        addText(text.slice(offset))
        let index = transcript.count
        for (let i = transcript.count-1; i >= 0; --i) {
            if (transcript.get(i).uid === id) { transcript.remove(i); index = i; break }
        }
        parts.forEach((part, i) => transcript.insert(index+i,
            messageRow(i ? prefix+i : id, part.kind, part.body, "", part.photoIds)))
    }
    function display(item) {
        if (item.type === "agentMessage" || item.type === "plan") {
            if (item.text) reply(item.id, item.text)
        } else if (item.type === "imageGeneration" && item.status === "completed") {
            const image = photos.generated(thread, item.savedPath || "", item.result || "")
            if (image) {
                generatedInTurn[image] = item.id
                row(item.id, "generated", "生成的图片", "", false, image)
            } else row(item.id, "agent", "生成的图片不可用")
        } else if (item.type === "userMessage") {
            let ids = [], lines = []
            for (const v of item.content) {
                if (v.type === "image" && v.url) {
                    const id = photos.remember(v.url)
                    if (id) { ids.push(id); continue }
                }
                if (v.type === "skill") continue
                if (v.text) lines.push(v.text)
                else if (v.type !== "text") lines.push(v.path ? "附件 · " + v.path.split("/").pop() : "[附件]")
            }
            row(item.id, "user", lines.join("\n"), "", false, ids.join(","))
        } else activities.update(item)
    }
    function notify(method, p) {
        if (method === "account/login/completed") {
            if (loginId && p.loginId !== loginId) return
            loginPending = false
            loginId = deviceCode = verificationUrl = ""
            if (!p.success) error = "登录未完成，请检查账户或密钥"
            else { readAccount(); loadModels(); refresh() }
        }
        if (method === "skills/changed" && online) checkSkill(true)
        if (method === "account/rateLimits/updated") usage.apply(p.rateLimits,true)
        if (method === "account/updated" && online) readAccount()
        if (method === "mcpServer/startupStatus/updated" && desktop && p.name === "plaos"
                && (!p.threadId || p.threadId === thread)) {
            if (p.status === "ready" && p.threadId && !tools.length) checkDesktop()
            else if (p.status === "failed" || p.status === "cancelled") {
                tools = []
                desktopStatus = "未就绪"
                if (p.error) error = p.error
            }
        }
        if (method === "serverRequest/resolved") approvals = approvals.filter(a => a.id !== p.requestId)
        if (!thread || p.threadId !== thread) return
        if (method === "turn/started") {
            turn = p.turn.id; busy = true
            beginTiming(p.turn.startedAt ? p.turn.startedAt*1000 : runningSince || Date.now())
        }
        if (p.turnId && turn && p.turnId !== turn) return
        if (method === "item/agentMessage/delta") {
            streaming[p.itemId] = true
            row(p.itemId, "agent", p.delta, "", true)
        }
        if (method === "item/commandExecution/outputDelta") activities.appendOutput(p.itemId, p.delta)
        if (method === "item/mcpToolCall/progress") activities.appendOutput(p.itemId, p.message+"\n")
        if (method === "item/fileChange/patchUpdated")
            activities.update({id:p.itemId, type:"fileChange", status:"inProgress", changes:p.changes})
        if (method === "item/started" && p.item.type === "agentMessage") {
            // Wait for the authoritative text before resolving Markdown references.
            if (p.item.text) {
                streaming[p.item.id] = true
                row(p.item.id, "agent", p.item.text)
            }
        } else if (method === "item/started" || method === "item/completed") display(p.item)
        if (method === "turn/completed" && (!turn || p.turn.id === turn)) {
            for (let i = transcript.count-1; i >= turnOffset; --i) {
                const m = transcript.get(i)
                if (m && streaming[m.uid]) reply(m.uid, m.body)
            }
            finishTiming(p.turn, true)
            if (p.turn.error) error = p.turn.error.message
            if (p.turn.status === "interrupted") row(p.turn.id, "notice", "已停止")
            busy = false
            turn = ""
            approvals = []
            refresh()
        }
        changed()
    }

    // Only offer explicit paths and network access. Do not translate wildcard,
    // special or deny rules into a broader grant.
    function permissionRequest(profile) {
        const grant = {}, lines = []
        if (profile?.network?.enabled === true) {
            grant.network = {enabled:true}
            lines.push("允许访问网络")
        }
        const fs = profile?.fileSystem
        if (fs) {
            const paths = {read:[],write:[]}
            if (Array.isArray(fs.entries)) {
                for (const entry of fs.entries) {
                    if (entry.path?.type !== "path" || !["read","write"].includes(entry.access)) return null
                    paths[entry.access].push(entry.path.path)
                }
            } else {
                paths.read = fs.read || []
                paths.write = fs.write || []
            }
            for (const access of ["read","write"]) {
                if (!Array.isArray(paths[access])) return null
                for (const path of paths[access]) {
                    if (typeof path !== "string" || !path.startsWith("/")) return null
                    lines.push((access === "write" ? "读写 " : "读取 ") + JSON.stringify(path))
                }
            }
            if (paths.read.length || paths.write.length) grant.fileSystem = paths
        }
        return lines.length ? {grant:grant, description:lines.join("\n")+"\n仅限本轮任务。"} : null
    }

    // Approval is per request. Never grant session-wide, policy or credential changes.
    function request(msg) {
        let p = msg.params || {}
        let description = "", kind = "", permissions = null
        if (p.threadId === thread && busy && (!p.turnId || p.turnId === turn)) {
            if (msg.method === "item/tool/requestUserInput" && p.questions && p.questions.length
                    && !p.questions.some(q => q.isSecret)) {
                let questions = p.questions.map(q => ({id:msg.id, question:q, detail:q.question, answers:{}}))
                approvals = approvals.concat(questions)
                return
            } else if (msg.method === "item/permissions/requestApproval") {
                const request = permissionRequest(p.permissions)
                if (request) {
                    kind = "扩展权限"
                    permissions = request.grant
                    description = request.description
                }
            } else if (msg.method === "item/commandExecution/requestApproval" && p.command) {
                kind = "执行命令"
                description = (p.cwd || bridge.project) + "\n" + p.command
            } else if (msg.method === "item/fileChange/requestApproval") {
                kind = "修改文件"
                description = activities.approvalText(p.itemId)
                if (!description) description = p.grantRoot || ""
            } else if (msg.method === "mcpServer/elicitation/request" && p.mode === "form"
                       && !Object.keys(p.requestedSchema.properties || {}).length) {
                kind = "MCP · " + p.serverName
                description = p.message
            }
        }
        if (description) {
            approvals = approvals.concat([{id:msg.id, kind:kind, detail:description + (p.reason ? "\n"+p.reason : ""),
                                            permissions:permissions, mcp:msg.method === "mcpServer/elicitation/request"}])
        } else if (msg.method === "item/permissions/requestApproval") {
            bridge.send({id:msg.id, result:{permissions:{}, scope:"turn"}})
            error = "已拒绝扩展权限请求"
        } else if (msg.method === "mcpServer/elicitation/request") {
            bridge.send({id:msg.id, result:{action:"decline", content:null, _meta:null}})
            error = "暂不支持此 MCP 表单，已拒绝"
        } else {
            bridge.send({id:msg.id, error:{code:-32601, message:"Unsupported client request"}})
            error = "未执行不支持的请求 · " + msg.method
        }
    }
    function answer(accept, text) {
        if (!approvals.length) return
        let a = approvals[0]
        if (a.question) {
            let answers = a.answers
            if (accept) answers[a.question.id] = {answers:[text]}
            if (accept && approvals.length > 1 && approvals[1].id === a.id) {
                approvals[1].answers = answers
                approvals = approvals.slice(1)
            } else {
                approvals = approvals.filter(other => other.id !== a.id)
                bridge.send({id:a.id, result:{answers:accept ? answers : {}}})
            }
            return
        }
        approvals = approvals.slice(1)
        if (a.permissions) {
            bridge.send({id:a.id, result:{permissions:accept ? a.permissions : {}, scope:"turn"}})
            return
        }
        let action = accept ? "accept" : "decline"
        bridge.send({id:a.id, result:a.mcp ? {action:action, content:accept ? {} : null, _meta:null}
                                          : {decision:action}})
    }
}
