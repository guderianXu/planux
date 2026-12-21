"""Publish character devices for the NVIDIA driver bound to this machine."""

import grp
import os
from pathlib import Path
import re
import stat


def devices(proc):
    majors = {}
    for line in (proc / "devices").read_text().split("Block devices:")[0].splitlines():
        fields = line.split()
        if len(fields) == 2 and fields[0].isdecimal():
            majors[fields[1]] = int(fields[0])
    minors = set()
    for info in (proc / "driver/nvidia/gpus").glob("*/information"):
        match = re.search(r"^Device Minor:[ \t]*([0-9]+)[ \t]*$", info.read_text(), re.M)
        if match and int(match[1]) < 254:
            minors.add(int(match[1]))
    if not minors:
        raise RuntimeError("No NVIDIA GPU minor registered")
    yield "nvidiactl", majors["nvidiactl"], 255
    for minor in sorted(minors):
        yield f"nvidia{minor}", majors["nvidia"], minor
    if "nvidia-modeset" in majors:
        yield "nvidia-modeset", majors["nvidia-modeset"], 254
    if "nvidia-uvm" in majors:
        yield "nvidia-uvm", majors["nvidia-uvm"], 0


def ensure_node(path, major, minor, gid):
    device = os.makedev(major, minor)
    try:
        os.mknod(path, stat.S_IFCHR | 0o600, device)
    except FileExistsError:
        pass
    info = path.lstat()
    if not stat.S_ISCHR(info.st_mode) or info.st_rdev != device or info.st_uid != 0:
        raise RuntimeError(f"Unexpected NVIDIA device at {path}")
    os.chown(path, 0, gid, follow_symlinks=False)
    os.chmod(path, 0o660)


if __name__ == "__main__":
    video = grp.getgrnam("video").gr_gid
    for name, major, minor in devices(Path("/proc")):
        ensure_node(Path("/dev") / name, major, minor, video)
