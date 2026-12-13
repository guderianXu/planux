#!/usr/bin/env bash
# Run the installed MCP process (or a package launcher passed as argv).
# Only this private Xvfb instance receives test input. Requires Weston 13+,
# xdotool, Xvfb, xauth and Python 3 with Pillow on the test host.
set -euo pipefail
if (( $# == 0 )); then set -- /usr/libexec/plaos-computer; fi
for size in 800x600 1024x768 1280x800; do
    xvfb-run -a -s "-screen 0 ${size}x24 -nolisten tcp -noreset" \
        timeout 45 bash -eu -c '
            export XDG_RUNTIME_DIR=$(mktemp -d)
            export WAYLAND_DISPLAY=plaos-test QT_QPA_PLATFORM=wayland
            weston --no-config --backend=x11-backend.so --shell=kiosk-shell.so \
                --width="${0%x*}" --height="${0#*x}" --renderer=pixman \
                --socket="$WAYLAND_DISPLAY" --idle-time=0 >"$XDG_RUNTIME_DIR/log" 2>&1 &
            pid=$!
            cleanup() {
                kill "$pid" 2>/dev/null || :
                wait "$pid" || :
                rm -rf -- "$XDG_RUNTIME_DIR"
            }
            trap cleanup EXIT
            for i in {1..50}; do
                [[ -S "$XDG_RUNTIME_DIR/$WAYLAND_DISPLAY" ]] && break
                sleep .1
            done
            kill -0 "$pid" || { cat "$XDG_RUNTIME_DIR/log"; exit 1; }
            python3 - "$0" "$@"
        ' "$size" "$@" <<'PY'
import base64
import io
import json
import subprocess
import sys
import time
from PIL import Image

width, height = map(int, sys.argv[1].split("x"))


def launch(*options):
    return subprocess.Popen([*sys.argv[2:], *options], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)


def rpc(method, **params):
    request = dict(jsonrpc="2.0", id=7, method=method, params=params)
    print(json.dumps(request), file=server.stdin, flush=True)
    response = json.loads(server.stdout.readline())
    assert response["id"] == 7 and "result" in response, response
    return response["result"]


def tool(action, workspace=1, error=False, **args):
    if action != "open":
        args["workspace"] = workspace
    response = rpc("tools/call", name=action, arguments=args)
    result = json.loads(response["content"][0]["text"])
    assert response["isError"] == error, (action, result)
    if action == "screenshot" and not error:
        image = response["content"][1]
        assert image["type"] == "image" and image["mimeType"] == "image/png"
        frame = Image.open(io.BytesIO(base64.b64decode(image["data"]))).convert("RGB")
        assert frame.size == (1024, 640)
        return frame
    assert len(response["content"]) == 1
    return result


def click(x, y, button=1):
    subprocess.run(["xdotool", "mousemove", str(x), str(y), "click", str(button)], check=True)
    time.sleep(.15)


def start(workspace, app, manual=False):
    status = tool("open", app=app)
    assert status["workspace"] == workspace
    if manual:
        assert status["state"] == "pending"
        time.sleep(.4)
        click(width-49, height-27, 3)
        assert tool("screenshot", workspace, error=True)["state"] == "pending"
        click(width-49, height-27)
    else:
        assert status["state"] == "running", status
    for _ in range(120):
        if tool("status", workspace)["ready"]:
            return
        time.sleep(.1)
    raise AssertionError("no guest frame")


def pixel_count(image, rect):
    return sum(max(pixel) < 150 for pixel in image.crop(rect).getdata())


server = launch()
try:
    rpc("initialize", protocolVersion="2025-06-18")
    tool("open", app="notes", auto_approve=True, error=True)
    start(1, "notes", manual=True)
    tool("screenshot")
    tool("close")
finally:
    server.stdin.close()
    assert server.wait(timeout=10) == 0

server = launch("--auto-approve")
try:
    assert rpc("initialize", protocolVersion="2025-06-18")["capabilities"] == {"tools": {}}
    assert {"screenshot", "click", "type", "key"} <= {t["name"] for t in rpc("tools/list")["tools"]}
    tool("open", app="shell", error=True)
    tool("open", app="notes", command="ignored", error=True)
    start(1, "notes")
    tool("type", text="before screenshot", error=True)
    tool("screenshot")
    tool("click", x=1024, y=0, button="left", error=True)
    tool("click", x=60, y=90, button="left")
    tool("type", text="Plaos · 后台工作区")
    time.sleep(.4)
    assert pixel_count(tool("screenshot"), (25, 75, 300, 120)) > 180
    tool("drag", x=30, y=94, to_x=100, to_y=94)
    tool("scroll", x=90, y=94, steps=1)
    click(width-170, height-27)
    assert tool("status")["state"] == "paused"
    tool("key", key="Return", error=True)
    tool("screenshot", error=True)
    click(width//2, height//2)
    assert tool("status")["state"] == "manual"
    tool("close", error=True)
    tool("type", text="denied", error=True)
    tool("screenshot", error=True)
    subprocess.run(["xdotool", "key", "Return", "type", "Manual"], check=True)
    click(width-106, height-27)
    assert tool("status")["state"] == "running"
    tool("type", text="stale", error=True)
    assert pixel_count(tool("screenshot"), (25, 115, 240, 155)) > 90
    start(2, "notes")
    tool("screenshot", 2)
    tool("key", 2, key="Ctrl+V")
    tool("key", 1, key="Ctrl+A")
    tool("type", 1, text="Working in the background")
    time.sleep(.4)
    assert pixel_count(tool("screenshot", 2), (25, 75, 300, 120)) < 60
    assert pixel_count(tool("screenshot", 1), (210, 75, 400, 120)) > 80
    tool("close", 2)
    tool("status", 2, error=True)
    tool("close", 1)
    print("PASS", sys.argv[1], "manual and automatic approval, capture, input, takeover, stale commands, parallel seats, clipboard")
finally:
    server.stdin.close()
    assert server.wait(timeout=10) == 0
PY
done
