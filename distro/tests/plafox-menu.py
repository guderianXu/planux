"""Exercise a disposable Plafox process on a Plaos Wayland test desktop."""

import argparse
import json
import os
import subprocess
import tempfile
import threading
import time
from contextlib import contextmanager
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from secrets import token_hex

import dbus

from plafox_memory import memory


def wait_for(description, probe, timeout=15):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        result = probe()
        if result:
            return result
        time.sleep(0.1)
    raise RuntimeError(f"Timed out waiting for {description}")


class Menu:
    def __init__(self, bus, endpoint, pid):
        self.path = endpoint["path"]
        service = endpoint["service"]
        daemon = dbus.Interface(bus.get_object("org.freedesktop.DBus", "/org/freedesktop/DBus"),
                                "org.freedesktop.DBus")
        if not service.startswith(":") or daemon.GetConnectionUnixProcessID(service) != pid:
            raise RuntimeError("Menu does not belong to the test browser")
        obj = bus.get_object(service, self.path, introspect=False)
        self.remote = dbus.Interface(obj, "com.canonical.dbusmenu")

    def layout(self):
        _, root = self.remote.GetLayout(0, -1, [], signature="iias", timeout=5)
        return {str(row[1].get("label")): row for row in root[2]}

    def event(self, item, name):
        self.remote.Event(item, name, dbus.Int32(0), 0, signature="isvu", timeout=5)

    def open(self, label):
        item = self.layout()[label][0]
        self.event(item, "opened")
        self.remote.AboutToShow(item, signature="i", timeout=5)
        return item

    def children(self, label, item):
        current, _, rows = self.layout()[label]
        if current != item:
            raise RuntimeError(f"{label} changed identity while open")
        return {str(row[1]["label"]): row for row in rows if row[1].get("label")}

    def click(self, label, item, command):
        row = self.children(label, item)[command]
        if not row[1].get("enabled", True):
            raise RuntimeError(f"{command} unexpectedly disabled")
        self.event(row[0], "clicked")
        self.event(item, "closed")

    def performance(self, can_sleep, command=None, *, saver=False, kept=False, batch=0,
                    delay=None, choose=None, site=False, site_enabled=None):
        parent = self.open("Plafox")
        submenu = self.children("Plafox", parent)["性能"][0]
        self.event(submenu, "opened")
        self.remote.AboutToShow(submenu, signature="i", timeout=5)
        try:
            def ready():
                item, _, children = self.children("Plafox", parent)["性能"]
                if item != submenu:
                    raise RuntimeError("Performance menu changed identity")
                rows = {str(row[1]["label"]): row for row in children if row[1].get("label")}
                if bool(rows["休眠一个空闲标签页"][1].get("enabled", True)) != can_sleep:
                    return None
                label = f"休眠 {batch} 个空闲标签页" if batch else "批量休眠空闲标签页"
                if label not in rows or bool(rows[label][1].get("enabled", True)) != bool(batch):
                    return None
                for label, expected in (("自动休眠空闲标签页", saver), ("保持当前标签页唤醒", kept),
                                        ("始终保持此网站唤醒", site)):
                    props = rows[label][1]
                    if props.get("toggle-type") != "checkmark" or props.get("toggle-state") != int(expected):
                        return None
                if site_enabled is not None:
                    enabled = bool(rows["始终保持此网站唤醒"][1].get("enabled", True))
                    if enabled != site_enabled:
                        return None
                return rows if any(key.startswith("图形信息（") for key in rows) else None

            rows = wait_for(f"performance menu, sleep enabled={can_sleep}", ready)
            print(next(key for key in rows if key.startswith("图形信息（")), flush=True)
            if delay is not None:
                label = "自动休眠等待时间"
                menu = rows[label][0]
                self.event(menu, "opened")
                self.remote.AboutToShow(menu, signature="i", timeout=5)
                try:
                    def options():
                        items = self.children("Plafox", parent)["性能"][2]
                        row = next(item for item in items if item[0] == menu)
                        entries = {str(item[1]["label"]): item for item in row[2] if item[1].get("label")}
                        for minutes in (10, 30, 60):
                            entry = entries.get(f"{minutes} 分钟")
                            if not entry or entry[1].get("toggle-type") != "radio":
                                return None
                            if entry[1].get("toggle-state") != int(minutes == delay):
                                return None
                        return entries

                    entries = wait_for(f"automatic idle delay {delay} minutes", options)
                    if choose is not None:
                        target = entries[f"{choose} 分钟"]
                        if not target[1].get("enabled", True):
                            raise RuntimeError(f"Delay {choose} unexpectedly disabled")
                        self.event(target[0], "clicked")
                finally:
                    self.event(menu, "closed")
            if command:
                if not rows[command][1].get("enabled", True):
                    raise RuntimeError(f"{command} unexpectedly disabled")
                self.event(rows[command][0], "clicked")
        finally:
            self.event(submenu, "closed")
            self.event(parent, "closed")


