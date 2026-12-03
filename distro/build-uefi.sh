#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cache_dir=${PLANUX_CACHE_DIR:-"${HOME}/.cache/planux-dist"}
desktop_dir="${source_dir}/release/desktop-0.2"
desktop_build="${cache_dir}/output-desktop"
host_dir="${desktop_build}/host"
buildroot_dir="${cache_dir}/buildroot-2026.08.1"
release_dir="${source_dir}/release/uefi-0.2"
image=planux-uefi-x86_64.img
private_assets=0
sway=0
for option in "$@"; do
  case "$option" in
    --private-assets) private_assets=1 ;;
    --sway) sway=1 ;;
    *) echo 'Usage: build-uefi.sh [--private-assets] [--sway]' >&2; exit 2 ;;
  esac
done
if (( private_assets )); then
  release_dir="${source_dir}/release/uefi-private-0.2"
  image=planux-uefi-private-x86_64.img
fi
boot_options=
if (( sway )); then
  desktop_dir="${source_dir}/release/desktop-sway-0.2"
  release_dir="${release_dir%-0.2}-sway-0.2"
  image="${image%-x86_64.img}-sway-x86_64.img"
  boot_options=' planux.sway=1'
fi
work_dir="${cache_dir}/output-uefi"
kernel_version=6.18.63
kernel_hash=81764a545072d160748beff4d9de2e7d95aa9f16e8261110288f067a2cc61d71
kernel_archive="${cache_dir}/downloads/linux/linux-${kernel_version}.tar.xz"
kernel_src="${work_dir}/linux-${kernel_version}"
kernel_out="${work_dir}/kernel"
root_partuuid=983ce345-d06e-47ee-9c61-7df912fd2f5b
cross="${host_dir}/bin/x86_64-buildroot-linux-musl-"

if [[ ! -x ${cross}gcc || ! -f ${desktop_dir}/rootfs.ext4 || ! -f ${kernel_archive} ]]; then
  echo 'Build the Planux desktop image first with distro/build-desktop.sh.' >&2
  exit 1
fi
mkdir -p "${work_dir}" "${kernel_out}" "${release_dir}"
exec 8>"${work_dir}/.build.lock"
flock -n 8 || { echo 'A Planux UEFI build is already running.' >&2; exit 1; }
printf '%s  %s\n' "${kernel_hash}" "${kernel_archive}" | sha256sum -c -
if [[ ! -f ${kernel_src}/.planux-source-ready ]]; then
  tar -xf "${kernel_archive}" -C "${work_dir}"
  "${buildroot_dir}/support/scripts/apply-patches.sh" "${kernel_src}" \
    "${source_dir}/patches/linux/${kernel_version}" '*.patch'
  touch "${kernel_src}/.planux-source-ready"
fi

KCONFIG_CONFIG="${kernel_out}/.config" "${kernel_src}/scripts/kconfig/merge_config.sh" \
  -m -O "${kernel_out}" "${source_dir}/board/x86_64/linux.config" \
  "${source_dir}/board/x86_64/linux-uefi.fragment"
"${kernel_src}/scripts/config" --file "${kernel_out}/.config" --set-str CMDLINE \
  "root=PARTUUID=${root_partuuid} rootfstype=ext4 rootwait=25 rw console=ttyS0,115200 console=tty0 planux.native=1${boot_options}"
km=(make -C "${kernel_src}" O="${kernel_out}" ARCH=x86_64 CROSS_COMPILE="${cross}"
    HOSTCFLAGS="-I${host_dir}/include" "HOSTLDFLAGS=-L${host_dir}/lib -Wl,-rpath,${host_dir}/lib")
PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}" "${km[@]}" olddefconfig
for requested in CONFIG_EFI_STUB=y CONFIG_BLK_DEV_NVME=y CONFIG_SATA_AHCI=y \
    CONFIG_DRM_SIMPLEDRM=y CONFIG_DRM_I915=m CONFIG_DRM_XE=m CONFIG_DRM_AMDGPU=m; do
  grep -Fxq "${requested}" "${kernel_out}/.config" || {
    printf 'Kernel configuration has not enabled %s.\n' "${requested}" >&2
    exit 1
  }
done
PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}" "${km[@]}" \
  -j"${PLANUX_UEFI_JOBS:-$(nproc)}" bzImage modules

stage=$(mktemp -d "${work_dir}/image.XXXXXX")
trap 'rm -rf -- "${stage}"' EXIT
if (( private_assets )); then
  python3 "${source_dir}/tools/extract-desktop-assets.py" "${stage}/overlay/data/.planux-ui-assets"
