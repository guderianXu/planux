#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cache_dir=${PLANUX_CACHE_DIR:-"${HOME}/.cache/planux-dist"}
[[ $cache_dir == /* ]] || cache_dir="$PWD/$cache_dir"
source "${source_dir}/tools/desktop-paths.sh"
desktop_dir="${source_dir}/release/${desktop_release}"
buildroot_dir="${cache_dir}/buildroot-2026.08.1"
release_dir="${source_dir}/release/uefi-0.2"
image=planux-uefi-x86_64.img
private_assets=0
session=
renderer=${PLANUX_UEFI_RENDERER:-auto}
swap_mib=${PLANUX_UEFI_SWAP_MIB:-}
for option in "$@"; do
  case "$option" in
    --private-assets) private_assets=1 ;;
    --plaos) session=plaos ;;
    *) echo 'Usage: build-uefi.sh [--private-assets] [--plaos]' >&2; exit 2 ;;
  esac
done
if (( private_assets )); then
  release_dir="${source_dir}/release/uefi-private-0.2"
  image=planux-uefi-private-x86_64.img
fi
# Preserve the existing unsuffixed output names for the default session.
if [[ -n $session ]]; then
  release_dir="${release_dir%-0.2}-$session-0.2"
  image="${image%-x86_64.img}-$session-x86_64.img"
fi
session=${session:-plaos}
boot_options=" planux.desktop=$session"
release_dir="${release_dir%-0.2}${iris_suffix}-0.2"
image="${image%-x86_64.img}${iris_suffix}-x86_64.img"
case "${renderer}" in
  auto) ;;
  software)
    boot_options+=' planux.render=software'
    ;;
  gpu)
    release_dir="${release_dir%-0.2}-gpu-0.2"
    image="${image%-x86_64.img}-gpu-x86_64.img"
    boot_options+=' planux.render=gpu'
    ;;
  *) echo 'PLANUX_UEFI_RENDERER must be auto, software or gpu.' >&2; exit 2 ;;
esac
swap_partuuid=741bdfc0-bb8a-4b12-a3dd-2153c3ede29c
if [[ -n ${swap_mib} ]]; then
  if [[ ! ${swap_mib} =~ ^[1-9][0-9]{0,5}$ ]]; then
    echo 'PLANUX_UEFI_SWAP_MIB requires a size from 1 to 999999 MiB.' >&2
    exit 2
  fi
  release_dir="${release_dir%-0.2}-hibernate-0.2"
  image="${image%-x86_64.img}-hibernate-x86_64.img"
  boot_options+=" resume=PARTUUID=${swap_partuuid} resumewait"
fi
desktop_build="${cache_dir}/${desktop_output}"
host_dir="${desktop_build}/host"
release_dir="${release_dir%-0.2}-nvidia-0.2"
image="${image%-x86_64.img}-nvidia-x86_64.img"
work_dir="${cache_dir}/${uefi_output}"
kernel_version=6.18.63
kernel_hash=81764a545072d160748beff4d9de2e7d95aa9f16e8261110288f067a2cc61d71
kernel_archive="${cache_dir}/downloads/linux/linux-${kernel_version}.tar.xz"
kernel_src="${work_dir}/linux-${kernel_version}"
kernel_out="${work_dir}/kernel"
root_partuuid=983ce345-d06e-47ee-9c61-7df912fd2f5b
cross="${host_dir}/bin/x86_64-buildroot-linux-gnu-"

if [[ ! -x ${cross}gcc || ! -f ${desktop_dir}/rootfs.ext4 || ! -f ${kernel_archive} ]]; then
  echo 'Build the Planux desktop image first with distro/build-desktop.sh.' >&2
  exit 1
fi
python3 "${source_dir}/tools/check-builtin-apps.py" "${desktop_dir}/rootfs.ext4"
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

# merge_config.sh creates scratch files in its working directory even with
# -O. The checkout may be mounted read-only by the native release builder.
(
  cd "${kernel_out}"
  KCONFIG_CONFIG="${kernel_out}/.config" "${kernel_src}/scripts/kconfig/merge_config.sh" \
    -m -O "${kernel_out}" "${source_dir}/board/x86_64/linux.config" \
    "${source_dir}/board/x86_64/linux-uefi.fragment"
)
console_options='console=tty0 quiet'
"${kernel_src}/scripts/config" --file "${kernel_out}/.config" --set-str CMDLINE \
  "root=PARTUUID=${root_partuuid} rootfstype=ext4 rootwait=25 rw ${console_options}${boot_options}"
# Resolve host tools before Buildroot's target pkg-config enters PATH.
# certs/extract-cert links against the build machine's libcrypto.
host_pkg_config=$(command -v pkg-config)
km=(make -C "${kernel_src}" O="${kernel_out}" ARCH=x86_64 CROSS_COMPILE="${cross}"
    HOSTPKG_CONFIG="${host_pkg_config}"
    HOSTCFLAGS="-I${host_dir}/include" "HOSTLDFLAGS=-L${host_dir}/lib -Wl,-rpath,${host_dir}/lib")
PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}" "${km[@]}" olddefconfig
for requested in CONFIG_EFI_STUB=y CONFIG_BLK_DEV_NVME=y CONFIG_SATA_AHCI=y \
    CONFIG_X86_INTEL_PSTATE=y CONFIG_SCHED_SMT=y CONFIG_SCHED_CLUSTER=y \
    CONFIG_SCHED_MC_PRIO=y CONFIG_INTEL_HFI_THERMAL=y CONFIG_INT340X_THERMAL=y CONFIG_INTEL_RAPL=y \
    CONFIG_INTEL_VSEC=y CONFIG_INTEL_PMT_TELEMETRY=y CONFIG_INTEL_PMC_CORE=y CONFIG_DYNAMIC_DEBUG=y \
    CONFIG_PCIEPORTBUS=y CONFIG_PCIE_PME=y CONFIG_HOTPLUG_PCI_PCIE=y CONFIG_USB4=y \
    CONFIG_INTEL_IOMMU=y CONFIG_INTEL_IOMMU_DEFAULT_ON=y CONFIG_IRQ_REMAP=y \
    CONFIG_PM_SLEEP_DEBUG=y CONFIG_SWAP=y CONFIG_HIBERNATION=y CONFIG_SUSPEND=y \
    CONFIG_RTC_CLASS=y CONFIG_RTC_DRV_CMOS=y CONFIG_EXT4_FS=y \
    CONFIG_R8169=m CONFIG_REALTEK_PHY=m CONFIG_IWLWIFI=m CONFIG_IWLMVM=m \
    CONFIG_TUN=y CONFIG_IP_MULTIPLE_TABLES=y CONFIG_IPV6_MULTIPLE_TABLES=y CONFIG_EXT4_FS_SECURITY=y \
    CONFIG_EFIVAR_FS=y CONFIG_VFAT_FS=y CONFIG_NLS_CODEPAGE_437=y CONFIG_NLS_ISO8859_1=y \
    CONFIG_NTFS3_FS=y CONFIG_EXFAT_FS=y CONFIG_EXT4_USE_FOR_EXT2=y CONFIG_XFS_FS=y CONFIG_BTRFS_FS=y \
    CONFIG_X86_INTEL_LPSS=y CONFIG_COMMON_CLK=y CONFIG_MFD_INTEL_LPSS_PCI=y \
    CONFIG_PINCTRL_TIGERLAKE=y CONFIG_GPIOLIB=y CONFIG_GPIO_ACPI=y \
    CONFIG_I2C_DESIGNWARE_CORE=y CONFIG_I2C_DESIGNWARE_PLATFORM=y \
    CONFIG_I2C_HID_ACPI=y CONFIG_HID_MULTITOUCH=y CONFIG_INPUT_EVDEV=y \
    CONFIG_NVIDIA_WMI_EC_BACKLIGHT=m CONFIG_ASUS_WMI=m CONFIG_ASUS_NB_WMI=m \
    '# CONFIG_CMDLINE_OVERRIDE is not set' \
    CONFIG_DRM_SIMPLEDRM=y CONFIG_FB_DEVICE=y CONFIG_DRM_I915=m CONFIG_DRM_XE=m CONFIG_DRM_AMDGPU=m; do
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
PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}" bash "${source_dir}/tools/build-nvidia-modules.sh" \
    "${kernel_src}" "${kernel_out}" "${cross}" "${stage}/nvidia"
PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}" bash "${source_dir}/tools/index-nvidia-modules.sh" \
    "${stage}/nvidia/kernel-open" "${stage}/overlay" "${kernel_release}" "${cross}"

firmware_dir="${desktop_build}/build/linux-firmware-20260810"
mkdir -p "${stage}/overlay/lib/firmware"
for vendor in amdgpu i915 xe; do
  cp -a -- "${firmware_dir}/${vendor}" "${stage}/overlay/lib/firmware/"
done
for license in LICENSE.amdgpu LICENSE.i915 LICENSE.xe; do
  cp -- "${firmware_dir}/LICENSES/${license}" "${stage}/overlay/lib/firmware/"
done
while read -r link target; do
  mkdir -p -- "${stage}/overlay/lib/firmware/${link%/*}"
  ln -s -- "${target}" "${stage}/overlay/lib/firmware/${link}"
done < <(sed -nE 's@^Link: ((amdgpu|i915|xe)/[^ ]+) -> ([^ ]+)$@\1 \3@p' "${firmware_dir}/WHENCE")

# These are host utilities built from source by the desktop Buildroot tree.
make -C "${buildroot_dir}" O="${desktop_build}" --no-print-directory \
  QT6_VERSION_MAJOR=6.12 QT6_VERSION=6.12.0 host-dosfstools host-mtools
export PATH="${host_dir}/bin:${host_dir}/sbin:${PATH}"

exec 7>"${desktop_dir}/.image.lock"
flock -n 7 || { echo 'The desktop release is being updated by another build.' >&2; exit 1; }
(cd "${desktop_dir}" && sha256sum -c SHA256SUMS)
cp --sparse=always "${desktop_dir}/rootfs.ext4" "${stage}/rootfs.ext4"
flock -u 7
root_start_mib=65
root_size_mib=7936
swap_start_mib=$((root_start_mib + root_size_mib))
truncate -s "${root_size_mib}M" "${stage}/rootfs.ext4"
resize2fs "${stage}/rootfs.ext4" "${root_size_mib}M"
cp "${kernel_out}/arch/x86/boot/bzImage" "${stage}/overlay/install-kernel.efi"
python3 "${source_dir}/tools/update-uefi-rootfs.py" "${stage}/rootfs.ext4" "${stage}/overlay" "${kernel_release}"
e2fsck -fn "${stage}/rootfs.ext4"

truncate -s 64M "${stage}/esp.img"
mkfs.fat -F 32 -n PLANUXEFI "${stage}/esp.img"
mmd -i "${stage}/esp.img" ::/EFI ::/EFI/BOOT
mcopy -i "${stage}/esp.img" "${kernel_out}/arch/x86/boot/bzImage" ::/EFI/BOOT/BOOTX64.EFI

swap_partition=()
if [[ -n ${swap_mib} ]]; then
  truncate -s "${swap_mib}M" "${stage}/swap.img"
  mkswap -q -L planux-resume "${stage}/swap.img"
  swap_partition=(--new=3:"$((swap_start_mib * 2048))":+"${swap_mib}M"
    --typecode=3:8200 --change-name=3:Planux-Swap --partition-guid=3:"${swap_partuuid}")
fi
truncate -s "$((swap_start_mib + ${swap_mib:-0} + 1))M" "${stage}/${image}"
sgdisk --clear --disk-guid=23419c7e-fa50-4815-be35-137100ae6ae2 \
  --new=1:2048:+64M --typecode=1:ef00 --change-name=1:Planux-EFI \
  --new=2:"$((root_start_mib * 2048))":+"${root_size_mib}M" --typecode=2:8300 --change-name=2:Planux-Root \
  --partition-guid=2:"${root_partuuid}" "${swap_partition[@]}" "${stage}/${image}"
dd if="${stage}/esp.img" of="${stage}/${image}" bs=1M seek=1 conv=notrunc,sparse status=none
dd if="${stage}/rootfs.ext4" of="${stage}/${image}" bs=1M seek="${root_start_mib}" conv=notrunc,sparse status=none
if [[ -n ${swap_mib} ]]; then
  # mkswap writes its header in the first page. The sparse image already
  # contains zeroes throughout the remaining swap area.
  dd if="${stage}/swap.img" of="${stage}/${image}" bs=1M count=1 seek="${swap_start_mib}" conv=notrunc,sparse status=none
fi
sgdisk -v "${stage}/${image}"

cp --sparse=always "${stage}/${image}" "${release_dir}/${image}.new"
mv -f -- "${release_dir}/${image}.new" "${release_dir}/${image}"
install -m 0644 "${kernel_out}/.config" "${release_dir}/linux.config"
(cd "${release_dir}" && sha256sum "${image}" linux.config > SHA256SUMS)
printf 'Planux UEFI image built in %s\n' "${release_dir}"
