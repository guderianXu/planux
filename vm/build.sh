#!/usr/bin/env bash
set -euo pipefail

project_dir="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
vm_dir="$project_dir/vm"
source_dir="$project_dir/linux-source"
busybox_src="$vm_dir/vendor/busybox-1.37.0"
work_dir="${PLANUX_WORK_DIR:-$HOME/.cache/planux-linux}"
source_cache="$work_dir/source"
build_dir="$work_dir/build"
busybox_cache="$work_dir/busybox-source"
busybox_build="$work_dir/busybox-build"
rootfs_dir="$work_dir/rootfs"
out_dir="$vm_dir/out"

for tool in rsync make gcc cpio gzip mkfs.ext4 qemu-img truncate; do
  command -v "$tool" >/dev/null || { echo "Missing tool: $tool" >&2; exit 1; }
done
[[ -f "$source_dir/Makefile" ]] || { echo "Linux source not found: $source_dir" >&2; exit 1; }
[[ -f "$busybox_src/Makefile" ]] || { echo "BusyBox source not found: $busybox_src" >&2; exit 1; }

mkdir -p "$source_cache" "$build_dir" "$busybox_cache" "$busybox_build" "$out_dir"
echo "Syncing Linux source into WSL build cache..."
rsync -a "$source_dir/" "$source_cache/"

if [[ ! -f "$build_dir/.config" ]]; then
  make -C "$source_cache" O="$build_dir" x86_64_defconfig
  "$source_cache/scripts/config" --file "$build_dir/.config" \
    -e BLK_DEV_INITRD \
    -e DEVTMPFS \
    -e DEVTMPFS_MOUNT \
    -e EXT4_FS \
    -e VIRTIO \
    -e VIRTIO_PCI \
    -e VIRTIO_BLK \
    -e VIRTIO_NET \
    -e SERIAL_8250_CONSOLE \
    -d DEBUG_INFO_BTF \
    -d WERROR
fi

make -C "$source_cache" O="$build_dir" olddefconfig
make -C "$source_cache" O="$build_dir" -j"${JOBS:-16}" bzImage
install -m 0644 "$build_dir/arch/x86/boot/bzImage" "$out_dir/bzImage"

rsync -a "$busybox_src/" "$busybox_cache/"
if [[ ! -f "$busybox_build/.config" ]]; then
  make -C "$busybox_cache" O="$busybox_build" defconfig
fi
sed -i \
  -e 's/^# CONFIG_STATIC is not set$/CONFIG_STATIC=y/' \
  -e 's/^CONFIG_TC=y$/# CONFIG_TC is not set/' \
  -e 's/^CONFIG_DPKG=y$/# CONFIG_DPKG is not set/' \
  -e 's/^CONFIG_DPKG_DEB=y$/# CONFIG_DPKG_DEB is not set/' \
  -e 's/^CONFIG_RPM=y$/# CONFIG_RPM is not set/' \
  -e 's/^CONFIG_RPM2CPIO=y$/# CONFIG_RPM2CPIO is not set/' \
  "$busybox_build/.config"
make -C "$busybox_cache" O="$busybox_build" -j"${JOBS:-16}"
busybox_bin="$busybox_build/busybox"

mkdir -p "$rootfs_dir/bin" "$rootfs_dir/dev" "$rootfs_dir/etc" \
  "$rootfs_dir/proc" "$rootfs_dir/sys" "$rootfs_dir/tmp" "$rootfs_dir/root"
find "$rootfs_dir/bin" -maxdepth 1 -type l -delete
install -m 0755 "$busybox_bin" "$rootfs_dir/bin/busybox"
while IFS= read -r applet; do
  [[ "$applet" == busybox ]] && continue
  ln -sfn busybox "$rootfs_dir/bin/$applet"
done < <("$busybox_bin" --list)
install -m 0755 "$vm_dir/init" "$rootfs_dir/init"
printf 'root:x:0:0:root:/root:/bin/sh\n' > "$rootfs_dir/etc/passwd"
printf 'root:x:0:\n' > "$rootfs_dir/etc/group"
chmod 1777 "$rootfs_dir/tmp"

echo "Packing initramfs..."
(
  cd "$rootfs_dir"
  find . -print0 | cpio --null --create --format=newc --owner=0:0 2>/dev/null | gzip -9 > "$out_dir/initramfs.cpio.gz"
)

disk="$out_dir/rootfs.qcow2"
if [[ ! -e "$disk" ]]; then
  raw="$work_dir/rootfs.raw"
  truncate -s 1G "$raw"
  mkfs.ext4 -F -L planux-root -d "$rootfs_dir" "$raw"
  qemu-img convert -f raw -O qcow2 -S 4k "$raw" "$disk"
  rm -f "$raw"
fi

echo "Built $out_dir/bzImage, $out_dir/initramfs.cpio.gz and $disk"
