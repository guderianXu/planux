#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
p=$root/distro/package/planux-desktop-preview
src=$root/3rdparty/plaos/linux-desktop
source "$root/distro/tests/plaos-qt-host.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
mkdir MacosDesktop plaos
cp "$p/DisplayArrangement.qml" .
cp "$src"/qml/MacosDesktop/{ThemeTokens,WifiSheetButton}.qml MacosDesktop/
printf '%s\n' 'module MacosDesktop' 'singleton ThemeTokens 1.0 ThemeTokens.qml' \
    'WifiSheetButton 1.0 WifiSheetButton.qml' > MacosDesktop/qmldir
plaos_host_moc "$p/display_settings.h" -o moc.cpp
g++ -std=c++17 -fPIC -I"$p" -I"$src/native-session" "$root/distro/tests/plaos-arrangement.cpp" \
    "$p/display_settings.cpp" moc.cpp $(pkg-config --cflags --libs Qt6Quick libdrm) -o arrangement
HOME=$tmp XDG_RUNTIME_DIR=$tmp PLANUX_OUTPUT_MODE=extend QT_QPA_PLATFORM=minimal \
    QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Basic timeout 25 ./arrangement
