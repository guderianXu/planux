"use strict";
const vscode = require("vscode");
const {spawn} = require("node:child_process");
exports.activate = context => {
  context.subscriptions.push(vscode.commands.registerTextEditorCommand("plaagent.analyzeSelection", editor => {
    const doc = editor.document;
    const parts = editor.selections.filter(range => !range.isEmpty);
    if (!parts.length) return;
    const folder = vscode.workspace.getWorkspaceFolder(doc.uri);
    const name = folder
      ? vscode.workspace.asRelativePath(doc.uri, true) : doc.uri.path.split("/").pop();
    const blocks = parts.map(range => {
      const source = doc.getText(range);
      const fence = "~".repeat((source.match(/~{3,}/g) || []).reduce((n,s) => Math.max(n,s.length+1),3));
      const pos = p => (p.line+1)+":"+(p.character+1);
      return [name+" · "+pos(range.start)+"–"+pos(range.end)+(doc.isDirty?" · 未保存":""),
        fence+doc.languageId,source,fence].join("\n");
    });
    const text = "请分析以下选中的代码。\n\n"+blocks.join("\n\n");
    if (Buffer.byteLength(text)>262144) {
      vscode.window.showWarningMessage("选区超过 256 KiB，请缩小范围后重试。");
      return;
    }
    const args = ["--selection"];
    if (folder && folder.uri.scheme==="file") args.push(folder.uri.fsPath);
    const child = spawn("/usr/bin/plaagent", args, {stdio:["pipe","ignore","ignore"]});
    let warned=false;
    function fail() {
      if (!warned) vscode.window.showErrorMessage("无法将选区发送给 PlaAgent。");
      warned=true;
    }
    child.once("error",fail);
    child.once("exit",code=>{ if(code!==0) fail(); });
    child.stdin.on("error",fail);
    child.stdin.end(text);
    child.unref();
  }));
};
