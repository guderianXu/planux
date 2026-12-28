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
bash "$root/distro/tests/plaos-source.sh"
test -f linux-desktop/qml/PlaosDesktop/TopBar.qml
grep -q 'URI PlaosDesktop$' linux-desktop/CMakeLists.txt
grep -q 'org.plaos.Finder' linux-desktop/src/finder/file_manager_service.cpp
grep -q 'plaos-drm' linux-desktop/native-session/plaos-drm.json
grep -qx 'UseIn=Plaos' linux-desktop/share/xdg-desktop-portal/portals/plaos-filechooser.portal
grep -q 'FileChooser=plaos-filechooser' "$root/distro/package/planux-portal/plaos-portals.conf"
if [[ $(id -u) != 0 ]]; then
    (
        export HOME="$tmp/upgrade"
        unset XDG_CONFIG_HOME XDG_DATA_HOME
        mkdir -p "$HOME/.config/MacOSDesktopResearch" "$HOME/.local/share/macos-linux/ime/rime"
        echo old > "$HOME/.config/MacOSDesktopResearch/MacOS Desktop.conf"
        echo learned > "$HOME/.local/share/macos-linux/ime/rime/words"
        python3 -I "$pkg/migrate-plaos"
        grep -qx old "$HOME/.config/Plaos/Plaos Desktop.conf"
        grep -qx learned "$HOME/.local/share/plaos-linux/ime/rime/words"
        echo new > "$HOME/.config/Plaos/Plaos Desktop.conf"
        python3 -I "$pkg/migrate-plaos"
        grep -qx new "$HOME/.config/Plaos/Plaos Desktop.conf"
        grep -qx old "$HOME/.config/MacOSDesktopResearch/MacOS Desktop.conf"
    )
fi
native=linux-desktop/native-session
for header in libseat.h libudev.h libinput.h; do
    if [[ ! -f /usr/include/$header ]]; then cp "$stage/usr/include/$header" .; fi
done
plaos_host_moc -DPLANUX_SEATD "$native/logind_bridge.h" -o moc.cpp
g++ -std=c++17 -fPIC -DPLANUX_SEATD -I. -I"$native" -Wall -Wextra -Werror \
    "$root/distro/tests/plaos-seat.cpp" "$native/logind_bridge.cpp" "$native/seat_session.cpp" moc.cpp \
    $(pkg-config --cflags --libs Qt6Core Qt6DBus) -o seat
./seat
echo 'Plaos device handoff, stale descriptors and seat disconnect passed'

g++ -std=c++17 -fPIC -UNDEBUG -I. -I"$native" \
    "$root/distro/tests/plaos-input.cpp" "$native/native_input_transport.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o input
timeout 15 ./input
echo 'Plaos first tap, device choice, preference readback and 40 seat resumes passed'

if ! command -v jq >/dev/null; then
    loader=$stage/lib/ld-linux-x86-64.so.2
    [[ -x $loader && -x $stage/usr/bin/jq ]] || { echo "Host or staged jq is required" >&2; exit 1; }
    printf '#!/bin/bash\nexec %q --library-path %q %q "$@"\n' \
        "$loader" "$stage/lib:$stage/usr/lib" "$stage/usr/bin/jq" > bin/jq
fi
unset DBUS_SESSION_BUS_ADDRESS XDG_CONFIG_HOME XDG_DATA_HOME
export HOME="$tmp/home" XDG_RUNTIME_DIR="$tmp/run" PATH="$tmp/bin:$PATH" PLANUX_DESKTOP=plaos
mkdir -p "$HOME"
# The renderer fixtures must never start a second audio graph on a live desktop.
export PULSE_SERVER="unix:$XDG_RUNTIME_DIR/test-pulse"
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
    -e "s@/usr/bin/plaos-desktop-compositor@$tmp/bin/compositor@" \
    -e "s@/usr/libexec/planux-plaos-shell@$tmp/bin/shell@" \
    -e "s@/proc/cmdline@$tmp/cmdline@" "$pkg/planux-run-plaos" > launch
