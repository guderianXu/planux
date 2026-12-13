#!/usr/bin/env bash
# Offline UI and RPC contract check. Requires Qt Quick, Xvfb and xdotool.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
install -m755 "$src/tests/codex-desktop-peer.py" "$work/peer"
cmake -S "$src/package/planux-codex-desktop" -B "$work/build" \
    -DCODEX_PROGRAM="$work/peer" -DPLAOS_MCP_PROGRAM="$work/peer"
cmake --build "$work/build" --parallel 4
c++ -std=c++17 -fPIC "$src/tests/codex-image-source.cpp" -o "$work/image-source" $(pkg-config --cflags --libs Qt6Gui)
mkdir -m700 "$work/home" "$work/run"
cd "$work"
export HOME="$work/home" XDG_RUNTIME_DIR="$work/run" QT_QUICK_BACKEND=software QT_QPA_PLATFORM=xcb
export CODEX_HOME="$HOME/.codex"
mkdir -m700 "$CODEX_HOME"
echo original > "$CODEX_HOME/auth.json"
unset XDG_CONFIG_HOME WAYLAND_DISPLAY
export GSETTINGS_BACKEND=keyfile
xvfb-run -a -s "-screen 0 1024x768x24" bash -eu <<'EOF'
./build/planux-codex >gui.log 2>&1 &
pid=$!
trap 'kill "$pid" 2>/dev/null || true; wait "$pid" || true; cat gui.log' EXIT
expect() {
    for n in {1..80}; do
        if test -e "$HOME/$1"; then sleep .2; return 0; fi
        sleep .05
    done
    echo "No event: $1" >&2
    return 1
}
expect connected
expect quota
xdotool windowfocus "$(xdotool search --onlyvisible --class 'Planux Codex' | tail -1)"
# The login prompt, its URL and the device code copy independently.
xdotool key ctrl+comma
sleep .2
xdotool mousemove 420 326 click 1
expect login-pending
xdotool mousemove 287 285 mousedown 1
sleep .1
xdotool mousemove 720 285
sleep .15
xdotool mouseup 1 key ctrl+c
./image-source --expect-text '在浏览器打开 https://example.invalid/device，输入以下设备码。'
xdotool mousemove 432 366 click 1
./image-source --expect-text 'https://example.invalid/device'
xdotool mousemove 345 323 click 1
./image-source --expect-text 'TEST-CODE'
xdotool mousemove 524 367 click 1
expect login-canceled
# A device code in the clipboard is not JSON and must not replace the login.
xdotool mousemove 420 390 click 1
sleep .2
xdotool key ctrl+v
sleep .2
test ! -e "$HOME/checked-login"
./image-source --login-fixture &
clipboard_pid=$!
sleep .3
xdotool mousemove 470 345 click 1
sleep .2
xdotool key Escape
sleep .2
xdotool mousemove 420 390 click 1
sleep .2
xdotool mousemove 320 438 click 1
sleep .2
test ! -e "$HOME/checked-login"
test "$(cat "$CODEX_HOME/auth.json")" = original
xdotool key ctrl+v
sleep .3
# Confirm the snapshot even if the clipboard owner is gone.
kill "$clipboard_pid"
wait "$clipboard_pid" || true
xdotool mousemove 320 438 click 1
expect checked-login
python3 - <<'PY'
import json, os
from pathlib import Path
path = Path(os.environ["CODEX_HOME"]) / "auth.json"
assert json.loads(path.read_text()) == {"OPENAI_API_KEY": "offline-paste-fixture"}
assert path.stat().st_mode & 0o777 == 0o600
assert not list(path.parent.glob(".import-*"))
PY
if grep -q 'offline-paste-fixture' gui.log; then exit 1; fi
sleep .4
# Switch between settings sections and save a local provider without logging in.
xdotool mousemove 89 220 click 1
sleep .2
xdotool mousemove 356 422 click 1
sleep .2
xdotool type 'test-model:3b'
xdotool mousemove 300 544 click 1
expect '.config/Planux/Planux Codex/providers.json'
python3 - <<'PY'
import json
from pathlib import Path
entries = json.loads((Path.home() / ".config/Planux/Planux Codex/providers.json").read_text())
assert [s["models"] for s in entries.values()] == [["test-model:3b"]]
PY
xdotool key Escape
sleep .2
./image-source &
source_pid=$!
expect b.jpg
xdotool mousemove 520 380 click 1 key ctrl+v
sleep .2
xdotool mousemove 60 580 mousedown 1
sleep .15
for x in 95 140 240 280 365 454 550; do
    xdotool mousemove "$x" 300
    sleep .08
