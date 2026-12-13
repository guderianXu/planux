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
let pictures = [], viewing = [], position = 0;
const sent = new Map();
function release(items) {
  if (viewing.some(item => items.includes(item))) closePhoto();
  for (const entry of items) URL.revokeObjectURL(entry.url);
}
const viewer = $("#viewer"), canvas = $("#canvas"), fullImage = $("#canvas img");
let zoom = 0, previewRequest = 0;
function layoutPhoto() {
  if (viewer.hidden || fullImage.hidden || !fullImage.naturalWidth) return;
  const scale = zoom || Math.min(1, (canvas.clientWidth-24)/fullImage.naturalWidth,
                                     (canvas.clientHeight-24)/fullImage.naturalHeight);
  fullImage.style.width = Math.max(1,Math.round(fullImage.naturalWidth*scale))+"px";
  fullImage.style.height = Math.max(1,Math.round(fullImage.naturalHeight*scale))+"px";
  $("#zoom").textContent = Math.round(scale*100)+"%";
  $("#fit").setAttribute("aria-pressed",String(!zoom));
  canvas.scrollTo((canvas.scrollWidth-canvas.clientWidth)/2,(canvas.scrollHeight-canvas.clientHeight)/2);
}
new ResizeObserver(layoutPhoto).observe(canvas);
function previewLayout() {
  const overlay = !viewer.hidden && (mobile.matches || viewer.classList.contains("expanded"));
  $("main").inert = $("aside").inert = overlay;
  if (overlay) viewer.focus({preventScroll:true});
}
mobile.addEventListener("change",()=>{
  if (mobile.matches) $("#app").classList.add("fold");
  previewLayout();
});
async function showPhoto(items, i) {
  if (!items.length) return;
  const request = ++previewRequest;
  viewing = items.slice();
  position = (i + items.length) % items.length;
  const item = viewing[position];
  zoom = 0;
  $("#prev").hidden = $("#next").hidden = items.length === 1;
  $("#photoTitle").textContent = item.title || item.file?.name || "图片 "+(position+1)+" / "+items.length;
  $("#savePhoto").hidden = fullImage.hidden = true;
  $("#canvas span").textContent = "正在加载图片…";
  fullImage.removeAttribute("src");
  viewer.hidden = false;
  $("#app").classList.add("preview");
  previewLayout();
  viewer.focus({preventScroll:true});
  const url = item.url || await loadPhoto(item.id);
  if (request !== previewRequest) return;
  const fail = () => { $("#canvas span").textContent = "图片不可用"; };
  if (!url) { fail(); return; }
  fullImage.onerror = fail;
  fullImage.onload = () => {
    if (request !== previewRequest) return;
    $("#canvas span").textContent = "";
    $("#savePhoto").href = url;
    $("#savePhoto").download = item.file?.name || "codex-"+(item.id || "image").slice(0,10)
                                  + (url.startsWith("data:image/jpeg") ? ".jpg" : ".png");
    $("#savePhoto").hidden = fullImage.hidden = false;
    layoutPhoto();
  };
  fullImage.src = url;
}
function closePhoto() {
  ++previewRequest;
  viewing = [];
  viewer.hidden = true;
  viewer.classList.remove("expanded");
  $("#app").classList.remove("preview");
  $("#maximize").title = $("#maximize").ariaLabel = "展开预览";
  fullImage.removeAttribute("src");
  $("#savePhoto").removeAttribute("href");
  previewLayout();
}
$("#dismiss").onclick = closePhoto;
$("#maximize").onclick = () => {
  const expanded = viewer.classList.toggle("expanded");
  $("#maximize").title = $("#maximize").ariaLabel = expanded ? "返回分栏" : "展开预览";
  previewLayout();
};
$("#prev").onclick = () => showPhoto(viewing,position-1);
$("#next").onclick = () => showPhoto(viewing,position+1);
viewer.onkeydown = e => {
  if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
    e.preventDefault();
    showPhoto(viewing,position+(e.key === "ArrowLeft" ? -1 : 1));
  }
};
document.addEventListener("keydown", e => {
  if (e.key === "Escape" && !viewer.hidden && !utility.open && !$("#renameDialog").open && !e.isComposing) closePhoto();
});
function zoomTo(value) {
  zoom = value ? Math.max(.02,Math.min(16,value)) : 0;
  layoutPhoto();
}
const photoScale = () => fullImage.width/(fullImage.naturalWidth || 1);
$("#zoomOut").onclick = () => zoomTo(photoScale()/1.25);
$("#zoomIn").onclick = () => zoomTo(photoScale()*1.25);
$("#zoom").onclick = () => zoomTo(1);
$("#fit").onclick = () => zoomTo(0);
fullImage.onclick = () => zoomTo(zoom ? 0 : Math.max(1,photoScale()*2));
const splitter = $("#splitter");
splitter.onpointerdown = e => splitter.setPointerCapture(e.pointerId);
splitter.onpointermove = e => {
  if (splitter.hasPointerCapture(e.pointerId)) viewer.style.width = (innerWidth-e.clientX)+"px";
};
splitter.ondblclick = () => viewer.style.width = "";
function loadPhoto(id) {
  if (!sent.has(id)) {
    const thread = state.thread;
    const pendingPhoto = api({action:"image",thread,id}).then(r => r?.url).catch(()=>null);
    sent.set(id,pendingPhoto);
    pendingPhoto.then(url => { if (!url && sent.get(id) === pendingPhoto) sent.delete(id); });
  }
  return sent.get(id);
}
function generatedPhoto(message, follow) {
  const figure = el("figure","","generated");
  const preview = el("button",""), img = el("img",""), caption = el("figcaption","");
  preview.disabled = true;
  img.alt = message.body;
  preview.append(img);
  caption.append(el("span",message.body));
  figure.append(preview,caption);
  loadPhoto(message.images[0]).then(url => {
    if (!figure.isConnected) return;
    if (!url) { preview.replaceWith(el("span","图片不可用")); return; }
    img.onload = () => { if (follow && figure.isConnected) $("#feed").scrollTop = $("#feed").scrollHeight; };
    img.src = url;
    preview.disabled = false;
    preview.onclick = () => showPhoto([{url,title:message.body,id:message.images[0]}],0);
    const save = el("a","保存图片");
    save.href = url;
    save.download = "codex-" + message.images[0].slice(0,10) + (url.startsWith("data:image/jpeg") ? ".jpg" : ".png");
    caption.append(save);
  });
  return figure;
}
function strip(node, items, editable) {
  node.replaceChildren();
  items.forEach((item,i) => {
    const wrap = el("div",""), b = el("button",""), img = el("img","");
    img.alt = "预览图片 "+(i+1);
    b.onclick = () => showPhoto(items.filter(x=>x.url), items.slice(0,i).filter(x=>x.url).length);
    b.append(img); wrap.append(b); node.append(wrap);
    if (editable) {
      img.src = item.url;
      const remove = el("button","×","remove");
      remove.ariaLabel = "移除图片 "+(i+1);
      remove.onclick = () => {
        if (pending) return;
        release(pictures.splice(i,1)); paint();
      };
      wrap.append(remove);
    } else {
      b.disabled = true;
      loadPhoto(item.id).then(url => {
        if (!url) { img.alt = "图片不可用"; return; }
        item.url = img.src = url; b.disabled = false;
      });
    }
  });
}
function paint() { strip($("#attachments"),pictures,true); }
function addPhotos(files) {
  if (!files.length || pending || !state) return;
  const error = $("#notice");
  if (pictures.length+files.length > 8) return error.textContent = "每条消息最多添加 8 张图片";
  if (files.some(f=>!["image/png","image/jpeg","image/webp"].includes(f.type)))
    return error.textContent = "请选择 PNG、JPEG 或 WebP 图片";
  if ([...files,...pictures.map(p=>p.file)].reduce((n,f)=>n+f.size,0) > 16*1024*1024)
    return error.textContent = "图片总大小不能超过 16 MiB";
  error.textContent = "";
  for (const file of files) pictures.push({file,url:URL.createObjectURL(file)});
  paint();
  $("#attachments").scrollLeft = $("#attachments").scrollWidth;
}
function encodePhoto({file}) {
  return new Promise((resolve,reject)=>{
    const reader = new FileReader();
    reader.onload = () => resolve(reader.result);
    reader.onerror = () => reject(Error("无法读取图片，请重新选择"));
    reader.readAsDataURL(file);
  });
}
$("#pick").onclick = () => $("#files").click();
$("#camera").onclick = () => $("#capture").click();
$("#capture").onchange = $("#files").onchange = e => {
  addPhotos([...e.target.files]); e.target.value = "";
};
$("textarea").onpaste = e => {
  const files = [...e.clipboardData.files].filter(f=>f.type.startsWith("image/"));
  if (files.length) { e.preventDefault(); addPhotos(files); }
};
$("main").ondragover = e => {
  if (!e.dataTransfer.types.includes("Files")) return;
  e.preventDefault(); $("#box").classList.add("drag");
};
$("main").ondragleave = e => {
  if (!$("main").contains(e.relatedTarget)) $("#box").classList.remove("drag");
};
$("main").ondrop = e => {
  e.preventDefault(); $("#box").classList.remove("drag");
  addPhotos([...e.dataTransfer.files]);
};
function logout() {
  collapsed.clear();
  $("#sidebarMenu").hidden = true;
  $("#renameDialog").close();
  menuTarget = null;
  showArchived = false;
  closePhoto(); sent.clear();
  for (const draft of drafts.values()) release(draft.pictures);
  release(pictures); pictures = []; paint();
  drafts.clear();
  ++generation;
  token = version = "";
  utility.close(); hideSuggestions(); accessMode = "ask";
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
    signal:AbortSignal.timeout(body.images?.length ? 90000 : 15000)});
  if (r.status === 401) { logout(); $("#issue").textContent = "访问码无效或服务已重启"; return null; }
  if (r.status === 204) return null;
  if (!r.ok) throw Error(r.status === 413 ? "消息过长" : "连接中断，请检查网页服务");
  return r.json();
}
const collapsed = new Set();
let grouped = true, showArchived = false, menuTarget;
const sidebarMenu = $("#sidebarMenu"), renameDialog = $("#renameDialog");
function manage(op,name) {
  const {kind,target} = menuTarget;
  change("manage",{kind,target,op,name});
}
function contextActions(button,kind,item) {
  const project = kind === "project";
  const target = project ? item.dir : item.id;
  if (!target) return;
  button.classList.toggle("pinned",!!item.pinned);
  button.setAttribute("aria-haspopup","menu");
  button.oncontextmenu = e => {
    e.preventDefault();
    if (state.busy) return;
    menuTarget = {kind,target,label:project ? item.name : item.title,pinned:item.pinned};
    sidebarMenu.querySelector('[data-op="pin"]').textContent = item.pinned ? "取消置顶" : "置顶";
    const finder = sidebarMenu.querySelector('[data-op="finder"]');
    finder.hidden = !project;
    finder.disabled = state.finderPending;
    sidebarMenu.hidden = false;
    const rect = button.getBoundingClientRect();
    sidebarMenu.style.left = Math.min(e.clientX || rect.left,innerWidth-sidebarMenu.offsetWidth-6)+"px";
    sidebarMenu.style.top = Math.min(e.clientY || rect.bottom,innerHeight-sidebarMenu.offsetHeight-6)+"px";
    sidebarMenu.querySelector("button").focus();
  };
}
document.addEventListener("pointerdown",e=>{
  if (!sidebarMenu.contains(e.target)) sidebarMenu.hidden = true;
});
document.addEventListener("keydown",e=>{ if (e.key === "Escape") sidebarMenu.hidden = true; });
sidebarMenu.onclick = e => {
  const op = e.target.dataset.op;
  if (!op || !menuTarget) return;
  sidebarMenu.hidden = true;
  if (op === "rename") {
    const project = menuTarget.kind === "project";
    renameDialog.querySelector("strong").textContent = project ? "重命名项目" : "重命名对话";
    renameDialog.querySelector("small").hidden = !project;
    const field = renameDialog.querySelector("input");
    field.value = menuTarget.label;
    renameDialog.showModal();
    field.select();
  } else manage(op === "pin" && menuTarget.pinned ? "unpin" : op);
};
$("#cancelRename").onclick = () => renameDialog.close();
$("#renameDialog form").onsubmit = e => {
  e.preventDefault();
  const name = renameDialog.querySelector("input").value.trim();
  if (!name) return;
  renameDialog.close();
  manage("rename",name);
};
function historyList() {
  if (!state) return;
  const nav = $("nav"), query = $("#search").value.trim().toLowerCase();
  const fragment = document.createDocumentFragment();
  const matches = t => t.title.toLowerCase().includes(query) || t.dir.toLowerCase().includes(query);
  function chat(t) {
    const b = el("button",t.title,"chat");
    contextActions(b,"chat",t);
    b.title = t.title+"\n"+t.dir;
    if (t.id === state.thread) { b.classList.add("current"); b.setAttribute("aria-current","true"); }
    if (!grouped) b.append(el("small",t.dir || "未分组"));
    b.disabled = state.busy;
    b.onclick = () => change("resume",{thread:t.id});
    fragment.append(b);
  }
  nav.classList.toggle("grouped",grouped && !showArchived);
  $("#addProject").disabled = state.busy;
  $("#archives").setAttribute("aria-pressed",String(showArchived));
  $("#grouped").setAttribute("aria-pressed",String(!showArchived && grouped));
  $("#recent").setAttribute("aria-pressed",String(!showArchived && !grouped));
  if (showArchived) {
    function archived(kind,target,title,dir) {
      if (!(title+" "+dir).toLowerCase().includes(query)) return;
      const row = el("div","","archivedRow");
      const label = el("span",title);
      label.title = dir;
      label.append(el("small",(kind==="project" ? "项目" : "对话")+" · "+dir));
      const restore = el("button","恢复");
      restore.disabled = state.busy;
      restore.onclick = () => change("manage",{kind,target,op:"restore"});
      row.append(label,restore);
      fragment.append(row);
    }
    for (const g of state.archivedProjects) archived("project",g.dir,g.name,g.dir);
    for (const t of state.archivedChats) archived("chat",t.id,t.title,t.dir);
  } else if (grouped && state.groups) {
    const byId = new Map(state.history.map(t=>[t.id,t]));
    for (const g of state.groups) {
      const byName = g.name.toLowerCase().includes(query);
      const chats = g.ids.map(id=>byId.get(id)).filter(t=>byName || matches(t));
      if (query && !byName && !chats.length && !g.dir.toLowerCase().includes(query)) continue;
      const open = !!query || !collapsed.has(g.dir);
      const row = el("div","","projectRow");
      const folder = el("button","","folder");
      contextActions(folder,"project",g);
      folder.title = (g.dir || "无工作目录")+" · "+g.ids.length+" 个对话";
      folder.classList.toggle("active",g.dir === state.project);
      folder.append(el("span",chats.length && !query ? (open ? "⌄" : "›") : "","arrow"),
                    el("span",g.name,"projectName"),el("small",String(chats.length)));
      const create = () => {
        collapsed.delete(g.dir);
        change("new",{project:g.dir});
      };
      if (chats.length && !query) {
        folder.setAttribute("aria-expanded",String(open));
        folder.onclick = () => {
          if (open) collapsed.add(g.dir); else collapsed.delete(g.dir);
          historyList();
        };
      } else if (!chats.length) {
        folder.disabled = state.busy;
        folder.onclick = create;
      }
      row.append(folder);
      if (g.dir) {
        const add = el("button","","newInProject");
        add.title = add.ariaLabel = "在 "+g.dir+" 中新建对话";
        add.disabled = state.busy;
        add.onclick = create;
        row.append(add);
      }
      fragment.append(row);
      if (open) chats.forEach(chat);
    }
  } else state.history.filter(matches).forEach(chat);
  if (!fragment.childElementCount) fragment.append(el("small",query ? "没有匹配的结果" :
    showArchived ? (state.loadingArchive ? "正在加载…" : "暂无归档") : "还没有对话","noChats"));
  nav.replaceChildren(fragment);
}
function setHistoryView(byProject) {
  showArchived = false;
  grouped = byProject;
  historyList();
  $("nav").scrollTop = 0;
}
$("#grouped").onclick = () => setHistoryView(true);
$("#recent").onclick = () => setHistoryView(false);
$("#archives").onclick = () => {
  showArchived = !showArchived;
  historyList();
  $("nav").scrollTop = 0;
  if (showArchived) change("archiveList");
};
function setFast(active) {
  $("#fast").setAttribute("aria-pressed", String(active));
  $("#fast").title = active ? "关闭 Fast 模式" : "开启 Fast 模式，可能增加用量";
}
function renderOptions(preserve) {
  const choice = state.choices.find(c => JSON.stringify([c.id,c.model]) === $("#model").value);
  const current = choice && choice.id === state.provider && choice.model === state.model;
  const effort = $("#effort"), fast = $("#fast");
  const level = preserve ? effort.value : current ? state.effort : choice?.defaultEffort;
  const levels = choice?.efforts || [];
  effort.replaceChildren(...levels.map(e => new Option("思考 · "+e.label,e.id)));
  if (levels.length) {
    if (!choice.defaultEffort) effort.prepend(new Option("思考 · 默认",""));
    effort.value = levels.some(e=>e.id===level) ? level : choice.defaultEffort || "";
  }
  effort.hidden = !levels.length;
  fast.hidden = !choice?.fastTier;
  effort.disabled = fast.disabled = state.busy;
  setFast(!fast.hidden && (preserve ? fast.getAttribute("aria-pressed")==="true" : !!current && !!state.fast));
}
$("#model").onchange = () => renderOptions(false);
$("#fast").onclick = () => setFast($("#fast").getAttribute("aria-pressed") !== "true");
function updateElapsed() {
  if (!state?.runningSince || !state.busy || pending) return;
  const seconds = Math.max(0, Math.floor((Date.now()-state.runningSince)/1000));
  const hours = seconds >= 3600 ? Math.floor(seconds/3600)+"小时" : "";
  const minutes = seconds >= 60 ? Math.floor(seconds/60)%60+"分" : "";
  $("#hint").textContent = (state.approval ? "等待你确认" : "正在处理…") + " · " + hours + minutes + seconds%60+"秒";
}
setInterval(updateElapsed,1000);
function activityGroup(message, opened) {
  const group = el("details","","activity");
  group.dataset.key = "activity:"+message.id;
  group.open = opened.has(group.dataset.key);
  group.dataset.status = message.status;
  group.append(el("summary",message.body));
  const steps = el("div","","steps");
  group.append(steps);
  message.steps.forEach((step,index) => {
    const line = el("details","","operation");
    line.dataset.key = JSON.stringify([message.id,step.id,index]);
    line.open = opened.has(line.dataset.key);
    line.dataset.status = step.status;
    const status = ({inProgress:"运行中",failed:"失败",declined:"已拒绝",interrupted:"已停止"})[step.status];
    const header = el("summary","");
    const icon = document.createElementNS("http://www.w3.org/2000/svg","svg");
    icon.setAttribute("viewBox","0 0 24 24");
    icon.setAttribute("aria-hidden","true");
    const path = document.createElementNS(icon.namespaceURI,"path");
    path.setAttribute("d",step.kind === "file" ? "M4 16L16 4L20 8L8 20H4Z M13 7L17 11"
       : step.kind === "tool" ? "M3 4H21V17H3Z M12 17V21 M7 21H17" : "M2 4H22V20H2Z M6 9L9 12L6 15 M12 15H17");
    icon.append(path);
    header.append(icon,el("span",step.title),el("small",status || step.note || "已完成"));
    line.append(header,el("pre",step.detail+(step.output ? "\n\n"+step.output : "")));
    steps.append(line);
  });
  return group;
}
const systemTheme = window.matchMedia("(prefers-color-scheme: dark)");
let appliedStyle;
function applyAppearance(settings) {
  if (!settings) return;
  const scheme = settings[systemTheme.matches ? "dark" : "light"];
  const signature = JSON.stringify([scheme,settings.family,settings.chatSize,settings.codeSize]);
  if (signature === appliedStyle) return;
  const style = document.documentElement.style;
  style.colorScheme = scheme.dark ? "dark" : "light";
  for (const [name,value] of Object.entries(scheme))
    if (name !== "dark") style.setProperty("--"+name,value);
  style.fontFamily = settings.family ? CSS.escape(settings.family)+",system-ui,sans-serif" : "";
  style.setProperty("--chatSize",settings.chatSize+"px");
  style.setProperty("--codeSize",settings.codeSize+"px");
  appliedStyle = signature;
}
systemTheme.addEventListener("change",()=>applyAppearance(state?.appearance));
function render(s) {
  applyAppearance(s.appearance);
  const previous = state, different = !state || state.thread !== s.thread;
  if (previous && draftId(previous) !== draftId(s)) {
    drafts.set(draftId(previous), {text:$("textarea").value,pictures});
    const draft = drafts.get(draftId(s));
    drafts.delete(draftId(s));
    $("textarea").value = draft?.text || "";
    pictures = draft?.pictures || []; paint();
    closePhoto(); sent.clear();
  }
  if (!previous || previous.project !== s.project || (different && !startingThread)) accessMode = "ask";
  if (s.thread || !s.busy) startingThread = false;
  state = s;
  paintUtility();
  if (!completions.hidden) suggest();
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
  const opened = new Set(different ? [] : [...list.querySelectorAll("details[open]")].map(d=>d.dataset.key));
  const offsets = new Map([...list.querySelectorAll(".operation[open] pre")].map(pre =>
    [pre.parentElement.dataset.key,pre.scrollHeight-pre.clientHeight-pre.scrollTop < 8 ? Infinity : pre.scrollTop]));
  list.replaceChildren();
  s.messages.forEach((m,i) => {
    if (m.duration) {
      const timing = el(m.timeDetails ? "details" : "small","","timing");
      if (m.timeDetails) {
        timing.dataset.key = "time"+i;
        timing.open = !different && opened.has(timing.dataset.key);
        timing.append(el("summary",m.duration),el("span",m.timeDetails));
      } else timing.textContent = m.duration;
      list.append(timing);
    }
    if (m.kind === "activity") {
      list.append(activityGroup(m,opened));
    } else if (m.kind === "imageLink") {
      const link = el("button",m.body,"imageLink");
      link.onclick = () => showPhoto([{id:m.images[0],title:m.body}],0);
      list.append(link);
    } else if (m.kind === "generated") {
      list.append(generatedPhoto(m,follow));
    } else if (["agent","user"].includes(m.kind)) {
      const message = el("div",m.body,m.kind);
      if (m.images?.length) {
        const row = el("div","","photos");
        message.prepend(row);
        strip(row,m.images.map(id=>({id})),false);
      }
      list.append(message);
    }
    else list.append(el("small",m.body));
    if (m.completed) list.append(el("time",m.completed,"completed"));
  });
  for (const pre of list.querySelectorAll(".operation[open] pre")) {
    const offset = offsets.get(pre.parentElement.dataset.key);
    pre.scrollTop = offset === Infinity ? pre.scrollHeight : offset || 0;
  }
  if (follow) feed.scrollTop = feed.scrollHeight;
  const select = $("#model"), chosen = select.value;
  select.replaceChildren();
  for (const c of s.choices) {
    if (s.thread && s.provider !== c.id) continue;
    const id = JSON.stringify([c.id,c.model]);
    select.add(new Option(c.name+" · "+c.model,id,false,s.model === c.model && s.provider === c.id));
  }
  if (!different && [...select.options].some(o=>o.value===chosen)) select.value = chosen;
  renderOptions(!different && select.value === chosen);
  $("#project").replaceChildren(...s.projects.map(p => new Option(p,p,false,p===s.project)));
  $("#project").add(new Option("其他主机目录…",""));
  $("#project").title = s.project;
  $("#project").disabled = select.disabled = $("#new").disabled = $("#fresh").disabled = s.busy;
  $("#hint").textContent = s.busy ? "正在处理…" : s.thread ? "跨服务切换请新建对话" :
    s.needsLogin ? "官方模型需先在本机登录，也可选择已添加的模型服务" :
      "Enter 发送 · Shift+Enter 换行";
  updateElapsed();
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
  const uploading = action === "send" && pictures.length;
  if (uploading) {
    $("#box").inert = true;
    $("#hint").textContent = "正在发送图片…";
  }
  clearTimeout(timer); ++generation;
  try {
    const current = state;
    if (uploading) params.images = await Promise.all(pictures.map(encodePhoto));
    if (current !== state) return;
    const r = await api({action,revision:state.revision,...params});
    if (current !== state) return;
    if (r?.error) $("#notice").textContent = r.error;
    if (r?.ok) {
      if (action === "new" || action === "resume") { accessMode = "ask"; startingThread = false; paintAccess(); }
      if (action === "send") { startingThread = !state.thread; hideSuggestions(); $("textarea").value = ""; release(pictures); pictures = []; paint(); }
      if (mobile.matches && action !== "manage" && action !== "archiveList") $("#app").classList.add("fold");
      version = "";
    }
  } catch (e) { $("#notice").textContent = e.message; }
  finally {
    pending = false;
    if (uploading) {
      $("#box").inert = false;
      $("#hint").textContent = "";
      if (!mobile.matches && token) $("textarea").focus();
    }
    if (token) poll();
  }
}
$("#login").onsubmit = e => {
  e.preventDefault(); token = $("#key").value.trim(); $("#key").value = ""; $("#issue").textContent = "";
  $("#app").classList.toggle("fold",mobile.matches); poll();
};
$("#logout").onclick = logout;
$("#close").onclick = $("#toggle").onclick = () => {
  if (!viewer.hidden && innerWidth < 1160) { closePhoto(); $("#app").classList.remove("fold"); }
  else $("#app").classList.toggle("fold");
};
$("#search").oninput = () => { historyList(); $("nav").scrollTop = 0; };
for (const button of document.querySelectorAll("#suggestions button")) {
  button.onclick = () => {
    const input = $("textarea");
    if (!input.value) input.value = button.dataset.prompt;
    input.focus();
  };
}
$("#new").onclick = $("#fresh").onclick = ()=>change("new",{project:state.project});
function chooseProject(dir) {
  const p = dir || prompt("输入 Planux 上的绝对目录路径",state.project);
  $("#project").value = state.project;
  if (p) { collapsed.delete(p); change("new",{project:p}); }
}
$("#project").onchange = e => chooseProject(e.target.value);
$("#addProject").onclick = () => chooseProject("");
$("#accept").onclick = ()=>change("answer",{accept:true,text:$("#answer").value});
$("#decline").onclick = ()=>change("answer",{accept:false});
$("#send").onclick = ()=>{
  if (state.busy) return change("stop");
  const text = $("textarea").value.trim();
  if ((!text && !pictures.length) || !$("#model").value) return;
  const [provider,model] = JSON.parse($("#model").value);
  change("send",{provider,model,text,access:accessMode,confirmFull:accessMode === "full",effort:$("#effort").value,fast:$("#fast").getAttribute("aria-pressed")==="true"});
};
const composer = $("textarea");
const utility = $("#utility"), utilityBody = $("#utilityBody");
let utilityPage = "", accessMode = "ask", shownDetails = "", startingThread = false;
function paintAccess() {
  const mode = state.accessModes.find(m=>m.id === accessMode);
  $("#access span").textContent = mode.title;
  $("#access").title = mode.title+" · "+mode.detail;
  $("#access").setAttribute("aria-label","访问权限，"+mode.title);
  $("#access").classList.toggle("unrestricted",accessMode === "full");
  $("#access").disabled = state.busy;
}
function paintUtility() {
  const quota = state.quota;
  $("#quota").title = quota.summary;
  $("#quota").setAttribute("aria-label","使用额度，"+quota.summary);
  $("#quota span").style.setProperty("--left",(quota.remaining ?? 0)+"%");
  $("#quota").classList.toggle("unknown",quota.remaining == null);
  paintAccess();
  if (!utility.open) return;
  const key = JSON.stringify([utilityPage,quota,state.servers,state.serverNote,accessMode,state.busy]);
  if (key === shownDetails) return;
  shownDetails = key;
  utilityBody.replaceChildren();
  $("#utility strong").textContent = {usage:"Codex 使用额度",mcp:"MCP 服务器",permissions:"访问权限"}[utilityPage];
  if (utilityPage === "permissions") {
    utilityBody.append(el("small","从下一条消息生效，仅用于当前对话。"));
    for (const mode of state.accessModes) {
      const button = el("button","","accessOption");
      button.disabled = state.busy;
      button.classList.toggle("unrestricted",mode.id === "full");
      button.setAttribute("aria-pressed",String(accessMode === mode.id));
      button.append(el("b",mode.title),el("small",mode.detail));
      button.onclick = () => {
        if (mode.id === "full" && accessMode !== "full" &&
            !confirm("允许完全访问？Codex 可联网、修改或删除 Planux 主机上当前用户可访问的文件，无需逐次批准。仅在可信项目中使用。")) return;
        accessMode = mode.id;
        paintAccess();
        utility.close();
      };
      utilityBody.append(button);
    }
  } else if (utilityPage === "usage") {
    for (const w of quota.windows) {
      const bar = el("progress","");
      bar.max = 100; bar.value = w.remaining;
      const reset = w.reset ? new Date(w.reset*1000).toLocaleString("zh-CN",{month:"long",day:"numeric",hour:"2-digit",minute:"2-digit"})+" 重置" : "重置时间未知";
      utilityBody.append(el("b",w.label+" · 剩余 "+w.remaining+"%"),bar,el("small",reset));
    }
    if (!quota.windows.length) utilityBody.append(el("small",quota.summary));
    if (quota.failed && quota.windows.length) utilityBody.append(el("small","刷新失败，显示上次查询结果"));
    if (quota.available) {
      const refresh = el("button",quota.loading ? "更新中…" : "刷新额度");
      refresh.disabled = quota.loading;
      refresh.onclick = () => change("usage");
      utilityBody.append(refresh);
    }
  } else {
    if (state.serverNote) utilityBody.append(el("small",state.serverNote));
    for (const server of state.servers)
      utilityBody.append(el("p",server.name+" · "+server.status+" · "+server.count+" 个工具"));
  }
}
function showUtility(page) {
  utilityPage = page;
  shownDetails = "";
  if (!utility.open) utility.showModal();
  paintUtility();
  if (page === "mcp") change("servers");
  if (page === "usage" && Date.now()-state.quota.updatedAt > 60000) change("usage");
}
$("#utility header button").onclick = () => utility.close();
$("#quota").onclick = () => showUtility("usage");
$("#access").onclick = () => showUtility("permissions");

