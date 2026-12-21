#!/bin/bash
# Run against the shipping Plaos patches in a disposable home. No system image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg=$root/distro/package/planux-desktop-preview
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9][0-9][0-9][0-9]-*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
cp "$pkg"/desktop_workspace.{cpp,h} linux-desktop/src/finder/
qml=linux-desktop/qml/PlaosDesktop
cp "$pkg"/{DesktopWorkspace,DockMenuSymbol}.qml "$qml/"
mkdir -p "$qml/WindowControls"
python3 "$root/distro/window-style/generate.py" qml > "$qml/WindowControls/WindowStyle.qml"
printf '%s\n' 'module PlaosDesktop.WindowControls' 'singleton WindowStyle 1.0 WindowStyle.qml' > "$qml/WindowControls/qmldir"
if grep -iE 'icloud|desktopFixture|data/fixtures/desktop.json' linux-desktop/{src/main.cpp,CMakeLists.txt,data/fixtures/{desktop,settings}.json} "$qml"/*.qml; then
    echo 'Unexpected cloud entry or demonstration desktop in the packaged Shell' >&2
    exit 1
fi
cat > "$qml/qmldir" <<'EOF'
module PlaosDesktop
singleton ThemeTokens 1.0 ThemeTokens.qml
DesktopWorkspace 1.0 DesktopWorkspace.qml
DesktopContextMenu 1.0 DesktopContextMenu.qml
FinderFileIcon 1.0 FinderFileIcon.qml
DockMenuSymbol 1.0 DockMenuSymbol.qml
EOF
cat > "$qml/Harness.qml" <<'EOF'
import QtQuick
import PlaosDesktop 1.0
Rectangle {
    width: 800; height: 600; color: "#254258"
    DesktopWorkspace {
        anchors.fill: parent
        controller: desktopFiles
        menu: context
        property string lastOpened: ""
        onOpenFolder: path => lastOpened = path
        onOpenText: path => lastOpened = path
    }
    DesktopContextMenu {
        id: context
        onActionTriggered: action => parent.children[0].invoke(action)
    }
}
EOF
cat > CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.21)
project(desktop_files LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 17)
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Quick Network Test DBus)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-unix-2.0 x11 xtst)
set(src linux-desktop/src)
add_executable(files-test ${src}/finder/finder_model.cpp ${src}/finder/finder_transfers.cpp
    ${src}/finder/desktop_workspace.cpp ${src}/desktop_input_router.cpp desktop-files.cpp)
target_include_directories(files-test PRIVATE ${src})
target_link_libraries(files-test PRIVATE Qt6::Quick Qt6::Test Qt6::DBus Qt6::Network PkgConfig::GIO)
EOF
cp "$root/distro/tests/desktop-files.cpp" .
cmake -S . -B build -G Ninja
cmake --build build -j 4
export HOME="$work/home" XDG_CONFIG_HOME="$work/home/.config" XDG_DATA_HOME="$work/home/.local/share"
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software
mkdir -p "$HOME"
unset PLAOS_FINDER_ROOT
# Only exercise mounts inside a private user and mount namespace.
if unshare -Urm true 2>/dev/null; then
    timeout 90 xvfb-run -a -s '-screen 0 1440x900x24' unshare -Urm -- bash -ec '
        mount -t tmpfs tmpfs /media
        mkdir /media/PlanuxTest
        exec build/files-test --test-mounts'
else
    echo 'Skipping isolated mount notifications (user namespaces unavailable)' >&2
    timeout 90 xvfb-run -a -s '-screen 0 1440x900x24' build/files-test
fi
