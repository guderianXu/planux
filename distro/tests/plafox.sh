#!/usr/bin/env bash
# Test the package in a temporary directory. Optionally inspect a configured build.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
pkg=$src/package/planux-plafox
branding=$src/../3rdparty/plafox/browser/branding
dest=$tmp/target/usr
apps=$dest/share/applications
dist=$tmp/obj/dist/plafox
mkdir -p "$apps" "$dist/browser/chrome/icons/default" "$dest/lib/plafox/defaults/pref"
touch "$apps/firefox.desktop"
touch "$dest/lib/plafox/defaults/pref/planux.js"
cp "$branding"/plafox/default*.png "$dist/browser/chrome/icons/default/"
install -m 755 /bin/true "$dist/plafox"
make -s -C "$tmp" -f - BR2_EXTERNAL_PLANUX_PATH="$src" TARGET_DIR="$tmp/target" <<'MAKE'
INSTALL = install
include $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-plafox/planux-plafox.mk
check:
	$(PLANUX_PLAFOX_INSTALL_TARGET_CMDS)
MAKE
test -x "$dest/bin/plafox"
test -x "$dest/lib/plafox/plafox"
test "$(readlink "$dest/bin/firefox")" = plafox
test ! -e "$apps/firefox.desktop"
for size in 16 32 48 64 128; do
    cmp "$branding/plafox/default$size.png" "$dest/share/icons/hicolor/${size}x$size/apps/plafox.png"
done
test ! -e "$dest/lib/plafox/defaults/pref/planux.js"
prefs=$dest/lib/plafox/browser/defaults/preferences/planux.js
grep -Fxq 'pref("intl.locale.requested", "zh-CN,en-US");' "$prefs"
grep -Fxq 'pref("widget.gtk.global-menu.wayland.enabled", true);' "$prefs"
grep -Fxq 'pref("browser.newtabpage.activity-stream.showSponsoredTopSites", false);' "$prefs"
grep -Fxq 'pref("browser.topsites.useRemoteSetting", false);' "$prefs"
grep -Fq 'plafox /usr/lib/plafox/plafox "$@"' "$dest/bin/plafox"
for entry in Name=Plafox Icon=plafox 'Exec=/usr/bin/plafox %u' StartupWMClass=plafox-default; do
    grep -Fxq "$entry" "$apps/plafox.desktop"
done
for type in text/html application/xhtml+xml x-scheme-handler/{http,https}; do
    grep -Fxq "$type=plafox.desktop;" "$src/board/x86_64/overlay-desktop/etc/xdg/mimeapps.list"
done
node "$src/tests/plafox-window.cjs" "$src/../3rdparty/plafox/browser/base/content"
if [[ $# == 1 ]]; then
    for key in BASENAME=Plafox DISPLAYNAME=Plafox NAME=plafox REMOTINGNAME=plafox-default VENDOR=Planux UA_NAME=Firefox; do
        grep -Fxq "MOZ_APP_${key/=/ = }" "$1/config/autoconf.mk"
    done
    grep -Fxq 'MOZ_PKG_APPNAME = plafox' "$1/config/autoconf.mk"
    resources=$1/dist/bin/browser
    grep -Fxq -- '-brand-full-name = Plafox' "$resources/localization/en-US/branding/brand.ftl"
    cmp "$branding/plafox/content/about-logo.svg" "$resources/chrome/browser/content/branding/about-logo.svg"
    for name in about firefox; do
        cmp "$branding/plafox/content/plafox-wordmark.svg" "$resources/chrome/browser/content/branding/$name-wordmark.svg"
    done
    if [[ -f $1/dist/plafox/omni.ja ]]; then
        python3 "$pkg/check-locales.py" "$1/dist/plafox"
    fi
fi
echo 'Plafox package and desktop integration passed'
