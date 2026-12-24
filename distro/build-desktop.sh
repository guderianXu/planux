#!/usr/bin/env bash
set -euo pipefail

source_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
repo_dir=$(cd -- "${source_dir}/.." && pwd)
export PLANUX_WINDOWS_GIT="$(command -v git.exe || true)"
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cache_dir=${PLANUX_CACHE_DIR:-"${HOME}/.cache/planux-dist"}
buildroot_version=2026.08.1
buildroot_hash=34fb7bea8a213ffde39cc02e61703391560f26e0850f03138c722d0b09880f2b
qt_version=6.12.0
buildroot_archive="${cache_dir}/downloads/buildroot-${buildroot_version}.tar.xz"
buildroot_dir="${cache_dir}/buildroot-${buildroot_version}"
source "${source_dir}/tools/desktop-paths.sh"
if (( $# != 0 )); then
  echo 'Usage: build-desktop.sh' >&2
  exit 2
fi
output_dir="${cache_dir}/${desktop_output}"
release_dir="${source_dir}/release/${desktop_release}"
desktop_submodule=3rdparty/plaos
desktop_checkout="${repo_dir}/${desktop_submodule}"
if ! desktop_ref=$(git -C "${repo_dir}" rev-parse --verify ":${desktop_submodule}" 2>/dev/null) ||
    [[ ! -e ${desktop_checkout}/.git ]] ||
    ! git -C "${desktop_checkout}" cat-file -e "${desktop_ref}:linux-desktop/CMakeLists.txt" 2>/dev/null; then
  printf 'Initialize the pinned desktop source: git submodule update --init -- %s\n' "${desktop_submodule}" >&2
  exit 1
fi
plafox_submodule=3rdparty/plafox
plafox_checkout="${repo_dir}/${plafox_submodule}"
if ! plafox_ref=$(git -C "${repo_dir}" rev-parse --verify ":${plafox_submodule}" 2>/dev/null) ||
    [[ ! -e ${plafox_checkout}/.git ]] ||
    ! git -C "${plafox_checkout}" cat-file -e "${plafox_ref}:browser/branding/plafox/moz.build" 2>/dev/null; then
  printf 'Initialize Plafox: git submodule update --init -- %s\n' "${plafox_submodule}" >&2
  exit 1
fi
plaagent_submodule=3rdparty/plaagent
plaagent_checkout="${repo_dir}/${plaagent_submodule}"
if ! plaagent_ref=$(git -C "${repo_dir}" rev-parse --verify ":${plaagent_submodule}" 2>/dev/null) ||
    [[ ! -e ${plaagent_checkout}/.git ]] ||
    ! git -C "${plaagent_checkout}" cat-file -e "${plaagent_ref}:CMakeLists.txt" 2>/dev/null; then
  printf 'Initialize PlaAgent: git submodule update --init -- %s\n' "${plaagent_submodule}" >&2
  exit 1
fi
placv_submodule=3rdparty/placv
placv_checkout="${repo_dir}/${placv_submodule}"
if ! placv_ref=$(git -C "${repo_dir}" rev-parse --verify ":${placv_submodule}" 2>/dev/null) ||
    [[ ! -e ${placv_checkout}/.git ]] ||
    ! git -C "${placv_checkout}" cat-file -e "${placv_ref}:src/io/tiff_pyramid.cpp" 2>/dev/null; then
  printf 'Initialize the pinned PlaCV source: git submodule update --init -- %s\n' "${placv_submodule}" >&2
  exit 1
fi
pladesk_submodule=3rdparty/pladesk
pladesk_checkout="${repo_dir}/${pladesk_submodule}"
if ! pladesk_ref=$(git -C "${repo_dir}" rev-parse --verify ":${pladesk_submodule}" 2>/dev/null) ||
    [[ ! -e ${pladesk_checkout}/.git ]] ||
    ! git -C "${pladesk_checkout}" cat-file -e "${pladesk_ref}:src/rdp/FreeRdpBackend.cpp" 2>/dev/null; then
  printf 'Initialize PlaDesk: git submodule update --init -- %s\n' "${pladesk_submodule}" >&2
  exit 1
fi
placode_submodule=3rdparty/placode
placode_checkout="${repo_dir}/${placode_submodule}"
if ! placode_ref=$(git -C "${repo_dir}" rev-parse --verify ":${placode_submodule}" 2>/dev/null) ||
    [[ ! -e ${placode_checkout}/.git ]] ||
    ! git -C "${placode_checkout}" cat-file -e "${placode_ref}:src/mainImpl.ts" 2>/dev/null; then
  printf 'Initialize the pinned Placode source: git submodule update --init -- %s\n' "${placode_submodule}" >&2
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
export PLANUX_PLAAGENT_SOURCE_DIR="${output_dir}/plaagent-source-${plaagent_ref}"
if [[ ! -f ${PLANUX_PLAAGENT_SOURCE_DIR}/CMakeLists.txt ]]; then
  snapshot=$(mktemp -d "${output_dir}/plaagent-source.XXXXXX")
  trap 'rm -rf -- "${snapshot}"' EXIT
  git -C "${plaagent_checkout}" archive "${plaagent_ref}" | tar -xf - -C "${snapshot}"
  mv -T -- "${snapshot}" "${PLANUX_PLAAGENT_SOURCE_DIR}"
fi
export PLANUX_PLADESK_SOURCE_REF="${pladesk_ref}"
export PLANUX_PLADESK_SOURCE_DIR="${output_dir}/pladesk-source-${pladesk_ref}"
if [[ ! -f ${PLANUX_PLADESK_SOURCE_DIR}/CMakeLists.txt ]]; then
  snapshot=$(mktemp -d "${output_dir}/pladesk-source.XXXXXX")
  trap 'rm -rf -- "${snapshot}"' EXIT
  git -C "${pladesk_checkout}" archive "${pladesk_ref}" | tar -xf - -C "${snapshot}"
  mv -T -- "${snapshot}" "${PLANUX_PLADESK_SOURCE_DIR}"
fi
export PLANUX_PLACODE_SOURCE_REF="${placode_ref}"
export PLANUX_PLACV_SOURCE_REF="${placv_ref}"
export PLANUX_PLACV_SOURCE_DIR="${output_dir}/placv-source-${placv_ref}"
if [[ ! -f ${PLANUX_PLACV_SOURCE_DIR}/CMakeLists.txt ]]; then
  snapshot=$(mktemp -d "${output_dir}/placv-source.XXXXXX")
  trap 'rm -rf -- "${snapshot}"' EXIT
  git -C "${placv_checkout}" archive "${placv_ref}" CMakeLists.txt cmake include src | tar -xf - -C "${snapshot}"
  mv -T -- "${snapshot}" "${PLANUX_PLACV_SOURCE_DIR}"
fi
export PLANUX_CLASH_VERGE_SOURCE_DIR="${output_dir}/clash-source-${clash_ref}"
if [[ ! -f ${PLANUX_CLASH_VERGE_SOURCE_DIR}/src-tauri/Cargo.toml ]]; then
  snapshot=$(mktemp -d "${output_dir}/clash-source.XXXXXX")
  trap 'rm -rf -- "${snapshot}"' EXIT
  git -C "${clash_checkout}" archive "${clash_ref}" | tar -xf - -C "${snapshot}"
  mv -T -- "${snapshot}" "${PLANUX_CLASH_VERGE_SOURCE_DIR}"
fi

desktop_defconfig="${output_dir}/planux-desktop.defconfig"
bash "${source_dir}/tools/desktop-config.sh" "$iris" > "${desktop_defconfig}"
if [[ -n ${PLANUX_DESKTOP_JOBS:-} ]]; then
  [[ $PLANUX_DESKTOP_JOBS =~ ^[1-9][0-9]*$ ]] || { echo 'PLANUX_DESKTOP_JOBS must be positive.' >&2; exit 2; }
  # Buildroot calculates its own per-package concurrency independently of make -j.
  printf 'BR2_JLEVEL=%s\n' "$PLANUX_DESKTOP_JOBS" >> "${desktop_defconfig}"
  export CMAKE_BUILD_PARALLEL_LEVEL="$PLANUX_DESKTOP_JOBS"
fi

br=(make -C "${buildroot_dir}" O="${output_dir}" BR2_EXTERNAL="${source_dir}"
    QT6_VERSION_MAJOR="${qt_version%.*}" QT6_VERSION="${qt_version}")
"${br[@]}" BR2_DEFCONFIG="${desktop_defconfig}" defconfig
required=(BR2_TOOLCHAIN_USES_GLIBC BR2_PACKAGE_PLANUX_DESKTOP_PREVIEW BR2_PACKAGE_PLANUX_PLACV BR2_PACKAGE_QT6BASE_WIDGETS BR2_PACKAGE_QT6WAYLAND
    BR2_GCC_VERSION_15_X BR2_TOOLCHAIN_BUILDROOT_CXX BR2_PACKAGE_MPC
    BR2_PACKAGE_CMAKE_CTEST BR2_PACKAGE_PLANUX_NINJA BR2_PACKAGE_MAKE BR2_PACKAGE_PATCH BR2_PACKAGE_PKGCONF
    BR2_PACKAGE_QT6BASE_TEST
    BR2_PACKAGE_QT6WAYLAND_COMPOSITOR BR2_PACKAGE_QT6BASE_CONCURRENT
    BR2_PACKAGE_LCMS2 BR2_PACKAGE_XCB_UTIL_WM BR2_PACKAGE_LIBINPUT BR2_PACKAGE_SEATD
    BR2_PACKAGE_VULKAN_TOOLS
    BR2_PACKAGE_WESTON_DRM BR2_PACKAGE_WESTON_VULKAN BR2_PACKAGE_MESA3D_VULKAN_DRIVER_AMD
    BR2_PACKAGE_PLANUX_SESSION BR2_PACKAGE_BASH BR2_PACKAGE_DASH BR2_PACKAGE_QT6BASE_VULKAN
    BR2_PACKAGE_OPENSSH_SERVER BR2_PACKAGE_OPENSSH_KEY_UTILS
    BR2_PACKAGE_SHADOW BR2_PACKAGE_LINUX_PAM BR2_PACKAGE_SEATD_DAEMON BR2_PACKAGE_DBUS
    BR2_PACKAGE_UDISKS BR2_PACKAGE_POLKIT BR2_PACKAGE_LIBBLOCKDEV_FS
    BR2_PACKAGE_QT6BASE_OPENGL_ES2
    BR2_PACKAGE_PLANUX_GREETER BR2_PACKAGE_PLANUX_REFIND BR2_PACKAGE_PLANUX_DESKTOP_MENU
    BR2_PACKAGE_DOSFSTOOLS_MKFS_FAT BR2_PACKAGE_E2FSPROGS BR2_PACKAGE_EFIBOOTMGR
    BR2_PACKAGE_UTIL_LINUX_UNSHARE BR2_PACKAGE_UTIL_LINUX_BINARIES BR2_PACKAGE_TZDATA
    BR2_PACKAGE_PLANUX_PLADESK BR2_PACKAGE_PLANUX_FREERDP3 BR2_PACKAGE_PLANUX_QTKEYCHAIN
    BR2_PACKAGE_PLANUX_PLACODE BR2_PACKAGE_PLANUX_CODEX BR2_PACKAGE_PLANUX_CODEX_DESKTOP BR2_PACKAGE_PLANUX_WEBENGINE BR2_PACKAGE_PLANUX_BTOP BR2_PACKAGE_PLANUX_CLASH_VERGE BR2_PACKAGE_PLANUX_PLAFOX
    BR2_PACKAGE_LIBGTK3_X11 BR2_PACKAGE_WEBKITGTK_WAYLAND
    BR2_PACKAGE_WEBKITGTK_HTTPS BR2_PACKAGE_WEBKITGTK_SANDBOX
    BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_RADEONSI
    BR2_PACKAGE_MESA3D_GALLIUM_VA BR2_PACKAGE_LIBVA BR2_PACKAGE_FFMPEG
    BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_SOFTPIPE
    BR2_PACKAGE_PLANUX_NVIDIA BR2_PACKAGE_PLANUX_CUDA BR2_PACKAGE_PYTHON_NVITOP
    BR2_PACKAGE_LIBGLVND_DISPATCH_EGL BR2_PACKAGE_LIBGLVND_DISPATCH_GL
    BR2_PACKAGE_LIBGLVND_DISPATCH_GLES BR2_PACKAGE_MESA3D_GBM)
if [[ ${iris} == 1 ]]; then
  required+=(BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_CROCUS BR2_PACKAGE_MESA3D_GALLIUM_DRIVER_IRIS)
  required+=(BR2_PACKAGE_MESA3D_VULKAN_DRIVER_INTEL BR2_PACKAGE_INTEL_MEDIADRIVER)
fi
for option in "${required[@]}"; do
  grep -Fxq "${option}=y" "${output_dir}/.config" || {
    printf 'Desktop build configuration has not enabled %s.\n' "${option}" >&2
    exit 1
  }
done

source "${source_dir}/tools/package-cache.sh"
refresh_desktop

# Buildroot does not invalidate cached packages when their feature sets change.
graphics_stamp="${output_dir}/.planux-graphics-config"
graphics_config=$(grep -E '^BR2_PACKAGE_(MESA3D|LIBDRM|LIBEPOXY)' "${output_dir}/.config" | sha256sum)
if [[ ! -f ${graphics_stamp} || $(cat "${graphics_stamp}") != "${graphics_config}" ]]; then
  "${br[@]}" libdrm-dirclean mesa3d-dirclean libepoxy-dirclean
  # Mesa regenerates these driver links but leaves disabled drivers behind.
  if [[ -d ${output_dir}/target/usr/lib/dri ]]; then
    find "${output_dir}/target/usr/lib/dri" -maxdepth 1 -type l -lname libdril_dri.so -delete
  fi
  # A previous Mesa build without GLX removes all staging GL headers,
  # including xorgproto's, while its installed stamp remains valid.
  "${br[@]}" xorgproto-reinstall
  printf '%s\n' "${graphics_config}" > "${graphics_stamp}"
fi

"${br[@]}" -j"${PLANUX_DESKTOP_JOBS:-$(nproc)}"
if [[ $iris == 1 ]]; then
  test -s "${output_dir}/target/usr/share/vulkan/icd.d/intel_icd.json"
fi
python3 "${source_dir}/tools/check-builtin-apps.py" "${output_dir}/images/rootfs.ext4"

mkdir -p "${release_dir}"
exec 9>"${release_dir}/.image.lock"
flock -n 9 || { echo 'The desktop release is in use by another build.' >&2; exit 1; }
install -m 0644 "${output_dir}/images/bzImage" "${release_dir}/bzImage"
cp --sparse=always "${output_dir}/images/rootfs.ext4" "${release_dir}/rootfs.ext4"
install -m 0644 "${output_dir}/.config" "${release_dir}/buildroot.config"
"${br[@]}" -s show-info > "${release_dir}/components.json"
(cd "${release_dir}" && sha256sum bzImage rootfs.ext4 buildroot.config components.json > SHA256SUMS)
printf 'Planux desktop image built in %s\n' "${release_dir}"
