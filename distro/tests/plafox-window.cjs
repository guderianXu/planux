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
    if (!elements.has(id)) elements.set(id, new EventTarget());
    return elements.get(id);
  }
  const win = Object.assign(new EventTarget(), {
    STATE_MAXIMIZED: 1, windowState: 0, fullScreen: false,
  });
  const browser = { visibleTabs: Array(count) };
  const pending = [];
  vm.runInNewContext(read("browser-menubar.js"), {
    window: win, gBrowser: browser, queueMicrotask: fn => pending.push(fn),
    document: { getElementById, addEventListener: (type, fn) => fn() },
  });
  return {
    win, browser,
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
