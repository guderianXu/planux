#!/usr/bin/env python3
"""Exercise managed session recovery and UEFI trials without touching a real desktop or firmware."""
from pathlib import Path
import os
import runpy
import subprocess
import sys
import tarfile
import tempfile
import time
import uuid
from unittest.mock import patch

tools = Path(__file__).resolve().parents[1] / "tools"


def refused(fn, *args):
    try:
        fn(*args)
    except SystemExit:
        return
    raise AssertionError("expected refusal")


def shell(root):
    env = dict(os.environ, XDG_DATA_HOME=str(root), XDG_CACHE_HOME=str(root / "cache"),
               PLANUX_REPO=str(tools.parents[1]))
    cli = [sys.executable, tools / "planux-dev"]
    releases = root / "planux-dev/shell"
    marker = root / "started"
    for rev, prev, code in [("rev-a", "", "exit 0"), ("rev-b", "rev-a", "exit 42"),
                            ("rev-c", "rev-b", "exit 43"), ("rev-d", "rev-a", "exec sleep 30")]:
        dest = releases / rev
        dest.mkdir(parents=True)
        binary = dest / "macos-desktop-shell"
        binary.write_text(f'#!/bin/sh\necho {rev} >> "{marker}"\n{code}\n')
        binary.chmod(0o755)
        (dest / "previous").write_text(prev)

    def activate(rev):
        (releases / "active").write_text(f"X-Planux-Dev-Release={rev}\n")

    def dev(*args, result=0):
        p = subprocess.run([*cli, *args], env=env, capture_output=True, text=True, timeout=8)
        assert p.returncode == result, (args, p.stdout, p.stderr)
        return p.stdout.strip()

    activate("rev-c")
    dev("session", "shell", result=42)
    assert marker.read_text().splitlines() == ["rev-c", "rev-b"]
    dev("rollback", "dock")
    dev("session", "finder")
    assert marker.read_text().splitlines()[-2:] == ["rev-b", "rev-a"]
    activate("rev-d")
    with subprocess.Popen([*cli, "session", "shell"], env=env) as proc:
        try:
            for _ in range(100):
                if marker.read_text().endswith("rev-d\n"):
                    break
                time.sleep(0.05)
            assert marker.read_text().endswith("rev-d\n")
            dev("session", "shell", result=1)
            dev("rollback", "topbar")
            dev("restart", "settings")
            assert proc.wait(timeout=6) == 0
        finally:
            if proc.poll() is None:
                proc.terminate()
    assert marker.read_text().splitlines()[-2:] == ["rev-d", "rev-a"]
    dev("restart", "shell", result=1)
    with tarfile.open(dev("report", "shell")) as bundle:
        assert set(bundle.getnames()) == {"info.json", "run.log"}
        assert b"retry once" in bundle.extractfile("run.log").read()
    dev("rollback", "shell")
    assert not (releases / "active").exists()


def boot(root, menu=False):
    root.mkdir(exist_ok=True)
    ns = runpy.run_path(str(tools / "planux-dev-boot"))
    kernel = root / "candidate"
    header = bytearray(4096)
    header[0:2] = b"MZ"
    header[60:64] = (128).to_bytes(4, "little")
    header[128:134] = b"PE\0\0\x64\x86"
    header[514:518] = b"HdrS"
    header[526:528] = (256).to_bytes(2, "little")
    header[768:776] = b"6.9-test"
    kernel.write_bytes(header)
    modules = root / "6.9-test"
    modules.mkdir()
    (modules / "demo.ko").touch()
    (modules / "modules.order").touch()
    esp = root / "esp"
    default = esp / "EFI/Planux/linux.efi"
    default.parent.mkdir(parents=True)
    default.write_bytes(b"original")
    disk_id, root_id = uuid.uuid4(), uuid.uuid4()
    variables = {"BootOrder": b"\x01\x00", "Boot0001": disk_id.bytes_le +
                 (r"\EFI\Planux\linux.efi" + " root=PARTUUID=" + str(root_id)).encode("utf-16-le")}
    if menu:
        variables["Boot0001"] = disk_id.bytes_le + r"\EFI\Planux\refind_x64.efi".encode("utf-16-le")
        (default.parent / "refind_x64.efi").write_bytes(b"manager")
        config = default.parent / "refind.conf"
        boot_config = runpy.run_path(str(tools.parent / "package/planux-greeter/installer.py"))["boot_config"]
        config.write_text(boot_config(uuid.uuid4()))
    label = ""

    def variable(key):
        if key not in variables:
            raise FileNotFoundError
        return variables[key]

    def fake(cmd, *args):
        nonlocal label
        if cmd == "modinfo":
            return "6.9-test SMP"
        if cmd == "findmnt":
            return "vfat" if "FSTYPE" in args else ("esp" if args[-1] == esp else "root")
        if cmd == "blkid":
            return str(disk_id if args[-1] == "esp" else root_id)
        if cmd == "lsblk":
            return "sda 1"
        if cmd == "depmod":
            return ""
        assert cmd == "efibootmgr"
        if not args:
            return "Boot0002* " + label
        if args[0] == "--create-only":
            label = args[args.index("--label") + 1]
            variables["Boot0002"] = disk_id.bytes_le + " ".join(args).encode("utf-16-le")
        elif args == ("--bootnext", "0002"):
            variables["BootNext"] = b"\x02\x00"
        elif args == ("--delete-bootnext",):
            del variables["BootNext"]
        else:
            raise AssertionError(args)

    inspect = ns["inspect"]
    with patch.dict(ns["trial"].__globals__, run=fake, variable=variable, MODULES=root / "installed",
                    inspect=lambda k, m, **kw: inspect(k, m)), \
            patch("os.sync"):
        refused(ns["inspect"], kernel, root / "mismatch")
        variables["BootNext"] = b"\x07\x00"
        refused(ns["trial"], kernel, modules, esp)
        refused(ns["cancel"])
        del variables["BootNext"]
        if menu:
            refused(ns["trial"], kernel, modules, esp)
            config.write_text(boot_config(root_id))
        ns["trial"](kernel, modules, esp)
        assert variables["BootNext"] == b"\x02\x00" and default.read_bytes() == b"original"
        ns["cancel"]()
        assert "BootNext" not in variables and variables["BootOrder"] == b"\x01\x00"
        refused(ns["trial"], kernel, modules, esp)


with tempfile.TemporaryDirectory(prefix="planux phase2 ") as tmp:
    shell(Path(tmp))
    boot(Path(tmp))
    boot(Path(tmp) / "menu", menu=True)
    print("Managed Shell and simulated UEFI trial passed")
