import QtQuick
import QtQuick.Controls
import PlaosDesktop 1.0

ApplicationWindow {
    id: root
    width: 760
    height: 600
    visible: true

    QtObject {
        id: model
        property var startupIssue: ({})
        property int windowStateRevision: 1
        property string request: ""
        signal lifecycleRequested(string desktopId)
        function lifecycleFor(desktopId) {
            return { desktopId, name: "Clash Verge", windowCount: 0, label: "后台运行",
                processes: [{ role: "主进程", pid: 180, name: "clash-verge", confirmed: true }] }
        }
        function retryStartup(desktopId, attempt, compatibility) {
            request = desktopId + ":" + attempt + ":" + compatibility
        }
        function dismissStartup(desktopId, attempt) {
            if (desktopId === "app" && attempt === "35") startupIssue = {}
        }
    }

    ApplicationHealth {
        id: dialog
        manager: model
        parent: Overlay.overlay
    }
    function findItem(item, key) {
        if (item.objectName === key || item.text === key) return item
        for (const child of item.children) {
            const found = findItem(child, key)
            if (found) return found
        }
        return null
    }
    function button(key) { return findItem(dialog.contentItem, key) }
    function check(condition, description) {
        if (!condition) throw new Error(description)
    }
    Timer {
        interval: 320
        repeat: true
        running: true
        property int stage: 0
        onTriggered: {
            try {
                switch (stage++) {
                case 0:
                    root.check(!dialog.visible, "unexpected dialog")
                    model.lifecycleRequested("app")
                    break
                case 1:
                    root.check(dialog.opened && dialog.expanded && root.button("healthProcesses").count === 1, "inspection")
                    model.startupIssue = Object.assign(model.lifecycleFor("app"), { attempt: "35", reason: "图形渲染进程异常退出。" })
                    break
                case 2:
                    root.check(dialog.opened && !dialog.expanded && root.button("healthTitle").text === "Clash Verge 无法显示窗口", "failure")
                    root.button("查看详情").clicked()
                    root.check(dialog.expanded && dialog.height > 100, "details")
                    root.button("重新启动").clicked()
                    root.check(model.request === "app:35:false", "normal restart")
                    root.button("兼容模式启动").clicked()
                    root.check(model.request === "app:35:true", "compatibility")
                    model.startupIssue = Object.assign({}, model.startupIssue, {waiting: true})
                    break
                case 3:
                    root.check(!root.button("重新启动").enabled && !root.button("兼容模式启动").enabled && dialog.expanded, "double submit")
                    root.button("关闭").clicked()
                    break
                case 4:
                    root.check(!dialog.visible && !model.startupIssue.desktopId, "dismiss")
                    console.log("Application health popup passed")
                    Qt.quit()
                }
            } catch (error) {
                console.error(error)
                Qt.exit(1)
            }
        }
    }
}
