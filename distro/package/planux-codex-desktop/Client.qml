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
    property bool needsLogin: false
    property string error: ""
    property string thread: ""
    property string turn: ""
    property string caption: ""
    property string selectedModel: ""
    property string provider: ""
    readonly property var choices: {
        let list = models.map(m => ({id:"", model:m, name:"Codex"}))
        for (let s of services.entries)
            for (let m of s.models) list.push({id:s.id, name:s.name, model:m})
        return list
    }
    readonly property var service: services.entries.find(s => s.id === provider)
    readonly property string modelLabel: provider ? (service ? service.name : "服务已移除") + " · " + selectedModel
                                               : selectedModel || "默认模型"
    onBusyChanged: if (!busy) bridge.release()
    function selectModel(id, model) {
        if (busy || !choices.some(c => c.id === id && c.model === model)) return false
        // Never route a previous provider's conversation to another endpoint.
        if (thread && id !== provider) newChat()
        provider = id
        selectedModel = model
        return true
    }
    property string desktopStatus: "已关闭"
    readonly property string skillName: "plaos-computer-use"
    readonly property string skillFile: "/etc/codex/skills/" + skillName + "/SKILL.md"
    property string skillStatus: ""
    property string skillProject: ""
    property int skillRevision: 0
    property var tools: []
    property var models: []
    property var approvals: []
    property var calls: ({})
    property int sequence: 0
    property int listRevision: 0
    property int mcpRevision: 0
    property alias threads: history
    property alias messages: transcript
    signal loginRequired()
    signal submitted()
    signal changed()

    ListModel { id: history }
    ListModel { id: transcript }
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
                client.checkDesktop()
                if (client.thread) client.resume(client.thread)
            })
        }
        function onOffline(reason) {
            client.reset()
            client.error = reason
        }
        function onProjectChanged() { client.checkSkill() }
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
    Component.onCompleted: start(bridge.desktopEnabled())
    Timer {
        interval: 8000; running: client.online && !client.busy && !client.loginPending; repeat: true
        onTriggered: { services.reload(); bridge.refreshProjects(); client.refresh() }
    }

    function reset() {
        online = false
        connecting = false
        busy = false
        calls = ({})
        approvals = []
        tools = []
        ++skillRevision
        skillProject = skillStatus = ""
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
        call("account/read", {refreshToken:false}, function(r) {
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
    function importFile(url) {
        if (loginPending || !online || busy) return
        loginPending = true
        call("config/read", {}, function(r) {
            loginPending = false
            const store = r.config.cli_auth_credentials_store
            if (store && store !== "file") { error = "当前凭据存储方式不支持文件导入"; return }
            error = bridge.importAuth(url)
            if (!error) { newChat(); provider = selectedModel = ""; start(desktop) }
        }, function() { loginPending = false; error = "无法确认本机凭据存储设置" })
    }
    function cancelLogin() {
        if (loginId) call("account/login/cancel", {loginId:loginId})
        loginPending = false
        deviceCode = verificationUrl = loginId = ""
    }
    function loadModels() {
        call("model/list", {}, function(r) {
            let visible = r.data.filter(m => !m.hidden)
            models = visible.map(m => m.model)
            let def = visible.find(m => m.isDefault)
            if (!provider && !models.includes(selectedModel)) selectedModel = def ? def.model : (models[0] || "")
        })
    }
    // Skills are scoped to a project. Match the system copy, not just a
    // repository skill with the same name. A disabled skill stays disabled.
    function checkSkill(reload) {
        if (!desktop || !online) return
        const cwd = bridge.project
        const revision = ++skillRevision
        skillStatus = "检查中"
        skillProject = ""
        call("skills/list", {cwds:[cwd], forceReload:!!reload}, function(r) {
            if (revision !== skillRevision || cwd !== bridge.project) return
            const entry = r.data.find(e => e.cwd === cwd)
            const skill = entry && entry.skills.find(s => s.name === skillName
                            && s.scope === "admin" && s.path === skillFile)
            skillStatus = !skill ? "未找到" : skill.enabled ? "已启用" : "已停用"
            if (skill && skill.enabled) skillProject = cwd
        }, function() {
            if (revision === skillRevision) skillStatus = "检查失败"
        })
    }
    function checkDesktop(reload) {
        if (!desktop || !online) return
        if (reload || skillProject !== bridge.project) checkSkill(reload)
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
    function refresh() {
        let version = ++listRevision
        call("thread/list", {limit:60, sortKey:"updated_at", sourceKinds:["cli","appServer","vscode"], archived:false,
                             currentAccountOnly:true, modelProviders:[]}, function(r) {
            if (version !== listRevision) return
            history.clear()
            for (let t of r.data)
                history.append({tid:t.id, title:(t.name || t.preview || "未命名对话").split("\n")[0],
                                directory:t.cwd || "", updated:t.updatedAt, providerId:t.modelProvider || ""})
        })
    }
    function newChat() {
        if (busy) return
        thread = turn = caption = error = ""
        transcript.clear()
        approvals = []
    }
    function failed(reason) {
        error = reason
        busy = false
        turn = ""
    }
    function options(id) {
        // Inherit the local sandbox policy, including any stricter managed settings.
        let params = {approvalPolicy:"on-request"}
        if (id) { params.modelProvider = id; params.config = services.config(id) }
        return params
    }
    function resume(id) {
        if (busy || !online) return
        let route = id === thread ? provider : ""
        for (let i=0; i<history.count; ++i)
            if (history.get(i).tid === id && history.get(i).providerId.startsWith("planux_"))
                route = history.get(i).providerId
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
            thread = t.id
            caption = t.name || t.preview || "对话"
            transcript.clear()
            turn = ""
            for (let entry of t.turns) {
                for (let item of entry.items) display(item)
                if (entry.status === "inProgress") turn = entry.id
            }
            busy = turn !== ""
            provider = route
            selectedModel = r.model || (service ? service.models[0] : models[0] || "")
            checkDesktop()
            changed()
        }, function(e) { failed(e); thread = ""; transcript.clear(); caption = "" })
    }
    function send(text, imagePath) {
        if (busy || !online || !text.trim()) return
        if (needsLogin && !provider) { loginRequired(); return }
        if (provider && (!service || !service.models.includes(selectedModel))) {
            error = "请重新选择有效的模型服务"; return
        }
        busy = true
        error = ""
        if (thread) runTurn(text, imagePath)
        else {
            let params = Object.assign(options(provider), {cwd:bridge.project})
            if (selectedModel) params.model = selectedModel
            call("thread/start", params, function(r) {
                thread = r.thread.id
                caption = text.split("\n")[0].slice(0,80)
                checkDesktop()
                runTurn(text, imagePath)
            }, failed)
        }
    }
    function runTurn(text, imagePath) {
        if (!bridge.acquire(thread)) { failed("另一端正在处理这个会话，请稍后再试"); return }
        let params = {threadId:thread, input:[{type:"text", text:text, text_elements:[]}]}
        // Codex matches ordinary GUI requests using the skill description.
        // An explicit mention also carries the verified skill path.
        if (desktop && skillProject === bridge.project && /\$plaos-computer-use(?![\w-])/.test(text))
            params.input.push({type:"skill", name:skillName, path:skillFile})
        if (imagePath) params.input.push({type:"localImage", path:imagePath})
        if (selectedModel) params.model = selectedModel
        call("turn/start", params, function(r) {
            turn = r.turn.id
            submitted()
        }, failed)
    }
    function interrupt() {
        if (turn) call("turn/interrupt", {threadId:thread, turnId:turn})
    }

    function row(id, kind, body, status, delta) {
        for (let i = transcript.count-1; i >= 0; --i) {
            if (transcript.get(i).uid !== id) continue
            transcript.setProperty(i, "body", delta ? transcript.get(i).body + body : body)
            transcript.setProperty(i, "progress", status || "")
            return
        }
        transcript.append({uid:id, kind:kind, body:body, progress:status || ""})
    }
    function display(item) {
        if (item.type === "agentMessage" || item.type === "plan") {
            if (item.text) row(item.id, "agent", item.text)
        } else if (item.type === "userMessage") {
            row(item.id, "user", item.content.map(v => v.text || (v.path ? "附件 · "+v.path.split("/").pop() : "[附件]")).join("\n"))
        } else if (item.type === "commandExecution") {
            row(item.id, "command", item.command + (item.aggregatedOutput ? "\n"+item.aggregatedOutput.slice(-5000) : ""), item.status)
        } else if (item.type === "fileChange") {
            row(item.id, "file", item.changes.map(v => v.path + "\n" + (v.diff || "").slice(0,6000)).join("\n"), item.status)
        } else if (item.type === "mcpToolCall") {
            row(item.id, "tool", (item.server === "plaos" ? "桌面控制" : item.server) + "  /  " + item.tool
                + (item.error ? "\n" + item.error.message : ""), item.status)
        }
    }
    function notify(method, p) {
        if (method === "account/login/completed") {
            if (loginId && p.loginId !== loginId) return
            loginPending = false
            loginId = deviceCode = verificationUrl = ""
            if (!p.success) error = "登录未完成，请检查账户或密钥"
            else { readAccount(); loadModels(); refresh() }
        }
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
        if (method === "turn/started") { turn = p.turn.id; busy = true }
        if (p.turnId && turn && p.turnId !== turn) return
        if (method === "item/agentMessage/delta") row(p.itemId, "agent", p.delta, "", true)
        if (method === "item/mcpToolCall/progress") {
            for (let i = transcript.count-1; i >= 0; --i) {
                if (transcript.get(i).uid === p.itemId) {
                    transcript.setProperty(i, "progress", p.message)
                    break
                }
            }
        }
        if (method === "item/started" || method === "item/completed") display(p.item)
        if (method === "turn/completed" && (!turn || p.turn.id === turn)) {
            if (p.turn.error) error = p.turn.error.message
            if (p.turn.status === "interrupted") row(p.turn.id, "tool", "已停止")
            busy = false
            turn = ""
            approvals = []
            refresh()
        }
        changed()
    }

    // Approval is per request. Never grant session-wide, policy or credential changes.
    function request(msg) {
        let p = msg.params || {}
        let description = "", kind = ""
        if (p.threadId === thread && busy && (!p.turnId || p.turnId === turn)) {
            if (msg.method === "item/tool/requestUserInput" && p.questions && p.questions.length
                    && !p.questions.some(q => q.isSecret)) {
                let questions = p.questions.map(q => ({id:msg.id, question:q, detail:q.question, answers:{}}))
                approvals = approvals.concat(questions)
                return
            } else if (msg.method === "item/commandExecution/requestApproval" && p.command) {
                kind = "执行命令"
                description = (p.cwd || bridge.project) + "\n" + p.command
            } else if (msg.method === "item/fileChange/requestApproval") {
                kind = "修改文件"
                for (let i=0; i<transcript.count; ++i)
                    if (transcript.get(i).uid === p.itemId) description = transcript.get(i).body
                if (!description) description = p.grantRoot || ""
            } else if (msg.method === "mcpServer/elicitation/request" && p.mode === "form"
                       && !Object.keys(p.requestedSchema.properties || {}).length) {
                kind = "MCP · " + p.serverName
                description = p.message
            }
        }
        if (description) {
            approvals = approvals.concat([{id:msg.id, kind:kind, detail:description + (p.reason ? "\n"+p.reason : ""),
                                            mcp:msg.method === "mcpServer/elicitation/request"}])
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
        let action = accept ? "accept" : "decline"
        bridge.send({id:a.id, result:a.mcp ? {action:action, content:accept ? {} : null, _meta:null}
                                          : {decision:action}})
    }
}
