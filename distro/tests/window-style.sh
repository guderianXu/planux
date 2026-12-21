#!/bin/bash
# Load the packaged frame in isolation, without building a desktop image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
runner=${QML_RUNNER:-"${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output/host/bin/qml"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
comp=linux-desktop/compositor
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
for change in "$pkg"/[0-9]*.patch; do
    patch -s --batch --fuzz=0 -p1 < "$change"
done
python3 "$root/distro/window-style/generate.py" cpp > linux-desktop/planuxwindowstyle.h
g++ -std=c++17 -fPIC -I"$comp" "$root/distro/tests/window-snap.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o snap
./snap
src=linux-desktop/qml
cp "$pkg/DockMenuSymbol.qml" "$src/MacosDesktop/"
cd "$src"
mv shared MacosDesktop/WindowControls
cp ../compositor/qml/System*.qml MacosDesktop/
python3 "$root/distro/window-style/generate.py" qml > MacosDesktop/WindowControls/WindowStyle.qml
cat > MacosDesktop/WindowControls/qmldir <<'EOF'
module MacosDesktop.WindowControls
singleton WindowStyle 1.0 WindowStyle.qml
WindowControls 1.0 WindowControls.qml
WindowShadow 1.0 WindowShadow.qml
EOF
cat > MacosDesktop/qmldir <<'EOF'
module MacosDesktop
singleton ThemeTokens 1.0 ThemeTokens.qml
FocusRing 1.0 FocusRing.qml
WindowFrame 1.0 WindowFrame.qml
AppWindow 1.0 AppWindow.qml
MotionPopup 1.0 MotionPopup.qml
ApplicationsPopup 1.0 ApplicationsPopup.qml
DesktopContextMenu 1.0 DesktopContextMenu.qml
DockMenuSymbol 1.0 DockMenuSymbol.qml
SystemTitleBar 1.0 SystemTitleBar.qml
SystemResizeHandles 1.0 SystemResizeHandles.qml
EOF
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=minimal QT_QUICK_BACKEND=software
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/window-style.qml" 2>&1 | tee "$work/log"
grep -q 'Window frame checks passed' "$work/log"
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/window-motion.qml" 2>&1 | tee "$work/motion-log"
grep -q 'Window motion checks passed' "$work/motion-log"
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/launcher-overlay.qml" 2>&1 | tee "$work/launcher-log"
grep -q 'Launcher overlay checks passed' "$work/launcher-log"
timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_launcher.qml" -o -,txt
