#!/bin/bash
# Run against the shipping Plaos patches in a disposable home. No system image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg=$root/distro/package/planux-desktop-preview
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir -p linux-desktop
cp -R "$root/3rdparty/plaos/linux-desktop/"{src,compositor,qml} linux-desktop/
for patch in "$pkg"/[0-9][0-9][0-9][0-9]-*.patch; do
    while read -r file; do
        if [[ ! -f $file && -f "$root/3rdparty/plaos/$file" ]]; then
            mkdir -p "$(dirname "$file")"
            cp "$root/3rdparty/plaos/$file" "$file"
        fi
    done < <(sed -n 's|^--- a/||p' "$patch" | cut -f1)
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
python3 "$root/distro/window-style/generate.py" cpp > linux-desktop/planuxwindowstyle.h
cp "$pkg"/desktop_workspace.{cpp,h} linux-desktop/src/finder/
qml=linux-desktop/qml/MacosDesktop

cp "$pkg"/apps/*.{cpp,h} linux-desktop/src/
cp "$pkg"/apps/*.qml "$qml/"
# Ubuntu 24.04 ships Qt 6.4. Only the per-corner decoration properties require 6.7.
if ! pkg-config --atleast-version=6.7 Qt6Quick; then
    sed -i -E '/(top|bottom)(Left|Right)Radius:/d' "$qml/WindowFrame.qml"
fi
mkdir -p "$qml/WindowControls"
cp linux-desktop/qml/shared/{WindowControls,WindowShadow}.qml "$qml/WindowControls"
python3 "$root/distro/window-style/generate.py" qml > "$qml/WindowControls/WindowStyle.qml"
cat > "$qml/WindowControls/qmldir" <<'EOF'
module MacosDesktop.WindowControls
singleton WindowStyle 1.0 WindowStyle.qml
WindowControls 1.0 WindowControls.qml
WindowShadow 1.0 WindowShadow.qml
EOF
echo "module MacosDesktop" > "$qml/qmldir"
echo "singleton ThemeTokens 1.0 ThemeTokens.qml" >> "$qml/qmldir"
echo "singleton SettingsLayout 1.0 SettingsLayout.qml" >> "$qml/qmldir"
for type in AppWindow WindowFrame FocusRing ImageViewerWindow TextEditorWindow EditorHost PlanuxFileDialog FinderTools BuiltinMenuCommands \
    SettingsSidebar SettingsServiceState SettingsNativeIcon SettingsSymbol TypographyTokens SearchField ShortcutGuide SettingsCatalogPane \
    TerminalWindow TerminalButton ActivityMonitorMenuWindow; do
    echo "$type 1.0 $type.qml" >> "$qml/qmldir"
done
if grep -iE 'icloud|siri|apple pay|applecare|airdrop|touch id|game center|apple intelligence|apple 账户|True Tone|触控 ID|游戏中心|隔空投送' \
        "$qml"/{SettingsSidebar,SettingsWindow,SettingsCatalogPane,GeneralSettingsPane,MenuBarSettingsPane,BuiltinMenuCommands,SettingsPane,DisplaySettingsPane,WallpaperSettingsPane,DesktopSurface}.qml \
        linux-desktop/data/fixtures/{settings,control-center}.json; then
    echo "Unexpected unsupported Apple service" >&2
    exit 1
fi
grep -q 'appleWallpaperGallery' "$qml/WallpaperSettingsPane.qml"
grep -q 'appleGallery.cachedVideo' "$qml/DesktopSurface.qml"
grep -q 'setContextProperty(QStringLiteral("appleWallpaperGallery")' linux-desktop/src/main.cpp
if grep -qE 'id: notice|notice.bottom|进程能耗评分不可用|不估算逐进程流量|Linux PSI avg10' "$qml/ActivityMonitorWindow.qml"; then
    echo "Activity Monitor should show measurements without a permanent notice" >&2
    exit 1
fi
cat > CMakeLists.txt <<'EOF'
cmake_minimum_required(VERSION 3.21)
project(planux_apps LANGUAGES CXX C)
set(CMAKE_AUTOMOC ON)
set(CMAKE_CXX_STANDARD 20)
find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Quick Network Test DBus Concurrent)
find_package(PkgConfig REQUIRED)
pkg_check_modules(GIO REQUIRED IMPORTED_TARGET gio-unix-2.0 x11 xtst)
set(src linux-desktop/src)
add_executable(apps-test ${src}/finder/finder_model.cpp ${src}/finder/finder_transfers.cpp
    ${src}/finder/desktop_workspace.cpp ${src}/finder/text_document.cpp
    ${src}/finder/text_editor_preferences.cpp ${src}/finder/text_editor_metrics.cpp
    ${src}/file_job.cpp ${src}/planux_apps.cpp ${src}/planux_apps.h ${src}/desktop_input_router.cpp plaos-apps.cpp
    ${src}/image_session.cpp ${src}/image_session.h ${src}/image_decode.cpp ${src}/gis_raster.cpp
    ${src}/terminal/terminal_session.cpp ${src}/terminal/terminal_surface.cpp
    linux-desktop/compositor/screenshot_selection_overlay.cpp linux-desktop/compositor/screenshot_ui.cpp linux-desktop/compositor/screenshot_file_writer.cpp
    linux-desktop/compositor/screenshot_selection_geometry.cpp)
find_path(ARCHIVE_INCLUDE archive.h HINTS ENV ARCHIVE_INCLUDE REQUIRED)
find_library(ARCHIVE_LIB NAMES archive libarchive.so.13 REQUIRED)
if(DEFINED ENV{VTERM_SOURCE})
    file(GLOB vt "$ENV{VTERM_SOURCE}/src/*.c")
    add_library(vterm STATIC ${vt})
    target_include_directories(vterm PUBLIC "$ENV{VTERM_SOURCE}/include")
else()
    pkg_check_modules(VTERM REQUIRED IMPORTED_TARGET vterm>=0.3)
    add_library(vterm ALIAS PkgConfig::VTERM)
endif()
set(PLACV_BUILD_TESTS OFF CACHE BOOL "")
set(PLACV_BUILD_EXAMPLES OFF CACHE BOOL "")
add_subdirectory("${PLACV_SOURCE}" placv)
target_include_directories(apps-test PRIVATE ${src} linux-desktop/compositor ${ARCHIVE_INCLUDE})
target_link_libraries(apps-test PRIVATE Qt6::Quick Qt6::Test Qt6::DBus Qt6::Network PkgConfig::GIO ${ARCHIVE_LIB} vterm Qt6::Concurrent png exif webpdemux webpmux webp placv::placv)
EOF
cp "$root/distro/tests/plaos-apps.cpp" .
cmake -S . -B build -G Ninja -DPLACV_SOURCE="$root/3rdparty/placv"
cmake --build build --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-4}"
export HOME="$work/home" XDG_CONFIG_HOME="$work/home/.config" XDG_DATA_HOME="$work/home/.local/share"
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software
mkdir -p "$XDG_CONFIG_HOME" "$HOME/我的 图片"
echo 'XDG_PICTURES_DIR="$HOME/我的 图片"' > "$XDG_CONFIG_HOME/user-dirs.dirs"
unset MACOS_FINDER_ROOT

python3 - <<'FIXTURE'
from zipfile import ZipFile
import struct
import zlib

# Independent sparse GeoTIFF fixture. Only the tile containing the 2x2 ROI is present.
width, height, edge = 320000, 240000, 256
across = width // edge
count = across * ((height + edge - 1) // edge)
x, y = 301345, 220678
tile = bytearray(edge * edge * 2)
for dy, pair in enumerate(((0, 15000), (32000, 65535))):
    struct.pack_into("<HH", tile, ((y % edge + dy) * edge + x % edge) * 2, *pair)
pixels = zlib.compress(tile)
block = (y // edge) * across + x // edge
matrix = (0.5, 0.1, 0, 300000, 0.2, -0.5, 0, 4000000, 0, 0, 1, 0, 0, 0, 0, 1)
tags = [(256, 4, 1, width), (257, 4, 1, height), (258, 3, 1, 16), (259, 3, 1, 8),
        (262, 3, 1, 1), (277, 3, 1, 1), (322, 4, 1, edge), (323, 4, 1, edge),
        (324, 16, count, 512), (325, 16, count, 512 + count * 8),
        (34264, 12, 16, 320), (34735, 3, 8, 448), (42113, 2, 2, 48)]
with open("sparse.tif", "wb") as f:
    f.write(struct.pack("<2sHHHQQ", b"II", 43, 8, 0, 16, len(tags)))
    for tag in tags:
        f.write(struct.pack("<HHQQ", *tag))
    f.write(bytes(8))
    f.seek(320)
    f.write(struct.pack("<16d8H", *matrix, 1, 1, 0, 1, 3072, 0, 1, 32650))
    for table, value in enumerate((512 + 16 * count, len(pixels))):
        f.seek(512 + 8 * (table * count + block))
        f.write(struct.pack("<Q", value))
    f.seek(512 + 16 * count)
    f.write(pixels)

with ZipFile("home/escape.zip", "w") as z:
    z.writestr("../outside", b"unsafe")
FIXTURE
PLANUX_ISOLATED_CHOOSER_TEST=1 timeout 90 dbus-run-session -- xvfb-run -a -s '-screen 0 1440x900x24' build/apps-test
