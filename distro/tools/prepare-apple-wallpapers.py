#!/usr/bin/env python3
"""Prepare a local Plaos gallery. This is not part of the system image build."""

import argparse
import base64
from concurrent.futures import ThreadPoolExecutor
import hashlib
import io
import json
import os
from pathlib import Path
import plistlib
import subprocess
import tarfile
import tempfile
from urllib.parse import urlsplit
from uuid import UUID


ROOT = "https://www.apple.com/appleca/AppleIncRootCertificate.cer"
ROOT_HASH = "b0b1730ecbc7ff4505142c49f1295e6eda6bcaed7e2c68c5be91b5a11001f024"
CONFIG = "https://configuration.apple.com/configurations/internetservices/aerials/resources-config-27-0.plist"
SECTIONS = {"Dynamic": "dynamic", "Landscapes": "landscapes", "Cities": "cities",
            "Underwater": "underwater", "Space": "earth", "Mac": "mac"}


def fetch(url, limit, ca=None):
    command = ["curl", "-q", "-fsS", "--proto", "=https", "--retry", "2",
               "--connect-timeout", "10", "--max-time", "60", "--max-filesize", str(limit)]
    if ca:
        command += ["--cacert", str(ca)]
    data = subprocess.check_output(command + [url])
    if not 0 < len(data) <= limit:
        raise ValueError("Unexpected response size")
    return data


def aerial_url(url, suffix):
    parts = urlsplit(url)
    if (parts.scheme != "https" or parts.netloc != "sylvan.apple.com" or parts.query
            or parts.fragment or not parts.path.startswith("/itunes-assets/")
            or not parts.path.endswith(suffix) or ".." in parts.path.split("/")):
        raise ValueError("Unexpected Apple catalog URL")
    return url


def read_catalog(cert):
    config = plistlib.loads(fetch(CONFIG, 65536))
    url = aerial_url(config["resources-url"], ".tar")
    data = fetch(url, 32 << 20, cert)
    with tarfile.open(fileobj=io.BytesIO(data), mode="r:") as archive:
        def read(name):
            member = archive.getmember(name)
            if not member.isfile() or member.size > 8 << 20:
                raise ValueError(name)
            return archive.extractfile(member).read()

        catalog = json.loads(read("entries.json"))
        names = plistlib.loads(read("TVIdleScreenStrings.bundle/Contents/Resources/"
                                    "Localizable.nocache.loctable")).get("zh_CN", {})
    sections = {c["id"]: SECTIONS.get(c["localizedNameKey"].removeprefix("AerialCategory"))
                for c in catalog["categories"]}
    entries = []
    for asset in catalog["assets"]:
        variant = asset.get("variant", {})
        section = sections.get(asset["categories"][0])
        if not section or variant.get("orientation") == "portrait":
            continue
        name = names.get(asset["localizedNameKey"]) or asset["accessibilityLabel"]
        entry = dict(id=str(UUID(asset["id"])), name=name, section=section,
                     video=aerial_url(asset["url-4K-SDR-240FPS"], ".mov"),
                     preview=aerial_url(asset["previewImage"], ".png"))
        # The North America Aurora preview matches the keyframe near 180 s.
        # Seek just past it so the decoder selects that preceding keyframe.
        if entry["id"] == "737e9e24-49be-4104-9b72-f352de1ad2bf":
            entry["posterSeconds"] = 181
        if "appearance" in variant:
            entry.update(appearance=variant["appearance"], name=asset["accessibilityLabel"])
        entries.append(entry)
    for group in catalog["categories"]:
        for sub in group.get("subcategories", []):
            if not sub.get("combineVariants"):
                continue
            ids = {a["id"].lower() for a in catalog["assets"] if sub["id"] in a.get("subcategories", [])}
            pair = {e["appearance"]: e for e in entries if e["id"] in ids and "appearance" in e}
            if "light" in pair and "dark" in pair:
                pair["light"]["alternate"] = pair["dark"]["id"]
    if not 0 < len(entries) <= 512 or len({e["id"] for e in entries}) != len(entries):
        raise ValueError("Invalid wallpaper catalog")
    return entries, url, hashlib.sha256(data).hexdigest()


def prepare(target):
    target.mkdir(mode=0o700, parents=True, exist_ok=True)
    thumbs = target / "thumbnails"
    thumbs.mkdir(mode=0o700, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=target) as work:
        staging = Path(work)
        der = fetch(ROOT, 8192)
        if hashlib.sha256(der).hexdigest() != ROOT_HASH:
            raise ValueError("Unexpected Apple root certificate")
        cert = staging / "AppleIncRoot.pem"
        cert.write_bytes(b"-----BEGIN CERTIFICATE-----\n" + base64.encodebytes(der)
                         + b"-----END CERTIFICATE-----\n")
        entries, source, digest = read_catalog(cert)

        def thumbnail(entry):
            dest = thumbs / (entry["id"] + ".png")
            url = entry.pop("preview")
            if dest.is_file() and not dest.is_symlink() and 0 < dest.stat().st_size <= 1 << 20:
                if dest.read_bytes().startswith(b"\x89PNG\r\n\x1a\n"):
                    return
            image = fetch(url, 1 << 20, cert)
            if not image.startswith(b"\x89PNG\r\n\x1a\n"):
                raise ValueError("Invalid thumbnail " + entry["id"])
            temp = staging / dest.name
            temp.write_bytes(image)
            temp.replace(dest)

        with ThreadPoolExecutor(max_workers=6) as pool:
            list(pool.map(thumbnail, entries))
        # Preserve separately prepared HEIC cards and all downloaded media.
        index = target / "index.json"
        if index.is_file():
            entries.extend(e for e in json.loads(index.read_bytes())["entries"] if e.get("kind") == "heic")
        output = json.dumps(dict(schema=2, entries=entries, source=source, sha256=digest),
                            ensure_ascii=False, separators=(",", ":")).encode()
        if len(output) > 256 << 10 or len(entries) > 512:
            raise ValueError("Gallery exceeds Plaos limits")
        (staging / index.name).write_bytes(output)
        cert.replace(target / cert.name)
        (staging / index.name).replace(index)
        print(f"Prepared {len(entries)} local entries in {target}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("target", type=Path)
    os.umask(0o077)
    prepare(parser.parse_args().target)
