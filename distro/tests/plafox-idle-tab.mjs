// Run the shipping TabUnloader with isolated browser and media state.
import assert from "node:assert/strict";

const completed = [];
globalThis.ChromeUtils = {
  defineESModuleGetters(lazy) {
    lazy.PrivateBrowsingUtils = { isBrowserPrivate: browser => browser.private };
    lazy.webrtcUI = { browserHasStreams: browser => browser.sharing };
  },
  generateQI() {},
};
globalThis.Services = {
  prefs: { getIntPref: () => 600000, getBoolPref: () => true },
  console: { logStringMessage() {} },
};
globalThis.Ci = {};
globalThis.Cr = { NS_ERROR_FAILURE: 1, NS_ERROR_ABORT: 2, NS_OK: 0, NS_ERROR_NOT_AVAILABLE: 3 };
globalThis.Cc = {
  "@mozilla.org/xpcom/memory-watcher;1": {
    getService: () => ({ onUnloadAttemptCompleted: status => completed.push(status) }),
  },
};
const { TabUnloader: unloader } = await import(
  "../../3rdparty/plafox/browser/components/tabbrowser/TabUnloader.sys.mjs"
);
const calls = [];
const win = {
  document: { hasFocus: () => !win.inactive },
  gBrowser: {
    tabs: [],
    async prepareDiscardBrowser() {},
    discardBrowser(tab, force) {
      assert.equal(force, undefined);
      calls.push(tab);
      return !tab.veto;
    },
  },
};
function makeTab(age) {
  return {
    ownerDocument: win.document,
    lastAccessed: Date.now() - age,
    isConnected: true,
    hasAttribute(key) { return !!this[key]; },
    linkedBrowser: {
      isConnected: true,
      isRemoteBrowser: true,
      currentURI: { schemeIs: scheme => scheme == "https" },
      browsingContext: { currentWindowGlobal: { hasActivePeerConnections: () => false } },
    },
    updateLastUnloadedByTabUnloader() { this.unloaded = true; },
  };
}

const eligible = makeTab(610000);
const older = makeTab(720000);
const protectedTabs = [
  makeTab(1000),
  ...["selected", "multiselected", "pinned", "splitview", "closing", "pending",
      "busy", "undiscardable", "pictureinpicture", "soundPlaying"]
    .map(key => Object.assign(makeTab(900000), { [key]: true })),
  Object.assign(makeTab(900000), { ownerDocument: {} }),
  Object.assign(makeTab(900000), { isConnected: false }),
];
for (const props of [
  { sharing: true }, { private: true }, { isConnected: false }, { isRemoteBrowser: false },
  { currentURI: { schemeIs: () => false } },
  { browsingContext: { currentWindowGlobal: { hasActivePeerConnections: () => true } } },
]) {
  const tab = makeTab(900000);
  Object.assign(tab.linkedBrowser, props);
  protectedTabs.push(tab);
}
win.gBrowser.tabs = protectedTabs;
assert.equal(unloader.getIdleTabForWindow(win), null);
win.gBrowser.tabs = [eligible, ...protectedTabs, older];
assert.equal(unloader.getIdleTabForWindow(win), older);
assert.equal(await unloader.unloadIdleTabForWindow(win, eligible), false);

for (const change of [
  tab => { tab.selected = true; },
  tab => { tab.linkedBrowser.sharing = true; },
  tab => { tab.lastAccessed++; },
  tab => { tab.linkedBrowser.browsingContext.currentWindowGlobal = {}; },
  () => { win.inactive = true; },
  () => { win.closed = true; },
]) {
  const tab = makeTab(800000);
  win.gBrowser.tabs = [tab];
  win.gBrowser.prepareDiscardBrowser = async () => change(tab);
  assert.equal(await unloader.unloadIdleTabForWindow(win, tab), false);
  win.inactive = win.closed = false;
}
assert.equal(calls.length, 0);
win.gBrowser.tabs = [eligible];
win.gBrowser.prepareDiscardBrowser = async () => { throw new Error("flush failed"); };
await assert.rejects(unloader.unloadIdleTabForWindow(win, eligible), /flush failed/);
assert.equal(unloader.getIdleTabForWindow(win), eligible);
let finish;
win.gBrowser.prepareDiscardBrowser = () => new Promise(resolve => { finish = resolve; });
const first = unloader.unloadIdleTabForWindow(win, eligible);
assert.equal(await unloader.unloadIdleTabForWindow(win, eligible), false);
await unloader.unloadTabAsync();
assert.deepEqual(completed, [Cr.NS_ERROR_ABORT]);
finish();
assert.equal(await first, true);
assert.deepEqual(calls, [eligible]);
assert.ok(eligible.unloaded);

older.veto = true;
win.gBrowser.tabs = [older];
win.gBrowser.prepareDiscardBrowser = async () => {};
assert.equal(await unloader.unloadIdleTabForWindow(win, older), false);
assert.ok(!older.unloaded);
unloader.unloadLeastRecentlyUsedTab = async () => { throw new Error("automatic failure"); };
await assert.rejects(unloader.unloadTabAsync(), /automatic failure/);
unloader.unloadLeastRecentlyUsedTab = async () => true;
await unloader.unloadTabAsync();
assert.deepEqual(completed, [Cr.NS_ERROR_ABORT, Cr.NS_ERROR_FAILURE, Cr.NS_OK]);
console.log("Plafox tab protection, races and memory watcher recovery passed");
