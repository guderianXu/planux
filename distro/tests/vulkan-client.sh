#!/usr/bin/env bash
# Run the patched client's Vulkan ownership code without a compositor or image build.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9]*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
native=linux-desktop/native-session
"${CXX:-c++}" -std=c++17 -O2 -fPIC -I"$native" -Ilinux-desktop/compositor \
    "$root/distro/tests/vulkan-client.cpp" "$native/vulkan_dmabuf_import.cpp" \
    -Wl,--wrap=vkAllocateCommandBuffers,--wrap=vkCreateFence \
    $(pkg-config --cflags --libs Qt6Core gbm vulkan libdrm) -o test-client
timeout 45 ./test-client 2>&1 | tee output
if grep -Eq 'Validation Error|VUID-|ERROR / SPEC|SYNC-HAZARD' output; then exit 1; fi
