#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
release_dir="${source_dir}/release/0.2"
data_disk="${source_dir}/release/data.qcow2"
data_marker="${source_dir}/release/.data-created"
sleep_dir="${source_dir}/release/sleep-vm"

if (( $# > 1 )) || { (( $# == 1 )) && [[ $1 != --hibernate ]]; }; then
  echo 'Usage: bash distro/run.sh [--hibernate]' >&2
  exit 2
fi

[[ -f "${release_dir}/bzImage" && -f "${release_dir}/rootfs.ext4" ]] || {
  echo 'Build Planux first: bash distro/build.sh' >&2
  exit 1
}
exec 9>"${source_dir}/release/.image.lock"
flock -n 9 || { echo 'Another Planux VM or image publish is active.' >&2; exit 1; }

if (( $# == 1 )); then
  qemu_version=$(qemu-system-x86_64 --version)
  qemu_version=${qemu_version%%$'\n'*}
  hibernate_after=${PLANUX_HIBERNATE_AFTER:-7200}
  [[ ${hibernate_after} =~ ^[1-9][0-9]{0,4}$ ]] && (( hibernate_after >= 5 && hibernate_after <= 86400 )) || {
    echo 'PLANUX_HIBERNATE_AFTER must be 5 to 86400 seconds.' >&2
    exit 2
  }
  if [[ ! -e ${sleep_dir} ]]; then
    stage=$(mktemp -d "${source_dir}/release/.sleep-vm.XXXXXX")
    raw=$(mktemp "${TMPDIR:-/tmp}/planux-sleep.XXXXXX")
    trap 'rm -f -- "${raw}" "${stage}/"{bzImage,rootfs.qcow2,data.qcow2,swap.qcow2,qemu-version}; rmdir -- "${stage}"' EXIT
    cp -- "${release_dir}/bzImage" "${stage}/bzImage"
    qemu-img convert -f raw -O qcow2 "${release_dir}/rootfs.ext4" "${stage}/rootfs.qcow2"
    truncate -s 1G "${raw}"
    mkfs.ext4 -F -q -L planux-data "${raw}"
    qemu-img convert -f raw -O qcow2 "${raw}" "${stage}/data.qcow2"
    truncate -s 0 "${raw}"
    truncate -s 3G "${raw}"
    mkswap -q -L planux-resume "${raw}"
    qemu-img convert -f raw -O qcow2 "${raw}" "${stage}/swap.qcow2"
    printf '%s\n' "${qemu_version}" > "${stage}/qemu-version"
    rm -f -- "${raw}"
    mv -T -- "${stage}" "${sleep_dir}"
    trap - EXIT
  fi
  for file in bzImage rootfs.qcow2 data.qcow2 swap.qcow2 qemu-version; do
    [[ -f ${sleep_dir}/${file} ]] || {
      echo "Hibernation VM file missing: ${sleep_dir}/${file}" >&2
      exit 1
    }
  done
  [[ $(cat -- "${sleep_dir}/qemu-version") == "${qemu_version}" ]] || {
    echo 'The hibernation VM needs the QEMU version that created it.' >&2
    exit 1
  }
  exec qemu-system-x86_64 \
    -enable-kvm -machine pc -cpu host -m 2048 -smp 2 \
    -kernel "${sleep_dir}/bzImage" \
    -append "root=/dev/vda rw console=ttyS0,115200 resume=/dev/vdc resumewait planux.hibernate_after=${hibernate_after}" \
    -drive "file=${sleep_dir}/rootfs.qcow2,if=virtio,format=qcow2" \
    -drive "file=${sleep_dir}/data.qcow2,if=virtio,format=qcow2" \
    -drive "file=${sleep_dir}/swap.qcow2,if=virtio,format=qcow2" \
    -nographic -no-reboot
fi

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

# The PC machine supports repeated ACPI S3 cycles with the QEMU 8.2 firmware.
qemu-system-x86_64 \
  -enable-kvm -machine pc -cpu host -m 2048 -smp 2 \
  -kernel "${release_dir}/bzImage" \
  -append 'root=/dev/vda rw console=ttyS0,115200' \
  -drive "file=${runtime_disk},if=virtio,format=qcow2" \
  -drive "file=${data_disk},if=virtio,format=qcow2" \
  -nographic -no-reboot
