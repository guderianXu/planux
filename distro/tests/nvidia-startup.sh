#!/usr/bin/env bash
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp"/{bin,sys/bus/pci/drivers/nvidia}
export PCI="$tmp/sys/bus/pci" LOG="$tmp/calls"
sed -e "s@/sys/@$tmp/sys/@g; s@/usr/bin/python3@node-check@g" \
    "$src/package/planux-nvidia/planux-nvidia-init" > "$tmp/init"
cat > "$tmp/bin/modprobe" <<'EOF'
#!/bin/dash
if [ "$1" = -c ]; then
    [ "${FAIL_CONFIG:-}" != yes ] || exit 1
    echo "${MODULE_CONFIG:-}"
    exit 0
fi
echo "${0##*/} $*" >> "$LOG"
if [ "${FAIL_S0IX:-}" = yes ] && [ "$#" -gt 1 ] && [ "$2" = NVreg_EnableS0ixPowerManagement=1 ]; then exit 1; fi
if [ "${FAIL_THRESHOLD:-}" = yes ] && [ "$1" = nvidia ] && [ "$#" -gt 2 ]; then exit 1; fi
if [ "$1" = "${FAIL_MODULE:-}" ]; then exit 1; fi
if [ "$1" = nvidia ] && [ "$BIND" = yes ]; then
    ln -s "$PCI/drivers/nvidia" "$PCI/devices/card/driver"
fi
EOF
chmod +x "$tmp/bin/modprobe"
ln -s modprobe "$tmp/bin/nvidia-modprobe"
ln -s modprobe "$tmp/bin/node-check"
run() {
    rm -f "$PCI/devices/card/driver"
    : > "$LOG"
    BIND=$1 PATH="$tmp/bin:$PATH" dash "$tmp/init"
}
run no
[[ ! -s $LOG ]]
mkdir -p "$PCI/devices/card"
echo 0x10de > "$PCI/devices/card/vendor"
echo 0x040300 > "$PCI/devices/card/class"
run no
[[ ! -s $LOG ]]
echo 0x030200 > "$PCI/devices/card/class"
if run no 2>"$tmp/error"; then exit 1; fi
grep -q 'did not bind' "$tmp/error"
[[ $(cat "$LOG") == 'modprobe nvidia' ]]
run yes
grep -qx 'modprobe nvidia-drm modeset=1 fbdev=1' "$LOG"
grep -qx 'nvidia-modprobe -u' "$LOG"
grep -qx 'node-check -I /usr/libexec/nvidia-nodes.py' "$LOG"
FAIL_MODULE=nvidia-uvm run yes
! grep -q 'nvidia-modprobe -u' "$LOG"
grep -qx 'node-check -I /usr/libexec/nvidia-nodes.py' "$LOG"
if FAIL_MODULE=nvidia-drm run yes 2>"$tmp/error"; then exit 1; fi
grep -q 'display driver unavailable' "$tmp/error"
grep -qx 'node-check -I /usr/libexec/nvidia-nodes.py' "$LOG"

mkdir -p "$tmp/sys/class/dmi/id" "$tmp/sys/power"
echo FX507VV > "$tmp/sys/class/dmi/id/board_name"
echo 'ASUSTeK COMPUTER INC.' > "$tmp/sys/class/dmi/id/sys_vendor"
echo 0x28e0 > "$PCI/devices/card/device"
echo '[s2idle] deep' > "$tmp/sys/power/mem_sleep"
run yes
grep -qx 'modprobe nvidia NVreg_EnableS0ixPowerManagement=1 NVreg_S0ixPowerManagementVideoMemoryThreshold=768' "$LOG"
MODULE_CONFIG='options nvidia NVreg_S0ixPowerManagementVideoMemoryThreshold=1024' run yes
grep -qx 'modprobe nvidia NVreg_EnableS0ixPowerManagement=1' "$LOG"
MODULE_CONFIG='options nvidia NVreg-EnableS0ixPowerManagement=0' run yes
grep -qx 'modprobe nvidia' "$LOG"
MODULE_CONFIG='options nvidia NVreg_EnableS0ixPowerManagement=1 NVreg_S0ixPowerManagementVideoMemoryThreshold=0' run yes
grep -qx 'modprobe nvidia' "$LOG"
FAIL_THRESHOLD=yes run yes
grep -qx 'modprobe nvidia NVreg_EnableS0ixPowerManagement=1' "$LOG"
! grep -qx 'modprobe nvidia' "$LOG"
FAIL_S0IX=yes run yes 2>"$tmp/error"
grep -q 'retrying driver defaults' "$tmp/error"
grep -qx 'modprobe nvidia' "$LOG"
grep -qx 'node-check -I /usr/libexec/nvidia-nodes.py' "$LOG"
MODULE_CONFIG='options nvidia NVreg_DeviceFileGID=28 NVreg_EnableS0ixPowerManagement=0' run yes
grep -qx 'modprobe nvidia' "$LOG"
FAIL_CONFIG=yes run yes
grep -qx 'modprobe nvidia' "$LOG"
echo 's2idle [deep]' > "$tmp/sys/power/mem_sleep"
run yes
grep -qx 'modprobe nvidia' "$LOG"
echo '[s2idle]' > "$tmp/sys/power/mem_sleep"
echo 0x1234 > "$PCI/devices/card/device"
run yes
grep -qx 'modprobe nvidia' "$LOG"
echo 0x28e0 > "$PCI/devices/card/device"
echo OTHER > "$tmp/sys/class/dmi/id/board_name"
run yes
grep -qx 'modprobe nvidia' "$LOG"
echo 'NVIDIA PCI selection, scoped S0ix policy and device initialization passed'
