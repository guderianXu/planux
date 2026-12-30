#!/bin/bash
# Load the packaged frame in isolation, without building a desktop image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tests/plaos-qt-host.sh"
runner=${QML_RUNNER:-"${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output/host/bin/qml"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
comp=linux-desktop/compositor
bash "$root/distro/tests/plaos-source.sh"
python3 "$root/distro/window-style/generate.py" cpp > linux-desktop/planuxwindowstyle.h
g++ -std=c++17 -fPIC -Ilinux-desktop -I"$comp" "$root/distro/tests/window-snap.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o snap
./snap
src=linux-desktop/qml
cd "$src"
mv shared PlaosDesktop/WindowControls
cp ../compositor/qml/System*.qml PlaosDesktop/
python3 "$root/distro/window-style/generate.py" qml > PlaosDesktop/WindowControls/WindowStyle.qml
cat > PlaosDesktop/WindowControls/qmldir <<'EOF'
module PlaosDesktop.WindowControls
singleton WindowStyle 1.0 WindowStyle.qml
WindowControls 1.0 WindowControls.qml
WindowShadow 1.0 WindowShadow.qml
EOF
cat > PlaosDesktop/qmldir <<'EOF'
module PlaosDesktop
singleton ThemeTokens 1.0 ThemeTokens.qml
FocusRing 1.0 FocusRing.qml
WindowFrame 1.0 WindowFrame.qml
AppWindow 1.0 AppWindow.qml
MotionPopup 1.0 MotionPopup.qml
SystemMenu 1.0 SystemMenu.qml
FrostedPane 1.0 FrostedPane.qml
BrightnessOsd 1.0 BrightnessOsd.qml
DockStackPreview 1.0 DockStackPreview.qml
GlassSurface 1.0 GlassSurface.qml
PopupGlass 1.0 PopupGlass.qml
GlassDialog 1.0 GlassDialog.qml
FinderMenuContext 1.0 FinderMenuContext.qml
FinderDefaultApplicationDialog 1.0 FinderDefaultApplicationDialog.qml
FinderOpenWithDialog 1.0 FinderOpenWithDialog.qml
FinderFileActionDialog 1.0 FinderFileActionDialog.qml
FinderInformationDialog 1.0 FinderInformationDialog.qml
SystemActionDialog 1.0 SystemActionDialog.qml
ApplicationsPopup 1.0 ApplicationsPopup.qml
StatusTrigger 1.0 StatusTrigger.qml
InputSourceTrigger 1.0 InputSourceTrigger.qml
InputSourcePopup 1.0 InputSourcePopup.qml
DesktopContextMenu 1.0 DesktopContextMenu.qml
DockMenuSymbol 1.0 DockMenuSymbol.qml
SystemTitleBar 1.0 SystemTitleBar.qml
SystemResizeHandles 1.0 SystemResizeHandles.qml
EOF
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=minimal QT_QUICK_BACKEND=software
plaos_host_moc ../src/desktop_input_router.h -o "$work/router-moc.cpp"
g++ -std=c++20 -fPIC -DQT_FORCE_ASSERTS -I../src "$root/distro/tests/window-controls.cpp" \
    ../src/desktop_input_router.cpp "$work/router-moc.cpp" \
    $(pkg-config --cflags --libs Qt6Quick Qt6Test) -o "$work/window-controls"
QT_QPA_PLATFORM=offscreen timeout 15 "$work/window-controls"
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/window-style.qml" 2>&1 | tee "$work/log"
grep -q 'Window frame checks passed' "$work/log"
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/window-motion.qml" 2>&1 | tee "$work/motion-log"
grep -q 'Window motion checks passed' "$work/motion-log"
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/launcher-overlay.qml" 2>&1 | tee "$work/launcher-log"
grep -q 'Launcher overlay checks passed' "$work/launcher-log"
bash "$root/distro/tests/live-battery.sh" "$PWD/PlaosDesktop" "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}"
timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_frame_resize.qml" -o -,txt
QT_QPA_PLATFORM=offscreen timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_glass_dialog.qml" -o -,txt
timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_launcher.qml" -o -,txt
timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_input_sources.qml" -o -,txt
timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_system_menu.qml" -o -,txt
timeout 20 "${QML_TEST_RUNNER:-$(dirname "$runner")/qmltestrunner}" -import "$PWD" -input "$root/distro/tests/tst_system_action.qml" -o -,txt
