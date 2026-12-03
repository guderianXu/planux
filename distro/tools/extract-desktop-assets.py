#!/usr/bin/env python3
"""Seed a guest filesystem with the verified local desktop resource bundle."""

import argparse
import hashlib
import json
from pathlib import Path, PurePosixPath
import shutil
import stat
import zipfile


BUNDLE = "macos-ui-assets-27.0.1-26A434"
RELEASE = "private-ui-assets-27.0.1-26A434"
SHA256 = "ea92e470f0ea25c4ff0f8ce91e4149c2541680b3657904bbb38b2be2a4c4570d"


def install(archive, target):
    with archive.open("rb") as stream:
        if hashlib.file_digest(stream, "sha256").hexdigest() != SHA256:
            raise ValueError(f"Private desktop resource checksum mismatch: {archive}")

    with zipfile.ZipFile(archive) as source:
        manifest = json.loads(source.read(f"{BUNDLE}/manifest.json"))
        for entry in manifest.values():
            filename = entry.get("relativePath")
            if filename and f"{BUNDLE}/{filename}" not in source.NameToInfo:
                raise ValueError(f"Desktop asset declared in manifest is missing: {filename}")
        target.mkdir(parents=True)
        for member in source.infolist():
            path = PurePosixPath(member.filename)
            if (path.is_absolute() or not path.parts or path.parts[0] != BUNDLE
                    or ".." in path.parts or "\\" in member.filename
                    or stat.S_ISLNK(member.external_attr >> 16)):
                raise ValueError(f"Unexpected path in private desktop bundle: {member.filename}")
            destination = target.joinpath(*path.parts[1:])
            if member.is_dir():
                destination.mkdir(parents=True, exist_ok=True)
            else:
                destination.parent.mkdir(parents=True, exist_ok=True)
                with source.open(member) as src, destination.open("xb") as dst:
                    shutil.copyfileobj(src, dst)
    print(f"Prepared private desktop resources at {target}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--if-present", action="store_true")
    parser.add_argument("target", type=Path)
    args = parser.parse_args()
    archive = (Path(__file__).resolve().parents[2] / "desktop-source" / "releases" / RELEASE
               / f"{BUNDLE}-private.zip")
    if args.if_present and not archive.is_file():
        return
    install(archive, args.target)


if __name__ == "__main__":
    main()
