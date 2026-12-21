#!/usr/bin/env bash
# Host Qt and Vulkan only. Works with the lavapipe ICD under Xvfb.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9]*.patch; do patch --batch --fuzz=0 -s -p1 < "$patch"; done
cd linux-desktop/compositor
version=$(pkg-config --modversion Qt6Gui)
inc=${QT_PRIVATE_INCLUDE:-$(pkg-config --variable=includedir Qt6Gui)}
flags=(-I.)
for mod in QtGui QtCore; do flags+=("-I$inc/$mod/$version" "-I$inc/$mod/$version/$mod"); done
args=()
if [[ $version == 6.4.* ]]; then
    # QRhi was private in this host Qt release.
    mkdir rhi
    echo '#include <QtGui/private/qrhi_p.h>' > rhi/qrhi.h
    echo '#include <QtGui/private/qrhivulkan_p.h>' > rhi/qrhi_platform.h
    args=(--qsbversion 64)
fi
for ext in vert frag; do
    "${QSB:-$(qmake6 -query QT_INSTALL_BINS)/qsb}" "${args[@]}" -o "output-color.$ext.qsb" "shaders/output-color.$ext"
done
echo '<RCC><qresource prefix="/shaders"><file>output-color.vert.qsb</file><file>output-color.frag.qsb</file></qresource></RCC>' > test.qrc
"$(qmake6 -query QT_INSTALL_LIBEXECS)/rcc" test.qrc -o qrc.cpp
g++ -std=c++20 -fPIC "${flags[@]}" "$root/distro/tests/plaos-transform.cpp" output_color_pass.cpp \
    qrc.cpp $(pkg-config --cflags --libs Qt6Gui) -o transform
./transform
cp "$pkg"/{output_workers.h,output_queue.h,output_device.h} .
g++ -std=c++20 -fPIC "${flags[@]}" "$root/distro/tests/plaos-workers.cpp" output_color_pass.cpp \
    qrc.cpp $(pkg-config --cflags --libs Qt6Gui vulkan) -o workers
timeout 30 ./workers
