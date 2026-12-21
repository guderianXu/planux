#!/usr/bin/env bash
# Standalone pixel regression. Use the Vulkan-enabled target Qt, not host Qt.
set -euo pipefail
for arg in "$@"; do
    case "$arg" in
        --profile) ;;
        --sync-validation)
            export VK_LAYER_ENABLES="${VK_LAYER_ENABLES:+$VK_LAYER_ENABLES,}VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT" ;;
        *) echo "usage: $0 [--profile] [--sync-validation]" >&2; exit 2 ;;
    esac
done
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tools/desktop-paths.sh"
pkg="$root/distro/package/planux-desktop-preview"
build=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output
host=$build/host
stage=$(realpath "$build/staging")
inc=$stage/usr/include
cxx=$host/bin/x86_64-buildroot-linux-gnu-g++
if [[ ! -x $cxx || ! -d $inc/QtQuick/6.12.0 ]] ||
   ! grep -q '^#define QT_FEATURE_vulkan 1' "$inc/QtGui/qtgui-config.h"; then
    echo 'A cached x86_64 glibc toolchain with Vulkan-enabled Qt 6.12.0 is required' >&2
    exit 1
fi
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
python3 "$root/distro/tests/plaos-qt-vulkan.py" "$build" "$work/qtgui"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9]*.patch; do
    patch --forward --batch --fuzz=0 -s -p1 < "$patch"
done
for ext in vert frag; do
    "$host/bin/qsb" -b -o "video.$ext.qsb" "linux-desktop/compositor/shaders/video.$ext"
done
echo '<RCC><qresource prefix="/shaders"><file>video.vert.qsb</file><file>video.frag.qsb</file></qresource></RCC>' > video.qrc
"$host/libexec/rcc" video.qrc -o video-resources.cpp
flags=(-std=c++20 -O2 -fPIC -Ilinux-desktop/compositor)
for mod in QtCore QtGui QtQml QtQmlModels QtQuick QtNetwork QtQmlIntegration; do
    flags+=("-I$inc/$mod" "-I$inc/$mod/6.12.0" "-I$inc/$mod/6.12.0/$mod")
done
"$cxx" "${flags[@]}" "$root/distro/tests/vulkan-damage.cpp" "$root/distro/tests/direct-scanout.cpp" video-resources.cpp -o damage \
    -lQt6Quick -lQt6Qml -lQt6Gui -lQt6Core -lvulkan -pthread
export QT_QPA_PLATFORM=wayland QT_PLUGIN_PATH="$stage/usr/lib/qt6/plugins"
export QT_SCALE_FACTOR=1 QT_ENABLE_HIGHDPI_SCALING=0
if [[ -S /mnt/wslg/runtime-dir/wayland-0 && ! -S ${XDG_RUNTIME_DIR:-}/${WAYLAND_DISPLAY:-wayland-0} && ${WAYLAND_DISPLAY:-} != /* ]]; then
    export WAYLAND_DISPLAY=/mnt/wslg/runtime-dir/wayland-0
fi
if [[ -z ${VK_DRIVER_FILES:-} && -z ${VK_ICD_FILENAMES:-} && -f /usr/share/vulkan/icd.d/lvp_icd.json ]]; then
    export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
fi
libs=$work/qtgui:$stage/lib:$stage/usr/lib:${LD_LIBRARY_PATH:+$LD_LIBRARY_PATH:}/usr/lib/x86_64-linux-gnu
timeout 60 "$stage/lib/ld-linux-x86-64.so.2" --library-path "$libs" ./damage "$@" 2>&1 | tee output
if grep -Eq 'Validation Error|VUID-|ERROR / SPEC|SYNC-HAZARD' output; then exit 1; fi
