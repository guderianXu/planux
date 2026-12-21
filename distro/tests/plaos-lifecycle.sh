#!/bin/bash
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
source "$root/distro/tests/plaos-qt-host.sh"
runner=${QML_RUNNER:-"${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}/$desktop_output/host/bin/qml"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for change in "$pkg"/[0-9]*.patch; do
    patch -s --batch --fuzz=0 -p1 < "$change"
done
cd linux-desktop
g++ -std=c++17 -fPIC -Isrc/applications "$root/distro/tests/plaos-lifecycle.cpp" \
    $(pkg-config --cflags --libs Qt6Core) -o "$work/lifecycle"
"$work/lifecycle"

if [[ ${1:-} == --with-model ]]; then
    packages="Qt6Core Qt6Gui Qt6Network gio-unix-2.0 x11 wayland-client"
    sources=(tests/probes/launch_model.cpp)
    for item in src/applications/{application_model,login_items_controller,login_items_store,window_model,kwin_wayland_backend} src/finder/{finder_model,finder_transfers}; do
        sources+=("$item.cpp")
        if grep -q Q_OBJECT "$item.h"; then
            output="$work/moc_${item##*/}.cpp"
            plaos_host_moc -Isrc $(pkg-config --cflags-only-I $packages) "$item.h" -o "$output"
            sources+=("$output")
        fi
    done
    g++ -std=c++17 -fPIC -Isrc "${sources[@]}" $(pkg-config --cflags --libs $packages) -o "$work/launch"
    timeout 30 "$work/launch"
fi

cd qml
mkdir -p PlaosDesktop/WindowControls
python3 "$root/distro/window-style/generate.py" qml > PlaosDesktop/WindowControls/WindowStyle.qml
cat > PlaosDesktop/WindowControls/qmldir <<'EOF'
module PlaosDesktop.WindowControls
singleton WindowStyle 1.0 WindowStyle.qml
EOF
cat > PlaosDesktop/qmldir <<'EOF'
module PlaosDesktop
singleton ThemeTokens 1.0 ThemeTokens.qml
MotionPopup 1.0 MotionPopup.qml
ApplicationHealth 1.0 ApplicationHealth.qml
EOF
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=minimal QT_QUICK_BACKEND=software
timeout 10 "$runner" -I "$PWD" "$root/distro/tests/plaos-lifecycle.qml" 2>&1 | tee "$work/log"
grep -q 'Application health popup passed' "$work/log"
