#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
release_dir="${source_dir}/release/desktop-0.2"

[[ -f ${release_dir}/bzImage && -f ${release_dir}/rootfs.ext4 ]] || {
  echo 'Build the desktop image first with distro/build-desktop.sh.' >&2
  exit 1
}
exec 9>"${release_dir}/.image.lock"
flock -n 9 || { echo 'The desktop image is in use.' >&2; exit 1; }

runtime_dir=$(mktemp -d "${TMPDIR:-/tmp}/planux-desktop.XXXXXX")
root="${runtime_dir}/root.qcow2"
data="${runtime_dir}/data.ext4"
trap 'rm -f -- "${root}" "${data}"; rmdir -- "${runtime_dir}"' EXIT
qemu-img create -q -f qcow2 -F raw -b "${release_dir}/rootfs.ext4" "${root}"
truncate -s 256M "${data}"
mkfs.ext4 -q -F "${data}"

qmp=()
if [[ -n ${PLANUX_DESKTOP_QMP_SOCKET:-} ]]; then
  qmp=(-qmp "unix:${PLANUX_DESKTOP_QMP_SOCKET},server=on,wait=off")
fi
qemu-system-x86_64 \
  -enable-kvm -machine pc -cpu host -m 2048 -smp 4 \
  -kernel "${release_dir}/bzImage" \
  -append 'root=/dev/vda rw console=ttyS0,115200' \
  -drive "file=${root},if=virtio,format=qcow2" \
  -drive "file=${data},if=virtio,format=raw" \
  -vga none -device virtio-vga,xres=1280,yres=800 \
  -device virtio-keyboard-pci -device virtio-tablet-pci \
  -nic none -serial stdio -monitor none -no-reboot \
  -display "${PLANUX_DESKTOP_DISPLAY:-gtk}" "${qmp[@]}"
