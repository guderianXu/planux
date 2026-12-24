#!/usr/bin/env bash
# Host-only integration test with shadow-utils and PAM against disposable users.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
source "$root/distro/tools/desktop-paths.sh"
cache=${PLANUX_CACHE_DIR:-$HOME/.cache/planux-dist}
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
# Check the actual Buildroot account definition with and without NVIDIA.
cat > groups.mk <<'EOF'
comma := ,
include $(root)/distro/package/planux-session/planux-session.mk
groups:
	@echo '$(word 8,$(PLANUX_SESSION_USERS))'
EOF
[[ $(make -s -f groups.mk root="$root" BR2_PACKAGE_PLANUX_NVIDIA= groups) == audio ]]
[[ $(make -s -f groups.mk root="$root" BR2_PACKAGE_PLANUX_NVIDIA=y groups) == audio,video ]]
if [[ ! -f /usr/include/security/pam_appl.h ]]; then
    cp -r "$cache/$desktop_output/staging/usr/include/security" .
fi
gcc -std=c11 -Wall -Wextra -Werror -I. -I"$root/distro/src" -Wl,--wrap=lstat \
    "$root/distro/package/planux-greeter/tests/broker-test.c" -l:libpam.so.0 -o broker

mkdir -p etc/pam.d
touch etc/planux-test-only
cp "$root/distro/package/planux-session/passwd.pam" etc/pam.d/passwd
cp "$root/distro/package/planux-desktop-preview/planux-lock.pam" etc/pam.d/planux-lock
printf '%s\n' 'passwd: files' 'group: files' 'shadow: files' > etc/nsswitch.conf
printf '%s\n' 'root:x:0:0:root:/root:/bin/sh' \
    'planux:x:1234:1235:Planux desktop user:/home/planux:/bin/dash' > etc/passwd
printf '%s\n' 'root:*:::::::' 'planux:*:::::::' > etc/shadow
chmod 600 etc/shadow
printf '%s\n' 'root:x:0:' 'planux:x:1235:' 'video:x:44:planux' 'audio:x:29:planux' > etc/group
touch etc/login.defs
unshare --map-root-user --mount --pid --fork --mount-proc bash -ec '
    mount --make-rprivate /
    mount --bind "$PWD/etc" /etc
    exec ./broker
'
echo 'Isolated user rename, group preservation, interrupted setup and PAM login passed'
