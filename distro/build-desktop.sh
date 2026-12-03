#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "${source_dir}/.." && pwd)
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cache_dir=${PLANUX_CACHE_DIR:-"${HOME}/.cache/planux-dist"}
buildroot_version=2026.08.1
buildroot_hash=34fb7bea8a213ffde39cc02e61703391560f26e0850f03138c722d0b09880f2b
qt_version=6.12.0
buildroot_archive="${cache_dir}/downloads/buildroot-${buildroot_version}.tar.xz"
buildroot_dir="${cache_dir}/buildroot-${buildroot_version}"
output_dir="${cache_dir}/output-desktop"
release_dir="${source_dir}/release/desktop-0.2"
if [[ ${1:-} == --sway ]]; then
  release_dir="${source_dir}/release/desktop-sway-0.2"
  shift
fi
iris=${PLANUX_DESKTOP_INTEL_IRIS:-0}
if [[ ${iris} == 1 ]]; then
  output_dir="${output_dir}-iris"
  release_dir="${release_dir%-0.2}-iris-0.2"
fi
if (( $# != 0 )); then
  echo 'Usage: build-desktop.sh [--sway]' >&2
  exit 2
fi
desktop_submodule=3rdparty/plaos
desktop_checkout="${repo_dir}/${desktop_submodule}"
if ! desktop_ref=$(git -C "${repo_dir}" rev-parse --verify ":${desktop_submodule}" 2>/dev/null) ||
    [[ ! -e ${desktop_checkout}/.git ]] ||
    ! git -C "${desktop_checkout}" cat-file -e "${desktop_ref}:linux-desktop/CMakeLists.txt" 2>/dev/null; then
  printf 'Initialize the pinned desktop source: git submodule update --init -- %s\n' "${desktop_submodule}" >&2
  exit 1
fi
clash_submodule=3rdparty/clash-verge-rev
clash_checkout="${repo_dir}/${clash_submodule}"
if ! clash_ref=$(git -C "${repo_dir}" rev-parse --verify ":${clash_submodule}" 2>/dev/null) ||
    [[ ! -e ${clash_checkout}/.git ]] ||
    ! git -C "${clash_checkout}" cat-file -e "${clash_ref}:src-tauri/Cargo.toml" 2>/dev/null; then
  printf 'Initialize the pinned Clash Verge source: git submodule update --init -- %s\n' "${clash_submodule}" >&2
  exit 1
fi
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
export PLANUX_DESKTOP_SOURCE_REF="${desktop_ref}"
export PLANUX_DESKTOP_SOURCE_DIR="${output_dir}/source-submodule-${desktop_ref}"
if [[ ! -f ${PLANUX_DESKTOP_SOURCE_DIR}/linux-desktop/CMakeLists.txt ]]; then
  snapshot=$(mktemp -d "${output_dir}/desktop-source.XXXXXX")
  trap 'rm -rf -- "${snapshot}"' EXIT
  git -C "${desktop_checkout}" archive "${desktop_ref}" linux-desktop | tar -xf - -C "${snapshot}"
  mv -T -- "${snapshot}" "${PLANUX_DESKTOP_SOURCE_DIR}"
fi
export PLANUX_CLASH_VERGE_SOURCE_DIR="${output_dir}/clash-source-${clash_ref}"
if [[ ! -f ${PLANUX_CLASH_VERGE_SOURCE_DIR}/src-tauri/Cargo.toml ]]; then
  snapshot=$(mktemp -d "${output_dir}/clash-source.XXXXXX")
  trap 'rm -rf -- "${snapshot}"' EXIT
  git -C "${clash_checkout}" archive "${clash_ref}" | tar -xf - -C "${snapshot}"
  mv -T -- "${snapshot}" "${PLANUX_CLASH_VERGE_SOURCE_DIR}"
fi

desktop_defconfig="${output_dir}/planux-desktop.defconfig"
{
  sed \
    -e 's@^BR2_GLOBAL_PATCH_DIR=.*@BR2_GLOBAL_PATCH_DIR="$(BR2_EXTERNAL_PLANUX_PATH)/patches $(BR2_EXTERNAL_PLANUX_PATH)/patches-desktop"@' \
    -e 's@^BR2_ROOTFS_OVERLAY=.*@BR2_ROOTFS_OVERLAY="$(BR2_EXTERNAL_PLANUX_PATH)/board/x86_64/overlay-c $(BR2_EXTERNAL_PLANUX_PATH)/board/x86_64/overlay-desktop"@' \
    -e 's@^BR2_TARGET_ROOTFS_EXT2_SIZE=.*@BR2_TARGET_ROOTFS_EXT2_SIZE="2048M"@' \
    -e 's@^BR2_TARGET_ROOTFS_EXT2_LABEL=.*@BR2_TARGET_ROOTFS_EXT2_LABEL="planux-desktop"@' \
    "${source_dir}/configs/planux_c_x86_64_defconfig"
  cat "${source_dir}/configs/planux_desktop.fragment"
  if [[ ${iris} == 1 ]]; then
    cat "${source_dir}/configs/planux_desktop_iris.fragment"
  fi
} > "${desktop_defconfig}"

br=(make -C "${buildroot_dir}" O="${output_dir}" BR2_EXTERNAL="${source_dir}"
    QT6_VERSION_MAJOR="${qt_version%.*}" QT6_VERSION="${qt_version}")
"${br[@]}" BR2_DEFCONFIG="${desktop_defconfig}" defconfig
required=(BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW BR2_PACKAGE_QT6WAYLAND
    BR2_PACKAGE_WESTON_DRM BR2_PACKAGE_PLANUX_SWAY BR2_PACKAGE_DASH BR2_PACKAGE_QT6BASE_VULKAN
    BR2_PACKAGE_QT6BASE_OPENGL_ES2
    BR2_PACKAGE_PLANUX_GREETER BR2_PACKAGE_PLANUX_DESKTOP_MENU
    BR2_PACKAGE_PLANUX_CODEX BR2_PACKAGE_PLANUX_CLASH_VERGE
    BR2_PACKAGE_LIBGTK3_X11 BR2_PACKAGE_WEBKITGTK_WAYLAND
    BR2_PACKAGE_WEBKITGTK_HTTPS BR2_PACKAGE_WEBKITGTK_SANDBOX
    BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_RADEONSI
    BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_NOUVEAU BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_VIRGL)
if [[ ${iris} == 1 ]]; then
  required+=(BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_CROCUS BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_IRIS)
fi
for option in "${required[@]}"; do
  grep -Fxq "${option}=y" "${output_dir}/.config" || {
    printf 'Desktop build configuration has not enabled %s.\n' "${option}" >&2
    exit 1
  }
done

# Local package recipes and the pinned source are not tracked by Buildroot's
# package stamps. Invalidate them when this integration changes.
apps_stamp="${output_dir}/.planux-builtin-apps-config"
apps_config=$(
  {
    printf '%s\n' "${clash_ref}"
    find "${source_dir}/package/planux-codex" "${source_dir}/package/planux-clash-verge" \
      -type f -print0 | sort -z | xargs -0 sha256sum
  } | sha256sum
)
if [[ ! -f ${apps_stamp} || $(cat "${apps_stamp}") != "${apps_config}" ]]; then
  "${br[@]}" planux-codex-dirclean planux-clash-verge-dirclean
  printf '%s\n' "${apps_config}" > "${apps_stamp}"
fi

# Buildroot does not invalidate cached packages when their feature sets change.
graphics_stamp="${output_dir}/.planux-graphics-config"
graphics_config=$(grep -E '^BR2_PACKAGE_(MESA3D|LIBDRM|WLROOTS|LIBEPOXY|LIBGTK3)' "${output_dir}/.config" | sha256sum)
if [[ ! -f ${graphics_stamp} || $(cat "${graphics_stamp}") != "${graphics_config}" ]]; then
  "${br[@]}" libdrm-dirclean mesa3d-dirclean libepoxy-dirclean libgtk3-dirclean wlroots-dirclean
  # A previous Mesa build without GLX removes all staging GL headers,
  # including xorgproto's, while its installed stamp remains valid.
  "${br[@]}" xorgproto-reinstall
  printf '%s\n' "${graphics_config}" > "${graphics_stamp}"
fi
# GTK enables Cairo's zlib/PDF support, which older desktop caches lack.
cairo_stamp="${output_dir}/.planux-cairo-config"
cairo_config=$(grep -E '^BR2_PACKAGE_CAIRO' "${output_dir}/.config" | sha256sum)
if [[ ! -f ${cairo_stamp} || $(cat "${cairo_stamp}") != "${cairo_config}" ]]; then
  "${br[@]}" cairo-dirclean
  printf '%s\n' "${cairo_config}" > "${cairo_stamp}"
fi
# WebKit adds optional features to libraries already used by the desktop.
# Their installed stamps alone do not notice the newly selected dependencies.
runtime_stamp="${output_dir}/.planux-text-network-config"
runtime_config=$(grep -E '^BR2_PACKAGE_(ICU|BROTLI|NGHTTP2|LIBPSL)' "${output_dir}/.config" | sha256sum)
if [[ ! -f ${runtime_stamp} || $(cat "${runtime_stamp}") != "${runtime_config}" ]]; then
  "${br[@]}" harfbuzz-dirclean libxml2-dirclean freetype-dirclean libcurl-dirclean
  printf '%s\n' "${runtime_config}" > "${runtime_stamp}"
fi
"${br[@]}" planux-base-dirclean planux-desktop-preview-dirclean planux-sway-dirclean seatd-dirclean
"${br[@]}" -j"${PLANUX_DESKTOP_JOBS:-$(nproc)}"
python3 "${source_dir}/tools/check-builtin-apps.py" "${output_dir}/images/rootfs.ext4"

mkdir -p "${release_dir}"
exec 9>"${release_dir}/.image.lock"
flock -n 9 || { echo 'Stop the desktop VM before publishing the desktop image.' >&2; exit 1; }
install -m 0644 "${output_dir}/images/bzImage" "${release_dir}/bzImage"
cp --sparse=always "${output_dir}/images/rootfs.ext4" "${release_dir}/rootfs.ext4"
install -m 0644 "${output_dir}/.config" "${release_dir}/buildroot.config"
"${br[@]}" -s show-info > "${release_dir}/components.json"
(cd "${release_dir}" && sha256sum bzImage rootfs.ext4 buildroot.config components.json > SHA256SUMS)
printf 'Planux desktop image built in %s\n' "${release_dir}"
