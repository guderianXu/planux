#!/bin/bash
# Isolated fixtures, no system installation or GPU required.
set -euo pipefail
ulimit -c 0
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
for script in planux-app-run planux-app-watch planux-runtime planux-qt-run; do
    sed -e "s|/usr/share/planux/runtime|$tmp/runtime|g" -e "s@/usr/libexec/@$tmp/@g" -e "s@/usr/lib/plaos-wsl/gpu@$tmp/gpu@g" \
        "$src/package/planux-desktop-preview/qt-render/$script" > "$script"
done
for wrapper in clash-verge/planux-clash-verge plafox/plafox; do
    sed -e "s|/usr/share/planux/runtime|$tmp/runtime|g" -e "s@/usr/libexec/plaverge@$tmp/app@g" -e "s@/usr/libexec/@$tmp/@g" \
        -e "s@/usr/lib/plafox/plafox@$tmp/app@g" \
        "$src/package/planux-$wrapper" > "${wrapper##*/}"
done
sed -e "s@/usr/libexec/placode-qt/placode-qt@$tmp/app@g" -e "s@/usr/libexec/@$tmp/@g" \
    "$src/../3rdparty/placode/qt/planux/placode" > placode
mkdir gpu
touch gpu/50_mesa.json
cat >app <<'APP'
#!/bin/dash
printf '%s\n' "${LD_LIBRARY_PATH:-}|${GDK_BACKEND:-}|${QT_QPA_PLATFORM:-}|${MOZ_ENABLE_WAYLAND:-}"
printf '%s\n' "${LIBGL_ALWAYS_SOFTWARE:-}|${ELECTRON_RUN_AS_NODE:-}|${__EGL_VENDOR_LIBRARY_FILENAMES:-}"
printf '<%s>' "$@"
APP
cat >client <<'APP'
#!/usr/bin/python3
import os, signal, sys, time
with open("attempts", "a") as f:
    f.write("start\n")
mode = sys.argv[1]
if mode == "hang":
    time.sleep(30)
if mode == "error":
    sys.exit(8)
if mode == "crash" or (mode == "once" and len(open("attempts").readlines()) == 1):
    os.kill(os.getpid(), signal.SIGABRT)
os.write(int(os.environ["PLANUX_APP_READY_FD"]), b"1")
if mode == "late":
    os.kill(os.getpid(), signal.SIGABRT)
