const port = browser.runtime.connectNative("planux.browser");
const tabs = browser.tabs;

function webUrl(raw) {
  const u = new URL(raw);
  if (!["https:", "http:"].includes(u.protocol) || u.username || u.password) {
    throw Error("仅支持不含凭据的 HTTP 或 HTTPS 地址");
  }
  return u.href;
}
function summary(t) {
  return { id:t.id, title:t.title?.slice(0,180), active:t.active, loading:t.status==="loading",
    url:/^https?:/.test(t.url) ? t.url.split(/[?#]/)[0].slice(0,1024) : "" };
}
async function waitLoaded(id) {
  return new Promise((resolve,reject)=>{
    function finish(error,tab) {
      clearTimeout(timer);
      tabs.onUpdated.removeListener(update);
      if (error) reject(error);
      else resolve(summary(tab));
    }
    function update(key,change,t) {
      if (key===id && change.status==="complete") finish(null,t);
    }
    const timer=setTimeout(()=>finish(Error("页面仍在加载")),4200);
    tabs.onUpdated.addListener(update);
    tabs.get(id).then(t=>update(id,t,t),e=>finish(e));
  });
}
async function perform(r) {
  const all=await tabs.query({currentWindow:true});
  const active=all.find(t=>t.active);
  const id=active.id;
  switch(r.op) {
    case "browser_tabs": return {tabs:all.map(summary)};
    case "browser_navigate": return summary(await tabs.update(id,{url:webUrl(r.url)}));
    case "browser_new": return summary(await tabs.create({url:webUrl(r.url)}));
    case "browser_batch": {
      const urls=r.urls.split("\n").filter(Boolean).map(webUrl);
      if (!urls.length || urls.length>6) throw Error("每次允许 1 至 6 个网址");
      return {tabs:(await Promise.all(urls.map(url=>tabs.create({url,active:false})))).map(summary)};
    }
    case "browser_select":
    case "browser_close_tab":
      if (!all.some(t=>t.id===r.tab)) throw Error("标签已关闭");
      if (r.op==="browser_select") return summary(await tabs.update(r.tab,{active:true}));
      if (all.length===1) throw Error("请保留一个标签");
      await tabs.remove(r.tab);
      return {closed:true};
    case "browser_back": await tabs.goBack(id); return {sent:true};
    case "browser_forward": await tabs.goForward(id); return {sent:true};
    case "browser_reload": await tabs.reload(id); return {sent:true};
    case "browser_wait": return waitLoaded(id);
    case "browser_downloads":
      return {downloads:(await browser.downloads.search({limit:30,orderBy:["-startTime"]}))
        .map(d=>({id:d.id,name:d.filename.split("/").pop(),state:d.state,bytes:d.bytesReceived,total:d.totalBytes}))};
    case "browser_download":
      return {download:await browser.downloads.download({url:webUrl(r.url),conflictAction:"uniquify",saveAs:false})};
    case "browser_cancel": await browser.downloads.cancel(r.download); return {cancelled:true};
    case "browser_collect":
      return {pages:await Promise.all(all.filter(t=>/^https?:/.test(t.url)).slice(0,6).map(async t=>{
        try {
          const doc=await tabs.sendMessage(t.id,{op:"browser_read",offset:0});
          return {...summary(t),text:doc.text.slice(0,3000)};
        } catch { return {...summary(t),unavailable:true}; }
      }))};
    default:
      webUrl(active.url);
      return tabs.sendMessage(id,r);
  }
}
port.onMessage.addListener(async r=>{
  try { port.postMessage({seq:r.seq,data:await perform(r)}); }
  catch (e) { port.postMessage({seq:r.seq,error:String(e.message).slice(0,240)}); }
});
