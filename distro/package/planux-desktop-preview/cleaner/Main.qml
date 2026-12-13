import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

ApplicationWindow {
    id: win
    title:"磁盘清理"
    width:Math.min(1010,Screen.width-36); height:Math.min(704,Screen.height-68)
    minimumWidth:690; minimumHeight:470
    visible:true
    color:Theme.windowBackground
    palette.window:Theme.windowBackground
    palette.windowText:Theme.textStrong
    palette.text:Theme.textStrong
    palette.button:Theme.surfaceElevated
    palette.buttonText:Theme.textStrong
    palette.base:Theme.surface
    palette.highlight:Theme.accent
    SystemPalette { id:systemColors }
    Binding { target:Theme; property:"mode"; value:cleaner.appearance }
    Binding { target:Theme; property:"systemMode"; value:systemColors.window.hslLightness<0.5?"dark":"light" }
    readonly property var sections:[
        ["home","空间概览","◉"],["map","空间透视","▦"],
        ["smart","一键清理","✦","智能清理"],["junk","系统垃圾","◇"],["cache","应用缓存","▤"],["residue","应用残留","◌"],["trash","废纸篓","♲"],
        ["large","大文件","▣","文件管理"],["duplicates","重复文件","◫"],["old","旧文件","◷"],["downloads","下载目录","↓"],
        ["dev","开发环境","⌘","开发者工具"],["container","容器数据","⬡"],["ai","AI 模型","✧"],
        ["history","清理历史","↺","维护"],["settings","设置","⚙"]]
    property var result:cleaner.data
    property string view:cleaner.initial?"map":"home"
    property string previous:"home"
    property string testPage:""
    onTestPageChanged: if(testPage) go(testPage)
    property string rootPath:cleaner.initial || cleaner.home
    property int folder:0
    property int offset:0
    property bool aged:false
    property bool tiles:true
    property bool paused:false
    property string statusText:""
    property var chosen:[]
    readonly property bool busy:cleaner.job!==""
    readonly property bool review:view==="review"
    readonly property bool listing:!["home","history","settings"].includes(view)
    readonly property bool ready:result.ready===true && result.view===view
    readonly property var rows:ready?result.rows:[]
    readonly property string caption:review?"确认清单":sections.find(e=>e[0]===view)[1]
    function send(op,extra) {
        paused=false
        statusText=""
        cleaner.submit(op,Object.assign({root:rootPath,view:view,parent:folder,offset:offset,aged:aged},extra||{}))
    }
    function go(key) {
        if(busy) return
        view=key; folder=0; offset=0; chosen=[]; aged=false
        send("dismiss")
    }
    function scan() {
        folder=0; offset=0; chosen=[]
        send("scan")
    }
    function navigate(id) { folder=id; offset=0; chosen=[]; send("page") }
    function select(id) { chosen=chosen.includes(id)?chosen.filter(n=>n!==id):chosen.concat([id]) }
    function confirmPlan(action) {
        previous=view; view="review"; offset=0
        send("plan",{action:action,ids:chosen,from:previous})
    }

    function shade(k) { return ({"媒体":"#7063dc","文档":"#2687eb","应用":"#17a28b","系统":"#e58c42","其他":"#8a94ab"})[k] }
    Component.onCompleted: send(cleaner.initial?"scan":"init")
    Timer { interval:150; repeat:true; running:win.busy; onTriggered:win.statusText=cleaner.progress() }
    Timer { interval:3600000; repeat:true; running:cleaner.periodic
        onTriggered: if(!busy && view==="home" && !preview.visible) scan()
    }
    Connections {
        target:cleaner
        function onRaiseRequested() { win.showNormal(); win.raise(); win.requestActivate(); if(!busy && !review) go("home") }
        function onPreview(text) { previewBody.text=text; preview.open() }
    }
    component Txt: Label {
        color:Theme.textStrong; font.pixelSize:13
        textFormat:Text.PlainText; elide:Text.ElideRight
    }
    component Note: Txt { color:Theme.mutedText; font.pixelSize:12 }
    component Action: Button {
        id:act
        property bool primary:false
        property bool danger:false
        implicitHeight:32
        leftPadding:13; rightPadding:13
        opacity:enabled?1:0.52
        contentItem:Txt { text:act.text; color:act.primary?"white":Theme.textStrong; horizontalAlignment:Text.AlignHCenter; verticalAlignment:Text.AlignVCenter }
        background:Rectangle {
            radius:8
            border.color:act.activeFocus?Theme.accent:act.primary?"transparent":Theme.border
            color:act.primary?(act.danger?"#c43e4c":"#3467db"):act.hovered?Theme.surfaceHover:Theme.surface
            opacity:act.down?0.7:1
        }
    }
    RowLayout {
        anchors.fill:parent; spacing:0
        Rectangle {
            Layout.fillHeight:true; Layout.preferredWidth:win.width<860?152:185
            color:Theme.sidebarBackground
            ColumnLayout {
                anchors.fill:parent; anchors.margins:10; spacing:6
                RowLayout {
                    Layout.leftMargin:5
                    Image { source:"qrc:/planux-cleaner.png"; sourceSize:Qt.size(34,34) }
                    Txt { text:"磁盘清理"; font.bold:true; font.pixelSize:16 }
                }
                ListView {
                    Layout.fillWidth:true; Layout.fillHeight:true; clip:true
                    model:win.sections
                    ScrollBar.vertical:ScrollBar {}
                    delegate:Column {
                        required property var modelData
                        width:ListView.view.width
                        Note { visible:!!modelData[3]; text:modelData[3]||""; leftPadding:10; topPadding:13; bottomPadding:5 }
                        ItemDelegate {
                            id:nav; width:parent.width; height:33
                            enabled:!busy && !review
                            highlighted:modelData[0]===view
                            onClicked:go(modelData[0])
                            background:Rectangle { radius:8; color:nav.highlighted?"#3467db":nav.hovered?Theme.border:"transparent" }
                            contentItem:Row {
                                spacing:7
                                Txt { text:modelData[2]; width:19; horizontalAlignment:Text.AlignHCenter; color:nav.highlighted?"white":Theme.accent }
                                Txt { text:modelData[1]; color:nav.highlighted?"white":Theme.textStrong }
                            }
                        }
                    }
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth:true; Layout.fillHeight:true; Layout.margins:win.width<860?16:25
            spacing:12
            RowLayout {
                Txt { text:caption; font.pixelSize:21; font.bold:true; Layout.fillWidth:true }
                Action { visible:!busy && !review && view!=="settings" && view!=="home"; text:result.ready?"重新扫描":"智能扫描"; primary:view!=="home"; onClicked:scan() }
                Action { visible:["scan","hash"].includes(cleaner.job); text:paused?"继续":"暂停"; onClicked:{ paused=!paused; cleaner.pause(paused) } }
                Action { visible:["scan","hash","execute"].includes(cleaner.job); text:"停止"; onClicked:cleaner.cancel() }
            }
            Note {
                Layout.fillWidth:true; elide:Text.ElideMiddle
                text:busy?(paused?"已暂停":({"scan":"正在扫描","hash":"正在比对","execute":"正在处理"})[cleaner.job]||"正在读取")+"  "+statusText:
                    (result.volume||"")+"   ·   "+(view==="map" && result.path?result.path:rootPath)+(result.ready?"   ·   跳过 "+result.skipped+" 项":"")
            }
            ProgressBar { Layout.fillWidth:true; visible:busy; indeterminate:visible }
            Txt { visible:!!result.message && !busy; text:result.message||""; wrapMode:Text.Wrap; Layout.fillWidth:true; color:Theme.accent }
            Loader {
                Layout.fillWidth:true; Layout.fillHeight:true
                sourceComponent:view==="home"?overview:view==="settings"?preferences:view==="history"?timeline:browser
            }
        }
    }

    Component {
        id:overview
        ScrollView {
            id:scroll
            contentWidth:availableWidth; clip:true
            ColumnLayout {
                width:scroll.availableWidth; spacing:14
                RowLayout {
                    Txt { Layout.fillWidth:true; text:result.capacity||"正在读取卷信息"; font.pixelSize:16; font.bold:true }
                    Action { visible:ready && !busy; text:"重新扫描"; onClicked:scan() }
                }
                Rectangle {
                    Layout.fillWidth:true; height:20; radius:6; color:Theme.border; clip:true
                    Row {
                        anchors.fill:parent
                        Repeater {
                            model:result.bar||[]
                            Rectangle { height:20; width:parent.width*modelData.bytes/Math.max(1,result.total); color:shade(modelData.name) }
                        }
                        Rectangle {
                            height:20; color:"#969fb4"
                            width:Math.max(0,parent.width*(1-result.free/Math.max(1,result.total))-
                                    parent.width*(result.bar||[]).reduce((n,e)=>n+e.bytes,0)/Math.max(1,result.total))
                        }
                    }
                }
                Flow {
                    Layout.fillWidth:true; spacing:10
                    Repeater {
                        model:result.bar||[]
                        Row { spacing:4; Rectangle { width:9;height:9;radius:3;color:shade(modelData.name); y:4 }
                            Note { text:modelData.name+" "+modelData.size } }
                    }
                    Note { text:"深灰为未分类，浅灰为可用空间" }
                }
                Note {
                    Layout.fillWidth:true; visible:ready
                    text:"所选范围已分析 "+(result.analyzed||"")+"，容量条按整卷显示"
                }
                Rectangle {
                    Layout.fillWidth:true; implicitHeight:144; radius:16
                    color:Theme.accentSoft
                    Column {
                        anchors.centerIn:parent; spacing:9
                        Txt { anchors.horizontalCenter:parent.horizontalCenter; text:ready?"推荐清理 · 预计释放":"分析文件与可再生缓存"; color:Theme.mutedText }
                        Txt { anchors.horizontalCenter:parent.horizontalCenter; font.pixelSize:25; font.bold:true; text:ready?result.recommended:"查看空间占用" }
                        Action { anchors.horizontalCenter:parent.horizontalCenter; enabled:!busy; primary:true; text:ready?"查看清理明细":"智能扫描"; onClicked:ready?go("smart"):scan() }
                    }
                }
                RowLayout {
                    Txt { text:"清理建议"; font.bold:true; font.pixelSize:16; Layout.fillWidth:true }
                    Action { text:ready?"空间透视  ›":"选择扫描范围"; enabled:!busy; onClicked:go(ready?"map":"settings") }
                }
                Repeater {
                    model:[["cache","应用缓存","缩略图、浏览器资源"],["junk","系统垃圾","旧日志、临时文件与崩溃报告"],["dev","开发环境","依赖缓存和构建目录"],["trash","废纸篓","检查后永久删除"]]
                    ItemDelegate {
                        Layout.fillWidth:true; height:44; enabled:!busy
                        background:Rectangle { radius:8; color:parent.hovered?Theme.surfaceHover:Theme.surfaceElevated }
                        contentItem:RowLayout {
                            Txt { text:modelData[1]; Layout.preferredWidth:85 }
                            Note { text:modelData[2]; Layout.fillWidth:true }
                            Txt { text:(ready?(result.sizes[modelData[0]]||"0 B"):"待扫描")+"   ›" }
                        }
                        onClicked:go(modelData[0])
                    }
                }
            }
        }
    }
    Component {
        id:browser
        ColumnLayout {
            spacing:8
            enabled:!busy
            RowLayout {
                visible:ready
                Action { visible:view==="map" && folder>0; text:"上一级"; onClicked:navigate(result.up) }
                Action { visible:view==="map"; text:tiles?"列表":"树图"; onClicked:tiles=!tiles }
                CheckBox { id:typeToggle; visible:view==="map" && tiles; checked:true; text:"按类型着色" }
                CheckBox { visible:view==="trash"; text:"入篓超过 30 天"; checked:aged; onClicked:{ aged=checked; offset=0; chosen=[]; send("page") } }
                Action { visible:view==="duplicates"; text:"比对内容"; onClicked:{ chosen=[];offset=0;send("hash") } }
                Item { Layout.fillWidth:true }
                Txt { text:(result.count||0)+" 项  ·  "+(result.sum||"") }
            }
            Txt {
                Layout.fillWidth:true; wrapMode:Text.Wrap
                color:review && result.mode!=="move"?Theme.errorText:Theme.mutedText
                text:review?(result.mode==="move"?"将移到废纸篓，不立即释放空间":"永久删除以下项目，无法撤销。预计释放 "+result.sum):
                    view==="smart"?"仅推荐可再生缓存。清理前请关闭相关程序。":
                    view==="trash"?"永久删除只支持普通文件。目录请在访达中处理。":
                    view==="duplicates"?"按大小分组后计算 SHA-256。请为每组保留至少一份。":
                    view==="map" && tiles?"点击目录下钻，点击文件选择，右键定位。面积按本页已分配空间计算。":
                    view==="large"?"逻辑大小至少 100 MiB，按占用空间排序。":
                    view==="old"?"超过 180 天未修改的文件。":"绿色可再生   ·   黄色建议检查   ·   红色手动处理"
            }
            Item {
                Layout.fillWidth:true; Layout.fillHeight:true
                Mosaic {
                    anchors.fill:parent
                    visible:view==="map" && tiles
                    rows:visible?win.rows:[]
                    byType:typeToggle.checked
                    onEnter:e=>{if(e.dir) navigate(e.id); else if(e.can) {select(e.id);tiles=false} }
                    onReveal:path=>cleaner.reveal(path)
                }
                ListView {
                    anchors.fill:parent; clip:true
                    visible:view!=="map" || !tiles
                    model:win.rows
                    ScrollBar.vertical:ScrollBar {}
                    delegate:Rectangle {
                        id:cell
                        required property var modelData
                        property var entry:modelData
                        height:82; width:ListView.view.width
                        color:chosen.includes(entry.id)?Theme.accentSoft:Theme.windowBackground
                        Rectangle { width:parent.width; height:1; color:Theme.divider; anchors.bottom:parent.bottom }
                        RowLayout {
                            anchors.fill:parent; anchors.rightMargin:9
                            CheckBox {
                                visible:!review; enabled:cell.entry.can
                                checked:chosen.includes(cell.entry.id)
                                onClicked:win.select(cell.entry.id)
                            }
                            Rectangle { width:8;height:8;radius:4;color:["#1ab477","#df9323","#df5561"][cell.entry.risk] }
                            ColumnLayout {
                                Layout.fillWidth:true; spacing:3
                                Txt { Layout.fillWidth:true; font.bold:true; text:cell.entry.name }
                                Note { Layout.fillWidth:true; text:cell.entry.path; elide:Text.ElideMiddle }
                                Note { Layout.fillWidth:true; text:cell.entry.detail }
                                HoverHandler { id:infoHover }
                                ToolTip.visible:infoHover.hovered
                                ToolTip.text:cell.entry.path+"\n"+cell.entry.detail
                            }
                            Txt { text:cell.entry.size }
                            Action {
                                visible:cell.entry.preview || (view==="map" && cell.entry.dir)
                                text:cell.entry.dir?"进入":"预览"
                                onClicked:cell.entry.dir?navigate(cell.entry.id):send("preview",{id:cell.entry.id})
                            }
                            Action { text:"定位"; onClicked:cleaner.reveal(cell.entry.path) }
                        }
                    }
                }
                Note { visible:!win.rows.length && !busy; anchors.centerIn:parent; text:!ready?"请先智能扫描":view==="duplicates" && !result.duplicates?"点击「比对内容」查找重复文件":"没有符合条件的项目" }
            }
            RowLayout {
                Action { visible:offset>0; text:"上一页"; onClicked:{offset-=80;send("page")} }
                Action { visible:offset+80<result.count; text:"下一页"; onClicked:{offset+=80;send("page")} }
                Item { Layout.fillWidth:true }
                Action { visible:view==="trash" && ready && rows.length>0; text:"选中本页"; onClicked:chosen=chosen.concat(rows.filter(e=>e.can && !chosen.includes(e.id)).map(e=>e.id)) }
                Action { visible:review; text:"取消"; onClicked:{view=previous;offset=0;send("dismiss")} }
                Action {
                    visible:review; enabled:ready && result.planned>0
                    primary:true; danger:result.mode!=="move"
                    text:result.mode==="move"?"确认移入废纸篓":"确认永久删除"
                    onClicked:{view="home";chosen=[];offset=0;send("execute")}
                }
                Action {
                    visible:!review && ready; enabled:chosen.length>0
                    text:"检查所选 "+chosen.length+" 项"; primary:true
                    onClicked:confirmPlan(view==="trash"?"purge":view==="smart"?"selected":"move")
                }
                Action { visible:view==="smart" && ready; enabled:result.count>0; text:"一键清理…"; onClicked:confirmPlan("clean") }
            }
        }
    }
    Component {
        id:preferences
        ColumnLayout {
            enabled:!busy
            Txt { text:"扫描范围 · 默认个人目录，可输入挂载点" }
            TextField { id:scope; Layout.fillWidth:true; text:rootPath }
            RowLayout {
                Action { text:"个人目录"; onClicked:scope.text=cleaner.home }
                Action { text:"系统卷"; onClicked:scope.text="/" }
            }
            Txt { text:"额外保护的目录及其全部内容" }
            TextField { id:guard; Layout.fillWidth:true; text:cleaner.protection; placeholderText:"请输入绝对路径" }
            RowLayout {
                Txt { text:"外观" }
                ComboBox { id:style; model:["跟随系统","浅色","深色"]; currentIndex:["system","light","dark"].indexOf(cleaner.appearance) }
                CheckBox { id:autoScan; text:"概览打开时每小时扫描"; checked:cleaner.periodic }
            }
            Note { Layout.fillWidth:true; wrapMode:Text.Wrap; text:"扫描不会自动删除。低于 5% 时提醒。跳过链接、其他挂载点和无权读取的项目。系统目录仅供分析。" }
            Action { primary:true; text:"应用并扫描"; enabled:scope.text.startsWith("/") && (!guard.text || guard.text.startsWith("/"))
                onClicked:{ cleaner.configure(guard.text,autoScan.checked,["system","light","dark"][style.currentIndex]); rootPath=scope.text; view="home";scan() } }
            Item { Layout.fillHeight:true }
        }
    }
    Component {
        id:timeline
        ListView {
            clip:true; model:result.history||[]
            ScrollBar.vertical:ScrollBar {}
            delegate:Txt { width:ListView.view.width; wrapMode:Text.Wrap; text:modelData; padding:10 }
            Note { visible:parent.count===0; text:"此目录暂无记录" }
        }
    }
    Dialog {
        id:preview
        title:"文件预览 · 前 4 KiB"
        anchors.centerIn:parent; width:win.width*0.7; height:win.height*0.65
        modal:true; standardButtons:Dialog.Close
        contentItem:ScrollView { TextArea { id:previewBody; readOnly:true; textFormat:TextEdit.PlainText; wrapMode:TextEdit.WrapAnywhere } }
    }
}
