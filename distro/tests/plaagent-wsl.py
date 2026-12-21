#!/usr/bin/env python3
"""Run as a normal planux_os user after installing the desktop packages.

Only the private session bus, temporary HOME and offscreen compositor are used.
No real sign-in, model turn, network listener or simulated system-wide input.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def wait_for(process, predicate, description):
    deadline = time.monotonic() + 12
    while time.monotonic() < deadline:
        if process.poll() is not None:
            raise RuntimeError(f"{description} exited with status {process.returncode}")
        if predicate():
            return
        time.sleep(0.1)
    raise TimeoutError(description)


def has_owner(service):
    return subprocess.check_output([
        "gdbus", "call", "--session", "--dest", "org.freedesktop.DBus",
        "--object-path", "/org/freedesktop/DBus", "--method",
        "org.freedesktop.DBus.NameHasOwner", service,
    ], text=True, timeout=3).strip() == "(true,)"


def stop(child):
    if child.poll() is None:
        child.terminate()
        try:
            child.wait(timeout=6)
        except subprocess.TimeoutExpired:
            child.kill()
            child.wait()


def check():
    # The private Wayland socket is created by Plaos. Only its parent window
    # uses the offscreen backend. The Shell and agent are real Wayland clients.
    home = Path.cwd()
    (home / "plaos").mkdir()
    (home / ".plaagent").mkdir(mode=0o700)
    project = home / "中文 项目"
    project.mkdir()
    desktop = subprocess.Popen([
        "/usr/bin/macos-desktop-compositor", "--shell", "/usr/libexec/planux-plaos-shell",
    ], env=dict(os.environ, QT_QPA_PLATFORM="offscreen"))
    try:
        display = f"wayland-{desktop.pid}"
        wait_for(desktop, lambda: (home / display).is_socket(), "Plaos Wayland socket")
        os.environ["WAYLAND_DISPLAY"] = display
        wait_for(desktop, lambda: has_owner("org.freedesktop.Notifications"), "WSL notification service")
        agent = subprocess.Popen(["/usr/bin/plaagent", "--open-project", str(project)])
        try:
            wait_for(agent, lambda: has_owner("org.plaos.PlaAgent.Desktop"), "PlaAgent desktop")
            subprocess.run(["/usr/bin/plaagent", "--selection", str(project)],
                           input=b"example selection", check=True, timeout=12)
            if agent.poll() is not None or not has_owner("org.freedesktop.Notifications"):
                raise RuntimeError("Session lost after selection delivery")
            print("WSL notification service, project launch and selection delivery passed")
        finally:
            stop(agent)
    finally:
        stop(desktop)


if __name__ == "__main__":
    if os.geteuid() == 0:
        sys.exit("Run as the Planux desktop user")
    if len(sys.argv) == 2 and sys.argv[1] == "--private":
        if Path.cwd() != Path.home() or not Path(".plaagent-qa").is_file():
            sys.exit("Expected a disposable test directory")
        check()
    else:
        with tempfile.TemporaryDirectory(prefix="plaagent-wsl-") as work:
            Path(work, ".plaagent-qa").touch()
            env = dict(PATH="/usr/bin:/bin", HOME=work, LANG="C.UTF-8",
                       XDG_RUNTIME_DIR=work, XDG_CONFIG_HOME=work+"/.config",
                       XDG_DATA_HOME=work+"/.local/share", XDG_CACHE_HOME=work+"/.cache",
                       XDG_CURRENT_DESKTOP="MacOSLinux", XDG_SESSION_TYPE="wayland",
                       QT_QPA_PLATFORM="wayland", QT_QUICK_BACKEND="software",
                       GSETTINGS_BACKEND="keyfile", PLANUX_DESKTOP="plaos-wsl",
                       PLANUX_NO_STATUS_NOTIFIER="1", PLANUX_WSL_NO_CLIPBOARD="1",
                       PLANUX_QT_RENDERER="software", MACOS_DESKTOP_RENDER_MODE="software-raster")
            subprocess.run(["dbus-run-session", "--", sys.executable,
                            str(Path(__file__).resolve()), "--private"],
                           check=True, cwd=work, env=env, timeout=50)
