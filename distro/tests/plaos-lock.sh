#!/usr/bin/env bash
# Exercise the actual packaged lock controller and DRM verification without a
# system image, GPU, root privileges or changes to host authentication.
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
native=linux-desktop/native-session
cp "$pkg"/native_lock.{h,cpp} "$native/"
cp "$pkg/lock-pam.h" linux-desktop/
export XDG_RUNTIME_DIR="$tmp/run" PLANUX_DESKTOP=plaos
mkdir -m 700 "$XDG_RUNTIME_DIR"
for file in native_lock.cpp lock-native.c lock-session; do
    sed -e "s@/run/planux-session@$XDG_RUNTIME_DIR@g" \
        -e "s@/etc/planux-lock-enabled@$tmp/enabled@g" \
        -e "s@/usr/libexec/planux-lock-native@$tmp/request@g" "$pkg/$file" > "$native/$file"
done
if [[ ! -f /usr/include/security/pam_appl.h ]]; then
    cp -r "$cache/$desktop_output/staging/usr/include/security" .
fi
gcc -std=c11 -Wall -Wextra -Werror -ffunction-sections -Wl,--gc-sections \
    -Wl,--wrap=getgrnam -Wl,--wrap=getpwuid -Wl,--wrap=lstat -Wl,--wrap=stat \
    "$root/distro/tests/plaos-lock-power.c" -o power
./power
echo 'Power daemon peer checks for Plaos passed'
gcc -std=c11 -Wall -Wextra -Werror "$native/lock-native.c" -o request
g++ -std=c++17 -Wall -Wextra -Werror -I. -I"$native" "$native/native_lock.cpp" \
    "$root/distro/tests/plaos-lock.cpp" $(pkg-config --cflags --libs Qt6Core) -o lock
./lock
echo 'PAM conversation, account checks, cancellation, seat changes and sleep lease passed'

g++ -std=c++17 -Wall -Wextra -Werror -I"$pkg" "$root/distro/tests/plaos-lock-visual.cpp" \
    $(pkg-config --cflags --libs Qt6Gui) -o lock-visual
QT_QPA_PLATFORM=offscreen ./lock-visual "$pkg/assets/wallpapers/tide-moon.png" "$@"
echo 'Lock wallpaper, rotation, password redraw and fallback passed'

# Reuse the upstream card and wrapper definitions without its platest runner.
sed -e '/#include <platest/d' -e '/^void expectRejected/,/^}/d' -e '/^PT_TEST/,$d' \
    "$native/tests/test_drm_scanout_blackout.cpp" > "$native/tests/fake-card.h"
mapfile -t wrappers < <(grep -oE '__wrap_drm[A-Za-z0-9_]+' "$native/tests/fake-card.h" | sed 's/^__wrap_/-Wl,--wrap=/')
g++ -std=c++17 -Wall -Wextra -I"$native/tests" "$native/drm_scanout_blackout.cpp" \
    "$root/distro/tests/plaos-lock-drm.cpp" "${wrappers[@]}" \
    $(pkg-config --cflags --libs Qt6Core libdrm) -o scanout
./scanout
echo 'KMS lock framebuffer, spare outputs, overlay planes and master checks passed'
