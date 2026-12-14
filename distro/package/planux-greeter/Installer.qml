import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Shapes

Item {
    id: screen
    objectName: "planuxInstaller"
    property bool largeText: false
    readonly property int textBoost: largeText ? 3 : 0
    readonly property int detailSize: 14 + textBoost
    readonly property int bodySize: 15 + textBoost
    readonly property int headingSize: 17 + textBoost
    readonly property bool shortHeader: width < 785
    property string page: "welcome"
    property bool waiting: false
    property var disks: []
    property var disk: null
    property string mode: ""
    property var review: null
    property var removals: []
    readonly property bool deleting: removals.length > 0
    readonly property bool destructive: initialize || deleting
    readonly property var selectedParts: disk ? disk.layout.filter(p => removals.includes(p.name)) : []
    readonly property string deletionSummary: selectedParts.map(p =>
        p.name + "  ·  " + (p.system || (p.label ? p.role + "（" + p.label + "）" : p.role)) + "  ·  " + p.size).join("\n")
        + (selectedParts.some(p => p.boot) ? "\n删除启动分区可能导致其他系统无法启动。" : "")
    readonly property bool reviewMatches: !!review && !!disk && disk.name === review.name
        && JSON.stringify(review.remove || []) === JSON.stringify(removals)
    property int percent: 0
    property string message: ""
    property bool interrupted: false
    readonly property bool compact: width < 560 || height < 600
    readonly property bool diskPage: page === "disk"
    readonly property bool split: width >= 866
    readonly property string systems: systemsOf(disk)
    readonly property bool spaces: !!disk && disk.spaces.length > 0
    readonly property bool preserve: spaces && !disk.blank
    readonly property bool initialize: !!review && !!review.initialize
    readonly property bool start: page === "welcome"
    readonly property int step: ["disk", "method", "review", "progress", "done"].indexOf(page)
    readonly property bool wizard: step >= 0 && step < 3
    readonly property bool customValid: rootSize.acceptableInput && Number(rootSize.text) <= maxGiB
    readonly property int available: !disk || !spaces ? 0 : mode === "alongside"
                                    ? Math.max(...disk.spaces.map(s => s.size))
                                    : (disk.spaces[regions.currentIndex]?.size || 0)
    readonly property var titles: ["选择安装磁盘", "选择安装方式", "确认安装", "正在安装 Planux", "安装完成"]
    readonly property int maxGiB: spaces && regions.currentIndex >= 0 && regions.currentIndex < disk.spaces.length
                                  ? Math.floor((disk.spaces[regions.currentIndex].size - 512) / 1024) : 0

    function send(request) {
        if (waiting)
            return
        waiting = true
        installer.post(request)
    }
    function scan() {
        rootSize.clear()
        removals = []
        disk = null
        disks = []
        mode = ""
        review = null
        page = "disk"
        send({action: "scan"})
    }
    function editLayout(names) {
        if (!diskPage || !disk || waiting)
            return
        send({action: "layout", disk: disk.name, remove: names})
    }
    function preview() {
        send({action: "plan", disk: disk.name, mode: mode, remove: removals,
              gap: Math.max(0, regions.currentIndex), gib: Number(rootSize.text)})
    }
    function submit() {
        if (page !== "review" || !reviewMatches ||
                !consent.checked || typed.text !== review.name)
            return
        // Changing pages clears the confirmation field and checkbox.
        const request = {action: "apply", token: review.token, confirm: typed.text,
                         acknowledged: consent.checked, remove: removals}
        message = "正在核对目标磁盘"
        percent = 0
        page = "progress"
        send(request)
    }
    onPageChanged: {
        scroll.contentY = 0
        screen.forceActiveFocus()
        typed.clear()
        consent.checked = false
    }
    Connections {
        target: installer
        function onResponse(reply) {
            screen.waiting = reply.event === "progress"
            switch (reply.event) {
            case "disks":
                screen.disks = reply.disks
                break
            case "layout":
                if (!screen.disk || screen.disk.name !== reply.name)
                    return
                screen.review = null
                screen.removals = reply.remove
                screen.disk = Object.assign({}, screen.disk, { spaces: reply.spaces })
                screen.mode = screen.deleting ? "custom" : ""
                rootSize.clear()
                break
            case "review":
                screen.review = reply
                screen.page = "review"
                break
            case "progress":
                screen.percent = reply.percent
                screen.message = reply.message
                break
            case "done":
                screen.page = "done"
                break
            case "error":
                screen.message = reply.message
                screen.interrupted = reply.started
                screen.page = "error"
                break
            }
        }
    }

    function systemsOf(device) {
        if (!device)
            return ""
        const names = []
        for (const part of device.layout) {
            if (part.system && !names.includes(part.system))
                names.push(part.system)
        }
        return names.join("、")
    }
    function affectedPartitions(device) {
        return device.layout.map(p => p.name + "    " + p.role + "    " + p.size).join("\n")
    }

    readonly property color ink: "#f5f8ff"
    readonly property color muted: "#c2d2e7"
    readonly property color blue: "#94cbff"
    readonly property color green: "#89e4cf"
    readonly property color coral: "#ffac9e"
    readonly property color hairline: "#30415a"
    readonly property string driveIcon: "M2.5 14L5.2 5.8Q5.7 4 7.6 4H16.4Q18.3 4 18.8 5.8L21.5 14 M5 12H19Q21.5 12 21.5 14.5V17.5Q21.5 20 19 20H5Q2.5 20 2.5 17.5V14.5Q2.5 12 5 12 M6 16H11 M17.6 16H17.8"
    readonly property string checkIcon: "M5 12.5L10 17.5L19.5 7"
    readonly property string nextIcon: "M9 5L16 12L9 19"
    readonly property string alertIcon: "M10.4 4Q12 1.5 13.6 4L22 18Q23 20.5 20 20.5H4Q1 20.5 2 18Z M12 9V13 M12 16.6V16.8"
    readonly property string refreshIcon: "M20 10A8.3 8.3 0 1 0 19 16 M20 4V10H14"
    function tint(part) {
        if (part.family === "Windows") return blue
        if (part.family === "Linux") return green
        if (part.fs === "SWAP") return "#f1c07d"
        if (part.fs === "VFAT") return "#bea9ff"
        return "#8b9fbd"
    }
    function gib(mib) {
        return (mib / 1024).toFixed(2).replace(/\.?0+$/, "") + " GiB"
    }
    function reveal(item) {
        if (!wizard || !item.activeFocus || !item.visible)
            return
        const y = item.mapToItem(scroll.contentItem, 0, 0).y
        if (y < scroll.contentY)
            scroll.contentY = Math.max(0, y - 8)
        else if (y + item.height > scroll.contentY + scroll.height)
            scroll.contentY = Math.min(scroll.contentHeight - scroll.height, y + item.height - scroll.height + 8)
    }

    Image {
        anchors.fill: parent
        source: "moonlake.png"
        fillMode: Image.PreserveAspectCrop
        clip: true
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0; color: "#2c061832" }
                GradientStop { position: 0.48; color: screen.start ? "#3001132f" : "#48041831" }
                GradientStop { position: 1; color: "#69071831" }
            }
        }
    }
    component Mark: Image {
        source: "boot-mark.svg"
        height: width * 0.6
        sourceSize.width: Math.round(2 * width * Screen.devicePixelRatio)
        smooth: true
        mipmap: true
        fillMode: Image.PreserveAspectFit
    }
    component Glyph: Shape {
        id: symbol
        required property string pathData
        property color ink: screen.blue
        property real extent: 20
        width: 24
        height: 24
        scale: extent / 24
        ShapePath {
            fillColor: "transparent"
            strokeColor: symbol.ink
            strokeWidth: 1.7
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: symbol.pathData }
        }
    }
    component Copy: Text {
        width: parent.width
        color: screen.muted
        font.family: "Inter"
        font.weight: Font.Normal
        font.styleName: "Regular"
        font.hintingPreference: Font.PreferVerticalHinting
        font.pixelSize: screen.bodySize
        lineHeight: 1.1
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
    }
    component Heading: Copy {
        font.pixelSize: screen.headingSize
        font.family: "Noto Sans CJK SC"
        font.styleName: "Medium"
        font.weight: Font.Medium
        color: screen.ink
    }
    component Rule: Rectangle { width: parent.width; height: 1; color: screen.hairline }
    component Surface: Rectangle {
        width: parent.width
        radius: 16
        color: "#910c1b30"
        border.color: "#524a6282"
    }
    component ActionButton: Button {
        id: control
        property bool primary: false
        property bool danger: false
        property bool quiet: false
        property string symbol: ""
        implicitHeight: quiet ? 34 : 44
        implicitWidth: label.implicitWidth + (symbol ? 30 : 0) + (quiet ? 18 : 42)
        opacity: enabled ? 1 : 0.46
        contentItem: Item {
            Row {
                anchors.centerIn: parent
                spacing: 7
                Glyph {
                    visible: !!control.symbol
                    pathData: control.symbol || "M0 0"
                    ink: label.color
                    extent: 17
                    anchors.verticalCenter: parent.verticalCenter
                }
                Text {
                    id: label
                    anchors.verticalCenter: parent.verticalCenter
                    text: control.text
                    font.pixelSize: control.quiet ? 14 : 16 + screen.textBoost
                    font.weight: Font.Medium
                    color: control.primary ? "#071931" : control.quiet ? "#c3deff" : screen.ink
                }
            }
        }
        background: Rectangle {
            radius: 11
            color: control.down ? "#6b9dca" : control.danger ? screen.coral :
                   control.primary ? (control.hovered ? "#cae7ff" : "#a6d5ff") :
                   control.hovered ? "#354e70" : control.quiet ? "transparent" : "#233a55"
            border.color: control.visualFocus ? "#ffffff" : control.quiet ? "transparent" : "#38c4deff"
            border.width: control.visualFocus ? 2 : 1
            Behavior on color { ColorAnimation { duration: 100 } }
        }
    }
    component TextSizeButton: ActionButton {
        Accessible.name: screen.largeText ? "标准字号" : "放大文字"
        implicitWidth: 38
        symbol: "M2 18L7.5 5L13 18M4 14H11M14 18L18 9L22 18M15.5 15H20.5"
        quiet: true
        onClicked: screen.largeText = !screen.largeText
    }
    component Input: TextField {
        id: field
        property bool invalid: false
        width: parent.width
        height: 44
        leftPadding: 14
        color: screen.ink
        font.pixelSize: screen.bodySize
        placeholderTextColor: "#9eb5d3"
        onActiveFocusChanged: screen.reveal(field)
        background: Rectangle {
            radius: 10
            color: "#9608182a"
            border.width: field.activeFocus ? 2 : 1
            border.color: field.invalid ? screen.coral : field.activeFocus ? screen.blue : "#587493"
        }
    }
    component Option: Button {
        id: choice
        required property string detail
        required property string symbol
        property bool chosen: false
        property bool danger: false
        property string summary: ""
        readonly property color accent: danger ? screen.coral : screen.blue
        width: parent.width
        height: textBlock.implicitHeight + 26
        opacity: enabled ? 1 : 0.54
        Accessible.name: text + "，" + detail + " " + summary
        Accessible.checkable: true
        Accessible.checked: chosen
        onActiveFocusChanged: screen.reveal(choice)
        background: Rectangle {
            radius: 14
            color: choice.chosen ? (choice.danger ? "#472c37" : "#243f60")
                                 : choice.hovered ? "#233b58" : "#a0112137"
            border.color: choice.visualFocus ? "white" : choice.chosen ? choice.accent : "#435977"
            border.width: choice.chosen || choice.visualFocus ? 2 : 1
            Behavior on color { ColorAnimation { duration: 100 } }
        }
        contentItem: Item {
            Glyph { x: 9; y: 6; pathData: choice.symbol; ink: choice.accent; extent: 24 }
            Rectangle {
                anchors.right: parent.right
                anchors.rightMargin: 9
                y: 9
                width: 18
                height: 18
                radius: 9
                color: choice.chosen ? choice.accent : "transparent"
                border.color: choice.chosen ? choice.accent : "#7991ac"
                Glyph { visible: choice.chosen; anchors.centerIn: parent; pathData: screen.checkIcon; extent: 16; ink: "#0c203b" }
            }
            Column {
                id: textBlock
                x: 44
                width: parent.width - x - 10
                anchors.verticalCenter: parent.verticalCenter
                spacing: 5
                Heading { width: parent.width - 25; text: choice.text; color: choice.danger ? screen.coral : screen.ink }
                Copy { text: choice.detail; font.pixelSize: screen.detailSize }
                Copy { visible: !!choice.summary; text: choice.summary; color: "#c3e1ff"; font.pixelSize: screen.detailSize }
            }
        }
    }

    component PartitionView: Surface {
        id: list
        property bool expanded: true
        readonly property var device: screen.disk
        height: Math.max(rows.height + 28, 212)
        Column {
            id: rows
            anchors.centerIn: parent
            width: parent.width - 32
            spacing: 8
            Glyph {
                visible: !list.device
                anchors.horizontalCenter: parent.horizontalCenter
                extent: 42
                pathData: screen.driveIcon
            }
            Item {
                width: parent.width
                height: 26
                Heading {
                    anchors.verticalCenter: parent.verticalCenter
                    topPadding: list.device ? 0 : 10
                    horizontalAlignment: list.device ? Text.AlignLeft : Text.AlignHCenter
                    text: list.device ? list.device.layout.length + " 个分区" : "选择磁盘查看分区"
                }
                ActionButton {
                    objectName: "togglePartitions"
                    visible: !!list.device && list.device.layout.length > 0
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    quiet: true
                    text: list.expanded ? "收起" : "展开"
                    onClicked: list.expanded = !list.expanded
                }
            }
            Copy {
                visible: !!list.device && !list.device.layout.length
                text: list.device && list.device.blank ? "未识别分区表，磁盘仍可能含有数据。" : "未发现独立分区。"
            }
            Rectangle {
                id: map
                objectName: "capacityMap"
                visible: !!list.device && list.device.scheme === "gpt" && list.device.mib > 0
                width: parent.width
                height: 12
                radius: 4
                color: "#344b68"
                clip: true
                Repeater {
                    model: list.device && map.visible ? list.device.layout : []
                    Rectangle {
                        required property var modelData
                        visible: modelData.start != null && modelData.mib > 0
                        z: 1
                        x: map.width * (modelData.start || 0) / (list.device?.mib || 1)
                        width: map.width * (modelData.mib || 0) / (list.device?.mib || 1)
                        height: map.height
                        color: screen.removals.includes(modelData.name) ? screen.coral : screen.tint(modelData)
                    }
                }
                Repeater {
                    model: list.device && map.visible ? list.device.spaces : []
                    Rectangle {
                        required property var modelData
                        objectName: "free-" + modelData.start
                        x: map.width * modelData.start / (list.device?.mib || 1)
                        width: map.width * modelData.size / (list.device?.mib || 1)
                        height: map.height
                        color: "#546f8f"
                        clip: true
                        Repeater {
                            model: Math.ceil(Math.min(map.width, parent.width) / 8)
                            Rectangle { required property int index; x: index * 8; y: -4; rotation: 36; width: 2; height: 20; color: "#9bb4cf" }
                        }
                    }
                }
            }
            Column {
                width: parent.width
                visible: list.expanded
                Repeater {
                    model: list.device ? list.device.layout : []
                    Item {
                        id: entry
                        required property var modelData
                        objectName: "partition-" + modelData.name
                        readonly property bool marked: screen.removals.includes(modelData.name)
                        readonly property color accent: marked ? screen.coral : screen.tint(modelData)
                        readonly property bool editable: !!list.device && list.device.scheme === "gpt"
                        readonly property real actionsWidth: Math.max(amount.width, editable ? edit.width : 0)
                        readonly property bool narrow: width < 460
                        width: rows.width
                        height: Math.max(narrow ? left.height + right.height + 4 : Math.max(left.height, right.height),
                                         amount.height + (editable ? edit.height : 0)) + 10
                        Rectangle { visible: entry.marked; anchors.fill: parent; color: "#32e0655a"; radius: 6 }
                        Rule { anchors.bottom: parent.bottom }
                        Rectangle { x: 0; y: 12; width: 8; height: 8; radius: 3; color: entry.accent }
                        Column {
                            id: left
                            x: 17
                            y: 5
                            width: entry.narrow ? entry.width - entry.actionsWidth - 28 : Math.round(entry.width * 0.345)
                            spacing: 2
                            Heading {
                                objectName: "role-" + entry.modelData.name
                                text: entry.modelData.role
                                font.pixelSize: screen.bodySize
                                color: entry.marked || entry.modelData.family ? entry.accent : screen.ink
                            }
                            Copy { text: entry.modelData.name + "  ·  " + entry.modelData.fs; font.family: "Inter"; font.pixelSize: 13 + screen.textBoost }
                        }
                        Copy {
                            id: right
                            x: entry.narrow ? 17 : left.x + left.width + 8
                            y: entry.narrow ? left.height + 10 : (entry.height - height) / 2
                            width: entry.width - x - (entry.narrow ? 0 : entry.actionsWidth + 12)
                            color: entry.marked ? screen.coral : screen.muted
                            text: entry.marked ? "待删除" + (entry.modelData.system ? "  ·  " + entry.modelData.system : "")
                                : (entry.modelData.label ? entry.modelData.label + "\n" : "") + entry.modelData.detail
                            font.pixelSize: screen.detailSize
                        }
                        Copy {
                            id: amount
                            objectName: "capacity-" + entry.modelData.name
                            anchors.right: parent.right
                            anchors.top: left.top
                            width: implicitWidth
                            wrapMode: Text.NoWrap
                            horizontalAlignment: Text.AlignRight
                            font.family: "Inter"
                            font.features: { "tnum": 1 }
                            text: entry.modelData.size
                            color: screen.ink
                            font.pixelSize: screen.detailSize
                        }
                        Button {
                            id: edit
                            objectName: "remove-" + entry.modelData.name
                            visible: entry.editable
                            enabled: !screen.waiting
                            anchors.top: amount.bottom
                            anchors.right: parent.right
                            width: screen.largeText ? 62 : 54
                            height: screen.largeText ? 28 : 24
                            text: entry.marked ? "撤销" : "删除"
                            Accessible.name: text + "分区 " + entry.modelData.name
                            onActiveFocusChanged: screen.reveal(edit)
                            contentItem: Text {
                                text: edit.text
                                font.pixelSize: screen.detailSize
                                horizontalAlignment: Text.AlignRight
                                verticalAlignment: Text.AlignVCenter
                                color: entry.marked ? screen.blue : screen.coral
                            }
                            background: Rectangle {
                                radius: 6
                                color: edit.hovered || edit.visualFocus ? "#465a7094" : "transparent"
                            }
                            onClicked: screen.editLayout(entry.marked
                                ? screen.removals.filter(n => n !== entry.modelData.name)
                                : screen.removals.concat([entry.modelData.name]))
                        }
                    }
                }
            }
            Row {
                width: parent.width
                visible: !!list.device && !list.device.blank && list.device.scheme === "gpt"
                spacing: 9
                Rectangle { width: 10; height: 10; radius: 2; color: "#8daac9"; anchors.verticalCenter: parent.verticalCenter }
                Copy {
                    width: parent.width - 20
                    font.pixelSize: screen.detailSize
                    text: !list.device || !screen.spaces ? "连续未分配空间不足 12.5 GiB"
                        : (screen.deleting ? "删除后可用空间    " : "可用未分配空间    ") + list.device.spaces.map(s => screen.gib(s.size)).join("  /  ")
                }
            }
        }
    }

    component WelcomeChoice: Button {
        id: choice
        required property url artwork
        required property string detail
        property bool primary: false
        width: screen.compact ? welcome.width : (welcome.width - 16) / 2
        height: Math.max(screen.compact ? 94 : 116, caption.implicitHeight + 30)
        Accessible.name: text + "，" + detail
        opacity: enabled ? 1 : 0.65
        background: Rectangle {
            radius: 21
            border.width: choice.visualFocus ? 3 : 1
            border.color: choice.visualFocus ? "#ffffff" : choice.primary ? "#adf1f8ff" : "#749ebfe6"
            gradient: Gradient {
                GradientStop { position: 0; color: choice.primary ? "#f3e6f5ff" : "#ed263f60" }
                GradientStop { position: 1; color: choice.primary ? "#f3b9ddff" : "#ed12233e" }
            }
            Rectangle { anchors.fill: parent; radius: parent.radius; color: choice.down ? "#28253953" : choice.hovered ? "#18ffffff" : "transparent" }
        }
        contentItem: Item {
            Image {
                id: artImage
                objectName: choice.objectName + "Icon"
                x: screen.compact ? 9 : 13
                anchors.verticalCenter: parent.verticalCenter
                width: screen.compact ? 56 : 72
                height: width
                source: choice.artwork
                sourceSize.width: Math.round(2 * width * Screen.devicePixelRatio)
                smooth: true
                mipmap: true
            }
            Glyph {
                anchors.right: parent.right
                anchors.rightMargin: choice.hovered ? 5 : 9
                anchors.verticalCenter: parent.verticalCenter
                extent: 19
                pathData: screen.nextIcon
                ink: choice.primary ? "#195693" : "#c2e5ff"
                Behavior on anchors.rightMargin { NumberAnimation { duration: 120 } }
            }
            Column {
                id: caption
                x: artImage.x + artImage.width + 14
                width: parent.width - x - 34
                anchors.verticalCenter: parent.verticalCenter
                spacing: 5
                Heading {
                    text: choice.text
                    font.pixelSize: (screen.compact ? 18 : 21) + screen.textBoost
                    color: choice.primary ? "#0e2c52" : "#ffffff"
                }
                Copy {
                    text: choice.detail
                    font.pixelSize: screen.bodySize
                    color: choice.primary ? "#305177" : "#c7daf2"
                }
            }
        }
    }

    Item {
        anchors.fill: parent
        visible: screen.start
        enabled: !screen.waiting
        TextSizeButton {
            objectName: "welcomeTextSize"
            anchors.right: parent.right
            anchors.top: parent.top
            anchors.margins: screen.compact ? 14 : 26
        }
        Column {
            id: welcome
            width: Math.min(screen.width - 44, screen.compact ? 430 : screen.largeText ? 766 : 676)
            anchors.centerIn: parent
            anchors.verticalCenterOffset: screen.compact ? -16 : -26
            spacing: screen.compact ? 12 : 18
            Mark { width: screen.compact ? 90 : 146; anchors.horizontalCenter: parent.horizontalCenter }
            Heading {
                text: "欢迎使用 Planux"
                horizontalAlignment: Text.AlignHCenter
                font.pixelSize: (screen.compact ? 29 : 44) + screen.textBoost
                style: Text.Raised
                styleColor: "#6413294a"
                bottomPadding: screen.compact ? 6 : 24
            }
            Grid {
                width: parent.width
                columns: screen.compact ? 1 : 2
                spacing: 16
                WelcomeChoice {
                    objectName: "installStart"
                    text: "安装 Planux"
                    primary: true
                    artwork: "install-drive.svg"
                    detail: "安装到内置磁盘"
                    onClicked: screen.scan()
                }
                WelcomeChoice {
                    objectName: "tryDesktop"
                    text: "试用 Planux"
                    artwork: "try-desktop.svg"
                    detail: "退出后清除试用文件"
                    onClicked: screen.send({action: "try"})
                }
            }
        }
        Item {
            anchors.bottom: parent.bottom
            anchors.bottomMargin: screen.compact ? 14 : 28
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - (screen.compact ? 36 : 72)
            height: 40
            ActionButton {
                anchors.right: parent.right
                height: 40
                symbol: "M12 2V12M6 5.5A9 9 0 1 0 18 5.5"
                text: "关机"
                onClicked: screen.send({action: "poweroff"})
            }
        }
    }

    component Steps: Row {
        spacing: screen.shortHeader ? 4 : 9
        Repeater {
            model: ["选择磁盘", "安装方式", "确认安装"]
            Row {
                id: stage
                required property int index
                required property string modelData
                readonly property bool past: index < screen.step
                readonly property bool current: index === screen.step
                spacing: 8
                Rectangle {
                    visible: stage.index > 0
                    width: screen.shortHeader ? 15 : 30
                    height: 1
                    anchors.verticalCenter: parent.verticalCenter
                    color: stage.index <= screen.step ? "#689cc6" : "#476382"
                }
                Rectangle {
                    width: 24
                    height: 24
                    radius: 12
                    color: stage.current ? screen.blue : stage.past ? "#244d61" : "transparent"
                    border.color: stage.current ? screen.blue : stage.past ? screen.green : "#69839f"
                    Glyph { visible: stage.past; anchors.centerIn: parent; extent: 17; pathData: screen.checkIcon; ink: screen.green }
                    Text {
                        visible: !stage.past
                        anchors.centerIn: parent
                        text: stage.index + 1
                        color: stage.current ? "#102747" : screen.muted
                        font.pixelSize: 14
                        font.weight: Font.DemiBold
                    }
                }
                Text {
                    visible: !screen.shortHeader || stage.current
                    anchors.verticalCenter: parent.verticalCenter
                    text: stage.modelData
                    color: stage.current ? screen.ink : screen.muted
                    font.pixelSize: screen.compact ? 14 : screen.detailSize
                    font.weight: stage.current ? Font.DemiBold : Font.Normal
                }
            }
        }
    }

    component Card: Rectangle {
        radius: 24
        border.color: "#648eaccd"
        gradient: Gradient {
            GradientStop { position: 0; color: "#f51d334f" }
            GradientStop { position: 1; color: "#fa0e1d33" }
        }
    }

    Card {
        id: panel
        objectName: "installerPanel"
        visible: screen.wizard
        anchors.centerIn: parent
        width: Math.min(screen.width - (screen.compact ? 20 : 60), screen.largeText ? 1110 : 990)
        height: Math.min(screen.height - (screen.compact ? 20 : 54), screen.largeText ? 820 : 692)
        readonly property int gutter: screen.compact ? 18 : 30
        Item {
            id: header
            height: screen.compact ? 52 : 64
            width: parent.width - 2 * panel.gutter
            anchors.horizontalCenter: parent.horizontalCenter
            Row {
                spacing: 10
                anchors.verticalCenter: parent.verticalCenter
                Mark { width: 42; anchors.verticalCenter: parent.verticalCenter }
                Heading { width: implicitWidth; visible: !screen.shortHeader; text: "Planux"; font.pixelSize: 18 }
            }
            TextSizeButton {
                objectName: "wizardTextSize"
                anchors.verticalCenter: parent.verticalCenter
                x: screen.shortHeader ? 50 : 138
            }
            Steps { anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter }
        }
        Rule { anchors.top: header.bottom }
        Item {
            id: nav
            height: screen.compact ? 62 : 76
            width: parent.width - 2 * panel.gutter
            anchors.horizontalCenter: parent.horizontalCenter
            anchors.bottom: parent.bottom
            enabled: !screen.waiting
            ActionButton {
                id: back
                objectName: screen.page + "Back"
                anchors.verticalCenter: parent.verticalCenter
                text: "返回"
                onClicked: screen.page = screen.diskPage ? "welcome" : screen.page === "method" ? "disk" : "method"
            }
            Copy {
                visible: width > 300 && screen.page === "review" && screen.destructive
                x: back.width + 20
                width: nav.width - back.width - forward.width - 40
                anchors.verticalCenter: parent.verticalCenter
                text: "删除后无法撤销，请确认已备份重要文件"
                color: screen.coral
                font.pixelSize: screen.detailSize
            }
            ActionButton {
                id: forward
                objectName: screen.page + "Next"
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                primary: true
                danger: screen.page === "review" && screen.destructive
                text: screen.diskPage ? "继续" : screen.page === "method" ? "查看安装方案"
                      : screen.deleting ? "删除并安装" : danger ? "清空并安装" : "开始安装"
                enabled: screen.diskPage ? !!screen.disk && (!screen.deleting || screen.spaces) : screen.page === "method" ?
                        !!screen.mode && (screen.mode !== "custom" || screen.customValid)
                        : screen.reviewMatches && consent.checked && typed.text === screen.review.name
                onClicked: {
                    if (screen.diskPage) {
                        screen.page = "method"
                        regions.currentIndex = 0
                    } else if (screen.page === "method") screen.preview()
                    else screen.submit()
                }
            }
        }
        Rule { anchors.bottom: nav.top }
        Flickable {
            id: scroll
            anchors.top: header.bottom
            anchors.bottom: nav.top
            anchors.horizontalCenter: parent.horizontalCenter
            width: parent.width - 2
            contentWidth: width
            contentHeight: body.height + 36
            boundsBehavior: Flickable.StopAtBounds
            clip: true
            ScrollBar.vertical: ScrollBar {
                policy: scroll.contentHeight > scroll.height + 2 ? ScrollBar.AlwaysOn : ScrollBar.AlwaysOff
                padding: 3
                contentItem: Rectangle {
                    implicitWidth: 5
                    radius: 3
                    color: parent.pressed ? screen.blue : "#7693b5"
                }
            }
            Column {
                id: body
                width: parent.width - 2 * panel.gutter
                y: 18
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 16
                Item {
                    width: parent.width
                    height: 36
                    Heading {
                        anchors.verticalCenter: parent.verticalCenter
                        text: screen.titles[screen.step] || ""
                        font.pixelSize: (screen.compact ? 21 : 26) + screen.textBoost
                    }
                    ActionButton {
                        visible: screen.diskPage
                        objectName: "rescan"
                        anchors.right: parent.right
                        quiet: true
                        symbol: screen.refreshIcon
                        text: "重新扫描"
                        enabled: !screen.waiting
                        onClicked: screen.scan()
                    }
                }

                Column {
                    visible: screen.diskPage
                    width: parent.width
                    spacing: 12
                    Surface {
                        visible: screen.disks.length === 0
                        height: 206
                        Column {
                            width: parent.width - 36
                            anchors.centerIn: parent
                            spacing: 14
                            Glyph { pathData: screen.waiting ? screen.refreshIcon : screen.driveIcon; extent: 32; anchors.horizontalCenter: parent.horizontalCenter }
                            Heading { horizontalAlignment: Text.AlignHCenter; text: screen.waiting ? "正在读取分区信息…" : "没有可用的内部磁盘" }
                            Copy { visible: !screen.waiting; horizontalAlignment: Text.AlignHCenter; text: "请检查磁盘连接、容量和挂载状态。" }
                        }
                    }
                    Grid {
                        width: parent.width
                        visible: screen.disks.length > 0
                        columns: screen.split ? 2 : 1
                        spacing: 18
                        Column {
                            id: drives
                            width: screen.split ? Math.round(parent.width * 0.345) : parent.width
                            spacing: 12
                            Repeater {
                                model: screen.disks
                                Option {
                                    required property var modelData
                                    readonly property string installed: screen.systemsOf(modelData)
                                    objectName: "select-" + modelData.name
                                    symbol: screen.driveIcon
                                    text: modelData.model
                                    detail: "/dev/" + modelData.name + "   ·   " + modelData.capacity
                                            + "\n" + modelData.scheme.toUpperCase()
                                            + (modelData.serial ? "   ·   " + modelData.serial : "")
                                    summary: installed ? "已有 " + installed : ""
                                    chosen: screen.disk !== null && screen.disk.name === modelData.name
                                    enabled: !screen.waiting
                                    onClicked: {
                                        if (chosen)
                                            return
                                        screen.removals = []
                                        screen.review = null
                                        screen.disk = modelData
                                        screen.mode = ""
                                        rootSize.clear()
                                        partitionList.expanded = true
                                    }
                                }
                            }
                            Column {
                                visible: screen.deleting
                                width: parent.width
                                spacing: 6
                                Heading { text: "待删除 " + screen.removals.length + " 个分区"; color: screen.coral }
                                Copy { text: "确认安装时才会删除。"; font.pixelSize: screen.detailSize }
                                Copy {
                                    visible: screen.selectedParts.some(p => p.boot)
                                    color: screen.coral
                                    text: "其他系统可能无法启动。"
                                }
                                ActionButton {
                                    objectName: "undoRemovals"
                                    text: "全部撤销"
                                    quiet: true
                                    enabled: !screen.waiting
                                    onClicked: screen.editLayout([])
                                }
                            }
                        }
                        PartitionView {
                            id: partitionList
                            width: screen.split ? parent.width - drives.width - parent.spacing : parent.width
                        }
                    }
                }

                Grid {
                    visible: screen.page === "method"
                    enabled: !screen.waiting
                    width: parent.width
                    columns: screen.split ? 2 : 1
                    spacing: 20
                    Column {
                        id: methods
                        width: screen.split ? Math.round(parent.width * 0.52) : parent.width
                        spacing: 12
                        Option {
                            objectName: "alongside"
                            visible: !screen.deleting
                            symbol: "M5 4H19Q22 4 22 7V17Q22 20 19 20H5Q2 20 2 17V7Q2 4 5 4Z M12 4V20 M5.5 16H8.5 M15.5 16H18.5"
                            text: "与现有系统共存"
                            detail: screen.preserve ? "使用最大未分配区域，保留现有分区。"
                                                    : "需要至少 12.5 GiB 连续 GPT 未分配空间。"
                            enabled: screen.preserve
                            chosen: screen.mode === "alongside"
                            onClicked: screen.mode = "alongside"
                        }
                        Option {
                            objectName: "custom"
                            symbol: "M3 7H7M13 7H21M3 17H12M18 17H21 M10 4A3 3 0 1 1 9.99 4 M15 14A3 3 0 1 1 14.99 14"
                            text: "自定义分区"
                            detail: screen.disk && screen.disk.blank ? "新建 GPT 分区表，原有数据将丢失。"
                                    : screen.spaces ? "指定安装区域和分区大小。" : "没有可用的未分配区域。"
                            enabled: screen.spaces
                            danger: !!screen.disk && !!screen.disk.blank
                            chosen: screen.mode === "custom"
                            onClicked: screen.mode = "custom"
                        }
                        Option {
                            objectName: "erase"
                            visible: !screen.deleting
                            symbol: screen.alertIcon
                            text: "清空整块磁盘"
                            detail: screen.systems ? "删除 " + screen.systems + " 和全部数据。"
                                                   : "删除全部分区和文件。"
                            chosen: screen.mode === "erase"
                            danger: true
                            onClicked: screen.mode = "erase"
                        }
                        Heading { visible: screen.deleting; text: "将删除以下分区"; color: screen.coral }
                        Copy { visible: screen.deleting; text: screen.deletionSummary; color: screen.ink }
                    }
                    Surface {
                        width: screen.split ? parent.width - methods.width - parent.spacing : parent.width
                        height: allocation.height + 40
                        Column {
                            id: allocation
                            width: parent.width - 40
                            anchors.centerIn: parent
                            spacing: 14
                            DriveSummary {}
                            Rule { visible: !!screen.mode }
                            Copy {
                                visible: screen.mode === "alongside"
                                text: "可用空间   " + screen.gib(screen.available)
                                color: screen.green
                            }
                            Column {
                                visible: screen.mode === "custom"
                                width: parent.width
                                spacing: 8
                                ComboBox {
                                    id: regions
                                    objectName: "freeRegions"
                                    width: parent.width
                                    textRole: "text"
                                    model: screen.disk ? screen.disk.spaces : []
                                    visible: count > 1
                                    palette.button: "#233d62"
                                    palette.buttonText: screen.ink
                                    palette.window: "#162d4e"
                                    palette.text: screen.ink
                                    palette.highlight: "#406593"
                                    Accessible.name: "未分配区域"
                                    onActivated: rootSize.clear()
                                }
                                Copy { visible: regions.count === 1; text: regions.currentText; font.pixelSize: screen.detailSize }
                                Heading { text: "系统分区大小"; font.pixelSize: screen.detailSize }
                                Input {
                                    id: rootSize
                                    objectName: "rootSize"
                                    placeholderText: "输入 12–" + screen.maxGiB + " 的整数"
                                    rightPadding: 58
                                    Accessible.name: "系统分区大小（GiB）"
                                    validator: IntValidator { bottom: 12; top: Math.max(12, screen.maxGiB) }
                                    invalid: !!text && !screen.customValid
                                    Text {
                                        anchors.verticalCenter: parent.verticalCenter
                                        anchors.right: parent.right
                                        anchors.rightMargin: 15
                                        color: screen.muted
                                        text: "GiB"
                                        font.pixelSize: screen.detailSize
                                    }
                                }
                                Slider {
                                    id: sizeControl
                                    objectName: "sizeSlider"
                                    width: parent.width
                                    from: 12
                                    to: Math.max(12, screen.maxGiB)
                                    stepSize: 1
                                    snapMode: Slider.SnapAlways
                                    enabled: to > from
                                    value: screen.customValid ? Number(rootSize.text) : 12
                                    Accessible.name: "调整系统分区大小"
                                    onMoved: rootSize.text = String(Math.round(value))
                                    background: Rectangle {
                                        x: sizeControl.leftPadding
                                        y: sizeControl.topPadding + sizeControl.availableHeight / 2 - 3
                                        width: sizeControl.availableWidth
                                        height: 6
                                        radius: 3
                                        color: "#405674"
                                        Rectangle { width: parent.width * sizeControl.visualPosition; height: parent.height; radius: 3; color: screen.blue }
                                    }
                                    handle: Rectangle {
                                        x: sizeControl.leftPadding + sizeControl.visualPosition * (sizeControl.availableWidth - width)
                                        y: sizeControl.topPadding + (sizeControl.availableHeight - height) / 2
                                        implicitWidth: 17
                                        implicitHeight: 17
                                        radius: 9
                                        color: screen.ink
                                        border.width: 2
                                        border.color: sizeControl.visualFocus ? "#438bff" : screen.blue
                                    }
                                }
                                Copy {
                                    visible: !!rootSize.text
                                    text: rootSize.invalid ? "请输入 12–" + screen.maxGiB + " 之间的整数。" :
                                          "剩余未分配空间    " + screen.gib(screen.available - Number(rootSize.text) * 1024 - 512)
                                    color: rootSize.invalid ? screen.coral : screen.muted
                                    font.pixelSize: screen.detailSize
                                }
                            }
                            Copy {
                                visible: !!screen.mode
                                text: "EFI 启动分区 512 MiB   ·   系统分区 ext4"
                                font.pixelSize: screen.detailSize
                            }
                        }
                    }
                }

                Grid {
                    visible: screen.page === "review"
                    width: parent.width
                    columns: screen.split ? 2 : 1
                    spacing: 20
                    Surface {
                        id: proposed
                        width: screen.split ? Math.round(parent.width * 0.46) : parent.width
                        height: summary.height + 40
                        Column {
                            id: summary
                            width: parent.width - 40
                            anchors.centerIn: parent
                            spacing: 14
                            DriveSummary {}
                            Rule {}
                            Repeater {
                                model: !screen.review ? [] : [
                                    ["安装方式", screen.review.mode === "erase" ? "清空整块磁盘" : screen.review.mode === "custom" ? "自定义分区" : "与现有系统共存"],
                                    ["起始位置", screen.review.start],
                                    ["EFI 启动", screen.review.esp + "  ·  FAT32"],
                                    ["系统分区", screen.review.root + "  ·  ext4"],
                                    ["区域剩余", screen.review.mode === "custom" ? screen.review.remaining : ""],
                                    ["首选启动项", "Planux  ·  UEFI"]
                                ]
                                Item {
                                    required property var modelData
                                    visible: !!modelData[1]
                                    width: summary.width
                                    height: Math.max(key.height, value.height)
                                    Copy { id: key; width: 96; text: parent.modelData[0] }
                                    Copy { id: value; x: 100; width: parent.width - x; horizontalAlignment: Text.AlignRight; color: screen.ink; font.features: { "tnum": 1 }; text: parent.modelData[1] }
                                }
                            }
                        }
                    }
                    Column {
                        width: screen.split ? parent.width - proposed.width - parent.spacing : parent.width
                        spacing: 14
                        Surface {
                            height: impact.height + 30
                            color: screen.destructive ? "#46303a" : "#163d42"
                            border.color: screen.destructive ? "#a86562" : "#3d817d"
                            Glyph {
                                x: 14
                                y: 14
                                pathData: screen.destructive ? screen.alertIcon : screen.checkIcon
                                ink: screen.destructive ? screen.coral : screen.green
                            }
                            Column {
                                id: impact
                                x: 48
                                anchors.verticalCenter: parent.verticalCenter
                                width: parent.width - 64
                                spacing: 7
                                Heading {
                                    text: screen.deleting ? "永久删除以下分区和数据" : screen.initialize ? "永久清除磁盘数据" : "仅在未分配空间新建分区"
                                    color: screen.destructive ? screen.coral : screen.green
                                }
                                Copy {
                                    objectName: "partitionImpact"
                                    text: !screen.review ? "" : screen.deleting ? screen.deletionSummary : screen.initialize
                                          ? (screen.systems ? "将删除 " + screen.systems + "。\n" : "")
                                            + "新建 GPT 分区表，删除所有分区和文件。"
                                            + (screen.disk && screen.disk.layout.length ? "\n" + screen.affectedPartitions(screen.disk) : "")
                                          : screen.systems ? "将保留 " + screen.systems + "。" : "保留全部现有分区。"
                                    color: screen.ink
                                    font.pixelSize: screen.detailSize
                                    lineHeight: 1.15
                                }
                            }
                        }
                        Heading { text: screen.review ? "输入 " + screen.review.name + " 确认目标磁盘" : "" }
                        Input {
                            id: typed
                            objectName: "confirmDisk"
                            Accessible.name: "输入磁盘名称以确认"
                            placeholderText: screen.review ? screen.review.name : ""
                            inputMethodHints: Qt.ImhNoAutoUppercase | Qt.ImhNoPredictiveText | Qt.ImhLatinOnly
                            invalid: !!text && !!screen.review && !screen.review.name.startsWith(text)
                        }
                        Copy { visible: typed.invalid; text: "磁盘名称不匹配"; color: screen.coral; font.pixelSize: screen.detailSize }
                        CheckBox {
                            id: consent
                            objectName: "acknowledge"
                            width: parent.width
                            text: screen.deleting ? "我确认删除以上 " + screen.removals.length + " 个分区及其数据"
                                : screen.initialize ? "我确认删除此磁盘的全部数据" : "我已核对磁盘并同意写入分区表"
                            spacing: 10
                            leftPadding: 0
                            onActiveFocusChanged: screen.reveal(consent)
                            indicator: Rectangle {
                                anchors.verticalCenter: parent.verticalCenter
                                implicitWidth: 21
                                implicitHeight: 21
                                radius: 6
                                color: consent.checked ? screen.blue : "#0e2342"
                                border.color: consent.activeFocus ? "#ffffff" : "#9bbada"
                                Glyph { anchors.centerIn: parent; visible: consent.checked; pathData: screen.checkIcon; extent: 17; ink: "#102949" }
                            }
                            contentItem: Copy {
                                width: consent.availableWidth
                                leftPadding: consent.indicator.width + consent.spacing
                                verticalAlignment: Text.AlignVCenter
                                text: consent.text
                                color: screen.ink
                            }
                        }
                    }
                }
            }
        }
    }

    component DriveSummary: Column {
        width: parent.width
        spacing: 6
        Heading { text: screen.disk ? screen.disk.model + "   ·   " + screen.disk.capacity : ""; font.pixelSize: screen.headingSize }
        Copy { text: screen.disk ? "/dev/" + screen.disk.name + (screen.disk.serial ? "    ·    " + screen.disk.serial : "") : ""; font.pixelSize: screen.detailSize }
        Copy { visible: screen.page === "method" && !!screen.systems && screen.mode !== "erase"; text: "已有 " + screen.systems; color: screen.blue; font.pixelSize: screen.detailSize }
    }

    Card {
        visible: !screen.wizard && !screen.start
        anchors.centerIn: parent
        width: Math.min(screen.width - 32, 530)
        height: status.height + 64
        Column {
            id: status
            anchors.centerIn: parent
            width: parent.width - (screen.compact ? 36 : 68)
            spacing: 20
            Mark { visible: screen.page === "progress"; width: 96; anchors.horizontalCenter: parent.horizontalCenter }
            Rectangle {
                visible: screen.page !== "progress"
                width: 62
                height: 62
                radius: 31
                anchors.horizontalCenter: parent.horizontalCenter
                color: screen.page === "done" ? "#214d50" : "#533641"
                Glyph {
                    anchors.centerIn: parent
                    extent: 32
                    pathData: screen.page === "done" ? screen.checkIcon : screen.alertIcon
                    ink: screen.page === "done" ? screen.green : screen.coral
                }
            }
            Heading {
                horizontalAlignment: Text.AlignHCenter
                text: screen.page === "error" ? (screen.interrupted ? "安装未完成" : "请检查安装条件") : (screen.titles[screen.step] || "")
                font.pixelSize: 27 + screen.textBoost
            }
            Column {
                visible: screen.page === "progress"
                width: parent.width
                spacing: 14
                Item {
                    width: parent.width
                    height: 26
                    Copy { text: screen.message; color: screen.ink }
                    Heading { text: screen.percent + "%"; color: screen.blue; horizontalAlignment: Text.AlignRight }
                }
                Rectangle {
                    width: parent.width
                    height: 9
                    radius: 5
                    color: "#364d69"
                    Rectangle {
                        height: parent.height
                        width: parent.width * screen.percent / 100
                        radius: 5
                        color: screen.blue
                    }
                }
                Copy {
                    text: "请勿断电或拔出启动盘。"
                    horizontalAlignment: Text.AlignHCenter
                }
            }
            Column {
                visible: screen.page === "done"
                width: parent.width
                spacing: 20
                Copy {
                    horizontalAlignment: Text.AlignHCenter
                    text: "重启时，等屏幕熄灭后拔出安装 U 盘。"
                }
                ActionButton {
                    objectName: "reboot"
                    width: parent.width
                    primary: true
                    text: "重新启动"
                    enabled: !screen.waiting
                    onClicked: screen.send({action: "reboot"})
                }
            }
            Column {
                visible: screen.page === "error"
                width: parent.width
                spacing: 14
                Copy { color: "#ffd2c5"; text: screen.message }
                Copy { visible: screen.interrupted; text: "磁盘可能已发生变化，请重新检查分区。不会自动重试。" }
                Item {
                    width: parent.width
                    height: 44
                    ActionButton { objectName: "errorBack"; text: "返回"; onClicked: screen.page = "welcome" }
                    ActionButton { objectName: "errorNext"; anchors.right: parent.right; text: "重新扫描"; primary: true; onClicked: screen.scan() }
                }
            }
        }
    }
}
