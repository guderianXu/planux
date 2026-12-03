import QtQuick
import QtQuick.Controls.Basic

Item {
    id: screen
    objectName: "planuxLogin"

    property date displayedTime: new Date()

    function submit() {
        if (login.submit(password.text, confirmation.text)) {
            password.clear()
            confirmation.clear()
        }
    }

    Timer {
        interval: 1000
        repeat: true
        running: screen.visible
        onTriggered: screen.displayedTime = new Date()
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: "#468475" }
            GradientStop { position: 0.48; color: "#244f52" }
            GradientStop { position: 1; color: "#101d28" }
        }
        Rectangle {
            x: -parent.width * 0.26
            y: parent.height * 0.44
            width: parent.width * 1.55
            height: parent.height
            radius: width * 0.4
            rotation: -14
            gradient: Gradient {
                GradientStop { position: 0; color: "#367f70" }
                GradientStop { position: 0.78; color: "#183542" }
            }
        }
        Rectangle {
            x: -parent.width * 0.23
            y: parent.height * 0.59
            width: parent.width * 1.48
            height: parent.height * 0.92
            radius: width * 0.45
            rotation: 13
            gradient: Gradient {
                GradientStop { position: 0; color: "#25544f" }
                GradientStop { position: 0.73; color: "#0e222b" }
            }
        }
    }

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        y: Math.round(parent.height * 0.1)
        spacing: 3
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: screen.displayedTime.toLocaleDateString(Qt.locale("zh_CN"), "M月d日 dddd")
            color: "#ecf8f3"
            font.pixelSize: Math.round(Math.max(15, Math.min(24, screen.height * 0.028)))
            font.weight: Font.DemiBold
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: Qt.formatTime(screen.displayedTime, Qt.locale().timeFormat(Locale.ShortFormat))
            color: "#f4fff9"
            font.pixelSize: Math.round(Math.max(38, Math.min(112, screen.height * 0.14, screen.width * 0.18)))
            font.weight: Font.DemiBold
        }
    }

    component PasswordField: TextField {
        echoMode: TextInput.Password
        inputMethodHints: Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
        maximumLength: 255
        color: "#f4fff9"
        placeholderTextColor: "#cbded9"
        font.pixelSize: 15
        implicitHeight: 38
        leftPadding: 12
        rightPadding: 12
        background: Rectangle {
            radius: 9
            color: "#132e30"
            border.color: parent.activeFocus ? "#bfede0" : "#547e79"
        }
    }

    Column {
        id: form
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Math.round(Math.max(15, screen.height * 0.09))
        width: Math.min(264, screen.width - 40)
        spacing: 8
        enabled: !login.busy

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "planux"
            color: "#f4fff9"
            font.pixelSize: 20
            font.weight: Font.DemiBold
        }
        Text {
            width: parent.width
            horizontalAlignment: Text.AlignHCenter
            text: login.setup ? "首次使用，请设置桌面密码" : "输入密码进入桌面"
            color: "#cbded9"
            font.pixelSize: 14
        }
        PasswordField {
            id: password
            objectName: "loginPassword"
            width: parent.width
            placeholderText: login.setup ? "新密码" : "密码"
            Accessible.name: placeholderText
            focus: true
            onAccepted: {
                if (login.setup)
                    confirmation.forceActiveFocus()
                else
                    screen.submit()
            }
        }
        PasswordField {
            id: confirmation
            objectName: "loginConfirmation"
            width: parent.width
            visible: login.setup
            placeholderText: "确认密码"
            Accessible.name: placeholderText
            onAccepted: screen.submit()
        }
        Button {
            objectName: "loginSubmit"
            width: parent.width
            height: 38
            text: login.setup ? "设置密码并进入桌面" : "登录"
            onClicked: screen.submit()
            contentItem: Text {
                text: parent.text
                font.pixelSize: 14
                font.weight: Font.DemiBold
                color: "#ecfbf6"
                horizontalAlignment: Text.AlignHCenter
                verticalAlignment: Text.AlignVCenter
            }
            background: Rectangle {
                radius: 9
                color: parent.down ? "#295250" : "#366663"
                border.color: parent.activeFocus ? "#bfede0" : "#547e79"
            }
        }
        Text {
            objectName: "loginFeedback"
            width: parent.width
            height: Math.max(20, implicitHeight)
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            text: login.busy ? "正在验证…" : login.error
            color: login.busy ? "#cbded9" : "#ffd0c6"
            font.pixelSize: 13
            Accessible.role: Accessible.AlertMessage
        }

        Connections {
            target: login
            function onStateChanged() {
                if (!login.busy && login.error !== "" && password.length === 0)
                    password.forceActiveFocus()
            }
        }
    }
}
