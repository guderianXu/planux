#!/usr/bin/env bash
# Test the packaged source, libseat callbacks and native session launchers
# without a real seat, graphics hardware, privileged access or an image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
stage=$cache/$desktop_output/staging
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir -p bin run
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
for patch in "$pkg"/[0-9]*.patch; do patch --batch --fuzz=0 -s -p1 < "$patch"; done
native=linux-desktop/native-session
for header in libseat.h libudev.h; do
    if [[ ! -f /usr/include/$header ]]; then cp "$stage/usr/include/$header" .; fi
done
plaos_host_moc -DPLANUX_SEATD "$native/logind_bridge.h" -o moc.cpp
g++ -std=c++17 -DPLANUX_SEATD -I. -I"$native" -Wall -Wextra -Werror \
    "$root/distro/tests/plaos-seat.cpp" "$native/logind_bridge.cpp" "$pkg/seat_session.cpp" moc.cpp \
    $(pkg-config --cflags --libs Qt6Core Qt6DBus) -o seat
./seat
echo 'Plaos device handoff, stale descriptors and seat disconnect passed'

if ! command -v jq >/dev/null; then
    loader=$stage/lib/ld-linux-x86-64.so.2
    [[ -x $loader && -x $stage/usr/bin/jq ]] || { echo "Host or staged jq is required" >&2; exit 1; }
    printf '#!/bin/bash\nexec %q --library-path %q %q "$@"\n' \
        "$loader" "$stage/lib:$stage/usr/lib" "$stage/usr/bin/jq" > bin/jq
fi
export XDG_RUNTIME_DIR="$tmp/run" PATH="$tmp/bin:$PATH" PLANUX_DESKTOP=plaos
export QT_QPA_PLATFORM=wayland
unset PLANUX_RENDERER
overlay="$root/distro/board/x86_64/overlay-desktop/usr"
mkdir -p sys/class/drm/{card0,card1/device/drm/renderD129,card1-DP-1} sys/bus/pci/drivers/i915 dev/dri
touch sys/class/drm/{card0,card1}/dev dev/dri/renderD129
echo connected > sys/class/drm/card1-DP-1/status
echo 0x8086 > sys/class/drm/card1/device/vendor
ln -s "$tmp/sys/bus/pci/drivers/i915" sys/class/drm/card1/device/driver
sed -e "s@/sys/@$tmp/sys/@g; s@/dev/dri/@$tmp/dev/dri/@g; s@/etc/planux-renderer@$tmp/preference@g" \
    "$overlay/libexec/planux-renderers" > display
sed -e "s@/usr/libexec/planux-renderers@$tmp/display@" \
    -e "s@/usr/libexec/planux-run-sway@$tmp/bin/backup@" \
    -e "s@/usr/bin/macos-desktop-compositor@$tmp/bin/compositor@" \
    -e "s@/usr/libexec/planux-plaos-shell@$tmp/bin/shell@" \
    -e "s@/proc/cmdline@$tmp/cmdline@" "$pkg/planux-run-plaos" > launch
sed "s@/usr/bin/macos-desktop-shell@$tmp/bin/client@" "$pkg/planux-plaos-shell" > bin/shell
cat > bin/sleep <<'EOF'
#!/bin/dash
exec /bin/sleep 0.02
EOF
cat > bin/backup <<'EOF'
#!/bin/dash
set -eu
[ "$PLANUX_DESKTOP:$QT_QPA_PLATFORM" = sway:wayland ]
[ -z "${MACOS_DESKTOP_RENDER_MODE:-}" ]
echo "sway-$PLANUX_PLAOS_FALLBACK" >> "$XDG_RUNTIME_DIR/events"
EOF
cat > bin/client <<'EOF'
#!/bin/dash
set -eu
[ "$1:$QT_QPA_PLATFORM:$QT_IM_MODULE:$GTK_IM_MODULE" = '--qt-compositor-session:wayland:macoslinux-wayland:wayland' ]
[ "$QT_IM_MODULES:$QT_WAYLAND_TEXT_INPUT_PROTOCOL" = 'macoslinux-wayland;wayland:zwp_text_input_v3' ]
case "$MACOS_SHELL_RENDER_MODE" in
    vulkan) [ "$QSG_RHI_BACKEND:$QSG_RENDER_LOOP" = vulkan:basic ]; api=Vulkan/QRhi ;;
    software) [ "$QT_QUICK_BACKEND" = software ]; api=1 ;;
esac
uuid=${MACOS_SHELL_VULKAN_DEVICE_UUID:-}
[ "$TEST" != wrong-gpu ] || uuid=bad
printf '{"processPid":%d,"error":"","expectedDeviceUuid":"%s","deviceUuid":"%s","windows":[
 {"objectName":"desktopSessionRoot","submittedFrames":2,"alive":true,"actualBackend":"%s","deviceUuid":"%s"},
 {"objectName":"waylandShellPanel","submittedFrames":1,"alive":true,"actualBackend":"%s","deviceUuid":"%s"}]}\n' \
    "$$" "$uuid" "$uuid" "$api" "$uuid" "$api" "$uuid" > "$MACOS_SHELL_RENDER_TELEMETRY_JSON"
EOF
cat > bin/compositor <<'EOF'
#!/bin/dash
set -eu
[ "$QT_QPA_PLATFORM:$MACOS_DESKTOP_SESSION_MODE:$1:$3" = 'macoslinux-drm:standalone:--shell:--state-json' ]
[ "$5:$6:$7:$8:$9" = "--ime-rime:--ime-helper:/usr/bin/macos-desktop-ime-engine:--ime-state-json:$XDG_RUNTIME_DIR/plaos/ime-state.json" ]
if [ "$TEST" = hybrid ]; then
    [ "$MACOS_LOGIN_DRM_DEVICE:$PLANUX_OUTPUT_MODE" = /dev/dri/card2:mirror ]
