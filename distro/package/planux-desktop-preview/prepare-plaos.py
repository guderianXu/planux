#!/usr/bin/env python3
"""Translate the pinned upstream desktop's identifiers in an isolated source tree."""
import argparse
import re
from pathlib import Path

# Do not rename Apple platform guards or keys in externally supplied asset catalogs.
TOKEN = re.compile(
    rb"MacOSDesktopResearch|MacOSLinux|macoslinux|MacosLinux|MACOSLINUX|"
    rb"macOS Desktop|macOS Forest|(?<!Contents/)(?<!GameCenter)MacOS|Macos|(?<!Q_OS_)MACOS|"
    rb'macos(?![0-9]+/|["\x27]|-forest|-ui-assets|-27\.|-extracted|-controlcenter-|-dock-assets|-settings-sidebar-assets|-shell-assets|-vector-assets)'
)
NAMES = {
    b"MacOSDesktopResearch": b"Plaos", b"MacOSLinux": b"Plaos", b"macoslinux": b"plaos",
    b"MacosLinux": b"PlaosLinux", b"MACOSLINUX": b"PLAOSLINUX",
    b"macOS Desktop": b"Plaos Desktop", b"macOS Forest": b"Plaos Forest",
    b"MacOS": b"Plaos", b"Macos": b"Plaos", b"MACOS": b"PLAOS", b"macos": b"plaos",
}


def rename(data):
    return TOKEN.sub(lambda match: NAMES[match[0]], data)


def prepare(root):
    if root.name != "linux-desktop" or (root.parent / ".git").exists() or root.is_symlink():
        raise SystemExit("Expected a disposable linux-desktop export")
    if (root / "qml/PlaosDesktop").is_dir() and not (root / "qml/MacosDesktop").exists():
        return
    if not (root / "qml/MacosDesktop").is_dir():
        raise SystemExit("Missing upstream QML module")
    # Process children before parents so references and paths stay in sync.
    for path in sorted(root.rglob("*"), reverse=True):
        if path.is_symlink():
            raise SystemExit(f"Unexpected link in source export: {path}")
        relative = path.relative_to(root)
        if relative.parts[0] in ("third_party", "docs", "build") or path.suffix in (".swift", ".md"):
            continue
        if relative.parts[0] == "tools" and "_macos_" in path.name:
            continue
        if path.is_file():
            data = path.read_bytes()
            if b"\0" not in data and b"macos" in data.lower():
                result = rename(data)
                if result != data:
                    path.write_bytes(result)
        dest = path.with_name(rename(path.name.encode()).decode())
        if dest != path:
            if dest.exists():
                raise SystemExit(f"Duplicate Plaos source path: {dest}")
            path.rename(dest)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    prepare(parser.parse_args().source)
