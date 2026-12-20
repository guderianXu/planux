// Run the actual command listener with a minimal browser window.
const assert = require("node:assert/strict");
const fs = require("node:fs");
const vm = require("node:vm");
const read = name => fs.readFileSync(process.argv[2] + "/" + name, "utf8");
const buttons = read("titlebar-items.inc.xhtml");
assert.equal(buttons.match(/command="cmd_plafoxWindow"/g)?.length, 2);
assert.match(read("browser-sets.inc.xhtml"), /<command id="cmd_plafoxWindow"/);

let command;
const actions = [];
const gBrowser = {
  tabContainer: {
    advanceSelectedTab: (by, wrap) => actions.push([by, wrap]),
  },
};
const window = {
  STATE_MAXIMIZED: 1,
  minimize: () => actions.push("minimize"),
  maximize: () => actions.push("maximize"),
  restore: () => actions.push("restore"),
};
const document = {
  addEventListener(type, listener) {
    if (type === "MozBeforeInitialXULLayout") listener();
  },
  getElementById(id) {
    return { addEventListener(type, listener) {
      if (id === "mainCommandSet" && type === "command") command = listener;
    }};
  },
};
vm.runInNewContext(read("browser-sets.js"), {
  window, document, ChromeUtils: { defineESModuleGetters() {} },
  gBrowser,
  BrowserCommands: {
    fullScreen: () => actions.push("fullscreen"),
    duplicateTab: () => actions.push("duplicate"),
  },
});
for (const [id, altKey, maximized, fullScreen, expected] of [
  ["cmd_plafoxWindow", false, false, false, "fullscreen"],
  ["cmd_plafoxWindow", false, true, false, "fullscreen"],
  ["cmd_plafoxWindow", true, false, false, "maximize"],
  ["cmd_plafoxWindow", true, true, false, "restore"],
  ["cmd_plafoxWindow", true, false, true, "fullscreen"],
  ["View:FullScreen", true, false, false, "fullscreen"],
  ["cmd_minimizeWindow", false, false, false, "minimize"],
  ["cmd_maximizeWindow", false, false, false, "maximize"],
  ["cmd_restoreWindow", false, true, false, "restore"],
  ["Browser:PrevTab", false, false, false, [-1, true]],
  ["Browser:NextTab", false, false, false, [1, true]],
  ["Browser:DuplicateTab", false, false, false, "duplicate"],
]) {
  window.windowState = maximized ? window.STATE_MAXIMIZED : 0;
  window.fullScreen = fullScreen;
  command({ target: { id }, altKey });
  assert.deepEqual(actions.splice(0), [expected]);
}

const markup = read("browser-menubar.inc.xhtml");
const menu = markup.match(/<menu id="plafox-window-menu"[\s\S]*?<\/menu>/)[0];
assert.ok(markup.indexOf(menu) < markup.indexOf('<menu id="helpMenu"'));
for (const [, id] of menu.matchAll(/command="([^"]+)"/g)) {
  assert.ok(read("browser-sets.inc.xhtml").includes('<command id="' + id + '"'), id);
}

