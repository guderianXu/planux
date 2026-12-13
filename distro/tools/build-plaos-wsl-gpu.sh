#!/usr/bin/env bash
# Build only the private WSLg Mesa libraries and renderer check, never an image.
set -euo pipefail
if [ "$#" -ne 2 ]; then
    echo "Usage: $0 CONFIGURED_BUILDROOT_OUTPUT WORK_DIRECTORY" >&2
    exit 2
fi
tools=$(cd "$(dirname "$0")" && pwd)
out=$(realpath "$1")
src="$out/build/mesa3d-26.1.8"
test -r "$src/buildroot-build/cross-compilation.conf"
mkdir -p "$2"
dir=$(realpath "$2")
cd "$dir"
export PATH="$out/host/bin:$out/host/sbin:/usr/local/bin:/usr/bin:/bin"

# Match Mesa's subprojects/DirectX-Headers.wrap. Keep its source and build
# products separate from the native desktop's DRM and Vulkan build.
if [ ! -e headers.tar.gz ]; then
    curl -fSL --retry 2 https://codeload.github.com/microsoft/DirectX-Headers/tar.gz/refs/tags/v1.619.1 -o headers.tar.gz
fi
echo '6193774904c940eebb9b0c51b816b93dd776cfeb25a951f0f4a58f22387e5008  headers.tar.gz' | sha256sum -c -
if [ ! -d mesa ]; then
    mkdir mesa
    tar -C "$src" --exclude=./buildroot-build -cf - . | tar xf - -C mesa
    mkdir -p mesa/subprojects/DirectX-Headers-1.0
    tar xfz headers.tar.gz --strip-components=1 -C mesa/subprojects/DirectX-Headers-1.0
fi
meson setup --reconfigure build mesa --cross-file "$src/buildroot-build/cross-compilation.conf" \
 -Dbuildtype=release -Dprefix=/usr -Dlibdir=lib -Ddefault_library=shared -Db_pie=false -Db_staticpic=true \
 -Dbuild.pkg_config_path="$out/host/lib/pkgconfig" -Dbuild.cmake_prefix_path="$out/host/lib/cmake" \
 -Dmicrosoft-clc=disabled -Dllvm=disabled -Dgallium-rusticl=false -Dglx=disabled \
 -Dgallium-drivers=d3d12,softpipe -Dgallium-d3d12-video=disabled -Dvulkan-drivers=microsoft-experimental -Dopengl=true \
 -Dgallium-va=disabled -Dplatforms=wayland -Dgbm=enabled -Degl=enabled -Dgles1=disabled -Dgles2=enabled \
 -Dvalgrind=disabled -Dlibunwind=disabled -Dlmsensors=disabled -Dzstd=disabled -Dglvnd=enabled
ninja -C build -j8
DESTDIR="$dir/stage" meson install -C build --no-rebuild --strip
mkdir -p wsl-gpu
cp -L stage/usr/lib/{libgallium-26.1.8.so,libEGL_mesa.so.0,libgbm.so.1,libvulkan_dzn.so} \
    stage/usr/share/glvnd/egl_vendor.d/50_mesa.json wsl-gpu/
# Use Mesa's own API version. Keep Dozen private to the nested desktop.
sed 's|"/usr/lib/libvulkan_dzn.so"|"./libvulkan_dzn.so"|' \
    stage/usr/share/vulkan/icd.d/dzn_icd*.json > wsl-gpu/dzn_icd.json
grep -q '"./libvulkan_dzn.so"' wsl-gpu/dzn_icd.json
"$out/host/bin/x86_64-buildroot-linux-gnu-gcc" -O2 -Wall -Wextra -Werror -s \
    -o wsl-gpu/probe-vulkan "$tools/plaos-wsl-vulkan-probe.c" -lvulkan -lwayland-client
"$out/host/bin/x86_64-buildroot-linux-gnu-gcc" -O2 -Wall -Wextra -Werror -s \
    -o wsl-gpu/probe "$tools/plaos-wsl-gpu-probe.c" -lEGL -lGLESv2 -lwayland-client
echo "Private WSLg runtime created in $dir/wsl-gpu"
