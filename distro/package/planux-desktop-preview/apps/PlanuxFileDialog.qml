import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import MacosDesktop 1.0

Dialog {
    id: picker
    property bool saving: false
    property var browser: null
    signal chosen(string path)
    title: saving ? "另存为" : "打开文件"
    modal: true
    anchors.centerIn: parent
    width: Math.min(620, parent.width - 24)
    height: Math.min(460, parent.height - 24)
    function choose(save, path) {
        saving = save
        if (!browser) browser = planuxApps.createBrowser(picker)
        const slash = path.lastIndexOf("/")
        if (slash >= 0) browser.setPath(path.slice(0, slash) || "/")
        filename.text = save ? (path.slice(slash + 1) || "未命名.txt") : ""
        open()
        if (save) { filename.forceActiveFocus(); filename.selectAll() }
    }
    function submit() {
        if (!confirm.enabled) return
        const path = browser.currentPath.replace(/\/$/, "") + "/" + filename.text
        accept()
        chosen(path)
    }
    Connections {
        target: picker.browser
        function onCurrentPathChanged() { if (!picker.saving) filename.clear() }
    }
    contentItem: ColumnLayout {
        RowLayout {
            Button { text: "主目录"; onClicked: picker.browser.setPath(picker.browser.homePath) }
            Button { text: "桌面"; onClicked: picker.browser.setPath(picker.browser.desktopPath) }
            Button { text: "上一级"; enabled: !!picker.browser && picker.browser.canGoUp; onClicked: picker.browser.goUp() }
            Label { Layout.fillWidth: true; text: picker.browser ? picker.browser.currentPath : ""; elide: Text.ElideLeft; textFormat: Text.PlainText }
        }
        ListView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            model: picker.browser
            clip: true
            ScrollBar.vertical: ScrollBar {}
            delegate: ItemDelegate {
                required property string path
                required property string name
                required property bool isDirectory
                width: ListView.view.width
                height: 34
                highlighted: !isDirectory && filename.text === name
                contentItem: Label { text: (isDirectory ? "▸  " : "    ") + name; textFormat: Text.PlainText; elide: Text.ElideMiddle }
                onClicked: {
                    if (isDirectory) picker.browser.setPath(path)
                    else filename.text = name
                }
                onDoubleClicked: if (!isDirectory && !picker.saving) picker.submit()
            }
        }
        Label {
            Layout.fillWidth: true
            visible: text !== ""
            text: picker.browser && picker.browser.errorMessage || (picker.saving ? "请输入新名称，已有文件将保留。" : "")
            textFormat: Text.PlainText
            elide: Text.ElideMiddle
        }
        RowLayout {
            TextField { id: filename; Layout.fillWidth: true; placeholderText: "文件名"; onAccepted: picker.submit() }
            Button { text: "取消"; onClicked: picker.reject() }
            Button {
                id: confirm
                text: picker.saving ? "保存" : "打开"
                enabled: !!picker.browser && !picker.browser.loading && !!filename.text.trim()
                         && !filename.text.includes("/") && filename.text !== "." && filename.text !== ".."
                onClicked: picker.submit()
            }
        }
    }
}
