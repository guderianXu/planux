#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
p=linux-desktop/src
src=linux-desktop
source "$root/distro/tests/plaos-qt-host.sh"
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
bash "$root/distro/tests/plaos-source.sh"
mkdir -p PlaosDesktop/WindowControls plaos
python3 "$root/distro/window-style/generate.py" qml > PlaosDesktop/WindowControls/WindowStyle.qml
printf '%s\n' 'module PlaosDesktop.WindowControls' 'singleton WindowStyle 1.0 WindowStyle.qml' \
    > PlaosDesktop/WindowControls/qmldir
cp "$src/qml/PlaosDesktop/DisplayArrangement.qml" .
cp "$src"/qml/PlaosDesktop/{ThemeTokens,WifiSheetButton}.qml PlaosDesktop/
printf '%s\n' 'module PlaosDesktop' 'singleton ThemeTokens 1.0 ThemeTokens.qml' \
    'WifiSheetButton 1.0 WifiSheetButton.qml' > PlaosDesktop/qmldir
plaos_host_moc "$p/display_settings.h" -o moc.cpp
g++ -std=c++17 -fPIC -I"$p" -I"$src/native-session" "$root/distro/tests/plaos-arrangement.cpp" \
    "$p/display_settings.cpp" moc.cpp $(pkg-config --cflags --libs Qt6Quick libdrm) -o arrangement
HOME=$tmp XDG_RUNTIME_DIR=$tmp PLANUX_OUTPUT_MODE=extend QT_QPA_PLATFORM=minimal \
    QT_QUICK_BACKEND=software QT_QUICK_CONTROLS_STYLE=Basic timeout 25 ./arrangement
