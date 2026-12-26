#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg=$root/3rdparty/plaos/linux-desktop/compositor
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
version=$(pkg-config --modversion Qt6Quick)
inc=${QT_PRIVATE_INCLUDE:-$(pkg-config --variable=includedir Qt6Quick)}
flags=(-I"$pkg")
for mod in QtGui QtCore QtQuick QtQml QtQmlModels; do
    flags+=("-I$inc/$mod/$version" "-I$inc/$mod/$version/$mod")
done
g++ -std=c++20 -fPIC "${flags[@]}" "$root/distro/tests/plaos-viewports.cpp" \
    $(pkg-config --cflags --libs Qt6Quick) -o viewports
QSG_RHI_BACKEND=vulkan timeout 25 ./viewports
