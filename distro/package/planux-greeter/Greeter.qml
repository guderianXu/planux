import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes

Item {
    id: screen
    objectName: "planuxLogin"

    property Item problem: null
    property date displayedTime: new Date()
    property url wallpaperSource: "file:///usr/share/planux/wallpapers/tide-moon.png"
    readonly property bool compact: height < 570

    function submit() {
        if (login.submit(username.text, password.text, confirmation.text)) {
            password.clear()
            confirmation.clear()
        }
    }

    Timer {
        interval: 1000
        repeat: true
        running: screen.visible && !login.setup
        onTriggered: screen.displayedTime = new Date()
    }

    Rectangle {
        anchors.fill: parent
        color: "#0b1c38"
        visible: wallpaper.status !== Image.Ready
    }
    Image {
        id: wallpaper
        objectName: "loginWallpaper"
        anchors.fill: parent
        source: screen.wallpaperSource
        fillMode: Image.PreserveAspectCrop
        clip: true
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0; color: "#14041533" }
                GradientStop { position: 0.45; color: "#00041533" }
                GradientStop { position: 1; color: login.setup ? "#24041533" : "#74041533" }
            }
        }
    }

    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        visible: !login.setup && screen.height > 380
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

    component Symbol: Shape {
        id: symbol
        required property string outline
        property color ink: "#cedfff"
        property real extent: 19
        width: 24
        height: 24
        scale: extent / 24
        ShapePath {
            fillColor: "transparent"
            strokeColor: symbol.ink
            strokeWidth: 1.8
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: symbol.outline }
        }
    }

    component Field: TextField {
        id: field
        required property string label
        required property string iconPath
        property bool secret: false
        readonly property bool invalid: screen.problem === field
        readonly property bool narrow: width < 300

        width: parent.width
        implicitHeight: screen.compact ? 46 : 54
        color: "#f8fbff"
        selectionColor: "#536f9c"
        selectedTextColor: "#ffffff"
        placeholderTextColor: "#aebfdd"
        font.pixelSize: narrow ? 14 : 15
        leftPadding: login.setup ? (narrow ? 84 : 120) : 46
        rightPadding: secret ? 44 : 14
        verticalAlignment: TextInput.AlignVCenter
        Accessible.name: label
        echoMode: secret && !reveal.pressed ? TextInput.Password : TextInput.Normal
        inputMethodHints: secret ? Qt.ImhHiddenText | Qt.ImhSensitiveData | Qt.ImhNoPredictiveText
                                 : Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | Qt.ImhLatinOnly
        onTextEdited: {
            if (screen.problem === field || (field === password && screen.problem === confirmation))
                screen.problem = null
        }
        onActiveFocusChanged: if (activeFocus) viewport.showField(field)

        background: Rectangle {
            radius: 13
            color: field.activeFocus ? "#8c0a1c3b" : field.hovered ? "#750e2145" : "#65091a37"
            border.width: field.activeFocus ? 2 : 1
            border.color: field.invalid ? "#ffb8a7" : field.activeFocus ? "#a4d7ff" : "#36d0e1ff"
        }
        Symbol {
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            visible: !field.narrow || !login.setup
            ink: field.invalid ? "#ffb8a7" : field.activeFocus ? "#bce4ff" : "#c0d5f5"
            outline: field.iconPath
        }
        Text {
            visible: login.setup
            anchors.left: parent.left
            anchors.leftMargin: field.narrow ? 14 : 44
            anchors.verticalCenter: parent.verticalCenter
            text: field.label
            font.pixelSize: 14
            font.weight: Font.Medium
            color: "#f3f7ff"
            Accessible.ignored: true
        }
        Button {
            id: reveal
            objectName: field.objectName + "Reveal"
            visible: field.secret
            enabled: field.length > 0
            focusPolicy: Qt.TabFocus
            width: 38
            height: 38
            anchors.verticalCenter: parent.verticalCenter
            anchors.right: parent.right
            anchors.rightMargin: 5
            Accessible.name: "按住查看" + field.label
            ToolTip.visible: hovered && enabled && !pressed
            ToolTip.delay: 600
            ToolTip.text: Accessible.name
            background: Rectangle {
                radius: 9
                color: reveal.pressed || reveal.hovered ? "#20ffffff" : "transparent"
                border.color: reveal.visualFocus ? "#bce4ff" : "transparent"
            }
            contentItem: Item {
                Symbol {
                    anchors.centerIn: parent
                    ink: reveal.enabled ? "#e1efff" : "#91a8cc"
                    outline: "M2 12Q6 5 12 5Q18 5 22 12Q18 19 12 19Q6 19 2 12Z "
                           + "M15 12A3 3 0 1 1 9 12A3 3 0 1 1 15 12"
                           + (reveal.pressed ? " M4 3L20 21" : "")
                }
            }
        }
    }

    Flickable {
        id: viewport
        anchors.fill: parent
        contentWidth: width
        contentHeight: Math.max(height, panel.height + 24)
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        function showField(field) {
            if (contentHeight <= height)
                return
            const y = field.mapToItem(contentItem, 0, 0).y
            const bottom = y + field.height + 12
            if (y < contentY)
                contentY = Math.max(0, y - 12)
            else if (bottom > contentY + height)
                contentY = Math.min(contentHeight - height, bottom - height)
        }

        Item {
            id: panel
            objectName: "loginPanel"
            readonly property int inset: login.setup ? (width < 380 ? 18 : 32) : 0
            readonly property int topPadding: login.setup ? (screen.compact ? 20 : 32) : 0
            anchors.horizontalCenter: parent.horizontalCenter
            y: Math.round(login.setup ? (parent.height - height) / 2
                                      : Math.max(12, parent.height * 0.91 - height))
            width: Math.min(login.setup ? 444 : 300, screen.width - 28)
            height: form.height + 2 * topPadding

            Rectangle {
                visible: login.setup
                anchors.fill: parent
                radius: screen.compact ? 23 : 30
                border.color: "#60d5e6ff"
                gradient: Gradient {
                    GradientStop { position: 0; color: "#ee314e7e" }
                    GradientStop { position: 0.45; color: "#ef203960" }
                    GradientStop { position: 1; color: "#ed102343" }
                }
            }

            Column {
                id: form
                y: panel.topPadding
                width: panel.width - 2 * panel.inset
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 0
                enabled: !login.busy

                Column {
                    width: parent.width
                    spacing: screen.compact ? 3 : 6
                    bottomPadding: screen.compact ? 16 : 26

                    Image {
                        anchors.horizontalCenter: parent.horizontalCenter
                        visible: login.setup && screen.height >= 425
                        source: "boot-mark.svg"
                        width: screen.compact ? 76 : 96
                        height: Math.round(width * 0.6)
                        sourceSize.width: Math.round(width * Screen.devicePixelRatio)
                        fillMode: Image.PreserveAspectFit
                    }
                    Text {
                        width: parent.width
                        topPadding: login.setup && !screen.compact ? 7 : 0
                        horizontalAlignment: Text.AlignHCenter
                        text: login.setup ? "欢迎使用 Planux" : login.account
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: "#f8fbff"
                        font.pixelSize: login.setup ? (screen.compact ? 24 : 29) : 22
                        font.weight: Font.DemiBold
                    }
                    Text {
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                        text: login.setup ? "创建本机账户，用于登录和解锁桌面" : "输入密码进入桌面"
                        color: "#d1dff5"
                        font.pixelSize: 14
                        wrapMode: Text.Wrap
                    }
                }

                Column {
                    width: parent.width
                    spacing: screen.compact ? 9 : 12
                    Field {
                        id: username
                        objectName: "loginUsername"
                        visible: login.setup
                        label: "用户名"
                        iconPath: "M16 7.5A4 4 0 1 1 8 7.5A4 4 0 1 1 16 7.5M4 21Q4 15 12 15Q20 15 20 21"
                        text: login.setup && login.account !== "planux" ? login.account : ""
                        placeholderText: width < 350 ? "例如 planux" : "以小写字母开头，例如 planux"
                        focus: login.setup
                        onAccepted: password.forceActiveFocus()
                    }
                    Field {
                        id: password
                        objectName: "loginPassword"
                        label: "密码"
                        iconPath: "M7 10V7A5 5 0 0 1 17 7V10M6 10H18Q20 10 20 12V19Q20 21 18 21H6Q4 21 4 19V12Q4 10 6 10ZM12 14V17"
                        secret: true
                        placeholderText: login.setup ? "输入密码" : "密码"
                        focus: !login.setup
                        onAccepted: {
                            if (login.setup)
                                confirmation.forceActiveFocus()
                            else
                                screen.submit()
                        }
                    }
                    Field {
                        id: confirmation
                        objectName: "loginConfirmation"
                        visible: login.setup
                        label: "确认密码"
                        iconPath: "M12 2L20 5V11Q20 18 12 22Q4 18 4 11V5ZM8.5 12L11 14.5L16 9.5"
                        secret: true
                        placeholderText: "再次输入密码"
                        onAccepted: screen.submit()
                    }
                }

                Text {
                    objectName: "loginFeedback"
                    width: parent.width
                    height: Math.max(screen.compact ? 30 : 36, implicitHeight + 8)
                    verticalAlignment: Text.AlignVCenter
                    wrapMode: Text.Wrap
                    text: screen.problem ? login.error : ""
                    color: "#ffd0c6"
                    font.pixelSize: 13
                    Accessible.role: Accessible.AlertMessage
                }

                Button {
                    id: submitButton
                    objectName: "loginSubmit"
                    width: parent.width
                    height: screen.compact ? 44 : 50
                    text: login.busy ? (login.setup ? "正在创建账户…" : "正在登录…")
                                     : (login.setup ? "创建账户并进入桌面" : "登录")
                    onClicked: screen.submit()
                    contentItem: Item {
                        Row {
                            anchors.centerIn: parent
                            spacing: 8
                            Text {
                                anchors.verticalCenter: parent.verticalCenter
                                text: submitButton.text
                                font.pixelSize: 16
                                font.weight: Font.DemiBold
                                color: "#102d50"
                            }
                            Symbol {
                                visible: !login.busy
                                anchors.verticalCenter: parent.verticalCenter
                                ink: "#102d50"
                                outline: "M4 12H20M13 5L20 12L13 19"
                            }
                        }
                    }
                    background: Rectangle {
                        radius: 13
                        antialiasing: true
                        color: submitButton.down ? "#91bef1" : submitButton.hovered ? "#d9efff" : "#bddfff"
                        border.color: submitButton.visualFocus ? "#ffffff" : "transparent"
                        border.width: 2
                    }
                    onActiveFocusChanged: if (activeFocus) viewport.showField(submitButton)
                }
            }
        }
    }

    Connections {
        target: login
        function onStateChanged() {
            if (login.busy || login.error === "") {
                screen.problem = null
                return
            }
            screen.problem = login.nameError ? username
                : (login.setup && password.text !== confirmation.text ? confirmation : password)
            screen.problem.forceActiveFocus()
            screen.problem.selectAll()
        }
    }
}
