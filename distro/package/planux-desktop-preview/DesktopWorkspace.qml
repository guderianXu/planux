import QtQuick
import QtQuick.Controls
import MacosDesktop 1.0

Item {
    id: desk
    objectName: "desktopWorkspace"
    required property var controller
    required property Item menu
    property int topInset: 32
    property int bottomInset: 112
    property int leftInset: 0
    property int rightInset: 0
    readonly property var files: controller ? controller.files : null
    readonly property var transfers: files ? files.transfers : null
    readonly property bool writable: !!files && files.canCreateFolder && !files.operationBusy
    readonly property int columns: Math.max(1, Math.floor((width - leftInset - rightInset - 24) / 104))
    readonly property int rows: Math.max(1, Math.floor((height - topInset - bottomInset - 26) / 100))
    readonly property real startX: width - rightInset - 116
    readonly property real startY: topInset + 14
    property string selectedVolume: ""
    property string dragAnchor: ""
    property string renamePath: ""
    property string notice: ""
    signal activated()
    signal openFolder(string path)
    signal openText(string path)
    signal widgetsRequested()
    signal layoutChanged()

    function syncGrid() {
        if (controller) controller.viewport(columns, rows, controller.page)
    }
    Component.onCompleted: syncGrid()
    onColumnsChanged: syncGrid()
    onRowsChanged: syncGrid()
    function reserveIcons(rects) {
        for (let i = 0; i < tiles.count; ++i) {
            const tile = tiles.itemAt(i)
            if (tile) rects.push({x: tile.x, y: tile.y, width: tile.width, height: tile.height})
        }
    }
    function focusDesktop() {
        menu.close()
        desk.forceActiveFocus()
        activated()
    }
    function select(item, modifiers, keep) {
        focusDesktop()
        selectedVolume = item.volume ? item.path : ""
        if (!files) return
        if (item.volume) files.selectPaths([])
        else if (!keep || !files.isSelected(item.path)) {
            const index = files.indexForPath(item.path)
            if (index >= 0) files.selectIndex(index, !!(modifiers & (Qt.ControlModifier | Qt.MetaModifier)),
                                              !!(modifiers & Qt.ShiftModifier))
        }
    }
    function open(path) {
        if (selectedVolume) openFolder(selectedVolume)
        else if (path && files && files.indexForPath(path) >= 0) files.openPath(path)
    }
    function context(x, y, item) {
        const active = !!files && files.selectionCount > 0
        const order = controller.order
        menu.menuKind = item ? "desktop-item" : "desktop"
        menu.actions = item && item.volume ? [{id: "open", label: "打开"}] : item ? [
            {id: "open", label: "打开", enabled: active && files.selectionCount === 1},
            {id: "info", label: "显示简介", enabled: active && files.selectionCount === 1},
            {id: "rename", label: "重新命名", enabled: writable && files.selectionCount === 1},
            {separator: true},
            {id: "copy", label: "复制", enabled: active},
            {id: "cut", label: "剪切", enabled: active && writable},
            {id: "trash", label: "移到废纸篓", enabled: active && writable}
        ] : [
            {id: "folder", label: "新建文件夹", enabled: writable},
            {id: "paste", label: "粘贴", enabled: writable && files.hasClipboard},
            {id: "undo", label: "撤销移到废纸篓", enabled: !!files && files.canUndoTrash},
            {separator: true},
            {id: "manual", label: (order === "manual" ? "✓  " : "") + "手动排列"},
            {id: "name", label: (order === "name" ? "✓  " : "") + "自动排列（名称）"},
            {id: "kind", label: (order === "kind" ? "✓  " : "") + "按类型整理"},
            {separator: true},
            {id: "widgets", label: "添加小组件…"},
            {id: "show", label: "在访达中打开桌面"}
        ]
        menu.openAt(x, y)
    }
    function invoke(action) {
        if (!files) return
        if (action === "open") open(files.selectedPath)
        else if (action === "info" && files.selectionCount === 1) {
            info.summary = "正在读取…"
            info.token = files.requestInformationForPath(files.selectedPath)
            if (info.token) info.open()
        }
        else if (action === "show") openFolder(files.currentPath)
        else if (action === "widgets") widgetsRequested()
        else if (["manual", "name", "kind"].indexOf(action) >= 0) controller.arrange(action)
        else if (action === "copy" && files.selectionCount) files.copySelection()
        else if (action === "undo" && files.canUndoTrash) files.undoTrash()
        else if (writable && !selectedVolume) {
            if (action === "folder") files.createFolder()
            else if (action === "paste" && files.hasClipboard) files.pasteAsync(false)
            else if (action === "cut" && files.selectionCount) files.cutSelection()
            else if (action === "trash" && files.selectionCount) files.trashSelection()
            else if (action === "rename" && files.selectionCount === 1) {
                renamePath = files.selectedPath
                nameField.text = renamePath.slice(renamePath.lastIndexOf("/") + 1)
                renamePopup.open()
            }
        }
    }
    Keys.onPressed: function(event) {
        if (!files || menu.opened || renamePopup.opened || conflict.opened || info.opened) return
        const ctrl = event.modifiers & (Qt.ControlModifier | Qt.MetaModifier)
        if (ctrl && event.key === Qt.Key_A) { selectedVolume = ""; files.selectAll() }
        else if (ctrl && event.key === Qt.Key_C) invoke("copy")
        else if (ctrl && event.key === Qt.Key_X) invoke("cut")
        else if (ctrl && event.key === Qt.Key_V) invoke("paste")
        else if (ctrl && event.key === Qt.Key_Z) invoke("undo")
        else if (ctrl && event.key === Qt.Key_I) invoke("info")
        else if (ctrl && event.key === Qt.Key_N && (event.modifiers & Qt.ShiftModifier)) invoke("folder")
        else if (event.key === Qt.Key_F2) invoke("rename")
        else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) invoke("open")
        else if (event.key === Qt.Key_Delete || (ctrl && event.key === Qt.Key_Backspace)) invoke("trash")
        else if (event.key === Qt.Key_Escape) { selectedVolume = ""; files.selectPaths([]) }
        else return
        event.accepted = true
    }

    Connections {
        target: desk.controller
        function onLayoutChanged() {
            if (desk.selectedVolume && !desk.controller.icons.some(i => i.volume && i.path === desk.selectedVolume))
                desk.selectedVolume = ""
            desk.layoutChanged()
        }
        function onWarning(message) { desk.notice = message; clearNotice.restart() }
    }
    Connections {
        target: desk.files
        function onDirectoryRequested(path) { desk.openFolder(path) }
        function onTextEditRequested(path) { desk.openText(path) }
        function onImageRequested(path) { planuxApps.showImage(path) }
        function onInformationReady(token, path, details, error) {
            if (token !== info.token) return
            info.summary = error || [path, details.kind, details.sizeText,
                details.directory ? details.itemsText : "", details.modified, details.warning]
                .filter(line => !!line).join("\n")
        }
    }

    MouseArea {
        id: background
        anchors.fill: parent
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        property point origin
        property var prior: []
        property bool selecting: false
        onPressed: function(mouse) {
            inputRouter.publishSurfaceEvent("desktop", mouse.button, true, 1, mouse.x, mouse.y)
            desk.focusDesktop()
            desk.selectedVolume = ""
            origin = Qt.point(mouse.x, mouse.y)
            prior = desk.files && (mouse.modifiers & (Qt.ControlModifier | Qt.MetaModifier | Qt.ShiftModifier))
                && inputRouter.isPrimaryButton(mouse.button) ? desk.files.selectedPaths : []
            if (desk.files) desk.files.selectPaths(prior)
            if (inputRouter.isContextButton(mouse.button)) desk.context(mouse.x, mouse.y, null)
        }
        onPositionChanged: function(mouse) {
            if (!desk.files || !(mouse.buttons & Qt.LeftButton)) return
            if (!selecting && marquee.width < 5 && marquee.height < 5) return
            selecting = true
            const paths = prior.slice()
            for (let i = 0; i < tiles.count; ++i) {
                const tile = tiles.itemAt(i)
                if (tile && !tile.modelData.volume && tile.x < marquee.x + marquee.width
                        && tile.x + tile.width > marquee.x && tile.y < marquee.y + marquee.height
                        && tile.y + tile.height > marquee.y) paths.push(tile.modelData.path)
            }
            desk.files.selectPaths(paths)
        }
        onReleased: function(mouse) {
            selecting = false
            inputRouter.publishSurfaceEvent("desktop", mouse.button, false, 1, mouse.x, mouse.y)
        }
        onCanceled: selecting = false
    }
    Rectangle {
        id: marquee
        objectName: "marqueeRect"
        visible: background.selecting
        x: Math.min(background.origin.x, background.mouseX)
        y: Math.min(background.origin.y, background.mouseY)
        width: Math.abs(background.origin.x - background.mouseX)
        height: Math.abs(background.origin.y - background.mouseY)
        color: "#3382afff"
        border.color: "#b9e1ff"
    }

    Repeater {
        id: tiles
        model: desk.controller ? desk.controller.icons : []
        delegate: Item {
            id: tile
            required property var modelData
            objectName: "desktopIcon"
            x: desk.startX - modelData.column * 104
            y: desk.startY + modelData.row * 100
            width: 96
            height: 92
            readonly property bool selected: modelData.volume ? desk.selectedVolume === modelData.path
                : !!desk.files && desk.files.selectedPaths.indexOf(modelData.path) >= 0
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData.name
            Accessible.selected: selected
            Accessible.onPressAction: { desk.select(modelData, 0, false); desk.open(modelData.path) }

            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                width: 62; height: 58; radius: 10
                color: tile.selected ? "#65081321" : (pointer.containsMouse ? "#2dffffff" : "transparent")
                border.color: tile.selected ? "#a6d9efff" : "transparent"
                FinderFileIcon {
                    anchors.centerIn: parent
                    width: 48; height: 48
                    visible: !tile.modelData.volume
                    family: tile.modelData.family || "unknown"
                    badge: tile.modelData.badge || ""
                    linkState: tile.modelData.link || 0
                }
                Rectangle {
                    visible: tile.modelData.volume
                    anchors.centerIn: parent
                    width: 42; height: 46; radius: 7
                    gradient: Gradient {
                        GradientStop { position: 0; color: "#fafbff" }
                        GradientStop { position: 0.85; color: "#aab3bd" }
                        GradientStop { position: 1; color: "#6b7480" }
                    }
                    Rectangle {
                        x: 4; y: 34; width: 34; height: 8; radius: 3; color: "#3d454f"
                        Rectangle { x: 26; y: 2; width: 4; height: 4; radius: 2; color: "#89eab2" }
                    }
                }
            }
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 56
                width: Math.min(tile.width, caption.implicitWidth + 8)
                height: caption.height + 2
                color: tile.selected ? ThemeTokens.accent : "transparent"
                radius: 4
                Text {
                    id: caption
                    anchors.centerIn: parent
                    width: tile.width - 8
                    text: tile.modelData.name
                    textFormat: Text.PlainText
                    font.pixelSize: 13
                    font.weight: Font.Medium
                    lineHeightMode: Text.FixedHeight
                    lineHeight: 16
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.WrapAnywhere
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    color: "white"
                    style: tile.selected ? Text.Normal : Text.Raised
                    styleColor: "#aa000000"
                }
            }
            DragHandler {
                id: drag
                target: null
                acceptedButtons: Qt.LeftButton
                enabled: !tile.modelData.volume
                onActiveChanged: if (active) {
                    desk.select(tile.modelData, 0, true)
                    desk.dragAnchor = tile.modelData.path
                    carrier.Drag.mimeData = {"text/uri-list": desk.controller.dragUris(desk.dragAnchor)}
                    carrier.Drag.active = true
                }
            }
            MouseArea {
                id: pointer
                anchors.fill: parent
                hoverEnabled: true
                acceptedButtons: Qt.LeftButton | Qt.RightButton
                onPressed: function(mouse) {
                    inputRouter.publishSurfaceEvent("desktop-item", mouse.button, true, 1, mouse.x, mouse.y)
                    if (inputRouter.isContextButton(mouse.button)) {
                        desk.select(tile.modelData, 0, true)
                        desk.context(tile.x + mouse.x, tile.y + mouse.y, tile.modelData)
                    }
                }
                onReleased: function(mouse) {
                    inputRouter.publishSurfaceEvent("desktop-item", mouse.button, false, 1, mouse.x, mouse.y)
                }
                onClicked: function(mouse) {
                    if (inputRouter.isPrimaryButton(mouse.button)) desk.select(tile.modelData, mouse.modifiers, false)
                }
                onDoubleClicked: function(mouse) {
                    if (!inputRouter.isPrimaryButton(mouse.button)) return
                    inputRouter.publishSurfaceEvent("desktop-item", mouse.button, true, 2, mouse.x, mouse.y)
                    desk.select(tile.modelData, 0, false)
                    desk.open(tile.modelData.path)
                }
            }
        }
        onItemAdded: desk.layoutChanged()
        onItemRemoved: desk.layoutChanged()
    }
    // Keep the native drag source alive even if a watcher replaces a delegate.
    Item {
        id: carrier
        Drag.dragType: Drag.Automatic
        Drag.supportedActions: Qt.CopyAction
        Drag.proposedAction: Qt.CopyAction
        Drag.onDragFinished: {
            carrier.Drag.active = false
            desk.dragAnchor = ""
        }
    }
    DropArea {
        anchors.fill: parent
        onEntered: function(event) {
            event.accepted = event.hasUrls && !!(event.supportedActions & Qt.CopyAction)
        }
        onDropped: function(event) {
            event.accepted = false
            if (!desk.files || !event.hasUrls) return
            const local = desk.controller.isLocalDrag(event.urls)
            const col = Math.round((desk.startX + 48 - event.x) / 104)
            const row = Math.round((event.y - desk.startY - 46) / 100)
            const hit = desk.controller.icons.find(i => i.column === col && i.row === row)
            if (hit && hit.volume) return
            if (hit && hit.directory && (!local || !desk.files.isSelected(hit.path))) {
                if (desk.controller.copyDrop(desk.files, event.urls, hit.path)) event.accept(Qt.CopyAction)
            } else if (local && desk.dragAnchor) {
                desk.controller.relocate(desk.dragAnchor, col, row)
                event.accept(Qt.CopyAction)
            } else if (desk.controller.copyDrop(desk.files, event.urls, desk.files.currentPath))
                event.accept(Qt.CopyAction)
        }
    }

    Row {
        visible: desk.controller && desk.controller.pages > 1
        anchors.horizontalCenter: parent.horizontalCenter
        y: desk.height - desk.bottomInset - height
        spacing: 6
        Button {
            text: "‹"; height: 25; width: 34
            enabled: desk.controller.page > 0
            onClicked: desk.controller.viewport(desk.columns, desk.rows, desk.controller.page - 1)
        }
        Text {
            anchors.verticalCenter: parent.verticalCenter
            color: "white"; style: Text.Raised; styleColor: "black"
            text: (desk.controller.page + 1) + " / " + desk.controller.pages
        }
        Button {
            text: "›"; height: 25; width: 34
            enabled: desk.controller.page + 1 < desk.controller.pages
            onClicked: desk.controller.viewport(desk.columns, desk.rows, desk.controller.page + 1)
        }
    }
    Dialog {
        id: info
        objectName: "desktopInfo"
        property string token: ""
        property string summary: ""
        anchors.centerIn: parent
        title: "显示简介"
        modal: true
        focus: true
        width: Math.min(390, desk.width - 20)
        standardButtons: Dialog.Close
        onClosed: {
            if (desk.files) desk.files.cancelInformationRequest(token)
            token = ""
            desk.forceActiveFocus()
        }
        contentItem: Label {
            text: info.summary
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 12
            elide: Text.ElideMiddle
            lineHeight: 1.35
        }
    }
    Dialog {
        id: renamePopup
        anchors.centerIn: parent
        title: "重新命名"
        modal: true
        focus: true
        onClosed: desk.forceActiveFocus()
        width: Math.min(350, desk.width - 20)
        standardButtons: Dialog.Ok | Dialog.Cancel
        onOpened: { nameField.forceActiveFocus(); nameField.selectAll() }
        onAccepted: {
            if (nameField.text !== desk.renamePath.slice(desk.renamePath.lastIndexOf("/") + 1))
                desk.controller.renameItem(desk.renamePath, nameField.text)
        }
        contentItem: TextField {
            id: nameField
            objectName: "desktopName"
            onAccepted: renamePopup.accept()
        }
    }
    Connections {
        target: desk.transfers
        function onChanged() {
            if (desk.transfers && desk.transfers.conflict.name) {
                if (!conflict.opened) conflict.open()
            } else conflict.close()
        }
    }
    Dialog {
        id: conflict
        anchors.centerIn: parent
        modal: true
        focus: true
        onClosed: desk.forceActiveFocus()
        title: "目标位置已有同名项目"
        onRejected: desk.transfers.resolveConflict("cancel")
        contentItem: Column {
            spacing: 12
            Text {
                width: buttons.width; elide: Text.ElideMiddle; textFormat: Text.PlainText
                text: desk.transfers ? desk.transfers.conflict.name || "" : ""
                color: ThemeTokens.textStrong
            }
            Row {
                id: buttons
                spacing: 6
                Button { text: "取消"; onClicked: conflict.reject() }
                Button { text: "跳过"; onClicked: desk.transfers.resolveConflict("skip") }
                Button { text: "保留两者"; onClicked: desk.transfers.resolveConflict("keep") }
            }
        }
    }
    Timer { id: clearNotice; interval: 4500; onTriggered: desk.notice = "" }
    Rectangle {
        visible: desk.notice !== "" || !!desk.transfers && desk.transfers.busy
        anchors.horizontalCenter: parent.horizontalCenter
        y: desk.topInset + 8
        width: Math.min(desk.width - 32, 390); height: 46; radius: 12
        color: ThemeTokens.isDark ? "#f52b2b2d" : "#f5ffffff"
        Text {
            anchors.left: parent.left; anchors.leftMargin: 14; anchors.verticalCenter: parent.verticalCenter
            width: parent.width - 96
            color: ThemeTokens.textStrong; textFormat: Text.PlainText; elide: Text.ElideMiddle
            text: desk.transfers && desk.transfers.busy ? desk.transfers.phase + "  " + desk.transfers.currentName : desk.notice
        }
        Button {
            anchors.right: parent.right; anchors.rightMargin: 8; anchors.verticalCenter: parent.verticalCenter
            text: desk.transfers && desk.transfers.busy ? "取消" : "关闭"
            onClicked: { if (desk.transfers && desk.transfers.busy) desk.transfers.cancel(); else desk.notice = "" }
        }
    }
}
