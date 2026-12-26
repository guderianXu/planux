#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview/storage"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
cat > CMakeLists.txt <<'CMAKE'
cmake_minimum_required(VERSION 3.21)
project(storage_test LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
find_package(Qt6 REQUIRED COMPONENTS Core)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO_UNIX REQUIRED IMPORTED_TARGET gio-unix-2.0)
add_subdirectory("${STORAGE}" storage)
add_executable(check-storage "${CHECK}")
target_link_libraries(check-storage PRIVATE Planux::Storage)
CMAKE
cmake -S . -B build -G Ninja -DSTORAGE="$pkg" -DCHECK="$root/distro/tests/storage-check.cpp"
cmake --build build -j 4
cmake --install build --prefix "$work/install"
test -x install/libexec/planux-actions/mount-readonly
test -r install/share/planux/actions/mount-readonly.txt
export PLANUX_CACHE_DIR=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}
export HOME="$work" XDG_CONFIG_HOME="$work/.config"
timeout 15 dbus-run-session -- "${PLANUX_STORAGE_TEST_PYTHON:-/usr/bin/python3}" "$root/distro/tests/storage-mock.py" "$work/build/check-storage"
python3 -I - "$work/install/libexec/planux-volume-info" <<'PY'
from pathlib import Path
import runpy, subprocess, sys
fn = runpy.run_path(sys.argv[1])
p = Path("drive").absolute()
(p / "Windows/System32/config").mkdir(parents=True)
(p / "Windows/System32/ntoskrnl.exe").touch()
assert not fn["identify"](p)
(p / "Windows/System32/config/SYSTEM").touch()
assert fn["identify"](p) == "Windows"
other = Path("other")
other.mkdir()
(other / "Windows").symlink_to(p / "Windows")
assert not fn["identify"](other)
for marker in ("etc/fstab", "usr/lib/os-release"):
    (other / marker).parent.mkdir(parents=True)
    (other / marker).touch()
assert fn["identify"](other) == "Linux"
with subprocess.Popen(["sleep","10"], cwd=p) as child:
    try:
        assert "sleep" in fn["holders"](str(p))
    finally:
        child.terminate()
PY
# Exercise the real packaged Finder dialog with both mounted and unmounted disks.
source "$root/distro/tests/plaos-qt-host.sh"
runner=${QML_RUNNER:-"${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output/host/bin/qml"}
mkdir -p PlaosDesktop
cp "$root/3rdparty/plaos/linux-desktop/qml/PlaosDesktop/FinderTools.qml" PlaosDesktop/
printf '%s\n' 'module PlaosDesktop' 'FinderTools 1.0 FinderTools.qml' > PlaosDesktop/qmldir
cat > check.qml <<'QML'
import QtQuick
import QtQuick.Controls
import PlaosDesktop 1.0
ApplicationWindow {
    width: 860; height: 640; visible: true
    QtObject {
        id: planuxApps
        property var volumes: [{path: "/", type: "ext4", space: "1G", used: 0.5}]
        function refreshVolumes() {}
        function createJob(parent) { return null }
    }
    QtObject {
        id: disks
        property var volumes: [{id: "disk", name: "DATA", kind: "外接磁盘", device: "/dev/demo",
                                fileSystem: "ntfs", size: 123456, mounted: false, external: true,
                                diskSequence:"7", ntfsTools:true}]
        property bool available: true
        property int checks: 0
        property int repairs: 0
        property bool autoMount: false
        property string errorMessage: ""
        property string busyVolume: ""
        signal openRequested(string path)
        signal changed()
        signal ntfsFinished(string id,string status)
        function checkNtfs(id) { checks++; ntfsFinished(id,"dirty") }
        function repairNtfs(id) { repairs++; ntfsFinished(id,"repaired") }
        function refresh() {}
    }
    FinderTools {
        id: dialog
        storage: disks
        browser: QtObject { property var selectedPaths: [] }
    }
    Component.onCompleted: dialog.showMode("volumes")
    Timer {
        interval: 250; running: true
        onTriggered: {
            if (!dialog.opened || dialog.diskRows.length !== 2 || dialog.diskRows[1].volume.id !== "disk")
                return Qt.exit(1)
            dialog.selectNtfs(disks.volumes[0])
            if (disks.checks || disks.repairs) return Qt.exit(2)
            dialog.runNtfs()
            if (disks.checks!==1 || disks.repairs || dialog.ntfsState!=="dirty") return Qt.exit(3)
            dialog.runNtfs()
            if (disks.repairs!==1 || dialog.ntfsState!=="repaired") return Qt.exit(4)
            dialog.selectNtfs(disks.volumes[0])
            dialog.runNtfs()
            disks.volumes=[Object.assign({},disks.volumes[0],{diskSequence:"8"})]
            dialog.runNtfs()
            if (disks.repairs!==1 || dialog.ntfsPresent) return Qt.exit(5)
            Qt.quit()
        }
    }
}
QML
export QT_QUICK_CONTROLS_STYLE=Basic QT_QPA_PLATFORM=minimal QT_QUICK_BACKEND=software XDG_RUNTIME_DIR="$work"
timeout 8 "$runner" -I "$work" check.qml 2>&1 | tee qml.log
! grep -E 'TypeError|ReferenceError|Unable to assign|is not a function|Binding loop' qml.log