function browserWindow(count) {
  const elements = new Map();
  function getElementById(id) {
    if (!elements.has(id)) {
      elements.set(id, Object.assign(new EventTarget(), {
        setAttribute(key, value) { this[key] = value; },
        removeAttribute(key) { delete this[key]; },
      }));
    }
    return elements.get(id);
  }
  const win = Object.assign(new EventTarget(), {
    STATE_MAXIMIZED: 1, windowState: 0, fullScreen: false,
  });
  const browser = {
    visibleTabs: Array.from({ length: count }, () => ({})),
    addTrustedTab(spec) {
      const tab = { linkedBrowser: { currentURI: { spec } } };
      this.visibleTabs.push(tab);
      return tab;
    },
  };
  const slept = [];
  browser.selectedTab = browser.visibleTabs[0];
  browser.selectedTab.linkedBrowser = { currentURI: { schemeIs: s => s === "https" } };
  browser.selectedBrowser = browser.selectedTab.linkedBrowser;
  browser.selectedBrowser.browsingContext = { currentWindowGlobal: {} };
  const observers = new Set();
  const obs = {
    addObserver(update, topic) {
      assert.equal(topic, "perm-changed");
      observers.add(update);
    },
    removeObserver(update) { observers.delete(update); },
  };
  const prefs = {
    enabled: false,
    delay: 1800000,
    minimum: 600000,
    setIntPref(key, value) {
      assert.equal(key, "browser.plafox.memorySaver.delayMs");
      this.delay = value;
      for (const update of observers) update();
    },
    getBoolPref() { return this.enabled; },
    setBoolPref(_, value) {
      this.enabled = value;
      for (const update of observers) update();
    },
    prefIsLocked(key) { return this.locked === key; },
    addObserver: (_, update) => observers.add(update),
    removeObserver: (_, update) => observers.delete(update),
  };
  win.windowUtils = { layerManagerType: "Test renderer" };
  const TabUnloader = {
    get memorySaverDelay() { return Math.max(prefs.delay, prefs.minimum); },
    get minimumIdleDelay() { return prefs.minimum; },
    isKeptAwake: tab => !!tab.kept,
    setKeepAwake(tab, value) { tab.kept = value; },
    getSiteKeepAwakeState: tab => tab.private ? null : !!tab.siteKept,
    setSiteKeepAwake(tab, page, value) {
      assert.equal(page, browser.selectedBrowser.browsingContext.currentWindowGlobal);
      tab.siteKept = value;
    },
    getIdleTabsForWindow(target) {
      assert.equal(target, win);
      return browser.candidates || [];
    },
    async unloadIdleTabForWindow(target, tab) {
      slept.push([target, tab]);
    },
    async unloadIdleTabsForWindow(target, tabs) {
      slept.push([target, ...tabs]);
    },
  };
  const pending = [];
  vm.runInNewContext(read("browser-menubar.js"), {
    Services: { prefs, obs },
    window: win, gBrowser: browser, queueMicrotask: fn => pending.push(fn),
    ChromeUtils: { importESModule: () => ({ TabUnloader }) },
    document: {
      getElementById, addEventListener: (type, fn) => fn(), hasFocus: () => !win.inactive,
      l10n: { setAttributes(node, id, args) {
        node.renderer = args?.renderer;
        node.count = args?.count;
        node.l10nId = id;
      } },
    },
  });
  return {
    win, browser, slept, getElementById, prefs, observers,
    popup: type => getElementById("plafox-window-popup").dispatchEvent(new Event(type)),
    change(type) {
      win.dispatchEvent(new Event(type));
      const calls = pending.length;
      for (const fn of pending.splice(0)) fn();
      return calls;
    },
    check(visible, single) {
      for (const id of ["maximize", "restore", "exit-fullscreen"]) {
        assert.equal(getElementById("plafox-" + id).hidden, id !== visible, id);
      }
      for (const id of ["prev-tab", "next-tab"]) {
        assert.equal(getElementById("plafox-" + id).disabled, single, id);
      }
    },
  };
}

const first = browserWindow(1);
const second = browserWindow(2);
first.popup("popupshowing");
first.popup("popupshowing");
second.popup("popupshowing");
first.check("maximize", true);
second.check("maximize", false);
first.browser.visibleTabs.push({});
assert.equal(first.change("TabOpen"), 1);
first.check("maximize", false);
first.browser.visibleTabs.pop();
first.change("TabGroupCollapse");
first.win.windowState = 1;
first.change("sizemodechange");
first.check("restore", true);
first.win.fullScreen = true;
first.change("fullscreen");
first.check("exit-fullscreen", true);
second.check("maximize", false);
first.popup("popuphidden");
assert.equal(first.change("TabClose"), 0);
first.win.fullScreen = false;
first.popup("popupshowing");
first.check("restore", true);

