import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Dialogs as Dialogs
import "."

ColumnLayout {
    id: pane
    spacing: 10
    readonly property var report: cleaner.workspaceData
    readonly property bool review: !!report.review
    readonly property bool busy: cleaner.job !== ""
    property var paths: JSON.parse(cleaner.pref("wsPaths","[]"))
    property var exclusions: JSON.parse(cleaner.pref("wsExclude","[]"))
    property var enabledPaths: JSON.parse(cleaner.pref("wsEnabled","[]"))
    property var selected: []
    property bool globalScan: cleaner.pref("wsGlobal",false)
    property bool excluding: false
    property bool editing: !(report.summary||[]).length
    property string notice: ""
    property string search: ""
    property string filter: ""
    readonly property var groups: ["全部类别","可重建缓存","临时与备份","实验记录","训练资产","工具数据","开发产物"]

    Connections {
        target:cleaner
        function onChanged(){
            if(!busy && (report.summary||[]).length)editing=false
        }
    }
    function save(){
        cleaner.remember("wsPaths",JSON.stringify(paths))
        cleaner.remember("wsExclude",JSON.stringify(exclusions))
        cleaner.remember("wsEnabled",JSON.stringify(enabledPaths))
        cleaner.remember("wsGlobal",globalScan)
        notice=""
        selected=[]
        cleaner.submit("wsReset",{})
    }
    function choose(exclude){
        excluding=exclude
        picker.open()
    }
    function addFolder(path){
        if(!path){notice="请选择本地文件夹，不能添加根目录";return}
        if(excluding){
            if(exclusions.includes(path)){notice="这个目录已被排除";return}
            exclusions=exclusions.concat([path])
        }else{
            if(paths.includes(path)){notice="已添加此工作区";return}
            paths=paths.concat([path])
            enabledPaths=enabledPaths.concat([path])
        }
        save()
    }
    function scan(roots,global){
        notice="";selected=[];editing=false;search="";filter="";term.text="";categories.currentIndex=0
        cleaner.submit("wsScan",{paths:roots,excluded:exclusions,global:global})
    }
    function query(op,offset){
        cleaner.submit(op,{ids:selected,term:search,group:filter,offset:offset||0})
    }
    Dialogs.FolderDialog {
        id:picker
        title:excluding?"排除文件夹及其全部内容":"添加开发工作区"
        onAccepted:pane.addFolder(cleaner.workspacePath(selectedFolder))
    }
    component Caption: Label {
        textFormat:Text.PlainText
        color:Theme.textStrong
        font.pixelSize:13
        elide:Text.ElideMiddle
    }
    component Hint: Caption {color:Theme.mutedText;font.pixelSize:12}
    component Tool: Button {
        property bool primary:false
        implicitHeight:32
        leftPadding:12;rightPadding:12
        opacity:enabled?1:0.48
        contentItem:Caption {text:parent.text;color:parent.primary?"white":Theme.textStrong;horizontalAlignment:Text.AlignHCenter;verticalAlignment:Text.AlignVCenter}
        background:Rectangle {radius:8;color:parent.primary?"#3467db":parent.hovered?Theme.surfaceHover:Theme.surface;border.color:parent.primary?"transparent":Theme.border}
    }
    RowLayout {
        enabled:!busy
        visible:!review
        Caption {Layout.fillWidth:true;font.bold:true;text:editing?"扫描范围":"扫描结果"}
        Tool {visible:editing;text:"＋ 工作区";onClicked:choose(false)}
        Tool {visible:editing;text:"排除目录";onClicked:choose(true)}
        Tool {visible:!editing || !!(report.summary||[]).length;text:editing?"返回结果":"管理范围";onClicked:{editing=!editing;selected=[]}}
        Tool {visible:editing;primary:true;enabled:enabledPaths.length>0||globalScan;text:"扫描所选";onClicked:scan(enabledPaths,globalScan)}
    }
    Caption {
        Layout.fillWidth:true;visible:!!text
        text:notice || report.status || ""
        wrapMode:Text.WrapAnywhere;maximumLineCount:4;color:Theme.accent
    }
    ColumnLayout {
        visible:editing && !review
        enabled:!busy
        Layout.fillHeight:true
        Hint {Layout.fillWidth:true;wrapMode:Text.Wrap;text:"每个工作区独立建立索引。批量扫描时合并嵌套目录，排除项对所有工作区生效。"}
        ListView {
            id:folders;Layout.fillWidth:true;Layout.fillHeight:true;clip:true;spacing:6
            model:paths.concat(exclusions)
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                required property string modelData
                required property int index
                readonly property bool excluded:index>=pane.paths.length
                width:folders.width;height:58;color:Theme.surfaceElevated;radius:10
                RowLayout {
                    anchors.fill:parent;anchors.margins:10
                    CheckBox {visible:!excluded;checked:pane.enabledPaths.includes(modelData)
                        onClicked:{enabledPaths=checked?enabledPaths.concat([modelData]):enabledPaths.filter(x=>x!==modelData);pane.save()}}
                    Caption {visible:excluded;text:"排除";color:"#d99036"}
                    Caption {Layout.fillWidth:true;text:modelData}
                    Tool {visible:!excluded;text:"单独扫描";onClicked:pane.scan([modelData],false)}
                    Tool {text:excluded?"取消排除":"移除";onClicked:{
                        if(excluded)exclusions=exclusions.filter(x=>x!==modelData)
                        else {paths=paths.filter(x=>x!==modelData);enabledPaths=enabledPaths.filter(x=>x!==modelData)}
                        pane.save()
                    }}
                }
            }
            Column {
                visible:!folders.count;anchors.centerIn:parent;spacing:12
                Caption {text:"添加代码仓库或包含多个项目的父目录";font.pixelSize:15;font.bold:true}
                Hint {anchors.horizontalCenter:parent.horizontalCenter;text:"在 WSL 下，E 盘的 code 目录通常是 /mnt/e/code"}
                Tool {anchors.horizontalCenter:parent.horizontalCenter;primary:true;text:"选择文件夹…";onClicked:pane.choose(false)}
            }
        }
        Rectangle {
            Layout.fillWidth:true;implicitHeight:78;radius:12;color:Theme.surfaceElevated
            RowLayout {
                anchors.fill:parent;anchors.margins:12
                CheckBox {checked:globalScan;onClicked:{globalScan=checked;pane.save()}}
                ColumnLayout {
                    Layout.fillWidth:true
                    Caption {text:"全局开发缓存";font.bold:true}
                    Hint {Layout.fillWidth:true;text:"npm、pip、Cargo、GPU 编译缓存、模型仓库等已知目录"}
                }
                Tool {text:"单独扫描";onClicked:pane.scan([],true)}
            }
        }
        Hint {Layout.fillWidth:true;wrapMode:Text.Wrap;text:"移除工作区仅更改列表。个人目录以外的文件仅分析，可在访达中定位。"}
    }
    ColumnLayout {
        visible:!editing||review
        enabled:!busy
        Layout.fillHeight:true
        ListView {
            id:summary
            visible:!review&&count
            Layout.fillWidth:true;Layout.preferredHeight:Math.min(count*52,104);clip:true
            model:report.summary||[]
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                required property var modelData
                width:summary.width;height:50;radius:8;color:Theme.accentSoft
                ColumnLayout {
                    anchors.fill:parent;anchors.margins:7;spacing:1
                    Caption {Layout.fillWidth:true;text:modelData.path+"   ·   "+modelData.size;font.bold:true}
                    Hint {Layout.fillWidth:true;text:modelData.projects+" 个项目 "+(modelData.types||"")+"   ·   "+modelData.count+" 项线索   ·   可复核 "+modelData.eligible+"   ·   跳过 "+modelData.skipped+" 项"}
                }
            }
        }
        RowLayout {
            visible:!review
            ComboBox {id:categories;model:pane.groups;implicitWidth:123;onActivated:i=>{filter=i?groups[i]:"";selected=[];query("wsPage")}}
            TextField {id:term;Layout.fillWidth:true;placeholderText:"搜索项目、路径或文件类型";onAccepted:{search=text;selected=[];query("wsPage")}}
            Tool {text:"搜索";onClicked:{search=term.text;selected=[];query("wsPage")}}
        }
        Caption {Layout.fillWidth:true;wrapMode:Text.Wrap;text:review?"请核对所有选中项。确认后移到废纸篓，空间不会立即释放。":"以下为识别出的占用，含需保留的资产。默认均未选中。"}
        ListView {
            id:findings
            Layout.fillWidth:true;Layout.fillHeight:true;clip:true;spacing:5
            model:report.rows||[]
            onModelChanged:positionViewAtBeginning()
            ScrollBar.vertical:ScrollBar {}
            delegate:Rectangle {
                id:row
                required property var modelData
                width:findings.width;height:Math.max(102,detail.implicitHeight+18)
                radius:10;color:selected.includes(modelData.id)?Theme.accentSoft:Theme.surfaceElevated
                RowLayout {
                    anchors.fill:parent;anchors.margins:9;spacing:9
                    CheckBox {
                        visible:!review;enabled:row.modelData.can;checked:selected.includes(row.modelData.id)
                        onClicked:selected=checked?selected.concat([row.modelData.id]):selected.filter(x=>x!==row.modelData.id)
                    }
                    ColumnLayout {
                        id:detail;Layout.fillWidth:true;spacing:3
                        RowLayout {
                            Caption {Layout.fillWidth:true;font.bold:true;text:row.modelData.name}
                            Hint {text:row.modelData.group;color:row.modelData.can?"#cf8827":Theme.mutedText}
                        }
                        Hint {Layout.fillWidth:true;text:row.modelData.path}
                        Hint {Layout.fillWidth:true;text:row.modelData.project+"   ·   "+row.modelData.date}
                        Caption {Layout.fillWidth:true;wrapMode:Text.WrapAnywhere;text:row.modelData.impact}
                    }
                    ColumnLayout {
                        Caption {text:row.modelData.size;font.bold:true;Layout.alignment:Qt.AlignRight}
                        Tool {text:"定位";onClicked:planuxFinder.reveal(row.modelData.path)}
                    }
                }
            }
            Hint {anchors.centerIn:parent;visible:!findings.count&&!busy;text:"没有匹配项，可调整筛选或扫描范围"}
        }
        RowLayout {
            Caption {Layout.fillWidth:true;text:(report.count||0)+" 项 · "+(report.size||"0 B")}
            Tool {visible:report.offset>0;text:"上一页";onClicked:query("wsPage",report.offset-80)}
            Tool {visible:report.offset+80<report.count;text:"下一页";onClicked:query("wsPage",report.offset+80)}
            Tool {visible:review;text:"返回";onClicked:query("wsCancel")}
            Tool {visible:!review;enabled:selected.length>0;primary:true;text:"检查所选 "+selected.length+" 项";onClicked:query("wsPlan")}
            Tool {visible:review;primary:true;text:"确认移入废纸篓";onClicked:{query("wsExecute");selected=[];editing=true}}
        }
    }
}
