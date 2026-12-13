#!/usr/bin/env bash
set -euo pipefail

archive_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source_dir=$(cd -- "$archive_dir/../.." && pwd)
# WSL may inherit Windows PATH entries with spaces; Buildroot rejects those.
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
cache_dir=${PLANUX_CACHE_DIR:-"${HOME}/.cache/planux-dist"}
buildroot_version=2026.08.1
buildroot_sha256=34fb7bea8a213ffde39cc02e61703391560f26e0850f03138c722d0b09880f2b
kernel_version=6.18.63
kernel_sha256=81764a545072d160748beff4d9de2e7d95aa9f16e8261110288f067a2cc61d71
archive="${cache_dir}/downloads/buildroot-${buildroot_version}.tar.xz"
kernel_archive="${cache_dir}/downloads/linux/linux-${kernel_version}.tar.xz"
buildroot_dir="${cache_dir}/buildroot-${buildroot_version}"
output_dir="${cache_dir}/output-0.1-glibc"
release_dir="${source_dir}/release/0.1"

mkdir -p "${cache_dir}/downloads" "${release_dir}"
exec 8>"${cache_dir}/.build.lock"
flock -n 8 || { echo 'A Planux build is already running.' >&2; exit 1; }
if [[ ! -f "${archive}" ]]; then
  curl -fL --retry 3 -o "${archive}" "https://buildroot.org/downloads/buildroot-${buildroot_version}.tar.xz"
fi
printf '%s  %s\n' "${buildroot_sha256}" "${archive}" | sha256sum -c -
mkdir -p "${cache_dir}/downloads/linux"
if [[ ! -f "${kernel_archive}" ]]; then
  curl -fL --retry 3 -o "${kernel_archive}" \
    "https://mirrors.tuna.tsinghua.edu.cn/kernel/v6.x/linux-${kernel_version}.tar.xz"
fi
# This digest is published in kernel.org's v6.x/sha256sums.asc.
printf '%s  %s\n' "${kernel_sha256}" "${kernel_archive}" | sha256sum -c -
if [[ ! -d "${buildroot_dir}" ]]; then
  tar -xf "${archive}" -C "${cache_dir}"
fi

export BR2_DL_DIR="${cache_dir}/downloads"
recipe_sha=$(
  {
    printf '%s\n' "${buildroot_version}" "${buildroot_sha256}" "${kernel_sha256}"
    sha256sum "$archive_dir/planux_x86_64_defconfig"
    sha256sum "${source_dir}/board/x86_64/linux.config" \
      "$archive_dir/busybox.fragment"
  } | sha256sum | cut -d' ' -f1
)
recipe_stamp="${output_dir}/.planux-recipe-sha256"
if [[ -f "${recipe_stamp}" && "$(cat "${recipe_stamp}")" != "${recipe_sha}" ]]; then
  echo 'Build recipe changed: rebuilding all packages from the pinned sources.'
  make -C "${buildroot_dir}" O="${output_dir}" clean
fi
make -C "${buildroot_dir}" O="${output_dir}" BR2_EXTERNAL="${source_dir}" BR2_DEFCONFIG="$archive_dir/planux_x86_64_defconfig" defconfig
make -C "${buildroot_dir}" O="${output_dir}" -j"$(nproc)"

exec 9>"${source_dir}/release/.image.lock"
flock -n 9 || { echo 'Another image build is publishing a release.' >&2; exit 1; }
cp "${output_dir}/images/bzImage" "${release_dir}/bzImage"
cp "${output_dir}/images/rootfs.ext4" "${release_dir}/rootfs.ext4"
cp "${output_dir}/.config" "${release_dir}/buildroot.config"
make -s -C "${buildroot_dir}" O="${output_dir}" show-info > "${release_dir}/components.json"
(cd "${release_dir}" && sha256sum bzImage rootfs.ext4 buildroot.config components.json > SHA256SUMS)
printf '%s\n' "${recipe_sha}" > "${recipe_stamp}"
printf 'Planux image built in %s\n' "${release_dir}"
