import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

ApplicationWindow {
    id: auth
    title: "Planux 授权"
    readonly property int dialogWidth: commandPreview.length ? Math.min(560, Screen.width - 48) : 424
    readonly property int dialogHeight: Math.max(320,form.implicitHeight+48)
    width: dialogWidth; height: dialogHeight
    minimumWidth: dialogWidth; maximumWidth: dialogWidth
    minimumHeight: dialogHeight; maximumHeight: dialogHeight
    flags: Qt.Dialog | Qt.WindowTitleHint | Qt.WindowCloseButtonHint
    visible: true
    property bool approved: false
    SystemPalette { id: systemColors }
    readonly property bool dark: systemColors.window.hslLightness < 0.5
    readonly property color ink: dark ? "#f3f5fc" : "#1e2533"
    readonly property color muted: dark ? "#bfc6d5" : "#536073"
    color: dark ? "#23252a" : "#f8f9fc"
    function finish(accept) {
        if (approved || (accept && !reviewOnly && !password.length)) return
        approved=accept
        Qt.exit(accept ? 0 : 1)
    }
    onClosing: function(event) { event.accepted=false; finish(false) }
    Shortcut { sequence: "Escape"; onActivated: auth.finish(false) }
    ColumnLayout {
        id: form
        anchors.fill: parent; anchors.margins: 24; spacing: 10
        RowLayout {
            spacing: 14
            Rectangle {
                width: 44; height: 44; radius: 12; color: "#3669dc"
                Rectangle { x: 15; y: 9; width: 14; height: 18; radius: 7; color: "transparent"; border.color: "white"; border.width: 2 }
                Rectangle { x: 11; y: 18; width: 22; height: 17; radius: 4; color: "white"
                    Rectangle { anchors.centerIn: parent; width: 3; height: 7; radius: 2; color: "#3669dc" }
                }
            }
            ColumnLayout {
                spacing: 3
                Label { text: "需要管理员授权"; color: auth.ink; font.pixelSize: 19; font.bold: true }
                Label { text: accountName+"  ·  "+actionId; Layout.maximumWidth: 301; elide: Text.ElideMiddle; textFormat: Text.PlainText; color: auth.muted; font.pixelSize: 13 }
            }
        }
        Label {
            Layout.fillWidth: true; wrapMode: Text.Wrap; color: auth.ink; font.pixelSize: 14
            text: actionDetail; textFormat: Text.PlainText
        }
        ScrollView {
            visible: commandPreview.length > 0
            Layout.fillWidth: true
            Layout.minimumWidth: 0
            Layout.preferredHeight: Math.min(160, Math.max(62, preview.contentHeight + 24))
            clip: true
            ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
            TextArea {
                id: preview
                objectName: "commandPreview"
                text: commandPreview
                textFormat: TextEdit.PlainText
                readOnly: true
                selectByMouse: true
                wrapMode: TextEdit.WrapAnywhere
                font.family: "monospace"
                font.pixelSize: 13
                padding: 10
                color: auth.ink
                background: Rectangle { radius: 8; color: auth.dark ? "#16191f" : "#e9edf4" }
            }
        }
        TextField {
            id: password; visible: !reviewOnly; objectName: "password"; Layout.fillWidth: true; Layout.preferredHeight: 40
            placeholderText: "输入当前账户的密码"; placeholderTextColor: auth.muted
            color: auth.ink; echoMode: TextInput.Password; passwordMaskDelay: 0
            inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
            maximumLength: 255; leftPadding: 12; focus: !reviewOnly
            background: Rectangle { radius: 8; color: auth.dark ? "#16191f" : "#ffffff"; border.color: password.activeFocus ? "#4185f5" : "#858b95" }
            onAccepted: auth.finish(true)
        }
        Label { visible: !reviewOnly; text: "若未设置登录密码，请先由系统管理员初始化。"; color: auth.muted; font.pixelSize: 12 }
        RowLayout {
            Layout.fillWidth: true; spacing: 10
            Item { Layout.fillWidth: true }
            Button { text: "取消"; Layout.preferredWidth: 88; onClicked: auth.finish(false) }
            Button {
                id: confirm; text: reviewOnly ? "批准一次" : "授权"; Layout.preferredWidth: 94; enabled: reviewOnly || password.length>0
                contentItem: Label { text: confirm.text; color: "white"; horizontalAlignment: Text.AlignHCenter; verticalAlignment: Text.AlignVCenter }
                background: Rectangle { radius: 7; color: confirm.enabled ? (confirm.down ? "#1f4ab0" : "#3169de") : "#8795af" }
                onClicked: auth.finish(true)
            }
        }
    }
}