fi
PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}" "${km[@]}" \
  INSTALL_MOD_PATH="${stage}/overlay" INSTALL_MOD_STRIP=1 modules_install
kernel_release=$(cat "${kernel_out}/include/config/kernel.release")
rm -f -- "${stage}/overlay/lib/modules/${kernel_release}/build"

firmware_dir="${desktop_build}/build/linux-firmware-20260810"
mkdir -p "${stage}/overlay/lib/firmware" "${stage}/overlay/sbin"
for vendor in amdgpu i915 xe; do
  cp -a -- "${firmware_dir}/${vendor}" "${stage}/overlay/lib/firmware/"
done
for license in LICENSE.amdgpu LICENSE.i915 LICENSE.xe; do
  cp -- "${firmware_dir}/LICENSES/${license}" "${stage}/overlay/lib/firmware/"
done
while read -r link target; do
  ln -s -- "${target}" "${stage}/overlay/lib/firmware/${link}"
done < <(sed -nE 's@^Link: ((amdgpu|i915|xe)/[^ ]+) -> ([^ ]+)$@\1 \3@p' "${firmware_dir}/WHENCE")

# Rebuild only init with the same musl toolchain as the verified desktop.
mkdir "${stage}/init"
cp -- "${source_dir}"/src/{Makefile,*.c,*.h} "${stage}/init/"
make -s -C "${stage}/init" CC="${cross}gcc" init
install -m 0755 "${stage}/init/init" "${stage}/overlay/sbin/init"
install -D -m 0755 "${source_dir}/board/x86_64/overlay-desktop/usr/bin/desktop-preview" \
  "${stage}/overlay/usr/bin/desktop-preview"

# These are host utilities built from source by the desktop Buildroot tree.
desktop_ref=$(awk '$1 == "PLANUX_DESKTOP_PREVIEW_VERSION" {print $3; exit}' \
  "${source_dir}/package/planux-desktop-preview/planux-desktop-preview.mk")
export PLANUX_DESKTOP_SOURCE_DIR="${desktop_build}/source-${desktop_ref}"
make -C "${buildroot_dir}" O="${desktop_build}" --no-print-directory \
  QT6_VERSION_MAJOR=6.12 QT6_VERSION=6.12.0 host-dosfstools host-mtools
export PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}"

exec 7>"${desktop_dir}/.image.lock"
flock -n 7 || { echo 'Stop the desktop VM before copying its release image.' >&2; exit 1; }
(cd "${desktop_dir}" && sha256sum -c SHA256SUMS)
cp --sparse=always "${desktop_dir}/rootfs.ext4" "${stage}/rootfs.ext4"
flock -u 7
truncate -s 3072M "${stage}/rootfs.ext4"
resize2fs "${stage}/rootfs.ext4" 3072M
python3 "${source_dir}/tools/update-uefi-rootfs.py" "${stage}/rootfs.ext4" "${stage}/overlay" "${kernel_release}"
e2fsck -fn "${stage}/rootfs.ext4"

truncate -s 64M "${stage}/esp.img"
mkfs.fat -F 32 -n PLANUXEFI "${stage}/esp.img"
mmd -i "${stage}/esp.img" ::/EFI ::/EFI/BOOT
mcopy -i "${stage}/esp.img" "${kernel_out}/arch/x86/boot/bzImage" ::/EFI/BOOT/BOOTX64.EFI

truncate -s 3138M "${stage}/${image}"
sgdisk --clear --disk-guid=23419c7e-fa50-4815-be35-137100ae6ae2 \
  --new=1:2048:+64M --typecode=1:ef00 --change-name=1:Planux-EFI \
  --new=2:133120:+3072M --typecode=2:8300 --change-name=2:Planux-Root \
  --partition-guid=2:"${root_partuuid}" "${stage}/${image}"
dd if="${stage}/esp.img" of="${stage}/${image}" bs=1M seek=1 conv=notrunc,sparse status=none
dd if="${stage}/rootfs.ext4" of="${stage}/${image}" bs=1M seek=65 conv=notrunc,sparse status=none
sgdisk -v "${stage}/${image}"

cp --sparse=always "${stage}/${image}" "${release_dir}/${image}.new"
mv -f -- "${release_dir}/${image}.new" "${release_dir}/${image}"
install -m 0644 "${kernel_out}/.config" "${release_dir}/linux.config"
(cd "${release_dir}" && sha256sum "${image}" linux.config > SHA256SUMS)
printf 'Planux UEFI image built in %s\n' "${release_dir}"
