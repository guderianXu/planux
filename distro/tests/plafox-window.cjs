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
const window = {
  STATE_MAXIMIZED: 1,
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
  BrowserCommands: { fullScreen: () => actions.push("fullscreen") },
});
for (const [id, altKey, maximized, fullScreen, expected] of [
  ["cmd_plafoxWindow", false, false, false, "fullscreen"],
  ["cmd_plafoxWindow", false, true, false, "fullscreen"],
  ["cmd_plafoxWindow", true, false, false, "maximize"],
  ["cmd_plafoxWindow", true, true, false, "restore"],
  ["cmd_plafoxWindow", true, false, true, "fullscreen"],
  ["View:FullScreen", true, false, false, "fullscreen"],
]) {
  window.windowState = maximized ? window.STATE_MAXIMIZED : 0;
  window.fullScreen = fullScreen;
  command({ target: { id }, altKey });
  assert.deepEqual(actions.splice(0), [expected]);
}
