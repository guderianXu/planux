#!/usr/bin/env bash
# Exercise the actual build hook using only temporary, synthetic keys.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
cd "$tmp"
for iris in 0 1; do
    bash "$root/distro/tools/desktop-config.sh" "$iris" > desktop.config
    grep -qx BR2_PACKAGE_OPENSSH_SERVER=y desktop.config
    [[ $(grep -c BR2_PACKAGE_OPENSSH_SERVER desktop.config) == 1 ]]
done
grep -qx '# BR2_PACKAGE_OPENSSH_SERVER is not set' "$root/distro/configs/planux_c_x86_64_defconfig"
mkdir -p fixture/.private fixture/distro
ln -s "$root/distro/package" fixture/distro/package
cat > Makefile <<'EOF'
BR2_EXTERNAL_PLANUX_PATH := $(CURDIR)/fixture/distro
TARGET_DIR := $(CURDIR)/test
include $(BR2_EXTERNAL_PLANUX_PATH)/package/planux-session/planux-session.mk
check:
	$(PLANUX_SESSION_INSTALL_SSH_KEY)
EOF
unset PLANUX_SSH_PUBLIC_KEY_FILE
file=test/etc/ssh/planux_authorized_keys
make -s check
test ! -e "$file"
for key in a b; do
    ssh-keygen -q -t ed25519 -N '' -C 'comment stripped' -f "$key"
    cp "$key.pub" fixture/.private/planux-ssh.pub
    make -s check
    cut -d' ' -f1,2 "$key.pub" | cmp - "$file"
    test "$(stat -c %a "$file")" = 644
done
cat a.pub b.pub > both
for bad in a both; do
    if make -s check PLANUX_SSH_PUBLIC_KEY_FILE="$bad" 2>/dev/null; then exit 1; fi
done
make -s check PLANUX_SSH_PUBLIC_KEY_FILE=
test ! -e "$file"
echo 'Desktop-only OpenSSH, key rotation, invalid key rejection and clean opt-out passed'
