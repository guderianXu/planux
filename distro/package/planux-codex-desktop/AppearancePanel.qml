import QtQuick
import QtQuick.Controls

Column {
    id: panel
    property bool advanced: false
    readonly property var families: ["系统默认"].concat(Qt.fontFamilies())
    spacing: 0

    component OptionRow: Item {
        id: option
        property string label
        property string detail
        default property alias controls: slot.data
        width: parent.width
        implicitHeight: Math.max(64, words.implicitHeight+21, slot.height+20)
        Rectangle { width: parent.width; height: 1; color: look.line }
        Column {
            id: words
            width: Math.max(0,slot.x-14); spacing: 4
            anchors.verticalCenter: parent.verticalCenter
            Hint { heading: true; text: option.label }
            Hint { text: option.detail; font.pixelSize: 13 }
        }
        Row {
            id: slot
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            spacing: 7
        }
    }
    component Picker: ComboBox {
        id: picker
        width: 170; height: 33
        font.pixelSize: 13
        leftPadding: 13; rightPadding: 29
        background: Rectangle {
            radius: 10; color: picker.hovered ? look.hover : look.field
            border.color: picker.visualFocus ? look.accent : look.line
        }
        indicator: Icon { x: picker.width-24; y: 8; width: 16; ink: look.muted; name: "down" }
        contentItem: Text {
            font: picker.font; color: look.fg; text: picker.displayText
            verticalAlignment: Text.AlignVCenter; elide: Text.ElideRight
        }
    }
    component ColorField: TextField {
        id: field
        required property string role
        required property color value
        width: 113; height: 32; leftPadding: 32; rightPadding: 7
        font.pixelSize: look.uiSize; selectByMouse: true; maximumLength: 7
        text: String(value).toUpperCase()
        color: look.fg
        onEditingFinished: {
            if (text.toLowerCase() !== String(value)) look.setColor(role,text)
            text = Qt.binding(() => String(value).toUpperCase())
        }
        Keys.onEscapePressed: {
            text = Qt.binding(() => String(value).toUpperCase())
            focus = false
        }
        background: Rectangle {
            radius: 10; color: look.field
            border.color: field.activeFocus ? look.accent : look.line
            Rectangle {
                x: 10; anchors.verticalCenter: parent.verticalCenter
                height: 14; width: 14; radius: 7; color: field.value; border.color: look.line
            }
        }
    }
    component Preview: Rectangle {
        required property bool night
        color: night ? "#202124" : "#edeef2"
        Rectangle {
            anchors.fill: parent; anchors.margins: 6
            radius: 4; color: night ? "#151619" : "#ffffff"
            Rectangle { x: 1; y: 1; radius: 3; width: 14; height: parent.height-2; color: night ? "#34363a" : "#f3f4f7" }
            Column {
                x: 19; y: 6; spacing: 3
                Repeater {
                    model: [30,21,34,27]
                    Rectangle {
                        required property int index
                        required property int modelData
                        width: modelData; height: 2; radius: 1
                        color: index === 0 ? "#619dfd" : night ? "#727379" : "#d5d7dd"
                    }
                }
            }
            Rectangle {
                x: 19; y: 27; height: 7; width: 35; radius: 4
                color: "transparent"; border.color: night ? "#55565a" : "#d8d9df"
                Rectangle { x: 29; y: 2; width: 3; height: 3; radius: 2; color: "#619dfd" }
            }
        }
    }
    Hint { heading: true; text: "视觉风格"; bottomPadding: 12 }
    OptionRow {
        label: "颜色模式"; detail: "选择浅色、深色，或跟随系统切换"
        Repeater {
            model: ["跟随系统","浅色","深色"]
            delegate: AbstractButton {
                id: modeButton
                required property string modelData
                required property int index
                readonly property string key: ["system","light","dark"][index]
                readonly property bool chosen: key === look.mode
                width: 76; height: 78; hoverEnabled: true
                Accessible.name: modelData; Accessible.checked: chosen
                onClicked: look.set("mode",key)
                background: Item {}
                contentItem: Column {
                    spacing: 5
                    Rectangle {
                        width: 76; height: 56; radius: 9
                        color: "transparent"; border.width: 2
                        border.color: modeButton.chosen || modeButton.visualFocus ? look.accent :
                                      modeButton.hovered ? look.muted : look.line
                        Preview { x: 3; y: 3; width: 70; height: 50; radius: 6; night: modeButton.index === 2 }
                        Item {
                            x: 38; y: 3; width: 35; height: 50; clip: true; visible: modeButton.index === 0
                            Preview { x: -35; width: 70; height: 50; radius: 6; night: true }
                        }
                    }
                    Text {
                        width: 76; horizontalAlignment: Text.AlignHCenter; font.family: look.family
                        text: modeButton.modelData; font.pixelSize: 12
                        color: modeButton.chosen ? look.accent : look.muted
                    }
                }
            }
        }
    }
    OptionRow {
        label: "主题"; detail: "选择预设会重置浅色和深色的自定义配色"
        Picker {
            Accessible.name: "主题"
            model: look.presets.map(p => p.name); currentIndex: look.preset
            onActivated: index => look.set("preset",index)
        }
    }
    OptionRow {
        label: "强调色"; detail: "用于选中项和主要按钮"
        Repeater {
            model: look.dark ? ["#94b3ff","#c9a2ff","#6fdcb3","#ffb47a","#ffffff"]
                             : ["#2b50c6","#8051be","#117459","#aa4615","#252525"]
            delegate: AbstractButton {
                id: swatch
                required property string modelData
                width: 19; height: 32; hoverEnabled: true
                Accessible.name: "强调色 " + modelData
                onClicked: look.setColor("Accent",modelData)
                background: Item {}
                contentItem: Item {
                    Rectangle {
                        anchors.centerIn: parent; width: 19; height: width; radius: width/2; color: swatch.modelData
                        scale: swatch.hovered || swatch.visualFocus ? 1.14 : 1
                        Icon { anchors.centerIn: parent; width: 14; weight: 2.6; name: "check"
                               visible: parent.color === look.accent; ink: look.accentText }
                    }
                }
            }
        }
        ColorField { Accessible.name: "自定义强调色"; role: "Accent"; value: look.accent }
    }
    OptionRow {
        label: "背景"; detail: "对话和设置页面的底色"
        ColorField { Accessible.name: "背景"; role: "Bg"; value: look.bg }
    }
    OptionRow {
        label: "前景"; detail: "正文和主要控件的文字颜色"
        ColorField { Accessible.name: "前景"; role: "Fg"; value: look.fg }
    }
    Hint { warning: true; visible: !!look.error; text: look.error; bottomPadding: 10 }
    OptionRow {
        label: "字体"; detail: "用于界面和对话，命令输出保留等宽字体"
        Picker {
            Accessible.name: "字体"; model: panel.families
            currentIndex: Math.max(0,panel.families.indexOf(look.options.family))
            onActivated: index => look.set("family",index ? model[index] : "")
        }
    }
    Item {
        width: parent.width; height: 54
        Rectangle { width: parent.width; height: 1; color: look.line }
        Tool { x: -8; y: 11; text: "高级"; glyph: panel.advanced ? "down" : "right"
               onClicked: panel.advanced = !panel.advanced }
        Tool { anchors.right: parent.right; y: 11; text: "重置为默认设置"; ink: look.muted
               onClicked: look.save({}) }
    }
    Repeater {
        model: panel.advanced ? ["对话字号","命令字号"] : []
        delegate: OptionRow {
            id: sizeRow
            required property int index
            required property string modelData
            label: modelData
            detail: index ? "脚本、命令和输出详情" : "消息正文和输入框"
            SpinBox {
                Accessible.name: sizeRow.label
                from: 11; to: 24; value: sizeRow.index ? look.codeSize : look.chatSize
                onValueModified: look.set(sizeRow.index ? "codeSize" : "chatSize",value)
            }
        }
    }
}
