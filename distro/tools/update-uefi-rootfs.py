#!/usr/bin/env python3
"""Add the native modules, firmware, init, and optional private desktop data."""

import json
from pathlib import Path
import subprocess
import sys
import tempfile


def quote(path):
    return json.dumps(str(path), ensure_ascii=False)


def install_tree(commands, source, target):
    if not source.is_dir():
        raise FileNotFoundError(source)
    commands.append(f"mkdir {quote(target)}")
    for path in sorted(source.iterdir()):
        destination = f"{target}/{path.name}"
        if path.is_symlink():
            link = path.readlink().as_posix()
            if link.startswith("/"):
                raise ValueError(f"Unexpected absolute link in overlay: {path}")
            commands.append(f"symlink {quote(destination)} {quote(link)}")
        elif path.is_dir():
            install_tree(commands, path, destination)
        elif path.is_file():
            commands.append(f"write {quote(path)} {quote(destination)}")
        else:
            raise ValueError(f"Unexpected file type in overlay: {path}")


def update(image, overlay, kernel_release):
    commands = []
    for executable in ("sbin/init", "usr/bin/desktop-preview"):
        source = overlay / executable
        if not source.is_file():
            raise FileNotFoundError(source)
        target = f"/{executable}"
        commands.extend([
            f"rm {target}",
            f"write {quote(source)} {target}",
            f"set_inode_field {target} mode 0100755",
            f"set_inode_field {target} uid 0",
            f"set_inode_field {target} gid 0",
        ])
    install_tree(commands, overlay / "lib/modules" / kernel_release, f"/lib/modules/{kernel_release}")
    for path in sorted((overlay / "lib/firmware").iterdir()):
        destination = f"/lib/firmware/{path.name}"
        if path.is_dir():
            install_tree(commands, path, destination)
        elif path.is_file():
            commands.append(f"write {quote(path)} {quote(destination)}")
        else:
            raise ValueError(f"Unexpected firmware file: {path}")
    if (overlay / "data").is_dir():
        install_tree(commands, overlay / "data", "/data")
    with tempfile.NamedTemporaryFile(mode="w") as script:
        script.write("\n".join(commands) + "\n")
        script.flush()
        result = subprocess.run(
            ["debugfs", "-w", "-f", script.name, str(image)],
            text=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            check=True,
        )
    errors = [line for line in result.stderr.splitlines() if not line.startswith("debugfs ")]
    if errors:
        raise RuntimeError("\n".join(errors))


if __name__ == "__main__":
    if len(sys.argv) != 4:
        raise SystemExit("Usage: update-uefi-rootfs.py IMAGE OVERLAY KERNEL_RELEASE")
    update(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
