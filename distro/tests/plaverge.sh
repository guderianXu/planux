#!/usr/bin/env bash
# Check the pinned source patches and the private input hook using synthetic data.
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd)
pkg="$root/distro/package/planux-clash-verge"
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir -p source fixture/distro fixture/.private
git -C "$root/3rdparty/clash-verge-rev" archive "$(git -C "$root" rev-parse :3rdparty/clash-verge-rev)" | tar xf - -C source
for patch in "$pkg"/[0-9]*.patch; do
    patch --batch --fuzz=0 -s -p1 < "$patch"
done
grep -qx 'Name=plaverge' "$pkg/clash-verge.desktop"
grep -qx 'Exec=/usr/bin/plaverge' "$pkg/clash-verge.desktop"
grep -q '<title>plaverge</title>' source/src/index.html
grep -Fq '.title("plaverge")' source/src-tauri/src/utils/resolve/window.rs
grep -Fq 'enable_tun_mode: Some(crate::core::runstate::RunState::sidecar_tun_ready())' source/src-tauri/src/config/verge.rs
grep -Fq '&& !crate::core::runstate::RunState::sidecar_tun_ready()' source/src-tauri/src/core/manager/lifecycle.rs
for option in TUN IP_ADVANCED_ROUTER IP_MULTIPLE_TABLES IPV6_MULTIPLE_TABLES EXT4_FS_SECURITY; do
    grep -qx "CONFIG_${option}=y" "$root/distro/board/x86_64/linux.config"
done
for core in verge-mihomo verge-mihomo-alpha; do
    grep -Fq "/usr/bin/$core f 0750 root planux " "$pkg/planux-clash-verge.mk"
done
python3 - <<'PY'
import json
from pathlib import Path
config = json.loads(Path("source/src-tauri/tauri.conf.json").read_text())
assert config["productName"] == "plaverge"
assert config["identifier"] == "io.github.clash-verge-rev.clash-verge-rev"
PY
cat > Makefile <<'EOF'
BR2_EXTERNAL_PLANUX_PATH := $(CURDIR)/fixture/distro
TARGET_DIR := $(CURDIR)/scratch
INSTALL := install
include $(recipe)
check:
	$(PLANUX_CLASH_VERGE_INSTALL_SUBSCRIPTION)
EOF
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
echo 'plaverge branding, data identity and private defaults passed'
