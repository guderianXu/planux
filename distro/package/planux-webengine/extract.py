"""Extract only the native modules used by the embedded browser."""
import shutil
import sys
from pathlib import Path, PurePosixPath
from zipfile import ZipFile

web, addons, target = sys.argv[1:]
root = Path(target)
modules = ("WebEngineCore", "WebEngineQuick", "WebEngineQuickDelegatesQml",
           "WebChannel", "WebChannelQuick", "Positioning")
libraries = {"lib/libQt6" + module + ".so.6" for module in modules}
helper = "libexec/QtWebEngineProcess"
required = libraries | {helper, "qml/QtWebEngine/libqtwebenginequickplugin.so",
                        "qml/QtWebChannel/qmldir", "resources/icudtl.dat",
                        "resources/qtwebengine_resources.pak", "resources/v8_context_snapshot.bin",
                        "translations/qtwebengine_locales/en-US.pak"}
for wheel in (web, addons):
    with ZipFile(wheel) as archive:
        for entry in archive.infolist():
            if entry.is_dir() or not entry.filename.startswith("PySide6/Qt/"):
                continue
            name = entry.filename.removeprefix("PySide6/Qt/")
            if not (name in libraries or name == helper or name.startswith((
                    "qml/QtWebEngine/", "qml/QtWebChannel/", "resources/",
                    "translations/qtwebengine_locales/"))):
                continue
            if ".." in PurePosixPath(name).parts or PurePosixPath(name).is_absolute():
                raise ValueError(name)
            dest = root / name
            dest.parent.mkdir(parents=True, exist_ok=True)
            with archive.open(entry) as src, dest.open("wb") as out:
                shutil.copyfileobj(src, out)
            dest.chmod(0o755 if name == helper else 0o644)
            required.discard(name)
if required:
    raise SystemExit(f"Missing Qt WebEngine runtime files: {sorted(required)}")
