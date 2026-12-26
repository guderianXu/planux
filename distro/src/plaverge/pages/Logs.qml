import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs

Rectangle {
    id: root
    required property var theme
    readonly property var book: backend.logs
    radius: 9
    color: theme.surface
    property bool newest: true
    property string result: ""
    function refresh() {
        book.filter(source.currentIndex > 0 ? source.currentText : "",
                    level.currentIndex > 0 ? level.currentText : "", search.text, newest)
        list.positionViewAtBeginning()
    }
    FileDialog {
        id: save
        title: "导出当前筛选结果"
        fileMode: FileDialog.SaveFile
        defaultSuffix: "log"
        nameFilters: ["日志文件 (*.log)", "文本文件 (*.txt)"]
        onAccepted: {
            root.result = root.book.exportFile(selectedFile) ? "已导出" : "导出失败"
            feedback.restart()
        }
    }
    Timer { id: feedback; interval: 2400; onTriggered: root.result = "" }
    component Txt: Text {
        color: root.theme.ink
        font.pixelSize: 14
        textFormat: Text.PlainText
        elide: Text.ElideRight
        verticalAlignment: Text.AlignVCenter
    }
    component Act: Button {
        id: action
        implicitHeight: 32
        horizontalPadding: 11
        opacity: enabled ? 1 : 0.45
        background: Rectangle {
            radius: 6
            color: action.hovered || action.visualFocus ? root.theme.selected : root.theme.hover
        }
        contentItem: Txt { text: action.text; color: root.theme.accent; horizontalAlignment: Text.AlignHCenter }
    }
    component Choice: ComboBox {
        id: picker
        implicitHeight: 35
        indicator: Glyph { kind: "fold"; ink: root.theme.muted; rotation: -90; x: picker.width - 25; y: (picker.height-height)/2; width: 17; height: 17 }
        Layout.preferredWidth: 118
        background: Rectangle { radius: 6; color: root.theme.surface; border.color: root.theme.line }
    }
    ColumnLayout {
        anchors.fill: parent
        anchors.margins: 15
        spacing: 12
        RowLayout {
            spacing: 7
            Txt { text: "实时日志"; font.bold: true; font.pixelSize: 17 }
            Txt { text: list.count + " 条"; color: root.theme.muted }
            Item { Layout.fillWidth: true }
            Act { text: root.book.paused ? "继续" : "暂停"; onClicked: root.book.paused = !root.book.paused }
            Act { text: root.newest ? "最新在前" : "最早在前"; onClicked: { root.newest = !root.newest; root.refresh() } }
            Act { text: "导出"; enabled: list.count > 0; onClicked: save.open() }
            Act { text: "清空"; onClicked: root.book.clear() }
        }
        RowLayout {
            spacing: 9
            Choice {
                id: source
                Accessible.name: "日志来源"
                model: ["全部来源","Mihomo","校验","应用"]
                onActivated: root.refresh()
            }
            Choice {
                id: level
                Accessible.name: "筛选级别"
                model: ["全部级别","debug","info","warning","error"]
                onActivated: root.refresh()
            }
            TextField {
                id: search
                objectName: "logQuery"
                Layout.fillWidth: true
                implicitHeight: 35
                leftPadding: 10
                placeholderText: "搜索日志内容"
                selectByMouse: true
                background: Rectangle { radius: 6; color: root.theme.inset; border.color: search.activeFocus ? root.theme.accent : root.theme.line }
                onTextChanged: debounce.restart()
                Timer { id: debounce; interval: 150; onTriggered: root.refresh() }
            }
        }
        Rectangle { Layout.fillWidth: true; implicitHeight: 1; color: root.theme.line }
        ListView {
            id: list
            objectName: "logList"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: root.visible ? root.book : null
            onCountChanged: if (root.newest && !root.book.paused && !moving) positionViewAtBeginning()
            reuseItems: true
            ScrollBar.vertical: ScrollBar {}
            delegate: Item {
                id: row
                required property int index
                required property string stamp
                required property string origin
                required property string severity
                required property string message
                width: list.width
                height: Math.max(43, content.implicitHeight + 20)
                Rectangle { width: parent.width; height: 1; anchors.bottom: parent.bottom; color: root.theme.line }
                RowLayout {
                    id: content
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.rightMargin: 12
                    y: 9
                    spacing: 10
                    Txt { text: row.stamp.slice(11); font.pixelSize: 12; color: root.theme.muted; Layout.preferredWidth: 80; Layout.alignment: Qt.AlignTop }
                    Txt { text: row.origin; font.pixelSize: 13; Layout.preferredWidth: 56; Layout.alignment: Qt.AlignTop }
                    Txt {
                        text: row.severity.toUpperCase()
                        font.bold: true
                        font.pixelSize: 11
                        Layout.preferredWidth: 57
                        Layout.alignment: Qt.AlignTop
                        color: row.severity === "info" ? root.theme.accent : row.severity === "warning" ? root.theme.warning :
                               row.severity === "debug" ? root.theme.muted : root.theme.error
                    }
                    TextEdit {
                        readOnly: true
                        selectByMouse: true
                        textFormat: TextEdit.PlainText
                        text: row.message.replace(/^(?:time="[^"]+" +)?level=\w+ +msg=/, "").replace(/^"(.*)"$/, "$1")
                        color: root.theme.ink
                        font.pixelSize: 13
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        Layout.alignment: Qt.AlignTop
                        wrapMode: TextEdit.Wrap
                    }
                    Act {
                        text: "复制"
                        implicitHeight: 25
                        horizontalPadding: 7
                        Layout.alignment: Qt.AlignTop
                        onClicked: { root.book.copy(row.index); root.result = "已复制"; feedback.restart() }
                    }
                }
            }
            Txt { anchors.centerIn: parent; visible: list.count === 0; text: "暂无匹配日志"; color: root.theme.muted }
        }
        RowLayout {
            spacing: 8
            Txt {
                Layout.fillWidth: true
                font.pixelSize: 12
                color: root.theme.muted
                text: root.result || root.book.notice || (root.book.paused ? "已暂停显示 · 缓冲 " + root.book.buffered + " 条" :
                      "最多 5000 条 · " + (root.book.recording ? "正在写入磁盘" : "仅保留在内存"))
            }
            Txt { text: "内核输出"; color: root.theme.muted; font.pixelSize: 13 }
            Choice {
                id: output
                Accessible.name: "内核日志级别"
                enabled: !backend.busy && !backend.recovering && !backend.logPending && (!backend.running || !!backend.version)
                model: ["silent","error","warning","info","debug"]
                currentIndex: model.indexOf(backend.options["log-level"])
                onActivated: backend.setLogLevel(currentText)
            }
        }
    }
}
