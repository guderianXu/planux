import QtQuick
import QtQuick.Window

QtObject {
    id: host
    required property var parentWindow
    required property var transitionDock
    property int serial: 0
    property var editorWindows: []
    property var activeEditorWindow: null
    property bool closingAllEditors: false
    readonly property var editorWindowRecords: editorWindows.map(function(window) {
        return {path: window.documentPath || window.untitledKey, title: window.fileName + (window.documentModified ? " — 已编辑" : ""),
            minimized: window.visibility === Window.Minimized || window.compositorState.minimized === true,
            current: host.activeEditorWindow === window}
    })
    function showEditor(path) {
        const selected = editorWindows.filter(function(window) { return (window.documentPath || window.untitledKey) === path })
        const window = selected.length ? selected[0] : path ? null : activeEditorWindow || editorWindows[editorWindows.length - 1]
        if (window) window.showFixture("text-editor")
        else if (!path.startsWith("untitled:")) editText(path)
    }
    function hideEditors() {
        for (const window of editorWindows)
            if (window.fixtureVisible && window.visibility !== Window.Minimized && window.compositorState.minimized !== true) window.minimizeFixture()
    }
    function requestCloseEditors() { closingAllEditors = true; closeNextEditor() }
    function closeNextEditor() {
        if (!editorWindows.length) { closingAllEditors = false; return }
        const window = editorWindows[editorWindows.length - 1]
        if (window.documentModified) window.showFixture("text-editor")
        window.requestClose()
    }
    signal editorActivated()
    signal editorClosed()
    function editText(path) {
        for (var i = 0; i < editorWindows.length; ++i) {
            if (path && editorWindows[i].documentPath === path) {
                editorWindows[i].showFixture("text-editor")
                return
            }
        }
        const component = Qt.createComponent(Qt.resolvedUrl("TextEditorWindow.qml"))
        if (component.status !== Component.Ready) { console.warn(component.errorString()); return }
        const window = component.createObject(host, {
            documentPath: path, untitledKey: "untitled:" + (++serial), parentWindow: host.parentWindow,
            transitionDock: host.transitionDock, x: parentWindow.contentGlobalOrigin.x + 76 + 20 * (serial % 8),
            y: parentWindow.contentGlobalOrigin.y + 54 + 18 * (serial % 8)
        })
        if (!window) return
        window.documentRequested.connect(function(file) { host.editText(file) })
        editorWindows = editorWindows.concat([window])
        window.activeChanged.connect(function() {
            if (window.active) { host.activeEditorWindow = window; host.editorActivated() }
        })
        window.closeCancelled.connect(function() { host.closingAllEditors = false })
        window.documentClosed.connect(function() {
            host.editorWindows = host.editorWindows.filter(function(item) { return item !== window })
            if (host.activeEditorWindow === window) host.activeEditorWindow = host.editorWindows.length ? host.editorWindows[host.editorWindows.length - 1] : null
            host.editorClosed()
            Qt.callLater(function() {
                window.destroy()
                if (host.closingAllEditors) host.closeNextEditor()
            })
        })
        window.showFixture("text-editor")
    }
}
