#!/bin/bash
# Check the actual font files and Qt fallback without touching a system image.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
downloads=${PLANUX_DOWNLOADS:-"$HOME/.cache/planux-dist/downloads"}
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
cd "$work"
mkdir fonts cache
cp "$downloads/planux-cjk-font/"{NotoSansCJKsc-{Regular,Medium,Bold}.otf,LICENSE} fonts/
ln -s "$downloads/planux-inter/Inter-4.1.zip" fonts/
(
    cd fonts
    unzip -qj Inter-4.1.zip LICENSE.txt 'extras/ttf/Inter-Regular.ttf' \
        'extras/ttf/Inter-Medium.ttf' 'extras/ttf/Inter-SemiBold.ttf' 'extras/ttf/Inter-Bold.ttf'
    awk '$1 == "sha256" { print $2 "  " $3 }' "$root"/distro/package/planux-{cjk-font,inter}/*.hash |
        sha256sum -c -
)
cp "$(fc-match -f '%{file}' 'DejaVu Sans Mono')" fonts/
# Reproduce the separate browser font directory without seeing host emoji fonts.
mkdir plafox-fonts
cp "$root/3rdparty/plafox/browser/fonts/TwemojiMozilla.ttf" plafox-fonts/
sed "s|/usr/lib/plafox/fonts|$work/plafox-fonts|g" \
    "$root/distro/package/planux-desktop-preview/56-planux-ui.conf" > ui.conf
cat > fonts.conf <<EOF
<fontconfig>
  <dir>$work/fonts</dir>
  <cachedir>$work/cache</cachedir>
  <include>$work/ui.conf</include>
</fontconfig>
EOF
export FONTCONFIG_FILE="$work/fonts.conf" FONTCONFIG_PATH="$work"
check_face() {
    local actual
    actual=$(fc-match -f '%{family[0]}' "$1")
    [[ $actual == "$2" ]] || { echo "$1 resolved to $actual, expected $2" >&2; exit 1; }
}
check_face ':family=sans-serif:lang=zh-cn:charset=41' Inter
check_face ':family=system-ui:charset=7a97' 'Noto Sans CJK SC'
check_face 'monospace:lang=zh-cn:charset=41' 'DejaVu Sans Mono'
check_face 'emoji' 'Twemoji Mozilla'
for glyph in 2705 1f534 1f7e1 274c 1f7e0 1f7e2 23f3 2b50 1f4cb; do
    check_face "Inter:charset=$glyph" 'Twemoji Mozilla'
done
python3 "$root/distro/window-style/generate.py" cpp > planuxwindowstyle.h
g++ -std=c++17 -I. -I"$root/distro/window-style" "$root/distro/tests/desktop-typography.cpp" \
    -o check-type $(pkg-config --cflags --libs Qt6Quick)
export XDG_RUNTIME_DIR="$work" QT_QPA_PLATFORM=offscreen
for scale in 1 1.25 2; do
    QT_SCALE_FACTOR="$scale" ./check-type
done
