import QtQuick
import QtQuick.Controls
import PlaosDesktop 1.0
import Planux.Audio 1.0

Column {
    id: pane
    spacing: SettingsLayout.sectionSpacing

    AudioMixer {
        id: mixer
        objectName: "sessionAudioMixer"
        active: pane.visible
    }

    component Heading: Text {
        width: pane.width
        font.pixelSize: 13
        font.weight: Font.DemiBold
        color: ThemeTokens.textStrong
    }

    component Note: Text {
        width: pane.width
        font.pixelSize: 12
        color: ThemeTokens.mutedText
        wrapMode: Text.WordWrap
        textFormat: Text.PlainText
    }

    Heading { text: "应用音量" }
    Note {
        visible: !mixer.ready || mixer.applications.length === 0
        text: !mixer.ready ? (mixer.error || "正在连接声音服务…") : "当前没有应用正在播放声音。"
    }
    Note {
        visible: mixer.ready && mixer.error.length > 0
        color: ThemeTokens.errorText
        text: mixer.error
    }
    Rectangle {
        width: parent.width
        implicitHeight: appRows.implicitHeight
        visible: implicitHeight > 0
        color: SettingsLayout.groupColor
        radius: SettingsLayout.groupRadius
        Column {
            id: appRows
            width: parent.width
            Repeater {
                model: mixer.applications
                delegate: Item {
                    id: app
                    required property string modelData
                    required property int index
                    readonly property var level: mixer.levels[modelData] || ({})
                    width: appRows.width
                    height: 80

                    Rectangle {
                        x: 14; width: parent.width - 28; height: 1
                        visible: app.index > 0
                        color: SettingsLayout.groupDivider
                    }
                    Text {
                        x: 14; y: 12
                        width: Math.max(0, amount.x - x - 8)
                        text: (app.level.name || "") + (app.level.count > 1 ? "  ·  " + app.level.count + " 路播放" : "")
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: ThemeTokens.textStrong
                        font.pixelSize: 13
                    }
                    Text {
                        id: amount
                        anchors.right: mute.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: mute.verticalCenter
                        text: app.level.writable ? Math.round(volume.pressed ? volume.value : app.level.volume || 0) + "%" : "只读"
                        color: ThemeTokens.mutedText
                        font.pixelSize: 12
                    }
                    Button {
                        id: mute
                        objectName: "appMute-" + app.modelData
                        anchors.right: parent.right
                        anchors.rightMargin: 10
                        y: 5; width: 70; height: 32
                        text: app.level.muted ? "取消静音" : "静音"
                        Accessible.name: (app.level.name || "") + " " + text
                        onClicked: mixer.setMuted(app.modelData, !app.level.muted)
                        background: Rectangle {
                            radius: 7
                            color: mute.down || mute.hovered ? ThemeTokens.surfacePressed : "transparent"
                            border.width: mute.visualFocus ? 2 : 0
                            border.color: ThemeTokens.accent
                        }
                        contentItem: Text {
                            horizontalAlignment: Text.AlignHCenter
                            verticalAlignment: Text.AlignVCenter
                            text: mute.text; color: ThemeTokens.accent; font.pixelSize: 12
                        }
                    }
                    Slider {
                        id: volume
                        objectName: "appVolume-" + app.modelData
                        x: 14; y: 36; width: parent.width - 28; height: 40
                        from: 0; to: 100; stepSize: 1
                        padding: 0
                        enabled: app.level.writable === true
                        opacity: enabled && !app.level.muted ? 1 : 0.5
                        Accessible.name: (app.level.name || "") + " 音量"
                        Binding on value {
                            when: !volume.pressed
                            value: Math.min(100, app.level.volume || 0)
                            restoreMode: Binding.RestoreNone
                        }
                        onMoved: mixer.setVolume(app.modelData, Math.round(value))
                        background: Rectangle {
                            x: 9; y: (volume.height - height) / 2
                            width: volume.width - 18; height: 4; radius: 2
                            color: ThemeTokens.switchOff
                            Rectangle {
                                width: parent.width * volume.visualPosition
                                height: parent.height; radius: 2
                                color: ThemeTokens.accent
                            }
                        }
                        handle: Rectangle {
                            x: volume.visualPosition * (volume.width - width)
                            y: (volume.height - height) / 2
                            width: 18; height: 18; radius: 9
                            color: ThemeTokens.switchThumb
                            border.width: volume.visualFocus ? 2 : 1
                            border.color: volume.visualFocus ? ThemeTokens.accent : ThemeTokens.border
                        }
                    }
                }
            }
        }
    }

    Heading { text: "输入" }
    Note { text: mixer.inputHint; visible: text.length > 0 }
    Rectangle {
        width: parent.width
        implicitHeight: devices.implicitHeight
        visible: implicitHeight > 0
        color: SettingsLayout.groupColor
        radius: SettingsLayout.groupRadius
        Column {
            id: devices
            width: parent.width
            Repeater {
                model: mixer.inputs
                delegate: Button {
                    id: device
                    required property var modelData
                    objectName: "inputDevice-" + modelData.id
                    width: devices.width; height: SettingsLayout.rowHeight
                    readonly property bool current: mixer.defaultInput === modelData.id
                    Accessible.role: Accessible.RadioButton
                    Accessible.name: modelData.name
                    Accessible.checked: current
                    onClicked: mixer.selectInput(modelData.key)
                    background: Rectangle {
                        radius: SettingsLayout.rowRadius
                        color: device.down || device.hovered ? ThemeTokens.surfacePressed : "transparent"
                        border.width: device.visualFocus ? 2 : 0
                        border.color: ThemeTokens.accent
                    }
                    contentItem: Item {
                        Text {
                            x: 10; width: parent.width - 48
                            anchors.verticalCenter: parent.verticalCenter
                            text: device.modelData.name
                            textFormat: Text.PlainText; elide: Text.ElideRight
                            font.pixelSize: 13; color: ThemeTokens.textStrong
                        }
                        Text {
                            anchors.right: parent.right; anchors.rightMargin: 10
                            anchors.verticalCenter: parent.verticalCenter
                            visible: device.current
                            text: "✓"; font.pixelSize: 16; color: ThemeTokens.accent
                        }
                    }
                }
            }
        }
    }
}
