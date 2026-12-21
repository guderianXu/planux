#!/usr/bin/env bash
# Use the cached target Qt and the host Vulkan ICD. No KMS or image build.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
p=$root/distro/package/planux-desktop-preview
source "$root/distro/tools/desktop-paths.sh"
build=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output
host=$build/host
stage=$(realpath "$build/staging")
t=$(mktemp -d)
trap 'rm -rf -- "$t"' EXIT
cd "$t"
python3 "$root/distro/tests/plaos-qt-vulkan.py" "$build" "$t/qtgui"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$p"/[0-9]*.patch; do patch --batch --fuzz=0 -s -p1 < "$patch"; done
cd linux-desktop/compositor
cp "$p"/{output_workers.h,output_device.h,output_queue.h,output_scene.h,output_view.h,output_bindings.h} .
for ext in vert frag; do
    "$host/bin/qsb" -o "output-color.$ext.qsb" "shaders/output-color.$ext"
done
echo '<RCC><qresource prefix="/shaders"><file>output-color.vert.qsb</file><file>output-color.frag.qsb</file></qresource></RCC>' > test.qrc
"$host/libexec/rcc" test.qrc -o qrc.cpp
flags=(-std=c++20 -O2 -fPIC -I.)
for mod in QtCore QtGui QtQml QtQmlModels QtQuick QtNetwork QtQmlIntegration; do
    inc=$stage/usr/include/$mod
    flags+=("-I$inc" "-I$inc/6.12.0" "-I$inc/6.12.0/$mod")
done
"$host/bin/x86_64-buildroot-linux-gnu-g++" "${flags[@]}" "$root/distro/tests/plaos-scenes.cpp" \
    output_color_pass.cpp qrc.cpp -o scenes -lQt6Quick -lQt6Qml -lQt6Gui -lQt6Core -lvulkan -pthread
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-wayland} QT_PLUGIN_PATH="$stage/usr/lib/qt6/plugins"
export QML_IMPORT_PATH="$stage/usr/lib/qt6/qml"
libs=$t/qtgui:$stage/lib:$stage/usr/lib:${LD_LIBRARY_PATH:+$LD_LIBRARY_PATH:}/usr/lib/x86_64-linux-gnu
timeout 45 "$stage/lib/ld-linux-x86-64.so.2" --library-path "$libs" ./scenes 2>&1 | tee run.log
! grep -Eq 'Validation Error|VUID-|ERROR / SPEC|SYNC-HAZARD' run.log
