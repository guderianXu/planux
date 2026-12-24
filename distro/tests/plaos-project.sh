#!/usr/bin/env bash
# A private headless Wayland display hosts the real preview. No visible windows.
set -euo pipefail
program=$(realpath "${1:-/usr/libexec/plaos-computer}")
check=$(realpath "$(dirname "$0")/plaos-project.py")
work=$(mktemp -d)
trap 'if [[ -n ${pid:-} ]]; then kill "$pid" 2>/dev/null || :; wait "$pid" || :; fi; rm -rf -- "$work"' EXIT
cd "$work"
export HOME="$work" XDG_RUNTIME_DIR="$work" WAYLAND_DISPLAY=test-outer QT_QPA_PLATFORM=offscreen LANG=C.UTF-8
unset DISPLAY DBUS_SESSION_BUS_ADDRESS
cat > host.cpp <<'EOF'
#include <QGuiApplication>
#include <QWaylandCompositor>
#include <QWaylandOutput>
#include <QWaylandXdgShell>
#include <QWaylandView>
#include <QTimer>
int main(int argc,char **argv) {
    QGuiApplication app(argc,argv);
    QWaylandCompositor compositor;
    compositor.setUseHardwareIntegrationExtension(false);
    compositor.setSocketName("test-outer");
    auto *output=new QWaylandOutput(&compositor,nullptr);
    output->setSizeFollowsWindow(false);
    QWaylandOutputMode mode({1200,800},60000);
    output->addMode(mode,true);
    output->setCurrentMode(mode);
    auto *shell=new QWaylandXdgShell(&compositor);
    QObject::connect(shell,&QWaylandXdgShell::toplevelCreated,[](QWaylandXdgToplevel *t){t->sendMaximized({700,500});});
    QObject::connect(&compositor,&QWaylandCompositor::surfaceCreated,[&](QWaylandSurface *s){
        auto *view=new QWaylandView(s,s);
        view->setSurface(s);
        view->setOutput(output);
        QObject::connect(s,&QWaylandSurface::redraw,s,[s,view]{
            s->frameStarted(); view->advance(); s->sendFrameCallbacks();
        });
    });
    compositor.create();
    return app.exec();
}
EOF
mkdir 'test project'
cat > sample.cpp <<'EOF'
#include <QGuiApplication>
#include <QPainter>
#include <QRasterWindow>
#include <QFile>
#include <QKeyEvent>
class Guest : public QRasterWindow {
    bool clicked=false;
    void paintEvent(QPaintEvent *) override {
        QPainter painter(this);
        painter.fillRect(0,0,width(),height(),clicked?Qt::green:Qt::blue);
        painter.setPen(Qt::white);
        painter.drawText(40,50,QString::number(QCoreApplication::applicationPid()));
    }
    void mousePressEvent(QMouseEvent *) override {
        clicked=true;
        QFile marker("clicked");
        if (!marker.open(QIODevice::WriteOnly)) return;
        update();
    }
};
int main(int argc,char **argv) {
    if (qgetenv("WAYLAND_DISPLAY")!="wayland-0" || qEnvironmentVariableIsSet("DBUS_SESSION_BUS_ADDRESS")
        || qEnvironmentVariableIsSet("PLAOS_GUEST_FD")) return 3;
    QGuiApplication app(argc,argv);
    Guest window;
    window.resize(1024,640);
    window.show();
    return app.exec();
}
EOF
c++ -std=c++17 -fPIC sample.cpp $(pkg-config --cflags --libs Qt6Gui) -o 'test project/sample'
cp 'test project/sample' 'test project/sample2'
cp 'test project/sample' 'test project/sample3'
c++ -std=c++17 -fPIC host.cpp $(pkg-config --cflags --libs Qt6WaylandCompositor Qt6Gui) -o host
./host &
pid=$!
for i in {1..50}; do [[ -S "$WAYLAND_DISPLAY" ]] && break; sleep .1; done
[[ -S "$WAYLAND_DISPLAY" ]]
timeout 45 python3 - "$program" <<'PY'
import base64, json, pathlib, subprocess, sys, time
root=pathlib.Path("test project").resolve()
(root/"link").symlink_to(root/"sample")
def request(method,**args):
    p.stdin.write(json.dumps(dict(jsonrpc="2.0",id=1,method=method,params=args))+"\n")
    p.stdin.flush()
    return json.loads(p.stdout.readline())["result"]
def call(name,**args):
    return request("tools/call",name=name,arguments=args,_meta={"project":str(root)})
def value(result):
    assert not result["isError"],result["content"][0]
    return json.loads(result["content"][0]["text"])
for mode in ("--web","--auto-approve","--plaagent"):
    with subprocess.Popen([sys.argv[1],mode],stdin=-1,stdout=-1,text=True) as p:
        names={x["name"] for x in request("tools/list")["tools"]}
        assert ("open_project" in names)==(mode=="--plaagent")
        assert "finish_turn" not in names and "plaos/finishTurn" not in names
        if mode=="--plaagent":
            for path in ("../host","/usr/bin/id","link","sample -x"):
                assert call("open_project",executable=path)["isError"]
            session=value(call("open_project",executable="sample"))
            w=session["workspace"]
            for i in range(80):
                if session["ready"]: break
                time.sleep(.1)
                session=value(call("status",workspace=w))
            assert session["ready"],session
            def screenshot():
                result=call("screenshot",workspace=w)
                value(result)
                raw=base64.b64decode(result["content"][1]["data"],validate=True)
                assert raw.startswith(b"\x89PNG") and len(raw)>500
                return raw
            before=screenshot()
            value(call("click",workspace=w,x=200,y=180,button="left"))
            time.sleep(.3)
            assert (root/"clicked").exists() and screenshot()!=before
            value(call("close",workspace=w))
            paused=value(call("open_project",executable="sample"))["workspace"]
            for _ in range(80):
                if value(call("status",workspace=paused))["ready"]: break
                time.sleep(.1)
            assert value(call("browser_pause",workspace=paused))["state"]=="paused"
            fresh=value(call("open_project",executable="sample2"))["workspace"]
            assert call("finish_turn",workspace=fresh)["isError"]
            assert request("plaos/finishTurn",workspaces=[w,paused,fresh])["remaining"]==[paused]
            assert value(call("status",workspace=paused))["state"]=="paused"
            assert call("status",workspace=fresh)["isError"]
            print("PASS private cleanup without screenshot, paused workspace preserved")
        p.stdin.close()
        assert p.wait(timeout=5)==0
print("PASS project ELF, private nested Wayland, screenshot, click, changed frame, close, path restrictions")
PY
if [[ -x "$(dirname "$program")/plaagent-core" ]]; then
    limit=90
    if [[ ${PLANUX_TEST_APPROVAL_TIMEOUT:-0} == 1 ]]; then limit=190; fi
    timeout "$limit" python3 "$check" "$(dirname "$program")/plaagent-core"
fi
