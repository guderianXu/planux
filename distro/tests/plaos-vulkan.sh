#!/usr/bin/env bash
# A live Wayland session and Vulkan-capable GPU are required.
set -euo pipefail
: "${XDG_RUNTIME_DIR:?Run in a Wayland desktop session}"
: "${WAYLAND_DISPLAY:?Run in a Wayland desktop session}"
program=$(realpath "${1:-/usr/libexec/plaos-computer}")
src=$(realpath "$(dirname "$0")/plaos-vulkan.cpp")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir live
c++ -std=c++17 -fPIC ${PLANUX_TEST_VK_FP16:+-DPLANUX_TEST_VK_FP16} "$src" $(pkg-config --cflags --libs Qt6Gui vulkan) -o live/vk-check
timeout 35 python3 -u - "$program" <<'PY'
import base64, json, pathlib, subprocess, sys, time
root=pathlib.Path("live").resolve()
service=sys.argv[1]
with subprocess.Popen([service,"--plaagent"],stdin=-1,stdout=-1,text=True) as proc:
    def call(name,**args):
        params=dict(name=name,arguments=args,_meta=dict(project=str(root)))
        proc.stdin.write(json.dumps(dict(jsonrpc='2.0',id=1,method="tools/call",params=params))+"\n");proc.stdin.flush()
        row=json.loads(proc.stdout.readline())["result"]
        fields=json.loads(row["content"][0]["text"])
        assert not row.get('isError'),fields
        if name=='screenshot':return base64.b64decode(row["content"][1]["data"])
        return fields
    try:
        opened=call('open_project',executable='vk-check')
        print(opened,flush=True)
        w=opened["workspace"]
        for i in range(70):
            time.sleep(.15)
            status=call('status',workspace=w)
            if status.get("ready"):break
            if status.get("state")=="failed":break
        print(status,flush=True)
        assert status.get('ready')
        for name,color in (("before","blue"),("after","#00ff00")):
            if name=="after":
                call("click",workspace=w,x=512,y=320,button="left")
                time.sleep(.5)
            path=pathlib.Path(name+".png")
            path.write_bytes(call("screenshot",workspace=w))
            subprocess.run([root/"vk-check",path,color],check=True)
        print(call("close",workspace=w))
        print("PASS Vulkan swapchain and orientation, screenshot, click and updated frame")
    finally:
        proc.stdin.close();proc.wait(timeout=8)
PY
