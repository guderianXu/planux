#!/usr/bin/env bash
# Run both session launchers and the real Qt readiness check on synthetic DRM.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp"/{sys/class/drm,sys/bus/pci/drivers/{nvidia,amdgpu,i915},dev/dri,run,bin,icds}
export PATH="$tmp/bin:$PATH" XDG_RUNTIME_DIR="$tmp/run" WAYLAND_DISPLAY=wayland-0
unset PLANUX_RENDERER WLR_RENDERER WEBKIT_DISABLE_DMABUF_RENDERER WLR_DRM_DEVICES
overlay="$src/board/x86_64/overlay-desktop/usr"
sed -e "s@/sys/@$tmp/sys/@g; s@/dev/dri/@$tmp/dev/dri/@g" \
    -e "s@/usr/share/vulkan/icd.d@$tmp/icds@g; s@/etc/planux-renderer@$tmp/preference@g" \
    "$overlay/libexec/planux-renderers" > "$tmp/display"
adapt() {
    sed -e "s@/usr/libexec/planux-renderers@$tmp/display@g; s@/proc/cmdline@$tmp/cmdline@g" \
        -e "s@/usr/libexec/planux-run-desktop-shell@$tmp/shell@g"
}
adapt < "$src/package/planux-sway/planux-run-sway" > "$tmp/run-sway"
adapt < "$src/package/planux-session/planux-run-desktop-shell" > "$tmp/shell"
sed -n '/^# Weston preview/,$p' "$overlay/bin/desktop-preview" | adapt > "$tmp/preview"
cat > "$tmp/bin/sleep" <<'EOF'
#!/bin/dash
exec /bin/sleep 0.02
EOF
cat > "$tmp/bin/sway" <<'EOF'
#!/bin/dash
echo "$WLR_RENDERER" >> "$XDG_RUNTIME_DIR/attempts"
echo "${WLR_DRM_DEVICES:-} ${PLANUX_RENDER_NODE:-}" > "$XDG_RUNTIME_DIR/drm"
case "$FAIL:$WLR_RENDERER" in
    late:vulkan) touch "$XDG_RUNTIME_DIR/.renderer-shell-started"; exit 9 ;;
    early:vulkan) exit 0 ;;
    hang:vulkan) exec /bin/sleep 10 ;;
    vk:vulkan|gpu:vulkan|gpu:gles2) exit 9 ;;
esac
exec dash "$XDG_RUNTIME_DIR/../shell"
EOF
cat > "$tmp/bin/weston" <<'EOF'
#!/bin/dash
renderer=${2#--renderer=}
echo "$renderer" >> "$XDG_RUNTIME_DIR/attempts"
echo "$*" > "$XDG_RUNTIME_DIR/weston-args"
case "$FAIL:$renderer" in vk:vulkan|gpu:vulkan|gpu:gl) exit 1 ;; esac
exec python3 -c 'import socket, time, sys
s = socket.socket(socket.AF_UNIX)
s.bind(sys.argv[1])
time.sleep(15)' "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY"
EOF
cat > "$tmp/bin/dbus-run-session" <<'EOF'
#!/bin/dash
[ "$1" = '--' ] || exit 1
shift
exec dash "$@"
EOF
cat > "$tmp/bin/macos-desktop-shell" <<'EOF'
#!/bin/dash
set -eu
api=${QT_QUICK_BACKEND:-${QSG_RHI_BACKEND:-missing}}
echo "qt-$api" >> "$XDG_RUNTIME_DIR/attempts"
case "$api:${MACOS_SHELL_RENDER_MODE:-}:${QSG_RHI_BACKEND:-}" in
    vulkan:vulkan:vulkan|opengl::opengl) ;;
    software:software:)
        [ -z "${PLANUX_SHELL_READY:-}" ] || exit 2
        case "$(cat "$XDG_RUNTIME_DIR/renderer.status")" in
            *compositor=pixman*) [ "${WEBKIT_DISABLE_DMABUF_RENDERER:-}" = 1 ] ;;
            *) [ -z "${WEBKIT_DISABLE_DMABUF_RENDERER:-}" ] ;;
        esac
        exit 0 ;;
    *) echo invalid-env >> "$XDG_RUNTIME_DIR/attempts"; exit 2 ;;
esac
if [ -n "${WEBKIT_DISABLE_DMABUF_RENDERER:-}" ]; then echo blocked >> "$XDG_RUNTIME_DIR/attempts"; fi
case "$FAIL:$api" in
    qt-vk:vulkan|qt-gpu:*) exit 70 ;;
    no-frame:vulkan) exec /bin/sleep 10 ;;
    wrong-pid:vulkan) echo 0 > "$PLANUX_SHELL_READY" ;;
    *) echo $$ > "$PLANUX_SHELL_READY" ;;
esac
# Valid attempts end only after the launcher has accepted the first frame.
for n in $(seq 1 100); do
    if grep -qx "shell=$api" "$XDG_RUNTIME_DIR/renderer.status"; then
        if [ "$FAIL" = qt-late ]; then exit 17; fi
        exit 0
    fi
    /bin/sleep 0.02
