#!/bin/bash
# Load the packaged frame in isolation, without building a desktop image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tools/desktop-paths.sh"
runner=${QML_RUNNER:-"${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output/host/bin/qml"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
src=linux-desktop/qml
mkdir -p "$src"/{shared,MacosDesktop}
cp "$root/3rdparty/plaos/$src/MacosDesktop"/{WindowFrame,ThemeTokens,FocusRing}.qml "$src/MacosDesktop/"
cp "$root/3rdparty/plaos/$src/shared/WindowControls.qml" "$src/shared/"
awk '/^--- / { printFile = $2 == "/dev/null" || $2 ~ /\/(WindowFrame|WindowControls)\.qml$/ }
     printFile' "$pkg/0011-shared-window-style.patch" | patch -s --batch --fuzz=0 -p1
cd "$src"
mv shared MacosDesktop/WindowControls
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
EOF
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=minimal QT_QUICK_BACKEND=software
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/window-style.qml" 2>&1 | tee "$work/log"
grep -q 'Window frame checks passed' "$work/log"
