#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
release_dir="${source_dir}/release/0.1"
data_disk="${source_dir}/release/data.qcow2"
data_marker="${source_dir}/release/.data-created"

[[ -f "${release_dir}/bzImage" && -f "${release_dir}/rootfs.ext4" ]] || {
  echo 'Build Planux first: bash distro/build.sh' >&2
  exit 1
}
exec 9>"${source_dir}/release/.image.lock"
flock -n 9 || { echo 'Another Planux VM or image publish is active.' >&2; exit 1; }

if [[ ! -f "${data_disk}" ]]; then
  if [[ -e "${data_marker}" ]]; then
    echo "Persistent data disk is missing: ${data_disk}" >&2
    exit 1
  fi
  raw_disk=$(mktemp "${TMPDIR:-/tmp}/planux-data.XXXXXX")
  trap 'rm -f -- "${raw_disk}"' EXIT
  truncate -s 1G "${raw_disk}"
  mkfs.ext4 -F -q -L planux-data "${raw_disk}"
  qemu-img convert -f raw -O qcow2 "${raw_disk}" "${data_disk}"
  rm -f -- "${raw_disk}"
  trap - EXIT
  : > "${data_marker}"
  echo "Created persistent data disk: ${data_disk}"
fi
: > "${data_marker}"

runtime_dir=$(mktemp -d "${TMPDIR:-/tmp}/planux-run.XXXXXX")
runtime_disk="${runtime_dir}/rootfs.qcow2"
trap 'rm -f -- "${runtime_disk}"; rmdir -- "${runtime_dir}"' EXIT
qemu-img create -q -f qcow2 -F raw -b "${release_dir}/rootfs.ext4" "${runtime_disk}"

qemu-system-x86_64 \
  -enable-kvm -machine q35 -cpu host -m 2048 -smp 2 \
  -kernel "${release_dir}/bzImage" \
  -append 'root=/dev/vda rw console=ttyS0,115200' \
  -drive "file=${runtime_disk},if=virtio,format=qcow2" \
  -drive "file=${data_disk},if=virtio,format=qcow2" \
  -netdev user,id=net0 -device virtio-net-pci,netdev=net0 \
  -nographic -no-reboot