else
    [ "$MACOS_LOGIN_DRM_DEVICE:$PLANUX_OUTPUT_MODE" = /dev/dri/card1:extend ]
fi
mode=$MACOS_DESKTOP_RENDER_MODE
if [ "$TEST" = scanout ]; then
    [ "$PLANUX_FULLSCREEN_COVERS_MENU:$PLANUX_DIRECT_SCANOUT" = 1:1 ]
elif [ "$TEST" = composite ]; then
    [ "$PLANUX_FULLSCREEN_COVERS_MENU:$PLANUX_DIRECT_SCANOUT" = 1:0 ]
fi
echo "plaos-$mode" >> "$XDG_RUNTIME_DIR/events"
[ "$TEST" != early ] || exit 70
if [ "$mode" = vulkan ]; then
    [ "$QSG_RHI_BACKEND:$MACOS_DESKTOP_GPU_CLIENTS" = vulkan:1 ]
    export MACOS_SHELL_VULKAN_DEVICE_UUID=0123456789abcdef0123456789abcdef
    completions=1
    [ "$TEST" != no-flip ] || completions=0
    printf '{"actual_backend":"Vulkan/QRhi","device_uuid":"%s","native_present_completions":%s,"scanout_match":true,"fatal":false,"gpu_client_dmabuf_import":true}\n' \
        "$MACOS_SHELL_VULKAN_DEVICE_UUID" "$completions" > "$MACOS_DESKTOP_VULKAN_TELEMETRY_JSON"
fi
"$2" --qt-compositor-session &
client=$!
wait "$client"
printf '{"windows":[{"mapped":true,"shellRole":"desktop","clientPid":%s},{"mapped":true,"shellRole":"panel","clientPid":%s}]}\n' "$client" "$client" > "$4"
extra=
case "$TEST" in
    hybrid) extra=',{"active":true,"width":1920,"height":1080,"presentedFrames":1}' ;;
    partial) extra=',{"active":true,"width":1920,"height":1080,"presentedFrames":0}' ;;
esac
printf '{"pid":%d,"renderMode":"%s","vulkanGpuConfigured":true,"vulkanExternalPresentedFrames":1,"presentedFrames":2,"outputs":[{"primary":true,"active":true,"width":1920,"height":1080,"presentedFrames":2}%s]}\n' "$$" "$mode" "$extra" > "$MACOS_LOGIN_PLATFORM_STATE_JSON"
for n in $(seq 1 100); do
    if grep -qx reason=native-ready "$XDG_RUNTIME_DIR/renderer.status"; then
        if [ "$TEST" = device-lost ]; then
            printf '{"fatal":true,"native_present_completions":1}\n' > "$MACOS_DESKTOP_VULKAN_TELEMETRY_JSON"
            exit 70
        fi
        [ "$TEST" != late ] || exit 70
        exit 0
    fi
    /bin/sleep 0.01
done
exit 1
EOF
chmod +x bin/*
check() {
    local rc=0
    echo "$2" > cmdline
    : > run/events
    TEST="$1" dash launch || rc=$?
    [[ $(paste -sd, run/events) == "$3" && $rc == "${4:-0}" ]] || {
        cat run/events run/renderer.status; echo "$1 failed, status $rc"; exit 1;
    }
}
check normal '' plaos-vulkan
grep -qx shell=vulkan run/renderer.status
check normal 'planux.render=software' plaos-software-raster
grep -qx shell=software run/renderer.status
echo software > preference
check normal '' plaos-software-raster
check normal 'planux.render=vulkan' plaos-vulkan
rm preference
check early '' plaos-vulkan,sway-vulkan
check wrong-gpu '' plaos-vulkan,sway-vulkan
check no-flip '' plaos-vulkan,sway-vulkan
check hybrid 'planux.gpu=card2 planux.outputs=mirror' plaos-vulkan
check scanout 'planux.fullscreen=exclusive planux.direct_scanout=1' plaos-vulkan
check composite 'planux.fullscreen=exclusive planux.direct_scanout=0' plaos-vulkan
check partial '' plaos-vulkan,sway-vulkan
check late '' plaos-vulkan 70
check normal '' plaos-vulkan
check device-lost '' plaos-vulkan 70
grep -qx reason=native-gpu-failed run/renderer.status
check normal '' plaos-software-raster
check normal '' plaos-vulkan
check device-lost '' plaos-vulkan 70
check normal 'planux.render=vulkan' plaos-vulkan
rm bin/backup
check normal '' plaos-vulkan
check no-flip '' plaos-vulkan,plaos-software-raster
grep -qx shell=software run/renderer.status
[[ ! -f run/plaos/vulkan.json ]]
check early '' plaos-vulkan,plaos-software-raster 1
grep -qx reason=native-startup-failed run/renderer.status
check early 'planux.render=software' plaos-software-raster 1
check late '' plaos-vulkan 70
check device-lost '' plaos-vulkan 70
check normal '' plaos-software-raster
check normal '' plaos-vulkan
grep -qx reason=native-ready run/renderer.status
echo 'Standalone Plaos startup, native retry, logout and relaunch passed'
echo 'Plaos Vulkan default, software override, presentation checks and Sway recovery passed'
