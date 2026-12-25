#!/usr/bin/env bash
# Exercise the device selection shared by the native login and desktop.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp"/{sys/class/drm,sys/bus/pci/drivers/{nvidia,amdgpu,i915},dev/dri}
unset PLANUX_RENDERER
overlay="$src/board/x86_64/overlay-desktop/usr"
sed -e "s@/sys/@$tmp/sys/@g; s@/dev/dri/@$tmp/dev/dri/@g" \
    -e "s@/etc/planux-renderer@$tmp/preference@g" \
    "$overlay/libexec/planux-renderers" > "$tmp/display"
source "$tmp/display"
cmdline=
renderer_preference
[[ $requested == auto ]]
echo software > "$tmp/preference"
renderer_preference
[[ $requested == software ]]
cmdline='quiet planux.render=gpu planux.render=auto'
renderer_preference
[[ $requested == auto ]]
check_card() {
    display=
    unset PLANUX_RENDER_NODE
    if [[ $1 == none ]]; then
        if display_ready; then exit 1; fi
        return
    fi
    display_ready
    [[ $selected_driver == "$1" && $display == "$2" ]]
    [[ ${PLANUX_RENDER_NODE:-} == "${3:-}" ]]
}
check_card none
test_card="$tmp/sys/class/drm/card1"
mkdir -p "$test_card/device/drm/renderD129" "$tmp/sys/class/drm/card1-DP-1"
echo 226:1 > "$test_card/dev"
echo 0x10de > "$test_card/device/vendor"
ln -s "$tmp/sys/bus/pci/drivers/nvidia" "$test_card/device/driver"
touch "$tmp/dev/dri/renderD129"
echo connected > "$tmp/sys/class/drm/card1-DP-1/status"
expected_node="$tmp/dev/dri/renderD129"
check_card nvidia card1 "$expected_node"
rm "$expected_node"
check_card none
touch "$expected_node"
echo 0x8086 > "$test_card/device/vendor"
check_card none
ln -sfn "$tmp/sys/bus/pci/drivers/i915" "$test_card/device/driver"
check_card i915 card1 "$expected_node"
echo 0x1002 > "$test_card/device/vendor"
ln -sfn "$tmp/sys/bus/pci/drivers/amdgpu" "$test_card/device/driver"
check_card amdgpu card1 "$expected_node"
echo disconnected > "$tmp/sys/class/drm/card1-DP-1/status"
check_card none
echo connected > "$tmp/sys/class/drm/card1-DP-1/status"
mkdir -p "$tmp/sys/class/drm/card0"
echo 226:0 > "$tmp/sys/class/drm/card0/dev"
check_card amdgpu card1 "$expected_node"
mkdir -p "$tmp/sys/class/drm/card0/device/drm/renderD128" "$tmp/sys/class/drm/card0-HDMI-1"
echo 0x8086 > "$tmp/sys/class/drm/card0/device/vendor"
ln -s "$tmp/sys/bus/pci/drivers/i915" "$tmp/sys/class/drm/card0/device/driver"
touch "$tmp/dev/dri/renderD128"
echo disconnected > "$tmp/sys/class/drm/card0-HDMI-1/status"
check_card amdgpu card1 "$expected_node"
echo connected > "$tmp/sys/class/drm/card0-HDMI-1/status"
check_card multi ''
echo 'Plaos renderer preferences and native display routing passed'
