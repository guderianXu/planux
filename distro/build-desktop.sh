#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cache_dir=${PLANUX_CACHE_DIR:-"${HOME}/.cache/planux-dist"}
buildroot_version=2026.08.1
buildroot_hash=34fb7bea8a213ffde39cc02e61703391560f26e0850f03138c722d0b09880f2b
qt_version=6.12.0
desktop_ref=b1396634687e7aa69787d009e118af5c4059377a
desktop_hash=35b6f67b5eebdec5ee83577e6d715a55699653c7ae37efc089d7c2eeb304835d
buildroot_archive="${cache_dir}/downloads/buildroot-${buildroot_version}.tar.xz"
buildroot_dir="${cache_dir}/buildroot-${buildroot_version}"
output_dir="${cache_dir}/output-desktop"
release_dir="${source_dir}/release/desktop-0.2"
if [[ ${1:-} == --sway ]]; then
  release_dir="${source_dir}/release/desktop-sway-0.2"
  shift
fi
desktop_archive=${1:-"${cache_dir}/desktop-src/${desktop_ref}.tar.gz"}

if (( $# > 1 )); then
  echo 'Usage: build-desktop.sh [--sway] [pinned-desktop-source-archive]' >&2
  exit 2
fi
if [[ ! -f ${desktop_archive} ]]; then
  printf 'Desktop source archive missing: %s\n' "${desktop_archive}" >&2
  printf 'Fetch the authorized GitHub archive for commit %s.\n' "${desktop_ref}" >&2
  exit 1
fi
printf '%s  %s\n' "${desktop_hash}" "${desktop_archive}" | sha256sum -c -
mkdir -p "${cache_dir}/downloads" "${output_dir}"
exec 8>"${output_dir}/.build.lock"
flock -n 8 || { echo 'A Planux desktop build is already running.' >&2; exit 1; }

if [[ ! -d ${buildroot_dir} ]]; then
  if [[ ! -f ${buildroot_archive} ]]; then
    curl -fL --retry 3 -o "${buildroot_archive}" \
      "https://buildroot.org/downloads/buildroot-${buildroot_version}.tar.xz"
  fi
  printf '%s  %s\n' "${buildroot_hash}" "${buildroot_archive}" | sha256sum -c -
  tar -xf "${buildroot_archive}" -C "${cache_dir}"
fi
export BR2_DL_DIR="${cache_dir}/downloads"
export PLANUX_DESKTOP_SOURCE_DIR="${output_dir}/source-${desktop_ref}"
if [[ ! -f ${PLANUX_DESKTOP_SOURCE_DIR}/linux-desktop/CMakeLists.txt ]]; then
  mkdir -p "${PLANUX_DESKTOP_SOURCE_DIR}"
  tar -xzf "${desktop_archive}" --strip-components=1 -C "${PLANUX_DESKTOP_SOURCE_DIR}" \
    --wildcards '*/linux-desktop'
fi

desktop_defconfig="${output_dir}/planux-desktop.defconfig"
{
  sed \
    -e 's@^BR2_GLOBAL_PATCH_DIR=.*@BR2_GLOBAL_PATCH_DIR="$(BR2_EXTERNAL_PLANUX_PATH)/patches $(BR2_EXTERNAL_PLANUX_PATH)/patches-desktop"@' \
    -e 's@^BR2_ROOTFS_OVERLAY=.*@BR2_ROOTFS_OVERLAY="$(BR2_EXTERNAL_PLANUX_PATH)/board/x86_64/overlay-c $(BR2_EXTERNAL_PLANUX_PATH)/board/x86_64/overlay-desktop"@' \
    -e 's@^BR2_TARGET_ROOTFS_EXT2_SIZE=.*@BR2_TARGET_ROOTFS_EXT2_SIZE="1024M"@' \
    -e 's@^BR2_TARGET_ROOTFS_EXT2_LABEL=.*@BR2_TARGET_ROOTFS_EXT2_LABEL="planux-desktop"@' \
    "${source_dir}/configs/planux_c_x86_64_defconfig"
  cat "${source_dir}/configs/planux_desktop.fragment"
} > "${desktop_defconfig}"

br=(make -C "${buildroot_dir}" O="${output_dir}" BR2_EXTERNAL="${source_dir}"
    QT6_VERSION_MAJOR="${qt_version%.*}" QT6_VERSION="${qt_version}")
"${br[@]}" BR2_DEFCONFIG="${desktop_defconfig}" defconfig
for option in BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW BR2_PACKAGE_QT6WAYLAND \
    BR2_PACKAGE_WESTON_DRM BR2_PACKAGE_PLANUX_SWAY BR2_PACKAGE_DASH BR2_PACKAGE_QT6BASE_VULKAN; do
  grep -Fxq "${option}=y" "${output_dir}/.config" || {
    printf 'Desktop build configuration has not enabled %s.\n' "${option}" >&2
    exit 1
  }
done

"${br[@]}" planux-base-dirclean planux-desktop-preview-dirclean seatd-dirclean
"${br[@]}" -j"${PLANUX_DESKTOP_JOBS:-$(nproc)}"

mkdir -p "${release_dir}"
exec 9>"${release_dir}/.image.lock"
flock -n 9 || { echo 'Stop the desktop VM before publishing the desktop image.' >&2; exit 1; }
install -m 0644 "${output_dir}/images/bzImage" "${release_dir}/bzImage"
cp --sparse=always "${output_dir}/images/rootfs.ext4" "${release_dir}/rootfs.ext4"
install -m 0644 "${output_dir}/.config" "${release_dir}/buildroot.config"
"${br[@]}" -s show-info > "${release_dir}/components.json"
(cd "${release_dir}" && sha256sum bzImage rootfs.ext4 buildroot.config components.json > SHA256SUMS)
printf 'Planux desktop image built in %s\n' "${release_dir}"
