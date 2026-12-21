#!/usr/bin/env bash
# Test Qt scheduling with no KMS device, window system or image build.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
c++ -std=c++17 -O2 -fPIC -I"$pkg" "$root/distro/tests/plaos-queues.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o queues
./queues
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
renderer=linux-desktop/compositor/compositor_vulkan_renderer.cpp
for patch in "$pkg"/[0-9]*.patch; do
    if [[ $patch == */0034-vulkan-idle-scheduling.patch ]]; then cp "$renderer" before.cpp; fi
    patch --forward --batch --fuzz=0 -s -p1 < "$patch"
done
cp "$root/distro/tests/vulkan-pacing.cpp" .
cp "$pkg/output_schedule.h" linux-desktop/compositor/
plaos_host_moc vulkan-pacing.cpp -o vulkan-pacing.moc
for mode in before after; do
    source_file=$renderer
    if [[ $mode == before ]]; then source_file=before.cpp; fi
    # Link the production callback and scheduler into a QtCore-only receiver.
    sed -n -E '/^void CompositorVulkanRenderer::(markDirty|requestFrame|frameAvailableThunk)\(/,/^}/p' \
        "$source_file" > scheduling.inc
    c++ -std=c++17 -O2 -fPIC -Ilinux-desktop/native-session vulkan-pacing.cpp \
        $(pkg-config --cflags --libs Qt6Core) -o pacing
    timeout 10 ./pacing "$mode"
done
