#!/usr/bin/env bash
# Host only. Optionally pass an output directory for six seconds of 1080p60 BMPs.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tests/plaos-qt-host.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
pkg=$root/distro/package/planux-greeter
intro=$root/distro/package/planux-desktop-preview/assets/moonveil/Moonveil-Intro.svg
python3 "$pkg/boot-mark.py" "$intro" "$tmp/mark.svg"
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -fPIC -I"$pkg")
g++ "${flags[@]}" $(pkg-config --cflags Qt6Svg) -c "$pkg/boot-scene.cpp" -o "$tmp/scene.o"
g++ "${flags[@]}" "$pkg/boot-splash.cpp" "$tmp/scene.o" $(pkg-config --cflags --libs Qt6Svg) -o "$tmp/splash"
g++ "${flags[@]}" "$root/distro/tests/boot-splash.cpp" "$tmp/scene.o" $(pkg-config --cflags --libs Qt6Svg) -o "$tmp/render"
if [[ $# == 1 ]]; then mkdir -p -- "$1"; fi
"$tmp/render" "$tmp/mark.svg" "$@"
echo 'Moonveil intro, loop, redraw and portrait/landscape checks passed'

# Exercise the launcher's actual cleanup paths without starting udev or a compositor.
launcher=$root/distro/board/x86_64/overlay-desktop/usr/bin/desktop-preview
sed -n '/^if \[ ! -S \/run\/udev\/control \]/,/^fi$/p' "$launcher" |
    sed "s@/usr/libexec/@$tmp/@g; s@/run/udev/control@$tmp/control@g" > "$tmp/launch"
cd "$tmp"
export PATH="$tmp:$PATH"
cat > planux-boot-splash <<'EOF'
#!/bin/dash
echo $$ > playing
exec sleep 15
EOF
cat > planux-nvidia-init <<'EOF'
#!/bin/dash
if [ "$EXPECT_SPLASH" = yes ]; then
    for i in 1 2 3 4 5; do
        [ ! -s playing ] || break
        sleep .02
    done
    [ -s playing ] && kill -0 "$(cat playing)" && touch concurrent
fi
exit 0
EOF
printf '%s\n' '#!/bin/dash' 'exit "${UDEV_STATUS:-0}"' > udevadm
ln -s /bin/true udevd
chmod +x planux-* udevadm
check_launch() {
    rm -f playing concurrent
    local result=0
    EXPECT_SPLASH="$2" UDEV_STATUS="$3" timeout 3 dash -eu launch "$1" || result=$?
    [[ $result == "$4" ]]
    if [[ $2 == yes ]]; then
        [[ -f concurrent ]] && ! kill -0 "$(cat playing)" 2>/dev/null || return 1
    else
        [[ ! -e playing ]]
    fi
}
check_launch plaos yes 0 0
check_launch sway yes 7 7
check_launch weston no 0 0
python3 -c 'import socket; socket.socket(socket.AF_UNIX).bind("control")'
check_launch plaos no 7 0
rm control planux-boot-splash
check_launch plaos no 0 0
echo 'Concurrent launch, cleanup on failure, logout and missing splash checks passed'
