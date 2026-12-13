#!/usr/bin/env bash
# Exercise the session supervisor with private sockets and an isolated login.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir bin
export PATH="$tmp/bin:$PATH"
sed -e '/^mkdir -p \/dev\/shm/,/^"\$shm_mounted"/d' \
    -e "s@/usr/libexec/@$tmp/bin/@g; s@/usr/sbin/@$tmp/bin/@g" \
    -e "s@/run/planux-desktop/control.sock@$tmp/menu.sock@g; s@/run/@$tmp/run/@g" \
    "$src/package/planux-session/planux-session" > supervisor
mkdir run
cat > bin/planux-greeter <<'EOF'
#!/bin/dash
echo greeter >> events
exit "${GREETER_RESULT:-0}"
EOF
cat > bin/planux-start-session <<'EOF'
#!/bin/dash
set -eu
[ "$XDG_RUNTIME_DIR" = "$PWD/run/planux-session" ]
[ "$LIBSEAT_BACKEND" = seatd ] && [ -z "${WAYLAND_DISPLAY:-}" ] || exit 11
if [ "${1:-}" = --prepare ]; then
    mkdir -p -m 700 "$XDG_RUNTIME_DIR"
    echo prepare >> events
    echo alice
else
    [ -S "$SEATD_SOCK" ] && [ -S menu.sock ] || exit 12
    echo "$PLANUX_DESKTOP" >> events
    exit "${SESSION_RESULT:-0}"
fi
EOF
cat > bin/seatd <<'EOF'
#!/usr/bin/env python3
import os, signal, socket, sys
path = os.environ['SEATD_SOCK'] if sys.argv[0].endswith('seatd') else 'menu.sock'
if path != 'menu.sock':
    assert sys.argv[1:3] == ['-u', 'alice']
with socket.socket(socket.AF_UNIX) as sock:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    sock.bind(path)
    try:
        signal.pause()
    finally:
        os.unlink(path)
EOF
ln -s seatd bin/planux-desktopd
printf '%s\n' '#!/bin/dash' 'exec /bin/sleep 0.08' > bin/sleep
chmod +x bin/*
check() {
    local rc=0
    : > events
    PLANUX_DESKTOP="$1" WAYLAND_DISPLAY=old dash supervisor || rc=$?
    [[ $rc == "$2" && $(paste -sd, events) == "$3" ]]
    [[ ! -e run/seatd.sock && ! -e menu.sock ]]
}
GREETER_RESULT=7 check plaos 7 greeter
check plaos 0 greeter,prepare,plaos
SESSION_RESULT=9 check plaos 9 greeter,prepare,plaos
check plaos 0 greeter,prepare,plaos
check sway 0 greeter,prepare,plaos
touch bin/planux-run-sway
chmod +x bin/planux-run-sway
check sway 0 greeter,prepare,sway
echo 'Login gating, supervisor cleanup, relaunch and optional session dispatch passed'
