#!/usr/bin/env python3
"""Boot the desktop image and exercise Codex, Mihomo and the Clash Verge window."""

import argparse
import json
import os
import pty
import re
import signal
import socket
import subprocess
import tempfile
import time
from pathlib import Path

from guest_color import PROMPT, read_until


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--screenshot", type=Path, help="save a PNG of the running desktop")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    runtime = tempfile.TemporaryDirectory(prefix="planux-apps-")
    qmp_path = str(Path(runtime.name) / "qmp.sock")
    master, slave = pty.openpty()
    env = dict(os.environ, PLANUX_DESKTOP_DISPLAY="none", PLANUX_DESKTOP_QMP_SOCKET=qmp_path)
    proc = subprocess.Popen(
        ["bash", str(root / "run-desktop.sh"), "--sway"],
        stdin=slave, stdout=slave, stderr=slave,
        start_new_session=True, env=env,
    )
    os.close(slave)
    try:
        read_until(master, PROMPT, 120)
        cases = [
            ("codex --version", b"codex-cli 0.173.0"),
            ("codex sandbox -- /usr/lib/planux-codex/sh -c 'printf CODEX_%s_OK SANDBOX'",
             b"CODEX_SANDBOX_OK"),
            ("/usr/lib/planux-codex/codex-path/rg --version", b"ripgrep"),
            ("verge-mihomo -v", b"Mihomo"),
            # Exercise the real settings backend used by the desktop and wrapper.
            ("/bin/dash -c 'GSETTINGS_BACKEND=keyfile gsettings get org.gnome.system.proxy mode'",
             b"'none'"),
            ("gsettings get org.gnome.desktop.interface gtk-theme", b"'Planux'"),
            ("gsettings get org.gnome.desktop.wm.preferences button-layout",
             b"'close,minimize,maximize:'"),
            ("/bin/dash -c 'test -x /usr/bin/clash-verge && test -r /usr/share/applications/clash-verge.desktop && printf APP_%s_OK PRESENT'",
             b"APP_PRESENT_OK"),
        ]
        for command, expected in cases:
            os.write(master, (command + "\n").encode())
            output = read_until(master, PROMPT, 30)
            # The echoed command is not evidence of its result.
            result = output.split(b"\n", 1)[-1]
            if expected not in result:
                raise AssertionError(f"{command}: expected {expected!r}; got {output!r}")
            print(result.decode(errors="replace").strip(), flush=True)
        # Ask the existing compositor to launch as its desktop user, with the
        # session's D-Bus and Wayland environment (not as the serial root shell).
        def sway(command):
            script = ('/bin/dash -c \'for s in /run/planux-sway/sway-ipc.*.sock; '
                      f'do swaymsg -r -s "$s" {command}; done\'\n')
            os.write(master, script.encode())
            return read_until(master, PROMPT, 15).split(b"\n", 1)[-1]

        for _ in range(30):
            if b'"major"' in sway("-t get_version"):
                break
            time.sleep(1)
        else:
            raise RuntimeError("Sway IPC did not become ready")
        for _ in range(30):
            if b"org.macoslinux.Shell" in sway("-t get_tree"):
                break
            time.sleep(1)
        else:
            raise RuntimeError("The Planux desktop shell did not open a window")
        launched = sway("exec /usr/bin/gio launch /usr/share/applications/clash-verge.desktop")
        if b'"success": true' not in launched:
            raise RuntimeError(f"Could not launch Clash Verge: {launched!r}")
        for _ in range(60):
            tree_output = sway("-t get_tree")
            if b"Clash Verge" in tree_output:
                break
            time.sleep(1)
        else:
            raise RuntimeError("Clash Verge did not open a window within 60 seconds")
        try:
            start = re.search(rb'\{\s*"id"\s*:', tree_output)
            if start is None:
                raise ValueError("missing root node")
            tree = json.JSONDecoder().raw_decode(tree_output[start.start():].decode())[0]
        except ValueError as error:
            raise RuntimeError(f"Invalid Sway tree response: {tree_output!r}") from error

        def windows(node):
            yield node
            for child in node.get("nodes", []) + node.get("floating_nodes", []):
                yield from windows(child)

        nodes = list(windows(tree))
        desktop = next(node for node in nodes if node.get("name") == "MacOS Desktop")
        clash = next(node for node in nodes if node.get("name") == "Clash Verge")
        if desktop.get("fullscreen_mode") or not clash.get("focused"):
            raise RuntimeError("Clash Verge is obscured by the desktop or did not receive focus")
        print("Clash Verge opened a focused window in the unprivileged Sway session", flush=True)
        app_data = "/home/planux/.local/share/io.github.clash-verge-rev.clash-verge-rev"
        for _ in range(15):
            os.write(master, f"cat {app_data}/logs/sidecar/sidecar_latest.log\n".encode())
            core_log = read_until(master, PROMPT, 15).split(b"\n", 1)[-1]
            if b"Mixed(http+socks) proxy listening at" in core_log:
                print(core_log.decode(errors="replace").strip(), flush=True)
                break
            time.sleep(1)
        else:
            os.write(master, f"cat {app_data}/logs/latest.log\n".encode())
            print(read_until(master, PROMPT, 15).decode(errors="replace"), flush=True)
            raise RuntimeError("Clash Verge did not start its HTTP/SOCKS proxy core")
        if args.screenshot:
            # Allow WebKit's first paint after the native window was mapped.
            time.sleep(5)
            args.screenshot.parent.mkdir(parents=True, exist_ok=True)
            with socket.socket(socket.AF_UNIX) as connection:
                connection.settimeout(10)
                connection.connect(qmp_path)
                stream = connection.makefile("rwb")
                json.loads(stream.readline())
                for request in [
                    {"execute": "qmp_capabilities"},
                    {"execute": "screendump", "arguments": {
                        "filename": str(args.screenshot.resolve()), "format": "png",
                    }},
                ]:
                    stream.write(json.dumps(request).encode() + b"\n")
                    stream.flush()
                    while True:
                        response = json.loads(stream.readline())
                        if "error" in response:
                            raise RuntimeError(response)
                        if "return" in response:
                            break
        os.write(master, b"poweroff\n")
        proc.wait(timeout=30)
        if proc.returncode:
            raise RuntimeError(f"QEMU exited with {proc.returncode}")
        print("Planux built-in application guest smoke checks passed")
    finally:
        if proc.poll() is None:
            os.killpg(proc.pid, signal.SIGTERM)
            proc.wait(timeout=10)
        os.close(master)
        runtime.cleanup()


if __name__ == "__main__":
    main()
