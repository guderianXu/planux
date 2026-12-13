import QtQuick

QtObject {
    id: sidebar
    required property var session
    property var prefs: ({})
    property var archivedChats: []
    property bool archivesLoaded: false
    property int archiveRevision: 0
    property bool loadingArchive: false

    function reload() {
        const next = bridge.sidebarPreferences()
        if (JSON.stringify(next) !== JSON.stringify(prefs)) prefs = next
    }
    function save(key, value) {
        if (!bridge.saveSidebarPreference(key, value)) return "侧栏设置保存失败"
        reload()
        return ""
    }
    function projectArchived(dir) { return !!prefs["archive:"+dir] }
    function pinOrder(a,b) { return b.pinned - a.pinned }
    readonly property var chats: session.threads.filter(t => !projectArchived(t.dir)).map(t =>
        Object.assign({}, t, {pinned:Number(prefs["chat:"+t.id] || 0)}))
    readonly property var recent: chats.slice().sort(pinOrder)
    readonly property var groups: session.projectGroups.filter(g => !projectArchived(g.dir)).map(g => ({
        dir:g.dir, name:prefs["name:"+g.dir] || g.name, pinned:Number(prefs["project:"+g.dir] || 0),
        chats:g.chats.map(t => Object.assign({},t,{pinned:Number(prefs["chat:"+t.id] || 0)})).sort(pinOrder)
    })).sort(pinOrder)
    readonly property var archivedProjects: Object.keys(prefs).filter(k => k.startsWith("archive:")).map(key => {
        const dir = key.slice(8)
        const group = session.projectGroups.find(g => g.dir === dir)
        return {dir:dir, name:prefs["name:"+dir] || group?.name || dir.split("/").pop() || "/",
                count:group ? group.chats.length : 0}
    })
    function loadArchive() {
        if (!session.online || loadingArchive) return
        archivesLoaded = true
        const revision = ++archiveRevision
        loadingArchive = true
        session.fetchThreads(true, () => revision === archiveRevision, null, function(rows) {
            if (JSON.stringify(rows) !== JSON.stringify(archivedChats)) archivedChats = rows
            loadingArchive = false
        }, function(reason) { loadingArchive = false; session.error = "无法读取归档 · " + reason })
    }
    function reset() {
        ++archiveRevision
        loadingArchive = archivesLoaded = false
        archivedChats = []
    }
    function manage(kind, key, op, value) {
        if (!session.online || session.busy) return "请等待当前任务完成"
        if (typeof key !== "string" || !key || !["project","chat"].includes(kind)) return "无效的项目或对话"
        const project = kind === "project"
        const restoring = op === "restore"
        const target = project ? (restoring ? archivedProjects : groups).find(g => g.dir === key)
                               : (restoring ? archivedChats : chats).find(t => t.id === key)
        if (!target) return "列表已变化，请刷新后重试"
        const name = typeof value === "string" ? value.trim() : ""
        if (op === "rename" && (!name || name.length > 100 || /[\x00-\x1f]/.test(name)))
            return "名称须为 1 至 100 个字符，不能换行"
        if (op === "pin" || op === "unpin") return save(kind+":"+key, op === "pin" ? String(Date.now()) : "")
        if (project) {
            if (op === "finder") {
                if (planuxFinder.pending) return "正在等待访达响应"
                planuxFinder.openFolder(key)
                return ""
            }
            if (op === "rename") return save("name:"+key, name)
            if (op === "archive" || restoring) {
                const error = save("archive:"+key, restoring ? "" : "1")
                if (!error && !restoring && session.thread && bridge.project === key) session.newChat()
                return error
            }
            return "不支持此项目操作"
        }
        if (!["rename","archive","restore"].includes(op)) return "不支持此对话操作"
        if (!bridge.acquire(key)) return "另一端正在处理这个会话，请稍后再试"
        const params = {threadId:key}
        if (op === "rename") params.name = name
        session.busy = true
        session.error = ""
        const method = op === "rename" ? "thread/name/set" : restoring ? "thread/unarchive" : "thread/archive"
        session.call(method, params, function() {
            session.busy = false
            if (key === session.thread) {
                if (op === "rename") session.caption = name
                else if (op === "archive") session.newChat()
            }
            session.refresh()
            if (archivesLoaded) loadArchive()
        }, function(reason) {
            session.busy = false
            session.error = "对话操作失败 · " + reason
        })
        return ""
    }
}
