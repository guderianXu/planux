"""Exercise a disposable Plafox process on a Plaos Wayland test desktop."""

import argparse
import json
import os
import subprocess
import tempfile
import time
from pathlib import Path

import dbus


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


def exercise(state, proc):
    bus = dbus.SessionBus()

    def windows():
        if proc.poll() is not None:
            raise RuntimeError(f"Browser exited with {proc.returncode}")
        try:
            rows = json.loads(state.read_text())["windows"]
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
    print("Plafox Wayland menus passed: stable IDs, tab state, two windows, focus and window commands")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("state", type=Path, help="Plaos compositor --state-json output")
    args = parser.parse_args()
    if not os.environ.get("WAYLAND_DISPLAY") or not os.environ.get("DBUS_SESSION_BUS_ADDRESS"):
        parser.error("Run inside a Plaos Wayland test session with a session bus")
    with tempfile.TemporaryDirectory(prefix="plafox-menu-") as tmp:
        profile = Path(tmp) / "profile"
        profile.mkdir()
        prefs = Path(__file__).resolve().parents[1] / "package/planux-plafox/planux-prefs.js"
        (profile / "user.js").write_text(prefs.read_text().replace("pref(", "user_pref("))
        env = dict(os.environ, HOME=tmp, XDG_CACHE_HOME=tmp, XDG_DATA_HOME=tmp,
                   GDK_BACKEND="wayland", MOZ_ENABLE_WAYLAND="1")
        env.pop("PLANUX_CODEX_BROWSER", None)
        browser = subprocess.Popen([args.binary.resolve(), "-no-remote", "-profile", profile,
                                    "about:blank"], env=env)
        try:
            exercise(args.state, browser)
        finally:
            browser.terminate()
            try:
                browser.wait(10)
            except subprocess.TimeoutExpired:
                browser.kill()
                browser.wait()
