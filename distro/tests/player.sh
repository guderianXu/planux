#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
src="$root/distro/package/planux-player"
cmake -S "$src" -B "$work/build" -G Ninja -DPLAYER_TESTS=ON -DCMAKE_INSTALL_PREFIX=/usr
cmake --build "$work/build" -j 4
DESTDIR="$work/stage" cmake --install "$work/build"
test -x "$work/stage/usr/bin/planux-player"
test -x "$work/stage/usr/libexec/planux-player"
grep -Fxq 'Exec=/usr/bin/planux-player %F' "$work/stage/usr/share/applications/planux-player.desktop"
grep -Fxq 'video/mp4=planux-player.desktop;' "$work/stage/usr/share/applications/macoslinux-mimeapps.list"
grep -Fxq 'video/x-matroska=planux-player.desktop;' "$work/stage/usr/share/applications/macoslinux-mimeapps.list"
export HOME="$work/home" XDG_CONFIG_HOME="$work/config" XDG_CACHE_HOME="$work/cache"
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=xcb QT_QUICK_BACKEND=software
mkdir -p "$HOME"
cd "$work"
ffmpeg -loglevel error -f lavfi -i 'testsrc2=size=640x360:rate=24' \
    -f lavfi -i 'sine=frequency=440' -f lavfi -i 'sine=frequency=880' \
    -map 0:v -map 1:a -map 2:a -c:v mpeg4 -c:a aac -t 12 '片段 #1 100%.mp4'
ffmpeg -loglevel error -f lavfi -i 'color=blue:size=320x240:rate=24' -c:v mpeg4 -t 2 next.mkv
ffmpeg -loglevel error -f lavfi -i 'color=red:size=160x90:rate=5' -c:v mpeg4 -t 75 long.mkv
printf '1\n00:00:00,000 --> 00:00:10,000\nPlanux 字幕\n\n' > '测试 #1.srt'
printf 'invalid data\n' > broken.mp4
dbus-run-session -- timeout 60 xvfb-run -a -s '-screen 0 1440x900x24' build/player-check
