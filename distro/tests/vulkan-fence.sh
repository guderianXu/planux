#!/usr/bin/env bash
# Exercise the actual native allocator on Qt 6.12.0 with synthetic KMS flips.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
bash "$root/distro/tests/plaos-source.sh"
native=linux-desktop/native-session
pkg-config --exact-version=6.12.0 Qt6Core Qt6Gui Qt6DBus || {
    echo "Native tests require Qt 6.12.0. Set PLANUX_QT_HOST to its host prefix." >&2; exit 1;
}
inc=$(pkg-config --variable=includedir Qt6Core)
flags=(-std=c++20 -O2 -fPIC -ffunction-sections -fdata-sections -DPLANUX_SEATD
       -I"$native" -Ilinux-desktop -Ilinux-desktop/src)
for mod in QtGui QtCore; do flags+=("-I$inc/$mod/6.12.0" "-I$inc/$mod/6.12.0/$mod"); done
for header in gbm.h libinput.h libudev.h libseat.h; do
    [[ -f /usr/include/$header ]] && continue
    for stage in "$cache/$desktop_output/staging" "$cache/output-desktop/staging"; do
        if [[ -f $stage/usr/include/$header ]]; then cp "$stage/usr/include/$header" .; break; fi
    done
done
modes=(after)
if [[ -n ${PLAOS_FENCE_BASELINE:-} ]]; then
    test -r "$PLAOS_FENCE_BASELINE"
    flags+=("-DPLAOS_FENCE_BASELINE=\"${PLAOS_FENCE_BASELINE}\"")
    modes=(before after)
fi
for mode in "${modes[@]}"; do
    c++ "${flags[@]}" -I. -D"TEST_$mode" "$root/distro/tests/vulkan-fence.cpp" \
        "$native/vulkan_dmabuf_import.cpp" -Wl,--gc-sections,--wrap=vkWaitForFences \
        $(pkg-config --cflags --libs Qt6Core Qt6Gui Qt6DBus libdrm vulkan) \
        -l:libgbm.so.1 -pthread -o "test-$mode"
    timeout 20 "./test-$mode" 2>&1 | tee "$mode.log"
    if grep -Eq 'Validation Error|VUID-|ERROR / SPEC' "$mode.log"; then exit 1; fi
done