done
exit 3
EOF
chmod +x "$tmp/bin/"*
run_case() {
    local launcher=$1 cmdline=$2 fail=$3 expected=$4 rc=0 actual
    echo "$cmdline" > "$tmp/cmdline"
    : > "$tmp/run/attempts"
    FAIL="$fail" cmdline="$cmdline" dash -eu "$tmp/$launcher" || rc=$?
    actual=$(paste -sd, "$tmp/run/attempts")
    [[ $actual == "$expected" && $rc == "${5:-0}" ]] || {
        echo "$launcher $cmdline $fail got $actual (exit $rc), expected $expected" >&2
        cat "$tmp/run/renderer.status" >&2
        exit 1
    }
}
sway_case() { run_case run-sway "$@"; }
weston_case() { run_case preview "$@"; }
sway_case '' ok pixman,qt-software
card="$tmp/sys/class/drm/card1"
mkdir -p "$card/device/drm/renderD129" "$tmp/sys/class/drm/card1-DP-1"
echo 226:1 > "$card/dev"
echo 0x10de > "$card/device/vendor"
ln -s "$tmp/sys/bus/pci/drivers/nvidia" "$card/device/driver"
touch "$tmp/dev/dri/renderD129"
echo connected > "$tmp/sys/class/drm/card1-DP-1/status"
sway_case '' ok gles2,qt-opengl
for icd in nvidia radeon intel; do echo '{}' > "$tmp/icds/${icd}_icd.json"; done
sway_case '' ok vulkan,qt-vulkan
grep -qx 'reason=auto-nvidia' "$tmp/run/renderer.status"
sway_case '' vk vulkan,gles2,qt-opengl
sway_case '' early vulkan,gles2,qt-opengl
sway_case '' hang vulkan,gles2,qt-opengl
sway_case '' gpu vulkan,gles2,pixman,qt-software
grep -qx 'reason=sway-gles2-startup-failed' "$tmp/run/renderer.status"
sway_case '' late vulkan 9
sway_case '' qt-gpu vulkan,qt-vulkan,qt-opengl,qt-software
for failure in qt-vk wrong-pid no-frame; do
    sway_case '' "$failure" vulkan,qt-vulkan,qt-opengl
    grep -qx 'reason=qt-vulkan-startup-failed' "$tmp/run/renderer.status"
done
weston_case '' ok vulkan,qt-vulkan
weston_case '' qt-late vulkan,qt-vulkan 17
grep -qx 'shell=vulkan' "$tmp/run/renderer.status"
weston_case '' vk vulkan,gl,qt-opengl
weston_case '' gpu vulkan,gl,pixman,qt-software
weston_case '' qt-vk vulkan,qt-vulkan,qt-opengl
weston_case '' qt-gpu vulkan,qt-vulkan,qt-opengl,qt-software
weston_case planux.render=software ok pixman,qt-software
echo software > "$tmp/preference"
sway_case '' ok pixman,qt-software
sway_case planux.render=auto ok vulkan,qt-vulkan
rm "$tmp/preference" "$tmp/dev/dri/renderD129"
sway_case '' ok pixman,qt-software
touch "$tmp/dev/dri/renderD129"
echo 0x8086 > "$card/device/vendor"
sway_case '' ok pixman,qt-software
ln -sfn "$tmp/sys/bus/pci/drivers/i915" "$card/device/driver"
sway_case '' ok vulkan,qt-vulkan
echo 0x1002 > "$card/device/vendor"
ln -sfn "$tmp/sys/bus/pci/drivers/amdgpu" "$card/device/driver"
weston_case '' ok vulkan,qt-vulkan
echo disconnected > "$tmp/sys/class/drm/card1-DP-1/status"
sway_case '' ok pixman,qt-software
sway_case planux.render=gpu ok vulkan,qt-vulkan
echo connected > "$tmp/sys/class/drm/card1-DP-1/status"
mkdir -p "$tmp/sys/class/drm/card0"
echo 226:0 > "$tmp/sys/class/drm/card0/dev"
sway_case '' ok vulkan,qt-vulkan
grep -qx "/dev/dri/card1 $tmp/dev/dri/renderD129" "$tmp/run/drm"
weston_case '' ok vulkan,qt-vulkan
grep -q -- '--drm-device=card1' "$tmp/run/weston-args"
mkdir -p "$tmp/sys/class/drm/card0/device/drm/renderD128" "$tmp/sys/class/drm/card0-HDMI-1"
echo 0x8086 > "$tmp/sys/class/drm/card0/device/vendor"
ln -s "$tmp/sys/bus/pci/drivers/i915" "$tmp/sys/class/drm/card0/device/driver"
touch "$tmp/dev/dri/renderD128"
echo disconnected > "$tmp/sys/class/drm/card0-HDMI-1/status"
sway_case '' ok vulkan,qt-vulkan
grep -qx "/dev/dri/card1 $tmp/dev/dri/renderD129" "$tmp/run/drm"
echo connected > "$tmp/sys/class/drm/card0-HDMI-1/status"
sway_case '' ok vulkan,qt-vulkan
grep -qx ' ' "$tmp/run/drm"
echo 'Weston, Sway and Qt renderer selection passed'
