#!/usr/bin/env bash
# Build the packaged Finder views with a private home and a real directory model.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9]*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
qml=linux-desktop/qml/PlaosDesktop
cp "$pkg"/DockMenuSymbol.qml "$qml/"
cp -r linux-desktop/qml/shared "$qml/WindowControls"
python3 "$root/distro/window-style/generate.py" qml > "$qml/WindowControls/WindowStyle.qml"
cat > "$qml/WindowControls/qmldir" <<'EOF'
module PlaosDesktop.WindowControls
singleton WindowStyle 1.0 WindowStyle.qml
WindowControls 1.0 WindowControls.qml
EOF
echo "module PlaosDesktop" > "$qml/qmldir"
for file in "$qml"/*.qml; do
    name=$(basename "$file" .qml)
    if grep -q '^pragma Singleton' "$file"; then printf 'singleton ' >> "$qml/qmldir"; fi
    echo "$name 1.0 $name.qml" >> "$qml/qmldir"
done
cat > Harness.qml <<'EOF'
import QtQuick
import PlaosDesktop 1.0
Rectangle {
    property QtObject inputRouter: QtObject {
        signal pointerEvent()
        function publishSurfaceEvent() {}
        function isPrimaryButton(button) { return button === Qt.LeftButton }
        function isContextButton(button) { return button === Qt.RightButton }
    }
    width: 900; height: 520; color: "#ae244b"
    FinderSidebar { x: 0; y: 60; width: 160; height: 400; modelObject: files }
    FinderContent {
        x: 160; y: 60; width: 740; height: 400
        modelObject: files
        viewStyle: files.viewStyle
        showIconPreview: false
    }
}
EOF
cat > CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.21)
project(finder_scroll LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 6.8 REQUIRED COMPONENTS Quick Test Network DBus)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-unix-2.0)
set(src linux-desktop/src)
add_executable(scroll-test finder-scroll.cpp ${src}/finder/finder_model.cpp
    ${src}/finder/finder_transfers.cpp ${src}/finder/text_document.cpp)
target_include_directories(scroll-test PRIVATE ${src})
target_link_libraries(scroll-test PRIVATE Qt6::Quick Qt6::Test Qt6::Network Qt6::DBus PkgConfig::GIO)
EOF
cp "$root/distro/tests/finder-scroll.cpp" .
cmake -S . -B build -G Ninja
cmake --build build -j 4
export HOME="$work/home" XDG_CONFIG_HOME="$work/home/.config" XDG_DATA_HOME="$work/home/.local/share"
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=xcb QML_DISABLE_DISK_CACHE=1 QT_SCALE_FACTOR=1
if [[ -z ${QSG_RHI_BACKEND:-} ]]; then export QT_QUICK_BACKEND=software; fi
mkdir -p "$HOME"
unset PLAOS_FINDER_ROOT
timeout 60 xvfb-run -a -s '-screen 0 1024x768x24' build/scroll-test
