#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
release_dir="${source_dir}/release/desktop-0.2"
boot_options=
default_video=virtio
if [[ $# -eq 1 && $1 == --sway ]]; then
  release_dir="${source_dir}/release/desktop-sway-0.2"
  boot_options=' planux.sway=1'
  default_video=std
elif (( $# != 0 )); then
  echo 'Usage: run-desktop.sh [--sway]' >&2
  exit 2
fi
if [[ ${PLANUX_DESKTOP_INTEL_IRIS:-0} == 1 ]]; then
  release_dir="${release_dir%-0.2}-iris-0.2"
fi
case "${PLANUX_DESKTOP_RENDERER:-software}" in
  software) ;;
  gpu) boot_options+=' planux.render=gpu' ;;
  *) echo 'PLANUX_DESKTOP_RENDERER must be software or gpu.' >&2; exit 2 ;;
esac
case "${PLANUX_DESKTOP_VIDEO:-${default_video}}" in
  virtio) video=(-vga none -device virtio-vga,xres=1280,yres=800) ;;
  std) video=(-vga none -device VGA,xres=1280,yres=800) ;;
  *) echo 'PLANUX_DESKTOP_VIDEO must be virtio or std.' >&2; exit 2 ;;
esac

[[ -f ${release_dir}/bzImage && -f ${release_dir}/rootfs.ext4 ]] || {
  echo 'Build the desktop image first with distro/build-desktop.sh.' >&2
  exit 1
}
exec 9>"${release_dir}/.image.lock"
flock -n 9 || { echo 'The desktop image is in use.' >&2; exit 1; }

runtime_dir=$(mktemp -d "${TMPDIR:-/tmp}/planux-desktop.XXXXXX")
root="${runtime_dir}/root.qcow2"
data="${runtime_dir}/data.ext4"
seed="${runtime_dir}/data-seed"
trap 'rm -rf -- "${runtime_dir}"' EXIT
qemu-img create -q -f qcow2 -F raw -b "${release_dir}/rootfs.ext4" "${root}"
mkdir "${seed}"
python3 "${source_dir}/tools/extract-desktop-assets.py" --if-present "${seed}/.planux-ui-assets"
truncate -s 256M "${data}"
mkfs.ext4 -q -F -d "${seed}" "${data}"

qmp=()
if [[ -n ${PLANUX_DESKTOP_QMP_SOCKET:-} ]]; then
  qmp=(-qmp "unix:${PLANUX_DESKTOP_QMP_SOCKET},server=on,wait=off")
fi
qemu-system-x86_64 \
  -enable-kvm -machine pc -cpu host -m 2048 -smp 4 \
  -kernel "${release_dir}/bzImage" \
  -append "root=/dev/vda rw console=ttyS0,115200${boot_options}" \
  -drive "file=${root},if=virtio,format=qcow2" \
  -drive "file=${data},if=virtio,format=raw" \
  "${video[@]}" \
  -device virtio-keyboard-pci -device virtio-tablet-pci \
  -nic none -serial stdio -monitor none -no-reboot \
  -display "${PLANUX_DESKTOP_DISPLAY:-gtk}" "${qmp[@]}"
