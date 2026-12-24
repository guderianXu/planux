#!/usr/bin/env bash
# Requires SDL3 and a running Wayland session. The probe only sees the private seat.
set -euo pipefail
: "${XDG_RUNTIME_DIR:?}" "${WAYLAND_DISPLAY:?}"
program=$(realpath "${1:-/usr/libexec/plaos-computer}")
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cd "$work"
mkdir live
cat > probe.cpp <<'CPP'
#include <SDL3/SDL.h>
#include <cstdio>
int main() {
    if (!SDL_Init(SDL_INIT_VIDEO)) return 1;
    SDL_Window *w = SDL_CreateWindow("Pointer probe", 1024, 640, SDL_WINDOW_BORDERLESS);
    if (!w || !SDL_GetWindowSurface(w) || !SDL_UpdateWindowSurface(w)) return 2;
    auto *out = fopen("motion", "w");
    if (!out) return 3;
    SDL_Event e;
    while (SDL_WaitEventTimeout(&e, 20000)) {
        if (e.type == SDL_EVENT_QUIT) break;
        if (e.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
            const bool enable = !SDL_GetWindowRelativeMouseMode(w);
            if (!SDL_SetWindowRelativeMouseMode(w, enable)) {
                fprintf(stderr, "%s\n", SDL_GetError());
                return 4;
            }
            fprintf(out, "lock %d\n", int(enable));
        }
        if (e.type == SDL_EVENT_MOUSE_MOTION) {
            const auto &m = e.motion;
            if (SDL_GetWindowRelativeMouseMode(w))
                fprintf(out, "delta %.0f %.0f\n", m.xrel, m.yrel);
            else
                fprintf(out, "point %.0f %.0f\n", m.x, m.y);
        }
        fflush(out);
    }
    fclose(out);
    SDL_DestroyWindow(w);
    SDL_Quit();
}
CPP
c++ -std=c++17 probe.cpp $(pkg-config --cflags --libs sdl3) -o live/probe
timeout 35 python3 -u - "$program" <<'PY'
import json, pathlib, subprocess, sys, time
root = pathlib.Path("live").resolve()
with subprocess.Popen([sys.argv[1], "--plaagent"], stdin=-1, stdout=-1, text=True) as proc:
    def call(name, **args):
        params = dict(name=name, arguments=args, _meta=dict(project=str(root)))
        print(json.dumps(dict(jsonrpc="2.0", id=1, method="tools/call", params=params)), file=proc.stdin, flush=True)
        reply = json.loads(proc.stdout.readline())["result"]
        result = json.loads(reply["content"][0]["text"])
        assert not reply["isError"], result
        return result

    def wait_for(test):
        for _ in range(100):
            if test():
                return
            time.sleep(.05)
        raise AssertionError((call("status", workspace=w), events()))

    def events():
        return (root/"motion").read_text().splitlines()

    try:
        w = call("open_project", executable="probe")["workspace"]
        wait_for(lambda: call("status", workspace=w)["ready"])
        call("screenshot", workspace=w)
        def toggle(expected):
            call("click", workspace=w, x=460, y=315, button="left")
            wait_for(lambda: call("status", workspace=w)["pointerLocked"] == expected)
        toggle(True)
        for count in (1, 2):
            call("move", workspace=w, x=612, y=280)
            wait_for(lambda: events().count("delta 100 -40") == count)
        call("move", workspace=w, x=452, y=400)
        wait_for(lambda: "delta -60 80" in events())
        toggle(False)
        call("move", workspace=w, x=340, y=210)
        wait_for(lambda: "point 340 210" in events())
        toggle(True)
        paused = call("browser_pause", workspace=w)
        assert paused["state"] == "paused" and not paused["pointerLocked"], paused
        print("PASS SDL3 repeated relative motion, reverse, unlock, absolute movement and pause")
    finally:
        proc.stdin.close()
        proc.wait(timeout=8)
PY
