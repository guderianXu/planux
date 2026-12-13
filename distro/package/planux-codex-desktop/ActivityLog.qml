import QtQuick

// Consecutive operations share one transcript row. A late completion updates
// its original step even if the assistant has already started a new message.
QtObject {
    required property var session
    readonly property var rows: session.messages
    readonly property int outputLimit: 16000

    function locate(id) {
        for (let i=rows.count-1; i>=session.turnOffset; --i) {
            const group = rows.get(i)
            if (group.kind !== "activity") continue
            for (let j=group.steps.count-1; j>=0; --j)
                if (group.steps.get(j).sourceId === id) return {index:i, steps:group.steps, at:j}
        }
        return null
    }
    function summarize(index) {
        const steps = rows.get(index).steps
        let running = 0, failed = 0, stopped = 0, commands = 0, files = 0
        for (let i=0; i<steps.count; ++i) {
            const s = steps.get(i)
            if (s.state === "inProgress") ++running
            if (s.state === "failed" || s.state === "declined") ++failed
            if (s.state === "interrupted") ++stopped
            if (s.category === "command") ++commands
            if (s.category === "file") ++files
        }
        const n = steps.count
        let title = running ? "正在执行 " + running + " 项操作" : "执行了 " + n + " 项操作"
        if (commands === n) title = running ? "正在运行命令" : n === 1 ? "运行了命令" : "运行了 " + n + " 条命令"
        else if (files === n) title = running ? "正在修改文件" : "文件变更 · " + n + " 个文件"
        if (failed) title += " · " + failed + " 项未成功"
        if (stopped) title += " · 已停止"
        rows.setProperty(index, "body", title)
        rows.setProperty(index, "progress", running ? "inProgress" : failed ? "failed" : stopped ? "interrupted" : "completed")
    }
    function fileStep(change, status) {
        const diff = change.diff || "", kind = change.kind?.type || "update"
        const lines = diff.replace(/\n$/, "").split("\n")
        let plus = 0, minus = 0
        if (kind === "add") plus = diff ? lines.length : 0
        else if (kind === "delete") minus = diff ? lines.length : 0
        else for (const line of lines) {
            if (line.startsWith("+") && !line.startsWith("+++ ")) ++plus
            if (line.startsWith("-") && !line.startsWith("--- ")) ++minus
        }
        const done = status === "completed"
        const verb = kind === "add" ? (done ? "已创建" : "创建") : kind === "delete" ? (done ? "已删除" : "删除")
                   : (done ? "已编辑" : "编辑")
        return {category:"file", title:verb+" "+change.path.split("/").pop(), note:"+"+plus+"  −"+minus,
                detail:change.path, output:diff.slice(0,outputLimit) + (diff.length > outputLimit ? "\n…差异已截断" : "")}
    }
    function update(item) {
        const status = item.status || "completed"
        let changes = []
        if (item.type === "commandExecution") {
            const command = item.command || item.scriptPath || "命令"
            const meta = []
            if (item.cwd) meta.push(item.cwd)
            if (typeof item.exitCode === "number") meta.push("退出码 " + item.exitCode)
            if (typeof item.durationMs === "number") meta.push((item.durationMs/1000).toFixed(1)+" 秒")
            changes.push({category:"command", title:command.replace(/\s+/g," ").trim().slice(0,220),
                          detail:command + (meta.length ? "\n"+meta.join("  ·  ") : ""), note:"",
                          output:(item.aggregatedOutput || "").slice(-outputLimit)})
        } else if (item.type === "fileChange") {
            changes = (item.changes || []).map(c => fileStep(c,status))
            if (!changes.length) changes.push({category:"file", title:"文件变更", detail:"", note:"", output:""})
        } else if (item.type === "mcpToolCall" || item.type === "dynamicToolCall") {
            const service = item.server === "plaos" ? "桌面控制" : item.server || item.namespace || "工具"
            const title = service + " / " + item.tool
            changes.push({category:"tool", title:title, detail:title, note:"", output:item.error?.message || ""})
        } else return

        const existing = locate(item.id)
        let index = existing ? existing.index : rows.count-1
        if (!existing && (index < session.turnOffset || rows.get(index).kind !== "activity")) {
            index = rows.count
            rows.append(session.messageRow("activity:"+item.id, "activity", ""))
        }
        const steps = rows.get(index).steps
        let at = existing ? existing.at : steps.count
        while (at > 0 && steps.get(at-1).sourceId === item.id) --at
        for (const c of changes) {
            const prev = at < steps.count && steps.get(at).sourceId === item.id ? steps.get(at) : null
            c.sourceId = item.id
            c.state = status
            c.opened = !!prev && prev.opened
            if (prev && !c.output) c.output = prev.output
            if (prev) steps.set(at,c)
            else steps.insert(at,c)
            ++at
        }
        while (at < steps.count && steps.get(at).sourceId === item.id) steps.remove(at)
        summarize(index)
    }
    function appendOutput(id, delta) {
        const found = locate(id)
        if (!found || !delta) return
        const s = found.steps.get(found.at)
        if (s.state === "inProgress")
            found.steps.setProperty(found.at,"output",(s.output + delta).slice(-outputLimit))
    }
    function approvalText(id) {
        const found = locate(id)
        if (!found) return ""
        const details = []
        for (let i=0; i<found.steps.count; ++i) {
            const s = found.steps.get(i)
            if (s.sourceId === id) details.push(s.detail+"\n"+s.output)
        }
        return details.join("\n").trim()
    }
    function finish(status) {
        for (let i=session.turnOffset; i<rows.count; ++i) {
            const group = rows.get(i)
            if (group.kind !== "activity" || group.progress !== "inProgress") continue
            for (let j=0; j<group.steps.count; ++j)
                if (group.steps.get(j).state === "inProgress")
                    group.steps.setProperty(j,"state",status === "failed" ? "failed" : "interrupted")
            summarize(i)
        }
    }
}
