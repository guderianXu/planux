// Run with Node.js, without the editor or a model.
const {readFileSync}=require("node:fs");
const path=require("node:path");
const assert=require("node:assert/strict");
const vm=require("node:vm");
let command, input, warning=false;
const folder="/tmp/中文 项目";
const vscode={
  commands:{registerTextEditorCommand(id,fn){assert.equal(id,"plaagent.analyzeSelection");command=fn;}},
  workspace:{getWorkspaceFolder(){return {uri:{scheme:"file",fsPath:folder}}},asRelativePath(){return "src/main.js";}},
  window:{showWarningMessage(){warning=true;}}
};
const child={
  spawn(file,args){
    assert.equal(file,"/usr/bin/plaagent");
    assert.equal(args.join("|"),"--selection|"+folder);
    return {once(){},unref(){},stdin:{on(){},end(data){input=data;}}};
  }
};
const api={exports:{},Buffer,require:name=>name==="vscode"?vscode:child};
vm.runInNewContext(readFileSync(path.join(__dirname,"../package/planux-placode/plaagent/extension.js"),"utf8"),api);
api.exports.activate({subscriptions:[]});
const range={start:{line:3,character:1},end:{line:4,character:2}};
const editor={document:{uri:{},isDirty:true,languageId:"js",getText(r){assert.equal(r,range);return "const a='~~~';";}},
              selections:[{isEmpty:true},range]};
command(editor);
assert.match(input,/src\/main.js · 4:2–5:3 · 未保存/);
assert.match(input,/~~~~js\nconst a='~~~';\n~~~~/);
input=null;
editor.document.getText=()=>"字".repeat(90000);
command(editor);
assert.ok(!input && warning);
console.log("Placode selection, fenced code and size limit passed");
