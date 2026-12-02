#!/usr/bin/env bash
set -euo pipefail

vm_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
kernel="$vm_dir/out/bzImage"
initramfs="$vm_dir/out/initramfs.cpio.gz"
disk="$vm_dir/out/rootfs.qcow2"

[[ -f "$kernel" ]] || {
  echo "Build the kernel first: bash $vm_dir/build.sh" >&2
  exit 1
}
command -v qemu-system-x86_64 >/dev/null || {
  echo "qemu-system-x86_64 is not installed" >&2
  exit 1
}

if [[ -r /dev/kvm && -w /dev/kvm ]]; then
  accel=kvm
else
  accel=tcg
fi

if [[ "${1:-}" == "--smoke" ]]; then
  [[ -f "$initramfs" ]] || { echo "Missing $initramfs" >&2; exit 1; }
  exec qemu-system-x86_64 \
    -machine q35,accel="$accel" -m 1024 -smp 2 \
    -kernel "$kernel" -initrd "$initramfs" \
    -append "console=ttyS0 rdinit=/init panic=-1 planux.smoke=1" \
    -nographic -monitor none -no-reboot -nic none
fi

[[ -f "$disk" ]] || {
  echo "Build the minimal root disk first: bash $vm_dir/build.sh" >&2
  exit 1
}
exec qemu-system-x86_64 \
  -machine q35,accel="$accel" -m 512 -smp 1 \
  -kernel "$kernel" \
  -drive "file=$disk,format=qcow2,if=virtio,cache=writeback" \
  -append "console=ttyS0,115200n8 root=/dev/vda rw rootwait init=/init panic=-1 ${*}" \
  -nographic -monitor none -no-reboot -nic none
