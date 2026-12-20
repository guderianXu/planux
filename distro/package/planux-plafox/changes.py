"""Classify edits to existing, regular files in two NUL-delimited Git trees."""

import sys
from itertools import zip_longest
from pathlib import Path, PurePosixPath


def records(path):
    with path.open("rb") as stream:
        remainder = b""
        while block := stream.read(1024 * 1024):
            entries = (remainder + block).split(b"\0")
            remainder = entries.pop()
            yield from entries
        if remainder:
            yield remainder


def classify(previous, current):
    mode, paths = "faster", []
    for before, after in zip_longest(records(previous), records(current)):
        if not before or not after:
            return None
        if before == after:
            continue
        old, _, oldpath = before.partition(b"\t")
        new, _, raw = after.partition(b"\t")
        if oldpath != raw or not (old.startswith(b"100644 blob ") and new.startswith(b"100644 blob ")):
            return None
        name = raw.decode("utf-8", errors="surrogateescape")
        path = PurePosixPath(name)
        if path.is_absolute() or ".." in path.parts or len(paths) >= 64:
            return None
        if path.suffix in {".cpp", ".cc", ".h", ".rs"} and not name.startswith(("third_party/", "build/")):
            mode = "build"
        elif name not in {
            "PLAFOX.md",
            "browser/components/BrowserGlue.sys.mjs",
            "browser/components/search/SearchSERPTelemetry.sys.mjs",
            "browser/components/tabbrowser/TabUnloader.sys.mjs",
        } and not (
            name.startswith(("browser/base/content/", "browser/themes/", "browser/locales/en-US/",
                             "browser/branding/plafox/", "browser/extensions/planux/extension/"))
            and path.suffix in {".css", ".js", ".mjs", ".xhtml", ".ftl", ".properties", ".svg", ".png", ".ico"}
        ):
            return None
        paths.append(raw)
    if not paths or sum(map(len, paths)) > 16000:
        return None
    return mode, paths


if __name__ == "__main__":
    old, new, output = map(Path, sys.argv[1:])
    result = classify(old, new)
    if result:
        mode, paths = result
        output.write_bytes(b"\0".join(paths) + b"\0")
        print(mode)
