#!/bin/bash
# Exercise the packaged Plaos window model against an isolated Wayland session.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
work=$(mktemp -d)
trap 'if [[ -n ${server:-} ]]; then kill "$server" 2>/dev/null || :; wait "$server" || :; fi; rm -rf "$work"' EXIT
cd "$work"
src=linux-desktop/src/applications
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
for patch in "$pkg"/[0-9][0-9][0-9][0-9]-*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
cp "$pkg"/sway_window_backend.{cpp,h} "$src/"
qml=linux-desktop/qml/MacosDesktop
cp "$pkg/DockMenuSymbol.qml" "$qml/"
printf 'module MacosDesktop\nsingleton ThemeTokens 1.0 ThemeTokens.qml\nDockMenuSymbol 1.0 DockMenuSymbol.qml\n' > "$qml/qmldir"
cat > "$qml/Harness.qml" <<'EOF'
import QtQuick
Item {
    width: 1024; height: 768
    property bool opaqueMenus: false
    onOpaqueMenusChanged: ThemeTokens.reduceTransparency = opaqueMenus
    Rectangle {
        id: wall
        anchors.fill: parent
        color: "#232629"
        // A narrow stripe under the clear margin of the menu tests sharpness.
        Rectangle {
            x: bar.menuItem.x + bar.menuItem.width - 15
            width: 3; height: parent.height; color: "white"
        }
    }
    Dock { id: bar; anchors.bottom: parent.bottom; backdropItem: wall }
}
EOF
cp "$root/3rdparty/plaos/linux-desktop/data/assets"/dock-*.svg .
cp "$pkg"/apps/dock-*.svg .
cat > CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.20)
project(dock_test LANGUAGES CXX)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Network Quick Test)
find_package(PkgConfig REQUIRED)
pkg_check_modules(DESKTOP REQUIRED IMPORTED_TARGET gio-unix-2.0 x11 wayland-client)
set(src linux-desktop/src/applications)
add_executable(dock-test dock-windows.cpp ${src}/window_model.cpp
    linux-desktop/src/desktop_input_router.cpp
    linux-desktop/src/finder/finder_model.cpp linux-desktop/src/finder/finder_transfers.cpp
    ${src}/application_model.cpp ${src}/login_items_controller.cpp ${src}/login_items_store.cpp
    ${src}/sway_window_backend.cpp ${src}/kwin_wayland_backend.cpp)
target_include_directories(dock-test PRIVATE ${src} linux-desktop/src)
file(GLOB artwork RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "dock-*.svg")
qt_add_resources(dock-test fallback PREFIX "/assets/fallback" FILES ${artwork})
target_link_libraries(dock-test PRIVATE Qt6::Core Qt6::Gui Qt6::Network Qt6::Quick Qt6::Test PkgConfig::DESKTOP)
EOF
cp "$root/distro/tests/dock-windows.cpp" .
cmake -S . -B build -G Ninja
cmake --build build -j 4
export XDG_RUNTIME_DIR="$work" WLR_BACKENDS=headless WLR_RENDERER=pixman
unset DISPLAY WAYLAND_DISPLAY SWAYSOCK
if [[ ${1:-} == --idle ]]; then
    HOME="$work" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" \
        QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software build/dock-test idleSettings
    exit
fi
if [[ ${1:-} == --plafox ]]; then
    mkdir -p "$work/data/applications"
    sed "s|/usr/bin/plafox|/bin/true|g" "$root/distro/package/planux-plafox/plafox.desktop" \
        > "$work/data/applications/plafox.desktop"
    HOME="$work" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data" XDG_DATA_DIRS="$work/data" \
        QT_QPA_PLATFORM=offscreen QT_QUICK_BACKEND=software build/dock-test plafoxWaylandIdentity
    exit
fi
sed '/^exec /d; /^bindsym /d' "$root/distro/package/planux-sway/sway.config" > sway.conf
echo 'output * mode 1440x900' >> sway.conf
sway -c "$work/sway.conf" > sway.log 2>&1 &
server=$!
for i in {1..100}; do
    for sock in "$work"/sway-ipc.*.sock; do
        [[ ! -S $sock ]] || export SWAYSOCK="$sock"
    done
    for sock in "$work"/wayland-*; do
        [[ ! -S $sock ]] || export WAYLAND_DISPLAY="${sock##*/}"
    done
    [[ -n ${SWAYSOCK:-} && -n ${WAYLAND_DISPLAY:-} ]] && break
    sleep 0.05
done
if [[ -z ${SWAYSOCK:-} || -z ${WAYLAND_DISPLAY:-} ]]; then cat sway.log; exit 1; fi
export PLANUX_DESKTOP_MENU=1 QT_QPA_PLATFORM=wayland QT_QUICK_BACKEND=software
export HOME="$work" XDG_CONFIG_HOME="$work/config" XDG_DATA_HOME="$work/data"
# Exercise real launcher discovery and exit tracking with an isolated client.
mkdir -p "$XDG_DATA_HOME/applications" "$work/bin"
cat > "$work/bin/plafox" <<'EOF'
#!/bin/sh
exec foot -a plafox-default -T Browser /bin/sleep 60
EOF
chmod +x "$work/bin/plafox"
sed "s|/usr/bin/plafox|$work/bin/plafox|g" "$root/distro/package/planux-plafox/plafox.desktop" \
    > "$XDG_DATA_HOME/applications/plafox.desktop"
XDG_DATA_DIRS="$work/data" build/dock-test
