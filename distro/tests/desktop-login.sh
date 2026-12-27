#!/usr/bin/env bash
# Exercise the session supervisor with private sockets and an isolated login.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir bin
gcc -O2 -std=c11 -Wall -Wextra -Werror -I"$src/src" \
    "$src/package/planux-session/start-session.c" -o bin/start-session
export PATH="$tmp/bin:$PATH"
sed -e '/^mkdir -p \/dev\/shm/,/^"\$shm_mounted"/d' \
    -e "s@^media=.*@media=$tmp/media@; s@/usr/bin/planux-session@$tmp/supervisor@" \
    -e "s@exec unshare @exec $tmp/bin/unshare @; s@^    mount @    $tmp/bin/mount @; s@^    chown @    $tmp/bin/chown @" \
    -e "s@/usr/libexec/@$tmp/bin/@g; s@/usr/sbin/@$tmp/bin/@g" \
    -e "s@/run/planux-desktop/control.sock@$tmp/menu.sock@g; s@/run/@$tmp/run/@g" \
    "$src/package/planux-session/planux-session" > supervisor
mkdir run
# Exercise the actual helper, including bind before or after the watch,
# service death, missing directories, a stale symlink and deadline expiry.
python3 - <<'PY'
import os, pathlib, socket, subprocess, time
def wait(path, ms=1000, owner=None):
    return subprocess.Popen(["bin/start-session", "--wait-socket", os.path.abspath(path),
                             str(owner or os.getpid()), str(ms)])
with socket.socket(socket.AF_UNIX) as sock:
    early = wait("run/early.sock")
    sock.bind("run/early.sock")
    assert early.wait(2) == 0
    assert wait("run/early.sock").wait(2) == 0
    os.symlink("early.sock", "run/link.sock")
    assert wait("run/link.sock", 30).wait(1) == 1
with socket.socket(socket.AF_UNIX) as sock:
    p = wait("run/new/menu.sock")
    time.sleep(.02)
    pathlib.Path("run/new").mkdir()
    sock.bind("run/new/menu.sock")
    assert p.wait(2) == 0
with socket.socket(socket.AF_UNIX) as sock:
    p = wait("run/moved.sock")
    time.sleep(.02)
    sock.bind("run/unrelated.sock")
    pathlib.Path("run/moved.sock").touch()
    time.sleep(.02)
    assert p.poll() is None
    os.replace("run/unrelated.sock", "run/moved.sock")
    assert p.wait(1) == 0
child = subprocess.Popen(["/bin/sleep", "10"])
try:
    p = wait("run/absent", 3000, child.pid)
    time.sleep(.02)
finally:
    child.terminate()
    child.wait()
assert p.wait(1) == 1
start = time.monotonic()
assert wait("run/missing.sock", 60).wait(1) == 1
assert time.monotonic() - start >= .05

# A pidfd becomes readable even if the parent has not yet reaped the
# process. The waiter must never signal it or consume its exit status.
def wait_exit(pid, ms=1000):
    return subprocess.Popen(["bin/start-session", "--wait-exit", str(pid), str(ms)])
for pid, ms in [(0, 100), (-1, 100), ("1x", 100), (2**31, 100),
                (os.getpid(), 0), (os.getpid(), 10001), (os.getpid(), "1ms")]:
    assert wait_exit(pid, ms).wait(1) == 1
child = subprocess.Popen(["/bin/sleep", "10"])
try:
    start = time.monotonic()
    assert wait_exit(child.pid, 60).wait(1) == 2
    assert time.monotonic() - start >= .05 and child.poll() is None
    p = wait_exit(child.pid, 3000)
    time.sleep(.02)
    assert p.poll() is None
    child.terminate()
    assert p.wait(1) == 0
    assert wait_exit(child.pid).wait(1) == 0
finally:
    if child.poll() is None:
        child.kill()
    child.wait()
assert child.returncode == -15
assert wait_exit(child.pid).wait(1) == 0
PY
cat > bin/planux-sshd <<'EOF'
#!/bin/dash
echo ssh >> ssh-events
exit "${SSH_RESULT:-0}"
EOF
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
if [ "${1:-}" = --wait-socket ]; then
    exec "$PWD/bin/start-session" "$@"
elif [ "${1:-}" = --prepare ]; then
    mkdir -p -m 700 "$XDG_RUNTIME_DIR"
    echo prepare >> events
    echo alice
else
    [ -S "$SEATD_SOCK" ] || exit 12
    [ "${NO_MENU:-0}" = 1 ] || [ -S menu.sock ] || exit 13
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
    if os.environ.get('NO_SEAT') == '1':
        sys.exit(1)
elif os.environ.get('NO_MENU') == '1':
    sys.exit(1)
with socket.socket(socket.AF_UNIX) as sock:
    signal.signal(signal.SIGTERM, lambda *_: sys.exit(0))
    sock.bind(path)
    try:
        signal.pause()
    finally:
        os.unlink(path)
EOF
ln -s seatd bin/planux-desktopd
cat > bin/unshare <<'EOF'
#!/bin/dash
set -eu
[ "$*" = "--mount --propagation private $PWD/supervisor --private" ] || exit 15
echo private >> events
exec dash "$4" "$5"
EOF
cat > bin/mount <<'EOF'
#!/bin/dash
case "$*" in
    '-t tmpfs -o mode=0700,nosuid,nodev tmpfs /home/planux') echo home >> events ;;
    '-t tmpfs -o mode=1777,nosuid,nodev tmpfs /tmp') echo tmp >> events ;;
    'planux:planux /home/planux') echo owner >> events ;;
    *) exit 16 ;;
esac
EOF
ln -s mount bin/chown
# Starting the two helpers must never be quantized to a shell sleep.
printf '%s\n' '#!/bin/dash' 'exit 17' > bin/sleep
chmod +x bin/*
check() {
    local rc=0
    : > events
    : > ssh-events
    PLANUX_DESKTOP="$1" WAYLAND_DISPLAY=old dash supervisor || rc=$?
    [[ $rc == "$2" && $(paste -sd, events) == "$3" ]]
    [[ ! -e run/seatd.sock && ! -e menu.sock ]]
}
GREETER_RESULT=7 check plaos 7 greeter
[[ $(wc -l < ssh-events) == 1 ]]
SSH_RESULT=1 check plaos 0 greeter,prepare,plaos
[[ $(wc -l < ssh-events) == 2 ]]
check plaos 0 greeter,prepare,plaos
SESSION_RESULT=9 check plaos 9 greeter,prepare,plaos
NO_SEAT=1 check plaos 1 greeter,prepare
NO_MENU=1 check plaos 0 greeter,prepare,plaos
check plaos 0 greeter,prepare,plaos
touch media
GREETER_RESULT=7 check plaos 7 private,greeter
check plaos 0 private,greeter,home,owner,tmp,prepare,plaos
echo 'Login gating, isolated trial, supervisor cleanup, relaunch and optional session dispatch passed'
