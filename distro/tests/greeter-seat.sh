#!/usr/bin/env bash
# Test the real launcher's ownership ordering without a VT, PAM or device access.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir bin run
sed -e "s@^export PATH=.*@export PATH=$tmp/bin:\$PATH@" \
    -e "s@/usr/share/planux/install-kernel.efi@$tmp/install-kernel.efi@g" \
    -e "s@/run/@$tmp/run/@g; s@/usr/libexec/@$tmp/bin/@g" \
    "$src/package/planux-greeter/planux-greeter" > launch
# Retain the real bounded shutdown helper. No physical display discovery.
gcc -O2 -std=c11 -Wall -Wextra -Werror -I"$src/src" \
    "$src/package/planux-session/start-session.c" -o bin/planux-start-session
sed -n "/^stop_renderer()/,\$ { s@/usr/libexec/@$tmp/bin/@g; p; }" \
    "$src/board/x86_64/overlay-desktop/usr/libexec/planux-renderers" > bin/planux-renderers
echo 'display_ready() { return 1; }' >> bin/planux-renderers
cat > bin/install <<'EOF'
#!/bin/dash
[ "$*" = "-d -m 0700 -o plaos-display -g plaos-display $XDG_RUNTIME_DIR" ] || exit 4
mkdir -p "$XDG_RUNTIME_DIR"
EOF
cat > bin/seatd <<'EOF'
#!/usr/bin/env python3
import os, signal, socket, sys
from pathlib import Path
seat = Path(os.environ["SEATD_SOCK"])
display = Path(os.environ["XDG_RUNTIME_DIR"]) / "wayland-0"
is_seat = Path(sys.argv[0]).name == "seatd"
name = "seat" if is_seat else "display"
assert os.environ["LIBSEAT_BACKEND"] == "seatd"
if is_seat:
    assert sys.argv[1:] == ["-u", "plaos-display", "-l", "error"]
else:
    assert seat.is_socket()
    assert os.environ["QT_QPA_PLATFORM"] == "plaos-drm"
    assert os.environ["QT_QUICK_BACKEND"] == "software"
    # The installed desktop-preview exports its selected desktop before
    # invoking the greeter. The greeter must tolerate both flags together.
    assert os.environ["PLANUX_DESKTOP"] == "plaos"
    assert os.environ["PLANUX_GREETER_DISPLAY"] == "1"
    assert "WAYLAND_DISPLAY" not in os.environ and "WAYLAND_SOCKET" not in os.environ
    if os.environ.get("FAIL_DISPLAY"):
        sys.exit(23)
path = seat if is_seat else display
signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
def handoff(*_):
    assert not is_seat
    print("handoff", file=open("events", "a"))
    sys.exit(0)
signal.signal(signal.SIGUSR1, handoff)
with socket.socket(socket.AF_UNIX) as sock:
    sock.bind(str(path))
    print(name, file=open("events", "a"))
    try:
        signal.pause()
    finally:
        path.unlink()
        print("stop-" + name, file=open("events", "a"))
EOF
ln -s seatd bin/plaos-greeter-compositor
cat > bin/planux-greeter-broker <<'EOF'
#!/bin/dash
[ -S "$SEATD_SOCK" ] && [ -S "$XDG_RUNTIME_DIR/wayland-0" ] || exit 5
[ "$QT_QUICK_BACKEND" = software ] || exit 6
echo broker >> events
exit "${BROKER_RESULT:-0}"
EOF
printf '%s\n' '#!/bin/dash' 'exec /bin/sleep .1' > bin/sleep
chmod +x bin/*
check() {
    local result=0
    : > events
    PLANUX_DESKTOP=plaos WAYLAND_DISPLAY=old WAYLAND_SOCKET=8 timeout 6 dash launch 2>errors || result=$?
    [[ $result == "$1" && $(paste -sd, events) == "$2" ]]
    [[ ! -e run/seatd.sock && ! -e run/planux-greeter-compositor/wayland-0 ]]
}
# A live session must be left alone, including its display socket.
mkdir -p run/planux-greeter-compositor
python3 -c 'import socket; socket.socket(socket.AF_UNIX).bind("run/seatd.sock")'
touch run/planux-greeter-compositor/wayland-0
if dash launch 2>errors; then exit 1; fi
[[ -S run/seatd.sock && -f run/planux-greeter-compositor/wayland-0 && ! -e events ]]
rm run/seatd.sock
normal=seat,display,broker,stop-display,stop-seat
success=seat,display,broker,handoff,stop-display,stop-seat
BROKER_RESULT=7 check 7 "$normal"
FAIL_DISPLAY=yes check 1 seat,stop-seat
touch install-kernel.efi
check 0 "$normal"
rm install-kernel.efi
check 0 "$success"
check 0 "$success"
# Exercise the normal and stuck children independently of startup polling.
# No shell sleep is required for either when the exit watch is available.
cat > watch <<'EOF'
#!/bin/dash
set -eu
. ./bin/planux-renderers
sleep() { echo fallback >> waits; /bin/sleep "$1"; }
python3 -c '
import os, signal
signal.signal(signal.SIGTERM, signal.SIG_IGN if os.environ.get("STUCK") else lambda *_: exit(0))
open("child-ready", "w").close()
signal.pause()' &
child=$!
while [ ! -e child-ready ]; do /bin/sleep .01; done
stop_renderer "$child"
if kill -0 "$child" 2>/dev/null; then exit 1; fi
rm child-ready
EOF
timeout 4 dash watch
STUCK=1 timeout 4 dash watch
[[ ! -e waits ]]
# A missing helper (old installation) retains bounded cleanup and reaping.
mv bin/planux-start-session bin/unavailable
STUCK=1 timeout 4 dash watch
[[ $(wc -l < waits) == 10 ]]
check 0 "$success"
echo 'Login seat acquisition, exit watch, bounded fallback, broker status and relaunch passed'