time.sleep(1.1)
APP
chmod +x planux-* placode plafox app client
base=(env -i PLANUX_DESKTOP=plaos PATH=/usr/bin:/bin DISPLAY=:1 WAYLAND_DISPLAY=wayland-test)
run=("$tmp/planux-app-run")
wsl=(PLANUX_DESKTOP=plaos-wsl LD_LIBRARY_PATH=/usr/lib/plaos-wsl:/opt/lib)
args=('中 文' '' '--foo')
want='<中 文><><--foo>'
actual=$("${base[@]}" QT_QUICK_BACKEND=software PLANUX_APP_DISPLAY=wayland ./planux-clash-verge "${args[@]}")
[[ $actual == "||wayland|
||
$want" ]]
actual=$("${base[@]}" PLANUX_APP_DISPLAY=xwayland ./plafox "${args[@]}")
[[ $actual == "/usr/lib/plafox|x11||0
||
$want" ]]
plafox_env() {
    "${base[@]}" "$@" "${run[@]}" plafox /bin/dash -c \
        'echo "${MOZ_ENABLE_WAYLAND:-}|${PLANUX_PLAFOX_SOFTWARE:-}|${PLANUX_PLAFOX_NO_DMABUF:-}|${LIBGL_ALWAYS_SOFTWARE:-}"'
}
[[ $(plafox_env PLANUX_PLAFOX_SOFTWARE=1 PLANUX_PLAFOX_NO_DMABUF=1) == '1|||' ]]
[[ $(plafox_env GDK_BACKEND=x11) == '0|||' ]]
[[ $(plafox_env MOZ_ENABLE_WAYLAND=0) == '0|||' ]]
[[ $(plafox_env WAYLAND_DISPLAY=) == '|||' ]]
[[ $(plafox_env PLANUX_APP_RENDERER=software) == '1|1|1|1' ]]
[[ $(plafox_env "${wsl[@]}") == '1||1|' ]]
mkdir -p runtime/defaults
echo WSLDisableDMABuf=false > runtime/defaults/gtk.conf
[[ $(plafox_env "${wsl[@]}") == '1|||' ]]
rm runtime/defaults/gtk.conf
actual=$("${base[@]}" PLANUX_APP_DISPLAY=xwayland PLANUX_APP_RENDERER=software ./placode "${args[@]}")
[[ $actual == "||xcb|
||
$want" ]]
actual=$("${base[@]}" PLANUX_APP_RENDERER=opengl "${run[@]}" electron "$tmp/app" "${args[@]}")
[[ $actual == *"<--use-gl=angle><--use-angle=gl>$want" ]]
actual=$("${base[@]}" "${run[@]}" gtk "$tmp/app" "${args[@]}")
[[ $actual == "|||
||
$want" ]]
actual=$("${base[@]}" PLANUX_APP_RENDERER=software "${run[@]}" gtk "$tmp/app" "${args[@]}")
[[ $actual == "|||
1||
$want" ]]
actual=$("${base[@]}" PLANUX_APP_DISPLAY=xwayland "${run[@]}" qt "$tmp/app" "${args[@]}")
[[ $actual == *'|xcb|'* ]]
status() {
    local expected=$1 rc=0
    shift
    "${base[@]}" "$@" >out 2>err || rc=$?
    if [[ $rc != "$expected" ]]; then cat err >&2; echo "expected $expected got $rc" >&2; exit 1; fi
}
status 69 PLANUX_APP_RENDERER=vulkan "${run[@]}" gtk "$tmp/app"
for removed in webkitgtk tauri; do
    status 64 "${run[@]}" "$removed" "$tmp/app"
    status 64 "${run[@]}" --inspect "$removed" "$tmp/app"
done
status 69 DISPLAY= PLANUX_APP_DISPLAY=xwayland "${run[@]}" gtk "$tmp/app"
status 64 "${run[@]}" gtk relative
status 64 PLANUX_APP_RENDERER=bad "${run[@]}" qt "$tmp/app"
watch() {
    : > attempts
    status "$1" ./planux-app-watch --timeout 1 ${4:-} gtk "$tmp/client" "$2"
    [[ $(wc -l < attempts) == "$3" ]]
}
watch 124 hang 1 --retry-safe
watch 8 error 1 --retry-safe
watch 134 crash 1
watch 134 crash 2 --retry-safe
watch 134 late 1 --retry-safe
watch 0 once 2 --retry-safe
status 2 ./planux-app-watch --retry-safe qt "$tmp/client" crash
mkdir -p runtime/{applications,defaults}
echo 'Display=wayland' >runtime/defaults/gtk.conf
echo 'Display=xwayland' >runtime/applications/app.conf
actual=$("${base[@]}" ./planux-app-run gtk "$tmp/app")
[[ $actual == *'|x11|'* ]]
actual=$("${base[@]}" PLANUX_APP_DISPLAY=wayland ./planux-app-run gtk "$tmp/app")
[[ $actual == *'|wayland|'* ]]
echo 'Renderer=$(touch unexpected)' >runtime/applications/app.conf
status 64 ./planux-app-run gtk "$tmp/app"
[[ ! -e unexpected ]]
rm runtime/applications/app.conf
echo 'Renderer=software' >runtime/applications/plaverge.conf
./planux-runtime inspect clash-verge >inspect.out || [[ $? == 1 ]]
./planux-runtime inspect plaverge >plaverge.out || [[ $? == 1 ]]
cmp inspect.out plaverge.out
grep -q 'profile=plaverge toolkit=qt family=qt .*renderer=software' inspect.out
mv gpu/50_mesa.json gpu/disabled
actual=$("${base[@]}" PLANUX_DESKTOP=plaos-wsl ./planux-app-run gtk /usr/bin/env)
grep -qx 'GALLIUM_DRIVER=d3d12' <<<"$actual"
! grep -q '__EGL_VENDOR_LIBRARY_FILENAMES=' <<<"$actual"
echo 'Planux app runtime passed'