sed "s@/usr/bin/plaos-desktop-shell@$tmp/bin/client@" "$pkg/planux-plaos-shell" > bin/shell
cat > bin/sleep <<'EOF'
#!/bin/dash
exec /bin/sleep 0.02
EOF
cat > bin/client <<'EOF'
#!/bin/dash
set -eu
[ "$1:$QT_QPA_PLATFORM:$QT_IM_MODULE:$GTK_IM_MODULE" = '--qt-compositor-session:wayland:plaos-wayland:wayland' ]
[ "$QT_IM_MODULES:$QT_WAYLAND_TEXT_INPUT_PROTOCOL" = 'plaos-wayland;wayland:zwp_text_input_v3' ]
case "$PLAOS_SHELL_RENDER_MODE" in
    vulkan) [ "$QSG_RHI_BACKEND:$QSG_RENDER_LOOP" = vulkan:basic ]; api=Vulkan/QRhi ;;
    software) [ "$QT_QUICK_BACKEND" = software ]; api=1 ;;
esac
uuid=${PLAOS_SHELL_VULKAN_DEVICE_UUID:-}
[ "$TEST:$PLAOS_SHELL_RENDER_MODE" != wrong-gpu:vulkan ] || uuid=bad
printf '{"processPid":%d,"error":"","expectedDeviceUuid":"%s","deviceUuid":"%s","windows":[
 {"objectName":"desktopSessionRoot","submittedFrames":2,"alive":true,"actualBackend":"%s","deviceUuid":"%s"},
 {"objectName":"waylandShellPanel","submittedFrames":1,"alive":true,"actualBackend":"%s","deviceUuid":"%s"}]}\n' \
    "$$" "$uuid" "$uuid" "$api" "$uuid" "$api" "$uuid" > "$PLAOS_SHELL_RENDER_TELEMETRY_JSON"
EOF
cat > bin/compositor <<'EOF'
#!/bin/dash
set -eu
[ "$QT_QPA_PLATFORM:$PLAOS_DESKTOP_SESSION_MODE:$1:$3" = 'plaos-drm:standalone:--shell:--state-json' ]
[ "$5:$6:$7:$8:$9" = "--ime-rime:--ime-helper:/usr/bin/plaos-desktop-ime-engine:--ime-state-json:$XDG_RUNTIME_DIR/plaos/ime-state.json" ]
if [ "$TEST" = hybrid ]; then
    [ "$PLAOS_LOGIN_DRM_DEVICE:$PLANUX_OUTPUT_MODE" = /dev/dri/card2:mirror ]
else
    [ "$PLAOS_LOGIN_DRM_DEVICE:$PLANUX_OUTPUT_MODE" = /dev/dri/card1:extend ]
fi
mode=$PLAOS_DESKTOP_RENDER_MODE
if [ "$TEST" = scanout ]; then
    [ "$PLANUX_FULLSCREEN_COVERS_MENU:$PLANUX_DIRECT_SCANOUT" = 1:1 ]
elif [ "$TEST" = composite ]; then
    [ "$PLANUX_FULLSCREEN_COVERS_MENU:$PLANUX_DIRECT_SCANOUT" = 1:0 ]
fi
echo "plaos-$mode" >> "$XDG_RUNTIME_DIR/events"
[ "$TEST" != early ] || exit 70
if [ "$mode" = vulkan ]; then
    [ "$QSG_RHI_BACKEND:$PLAOS_DESKTOP_GPU_CLIENTS" = vulkan:1 ]
    export PLAOS_SHELL_VULKAN_DEVICE_UUID=0123456789abcdef0123456789abcdef
    completions=1
    [ "$TEST" != no-flip ] || completions=0
    printf '{"actual_backend":"Vulkan/QRhi","device_uuid":"%s","native_present_completions":%s,"scanout_match":true,"fatal":false,"gpu_client_dmabuf_import":true}\n' \
        "$PLAOS_SHELL_VULKAN_DEVICE_UUID" "$completions" > "$PLAOS_DESKTOP_VULKAN_TELEMETRY_JSON"
