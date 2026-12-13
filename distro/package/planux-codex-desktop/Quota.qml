import QtQuick

// Only expose normalized usage windows to the UI and web companion.
Item {
    id: quota
    required property var session
    property string accountType: ""
    property var windows: []
    property int generation: 0
    property bool loading: false
    property bool failed: false
    property double updatedAt: 0
    readonly property bool signedIn: accountType === "chatgpt" || accountType === "chatgptAuthTokens"
    readonly property bool available: session.online && signedIn && !session.provider
    readonly property var selected: windows.find(w => w.minutes === 10080) || windows[0] || null
    readonly property string reason: !session.online ? "Codex CLI 未连接"
        : session.provider ? "当前模型服务未提供 Codex 额度"
        : accountType === "apiKey" ? "API Key 模式不提供订阅额度"
        : !signedIn ? "登录 ChatGPT 后查看额度"
        : loading ? "正在读取额度…" : failed ? "暂时无法获取额度" : "账户未提供额度数据"
    readonly property string summary: selected ? selected.label+" · 剩余 "+selected.remaining+"%" : reason
    readonly property var status: ({windows:windows,summary:summary,remaining:selected ? selected.remaining : null,
                                    available:available,loading:loading,failed:failed,updatedAt:updatedAt})
    function clear() {
        ++generation
        windows = []
        updatedAt = 0
        failed = loading = false
    }
    onAvailableChanged: {
        clear()
        if (available) Qt.callLater(refresh)
    }
    function period(minutes, slot) {
        if (minutes === 10080) return "每周"
        if (minutes === 1440) return "每天"
        if (!minutes) return slot === "primary" ? "主要额度" : "其他额度"
        if (minutes % 1440 === 0) return minutes/1440 + " 天"
        return minutes % 60 === 0 ? minutes/60 + " 小时" : minutes + " 分钟"
    }
    function apply(snapshot, partial) {
        if (!available || !snapshot || (snapshot.limitId && snapshot.limitId !== "codex")) return
        const rows = []
        for (const slot of ["primary","secondary"]) {
            const w = snapshot[slot]
            const old = windows.find(item => item.slot === slot)
            if (!w || !Number.isFinite(w.usedPercent)) {
                if (partial && old) rows.push(old)
                continue
            }
            const minutes = w.windowDurationMins || (partial && old ? old.minutes : 0)
            const reset = w.resetsAt || (partial && old && old.minutes === minutes ? old.reset : 0)
            if (reset && reset*1000 <= Date.now()) continue
            rows.push({slot:slot, label:period(minutes,slot), minutes:minutes, reset:reset,
                       remaining:Math.max(0,Math.min(100,100-Math.round(w.usedPercent)))})
        }
        if (partial && !snapshot.primary && !snapshot.secondary) return
        ++generation
        loading = failed = false
        windows = rows
        updatedAt = Date.now()
    }
    function refresh() {
        if (!available || loading) return
        const request = ++generation
        loading = true
        session.call("account/rateLimits/read", {excludeResetCreditDetails:true}, function(r) {
            if (request !== generation) return
            loading = false
            const snapshot = r.rateLimitsByLimitId?.codex || r.rateLimits
            if (snapshot && (!snapshot.limitId || snapshot.limitId === "codex")) apply(snapshot,false)
            else { windows = []; failed = false }
        }, function() {
            if (request !== generation) return
            loading = false
            failed = true
        })
    }
    Timer {
        running: quota.available; interval: 300000; repeat: true
        onTriggered: quota.refresh()
    }
    Timer {
        running: quota.available && quota.windows.length > 0; interval: 15000; repeat: true
        onTriggered: {
            const current = quota.windows.filter(w => !w.reset || w.reset*1000 > Date.now())
            if (current.length !== quota.windows.length) {
                quota.windows = current
                quota.refresh()
            }
        }
    }
}
