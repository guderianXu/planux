const elements = new Map();
const ids = new WeakMap();
const prefix=crypto.randomUUID ? crypto.randomUUID() : String(crypto.getRandomValues(new Uint32Array(4)));
let serial=0;
function visible(el) {
  return el.isConnected && el.getClientRects().length && !el.closest('[hidden],[inert],[aria-hidden=true]') &&
    getComputedStyle(el).visibility==="visible";
}
function sensitive(el) {
  return el.matches('input[type=password],input[type=file],input[type=hidden],[autocomplete^="cc-"],[autocomplete*="password"],[autocomplete="one-time-code"]');
}
function describe(el) {
  if (!ids.has(el)) ids.set(el,prefix+"-"+(++serial));
  const id=ids.get(el);
  elements.set(id,el);
  const label=(el.getAttribute("aria-labelledby")||"").split(" ").map(k=>document.getElementById(k)?.innerText||"").join(" ").trim();
  const name=label || el.getAttribute("aria-label") || el.labels?.[0]?.innerText || el.innerText || (el.matches("input[type=submit],input[type=button]") ? el.value : "") || el.alt || el.placeholder || el.title || "";
  const role=el.getAttribute("role") || ({A:"link",BUTTON:"button",TEXTAREA:"textbox",SELECT:"combobox"})[el.tagName] || el.type || el.localName;
  return {id,role,name:name.trim().slice(0,120),disabled:!!el.disabled};
}
function highlight(el) {
  el.scrollIntoView({block:"center",behavior:"instant"});
  el.animate([{outline:"3px solid #308aff"},{outline:"3px solid transparent"}],900);
}
browser.runtime.onMessage.addListener(async r=>{
  if (r.op==="browser_read") {
    const text=(document.querySelector("main,article,[role=main]")||document.body)?.innerText||"";
    return {title:document.title.slice(0,180),total:text.length,text:text.slice(r.offset,r.offset+12000)};
  }
  if (r.op==="browser_snapshot" || r.op==="browser_find") {
    elements.clear();
    const items=[],query=(r.query||"").toLowerCase();
    for (const el of document.querySelectorAll("a[href],button,input,select,textarea,[role],[contenteditable=true],summary")) {
      if (!visible(el) || sensitive(el)) continue;
      const row=describe(el);
      if (!query || row.name.toLowerCase().includes(query)) items.push(row);
      if (items.length===100) break;
    }
    return {title:document.title.slice(0,160),state:document.readyState,elements:items};
  }
  if (r.op==="browser_scroll") {
    window.scrollBy({top:r.dy,behavior:"instant"});
    return {y:window.scrollY};
  }
  const el=elements.get(r.element);
  if (!el || !visible(el) || sensitive(el) || el.disabled) throw Error("元素已失效，请重新读取页面");
  highlight(el);
  if (r.op==="browser_click") {
    if (el.href && !/^https?:/i.test(el.href)) throw Error("非网页链接需手动操作");
    const label=describe(el).name;
    if (/发送|提交订单|转账|付款|支付|购买|删除|移除|清空|授权|订阅|发布|确认订单|\b(send|purchase|pay|delete|remove|buy|authorize|publish|checkout|subscribe)\b/i.test(label)) {
      return {manual:true};
    }
    el.click();
  } else if (r.op==="browser_fill") {
    if (!el.matches("textarea,input") || el.readOnly) throw Error("仅支持普通输入框");
    el.focus();
    const proto=el.localName==="textarea" ? HTMLTextAreaElement.prototype : HTMLInputElement.prototype;
    Object.getOwnPropertyDescriptor(proto,"value").set.call(el,r.text);
    el.dispatchEvent(new Event("input",{bubbles:true}));
    el.dispatchEvent(new Event("change",{bubbles:true}));
  } else throw Error("未知操作");
  return {sent:true};
});
