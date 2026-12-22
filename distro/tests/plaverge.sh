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
assert "updater" not in config["plugins"]
assert config["bundle"]["createUpdaterArtifacts"] is False

root = Path("source")
for manifest in ("package.json", "pnpm-lock.yaml", "src-tauri/Cargo.toml", "Cargo.lock"):
    assert "plugin-updater" not in (root / manifest).read_text(), manifest
for capability in (root / "src-tauri/capabilities").glob("*.json"):
    assert "updater:" not in capability.read_text(), capability

# Old preferences and cached installers must have no executable update path.
for directory in ("src", "src-tauri/src"):
    for path in (root / directory).rglob("*"):
        if path.suffix not in (".ts", ".tsx", ".rs"):
            continue
        code = path.read_text()
        for marker in ("tauri_plugin_updater", "@tauri-apps/plugin-updater",
                       "SilentUpdater", "auto_check_update", "install_update",
                       "cancel_update_download", "upgrade_clash_core", "checkUpdateSafe",
                       "releases/download/updater/"):
            assert marker not in code, (path, marker)

# Subscription updates have their own IPC command and scheduler.
assert "cmd::update_profile," in (root / "src-tauri/src/ipc.rs").read_text()
assert "commands.updateProfile(" in (root / "src/services/cmds.ts").read_text()
assert "init_timer()," in (root / "src-tauri/src/utils/resolve/mod.rs").read_text()
assert "feat::update_profile(" in (root / "src-tauri/src/core/timer.rs").read_text()
assert "feat::update_profile(" in (root / "src-tauri/src/cmd/profile.rs").read_text()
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
echo 'plaverge branding, Planux-managed updates, subscription hooks and private defaults passed'
