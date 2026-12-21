#!/usr/bin/env bash
# Exercise the actual native allocator on Qt 6.12.0 with synthetic KMS flips.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
native=linux-desktop/native-session
for patch in "$pkg"/[0-9]*.patch; do
    if [[ $patch == */0036-vulkan-fence-wakeup.patch ]]; then
        cp "$native/vulkan_output_platform.cpp" "$native/before.cpp"
    fi
    patch --forward --batch --fuzz=0 -s -p1 < "$patch"
done
cp "$pkg"/{native_lock.h,display_layout.h} "$native/"
cp "$pkg/lock-pam.h" linux-desktop/
pkg-config --exact-version=6.12.0 Qt6Core Qt6Gui Qt6DBus || {
    echo "Native tests require Qt 6.12.0. Set PLANUX_QT_HOST to its host prefix." >&2; exit 1;
}
inc=$(pkg-config --variable=includedir Qt6Core)
# Buildroot host Qt omits the optional QPA Vulkan wrapper. This harness uses
# libvulkan directly, and the corresponding declaration is already guarded.
if grep -q '^#define QT_FEATURE_vulkan -1' "$inc/QtGui/qtgui-config.h"; then
    sed -i '/^#include <qpa\/qplatformvulkaninstance.h>$/d' "$native/platform_integration.h"
fi
flags=(-std=c++20 -O2 -fPIC -ffunction-sections -fdata-sections -DPLANUX_SEATD
       -I"$native" -Ilinux-desktop -Ilinux-desktop/src)
for mod in QtGui QtCore; do flags+=("-I$inc/$mod/6.12.0" "-I$inc/$mod/6.12.0/$mod"); done
for header in gbm.h libinput.h libudev.h libseat.h; do
    [[ -f /usr/include/$header ]] && continue
    for stage in "$cache/$desktop_output/staging" "$cache/output-desktop/staging"; do
        if [[ -f $stage/usr/include/$header ]]; then cp "$stage/usr/include/$header" .; break; fi
    done
done
for mode in before after; do
    c++ "${flags[@]}" -I. -D"TEST_$mode" "$root/distro/tests/vulkan-fence.cpp" \
        "$native/vulkan_dmabuf_import.cpp" -Wl,--gc-sections,--wrap=vkWaitForFences \
        $(pkg-config --cflags --libs Qt6Core Qt6Gui Qt6DBus libdrm vulkan) \
        -l:libgbm.so.1 -pthread -o "test-$mode"
    timeout 20 "./test-$mode" 2>&1 | tee "$mode.log"
    if grep -Eq 'Validation Error|VUID-|ERROR / SPEC' "$mode.log"; then exit 1; fi
done
