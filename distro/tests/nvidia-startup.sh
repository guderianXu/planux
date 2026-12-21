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
echo "${0##*/} $*" >> "$LOG"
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
echo 'NVIDIA PCI selection and device initialization passed'
