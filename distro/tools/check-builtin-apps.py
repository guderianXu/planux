#!/usr/bin/env python3
"""Reject images missing the preinstalled applications (no root needed)."""

import argparse
import re
import subprocess
import tempfile
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", help="ext4 root filesystem")
    parser.add_argument("--codex-only", action="store_true", help="check the command-line image")
    args = parser.parse_args()
    required = {
        "/sbin/init": True,
        "/bin/planux-sh": True,
        "/bin/dash": True,
        "/usr/bin/codex": True,
        "/usr/lib/planux-codex/bin/codex": True,
        "/usr/lib/planux-codex/codex-resources/bwrap": True,
        "/usr/lib/planux-codex/codex-path/rg": True,
        "/usr/lib/planux-codex/codex-package.json": False,
    }
    if not args.codex_only:
        required.update({
            "/usr/bin/clash-verge": True,
            "/usr/bin/verge-mihomo": True,
            "/usr/bin/verge-mihomo-alpha": True,
            "/usr/bin/gsettings": True,
            "/bin/ps": True,
            "/usr/share/glib-2.0/schemas/gschemas.compiled": False,
            "/usr/share/applications/clash-verge.desktop": False,
            "/usr/share/icons/hicolor/128x128/apps/clash-verge.png": False,
            "/usr/lib/Clash Verge/resources/geosite.dat": False,
            "/usr/lib/Clash Verge/resources/geoip.dat": False,
            "/usr/lib/Clash Verge/resources/Country.mmdb": False,
            "/usr/lib/Clash Verge/resources/ASN.mmdb": False,
        })
    failures = []
    for path, executable in required.items():
        result = subprocess.run(
            ["debugfs", "-R", f'stat "{path}"', args.image],
            capture_output=True, text=True, check=True,
        )
        mode = re.search(r"Type:\s+regular\s+Mode:\s+(0[0-7]+)", result.stdout)
        size = re.search(r"Size:\s+(\d+)", result.stdout)
        if not mode or not size or int(size[1]) == 0:
            failures.append(f"missing or empty file: {path}")
        elif executable and not int(mode[1], 8) & 0o111:
            failures.append(f"not executable: {path}")
    link = subprocess.run(
        ["debugfs", "-R", "stat /usr/lib/planux-codex/sh", args.image],
        capture_output=True, text=True, check=True,
    )
    if 'Fast link dest: "/bin/dash"' not in link.stdout:
        failures.append("Codex POSIX shell link is missing or incorrect")
    # Local host test binaries must never be mistaken for target build output.
    with tempfile.TemporaryDirectory(prefix="planux-elf-") as directory:
        for path in ("/sbin/init", "/bin/planux-sh"):
            binary = Path(directory) / Path(path).name
            subprocess.run(
                ["debugfs", "-R", f'dump "{path}" "{binary}"', args.image],
                capture_output=True, check=True,
            )
            result = subprocess.run(
                ["readelf", "-l", str(binary)], capture_output=True, text=True,
            )
            if result.returncode or "interpreter: /lib/ld-musl-x86_64.so.1]" not in result.stdout:
                failures.append(f"incorrect target ELF interpreter: {path}")
    if failures:
        raise SystemExit("Built-in applications check failed:\n" + "\n".join(failures))
    print("Built-in applications present: " + (
        "Codex CLI" if args.codex_only else "Codex CLI, Clash Verge and Mihomo"
    ))


if __name__ == "__main__":
    main()
