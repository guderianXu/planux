#!/usr/bin/env python3
"""Install the verified local desktop resource bundle in a UEFI image."""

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
        # This archive is shared with other desktops. Install only Planux
        # entries and keep the local manifest in sync with the extracted files.
        manifest = {key: entry for key, entry in manifest.items()
                    if "icloud" not in key.casefold()
                    and "icloud" not in (entry.get("relativePath") or "").casefold()}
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
            if "icloud" in member.filename.casefold():
                continue
            if path.parts[1:] == ("manifest.json",):
                destination.write_text(json.dumps(manifest, ensure_ascii=False, indent=2) + "\n",
                                       encoding="utf-8")
                continue
            if member.is_dir():
                destination.mkdir(parents=True, exist_ok=True)
            else:
                destination.parent.mkdir(parents=True, exist_ok=True)
                with source.open(member) as src, destination.open("xb") as dst:
                    shutil.copyfileobj(src, dst)
    print(f"Prepared private desktop resources at {target}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    args = parser.parse_args()
    archive = (Path(__file__).resolve().parents[2] / "desktop-source" / "releases" / RELEASE
               / f"{BUNDLE}-private.zip")
    install(archive, args.target)


if __name__ == "__main__":
    main()
