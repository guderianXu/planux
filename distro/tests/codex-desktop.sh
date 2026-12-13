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
mkdir -m700 "$work/home" "$work/run"
cd "$work"
export HOME="$work/home" XDG_RUNTIME_DIR="$work/run" QT_QUICK_BACKEND=software QT_QPA_PLATFORM=xcb
unset XDG_CONFIG_HOME WAYLAND_DISPLAY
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
xdotool windowfocus "$(xdotool search --onlyvisible --class 'Planux Codex' | tail -1)"
# Switch between settings sections and save a local provider without logging in.
xdotool key ctrl+comma
sleep .2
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
xdotool mousemove 520 380 click 1 type test
xdotool key Return
expect turn1
xdotool mousemove 556 414 click 1
expect declined
xdotool mousemove 390 389 click 1 type status
xdotool mousemove 646 441 click 1
expect answered
xdotool mousemove 93 205 click 1
expect resumed
xdotool mousemove 536 598 click 1 type test
xdotool key Return
expect turn2
xdotool key ctrl+period
expect interrupted
xdotool key ctrl+n ctrl+w
wait "$pid"
# The client checks Wayland availability, while Qt stays on the private X server.
export WAYLAND_DISPLAY=test-desktop
./build/planux-codex >>gui.log 2>&1 &
pid=$!
expect control-on
expect skill-checked
xdotool windowfocus "$(xdotool search --onlyvisible --class 'Planux Codex' | tail -1)"
xdotool mousemove 520 380 click 1 type '$plaos-computer-use test'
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
xdotool windowfocus "$(xdotool search --onlyvisible --class 'Planux Codex' | tail -1)" key ctrl+w
wait "$pid"
trap - EXIT
EOF
if grep -E 'Error|Warning|is not defined|Binding loop|Unable to assign|Final member|is not a function' gui.log; then exit 1; fi
echo 'Codex desktop host tests passed'
