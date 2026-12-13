#!/usr/bin/env bash
# Run from the extracted codex-rs workspace with Buildroot's target environment.
set -euo pipefail
jobs=$1
strip=$2
export PATH="$HOME/.cargo/bin:$PATH"
RUSTUP_TOOLCHAIN=$(awk -F '"' '/^channel =/ {print $2}' rust-toolchain.toml)
export RUSTUP_TOOLCHAIN
export CARGO_NET_GIT_FETCH_WITH_CLI=true
STABLE_GIT_COMMIT=$(python3 -c 'import json; print(json.load(open("../codex-resources/voice/runtime.json"))["sourceCommit"])')
export STABLE_GIT_COMMIT
release="target/$CARGO_BUILD_TARGET/release"
build=(cargo build --locked --release --target "$CARGO_BUILD_TARGET" --jobs "$jobs")

# Codex checks the digest of the final sandbox executable at launch.
"${build[@]}" -p codex-bwrap --bin bwrap
"$strip" --strip-unneeded -o ../codex-resources/bwrap "$release/bwrap"
digest=$(sha256sum ../codex-resources/bwrap)
export CODEX_BWRAP_SHA256=${digest%% *}
"${build[@]}" -p codex-cli -p codex-code-mode-host -p codex-exec-server-cli \
    --bin codex --bin codex-code-mode-host --bin codex-exec-server
"$strip" --strip-unneeded "$release"/{codex,codex-code-mode-host,codex-exec-server}

# The GNU voice helper is versioned together with the CLI. Record the local
# CLI digest in the package inventory after stripping.
python3 - "$release/codex" <<'PY'
import hashlib
import json
import os
from pathlib import Path
import sys
import tomllib

version = tomllib.loads(Path("Cargo.toml").read_text())["workspace"]["package"]["version"]
target = os.environ["CARGO_BUILD_TARGET"]
inventory = Path("../codex-resources/voice/manifest.json")
voice = json.loads(inventory.read_text())
if (voice["voiceTarget"], voice["appVersion"], voice["buildCommit"]) != (
        target, version, os.environ["STABLE_GIT_COMMIT"]):
    sys.exit("Codex voice runtime does not match the target, version and source revision")
voice["appTarget"] = target
with open(sys.argv[1], "rb") as binary:
    voice["sha256"]["bin/codex"] = hashlib.file_digest(binary, "sha256").hexdigest()
inventory.write_text(json.dumps(voice, indent=2) + "\n")
package = {
    "layoutVersion": 1, "version": version, "target": target, "variant": "codex",
    "entrypoint": "bin/codex", "execServer": "bin/codex-exec-server",
    "resourcesDir": "codex-resources", "pathDir": "codex-path",
}
Path("../codex-package.json").write_text(json.dumps(package, indent=2) + "\n")
PY