const completions = $("#completions");
let matches = [], activeSuggestion = 0, trigger = "", dismissed = "";
function hideSuggestions() {
  completions.hidden = true;
  composer.removeAttribute("aria-activedescendant");
}
function highlightSuggestion(index) {
  activeSuggestion = (index + matches.length)%matches.length;
  for (const [i,child] of [...completions.children].entries())
    child.setAttribute("aria-selected",String(i === activeSuggestion));
  const active = completions.children[activeSuggestion];
  if (active) {
    composer.setAttribute("aria-activedescendant",active.id);
    active.scrollIntoView({block:"nearest"});
  }
}
function positionSuggestions() {
  if (completions.hidden) return;
  const rect = $("#box").getBoundingClientRect();
  const above = rect.top - 14, below = innerHeight-rect.bottom-14;
  const down = above < 155 && below > above;
  Object.assign(completions.style,{left:rect.left+"px",width:rect.width+"px",
    top:down ? rect.bottom+5+"px" : "auto",bottom:down ? "auto" : innerHeight-rect.top+5+"px",
    maxHeight:Math.max(48,Math.min(350,down ? below : above))+"px"});
}
function suggest() {
  if (!state || state.busy || document.activeElement !== composer || composer.selectionStart !== composer.selectionEnd)
    return hideSuggestions();
  const before = composer.value.slice(0,composer.selectionStart);
  const token = before.match(/(?:^|\s)(\$[^\s$]*)$/)?.[1] ||
    (composer.value === before && /^\/[^\s/]*$/.test(before) ? before : "");
  if (trigger !== token) { activeSuggestion = 0; trigger = token; dismissed = ""; }
  if (!token || dismissed === token) return hideSuggestions();
  const skills = token.startsWith("$"), term = token.slice(1).toLowerCase();
  const source = skills ? state.skills : state.commands;
  const hit = m => (m.name+" "+m.title).toLowerCase().includes(term);
  matches = source.filter(hit).concat(source.filter(m=>!hit(m) && m.detail.toLowerCase().includes(term)));
  if (!matches.length && term) return hideSuggestions();
  completions.replaceChildren();
  matches.forEach((m,i)=>{
    const row = el("button","");
    row.setAttribute("role","option");
    row.id = "choice-"+i;
    row.title = m.detail;
    row.append(el("span",skills ? "◇" : "/","promptSymbol"),el("b",m.title),el("span",m.detail),el("small",m.source || "/"+m.name));
    row.onmousedown = e=>e.preventDefault();
    row.onpointermove = ()=>highlightSuggestion(i);
    row.onclick = ()=>chooseSuggestion(i);
    completions.append(row);
  });
  if (!matches.length) completions.append(el("small","当前项目没有可用技能"));
  completions.hidden = false;
  positionSuggestions();
  if (matches.length) highlightSuggestion(activeSuggestion);
}
function chooseSuggestion(index) {
  const item = matches[index];
  if (!item) return;
  const insertion = trigger.startsWith("$") ? "$"+item.name+" " : item.name === "skills" ? "$" : item.prompt || "";
  const end = composer.selectionStart;
  composer.setRangeText(insertion,end-trigger.length,end,"end");
  hideSuggestions();
  composer.focus();
  composer.dispatchEvent(new Event("input",{bubbles:true}));
  if (insertion) return;
  switch (item.name) {
    case "usage": case "permissions": case "mcp": showUtility(item.name); break;
    case "new": change("new",{project:state.project}); break;
    case "model": $("#model").focus(); $("#model").showPicker?.(); break;
    case "archive": change("manage",{op:"archive",kind:"chat",target:state.thread}); break;
    case "compact": change("compact"); break;
  }
}
composer.addEventListener("input",e=>{ if (!e.isComposing) suggest(); });
composer.addEventListener("click",suggest);
composer.addEventListener("keyup",e=>{
  if (!e.isComposing && ["ArrowLeft","ArrowRight","End","Home"].includes(e.key)) suggest();
});
composer.addEventListener("blur",()=>setTimeout(()=>{ if (document.activeElement !== composer && !completions.contains(document.activeElement)) hideSuggestions(); },120));
window.addEventListener("resize",positionSuggestions);
function chooseOnEnter() {
  if (completions.hidden || !matches.length) return false;
  chooseSuggestion(activeSuggestion);
  return true;
}
let allowLineBreak = false;
composer.onkeydown = e=>{
  if (e.isComposing || e.keyCode === 229) return;
  if (!completions.hidden && !e.shiftKey) {
    if (e.key === "Escape") {
      e.preventDefault(); e.stopPropagation(); dismissed = trigger; hideSuggestions(); return;
    }
    if (matches.length && (e.key === "ArrowUp" || e.key === "ArrowDown")) {
      e.preventDefault(); highlightSuggestion(activeSuggestion+(e.key === "ArrowUp" ? -1 : 1)); return;
    }
    if (matches.length && (e.key === "Tab" || e.key === "Enter")) {
      e.preventDefault(); if (!e.repeat) chooseOnEnter(); return;
    }
  }
  if (e.key !== "Enter") return;
  allowLineBreak = e.shiftKey || e.isComposing || e.keyCode === 229;
  if (allowLineBreak) return;
  e.preventDefault();
  if (!e.repeat && !state.busy) $("#send").click();
};
composer.onkeyup = composer.onblur = ()=>{ allowLineBreak = false; };
// Soft keyboards may only send a beforeinput event, without a keydown.
composer.onbeforeinput = e=>{
  if (allowLineBreak || e.isComposing || !e.cancelable ||
      !["insertLineBreak","insertParagraph"].includes(e.inputType)) return;
  e.preventDefault();
  if (!state.busy && !chooseOnEnter()) $("#send").click();
};
