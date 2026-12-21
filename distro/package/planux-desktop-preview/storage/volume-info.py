"""Read bounded metadata on an explicit open or after an EBUSY response."""
from itertools import chain
import os
from pathlib import Path
import stat
import sys


def marker(directory, relative):
    # Inspect fixed paths beneath the mounted volume, never follow a symlink.
    fd = os.dup(directory)
    try:
        for name in relative.split("/"):
            child = os.open(name, os.O_NOFOLLOW | os.O_PATH, dir_fd=fd)
            os.close(fd)
            fd = child
        return stat.S_ISREG(os.fstat(fd).st_mode)
    except OSError:
        return False
    finally:
        os.close(fd)


def identify(path):
    fd = os.open(path, os.O_DIRECTORY | os.O_NOFOLLOW | os.O_PATH)
    try:
        if marker(fd, "Windows/System32/ntoskrnl.exe") and marker(fd, "Windows/System32/config/SYSTEM"):
            return "Windows"
        for prefix in ("", "@/", "root/", "@rootfs/"):
            if marker(fd, prefix + "usr/libexec/planux-greeter") and marker(fd, prefix + "bin/planux-sh"):
                return "Planux"
            if (marker(fd, prefix + "usr/lib/os-release") or marker(fd, prefix + "etc/os-release")) and (
                    marker(fd, prefix + "etc/fstab") or marker(fd, prefix + "usr/lib/systemd/systemd")):
                return "Linux"
        return ""
    finally:
        os.close(fd)


def holders(path):
    names = []
    prefix = path.rstrip("/") + "/"
    for proc in Path("/proc").iterdir():
        if not proc.name.isdecimal() or proc.name == str(os.getpid()):
            continue
        try:
            if proc.stat().st_uid != os.getuid():
                continue
            for link in chain((proc / "cwd", proc / "exe"), (proc / "fd").iterdir()):
                try:
                    dest = os.readlink(link)
                except OSError:
                    continue
                if dest == path or dest.startswith(prefix):
                    name = (proc / "comm").read_text(errors="replace").strip()
                    name = "".join(c for c in name if c.isprintable())[:32]
                    if name and name not in names:
                        names.append(name)
                    break
        except OSError:
            continue
        if len(names) == 3:
            break
    return "、".join(names)


if __name__ == "__main__":
    mode, path = sys.argv[1:]
    if path.startswith(("/run/media/", "/media/", "/mnt/")) and os.path.ismount(path):
        print({"os": identify, "busy": holders}[mode](path))
