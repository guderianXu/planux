import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "."

ApplicationWindow {
    id: win
    property bool systemMenuReady: false
    readonly property bool canNavigate: !busy && !review && !preview.visible
        && !filterDialog.visible && !dockerDialog.visible
    function sectionCommands(keys) {
        return sections.filter(s=>keys.includes(s[0])).map(s=>({
            label:s[1], checked:view===s[0], enabled:canNavigate, run:()=>win.go(s[0])
        }))
    }
    readonly property var systemMenus: [
        {label:"磁盘清理", items:[
            {label:"设置…", enabled:canNavigate, run:()=>win.go("settings")}
        ]},
        {label:"文件", items:[
            {label:"智能扫描", enabled:canNavigate && !workspaceView && view!=="settings", run:()=>win.scan()},
            {label:"取消选择", enabled:canNavigate && chosen.length>0, run:()=>{ win.chosen=[]; win.selectionStart=-1 }}
        ]},
        {label:"显示", items:sectionCommands(["home","map","all","large","similar","duplicates","old","downloads"])},
        {label:"清理", items:sectionCommands(["advice","smart","junk","cache","residue","trash"])},
        {label:"开发", items:sectionCommands(["ws","dev","container","ai","projects","git","vhd"])},
        {label:"维护", items:sectionCommands(["health","growth","retry","history"])},
        {label:"窗口", items:[
            {label:"最小化", run:()=>win.showMinimized()},
            {label:"关闭窗口", run:()=>win.close()}
        ]}
    ]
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
        ["advice","清理优先级","✧","智能清理"],["smart","一键清理","✦"],["junk","系统垃圾","◇"],["cache","应用缓存","▤"],["residue","应用残留","◌"],["trash","废纸篓","♲"],
        ["all","全部文件","☷","文件管理"],["large","大文件","▣"],["similar","相似媒体","▧"],["duplicates","重复文件","◫"],["old","旧文件","◷"],["downloads","下载目录","↓"],
        ["ws","开发者清理","⌘","开发者工具"],["dev","当前范围产物","▤"],["container","容器数据","⬡"],["ai","AI 模型","✧"],
        ["projects","项目占用","▤"],["git","Git 对象库","◇"],["vhd","虚拟磁盘","▤"],["health","磁盘健康","◉","维护"],["growth","空间变化","↗"],["retry","未完成项目","↻"],["history","清理历史","↺"],["settings","设置","⚙"]]
    property var result:cleaner.data
    property string view:cleaner.initial?"map":"home"
    readonly property bool workspaceView:view==="ws"
    property string previous:"home"
    property string testPage:""
    property string testVariant:""
    onTestPageChanged: if(testPage) go(testPage)
    property string rootPath:cleaner.initial || cleaner.home
    property int folder:0
    property int offset:0
    property string sortKey:"size"
    property bool descending:true
    function changeSort(key) {
        if (busy) return
        descending=sortKey===key ? !descending : key!=="name"
        sortKey=key
        if (!review) {
            cleaner.remember(view+"/sort",sortKey)
            cleaner.remember(view+"/desc",descending)
        }
        selectionStart=-1
        offset=0
        send("page")
    }
    property string search:""
    property var filters:({type:"",min:0,max:0,after:0,before:0})
    property int threshold:cleaner.pref("large",100)
    property int selectionStart:-1
    property bool dirty:false
    property double lastScan:0
    property bool automaticRefresh:cleaner.pref("autoUpdate",true)
    property string previewLabel:""
    property int refreshMinutes:cleaner.pref("minutes",60)
    property int lowPercent:cleaner.pref("low",5)
    property string speed:"正在采样…"
    property var dockerData:({docker:[],dockerNote:""})
    property var focusedEntry:({})
    property var pathsInFlight:[]
    property int layoutMode:cleaner.pref("layout",0)
    property int zoomSize:cleaner.pref("zoom",108)
    property bool radial:false
    property var rates:[]
    property string restoreJob:""
    property int cursor:-1
    property var comparePair:[]
    property real factor:1
    readonly property bool gridActive:layoutMode===1 && !review && (view!=="map" || !tiles)
    readonly property bool columns:layoutMode===2 && !review && (view!=="map" || !tiles)
    function quick(step){
        if(!listing || busy || !rows.length)return
        let pos=cursor<0?0:cursor+step
        for(;pos>=0&&pos<rows.length;pos+=step||1)if(rows[pos].preview){
            cursor=pos;focusedEntry=rows[pos];inspectEntry(focusedEntry,false);return
        }
    }
    Shortcut { sequence:"Space"; enabled:!busy && !preview.visible && listing && cursor>=0 && !(win.activeFocusItem && win.activeFocusItem.hasOwnProperty("selectedText"));onActivated:quick(0) }
    Shortcut {sequence:"Right";enabled:preview.visible;onActivated:quick(1)}
    Shortcut {sequence:"Left";enabled:preview.visible;onActivated:quick(-1)}
    Shortcut {sequence:"Space";enabled:preview.visible;onActivated:preview.close()}
    Dialog {
        id:undoDialog;width:Math.min(430,win.width-36);modal:true;anchors.centerIn:parent;title:"恢复本批次中仍可恢复的项目？"
        standardButtons:Dialog.Ok|Dialog.Cancel
        contentItem:Txt {text:"保留原位置的同名文件。永久删除的项目无法恢复。";padding:10}
        onAccepted:send("restore",{job:restoreJob})
    }
    Dialog {
        id:compareDialog;modal:true;anchors.centerIn:parent;width:win.width*0.9;height:win.height*0.8
        title:"并排对比 · 滚轮同步缩放";standardButtons:Dialog.Close
        contentItem:RowLayout {
            Repeater {
                model:comparePair
                ColumnLayout {
                    required property var modelData
                    Layout.fillWidth:true;Layout.fillHeight:true
                    Item {
                        Layout.fillWidth:true;Layout.fillHeight:true;clip:true
                        Image { anchors.fill:parent;source:modelData.thumb;fillMode:Image.PreserveAspectFit;scale:factor;asynchronous:true }
                        WheelHandler {target:null;onWheel:e=>{factor=Math.min(5,Math.max(1,factor+e.angleDelta.y/480));e.accepted=true}}
                    }
                    Txt {Layout.fillWidth:true;text:modelData.path;elide:Text.ElideMiddle}
                    Note {text:modelData.fileSize+" · "+modelData.modified}
                }
            }
        }
    }
    property bool aged:false
    property bool tiles:true
    property bool splitView:false
    onTestVariantChanged:{if(testVariant==="split")splitView=true;if(testVariant==="grid")layoutMode=1;if(testVariant==="columns")layoutMode=2;if(testVariant==="sun")radial=true}
    property bool paused:false
    property string statusText:""
    property var chosen:[]
    readonly property bool busy:cleaner.job!==""
    readonly property bool review:view==="review" || (workspaceView && !!cleaner.workspaceData.review)
    readonly property bool listing:!["home","history","settings"].includes(view)
    readonly property bool ready:result.ready===true && result.view===view
    readonly property var rows:ready?result.rows:[]
    readonly property string caption:workspaceView?"开发者清理":review?"确认清单":sections.find(e=>e[0]===view)[1]
    function send(op,extra) {
        if(["scan","dismiss","page","hash","similar","execute","plan","restore"].includes(op)){cursor=-1;focusedEntry={}}
        paused=false
        statusText=""
        cleaner.submit(op,Object.assign({},filters,{search:search,largeMiB:threshold,root:rootPath,view:view,parent:folder,offset:offset,aged:aged,sort:sortKey,descending:descending},extra||{}))
    }
    function applySearch(term) {
        search=term;offset=0;chosen=[];selectionStart=-1
        send("page")
    }
    function restoreOrder(key) {
        sortKey=cleaner.pref(key+"/sort",key==="advice"?"value":"size")
        descending=cleaner.pref(key+"/desc",true)
    }
    function go(key) {
        if(busy || review) return
        search=""; filters={type:"",min:0,max:0,after:0,before:0}
        restoreOrder(key); selectionStart=-1
        if (key==="health") { rates=[]; speed="正在采样…" }
        view=key; folder=0; offset=0; chosen=[]; aged=false
        if(!workspaceView)send("dismiss")
    }
    function scan(full=false) {
        dirty=false;lastScan=Date.now();pathsInFlight=[];selectionStart=-1
        folder=0; offset=0; chosen=[]
        send("scan",{full:full===true})
    }
    function navigate(id) { selectionStart=-1;search=""; folder=id; offset=0; chosen=[]; send("page") }
    function select(id) { chosen=chosen.includes(id)?chosen.filter(n=>n!==id):chosen.concat([id]) }
    function pick(index,modifiers) {
        cursor=index
        const e=rows[index]
        if (!e || !e.can || review) return
        if ((modifiers & Qt.ShiftModifier) && selectionStart>=0) {
            let start=Math.min(selectionStart,index),end=Math.max(selectionStart,index)
            let next=new Set(chosen)
            for (let i=start;i<=end && i<rows.length;++i) if(rows[i].can) next.add(rows[i].id)
            chosen=Array.from(next)
        } else if(modifiers & Qt.ControlModifier) select(e.id)
        else chosen=[e.id]
        selectionStart=index
    }
    function inspectEntry(e,system=true) {
        if (busy) return
        cursor=rows.findIndex(item=>item.id===e.id)
        if (e.dir) {
            if (view==="map") navigate(e.id)
            else planuxFinder.reveal(e.path)
        } else if(e.preview) send("preview",{id:e.id,system:system})
    }
    function showMenu(e) {
        if(e.id<0 || busy) return
        focusedEntry=e;fileMenu.popup()
    }
    function confirmPlan(action) {
        previous=view; view="review"; offset=0
        send("plan",{action:action,ids:chosen,from:previous,filtered:true})
    }

    function shade(k) { return ({"媒体":"#7063dc","文档":"#2687eb","应用":"#17a28b","系统":"#e58c42","其他":"#8a94ab"})[k] }
    Component.onCompleted:{restoreOrder(view);send(cleaner.initial?"scan":"init")}
    Timer { interval:150; repeat:true; running:win.busy; onTriggered:{win.statusText=cleaner.progress();if(cleaner.job==="scan") pathsInFlight=cleaner.recent()} }
    Timer { interval:2500; repeat:true; running:win.visible && !workspaceView && (view==="health" || (!!result.ready && !review && view!=="settings"))
        onTriggered: if (!busy && !fileMenu.visible && !preview.visible && !filterDialog.visible && !dockerDialog.visible) {
            if(view==="health") send("io")
            else if(!dirty && !chosen.length) send("watch")
            else if(dirty && view==="home" && automaticRefresh && Date.now()-lastScan>30000 && win.active) scan()
        }
    }
    Timer { interval:refreshMinutes*60000; repeat:true; running:cleaner.periodic && !workspaceView
        onTriggered: if(!busy && !review && !chosen.length && !preview.visible && !fileMenu.visible && !filterDialog.visible && !dockerDialog.visible && view!=="settings") scan(true)
    }
    Connections {
        target:cleaner
        function onRaiseRequested() { win.showNormal(); win.raise(); win.requestActivate(); if(!busy && !review) go("home") }
        function onPreview(text,image) { previewBody.text=text; previewImage.source=image; if(!preview.visible)preview.open() }
        function onObserved(changed) { if(changed) dirty=true }
        function onIoSample(text,r,w) {
            win.speed=text
            const now=Date.now()
            const last=rates.length ? rates[rates.length-1][2] : 0
            if (r<0 || w<0 || now<=last || now-last>6000) rates=[]
            if (r>=0 && w>=0) rates=rates.slice(-59).concat([[r,w,now]])
        }
        function onDockerReport(report) { win.dockerData=report; dockerDialog.open() }
        function onSelection(ids) { win.chosen=ids }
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
            Item {
                Layout.fillWidth:true
                implicitHeight:32
                Txt {
                    anchors.left:parent.left; anchors.right:headerActions.left
                    anchors.verticalCenter:parent.verticalCenter
                    text:caption; font.pixelSize:21; font.bold:true
                }
                Row {
                    id:headerActions
                    anchors.right:parent.right; spacing:6
                    Action { visible:!workspaceView && !busy && !review && view!=="settings" && view!=="home"; text:result.ready?"重新扫描":"智能扫描"; primary:view!=="home"; onClicked:scan() }
                    Action { visible:["wsScan","scan","similar","hash"].includes(cleaner.job); text:paused?"继续":"暂停"; onClicked:{ paused=!paused; cleaner.pause(paused) } }
                    Action { visible:["wsScan","scan","similar","hash","execute"].includes(cleaner.job); text:"停止"; onClicked:cleaner.cancel() }
                }
            }
            Note {
                Layout.fillWidth:true; elide:Text.ElideMiddle
                text:busy?(paused?"已暂停":({"wsScan":"扫描工作区","wsExecute":"正在移入废纸篓","scan":"正在扫描","hash":"正在比对","execute":"正在处理"})[cleaner.job]||"正在读取")+"  "+statusText:
                    workspaceView?"独立工作区  ·  不影响普通磁盘扫描范围":(result.volume||"")+"   ·   "+(view==="map" && result.path?result.path:rootPath)+(result.ready?"   ·   跳过 "+result.skipped+" 项":"")
            }
            ProgressBar { Layout.fillWidth:true; visible:busy; indeterminate:visible }
            Note { visible:!workspaceView && dirty && !review && !busy; text:"目录有变化，重新扫描可更新结果"; color:Theme.accent }
            RowLayout {
                visible:planuxFinder.notice.length>0
                Txt { Layout.fillWidth:true; text:planuxFinder.notice; wrapMode:Text.Wrap; maximumLineCount:3; color:Theme.textStrong }
                Action { text:"关闭"; onClicked:planuxFinder.dismiss() }
            }
            Txt { visible:!workspaceView && !!result.message && !busy; text:result.message||""; wrapMode:Text.Wrap; Layout.fillWidth:true; color:Theme.accent }
            ColumnLayout {
                visible:cleaner.job==="scan"
                Layout.fillWidth:true; Layout.fillHeight:true
                Txt { text:"正在建立文件索引"; font.bold:true; font.pixelSize:16 }
                Repeater {
                    model:pathsInFlight
                    Note { Layout.fillWidth:true;text:modelData;elide:Text.ElideMiddle }
                }
                Item {Layout.fillHeight:true}
            }
            Loader {
                visible:cleaner.job!=="scan"
                Layout.fillWidth:true; Layout.fillHeight:true
                sourceComponent:workspaceView?workspaceComponent:["growth","projects","history"].includes(view)?records:view==="health"?healthPage:view==="home"?overview:view==="settings"?preferences:browser
            }
        }
    }

    Component { id:workspaceComponent; WorkspacePane {} }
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
                    text:"已分析 "+(result.analyzed||"")+" · 监听 "+(result.watched||0)+" 个目录 · "+(result.indexed?"本地索引":"临时索引")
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
                visible:ready && !review
                TextField {
                    id:term; Layout.fillWidth:true; text:win.search
                    placeholderText:"搜索文件名、路径或扩展名"
                    onAccepted:win.applySearch(text)
                }
                ComboBox {
                    visible:view!=="map"||!tiles
                    implicitWidth:84;model:["列表","网格","分栏"];currentIndex:layoutMode
                    onActivated:i=>{layoutMode=i;cleaner.remember("layout",i)}
                }
                Action { text:"搜索";onClicked:win.applySearch(term.text) }
                Action { text:"筛选";primary:!!(filters.min||filters.max||filters.type||filters.after||filters.before);onClicked:filterDialog.open() }
                Action { visible:!!search || !!term.text; text:"清空";onClicked:{term.text="";win.applySearch("")} }
                Action { visible:view!=="similar" && (view!=="map" || !tiles || win.splitView);text:"批量";onClicked:batch.popup() }
            }
            Flickable {
                visible:ready && view==="map"; Layout.fillWidth:true; implicitHeight:25
                contentWidth:trail.width;clip:true
                onContentWidthChanged:contentX=Math.max(0,contentWidth-width)
                Row {
                    id:trail
                    Repeater {
                        model:result.crumbs||[]
                        Action { text:modelData.name+"  ›";height:25;onClicked:navigate(modelData.id) }
                    }
                }
            }
            RowLayout {
                visible:ready && ["map","trash","duplicates","similar","container","advice"].includes(view)
                Action { visible:view==="map" && folder>0; text:"上一级"; onClicked:navigate(result.up) }
                Action { visible:view==="map"; text:tiles?"列表":"树图"; onClicked:tiles=!tiles }
                Action { visible:view==="map" && tiles && win.width>=860; text:win.splitView?"收起列表":"联动列表"; onClicked:win.splitView=!win.splitView }
                ComboBox { visible:view==="map" && tiles;implicitWidth:92;model:["矩形图","环形图","旭日图"];currentIndex:radial?2:chart.rings?1:0;onActivated:i=>{radial=i===2;chart.rings=i===1} }
                ComboBox { id:tint; visible:view==="map" && tiles && !radial; implicitWidth:100; model:["按目录","按类型","按时间"] }
                Action { visible:view==="container"; text:"检查本机 Docker"; onClicked:send("docker") }
                CheckBox { visible:view==="trash"; text:"入篓超过 30 天"; checked:aged; onClicked:{ aged=checked; offset=0; chosen=[]; send("page") } }
                Action {visible:view==="advice";text:"按优先级";onClicked:changeSort("value")}
                Action {visible:view==="similar";text:"分析相似度";onClicked:{chosen=[];offset=0;send("similar")}}
                Action {visible:view==="similar";text:"对比两项";enabled:rows.filter(e=>chosen.includes(e.id)).length===2
                    onClicked:{comparePair=rows.filter(e=>chosen.includes(e.id));factor=1;compareDialog.open()}}
                Action { visible:view==="duplicates"; text:"比对内容"; onClicked:{ chosen=[];offset=0;send("hash") } }
                ComboBox {id:keep;visible:view==="duplicates" && result.duplicates;implicitWidth:146
                    model:["保留最早创建","保留最新修改","优先指定目录","保留下载目录外","保留原名"] }
                TextField {id:preferred;Layout.fillWidth:true;visible:keep.visible && keep.currentIndex===2;placeholderText:"优先保留的绝对路径"}
                Action {visible:keep.visible;text:"选择副本";enabled:keep.currentIndex!==2 || preferred.text.startsWith("/")
                    onClicked:send("suggest",{keep:keep.currentIndex,preferred:preferred.text})}
            }
            RowLayout {
                visible:ready
                spacing:6
                Note { text:"排序"; visible:win.width>900 }
                Repeater {
                    model:[["size","文件大小"],["name","文件名"],["modified","修改时间"]]
                    Action {
                        required property var modelData
                        primary:win.sortKey===modelData[0]
                        text:modelData[1]+(primary?(win.descending?" ↓":" ↑"):"")
                        Accessible.name:modelData[1]+(primary?(win.descending?"，降序":"，升序"):"")
                        onClicked:win.changeSort(modelData[0])
                    }
                }
                Txt { Layout.fillWidth:true; horizontalAlignment:Text.AlignRight; text:(result.count||0)+" 项 · 占用 "+(result.sum||"") }
            }
            Txt {
                Layout.fillWidth:true; wrapMode:Text.Wrap
                color:review && result.mode!=="move"?Theme.errorText:Theme.mutedText
                text:review?(result.mode==="move"?"将移到废纸篓，不立即释放空间":"永久删除以下项目，无法撤销。预计释放 "+result.sum):
                    view==="similar"?"仅供核对。选中本页两项对比，视频按采样帧、音频按前 30 秒判断。":
                    view==="advice"?"按可再生成性、时间、占用与重复状态排序。分数不改变清理权限。":
                    view==="retry"?"重新扫描后手动复核原路径，重试只移到废纸篓。永久删除请回原分类操作。":
                    view==="smart"?"一键清理仅处理筛选范围内的可再生缓存，请先关闭相关程序。":
                    view==="all"?"批量全选仅选择文件。选中目录会移动其全部内容。":
                    view==="git"?"仅分析 Git 历史对象，请用 Git 工具管理仓库。":
                    view==="vhd"?"只显示扫描范围内的虚拟磁盘文件。正在使用的磁盘由宿主机管理。":
                    view==="trash"?"永久删除只支持普通文件。目录请在访达中处理。":
                    view==="duplicates"?"相同内容相邻显示。保留规则仅预选副本，确认后移入废纸篓。":
                    view==="map" && tiles && radial?"内圈为当前目录的直接子项，单击目录下钻，极小项目留白。":
                    view==="map" && tiles?"按整个目录占用计算 · 滚轮缩放 · 右键查看操作":
                    view==="large"?"逻辑大小至少 "+threshold+" MiB。":
                    view==="old"?"超过 180 天未修改的文件。":"绿色可再生   ·   黄色建议检查   ·   红色手动处理"
            }
            RowLayout {
                Layout.fillWidth:true; Layout.fillHeight:true
                Sunburst {
                    visible:view==="map" && tiles && radial
                    Layout.fillWidth:true;Layout.fillHeight:true
                    slices:visible?(result.slices||[]):[]
                    onActivate:n=>navigate(n)
                }
                ListView {
                    visible:columns && ["all","map"].includes(view) && win.width>=930
                    Layout.preferredWidth:145;Layout.fillHeight:true;clip:true;model:result.branches||[]
                    delegate:ItemDelegate {
                        width:ListView.view.width;text:modelData.name
                        onClicked:{view="map";tiles=false;navigate(modelData.id)}
                    }
                }
                SpaceChart {
                    id:chart
                    rings:win.testVariant==="ring"
                    Layout.fillHeight:true;Layout.fillWidth:true;Layout.preferredWidth:win.width*0.32
                    visible:view==="map" && tiles && !radial
                    entries:visible?(result.chart||[]):[]
                    scheme:tint.currentIndex
                    focusId:win.focusedEntry.id===undefined?-2:win.focusedEntry.id
                    onEnter:e=>{
                        if(e.id<0) {tiles=false;term.text="";filters={};applySearch("");return}
                        if(e.dir){navigate(e.id);return}
                        focusedEntry=e
                        win.splitView=true
                        if(e.can) win.select(e.id)
                        offset=Math.floor(e.rank/80)*80;send("page")
                    }
                    onContext:e=>win.showMenu(e)
                }
                Item {
                    Layout.fillWidth:true;Layout.fillHeight:true;Layout.preferredWidth:420
                    visible:view!=="map" || !tiles || win.splitView
                GridView {
                    id:grid;anchors.fill:parent;clip:true;visible:gridActive
                    cellWidth:width/Math.max(1,Math.floor(width/(zoomSize+44)));cellHeight:zoomSize+73
                    model:visible?win.rows:[]
                    WheelHandler {target:null;acceptedModifiers:Qt.ControlModifier;onWheel:e=>{
                        zoomSize=Math.max(64,Math.min(256,zoomSize+(e.angleDelta.y>0?12:-12)));cleaner.remember("zoom",zoomSize);e.accepted=true}}
                    ScrollBar.vertical:ScrollBar {}
                    delegate:Rectangle {
                        required property var modelData
                        required property int index
                        width:grid.cellWidth-6;height:grid.cellHeight-6;radius:10
                        color:chosen.includes(modelData.id)?Theme.accentSoft:Theme.surfaceElevated
                        Column {
                            anchors.centerIn:parent;spacing:3;width:parent.width-8
                            FileTile {anchors.horizontalCenter:parent.horizontalCenter;width:zoomSize;height:width;entry:modelData;onActivated:win.inspectEntry(modelData)}
                            Txt {width:parent.width;text:modelData.name;horizontalAlignment:Text.AlignHCenter}
                            Note {width:parent.width;text:modelData.fileSize;horizontalAlignment:Text.AlignHCenter}
                        }
                        MouseArea {
                            anchors.fill:parent;acceptedButtons:Qt.LeftButton|Qt.RightButton
                            onClicked:m=>{if(m.button===Qt.RightButton)win.showMenu(modelData);else {focusedEntry=modelData;win.pick(index,m.modifiers)}}
                            onDoubleClicked:win.inspectEntry(modelData)
                        }
                        CheckBox {visible:modelData.can;checked:chosen.includes(modelData.id);onClicked:win.select(modelData.id)}
                    }
                }
                ListView {
                    anchors.fill:parent; clip:true;visible:!gridActive
                    id:fileRows
                    model:visible?win.rows:[]
                    header:RowLayout {
                        width:fileRows.width; height:24
                        Note { Layout.fillWidth:true;text:"  文件名及路径" }
                        Note { visible:fileRows.width>695;Layout.preferredWidth:122;text:"修改时间" }
                        Note { Layout.preferredWidth:72;text:"大小";horizontalAlignment:Text.AlignRight }
                        Item { Layout.preferredWidth:fileRows.width>455?137:fileRows.width>360?72:8 }
                    }
                    onModelChanged: {
                        positionViewAtBeginning()
                        if(win.splitView && visible) {
                            let i=win.rows.findIndex(e=>e.id===win.focusedEntry.id)
                            if(i>=0)positionViewAtIndex(i,ListView.Contain)
                        }
                    }
                    ScrollBar.vertical:ScrollBar {}
                    delegate:Rectangle {
                        id:cell
                        required property var modelData
                        required property int index
                        property var entry:modelData
                        height:["dev","ai","git"].includes(view)?99:82; width:ListView.view.width
                        TapHandler {acceptedButtons:Qt.RightButton;onTapped:win.showMenu(cell.entry)}
                        color:chosen.includes(entry.id)?Theme.accentSoft:Theme.windowBackground
                        Rectangle { width:parent.width; height:1; color:Theme.divider; anchors.bottom:parent.bottom }
                        RowLayout {
                            anchors.fill:parent; anchors.rightMargin:9
                            CheckBox {
                                visible:!review; enabled:cell.entry.can
                                checked:chosen.includes(cell.entry.id)
                                onClicked:{selectionStart=cell.index;win.select(cell.entry.id)}
                            }
                            Rectangle { width:8;height:8;radius:4;color:["#1ab477","#df9323","#df5561"][cell.entry.risk] }
                            FileTile {
                                entry:cell.entry
                                Layout.preferredWidth:cell.width<430?34:48
                                Layout.preferredHeight:Layout.preferredWidth
                                onActivated:win.inspectEntry(cell.entry)
                            }
                            Item { Layout.fillWidth:true; implicitHeight:labels.implicitHeight
                              ColumnLayout { id:labels; width:parent.width; spacing:3
                                Txt { Layout.fillWidth:true; font.bold:true; text:cell.entry.name }
                                Note { visible:view==="dev" || view==="ai" || view==="git"; Layout.fillWidth:true; text:"所属目录  "+cell.entry.project; elide:Text.ElideMiddle }
                                Note { Layout.fillWidth:true; text:cell.entry.path; elide:Text.ElideMiddle }
                                Note { Layout.fillWidth:true; text:cell.entry.detail }
                              }
                                MouseArea {
                                    anchors.fill:parent
                                    acceptedButtons:Qt.LeftButton
                                    onClicked:m=>{win.focusedEntry=cell.entry;win.pick(cell.index,m.modifiers)}
                                    onDoubleClicked:win.inspectEntry(cell.entry)
                                }
                                HoverHandler { id:infoHover }
                                ToolTip.visible:infoHover.hovered
                                ToolTip.text:cell.entry.path.replace(/</g,"&lt;")+"\n"+cell.entry.detail
                            }
                            Txt { visible:cell.width>695;text:cell.entry.modified;font.pixelSize:12;Layout.preferredWidth:122 }
                            Txt { text:cell.entry.fileSize;Layout.preferredWidth:72;horizontalAlignment:Text.AlignRight }
                            Action {
                                visible:cell.width>455
                                enabled:cell.entry.preview || (view==="map" && cell.entry.dir)
                                opacity:enabled?1:0
                                text:cell.entry.dir?"进入":cell.entry.family==="image"?"查看":"预览"
                                onClicked:win.inspectEntry(cell.entry)
                            }
                            Action { visible:cell.width>360; text:"定位"; enabled: !planuxFinder.pending; onClicked:planuxFinder.reveal(cell.entry.path) }
                        }
                    }
                }
                Note { visible:!win.rows.length && !busy; anchors.centerIn:parent; text:!ready?"请先智能扫描":view==="duplicates" && !result.duplicates?"点击「比对内容」查找重复文件":"没有符合条件的项目" }
            }
            ColumnLayout {
                visible:columns
                Layout.preferredWidth:Math.min(218,win.width*0.23);Layout.fillHeight:true
                FileTile {visible:!!focusedEntry.path;entry:focusedEntry;Layout.preferredWidth:132;Layout.preferredHeight:132;Layout.alignment:Qt.AlignHCenter;onActivated:win.inspectEntry(focusedEntry)}
                Txt {Layout.fillWidth:true;text:focusedEntry.name||"选择文件查看详情";font.bold:true}
                Note {Layout.fillWidth:true;wrapMode:Text.WrapAnywhere;maximumLineCount:5;text:focusedEntry.path||""}
                Note {Layout.fillWidth:true;text:focusedEntry.path?"大小 "+focusedEntry.fileSize+" · 占用 "+focusedEntry.size:""}
                Note {Layout.fillWidth:true;wrapMode:Text.WrapAnywhere;text:focusedEntry.detail||""}
                Item {Layout.fillHeight:true}
            }
            }
            RowLayout {
                Action { visible:offset>0 && (!tiles || view!=="map" || splitView); text:"上一页"; onClicked:{selectionStart=-1;offset-=80;send("page")} }
                Action { visible:offset+80<result.count && (!tiles || view!=="map" || splitView); text:"下一页"; onClicked:{selectionStart=-1;offset+=80;send("page")} }
                Item { Layout.fillWidth:true }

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
                Action { text:"重建索引";onClicked:{rootPath=scope.text;view="home";scan(true)} }
            }
            Txt { text:"额外保护的目录及其全部内容" }
            TextField { id:guard; Layout.fillWidth:true; text:cleaner.protection; placeholderText:"请输入绝对路径" }
            RowLayout {
                Txt { text:"外观" }
                ComboBox { id:style; model:["跟随系统","浅色","深色"]; currentIndex:["system","light","dark"].indexOf(cleaner.appearance) }
                CheckBox { id:autoScan; text:"启用定期扫描"; checked:cleaner.periodic }
            }
            RowLayout {
                Txt {text:"扫描间隔（分钟）"}
                SpinBox {id:minutes;editable:true;from:5;to:10080;value:refreshMinutes}
                Txt {text:"提醒阈值（%）"}
                SpinBox {id:low;from:0;to:25;value:lowPercent}
            }
            RowLayout {
                CheckBox {id:daemon;checked:cleaner.pref("background",false);text:"关闭窗口后继续维护个人目录（不自动删除）"}
                ComboBox { id:resourceLimit;visible:daemon.checked;model:["轻量","均衡","快速"];implicitWidth:86;currentIndex:cleaner.pref("budget",0) }
            }
            CheckBox { id:live; text:"概览页检测到文件变化时自动更新（至少间隔 30 秒）"; checked:automaticRefresh }
            Note { Layout.fillWidth:true; wrapMode:Text.Wrap; text:"应用运行时每分钟检查容量，阈值 0 关闭提醒。定期扫描会避开待确认的选择，不自动删除。跳过其他挂载点及符号链接。" }
            Action { primary:true; text:"应用并扫描"; enabled:scope.text.startsWith("/") && (!guard.text || guard.text.startsWith("/"))
                onClicked:{
                    automaticRefresh=live.checked;cleaner.remember("autoUpdate",automaticRefresh)
                    refreshMinutes=minutes.value;lowPercent=low.value
                    cleaner.remember("minutes",refreshMinutes);cleaner.remember("low",lowPercent)
                    cleaner.maintenance(lowPercent)
                    cleaner.configure(guard.text,autoScan.checked,["system","light","dark"][style.currentIndex])
                    cleaner.remember("budget",resourceLimit.currentIndex)
                    if(!cleaner.background(daemon.checked)){daemon.checked=false;serviceError.open();return}
                    rootPath=scope.text; view="home";scan(true)
                } }
            Item { Layout.fillHeight:true }
        }
    }
    Component {
        id:records
        ColumnLayout {
            spacing:8
            RowLayout {
                ComboBox {id:mode;visible:view==="history";model:["逐项记录","历史概览"];implicitWidth:128}
                Note {Layout.fillWidth:true;wrapMode:Text.Wrap
                    text:view==="growth"?"最近两次扫描对比，最多显示变化最大的 1000 项。未见可能是权限或扫描范围变化。":
                        view==="projects"?"项目可能嵌套，避免累加父子目录。点击分析可查看项目内部。":
                        "恢复按批次执行，原位置已有文件时会跳过。"}
            }
            ListView {
                id:recordsList; Layout.fillWidth:true;Layout.fillHeight:true;clip:true
                model:view==="growth"?result.growth||[]:view==="projects"?result.projects||[]:mode.currentIndex?result.history||[]:result.audit||[]
                ScrollBar.vertical:ScrollBar {}
                delegate:Rectangle {
                    required property var modelData
                    width:recordsList.width;height:Math.max(78,recordRow.implicitHeight+22);color:Theme.surfaceElevated;radius:9
                    property var r:typeof modelData==="string"?({}):modelData
                    RowLayout {
                        id:recordRow;anchors.left:parent.left;anchors.right:parent.right;anchors.margins:12;anchors.verticalCenter:parent.verticalCenter
                        ColumnLayout {
                            Layout.fillWidth:true
                            Txt {Layout.fillWidth:true;font.bold:true;wrapMode:Text.WrapAnywhere
                                text:typeof modelData==="string"?modelData:view==="projects"?r.title+"  ·  "+r.size:view==="growth"?r.label:(r.time||"")+"  "+(r.note||"")}
                            Note {Layout.fillWidth:true;elide:Text.ElideMiddle;visible:!!r.path;text:r.path||""}
                            Note {Layout.fillWidth:true;visible:!!r.info;wrapMode:Text.WrapAnywhere;text:r.info||""}
                        }
                        Action {visible:view==="projects" && ready;text:"分析";onClicked:{view="map";tiles=true;navigate(r.id)}}
                        Action {visible:view==="growth" && !!r.path;text:"定位";onClicked:planuxFinder.reveal(r.path)}
                        Action {visible:view==="history" && !!r.meta && !!r.dest;text:"恢复此批";onClicked:{restoreJob=r.job;undoDialog.open()}}
                    }
                }
                Note {visible:!recordsList.count;anchors.centerIn:parent;text:view==="growth"?"尚无变化记录，请在文件变化后再次扫描":"暂无记录"}
            }
        }
    }
    Dialog {id:serviceError;title:"后台程序无法启动，请检查安装";standardButtons:Dialog.Ok;anchors.centerIn:parent}
    // Popups
    Menu {
        id:batch
        MenuItem { text:"选中全部匹配项";onTriggered:send("bulk") }
        MenuItem { text:"反选匹配项";onTriggered:send("bulk",{ids:chosen,invert:true}) }
        MenuItem { text:"选中本页";onTriggered:chosen=Array.from(new Set(chosen.concat(win.rows.filter(e=>e.can && (view!=="all" || !e.dir)).map(e=>e.id)))) }
        MenuItem { text:"取消选择";onTriggered:chosen=[] }
    }
    Menu {
        id:fileMenu
        MenuItem {
            text:focusedEntry.dir?"在访达中显示":"打开文件"
            enabled:!!focusedEntry.dir || !!focusedEntry.preview
            onTriggered:focusedEntry.dir?planuxFinder.reveal(focusedEntry.path):focusedEntry.family==="image"?win.inspectEntry(focusedEntry):cleaner.openFile(focusedEntry.path)
        }
        MenuItem { text:"定位"; onTriggered:planuxFinder.reveal(focusedEntry.path) }
        MenuItem { text:"复制路径"; onTriggered:cleaner.copyPath(focusedEntry.path) }
        MenuItem { text:"属性"; onTriggered:properties.open() }
        MenuItem { text:"系统预览"; enabled:!!focusedEntry.preview;onTriggered:win.inspectEntry(focusedEntry) }
        MenuItem { text:"内置快速预览"; enabled:!!focusedEntry.preview;onTriggered:win.inspectEntry(focusedEntry,false) }
        MenuItem { text:"移到废纸篓…"; enabled:!review && view!=="trash" && !!focusedEntry.can
            onTriggered:{chosen=[focusedEntry.id];confirmPlan("move")} }
    }
    Dialog {
        id:properties; title:"项目属性";modal:true;anchors.centerIn:parent;width:Math.min(win.width-60,510)
        standardButtons:Dialog.Close
        contentItem:Txt { wrapMode:Text.WrapAnywhere; text:[focusedEntry.path,"占用 "+focusedEntry.size,focusedEntry.detail||focusedEntry.type].join("\n") }
    }
    Dialog {
        id:filterDialog; title:"组合筛选"; modal:true;anchors.centerIn:parent;width:450
        function day(value) { return value?Math.floor(new Date(value+"T00:00:00").getTime()/1000):0 }
        function dateText(seconds) { return seconds?Qt.formatDateTime(new Date(seconds*1000),"yyyy-MM-dd"):"" }
        onOpened:{
            category.currentIndex=Math.max(0,category.model.indexOf(filters.type))
            minSize.text=filters.min?String(filters.min):"";maxSize.text=filters.max?String(filters.max):""
            since.text=dateText(filters.after);until.text=dateText(filters.before)
        }
        contentItem:ColumnLayout {
            RowLayout {
                Txt {text:"类型";Layout.preferredWidth:95}
                ComboBox { id:category;model:["全部","目录","媒体","文档","应用","系统","其他"];Layout.fillWidth:true }
            }
            RowLayout {
                Txt {text:"大小（MiB）";Layout.preferredWidth:95}
                TextField {id:minSize;placeholderText:"最小";Layout.fillWidth:true;validator:DoubleValidator {bottom:0;top:1000000000;notation:DoubleValidator.StandardNotation}}
                TextField {id:maxSize;placeholderText:"最大";Layout.fillWidth:true;validator:DoubleValidator {bottom:0;top:1000000000;notation:DoubleValidator.StandardNotation}}
            }
            RowLayout {
                Txt {text:"修改时间";Layout.preferredWidth:95}
                TextField {id:since;placeholderText:"起始 YYYY-MM-DD";Layout.fillWidth:true}
                TextField {id:until;placeholderText:"截止前（不含）";Layout.fillWidth:true}
            }
            RowLayout {
                visible:view==="large"
                Txt {text:"大文件阈值（MiB）"}
                SpinBox {id:limit;editable:true;from:1;to:10000000;value:threshold}
            }
            RowLayout {
                Action {text:"重置";onClicked:{filters={};threshold=100;cleaner.remember("large",threshold);applySearch(search);filterDialog.close()}}
                Item {Layout.fillWidth:true}
                Action {text:"取消";onClicked:filterDialog.close()}
                Action {
                    text:"应用筛选";primary:true
                    enabled:(!minSize.text || minSize.acceptableInput) && (!maxSize.text || maxSize.acceptableInput)
                        && (!Number(maxSize.text) || Number(maxSize.text)>=Number(minSize.text))
                        && (!since.text || filterDialog.dateText(filterDialog.day(since.text))===since.text)
                        && (!until.text || filterDialog.dateText(filterDialog.day(until.text))===until.text)
                        && (!since.text || !until.text || since.text<until.text)
                    onClicked:{
                        filters={type:category.currentIndex?category.currentText:"",min:Number(minSize.text),max:Number(maxSize.text),
                            after:filterDialog.day(since.text),before:filterDialog.day(until.text)}
                        if(view==="large"){threshold=limit.value;cleaner.remember("large",threshold)}
                        applySearch(search);filterDialog.close()
                    }
                }
            }
        }
    }
    Dialog {
        id:dockerDialog;title:"本机 Docker";modal:true;anchors.centerIn:parent;width:win.width*0.8;height:win.height*0.74
        standardButtons:Dialog.Close
        contentItem:ColumnLayout {
            Txt {Layout.fillWidth:true;text:dockerData.dockerNote;wrapMode:Text.Wrap}
            ListView {
                clip:true;Layout.fillWidth:true;Layout.fillHeight:true;model:dockerData.docker
                delegate:RowLayout {
                    width:ListView.view.width
                    Txt { Layout.fillWidth:true;text:modelData.label;elide:Text.ElideMiddle }
                    Action {text:"检查…";onClicked:{dockerConfirm.record=modelData;dockerConfirm.open()}}
                }
            }
        }
    }
    Dialog {
        id:dockerConfirm;property var record:({});title:"确认永久清理";modal:true;anchors.centerIn:parent;width:460
        standardButtons:Dialog.Ok|Dialog.Cancel
        contentItem:Txt {wrapMode:Text.WrapAnywhere;text:(dockerConfirm.record.label||"")+"\n"+
            (dockerConfirm.record.kind==="container"?"将删除已退出容器及其可写层，未保存的改动会丢失。":
             dockerConfirm.record.kind==="image"?"将删除悬空镜像，之后可能需要重新构建。":"将清理本地 Docker 默认构建器符合条件的缓存，可能增加后续构建时间。")}
        onAccepted:{dockerDialog.close();send("docker",{kind:record.kind,token:record.id})}
    }
    Component {
        id:healthPage
        ScrollView {
            id:healthScroll;clip:true;contentWidth:availableWidth
            ColumnLayout {
                width:healthScroll.availableWidth;spacing:12
                DiskActivity {
                    Layout.fillWidth:true
                    samples:win.rates
                    status:win.speed
                }
                Rectangle {
                    Layout.fillWidth:true; implicitHeight:spaceRow.implicitHeight+24
                    radius:10; color:Theme.surfaceElevated
                    RowLayout {
                        id:spaceRow; x:14; y:12; width:parent.width-28; spacing:12
                        ColumnLayout {
                            Layout.fillWidth:true
                            Txt { text:"系统日志与缓存"; font.bold:true }
                            Note {
                                Layout.fillWidth:true; wrapMode:Text.Wrap
                                text:cleaner.authorizing ? "等待授权或正在统计…" :
                                    (cleaner.systemSpace || "授权后只读统计 /var/log 和 /var/cache，不删除文件。")
                            }
                        }
                        Action {
                            text:"授权统计…"; enabled:!cleaner.authorizing
                            onClicked:cleaner.measureSystemSpace()
                        }
                    }
                }
                Repeater {
                    model:[["磁盘与文件系统",((result.health||{}).device||"")+"\n"+((result.health||{}).fs||"")],
                        ["容量预测",(result.health||{}).forecast||"请先扫描"],["健康状态",(result.health||{}).smart||"暂不可用"],
                        ["近 7 天 · 可用空间与增长最快的目录",(result.health||{})["7"]||"请先扫描"],
                        ["近 30 天 · 可用空间与增长最快的目录",(result.health||{})["30"]||"请先扫描"]]
                    Rectangle {
                        Layout.fillWidth:true;implicitHeight:healthText.implicitHeight+26;radius:10;color:Theme.surfaceElevated
                        Column {
                            id:healthText;x:14;y:13;width:parent.width-28;spacing:7
                            Txt {text:modelData[0];font.bold:true;color:Theme.accent}
                            Txt {width:parent.width;text:modelData[1];wrapMode:Text.WrapAnywhere}
                        }
                    }
                }
                Note { Layout.fillWidth:true;wrapMode:Text.Wrap;text:"读写速率为整台块设备的采样值。虚拟磁盘无法代表宿主机的物理温度和寿命。趋势以时段内最早的可用记录为基准。" }
            }
        }
    }
    Dialog {
        id:preview
        title:previewImage.source.toString()?previewBody.text:"文件预览 · 前 16 KiB"
        anchors.centerIn:parent; width:win.width*0.7; height:win.height*0.65
        modal:true; standardButtons:Dialog.Close
        contentItem:Item {
            Image {id:previewImage;anchors.fill:parent;fillMode:Image.PreserveAspectFit;asynchronous:true}
            ScrollView {anchors.fill:parent;visible:!previewImage.source.toString();TextArea { id:previewBody; readOnly:true; textFormat:TextEdit.PlainText; wrapMode:TextEdit.WrapAnywhere } }
        }
    }
}
