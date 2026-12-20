"""Restore native development files after Buildroot's runtime-only cleanup."""

import shutil
import subprocess
import sys
from pathlib import Path


def install_qt_commands(usr):
    directory = usr / "bin"
    for name in ("qmake", "qtpaths"):
        native = directory / name
        versioned = directory / (name + "6")
        if not native.is_file() or native.is_symlink():
            if not versioned.is_file() or versioned.is_symlink():
                raise SystemExit(f"Missing native Qt executable: {name}")
            native.unlink(missing_ok=True)
            versioned.rename(native)
        with native.open("rb") as stream:
            if stream.read(4) != b"\x7fELF" or not native.stat().st_mode & 0o111:
                raise SystemExit(f"Not a target Qt executable: {native}")
        versioned.unlink(missing_ok=True)
        versioned.symlink_to(name)
        for suffix in ("", "6"):
            (directory / ("host-" + name + suffix)).unlink(missing_ok=True)
    (directory / "target_qt.conf").unlink(missing_ok=True)


def install(target, staging, host):
    usr = target / "usr"
    install_qt_commands(usr)
    source = staging / "usr"
    # Reuse identical headers already shipped with the CUDA compiler. The final
    # staging tree also contains packages built after the CUDA install step.
    include = usr / "include"
    include.mkdir(exist_ok=True)
    subprocess.run(["rsync", "-a", f"--link-dest={usr}/local/cuda/host/usr/include",
                    f"{source}/include/", f"{include}/"], check=True)

    for directory in ("lib/pkgconfig", "share/pkgconfig", "lib/glib-2.0/include",
                      "share/wayland-protocols", "mkspecs"):
        destination = usr / directory
        destination.mkdir(parents=True, exist_ok=True)
        subprocess.run(["rsync", "-a", f"{source / directory}/", f"{destination}/"], check=True)
    for package in (source / "lib/cmake").glob("Qt6*"):
        shutil.copytree(package, usr / "lib/cmake" / package.name, dirs_exist_ok=True)
    shutil.copytree(source / "lib/cmake/PlaCV", usr / "lib/cmake/PlaCV", dirs_exist_ok=True)
    # Qt's imported targets validate static helper archives even for shared apps.
    for archive in (source / "lib").glob("libQt6*.a"):
        shutil.copy2(archive, usr / "lib")
    shutil.copy2(source / "lib/libvterm.a", usr / "lib")

    # Undo cross-build prefixes in pkg-config and Qt's fallback tool paths.
    prefixes = (str(host / "bin/.." / staging.relative_to(host)), str(staging))
    for directory, pattern in (("lib/pkgconfig", "*.pc"), ("share/pkgconfig", "*.pc"),
                               ("lib/cmake", "Qt6*/*.cmake")):
        for path in (usr / directory).glob(pattern):
            if path.is_symlink():
                continue
            original = path.read_bytes()
            # Native Qt must not chain-load the system builder's cross toolchain.
            data = original.replace(str(host / "share/buildroot/toolchainfile.cmake").encode(), b"")
            for prefix in prefixes:
                data = data.replace(prefix.encode() + b"/", b"/")
            data = data.replace(str(host).encode() + b"/", b"/usr/")
            data = data.replace(b'"' + str(host).encode() + b'"', b'"/usr"')
            if data != original:
                path.write_bytes(data)

    cmake_tools = ("cmake", "ctest", "cpack")
    qt_tools = ("moc", "rcc", "uic", "qmlcachegen", "qmltyperegistrar",
                "qmlimportscanner", "qtwaylandscanner")
    for name in cmake_tools + qt_tools:
        base = "opt/planux-dev/bin" if name in cmake_tools else "usr/lib/qt6/libexec"
        tool = target / base / name
        if not tool.is_file() or not tool.stat().st_mode & 0o111:
            raise SystemExit(f"Missing native development tool: {tool}")
        link = usr / "bin" / name
        link.unlink(missing_ok=True)
        link.symlink_to("/" + str(tool.relative_to(target)))

    # The cross-install wrapper would otherwise select Buildroot's toolchain.
    wrapper = usr / "bin/qt-cmake"
    wrapper.unlink(missing_ok=True)
    wrapper.write_text('#!/bin/sh\nexec /usr/bin/cmake "$@"\n')
    wrapper.chmod(0o755)


if __name__ == "__main__":
    install(*(Path(arg).resolve() for arg in sys.argv[1:]))
