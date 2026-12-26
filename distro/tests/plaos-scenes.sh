#!/usr/bin/env bash
# Use installed or staged Qt with the host Vulkan ICD. No KMS or image build.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tests/plaos-vulkan-sdk.sh"
t=$(mktemp -d)
trap 'rm -rf -- "$t"' EXIT
cd "$t"
bash "$root/distro/tests/plaos-source.sh"
cd linux-desktop/compositor
for ext in vert frag; do
    "$qsb" -o "output-color.$ext.qsb" "shaders/output-color.$ext"
done
echo '<RCC><qresource prefix="/shaders"><file>output-color.vert.qsb</file><file>output-color.frag.qsb</file></qresource></RCC>' > test.qrc
"$rcc" test.qrc -o qrc.cpp
flags+=(-I.)
"$cxx" "${flags[@]}" "$root/distro/tests/plaos-scenes.cpp" \
    output_color_pass.cpp qrc.cpp -o scenes -lQt6Quick -lQt6Qml -lQt6Gui -lQt6Core -lvulkan -pthread
export QT_QPA_PLATFORM=${QT_QPA_PLATFORM:-wayland}
timeout 45 "${qt_exec[@]}" ./scenes 2>&1 | tee run.log
! grep -Eq 'Validation Error|VUID-|ERROR / SPEC|SYNC-HAZARD' run.log