@contextmanager
def local_page(enabled):
    if not enabled:
        yield "about:blank", None
        return
    path = "/" + token_hex(16)
    loaded = threading.Event()

    class Page(BaseHTTPRequestHandler):
        def do_GET(self):
            if self.path.startswith(path + "/ready?"):
                loaded.set()
                self.send_response(204)
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
            elif self.path.partition("?")[0] == path:
                self.send_response(200)
                self.send_header("Content-Type", "text/html")
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(b"""<!doctype html><title>Plafox idle tab test</title>
                  <script>
                  window.payload = new Uint8Array(48 * 1024 * 1024);
                  window.payload.fill(7);
                  window.addEventListener('load', () => {
                    requestAnimationFrame(() => requestAnimationFrame(() =>
                      fetch(location.pathname + '/ready?' + performance.timeOrigin, {cache: 'no-store'})));
                  }, {once: true});
                  </script>""")
            else:
                self.send_error(404)

        def log_message(self, *args):
            pass

    with ThreadingHTTPServer(("127.0.0.1", 0), Page) as server:
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield f"http://127.0.0.1:{server.server_port}{path}", loaded
        finally:
            server.shutdown()
            thread.join()


def exercise(args, proc, loaded, site_pass):
    bus = dbus.SessionBus()

    def windows():
        if proc.poll() is not None:
            raise RuntimeError(f"Browser exited with {proc.returncode}")
        try:
            rows = json.loads(args.state.read_text())["windows"]
        except (FileNotFoundError, json.JSONDecodeError):
            return {}
        return {row["applicationMenu"]["path"]: row for row in rows
                if row["clientPid"] == proc.pid
                and row["applicationMenu"].get("transport") == "dbusmenu"}

    def active(exclude=None):
        return next((row["applicationMenu"] for path, row in windows().items()
                     if path != exclude and row["mapped"] and row["active"]), None)

    first = Menu(bus, wait_for("active Plafox menu", active, 60), proc.pid)
    wait_for("Chinese window menu", lambda: "窗口" in first.layout())
    groups = list(first.layout())
    if groups[:3] != ["Plafox", "文件", "编辑"] or groups[-2:] != ["窗口", "帮助"]:
        raise RuntimeError(f"Unexpected menu order: {groups}")

    def check_tabs(menu, multiple):
        item = menu.open("窗口")

        def ready():
            rows = menu.children("窗口", item)
            return all(key in rows and bool(rows[key][1].get("enabled", True)) == multiple
                       for key in ("上一个标签页", "下一个标签页"))

        wait_for(f"tab commands enabled={multiple}", ready)
        return item

    if loaded is not None:
        if not loaded.wait(15):
            raise RuntimeError("Test page did not load")
        if site_pass:
            if site_pass == "save":
                first.performance(False, "始终保持此网站唤醒", site_enabled=True)
                first.performance(False, "保持当前标签页唤醒", site=True)
                first.performance(False, site=True, kept=True)
            elif site_pass in ("private", "private-window"):
                first.performance(False, site_enabled=False)
            elif site_pass == "remove":
                first.performance(False, site=True, site_enabled=True)
                loaded.clear()
                first.click("窗口", check_tabs(first, False), "复制当前标签页")
                if not loaded.wait(15):
                    raise RuntimeError("Same-origin duplicate did not load")
                first.performance(False, "始终保持此网站唤醒", site=True)
                first.performance(True, "休眠一个空闲标签页", site_enabled=True)
                first.performance(False)
                loaded.clear()
                first.click("窗口", check_tabs(first, True), "上一个标签页")
                if not loaded.wait(15):
                    raise RuntimeError("Removing site protection did not restore tab sleep")
            else:
                first.performance(False, site_enabled=True)
            parent = first.open("Plafox")
            quit_row = next(row for key, row in first.children("Plafox", parent).items()
                            if key.startswith("退出"))
            first.event(quit_row[0], "clicked")
            if proc.wait(20) != 0:
                raise RuntimeError("Browser did not exit cleanly")
            print(f"Plafox site exception {site_pass} passed", flush=True)
            return
        if args.saver_deadline:
            first.performance(False, "自动休眠空闲标签页")
            first.performance(False, "标签页内存详情", saver=True)
            started = time.monotonic()
            loaded.clear()
            first.performance(True, saver=True)
            # A fixed one-minute poll would miss 135 s and sleep the tab at 180 s.
            time.sleep(123)
            first.performance(True, saver=True)
            time.sleep(15)
            first.performance(False, saver=True)
            elapsed = time.monotonic() - started
            if elapsed >= 165:
                raise RuntimeError(f"Missed the idle deadline ({elapsed:.1f}s)")
            first.click("窗口", check_tabs(first, True), "上一个标签页")
            if not loaded.wait(15):
                raise RuntimeError("The automatically discarded tab did not reload")
            print(f"Plafox 135s adaptive timer and reload passed (checked at {elapsed:.1f}s)")
            return
        if args.batch_tabs:
            first.performance(False, "保持当前标签页唤醒")
            for i in range(3):
                loaded.clear()
                first.click("窗口", check_tabs(first, i > 0), "复制当前标签页")
                if not loaded.wait(15):
                    raise RuntimeError(f"Duplicate {i + 1} did not load")
            first.performance(True, "标签页内存详情", batch=2)
            time.sleep(5)
            before, n_before = memory(proc.pid)
            first.performance(True, "休眠 3 个空闲标签页", batch=3)
            time.sleep(5)
            first.performance(False)
            after, n_after = memory(proc.pid)
            print(f"Batch PSS: {before:.1f} MiB ({n_before} processes) -> "
                  f"{after:.1f} MiB ({n_after} processes), delta {after - before:+.1f} MiB")
            for i in range(3):
                loaded.clear()
                first.click("窗口", check_tabs(first, True), "上一个标签页")
                if not loaded.wait(15):
                    raise RuntimeError(f"Sleeping tab {i + 1} did not reload")
            loaded.clear()
            first.click("窗口", check_tabs(first, True), "上一个标签页")
            first.performance(True, kept=True, batch=3)
            if loaded.wait(1):
                raise RuntimeError("The protected tab reloaded during batch sleep")
            print("Plafox batch sleep, three reloads and protected tab passed")
            return
        automatic = args.memory_saver
        if automatic:
            first.performance(False, "保持当前标签页唤醒")
            first.performance(False, "自动休眠空闲标签页", kept=True)
            first.performance(False, "标签页内存详情", saver=True, kept=True)
            loaded.clear()
            time.sleep(7)
            first.performance(False, saver=True)
            first.click("窗口", check_tabs(first, True), "上一个标签页")
            first.performance(False, "保持当前标签页唤醒", saver=True, kept=True)
            if loaded.is_set():
                raise RuntimeError("The protected tab reloaded")
        first.performance(False, "标签页内存详情", saver=automatic)
        check = check_tabs(first, True)
        first.event(check, "closed")
        loaded.clear()
        if automatic:
            first.performance(True, saver=True)
            before, n_before = memory(proc.pid)
            first.performance(False, saver=True)
            time.sleep(5)
            first.performance(False, "自动休眠空闲标签页", saver=True)
            first.performance(False)
        else:
            time.sleep(5)
            before, n_before = memory(proc.pid)
            first.performance(True, "休眠一个空闲标签页")
            first.performance(False)
            time.sleep(5)
        after, n_after = memory(proc.pid)
        print(f"Idle tab PSS: {before:.1f} MiB ({n_before} processes) -> "
              f"{after:.1f} MiB ({n_after} processes), delta {after - before:+.1f} MiB")
        first.click("窗口", check_tabs(first, True), "上一个标签页")
        if not loaded.wait(15):
            raise RuntimeError("Returning to the sleeping tab did not reload it")
        print("Plafox memory saver, keep awake and restore passed" if automatic
              else "Plafox idle tab sleep and restore passed")
        return

    first.performance(False, delay=30, choose=10, site_enabled=False)
    first.performance(False, "自动休眠空闲标签页", delay=10)
    first.performance(False, saver=True, delay=10, choose=60)
    item = check_tabs(first, False)
    first.click("窗口", item, "复制当前标签页")
    item = check_tabs(first, True)
    rows = first.children("窗口", item)
    toggle = rows["还原" if windows()[first.path]["maximized"] else "最大化"][0]
    first.event(item, "closed")
    file_menu = first.open("文件")
    first.click("文件", file_menu, "新建窗口")
    second = Menu(bus, wait_for("second active menu", lambda: active(first.path), 40), proc.pid)
    wait_for("second window localization", lambda: "窗口" in second.layout())
    second.performance(False, saver=True, delay=60, choose=30)
    second.performance(False, "自动休眠空闲标签页", saver=True, delay=30)
    second.performance(False, delay=30)
    item = check_tabs(second, False)
    second.event(item, "closed")
    before = windows()[first.path]["maximized"]
    first.event(toggle, "clicked")
    time.sleep(0.5)
    if windows()[first.path]["maximized"] != before or not windows()[second.path]["active"]:
        raise RuntimeError("A stale menu command changed the background window")
    for _ in range(2):
        maximized = windows()[second.path]["maximized"]
        command = "还原" if maximized else "最大化"
        item = second.open("窗口")
        wait_for(command, lambda: command in second.children("窗口", item))
        second.click("窗口", item, command)
        wait_for("foreground window state change",
                 lambda: windows()[second.path]["maximized"] != maximized)
    second.click("窗口", second.open("窗口"), "最小化")
    wait_for("minimized window to lose focus",
             lambda: windows()[second.path]["minimized"] and not windows()[second.path]["active"])
    if windows()[first.path]["maximized"] != before:
        raise RuntimeError("Window commands affected the wrong window")
    print("Plafox Wayland menus passed: stable IDs, tab state, shared memory saver, focus and window commands")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("state", type=Path, help="Plaos compositor --state-json output")
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--idle-tab", action="store_true", help="Sleep and reload an isolated loopback page")
    modes.add_argument("--memory-saver", action="store_true", help="Exercise automatic sleep and exclusions")
    modes.add_argument("--batch-tabs", action="store_true", help="Sleep three tabs alongside a protected tab")
    modes.add_argument("--saver-deadline", action="store_true", help="Test a 135-second idle threshold")
    modes.add_argument("--site-awake", action="store_true", help="Check site protection across restarts")
    args = parser.parse_args()
    if not os.environ.get("WAYLAND_DISPLAY") or not os.environ.get("DBUS_SESSION_BUS_ADDRESS"):
        parser.error("Run inside a Plaos Wayland test session with a session bus")
    use_page = args.idle_tab or args.memory_saver or args.batch_tabs or args.saver_deadline or args.site_awake
    with (
        tempfile.TemporaryDirectory(prefix="plafox-menu-") as tmp,
        local_page(use_page) as primary,
        local_page(args.site_awake) as alternate,
    ):
        profile = Path(tmp) / "profile"
        profile.mkdir()
        (Path(tmp) / "Documents").mkdir()
        (Path(tmp) / "user-dirs.dirs").write_text('XDG_DOCUMENTS_DIR="$HOME/Documents"\n')
        prefs = Path(__file__).resolve().parents[1] / "package/planux-plafox/planux-prefs.js"
        settings = prefs.read_text().replace("pref(", "user_pref(")
        if use_page:
            settings += '\nuser_pref("browser.tabs.min_inactive_duration_before_unload", 0);\n'
            settings += 'user_pref("network.proxy.type", 0);\n'
        if args.memory_saver:
            settings += 'user_pref("browser.plafox.memorySaver.delayMs", 3000);\n'
        if args.saver_deadline:
            settings += 'user_pref("browser.plafox.memorySaver.delayMs", 135000);\n'
        (profile / "user.js").write_text(settings)
        env = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp, XDG_DATA_HOME=tmp,
                   GDK_BACKEND="wayland", MOZ_ENABLE_WAYLAND="1")
        env.pop("PLANUX_PLAAGENT_BROWSER", None)
        passes = ("save", "private-window", "private", "other-port", "remove", "verify") if args.site_awake else (None,)
        for site_pass in passes:
            url, loaded = alternate if site_pass == "other-port" else primary
            command = [args.binary.resolve(), "-no-remote", "-profile", profile]
            if site_pass:
                loaded.clear()
                if site_pass in ("private", "private-window"):
                    command.append(f"-{site_pass}")
                command.append(f"{url}?visit={site_pass}")
            else:
                command.append(url)
            browser = subprocess.Popen(command, env=env)
            try:
                exercise(args, browser, loaded, site_pass)
            finally:
                if browser.poll() is None:
                    browser.terminate()
                    try:
                        browser.wait(10)
                    except subprocess.TimeoutExpired:
                        browser.kill()
                        browser.wait()
