#!/usr/bin/env bash
# Exercise the installed commands and real weights without the user's network,
# home, session sockets, accounts, or running inference worker.
set -euo pipefail
gpu=()
mode=cpu
if [[ ${1:-} == --gpu ]]; then
  shift
  mode=gpu
  gpu+=(--ro-bind /sys /sys)
  for node in /dev/dri /dev/nvidia[0-9]* /dev/nvidiactl /dev/nvidia-uvm /dev/nvidia-modeset /dev/kfd; do
    if [[ -e $node ]]; then gpu+=(--dev-bind "$node" "$node"); fi
  done
fi
commands=()
if [[ ${1:-} == --commands ]]; then
  # Test a staged native install against the same read-only libraries and weights.
  staged=$(realpath -- "$2")
  shift 2
  for path in usr/bin/ai usr/libexec/planux-ai/planux_ai.py usr/libexec/plaagent-core; do
    test -x "$staged/$path"
    commands+=(--ro-bind "$staged/$path" "/$path")
  done
fi
if (( $# > 1 )); then echo "Usage: $0 [--gpu] [--commands staging-dir] [root]" >&2; exit 2; fi
root=$(realpath -- "${1:-/}")
distro=$(cd -- "$(dirname -- "$0")/.." && pwd)
read -r digest model < "$distro/package/planux-desktop-preview/ai-service/model.sha256"
printf '%s  %s\n' "$digest" "$root/usr/share/planux/ai/$model" | sha256sum -c -
test "$(readlink "$root/usr/bin/planux-ai")" = ../libexec/planux-ai/planux_ai.py
ulimit -c 0
timeout 240 bwrap --unshare-all --die-with-parent --new-session \
  --ro-bind "$root/usr" /usr --ro-bind "$root/lib" /lib --symlink lib /lib64 \
  "${commands[@]}" \
  --proc /proc --dev /dev "${gpu[@]}" --tmpfs /tmp --dir /tmp/home --dir /run/test \
  --chdir /tmp/home --clearenv --setenv HOME /tmp/home --setenv LANG C.UTF-8 \
  --setenv PATH /usr/bin --setenv XDG_CONFIG_HOME /tmp/home/.config \
  --setenv XDG_RUNTIME_DIR /run/test /usr/bin/python3 -IBu - "$mode" <<'PY'
from concurrent.futures import ThreadPoolExecutor
import errno
import json
import os
from pathlib import Path
import pty
import select
import subprocess
import sys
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

def workers(gpu=False):
    names = ("planux-llama-server-vulkan",) if gpu else ("planux-llama-server", "planux-llama-server-avx2")
    result = []
    for exe in Path("/proc").glob("[0-9]*/exe"):
        try:
            if exe.resolve().name in names:
                result.append((exe.parent.name, exe.resolve().name))
        except (FileNotFoundError, ProcessLookupError):
            pass
    return result

def interactive(device):
    # Split pseudo-terminals retain the real TTY paths and allow the test to
    # distinguish the first status from the first visible piece of the answer.
    out, writer = pty.openpty()
    status, err = pty.openpty()
    data = {out:b"", status:b""}
    events = {}
    start = time.monotonic()
    with subprocess.Popen(["ai","只用阿拉伯数字回答，12加18等于几？"],stdin=subprocess.DEVNULL,
                          stdout=writer,stderr=err,env={**os.environ,"TERM":"xterm-256color"}) as proc:
        os.close(writer)
        os.close(err)
        opened = set(data)
        while opened and time.monotonic()-start<90:
            for fd in select.select(list(opened),[],[],1)[0]:
                try:
                    chunk = os.read(fd,16384)
                except OSError as exc:
                    if exc.errno!=errno.EIO:
                        raise
                    chunk = b""
                if not chunk:
                    opened.remove(fd)
                    os.close(fd)
                    continue
                events.setdefault(fd,time.monotonic()-start)
                data[fd] += chunk
        assert proc.wait(timeout=3)==0, data[status]
    assert b"Ctrl+C" in data[status] and device.encode() in data[status]
    assert b"30" in data[out] and b"<think>" not in data[out] and b"\x1b" not in data[out],data
    assert events[status]<events[out]
    print(f"{device} status {events[status]:.3f}s first text {events[out]:.3f}s total {time.monotonic()-start:.3f}s")

def ask(number, provider=None):
    request = {"prompt": f"Reply with only the decimal answer to {number} + 15. No words."}
    if provider:
        request["provider"] = provider
    start = time.monotonic()
    reply = json.loads(subprocess.check_output(["planux-ai"], input=json.dumps(request).encode(), timeout=90))
    assert reply["source"] == "本地 Qwen3.8 2B" and str(number + 15) in reply["text"], reply
    assert "<think>" not in reply["text"]
    print(provider or "default", reply["source"], round(time.monotonic() - start, 3), "s")

assert not workers() and not workers(True)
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
interactive("CPU")
assert workers()==worker
subprocess.run(["ai","--new"],check=True,timeout=5)
assert not workers(True)
if sys.argv[1] == "gpu":
    cfg = config / "ai.ini"
    def choose(device):
        cfg.write_text("[PlanuxAI]\nbackend=llama.cpp\ninferenceDevice="+device+"\n")

    listing = json.loads(subprocess.check_output(["planux-ai", "--devices"], timeout=10))
    assert listing["devices"], "No usable Vulkan device"
    gpu = listing["devices"][0]
    print("Selected GPU", gpu["index"], gpu["name"])
    choose(gpu["id"])
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda i: ask(i, "llama.cpp"), (3, 7)))
    gpu_workers = workers(True)
    assert len(gpu_workers) == 1 and workers() == worker
    proc = Path("/proc") / gpu_workers[0][0]
    assert ("GGML_VK_VISIBLE_DEVICES="+str(gpu["index"])).encode() in (proc / "environ").read_bytes().split(b"\0")
    gpu_sock = sock.parent / ("vk-" + gpu["id"].split(":")[1] + ".sock")
    assert gpu_sock.is_socket() and gpu_sock.stat().st_mode & 0o077 == 0
    answer = subprocess.check_output(["ai", "只用阿拉伯数字回答，12加18等于几？"], text=True, timeout=90)
    assert "30" in answer and workers(True) == gpu_workers, answer
    interactive("GPU")
    assert workers(True)==gpu_workers
    assert subprocess.check_output(["ai", "--complete"], input="git sta", text=True, timeout=45).strip() == "tus"
    choose("vulkan:" + "0"*32)
    missing = subprocess.run(["planux-ai"], input=b'{"prompt":"test"}', capture_output=True, timeout=15)
    assert missing.returncode == 1 and "GPU" in json.loads(missing.stdout)["error"]
    choose("cpu")
    ask(10)
    assert workers() == worker
    deadline = time.monotonic() + 65
    while (workers(True) or gpu_sock.exists()) and time.monotonic() < deadline:
        time.sleep(1)
    assert not workers(True) and not gpu_sock.exists()
    assert workers() == worker
    print("Single-adapter inference, missing GPU, CPU reselection and idle GPU teardown passed")
for table in ("tcp", "tcp6", "udp", "udp6"):
    path = Path("/proc/net") / table
    assert not path.exists() or not path.read_text().splitlines()[1:], table
print("Offline inference, private worker reuse, completion and history passed")
PY
