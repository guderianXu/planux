#!/usr/bin/env bash
# Use the packaged DRM code with fake seatd and KMS calls. No display or root required.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tools/desktop-paths.sh"
cache=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9]*.patch; do patch --batch --fuzz=0 -s -p1 < "$patch"; done
cd linux-desktop/native-session
cp "$pkg"/{display_layout.h,idle_refresh.h,display_group.cpp,seat_session.cpp} .
for h in libseat.h libudev.h; do
    if [[ ! -f /usr/include/$h ]]; then
        for stage in "$cache/$desktop_output/staging" "$cache/output-desktop/staging"; do
            if [[ -f $stage/usr/include/$h ]]; then cp "$stage/usr/include/$h" .; break; fi
        done
    fi
done
for h in logind_bridge drm_output; do
    "$(qmake6 -query QT_INSTALL_LIBEXECS)/moc" -DPLANUX_SEATD "$h.h" -o "moc_$h.cpp"
done
g++ -std=c++17 -fPIC -DPLANUX_SEATD -DPLANUX_TEST_DISPLAYS -I. -Wall -Wextra \
    -ffunction-sections -fdata-sections -Wl,--gc-sections \
    "$root"/distro/tests/plaos-{seat,displays}.cpp logind_bridge.cpp seat_session.cpp moc_*.cpp \
    drm_output.cpp drm_mode_selection.cpp damage_copy.cpp display_group.cpp \
    -Wl,--wrap=drmModeGetPlaneResources,--wrap=drmModeGetPlane \
    -Wl,--wrap=drmModeGetPropertyBlob \
    -Wl,--wrap=drmModeCreatePropertyBlob,--wrap=drmModeDestroyPropertyBlob \
    -Wl,--wrap=drmModePageFlip,--wrap=drmModeSetCrtc,--wrap=drmPrimeFDToHandle \
    -Wl,--wrap=drmModeAddFB2WithModifiers,--wrap=drmModeRmFB,--wrap=drmCloseBufferHandle \
    -Wl,--wrap=drmSetClientCap,--wrap=drmModeObjectGetProperties,--wrap=drmModeGetProperty,--wrap=drmModeAtomicCommit \
    $(pkg-config --cflags --libs Qt6Core Qt6DBus Qt6Gui libdrm) -o displays
./displays
echo 'Plaos dock memory, mixed-Hz flips, VRR readback, fallback, PRIME and layout passed'
