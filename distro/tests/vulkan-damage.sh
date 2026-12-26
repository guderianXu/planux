#!/usr/bin/env bash
# Exercise the installed or staged Vulkan renderer without rebuilding Qt.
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
source "$root/distro/tests/plaos-vulkan-sdk.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
bash "$root/distro/tests/plaos-source.sh"
for ext in vert frag; do
    "$qsb" -b -o "video.$ext.qsb" "linux-desktop/compositor/shaders/video.$ext"
done
echo '<RCC><qresource prefix="/shaders"><file>video.vert.qsb</file><file>video.frag.qsb</file></qresource></RCC>' > video.qrc
"$rcc" video.qrc -o video-resources.cpp
flags+=(-Ilinux-desktop/compositor)
"$cxx" "${flags[@]}" "$root/distro/tests/vulkan-damage.cpp" "$root/distro/tests/direct-scanout.cpp" video-resources.cpp -o damage \
    -lQt6Quick -lQt6Qml -lQt6Gui -lQt6Core -lvulkan -pthread
export QT_QPA_PLATFORM=wayland
export QT_SCALE_FACTOR=1 QT_ENABLE_HIGHDPI_SCALING=0
if [[ -S /mnt/wslg/runtime-dir/wayland-0 && ! -S ${XDG_RUNTIME_DIR:-}/${WAYLAND_DISPLAY:-wayland-0} && ${WAYLAND_DISPLAY:-} != /* ]]; then
    export WAYLAND_DISPLAY=/mnt/wslg/runtime-dir/wayland-0
fi
if [[ -z ${VK_DRIVER_FILES:-} && -z ${VK_ICD_FILENAMES:-} && -f /usr/share/vulkan/icd.d/lvp_icd.json ]]; then
    export VK_DRIVER_FILES=/usr/share/vulkan/icd.d/lvp_icd.json
fi
timeout 60 "${qt_exec[@]}" ./damage "$@" 2>&1 | tee output
if grep -Eq 'Validation Error|VUID-|ERROR / SPEC|SYNC-HAZARD' output; then exit 1; fi
