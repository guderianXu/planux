#!/usr/bin/env bash
# Host-only tests. Run no builder, install no files into a target.
set -euo pipefail
src=$(cd "$(dirname "$0")/.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT

# The two desktop profiles share an image layout and its ext4 reserve.
for iris in 0 1; do
    bash "$src/tools/desktop-config.sh" "$iris" > "$tmp/desktop-$iris.config"
    grep -qx BR2_TARGET_ROOTFS_EXT2_RESBLKS=2 "$tmp/desktop-$iris.config"
    test "$(grep -c '^BR2_TARGET_ROOTFS_EXT2_RESBLKS=' "$tmp/desktop-$iris.config")" = 1
done

# The desktop package consumes a normal PlaOS checkout. A second source
# mutation pass would invalidate both the source revision and our regressions.
desktop_pkg=$src/package/planux-desktop-preview
if compgen -G "$desktop_pkg/*.patch" >/dev/null ||
   grep -Eq 'APPLY_PATCHES|POST_RSYNC_HOOKS|PATCH_SOURCE|\$\(@D\)/linux-desktop/(src|qml|compositor|native-session)/' "$desktop_pkg/planux-desktop-preview.mk"; then
    echo 'Desktop implementation belongs in the PlaOS repository' >&2
    exit 1
fi
grep -q 'DPLANUX_DISTRO_DIR=' "$desktop_pkg/planux-desktop-preview.mk"
for file in CMakeLists.txt cmake/Planux.cmake qml/PlaosDesktop/TopBar.qml src/planux_apps.cpp \
        compositor/output_workers.h native-session/seat_session.cpp lock-preview/session-lock.cpp; do
    test -f "$src/../3rdparty/plaos/linux-desktop/$file"
done

# An incremental upgrade may retain both generations in the Buildroot target.
target="$tmp/agent-target"
mkdir -p "$target"/{bin,etc,usr/bin,usr/libexec/{planux-codex-web,plaagent-web},usr/share/{applications,icons/hicolor/scalable/apps}}
touch "$target/etc/passwd" "$target/usr/libexec/planux-codex-web/index.html" \
    "$target/usr/share/icons/hicolor/scalable/apps/planux-codex.svg" \
    "$target/usr/share/applications/planux-codex.desktop"
echo current > "$target/usr/libexec/plaagent-web/index.html"
for f in bin/planux-sh usr/bin/{plaagent,planux-codex} usr/libexec/{plaagent,plaagent-core,planux-codex}; do
    printf '#!/bin/sh\necho "%s"\n' "$f" > "$target/$f"
    chmod +x "$target/$f"
done
echo BR2_PACKAGE_PLANUX_PLAAGENT_DESKTOP=y > "$tmp/agent.config"
finalize_agent() {
    BR2_CONFIG="$tmp/agent.config" dash "$src/board/x86_64/post-build-c.sh" "$target"
}
mkdir -p "$target/var/run/cups/certs" "$target/run"
echo keep > "$target/var/run/cups/certs/data"
if finalize_agent 2>"$tmp/agent-error"; then exit 1; fi
test "$(<"$target/var/run/cups/certs/data")" = keep
rm "$target/var/run/cups/certs/data"
touch "$target/run/keep"
echo 'Exec=/usr/bin/planux-codex' > "$target/usr/share/applications/plaagent.desktop"
if finalize_agent 2>"$tmp/agent-error"; then exit 1; fi
grep -q 'PlaAgent' "$tmp/agent-error"
test -x "$target/usr/libexec/planux-codex"
printf '%s\n' 'Exec=/usr/bin/plaagent' 'TryExec=/usr/bin/plaagent' > "$target/usr/share/applications/plaagent.desktop"
touch "$target/usr/libexec/planux-codex-web/unexpected"
if finalize_agent 2>"$tmp/agent-error"; then exit 1; fi
grep -q unexpected "$tmp/agent-error"
test -x "$target/usr/libexec/planux-codex"
rm "$target/usr/libexec/planux-codex-web/unexpected"
printf '%s\n' 'Exec=/usr/bin/plaagent %u' 'TryExec=/usr/bin/plaagent' > "$target/usr/share/applications/plaagent.desktop"
for pass in 1 2; do
    finalize_agent
    test "$(readlink "$target/var/run")" = ../run
    test -f "$target/var/run/keep"
    test "$("$target/usr/bin/plaagent")" = usr/bin/plaagent
    test ! -e "$target/usr/bin/planux-codex"
    test ! -L "$target/usr/bin/planux-codex"
    test "$(<"$target/usr/libexec/plaagent-web/index.html")" = current
    test ! -e "$target/usr/libexec/planux-codex"
    test ! -e "$target/usr/libexec/planux-codex-web"
    test ! -e "$target/usr/share/applications/planux-codex.desktop"
    test ! -e "$target/usr/share/icons/hicolor/scalable/apps/planux-codex.svg"
done

# Exercise the same parser that decides whether PID 1 starts the greeter.
gcc -std=c11 -D_GNU_SOURCE -Wall -Wextra -Werror -I"$src/src" \
    "$src/src/power.c" "$src/src/proxy.c" -x c - -o "$tmp/boot" <<'EOF'
#define main planux_init
#include "init.c"
#undef main
int main(int argc, char **argv) {
    if (argc != 3 && argc != 4) return 1;
    const char *selected = desktop_session(argv[1], argc == 3);
    return strcmp(selected ? selected : "console", argv[2]);
}
EOF
"$tmp/boot" '' plaos
"$tmp/boot" 'quiet planux.desktop=unknown' plaos
"$tmp/boot" 'root=/dev/vda console=ttyS0' console no-desktop

# Isolate the launcher's dispatch from device setup, the real login and user session.
sed -n '/^# PID 1 makes/,/^esac$/p' "$src/board/x86_64/overlay-desktop/usr/bin/desktop-preview" |
    sed "s@/usr/bin/planux-session@$tmp/login@" > "$tmp/dispatch"
printf '%s\n' '#!/bin/dash' 'echo "$PLANUX_DESKTOP"' > "$tmp/login"
chmod +x "$tmp/login"
[[ $(dash -eu "$tmp/dispatch") == plaos ]]
[[ $(dash -eu "$tmp/dispatch" plaos) == plaos ]]
if dash -eu "$tmp/dispatch" invalid; then exit 1; fi


gcc -std=c11 -Wall -Wextra -Werror -I"$src/src" -fsyntax-only "$src/package/planux-session/start-session.c"
grep -q '/usr/libexec/planux-run-plaos' "$src/package/planux-session/start-session.c"

# Compare the path/options calculations, stopping before any image operations.
cp -r "$src/tools" "$tmp/"
sed '/^desktop_submodule=/,$d' "$src/build-desktop.sh" > "$tmp/desktop"
sed '/^work_dir=/,$d' "$src/build-uefi.sh" > "$tmp/uefi"
echo 'echo "$output_dir:$release_dir"' >> "$tmp/desktop"
echo 'echo "$desktop_build:$desktop_dir:$boot_options"' >> "$tmp/uefi"
unset PLANUX_UEFI_SWAP_MIB PLANUX_UEFI_RENDERER
for iris in 0 1; do
    export PLANUX_DESKTOP_INTEL_IRIS=$iris
    desktop=$(bash "$tmp/desktop")
    [[ $desktop == */output-desktop-glibc*-nvidia-only:*/desktop*-nvidia-0.2 ]]
    [[ $(bash "$tmp/uefi") == "$desktop: planux.desktop=plaos" ]]
    [[ $(bash "$tmp/uefi" --private-assets) == "$desktop: planux.desktop=plaos" ]]
    [[ $(PLANUX_UEFI_RENDERER=software bash "$tmp/uefi") == "$desktop: planux.desktop=plaos planux.render=software" ]]
    [[ $(PLANUX_UEFI_SWAP_MIB=2048 bash "$tmp/uefi") == "$desktop: planux.desktop=plaos resume=PARTUUID="*" resumewait" ]]
    [[ $(bash "$tmp/uefi" "--plaos") == "$desktop: planux.desktop=plaos" ]]
    [[ $(PLANUX_UEFI_SWAP_MIB=2048 bash "$tmp/uefi" "--plaos") == "$desktop: planux.desktop=plaos resume=PARTUUID="*" resumewait" ]]
done
if bash "$tmp/uefi" --invalid 2>/dev/null; then exit 1; fi
if PLANUX_UEFI_SWAP_MIB=0 bash "$tmp/uefi" 2>/dev/null; then exit 1; fi

source "$src/tools/package-cache.sh"
source_dir=$tmp/source
output_dir=$tmp/out
mkdir -p "$source_dir/src" "$output_dir"
cp -R "$src"/{package,patches-desktop,window-style,tools,qt-common} "$source_dir/"
cp "$src"/src/{Makefile,LICENSE,*.c,*.h} "$source_dir/src/"
cp "$src/configs/planux_desktop.fragment" "$output_dir/.config"
# Kconfig resolves these implicit dependencies in the desktop profile.
printf '%s\n' BR2_PACKAGE_VULKAN_LOADER=y BR2_PACKAGE_LIBOPENSSL=y \
    BR2_PACKAGE_MESA3D_VULKAN_DRIVER=y BR2_PACKAGE_NCURSES=y \
    BR2_PACKAGE_NCURSES_WCHAR=y \
    BR2_PACKAGE_PYTHON3_CURSES=y BR2_PACKAGE_PYTHON3_ZLIB=y >> "$output_dir/.config"
placv_ref=placv
placode_ref=placode
pladesk_ref=pladesk
cp -R "$src/src/plaverge" "$source_dir/src/"
desktop_ref=plaos
greeter_source="$tmp/3rdparty/plaos/linux-desktop/greeter-compositor"
mkdir -p "$greeter_source"
touch "$greeter_source/main.cpp"
plaagent_ref=plaagent
br=(record_clean)
record_clean() { echo "$1" >> "$tmp/clean"; }
core="$tmp/3rdparty/plaagent/plaagent-core"
PLANUX_PLAAGENT_SOURCE_DIR=${core%/*}
mkdir -p "$core"
echo 'int main() {}' > "$core/main.cpp"
touch "$core/CMakeLists.txt"
plafox="$tmp/3rdparty/plafox"
seed="$tmp/plafox"
git -C "$tmp" init -q
mkdir -p "$seed/browser/config" "$seed/browser/branding/plafox" "$seed/toolkit/content"
git -C "$seed" init -q
echo '* -text' > "$seed/.gitattributes"
printf '153.8.0esr\n' > "$seed/browser/config/version_display.txt"
touch "$seed/toolkit/content/license.html" "$seed/browser/branding/plafox/moz.build" "$seed/mach"
chmod +x "$seed/mach"
echo '/obj/' > "$seed/.gitignore"
echo original > "$seed/browser/ui.js"
git -C "$seed" add .
git -C "$seed" -c user.name=Test -c user.email=test@example.invalid commit -qm plafox
if bash "$source_dir/package/planux-plafox/snapshot.sh" "$plafox" "$tmp/missing.tar" 2>"$tmp/error"; then exit 1; fi
grep -Fq 'git submodule update --init -- 3rdparty/plafox' "$tmp/error"
git -C "$tmp" -c protocol.file.allow=always submodule add -q "$seed" 3rdparty/plafox
git -C "$tmp" -c user.name=Test -c user.email=test@example.invalid commit -qm 'Pin Plafox'
git -C "$plafox" config core.autocrlf true
refresh_desktop
check_clean() {
    : > "$tmp/clean"
    refresh_desktop
    diff -u <(printf '%s\n' "$@" | sed '/^$/d' | sort) <(sort "$tmp/clean")
}
check_clean
echo changed >> "$greeter_source/main.cpp"
check_clean planux-greeter-dirclean
check_clean
echo changed >> "$source_dir"/patches-desktop/udisks/2.11.2/0001-keep-sleeping-ata-drives-idle.patch
check_clean udisks-dirclean
check_clean
echo BR2_PACKAGE_LINUX_FIRMWARE=y >> "$output_dir/.config"
echo BR2_PACKAGE_LINUX_FIRMWARE_IWLWIFI_22000=y >> "$output_dir/.config"
echo 'LINUX_FIRMWARE_FILES += sample.ucode' >> "$source_dir/external.mk"
check_clean linux-firmware-dirclean
check_clean
echo BR2_PACKAGE_LINUX_FIRMWARE_RTL_8169=y >> "$output_dir/.config"
check_clean linux-firmware-dirclean
echo 'LINUX_FIRMWARE_FILES += second.ucode' >> "$source_dir/external.mk"
check_clean linux-firmware-dirclean
echo staged > "$plafox/browser/ui.js"
git -C "$plafox" add browser/ui.js
echo edited > "$plafox/browser/ui.js"
echo added > "$plafox/browser/new file.js"
check_clean planux-plafox-dirclean
[[ $(tar -xOf "$PLANUX_PLAFOX_SNAPSHOT" browser/ui.js) == edited ]]
[[ $(tar -xOf "$PLANUX_PLAFOX_SNAPSHOT" 'browser/new file.js') == added ]]
mkdir "$plafox/obj"
touch "$plafox/obj/ignored" "$tmp/unrelated"
git -C "$tmp" add unrelated
check_clean
rm "$plafox/browser/ui.js"
check_clean planux-plafox-dirclean
mkdir "$tmp/exported"
tar -xf "$PLANUX_PLAFOX_SNAPSHOT" -C "$tmp/exported"
[[ -x $tmp/exported/mach && ! -e $tmp/exported/browser/ui.js && ! -e $tmp/exported/obj && ! -e $tmp/exported/unrelated ]]
cmp "$plafox/browser/config/version_display.txt" "$tmp/exported/browser/config/version_display.txt"
[[ $(git -C "$tmp" diff --cached --name-only) == unrelated ]]
[[ $(git -C "$plafox" show :browser/ui.js) == staged ]]
[[ $(git -C "$plafox" diff --cached --name-only) == browser/ui.js ]]
check_clean
echo changed >> "$source_dir/tools/desktop-development.mk"
check_clean cmake-dirclean libinput-dirclean qt6base-dirclean qt6declarative-dirclean qt6shadertools-dirclean qt6svg-dirclean qt6wayland-dirclean
check_clean
echo BR2_PACKAGE_HOST_QT6BASE_TEST=y >> "$output_dir/.config"
check_clean host-qt6base-dirclean host-qt6declarative-dirclean
check_clean
# FFmpeg's VA-API configure switch follows libva, even with identical FFMPEG options.
sed -i '/^BR2_PACKAGE_LIBVA=/d' "$output_dir/.config"
echo BR2_PACKAGE_LIBVA=y >> "$output_dir/.config"
check_clean ffmpeg-dirclean
check_clean
echo BR2_PACKAGE_SQLITE_ENABLE_RTREE=y >> "$output_dir/.config"
check_clean sqlite-dirclean
check_clean
sed -i 's/^BR2_PACKAGE_OPENSSH_SERVER=y$/# BR2_PACKAGE_OPENSSH_SERVER is not set/' "$output_dir/.config"
echo BR2_PACKAGE_OPENSSH=y >> "$output_dir/.config"
check_clean openssh-dirclean
check_clean
desktop_ref=updated
check_clean planux-desktop-preview-dirclean planux-plaagent-desktop-dirclean
check_clean
echo changed >> "$source_dir/tools/plaos-wsl-gpu-probe.c"
check_clean planux-desktop-preview-dirclean
echo changed >> "$source_dir/tools/plaos-wsl-vulkan-probe.c"
check_clean planux-desktop-preview-dirclean
check_clean
placv_ref=updated
check_clean planux-placv-dirclean planux-desktop-preview-dirclean
check_clean
echo changed >> "$source_dir/package/planux-plaagent-core/planux-plaagent-core.mk"
check_clean planux-plaagent-core-dirclean
echo '// local edit' >> "$core/main.cpp"
echo '#pragma once' > "$core/new file.h"
check_clean planux-plaagent-core-dirclean planux-plaagent-desktop-dirclean
check_clean
rm "$core/new file.h"
check_clean planux-plaagent-core-dirclean planux-plaagent-desktop-dirclean
echo changed >> "$source_dir/package/planux-plaagent-desktop/planux-plaagent-desktop.mk"
check_clean planux-plaagent-desktop-dirclean
plaagent_ref=next
check_clean planux-plaagent-desktop-dirclean
pladesk_ref=updated
check_clean planux-pladesk-dirclean
echo changed >> "$source_dir/package/planux-freerdp3/planux-freerdp3.mk"
check_clean planux-freerdp3-dirclean planux-pladesk-dirclean planux-remote-desktop-dirclean
echo changed >> "$source_dir/package/planux-remote-desktop/peer.c"
check_clean planux-remote-desktop-dirclean
echo changed >> "$source_dir/package/planux-qtkeychain/planux-qtkeychain.mk"
check_clean planux-qtkeychain-dirclean
check_clean
placode_ref=updated
check_clean planux-placode-dirclean
echo changed >> "$source_dir/package/planux-placode/planux-placode.mk"
check_clean planux-placode-dirclean
echo changed >> "$source_dir/src/plaverge/Main.qml"
check_clean planux-clash-verge-dirclean
echo changed >> "$source_dir/window-style/generate.py"
check_clean planux-desktop-preview-dirclean planux-plafox-dirclean planux-greeter-dirclean qt6wayland-dirclean host-qt6wayland-dirclean
echo changed >> "$source_dir/patches-desktop/qt6wayland/test.patch"
check_clean qt6wayland-dirclean host-qt6wayland-dirclean
echo changed >> "$source_dir/src/init.c"
check_clean planux-base-dirclean
echo changed >> "$source_dir/src/desktop-account.h"
check_clean planux-base-dirclean planux-session-dirclean planux-greeter-dirclean planux-desktop-menu-dirclean
echo changed >> "$source_dir/src/sleep-peer.h"
check_clean planux-base-dirclean planux-greeter-dirclean
echo changed >> "$source_dir/package/planux-nvidia/install.py"
check_clean planux-nvidia-dirclean
desktop_ref=next
check_clean planux-desktop-preview-dirclean planux-plaagent-desktop-dirclean
echo changed >> "$source_dir/package/planux-session/start-session.c"
check_clean planux-session-dirclean
echo 'Session policy, shared desktop paths and component invalidation passed'
