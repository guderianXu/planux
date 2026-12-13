"use strict";
const $ = s => document.querySelector(s);
let token = "", state, version = "", pending = false, timer, generation = 0;
const mobile = matchMedia("(max-width:720px)");
const drafts = new Map();
function draftId(s) { return s.thread || "new:" + s.project; }
function el(tag, text, cls) {
  const node = document.createElement(tag);
  node.textContent = text;
  if (cls) node.className = cls;
  return node;
}
function logout() {
  drafts.clear();
  ++generation;
  token = version = "";
  state = null;
  clearTimeout(timer);
  $("#app").hidden = true;
  $("#login").hidden = false;
  $("textarea").value = $("#answer").value = $("#search").value = "";
  for (const s of ["#title","nav","#messages","#detail","#options","#project","#model","#notice","#hint","#kind"])
    $(s).replaceChildren();
}
async function api(body) {
  const r = await fetch("/session", {method:"POST", redirect:"error", cache:"no-store",
    headers:{"Content-Type":"application/json",Authorization:"Bearer "+token},body:JSON.stringify(body),
    signal:AbortSignal.timeout(15000)});
  if (r.status === 401) { logout(); $("#issue").textContent = "访问码无效或服务已重启"; return null; }
  if (r.status === 204) return null;
  if (!r.ok) throw Error(r.status === 413 ? "消息过长" : "连接中断，请检查网页服务");
  return r.json();
}
function historyList() {
  const nav = $("nav"), query = $("#search").value.toLowerCase();
  nav.replaceChildren();
  for (const t of state.history) {
    if (!(t.title+" "+t.dir).toLowerCase().includes(query)) continue;
    const b = el("button",t.title,t.id === state.thread ? "current" : "");
    b.append(el("small", t.dir)); b.disabled = state.busy;
    b.onclick = () => change("resume",{thread:t.id});
    nav.append(b);
  }
}
function render(s) {
  const previous = state, different = !state || state.thread !== s.thread;
  if (previous && draftId(previous) !== draftId(s)) {
    drafts.set(draftId(previous), $("textarea").value);
    $("textarea").value = drafts.get(draftId(s)) || "";
  }
  state = s;
  $("#app").hidden = false; $("#login").hidden = true;
  $("#app").classList.toggle("empty", !s.thread && !s.busy);
  $("#title").textContent = s.title || s.project;
  $("#status").textContent = s.online ? (s.busy ? "正在处理…" : "已连接") : "未连接";
  $("#notice").textContent = s.error;
  $("#welcome").hidden = !!s.thread || s.busy;
  historyList();
  const feed = $("#feed");
  const follow = different || feed.scrollHeight-feed.scrollTop-feed.clientHeight < 80;
  const list = $("#messages");
  const opened = new Set([...list.children].flatMap((d,i)=>d.open?[i]:[]));
  list.replaceChildren();
  s.messages.forEach((m,i) => {
    if (["agent","user"].includes(m.kind)) list.append(el("div",m.body,m.kind));
    else {
      const d = el("details","");
      d.open = !different && opened.has(i);
      d.append(el("summary",(m.status || m.kind)+" · "+m.body.split("\n")[0]),el("pre",m.body));
      list.append(d);
    }
  });
  if (follow) feed.scrollTop = feed.scrollHeight;
  const select = $("#model"), chosen = select.value;
  select.replaceChildren();
  for (const c of s.choices) {
    if (s.thread && s.provider !== c.id) continue;
    const id = JSON.stringify([c.id,c.model]);
    select.add(new Option(c.name+" · "+c.model,id,false,s.model === c.model && s.provider === c.id));
  }
  if (!different && [...select.options].some(o=>o.value===chosen)) select.value = chosen;
  $("#project").replaceChildren(...s.projects.map(p => new Option(p,p,false,p===s.project)));
  $("#project").add(new Option("其他主机目录…",""));
  $("#project").title = s.project;
  $("#project").disabled = select.disabled = $("#new").disabled = $("#fresh").disabled = s.busy;
  $("#hint").textContent = s.busy ? "正在处理…" : s.thread ? "跨服务切换请新建对话" :
    s.needsLogin ? "官方模型需先在本机登录，也可选择已添加的模型服务" : "使用主机上的工作文件夹 · Enter 发送";
  $("#send").textContent = s.busy ? "■" : "↑";
  $("#send").disabled = !s.online || (s.busy ? !s.canStop : !select.value);
  $("#send").ariaLabel = s.busy ? "停止任务" : "发送消息";
  const a = s.approval;
  $("#approval").hidden = !a;
  if (a && previous?.revision !== s.revision) {
    $("#kind").textContent = a.title;
    $("#detail").textContent = a.detail;
    $("#answer").hidden = !a.question; $("#answer").value = "";
    $("#options").replaceChildren(...a.options.map(o=>{
      const b = el("button",o.label); b.onclick = ()=> $("#answer").value = o.label; return b;
    }));
    $("#accept").textContent = a.question ? "回答" : "仅允许这一次";
    $("#decline").textContent = a.question ? "跳过" : "拒绝";
  }
}
async function poll() {
  const epoch = ++generation;
  clearTimeout(timer);
  try {
    const s = await api({action:"state",version});
    if (epoch !== generation || !token) return;
    if (s) {render(s); version = s.version;}
  } catch {
    $("#issue").textContent = "连接失败，请检查主机地址和网页服务";
    $("#status").textContent = "重连中…"; version = "";
  }
  if (token && epoch === generation) timer = setTimeout(poll,state?.busy ? 750 : 2700);
}
async function change(action,params={}) {
  if (!state || pending) return;
  pending = true;
  clearTimeout(timer); ++generation;
  try {
    const r = await api({action,revision:state.revision,...params});
    if (r?.error) $("#notice").textContent = r.error;
    if (r?.ok) {
      if (action === "send") { $("textarea").value = ""; drafts.delete(draftId(state)); }
      if (mobile.matches) $("#app").classList.add("fold");
      version = "";
    }
  } catch (e) { $("#notice").textContent = e.message; }
  finally { pending = false; if (token) poll(); }
}
$("#login").onsubmit = e => {
  e.preventDefault(); token = $("#key").value.trim(); $("#key").value = ""; $("#issue").textContent = "";
  $("#app").classList.toggle("fold",mobile.matches); poll();
};
$("#logout").onclick = logout;
$("#close").onclick = $("#toggle").onclick = ()=>$("#app").classList.toggle("fold");
$("#search").oninput = historyList;
for (const button of document.querySelectorAll("#suggestions button")) {
  button.onclick = () => {
    const input = $("textarea");
    if (!input.value) input.value = button.dataset.prompt;
    input.focus();
  };
}
$("#new").onclick = $("#fresh").onclick = ()=>change("new",{project:state.project});
$("#project").onchange = e => {
  const p = e.target.value || prompt("输入 Planux 上的绝对目录路径",state.project);
  e.target.value = state.project;
  if (p) change("new",{project:p});
};
$("#accept").onclick = ()=>change("answer",{accept:true,text:$("#answer").value});
$("#decline").onclick = ()=>change("answer",{accept:false});
$("#send").onclick = ()=>{
  if (state.busy) return change("stop");
  const text = $("textarea").value.trim();
  if (!text || !$("#model").value) return;
  const [provider,model] = JSON.parse($("#model").value);
  change("send",{provider,model,text});
};
$("textarea").onkeydown = e=>{
  if (e.key === "Enter" && !e.isComposing && !e.shiftKey && !mobile.matches) {
    e.preventDefault(); if (!state.busy) $("#send").click();
  }
};
