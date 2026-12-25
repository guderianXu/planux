import QtQuick
import PlaosDesktop.WindowControls
import Plaos.Computer 1.0

Window {
    id: root
    visible: true
    // The compositor owns both dimensions when it tiles or maximizes us.
    // Recomputing height from the configured width can exceed that allocation.
    width: 480
    height: 394
    minimumWidth: 360
    minimumHeight: 320
    title: "Plaos · " + appName + " · " + workspaceNumber
    flags: Qt.Window | Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    readonly property string appName: guest.application === "plafox" ? "Plafox"
        : guest.application === "project" ? "项目程序" : "便笺"
    readonly property bool pending: guest.state === "pending"
    readonly property bool running: guest.state === "running"
    readonly property bool manual: guest.state === "manual"
    readonly property bool failed: guest.state === "failed"
    // Only initial activation is automatic. Returning control stays local.
    Component.onCompleted: if (autoApprove && !guest.shared) guest.approve()
    onVisibilityChanged: if (root.visibility === Window.Minimized) guest.pause()
    onClosing: guest.stop()

    component Action: Rectangle {
        id: action
        required property string label
        property bool primary: false
        property bool danger: false
        signal invoke()
        width: Math.max(58, caption.implicitWidth + 26)
        height: 29
        radius: 8
        color: primary ? (tap.pressed ? "#0054c7" : tap.containsMouse ? "#177efb" : "#006be6")
                       : tap.pressed ? "#c9ccd3" : tap.containsMouse ? "#dbdee4" : "#e8e9ed"
        Accessible.role: Accessible.Button
        Accessible.name: label
        Accessible.onPressAction: invoke()
        activeFocusOnTab: true
        border.width: activeFocus ? 2 : 0
        border.color: "#82baff"
        Keys.onReturnPressed: invoke()
        Keys.onSpacePressed: invoke()
        Text {
            id: caption
            anchors.centerIn: parent
            text: action.label
            font.pixelSize: 13
            font.weight: Font.Medium
            color: action.primary ? "white" : action.danger ? "#bb3235" : "#282b31"
        }
        MouseArea {
            id: tap
            anchors.fill: parent
            hoverEnabled: true
            acceptedButtons: Qt.LeftButton | Qt.RightButton
            onPressed: mouse => inputRouter.publishSurfaceEvent("computer", mouse.button, true, 1, mouse.x, mouse.y)
            onReleased: mouse => inputRouter.publishSurfaceEvent("computer", mouse.button, false, 1, mouse.x, mouse.y)
            onClicked: mouse => { if (inputRouter.isPrimaryButton(mouse.button)) action.invoke() }
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: root.visibility === Window.FullScreen ? 0 : 14
        color: "#f8f9fb"
        border.color: "#c5c8cf"
        Item {
            id: bar
            width: parent.width
            height: 40
            MouseArea {
                anchors.fill: parent
                onPressed: mouse => { if (inputRouter.isPrimaryButton(mouse.button)) root.startSystemMove() }
            }
            WindowControls {
                x: 15
                anchors.verticalCenter: parent.verticalCenter
                isPrimaryButton: button => inputRouter.isPrimaryButton(button)
                fullscreen: root.visibility === Window.FullScreen
                onCloseRequested: guest.stop()
                onMinimizeRequested: { guest.pause(); root.showMinimized() }
                onFullscreenRequested: fullscreen ? root.showNormal() : root.showFullScreen()
                onMaximizeRequested: root.visibility === Window.Maximized ? root.showNormal() : root.showMaximized()
            }
            Text {
                anchors.centerIn: parent
                text: "PlaAgent  ·  " + root.appName + "  #" + workspaceNumber
                color: "#242730"
                font.pixelSize: 14
                font.weight: Font.DemiBold
            }
        }
        Rectangle {
            anchors.top: bar.bottom
            anchors.bottom: footer.top
            x: 1
            width: parent.width - 2
            color: root.pending || root.failed ? "#f0f3f8" : "#20232a"
            Workspace {
                id: guest
                anchors.centerIn: parent
                width: Math.min(parent.width, parent.height * guest.ratio)
                height: width / guest.ratio
                visible: ready && !root.failed
            }
            Column {
                anchors.centerIn: parent
                width: parent.width - 48
                spacing: 12
                visible: !guest.ready || root.failed
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    color: root.pending || root.failed ? "#202a3d" : "white"
                    text: root.pending ? "允许 PlaAgent 操作" + root.appName + "？"
                          : root.failed ? "工作区不可用" : "正在打开" + root.appName + "…"
                }
                Text {
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    font.pixelSize: 13
                    lineHeight: 1.4
                    wrapMode: Text.Wrap
                    color: "#596478"
                    text: root.failed ? guest.problem : root.pending && guest.shared
                        ? "允许本次会话的桌面端、已授权网页和 AI 共同查看并操作 Plafox？\n"+
                          (guest.profileMode==="temporary" ? "临时配置，关闭后清除。" : (guest.profileMode==="personal" ? "个人配置" : "项目配置")+"会保留登录和下载。")+
                          " 页面内容可发送给模型。登录时请先接管。"
                        : root.pending
                        ? "只共享这个临时工作区的画面和输入。\n画面可发送给模型。应用仍能访问本机文件。\n点击预览即可接管，结束后不保留本次会话。" : ""
                }
            }
        }
        Item {
            id: footer
            height: 54
            width: parent.width
            anchors.bottom: parent.bottom
            Row {
                x: 15
                anchors.verticalCenter: parent.verticalCenter
                spacing: 7
                Rectangle {
                    anchors.verticalCenter: parent.verticalCenter
                    width: 8; height: 8; radius: 4
                    color: root.running ? "#1da569" : root.manual ? "#0675e7" : "#db9620"
                }
                Text {
                    font.pixelSize: 13
                    color: "#343947"
                    text: root.pending ? "等待授权" : root.failed ? "已停止" : root.manual ? "你在操作"
                          : root.running ? "AI 操作中" : "已暂停"
                }
            }
            Row {
                anchors.right: parent.right
                anchors.rightMargin: 13
                anchors.verticalCenter: parent.verticalCenter
                spacing: 7
                Action {
                    visible: !root.pending && !root.failed
                    label: root.running ? "暂停" : "交还 AI"
                    primary: !root.running
                    onInvoke: root.running ? guest.pause() : guest.resume()
                }
                Action {
                    visible: !root.pending && !root.failed && !root.manual
                    label: "接管"
                    onInvoke: guest.takeover()
                }
                Action {
                    label: root.pending ? "拒绝" : "结束"
                    danger: !root.pending
                    onInvoke: guest.stop()
                }
                Action {
                    visible: root.pending
                    label: "允许本次"
                    primary: true
                    onInvoke: guest.approve()
                }
            }
        }
    }
}
