#!/usr/bin/env bash
# Exercise the native shell's Vulkan backend first, then compatibility paths.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-desktop-preview"
mode=${1:-test}
case "$mode" in test|--profile-before|--profile) ;; *) exit 2 ;; esac
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
git -C "$root/3rdparty/plaos" archive HEAD linux-desktop | tar xf -
python3 "$root/distro/package/planux-desktop-preview/prepare-plaos.py" linux-desktop
for patch in "$pkg"/[0-9]*.patch; do
    if [[ $mode == --profile-before && $patch == */0023-idle-surface-resources.patch ]]; then continue; fi
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
if [[ $mode == test ]]; then
    (
        source "$root/distro/tests/plaos-qt-host.sh"
        c++ -std=c++20 -O2 -fPIC -Ilinux-desktop/src/monitor "$root/distro/tests/core-history.cpp" \
            $(pkg-config --cflags --libs Qt6Core) -o ./core-history-check
        ./core-history-check
    )
fi
bin=$(qmake6 -query QT_INSTALL_BINS)
runner=$(command -v qmltestrunner || echo "$bin/qmltestrunner")
baker=$(command -v qsb || echo "$bin/qsb")
qml=linux-desktop/qml/PlaosDesktop
cp "$pkg/DockMenuSymbol.qml" "$pkg/moonveil.svg" "$qml/"
mv linux-desktop/qml/shared "$qml/WindowControls"
python3 "$root/distro/window-style/generate.py" qml > "$qml/WindowControls/WindowStyle.qml"
cat > "$qml/WindowControls/qmldir" <<'EOF'
module PlaosDesktop.WindowControls
singleton WindowStyle 1.0 WindowStyle.qml
WindowControls 1.0 WindowControls.qml
EOF
cat > "$qml/qmldir" <<'EOF'
module PlaosDesktop
singleton ThemeTokens 1.0 ThemeTokens.qml
singleton SettingsLayout 1.0 SettingsLayout.qml
EOF
for f in "$qml"/*.qml; do
    name=$(basename "$f" .qml)
    case "$name" in ThemeTokens|SettingsLayout|FinderPreviewSettings|BatteryHistory) continue ;; esac
    echo "$name 1.0 $name.qml" >> "$qml/qmldir"
done
for shader in module-backdrop backdrop-blur; do
    "$baker" --glsl '100 es,120,150' -o "$qml/$shader.frag.qsb" "linux-desktop/shaders/$shader.frag"
done
# Resolve packaged shaders from the private test directory without a qrc build.
sed -i 's@qrc:/shaders/@@g' "$qml"/{GlassSurface,TopBar}.qml
# Qt 6.4 on the test host predates Popup.popupType. No menu is opened here.
case "$(qmake6 -query QT_VERSION)" in
    6.[0-7].*) sed -i '/^ *popupType:/d' "$qml"/{BuiltinAppMenu,TopBar}.qml ;;
esac
source_qml="$root/distro/tests/desktop-idle.qml"
cp linux-desktop/data/assets/{dock-folder,dock-file}.svg .
if [[ $mode == test ]]; then
    cp "$pkg"/apps/dock-*.svg .
    sed -i "s@qrc:/assets/fallback/dock-@file://$work/dock-@g" "$qml/DockTile.qml"
    cp linux-desktop/lock-preview/LockPreview.qml .
    cp "$pkg/assets/wallpapers/tide-moon.png" .
    sed -i "s@file:///usr/share/planux/wallpapers/tide-moon.png@file://$work/tide-moon.png@" LockPreview.qml
    cp "$pkg/assets/moonveil/Moonveil-Loop.png" .
    cp "$root/distro/tests/lock-screen.qml" tst_lock_screen.qml
fi
if [[ $mode != test ]]; then
    source_qml="$root/distro/tests/desktop-idle-profile.qml"
    # Two independent full resolution decodes, without private wallpaper assets.
    for color in 245668 76436b; do
        printf '<svg xmlns="http://www.w3.org/2000/svg" width="3840" height="2160"><rect width="3840" height="2160" fill="#%s"/></svg>\n' "$color" > "$color.svg"
    done
fi
export HOME="$work" XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=xcb
export QML_DISABLE_DISK_CACHE=1
apis=(vulkan software opengl)
if [[ -n ${PLANUX_TEST_API:-} ]]; then apis=("$PLANUX_TEST_API"); fi
for api in "${apis[@]}"; do
    unset QT_QUICK_BACKEND QSG_RHI_BACKEND QSG_RENDER_LOOP
    case "$api" in
        vulkan) expected=Vulkan; export QSG_RHI_BACKEND=vulkan QSG_RENDER_LOOP=basic ;;
        software) expected=Software; export QT_QUICK_BACKEND=software ;;
        opengl) expected=OpenGL; export QSG_RHI_BACKEND=opengl ;;
        *) echo "Unknown graphics API: $api" >&2; exit 2 ;;
    esac
    sed "s/GraphicsInfo.Vulkan/GraphicsInfo.$expected/g" "$source_qml" > tst_idle.qml
    echo "Testing $api"
    if [[ $mode == test && $api == software ]]; then
        cp "$root/distro/tests/monitor-idle.qml" tst_monitor_idle.qml
        timeout 20 xvfb-run -a "$runner" -import "$work/linux-desktop/qml" -input "$work/tst_monitor_idle.qml"
    fi
    command=("$runner" -import "$work/linux-desktop/qml" -input "$work/tst_idle.qml")
    if [[ $mode != test ]]; then
        command=(python3 "$root/distro/tests/desktop-idle-profile.py" "${command[@]}")
    fi
    timeout 45 xvfb-run -a -s '-screen 0 1280x800x24' "${command[@]}"
    if [[ $mode == test && $api == software ]]; then
        timeout 30 xvfb-run -a -s '-screen 0 1600x1000x24' "$runner" -input "$work/tst_lock_screen.qml"
    fi
done
