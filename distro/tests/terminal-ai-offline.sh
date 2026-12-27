#!/usr/bin/env bash
# Exercise the installed commands and real weights without the user's network,
# home, session sockets, accounts, or running inference worker.
set -euo pipefail
root=$(realpath -- "${1:-/}")
distro=$(cd -- "$(dirname -- "$0")/.." && pwd)
read -r digest model < "$distro/package/planux-desktop-preview/ai-service/model.sha256"
printf '%s  %s\n' "$digest" "$root/usr/share/planux/ai/$model" | sha256sum -c -
test "$(readlink "$root/usr/bin/planux-ai")" = ../libexec/planux-ai/planux_ai.py
ulimit -c 0
timeout 240 bwrap --unshare-all --die-with-parent --new-session \
  --ro-bind "$root/usr" /usr --ro-bind "$root/lib" /lib --symlink lib /lib64 \
  --proc /proc --dev /dev --tmpfs /tmp --dir /tmp/home --dir /run/test \
  --chdir /tmp/home --clearenv --setenv HOME /tmp/home --setenv LANG C.UTF-8 \
  --setenv PATH /usr/bin --setenv XDG_CONFIG_HOME /tmp/home/.config \
  --setenv XDG_RUNTIME_DIR /run/test /usr/bin/python3 -IBu - <<'PY'
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import time

assert not Path("/proc/net/route").read_text().splitlines()[1:]
ipv6 = Path("/proc/net/ipv6_route")
assert not ipv6.exists() or all(row.split()[-1] == "lo" for row in ipv6.read_text().splitlines())
os.umask(0o077)
config = Path.home() / ".config/planux"
config.mkdir(parents=True)
(config / "terminal.ini").write_text("[PlanuxTerminal]\naiLocalOnly=true\naiCompletion=true\n")
pane = "a1" * 16
os.environ["PLANUX_TERMINAL_ID"] = pane

def workers():
    result = []
    for exe in Path("/proc").glob("[0-9]*/exe"):
        try:
            if exe.resolve().name in ("planux-llama-server", "planux-llama-server-avx2"):
                result.append((exe.parent.name, exe.resolve().name))
        except (FileNotFoundError, ProcessLookupError):
            pass
    return result

def ask(number, provider=None):
    request = {"prompt": f"Reply with only the decimal answer to {number} + 15. No words."}
    if provider:
        request["provider"] = provider
    start = time.monotonic()
    reply = json.loads(subprocess.check_output(["planux-ai"], input=json.dumps(request).encode(), timeout=90))
    assert reply["source"] == "本地 Qwen3.8 2B" and str(number + 15) in reply["text"], reply
    assert "<think>" not in reply["text"]
    print(provider or "default", reply["source"], round(time.monotonic() - start, 3), "s")

assert not workers()
ask(17, "local")
worker = workers()
assert len(worker) == 1
print("Active CPU worker", worker[0][1])
sock = Path("/run/test") / f"planux-ai-{os.getuid()}" / "llm.sock"
assert sock.is_socket() and all(p.stat().st_mode & 0o077 == 0 for p in (sock, sock.parent))
ask(9)
with ThreadPoolExecutor(max_workers=2) as pool:
    list(pool.map(lambda i: ask(i, "llama.cpp"), (5, 14)))
answer = subprocess.check_output(["ai", "只用阿拉伯数字回答，12加18等于几？"], text=True, timeout=90)
assert "30" in answer and "<think>" not in answer, answer
suffix = subprocess.check_output(["ai", "--complete"], input="git sta", text=True, timeout=45)
assert suffix.strip() == "tus", suffix
history = sock.parent / (pane + ".json")
assert history.is_file() and history.stat().st_mode & 0o077 == 0
subprocess.run(["ai", "--new"], check=True, timeout=5)
assert not history.exists() and workers() == worker
for table in ("tcp", "tcp6", "udp", "udp6"):
    path = Path("/proc/net") / table
    assert not path.exists() or not path.read_text().splitlines()[1:], table
print("Offline inference, private worker reuse, completion and history passed")
PY
