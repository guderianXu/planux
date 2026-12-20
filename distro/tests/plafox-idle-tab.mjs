// Run the shipping TabUnloader with isolated browser and media state.
import assert from "node:assert/strict";

const completed = [];
const timers = [];
const state = new WeakMap();
const privacy = { isBrowserPrivate: browser => browser.private };
const sites = new Set();
let permissionReads = 0;
globalThis.ChromeUtils = {
  defineESModuleGetters(lazy) {
    lazy.TabStateCache = state;
    lazy.PrivateBrowsingUtils = privacy;
    lazy.webrtcUI = { browserHasStreams: browser => browser.sharing };
  },
  generateQI() {},
};
globalThis.Services = {
  perms: {
    testExactPermissionFromPrincipal(principal, type) {
      assert.equal(type, "plafox-keep-awake");
      permissionReads++;
      return Number(sites.has(principal.origin));
    },
    addFromPrincipal(principal, type, value) {
      assert.equal(type, "plafox-keep-awake");
      assert.equal(value, 1);
      sites.add(principal.origin);
    },
    removeFromPrincipal(principal, type) {
      assert.equal(type, "plafox-keep-awake");
      sites.delete(principal.origin);
    },
  },
  prefs: { getIntPref: (_, fallback) => fallback ?? 600000, getBoolPref: () => true },
  focus: {},
  env: { get: () => "" },
  console: { logStringMessage() {} },
};
globalThis.Ci = {
  nsITimer: { TYPE_REPEATING_SLACK_LOW_PRIORITY: 4 },
  nsIPermissionManager: { ALLOW_ACTION: 1 },
};
globalThis.Cr = { NS_ERROR_FAILURE: 1, NS_ERROR_ABORT: 2, NS_OK: 0, NS_ERROR_NOT_AVAILABLE: 3 };
globalThis.Cc = {
  "@mozilla.org/timer;1": {
    createInstance() {
      const timer = {
        initWithCallback(callback, period, type) {
          assert.equal(period, 60000);
          assert.equal(type, 4);
          this.delay = period;
          this.fire = callback;
        },
        cancel() { this.cancelled = true; },
      };
      timers.push(timer);
      return timer;
    },
  },
  "@mozilla.org/xpcom/memory-watcher;1": {
    getService: () => ({ onUnloadAttemptCompleted: status => completed.push(status) }),
  },
};
const { TabUnloader: unloader } = await import(
  "../../3rdparty/plafox/browser/components/tabbrowser/TabUnloader.sys.mjs"
);
const calls = [];
const win = Object.assign(new EventTarget(), {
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
});
function makeTab(age) {
  return {
    ownerDocument: win.document,
    lastAccessed: Date.now() - age,
    isConnected: true,
    hasAttribute(key) { return !!this[key]; },
    linkedBrowser: {
      permanentKey: {},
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
const unloadLRU = unloader.unloadLeastRecentlyUsedTab;
unloader.unloadLeastRecentlyUsedTab = async () => { throw new Error("automatic failure"); };
await assert.rejects(unloader.unloadTabAsync(), /automatic failure/);
unloader.unloadLeastRecentlyUsedTab = async () => true;
await unloader.unloadTabAsync();
unloader.unloadLeastRecentlyUsedTab = unloadLRU;
assert.deepEqual(completed, [Cr.NS_ERROR_ABORT, Cr.NS_ERROR_FAILURE, Cr.NS_OK]);

const protectedTab = makeTab(2400000);
const draft = makeTab(2300000);
const idle = makeTab(2100000);
const refused = Object.assign(makeTab(2200000), { veto: true });
const untouched = makeTab(1200000);
state.set(draft.linkedBrowser.permanentKey, { formdata: { id: { text: "draft" } } });
unloader.setKeepAwake(protectedTab, true);
assert.ok(unloader.isKeptAwake(protectedTab));
win.gBrowser.tabs = [protectedTab, draft, untouched];
assert.equal(unloader.getIdleTabForWindow(win), untouched);
assert.equal(unloader.getIdleTabForWindow(win, true), null);
win.gBrowser.tabs.push(idle, refused);
calls.length = 0;
Services.focus.activeWindow = win;
unloader.setMemorySaverEnabled(true);
const [timer] = timers;
win.inactive = true;
timer.fire();
await Promise.resolve();
assert.equal(calls.length, 0);
win.inactive = false;
timer.fire();
await Promise.resolve();
assert.deepEqual(calls, [refused]);
timer.fire();
await Promise.resolve();
assert.deepEqual(calls, [refused, idle]);
win.gBrowser.tabs = [draft, protectedTab];
unloader.setKeepAwake(protectedTab, false);
win.gBrowser.prepareDiscardBrowser = async tab => {
  state.set(tab.linkedBrowser.permanentKey, { formdata: {} });
};
timer.fire();
await Promise.resolve();
assert.equal(unloader.getIdleTabForWindow(win), null);
state.delete(protectedTab.linkedBrowser.permanentKey);
win.gBrowser.prepareDiscardBrowser = () => new Promise(resolve => { finish = resolve; });
timer.fire();
unloader.setMemorySaverEnabled(false);
assert.ok(timer.cancelled);
unloader.setMemorySaverEnabled(true);
finish();
await Promise.resolve();
win.gBrowser.prepareDiscardBrowser = async () => {};
timer.fire();
await Promise.resolve();
assert.equal(calls.length, 2);
timers[1].fire();
await Promise.resolve();
assert.equal(calls[2], protectedTab);
unloader.setMemorySaverEnabled(false);
Services.wm = { getEnumerator: () => [win] };
win.gBrowser.tabs = [protectedTab];
win.gBrowser.prepareDiscardBrowser = async tab => unloader.setKeepAwake(tab, true);
assert.equal(await unloader.unloadLeastRecentlyUsedTab(), false);
const [entry] = await unloader.getSortedTabs();
assert.equal(unloader.isDiscardable(entry), false);
assert.equal(calls.length, 3);
unloader.setKeepAwake(protectedTab, false);
assert.equal(unloader.isDiscardable((await unloader.getSortedTabs())[0]), true);

const many = Array.from({ length: 1000 }, (_, i) => makeTab(2000000 + i * 100));
const mixed = [3, 4, 9, 1, 4, 2, 8, 4, 4].map(age =>
  Object.assign(makeTab(0), { lastAccessed: 10000 - age })
);
mixed[2].pinned = true;
win.gBrowser.tabs = mixed;
const sorted = mixed.filter(tab => !tab.pinned).sort((a, b) => a.lastAccessed - b.lastAccessed);
for (const [index, tab] of unloader.getIdleTabsForWindow(win).entries()) {
  assert.equal(tab, sorted[index], "equal timestamps retain tab strip order");
}
let scans = 0;
win.gBrowser.tabs = {
  *[Symbol.iterator]() {
    scans++;
    yield* many;
  },
};
win.gBrowser.prepareDiscardBrowser = async () => {};
calls.length = 0;
unloader.setMemorySaverEnabled(true);
timers.at(-1).fire();
await Promise.resolve();
assert.equal(scans, 1);
assert.deepEqual(calls, [many.at(-1)]);
unloader.setMemorySaverEnabled(false);
calls.length = 0;
const targets = unloader.getIdleTabsForWindow(win);
assert.deepEqual(targets, many.slice(-5).reverse());
assert.equal(await unloader.unloadIdleTabsForWindow(win, [...targets, many[0]]), 0);
assert.equal(await unloader.unloadIdleTabsForWindow(win, targets), 5);
assert.deepEqual(calls, targets);
assert.equal(scans, 3, "one menu scan and one command scan for the entire batch");
console.log("Plafox 1000-tab scan counts, oldest-first order and batch limit passed");

calls.length = 0;
win.gBrowser.tabs = targets;
targets[0].pinned = true;
assert.equal(await unloader.unloadIdleTabsForWindow(win, targets), 0);
targets[0].pinned = false;
const prepared = [];
win.gBrowser.prepareDiscardBrowser = async tab => {
  prepared.push(tab);
  if (tab === targets[0]) {
    targets[1].linkedBrowser.browsingContext.currentWindowGlobal = {};
    targets[2].soundPlaying = true;
    targets[3].veto = true;
  }
};
assert.equal(await unloader.unloadIdleTabsForWindow(win, targets), 2);
assert.deepEqual(prepared, [targets[0], targets[3], targets[4]]);
assert.deepEqual(calls, prepared);

for (const event of ["TabSelect", "deactivate"]) {
  calls.length = 0;
  win.gBrowser.tabs = [makeTab(910000), makeTab(890000), makeTab(880000)];
  win.gBrowser.prepareDiscardBrowser = async tab => {
    if (tab === win.gBrowser.tabs[1]) win.dispatchEvent(new Event(event));
  };
  assert.equal(await unloader.unloadIdleTabsForWindow(win, win.gBrowser.tabs), 1);
  assert.deepEqual(calls, [win.gBrowser.tabs[0]]);
}
win.gBrowser.prepareDiscardBrowser = () => new Promise(resolve => { finish = resolve; });
const underway = unloader.unloadIdleTabsForWindow(win, win.gBrowser.tabs);
assert.equal(await unloader.unloadIdleTabsForWindow(win, win.gBrowser.tabs), 0);
win.inactive = true;
finish();
assert.equal(await underway, 0);
win.inactive = false;
assert.equal(unloader.getIdleTabsForWindow(win).length, 3);
console.log("Plafox stale batches, navigation, media, veto, cancellation and exclusivity passed");

const realNow = Date.now;
let now = realNow();
Date.now = () => now;
const recent = Array.from({ length: 1000 }, () => makeTab(0));
const pending = Object.assign(makeTab(7200000), { pending: true });
const pinned = Object.assign(makeTab(7200000), { pinned: true });
const active = Object.assign(makeTab(7200000), { selected: true });
win.gBrowser.tabs = {
  *[Symbol.iterator]() {
    scans++;
    yield* [active, pending, pinned];
    yield* recent;
  },
};
win.gBrowser.prepareDiscardBrowser = async () => {};
scans = 0;
calls.length = 0;
unloader.setMemorySaverEnabled(true);
const adaptive = timers.at(-1);
now += adaptive.delay;
adaptive.fire();
assert.equal(adaptive.delay, 29 * 60000);
assert.equal(scans, 1);
assert.equal(calls.length, 0);
now += adaptive.delay;
adaptive.fire();
await Promise.resolve();
assert.equal(adaptive.delay, 60000);
assert.equal(scans, 2);
assert.deepEqual(calls, [recent[0]]);
console.log("Plafox 1000 recent tabs: two scans in 30 simulated minutes, one discard");

// A timer can fire slightly before the wall-clock deadline.
calls.length = 0;
const almostIdle = makeTab(1800000 - 25000);
win.gBrowser.tabs = [almostIdle];
adaptive.fire();
assert.equal(adaptive.delay, 25000);
now += adaptive.delay - 1;
adaptive.fire();
assert.equal(adaptive.delay, 1000);
assert.equal(calls.length, 0);
now += adaptive.delay;
adaptive.fire();
await Promise.resolve();
assert.deepEqual(calls, [almostIdle]);
assert.equal(adaptive.delay, 60000);

win.gBrowser.tabs = [makeTab(300000), makeTab(120000)];
for (const type of ["TabOpen", "TabSelect", "TabUnpinned", "SSTabRestored", "deactivate", "unload"]) {
  adaptive.fire();
  assert.equal(adaptive.delay, 25 * 60000);
  win.dispatchEvent(new Event(type));
  assert.equal(adaptive.delay, 60000, type);
}
win.gBrowser.tabs.push(Object.assign(makeTab(2000000), { soundPlaying: true }));
adaptive.fire();
assert.equal(adaptive.delay, 60000, "media may stop at any time");
win.gBrowser.tabs.pop();
adaptive.fire();
assert.equal(adaptive.delay, 25 * 60000);
unloader.setMemorySaverEnabled(false);
assert.ok(adaptive.cancelled);
assert.equal(unloader._resumeSaver, null);
Date.now = realNow;
function siteTab(origin = "https://example.org") {
  const tab = makeTab(2400000);
  tab.linkedBrowser.contentPrincipal = {
    origin, originNoSuffix: origin, isContentPrincipal: true, originAttributes: {},
  };
  tab.linkedBrowser.currentURI = {
    prePath: origin,
    schemeIs: scheme => origin.startsWith(scheme + ":"),
  };
  return tab;
}

const page = tab => tab.linkedBrowser.browsingContext.currentWindowGlobal;
const source = siteTab();
const sibling = siteTab();
const excluded = [
  siteTab("about:config"),
  siteTab("file:///tmp"),
  siteTab(),
  siteTab(),
  siteTab(),
  siteTab(),
];
excluded[2].linkedBrowser.private = true;
excluded[3].linkedBrowser.contentPrincipal.isContentPrincipal = false;
excluded[4].linkedBrowser.currentURI.prePath = "https://changed.example.org";
excluded[5].linkedBrowser.contentPrincipal.originAttributes.privateBrowsingId = 1;
for (const tab of excluded) {
  assert.equal(unloader.getSiteKeepAwakeState(tab), null);
  unloader.setSiteKeepAwake(tab, page(tab), true);
}
unloader.setSiteKeepAwake(source, {}, true);
privacy.permanentPrivateBrowsing = true;
assert.equal(unloader.getSiteKeepAwakeState(source), null);
unloader.setSiteKeepAwake(source, page(source), true);
privacy.permanentPrivateBrowsing = false;
assert.equal(sites.size, 0);
unloader.setSiteKeepAwake(source, page(source), true);
assert.equal(unloader.isKeptAwake(sibling), false);
assert.equal(unloader.isProtectedFromUnload(sibling), true);
for (const origin of ["https://sub.example.org", "https://example.org:8443", "http://example.org"]) {
  assert.equal(unloader.isProtectedFromUnload(siteTab(origin)), false);
}
win.gBrowser.tabs = Array.from({ length: 1000 }, () => siteTab());
permissionReads = 0;
assert.deepEqual(unloader.getIdleTabsForWindow(win), []);
assert.equal(permissionReads, 1);
assert.equal(unloader.getIdleTabForWindow(win, true), null);
assert.equal(permissionReads, 2, "new scans recheck permissions");
win.gBrowser.tabs = [sibling];
assert.equal(unloader.isDiscardable((await unloader.getSortedTabs())[0]), false);
unloader.setKeepAwake(sibling, true);
unloader.setSiteKeepAwake(source, page(source), false);
assert.ok(unloader.isProtectedFromUnload(sibling));
unloader.setKeepAwake(sibling, false);
assert.equal(unloader.getIdleTabForWindow(win), sibling);
win.gBrowser.prepareDiscardBrowser = async () => unloader.setSiteKeepAwake(source, page(source), true);
assert.equal(await unloader.unloadIdleTabForWindow(win, sibling), false);
unloader.setSiteKeepAwake(source, page(source), false);
assert.equal(await unloader.unloadLeastRecentlyUsedTab(), false);
assert.equal(sibling.unloaded, undefined);
console.log("Plafox exact site scope, private browsing, shared lookups and mid-flush changes passed");
console.log("Plafox adaptive wake events and timer cleanup passed");
console.log("Plafox memory saver, form protection, veto retry and cancellation passed");
console.log("Plafox tab protection, races and memory watcher recovery passed");