done
sleep .2
xdotool mouseup 1
sleep .3
kill "$source_pid"
wait "$source_pid" || true
# Browse the pasted and dropped images, then remove the middle PNG.
xdotool mousemove 310 355 click 1 key Right
sleep .25
# The preview shares the window with the composer. Arrow keys should edit
# the draft once focus returns to the left column.
xdotool mousemove 155 412 click 1 type draft
xdotool key Left BackSpace ctrl+a ctrl+c
./image-source --expect-text drat
xdotool key BackSpace Escape
sleep .15
xdotool mousemove 422 329 click 1
sleep .15
xdotool mousemove 520 414 click 1 type test
xdotool key Return
expect turn1
xdotool mousemove 556 414 click 1
expect declined
xdotool mousemove 390 389 click 1 type status
xdotool mousemove 646 441 click 1
expect answered
expect paged
# Right-click a chat without switching to it. Rename, archive and restore it.
xdotool mousemove 80 235 click 3
sleep .2
xdotool mousemove 124 290 click 1
sleep .3
xdotool key ctrl+a
xdotool type Lab
xdotool key Return
expect renamed
xdotool mousemove 80 235 click 3
sleep .2
xdotool mousemove 124 327 click 1
expect archived
xdotool mousemove 64 636 click 1
sleep .3
xdotool mousemove 206 208 click 1
expect restored
xdotool mousemove 43 162 click 1
sleep .2
# Find the older project by directory, then reopen the first project after folding it.
xdotool key ctrl+k
xdotool type archive
sleep .2
xdotool mousemove 93 236 click 1
expect opened-archive
xdotool key ctrl+k ctrl+a BackSpace
sleep .2
xdotool mousemove 93 202 click 1
sleep .15
xdotool mousemove 93 202 click 1
sleep .15
xdotool mousemove 93 236 click 1
expect resumed
# A collapsed Loader must not retain any space above the following message.
capture_feed() {
    xdotool mousemove 225 500
    sleep .25
    ./image-source --feed "$1.png"
}
# Scroll above the generated image to the activity group at the top.
xdotool mousemove 740 275 click --repeat 12 --delay 30 4
sleep .45
capture_feed folded
xdotool mousemove 325 171 click 1
capture_feed expanded
! cmp -s folded.png expanded.png || exit 1
xdotool mousemove 355 213 click 1
capture_feed details
! cmp -s expanded.png details.png || exit 1
xdotool mousemove 355 213 click 1
capture_feed closed
cmp expanded.png closed.png
xdotool mousemove 325 171 click 1
capture_feed refolded
cmp folded.png refolded.png
xdotool mousemove 536 598 click 1 type test
xdotool key shift+Return
xdotool type line2
xdotool key KP_Enter
expect turn2
xdotool key ctrl+period
expect interrupted
xdotool key ctrl+n ctrl+comma
sleep .25
xdotool mousemove 83 352 click 1
sleep .25
xdotool mousemove 888 219 click 1
sleep .3
./image-source --expect-bg '#191b20'
xdotool mousemove 874 454 click 1 key ctrl+a
xdotool type '#142120'
xdotool key Return
sleep .25
./image-source --expect-bg '#142120'
xdotool key ctrl+w
wait "$pid"
# The client checks Wayland availability, while Qt stays on the private X server.
export WAYLAND_DISPLAY=test-desktop
./build/planux-codex >>gui.log 2>&1 &
pid=$!
expect control-on
expect skill-checked
sleep .3
./image-source --expect-bg '#142120'
xdotool windowfocus "$(xdotool search --onlyvisible --class 'Planux Codex' | tail -1)"
# Select high reasoning effort and enable Fast on the new conversation.
xdotool mousemove 760 442 click 1
sleep .2
xdotool mousemove 782 394 click 1
sleep .2
xdotool mousemove 851 442 click 1
# Choosing a slash command or skill with Enter must not send the draft.
xdotool mousemove 520 380 click 1 type '/permissions'
xdotool key Return
sleep .3
xdotool mousemove 360 318 click 1
sleep .2
xdotool mousemove 520 380 click 1 type '$plao'
sleep .2
xdotool key Return
sleep .2
xdotool type test
xdotool key Return
expect skill-sent
xdotool key ctrl+n
xdotool mousemove 910 24 click 1
sleep .3
xdotool mousemove 300 319 click 1
expect control-off
xdotool key ctrl+w
wait "$pid"
rm "$HOME/control-off"
./build/planux-codex >>gui.log 2>&1 &
pid=$!
expect control-off
xdotool windowfocus "$(xdotool search --onlyvisible --class 'Planux Codex' | tail -1)"
xdotool key ctrl+comma
sleep .2
xdotool mousemove 83 352 click 1
sleep .25
xdotool mousemove 870 677 click 1
sleep .3
./image-source --expect-bg '#ffffff'
# Test live Plaos changes in the private home, never in the user's session.
if command -v gsettings >/dev/null && gsettings list-schemas | grep -Fx org.gnome.desktop.interface; then
    gsettings set org.gnome.desktop.interface color-scheme prefer-dark
    sleep .55
    ./image-source --expect-bg '#191b20'
    gsettings set org.gnome.desktop.interface color-scheme prefer-light
    sleep .55
    ./image-source --expect-bg '#ffffff'
fi
# All elevated access in this test is handled by the offline peer.
xdotool key Escape
sleep .25
xdotool mousemove 368 442 click 1
sleep .2
xdotool mousemove 360 380 click 1
sleep .25
xdotool mousemove 429 397 click 1
sleep .2
xdotool mousemove 490 375 click 1 type full-access-test
xdotool key Return
expect full-access
xdotool key ctrl+n
sleep .3
xdotool mousemove 490 375 click 1 type permission-test
xdotool key Return
sleep .4
xdotool mousemove 642 428 click 1
expect permission-sent
xdotool key ctrl+w
wait "$pid"
trap - EXIT
EOF
if grep -E 'Error|Warning|is not defined|Binding loop|Unable to assign|Final member|is not a function' gui.log; then exit 1; fi
echo 'Codex desktop host tests passed'
