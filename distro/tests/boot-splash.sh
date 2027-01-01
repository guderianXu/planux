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

# Run the real output loop against padded, offset framebuffer files, never the host VT.
sed -e 's@/dev/tty1@tty1@g; s@/sys/class/graphics@graphics@g; s@"/dev/"@"./"@g' \
    -e 's@/usr/share/planux/boot-mark.svg@mark.svg@g' "$pkg/boot-splash.cpp" > "$tmp/output.cpp"
g++ "${flags[@]}" "$tmp/output.cpp" "$root/distro/tests/boot-output.cpp" "$tmp/scene.o" \
    -Wl,--wrap=ioctl $(pkg-config --cflags --libs Qt6Svg) -o "$tmp/output"
cd "$tmp"
python3 - <<'PY'
import subprocess
import time
from pathlib import Path

def await_frame(path):
    end = time.monotonic() + 4
    while time.monotonic() < end:
        frame = path.read_bytes()
        if frame[-20:-16] != b"!!!!" and frame[:4] != b"!!!!":
            for y in range(480):
                row = frame[y * 3216:(y + 1) * 3216]
                assert row[3200:] == b"!" * 16
                assert row[3:3200:4] == b"\xff" * 800
            return
        time.sleep(.02)
    raise AssertionError(f"{path} not fully repainted")

tty = Path("tty1")
tty.touch()
fb = Path("fb0")
old = b"!" * (3216 * 480)
fb.write_bytes(old)
Path("graphics/fb0").mkdir(parents=True)
Path("inactive").touch()
subprocess.run(["./output"], check=True, timeout=3)
assert not tty.read_bytes() and fb.read_bytes() == old
Path("inactive").unlink()
with subprocess.Popen(["./output"]) as child:
    try:
        await_frame(fb)
        assert tty.read_bytes() == b"G"
        # Simulate a modeset wiping a corner outside all animated damage.
        with fb.open("r+b") as file:
            file.write(b"!!!!")
        await_frame(fb)
        other = Path("fb1")
        other.write_bytes(old)
        Path("graphics/fb1").mkdir()
        await_frame(other)
    finally:
        child.terminate()
        assert child.wait(timeout=3) == 0
assert tty.read_bytes() == b"G\x1b[2J\x1b[HT"
PY
echo 'VT ownership, full coverage, scanout recovery, second framebuffer and SIGTERM cleanup passed'

# Exercise the launcher's actual cleanup paths without starting udev or a compositor.
launcher=$root/distro/board/x86_64/overlay-desktop/usr/bin/desktop-preview
sed -n '/^if \[ ! -S \/run\/udev\/control \]/,/^fi$/p' "$launcher" |
    sed "s@/usr/libexec/@$tmp/@g; s@/run/udev/control@$tmp/control@g; s@/run/planux-boot.log@$tmp/boot.log@g; s@/etc/planux-wifi@$tmp/no-wifi@g;
         s@/sys/module/snd_hda_intel/parameters/power_save@$tmp/hda@g; s@/proc/cmdline@$tmp/cmdline@g;
         s@/sys/module/nvidia_drm@$tmp/drm@g" > "$tmp/launch"
export PATH="$tmp:$PATH"
cat > planux-boot-splash <<'EOF'
#!/bin/dash
echo $$ > playing
exec sleep 15
EOF
cat > planux-nvidia-init <<'EOF'
#!/bin/dash
echo device-start
echo device-warning >&2
if [ "$EXPECT_SPLASH" = yes ]; then
    for i in 1 2 3 4 5; do
        [ ! -s playing ] || break
        sleep .02
    done
    [ -s playing ] && kill -0 "$(cat playing)" && touch concurrent
fi
exit 0
EOF
printf '%s\n' 'echo network-start >&2' > planux-wired
mkdir drm
cat > planux-gpu-recover <<'EOF'
#!/bin/dash
[ "$1" = --boot ] || exit 2
if [ -s playing ] && kill -0 "$(cat playing)" 2>/dev/null; then exit 3; fi
echo checked >> recovery
exit "${RECOVERY_STATUS:-0}"
EOF
printf '%s\n' '#!/bin/dash' 'exit "${UDEV_STATUS:-0}"' > udevadm
printf '%s\n' '#!/bin/dash' 'exit 0' > udevd
chmod +x planux-* udevadm udevd
check_launch() {
    rm -f playing concurrent boot.log recovery
    local result=0
    EXPECT_SPLASH="$2" UDEV_STATUS="$3" timeout 3 dash -eu launch "$1" >console 2>&1 || result=$?
    [[ $result == "$4" ]]
    if [[ ! -S control ]]; then
        [[ ! -s console ]]
        grep -qx device-start boot.log
        grep -qx device-warning boot.log
        if [[ $result == 0 ]]; then grep -qx network-start boot.log; fi
    fi
    if [[ $2 == yes ]]; then
        [[ -f concurrent ]] && ! kill -0 "$(cat playing)" 2>/dev/null || return 1
    else
        [[ ! -e playing ]]
    fi
    if [[ ! -S control && $3 == 0 && -d drm ]]; then
        [[ $(cat recovery) == checked ]]
    else
        [[ ! -e recovery ]]
    fi
}
echo 0 > hda
: > cmdline
check_launch plaos yes 0 0
grep -qx 10 hda
echo 0 > hda
echo 'quiet snd_hda_intel.power_save=0' > cmdline
check_launch plaos yes 0 0
grep -qx 0 hda
: > cmdline
echo 30 > hda
check_launch plaos yes 0 0
grep -qx 30 hda
check_launch plaos yes 7 7
RECOVERY_STATUS=1 check_launch plaos yes 0 0
grep -q 'NVIDIA recovery incomplete' boot.log
rmdir drm
check_launch plaos yes 0 0
mkdir drm
python3 -c 'import socket; socket.socket(socket.AF_UNIX).bind("control")'
check_launch plaos no 7 0
rm control planux-boot-splash
check_launch plaos no 0 0
echo 'Concurrent launch, cleanup on failure, logout and missing splash checks passed'
