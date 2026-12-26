#!/usr/bin/env bash
# Test Qt scheduling with no KMS device, window system or image build.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/3rdparty/plaos/linux-desktop/compositor"
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
c++ -std=c++17 -O2 -fPIC -I"$pkg" "$root/distro/tests/plaos-queues.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o queues
./queues
bash "$root/distro/tests/plaos-source.sh"
cp "$root/distro/tests/vulkan-pacing.cpp" .
plaos_host_moc vulkan-pacing.cpp -o vulkan-pacing.moc
modes=(after)
if [[ -n ${PLAOS_PACING_BASELINE:-} ]]; then
    # Optional historical comparator. The production code below is always
    # included directly from the same file as the full renderer.
    test -r "$PLAOS_PACING_BASELINE"
    sed -n -E '/^void CompositorVulkanRenderer::(markDirty|requestFrame|frameAvailableThunk)\(/,/^}/p' \
        "$PLAOS_PACING_BASELINE" > baseline.inc
    modes=(before after)
fi
for mode in "${modes[@]}"; do
    flags=()
    if [[ $mode == before ]]; then flags=(-DTEST_before); fi
    c++ -std=c++17 -O2 -fPIC -Ilinux-desktop/native-session "${flags[@]}" vulkan-pacing.cpp \
        $(pkg-config --cflags --libs Qt6Core) -o pacing
    timeout 10 ./pacing "$mode"
done
