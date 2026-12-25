#!/usr/bin/env bash
# Check the native Qt client and the private input hook using synthetic data.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-clash-verge"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir -p fixture/distro fixture/.private
cmake -S "$root/distro/src/plaverge" -B ui -G Ninja
cmake --build ui
test -x ui/plaverge
grep -qx 'Name=PlaVerge' "$pkg/plaverge.desktop"
grep -qx 'Icon=plaverge' "$pkg/plaverge.desktop"
grep -qx 'Exec=/usr/bin/plaverge' "$pkg/plaverge.desktop"
ctest --test-dir ui --output-on-failure
! grep -Eiq 'webkitgtk|tauri|cargo build' "$pkg/Config.in" "$pkg/planux-clash-verge.mk"
cat > Makefile <<'EOF'
BR2_EXTERNAL_PLANUX_PATH := $(CURDIR)/fixture/distro
TARGET_DIR := $(CURDIR)/scratch
INSTALL := install
include $(recipe)
check:
	$(PLANUX_CLASH_VERGE_INSTALL_SUBSCRIPTION)
stage/install:
	$(PLANUX_CLASH_VERGE_INSTALL_TARGET_CMDS)
	$(if $(findstring verge-mihomo-alpha,$(PLANUX_CLASH_VERGE_PERMISSIONS)),$(error unexpected alpha permissions))
	$(if $(findstring /usr/bin/verge-mihomo f 0750 root planux,$(PLANUX_CLASH_VERGE_PERMISSIONS)),,$(error missing stable permissions))
EOF
# Exercise both a clean install and an upgrade from a dual-core package.
mkdir -p stage/ui stage/upstream/usr/bin 'stage/upstream/usr/lib/Clash Verge/resources'
touch stage/ui/plaverge stage/plaverge-tun
printf 'stable\n' >stage/upstream/usr/bin/verge-mihomo
for state in clean upgrade; do
    if [[ $state == upgrade ]]; then
        touch stage/upstream/usr/bin/verge-mihomo-alpha scratch/usr/bin/verge-mihomo-alpha
    fi
    make -s recipe="$pkg/planux-clash-verge.mk" PLANUX_CLASH_VERGE_PKGDIR="$pkg" stage/install
    cmp stage/upstream/usr/bin/verge-mihomo scratch/usr/bin/verge-mihomo
    test ! -e scratch/usr/bin/verge-mihomo-alpha
    test ! -L scratch/usr/bin/verge-mihomo-alpha
done
if grep -q 'verge-mihomo-alpha' "$pkg/plaverge-tun.c"; then
    echo 'TUN setup must work with stable Mihomo alone' >&2
    exit 1
fi
unset PLANUX_PLAVERGE_SUBSCRIPTION_FILE
check() { make -s recipe="$pkg/planux-clash-verge.mk" "$@" check; }
file=scratch/etc/plaverge/subscription.url
check
test -f "$file" && test ! -s "$file"
printf '%s\n' 'https://example.invalid/sub/test-only/clash.yaml' > fixture/.private/plaverge.url
check
cmp fixture/.private/plaverge.url "$file"
test "$(stat -c %a "$file")" = 600
check PLANUX_PLAVERGE_SUBSCRIPTION_FILE=
test ! -s "$file"
echo 'plaverge branding, Planux-managed updates, subscription hooks and private defaults passed'