const perf = browserWindow(1);
const popup = perf.getElementById("plafox-performance-popup");
const sleep = perf.getElementById("plafox-sleep-tab");
const batch = perf.getElementById("plafox-sleep-batch");
popup.dispatchEvent(new Event("popupshowing"));
const saver = perf.getElementById("plafox-memory-saver");
const keep = perf.getElementById("plafox-keep-awake");
const keepSite = perf.getElementById("plafox-keep-site-awake");
assert.equal(keepSite.disabled, false);
keepSite.dispatchEvent(new Event("command"));
perf.change("TabAttrModified");
assert.equal(keepSite.checked, "true");
assert.equal(keep.checked, undefined);
perf.browser.selectedBrowser.browsingContext.currentWindowGlobal = {};
keepSite.dispatchEvent(new Event("command"));
assert.equal(perf.browser.selectedTab.siteKept, true, "ignore a command after navigation");
perf.change("TabAttrModified");
assert.equal(keepSite.disabled, true);
popup.dispatchEvent(new Event("popuphidden"));
popup.dispatchEvent(new Event("popupshowing"));
const delayPref = "browser.plafox.memorySaver.delayMs";
const short = perf.getElementById("plafox-saver-10");
const normal = perf.getElementById("plafox-saver-30");
const long = perf.getElementById("plafox-saver-60");
assert.equal(normal.checked, "true");
short.dispatchEvent(new Event("command"));
assert.equal(perf.prefs.delay, 600000);
assert.equal(short.checked, "true");
assert.equal(normal.checked, undefined);
assert.equal(perf.prefs.enabled, false);
perf.prefs.minimum = 1200000;
perf.prefs.setIntPref(delayPref, 1800000);
assert.equal(short.disabled, true);
short.dispatchEvent(new Event("command"));
assert.equal(perf.prefs.delay, 1800000);
perf.prefs.locked = delayPref;
perf.prefs.setIntPref(delayPref, 2100000);
assert.ok(short.disabled && normal.disabled && long.disabled);
assert.ok(!short.checked && !normal.checked && !long.checked);
long.dispatchEvent(new Event("command"));
assert.equal(perf.prefs.delay, 2100000);
perf.prefs.locked = null;
perf.prefs.setIntPref(delayPref, 1800000);
assert.equal(saver.checked, undefined);
saver.dispatchEvent(new Event("command"));
assert.equal(saver.checked, "true");
perf.prefs.setBoolPref("browser.plafox.memorySaver.enabled", false);
assert.equal(saver.checked, undefined);
perf.win.inactive = true;
keepSite.dispatchEvent(new Event("command"));
assert.equal(perf.browser.selectedTab.siteKept, true);
long.dispatchEvent(new Event("command"));
assert.equal(perf.prefs.delay, 1800000);
keep.dispatchEvent(new Event("command"));
saver.dispatchEvent(new Event("command"));
assert.equal(perf.prefs.enabled, false);
assert.equal(keep.checked, undefined);
perf.win.inactive = false;
keep.dispatchEvent(new Event("command"));
assert.equal(keep.checked, "true");
keep.dispatchEvent(new Event("command"));
assert.equal(keep.checked, undefined);
assert.equal(perf.getElementById("plafox-graphics").renderer, "Test renderer");
assert.equal(sleep.disabled, true);
assert.equal(batch.disabled, true);
perf.browser.candidates = [perf.browser.visibleTabs[0]];
assert.equal(perf.change("TabUnpinned"), 1);
assert.equal(sleep.disabled, false);
sleep.dispatchEvent(new Event("command"));
sleep.dispatchEvent(new Event("command"));
assert.deepEqual(perf.slept, [[perf.win, ...perf.browser.candidates]]);
assert.equal(batch.disabled, true);
perf.browser.candidates = [{}, {}, {}];
perf.change("TabUnpinned");
assert.equal(batch.disabled, false);
assert.equal(batch.count, 3);
assert.equal(batch.l10nId, "plafox-sleep-batch-count");
batch.dispatchEvent(new Event("command"));
batch.dispatchEvent(new Event("command"));
sleep.dispatchEvent(new Event("command"));
assert.equal(perf.slept.length, 2);
assert.deepEqual(perf.slept[1], [perf.win, ...perf.browser.candidates]);
perf.browser.candidates = [];
perf.change("TabClose");
assert.equal(batch.disabled, true);
assert.equal(batch.l10nId, "plafox-sleep-batch");
popup.dispatchEvent(new Event("popuphidden"));
long.dispatchEvent(new Event("command"));
keepSite.dispatchEvent(new Event("command"));
assert.equal(perf.browser.selectedTab.siteKept, true);
assert.equal(perf.prefs.delay, 1800000);
assert.equal(perf.observers.size, 0);
assert.equal(perf.change("TabAttrModified"), 0);
for (const [id, url] of [
  ["plafox-processes", "about:processes"],
  ["plafox-graphics", "about:support#graphics"],
  ["plafox-tab-memory", "about:unloads"],
]) {
  const item = perf.getElementById(id);
  item.dispatchEvent(new Event("command"));
  const tab = perf.browser.selectedTab;
  assert.equal(tab.linkedBrowser.currentURI.spec, url);
  perf.browser.selectedTab = null;
  item.dispatchEvent(new Event("command"));
  assert.equal(perf.browser.selectedTab, tab);
}
assert.equal(perf.browser.visibleTabs.length, 4);

const toolbar = new EventTarget();
const attributes = new Set(["autohide"]);
toolbar.setAttribute = name => attributes.add(name);
toolbar.removeAttribute = name => attributes.delete(name);
toolbar.hasAttribute = name => attributes.has(name);
const ui = {
  document: { getElementById: () => toolbar },
  AppConstants: { platform: "linux" },
};
vm.runInNewContext(read("browser-customization.js"), ui);
ui.AutoHideMenubar.init();
ui.AutoHideMenubar.handleEvent({ type: "popupshowing", target: { state: "closed" } });
assert.ok(attributes.has("inactive"), "exported popup must not reveal a second menu");
ui.AutoHideMenubar.handleEvent({ type: "popupshowing", target: { state: "showing" } });
assert.ok(!attributes.has("inactive"), "local popup must still reveal the menu");
attributes.add("inactive");
toolbar.dispatchEvent(new Event("DOMMenuBarActive"));
assert.ok(!attributes.has("inactive"), "Alt must still activate the local menu");