fi
"$2" --qt-compositor-session &
client=$!
wait "$client"
printf '{"windows":[{"mapped":true,"shellRole":"desktop","clientPid":%s},{"mapped":true,"shellRole":"panel","clientPid":%s}]}\n' "$client" "$client" > "$4"
extra=
case "$TEST" in
    hybrid) extra=',{"active":true,"width":1920,"height":1080,"presentedFrames":1}' ;;
    partial) [ "$mode" != vulkan ] || extra=',{"active":true,"width":1920,"height":1080,"presentedFrames":0}' ;;
esac
printf '{"pid":%d,"renderMode":"%s","vulkanGpuConfigured":true,"vulkanExternalPresentedFrames":1,"presentedFrames":2,"outputs":[{"primary":true,"active":true,"width":1920,"height":1080,"presentedFrames":2}%s]}\n' "$$" "$mode" "$extra" > "$PLAOS_LOGIN_PLATFORM_STATE_JSON"
for n in $(seq 1 100); do
    if grep -qx reason=native-ready "$XDG_RUNTIME_DIR/renderer.status"; then
        if [ "$TEST" = malformed ]; then
            printf '{"fatal":true,"native_present_completions":"invalid"}\n' > "$PLAOS_DESKTOP_VULKAN_TELEMETRY_JSON"
            exit 70
        fi
        if [ "$TEST" = device-lost ]; then
            printf '{"fatal":true,"native_present_completions":1,"submitted_frames":3,"completed_frames":2,"detail":"private"}\n' > "$PLAOS_DESKTOP_VULKAN_TELEMETRY_JSON"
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
check wrong-gpu '' plaos-vulkan,plaos-software-raster
check hybrid 'planux.gpu=card2 planux.outputs=mirror' plaos-vulkan
check scanout 'planux.fullscreen=exclusive planux.direct_scanout=1' plaos-vulkan
check composite 'planux.fullscreen=exclusive planux.direct_scanout=0' plaos-vulkan
check partial '' plaos-vulkan,plaos-software-raster
failure=run/plaos/last-failure.status
[[ ! -e $failure ]]
check malformed '' plaos-vulkan 70
grep -qx reason=native-session-exit "$failure"
if grep -q native_present_completions "$failure"; then exit 1; fi
check late '' plaos-vulkan 70
grep -qx reason=native-session-exit "$failure"
check normal '' plaos-vulkan
check device-lost '' plaos-vulkan 70
grep -qx reason=native-gpu-failed run/renderer.status
grep -qx reason=native-gpu-failed "$failure"
grep -qx mode=vulkan "$failure"
grep -qx submitted_frames=3 "$failure"
grep -qx completed_frames=2 "$failure"
grep -qx native_present_completions=1 "$failure"
if grep -q private "$failure"; then exit 1; fi
grep -qx status=70 "$failure"
grep -qx "pid=$(jq .pid run/plaos/platform.json)" "$failure"
grep -Eq '^epoch=[0-9]+$' "$failure"
[[ $(stat -c %a "$failure") == 600 ]]
cp "$failure" saved
check normal '' plaos-software-raster
cmp saved "$failure"
check normal '' plaos-vulkan
check device-lost '' plaos-vulkan 70
check normal 'planux.render=vulkan' plaos-vulkan
check normal '' plaos-vulkan
check no-flip '' plaos-vulkan,plaos-software-raster
grep -qx shell=software run/renderer.status
[[ ! -f run/plaos/vulkan.json ]]
check early '' plaos-vulkan,plaos-software-raster 1
grep -qx reason=native-startup-failed run/renderer.status
check early 'planux.render=software' plaos-software-raster 1
check malformed '' plaos-vulkan 70
grep -qx reason=native-session-exit "$failure"
if grep -q native_present_completions "$failure"; then exit 1; fi
check late '' plaos-vulkan 70
check device-lost '' plaos-vulkan 70
check normal '' plaos-software-raster
check normal '' plaos-vulkan
grep -qx reason=native-ready run/renderer.status
echo 'Standalone Plaos startup, native retry, logout and relaunch passed'
echo 'Plaos Vulkan default, software override, presentation checks and native recovery passed'
