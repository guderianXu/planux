"""Run real PlaAgent/MCP/preview against a loopback Responses or Chat peer."""
import base64
import http.server
import json
import os
from pathlib import Path
import subprocess
import sys
import threading
import time

root = Path("test project").resolve()


class Peer(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        request = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        names = {t.get("function", t)["name"] for t in request["tools"]}
        if self.server.plan[0]!="done":
            assert "plaos_open_project" in names
        rows = request.get("input", request.get("messages"))
        previous = self.server.previous
        if not previous:
            assert "data:image/png" not in json.dumps(rows)
        if previous:
            window = self.server.window
            if previous == "close":
                if window in self.server.frames:
                    self.server.closed[window] = self.server.frames.pop(window)
                self.server.before.pop(window, None)
            if previous == "click":
                self.server.before[window] = self.server.frames.pop(window)
            if previous == "screenshot" and window not in self.server.frames:
                self.server.frames[window] = None
            expected = []
            if previous in ("close","recall_frame") and window in self.server.closed:
                expected.append((window,"已关闭",self.server.closed[window]))
            if previous=="screenshot":
                if window in self.server.before:
                    expected.append((window,"仅用于比较",self.server.before[window]))
                expected.append((window,"最近一次截图",self.server.frames[window]))
            # Unrelated status, file, and input operations carry no image bytes.
            assert json.dumps(rows).count("data:image/png") == len(expected)
            for index, (wid, label, saved) in enumerate(expected):
                caption = rows[-1]["content"][index*2]["text"]
                image = rows[-1]["content"][index*2+1]["image_url"]
                uri = image if isinstance(image, str) else image["url"]
                assert uri.startswith("data:image/png;base64,")
                assert len(base64.b64decode(uri.split(",")[1], validate=True)) > 500
                assert f"工作区 {wid}（{self.server.app or program(wid)}）" in caption
                assert label in caption and "帧" in caption
                if saved is not None:
                    assert uri == saved
                else:
                    assert previous == "screenshot" and wid == window
                    assert uri != self.server.before.get(wid)
                    assert uri not in self.server.frames.values()
                    self.server.frames[wid] = uri
            if expected:
                rows = rows[:-1]
            output = json.loads(rows[-1].get("output", rows[-1].get("content")))
            assert output["success"], output
            if previous == "close":
                self.server.window -= 1
            if previous in ("open", "open_project", "status") and not json.loads(output["output"])["ready"]:
                self.server.plan.insert(0,"status")
            time.sleep(.15)
        op = self.server.plan.pop(0)
        self.server.previous = op
        if op in ("open","open_project"):
            self.server.window += 1
        args = {"executable": program(self.server.window)} if op == "open_project" else {"workspace": self.server.window}
        if op=="open":
            args = {"app":self.server.app}
        if op == "click":
            args.update(x=200,y=180,button="left")
        if op=="recall_frame":
            assert op in names
            self.server.window=2
            args={"workspace":2}
        if op == "read_file":
            assert op in names
            args = {"path":"clicked"}
        if op == "done":
            item = dict(type="message", role="assistant", content=[dict(type="output_text", text="verified")])
            delta = dict(content="verified")
        else:
            self.server.index += 1
            token = "call-" + str(self.server.index)
            function = dict(name=op if op in ("read_file","recall_frame") else "plaos_"+op, arguments=json.dumps(args))
            item = dict(type="function_call", call_id=token, **function)
            delta = dict(tool_calls=[dict(index=0, id=token, type="function", function=function)])
        if "input" in request:
            body = "data: "+json.dumps(dict(type="response.completed", response=dict(status="completed",output=[item])))+"\n\n"
        else:
            body = "data: "+json.dumps(dict(choices=[dict(delta=delta)]))+"\n\ndata: [DONE]\n\n"
        self.send_response(200)
        self.send_header("Content-Type","text/event-stream")
        self.end_headers()
        self.wfile.write(body.encode())


def program(window):
    return "sample" if window == 1 else f"sample{window}"


with http.server.ThreadingHTTPServer(("127.0.0.1",0),Peer) as server:
    threading.Thread(target=server.serve_forever,daemon=True).start()
    cases = [(api,mode) for api in ("responses","chat") for mode in ("full","ask","stale","two","three","notes","notesAsk")]
    if os.getenv("PLANUX_TEST_PLAFOX")=="1":
        cases.append(("responses","plafox"))
    cases += [("responses",mode) for mode in ("decline","clientError","invalidReply")]
    cases += [("responses",mode) for mode in ("autoClose","stopTurn","denyAfterOpen")]
    if os.getenv("PLANUX_TEST_APPROVAL_TIMEOUT") == "1":
        cases.append(("responses","timeout"))
    for api,mode in cases:
        server.previous, server.index, server.frames = None, 0, {}
        server.closed, server.before, server.stale, server.window = {}, {}, mode=="stale", 0
        server.plan = ["open_project","screenshot","click"]
        if not server.stale:
            server.plan += ["screenshot","status"]
        if mode=="full":
            server.plan += ["screenshot","read_file"]
        if mode=="two":
            server.plan += ["open_project","screenshot","close"]
        if mode=="three":
            server.plan += ["open_project","screenshot","open_project","screenshot",
                            "close","status","click","screenshot","close"]
        server.plan += ["close","recall_frame","done"] if mode=="two" else ["close","done"]
        server.app = {"notes":"notes","notesAsk":"notes","plafox":"plafox"}.get(mode)
        if server.app:
            server.plan = ["open","status","screenshot","close","done"]
        if mode=="autoClose":
            server.plan = ["open_project"]*3 + ["done"]
        env = {k:os.environ[k] for k in ("HOME","LANG","PATH","WAYLAND_DISPLAY","XDG_RUNTIME_DIR")}
        env.update(PLAAGENT_CPP_VISION="1",PLAAGENT_CPP_API=api,PLAAGENT_CPP_MODEL="fixture",
                   PLAAGENT_CPP_URL=f"http://127.0.0.1:{server.server_port}/v1/{api}")
        with subprocess.Popen([sys.argv[1],"app-server","--listen","stdio://","--desktop","--local-projects",
                               "--plaos","fixture","fixture"],env=env,stdin=-1,stdout=-1,text=True) as proc:
            def send(**row):
                proc.stdin.write(json.dumps(dict(row,_localProject=str(root)))+"\n")
                proc.stdin.flush()

            def receive():
                row = json.loads(proc.stdout.readline())
                assert "error" not in row and "data:image/png" not in json.dumps(row), list(row)
                return row

            def rpc(method,**params):
                send(method=method,params=params,id=1)
                while True:
                    row=receive()
                    if row.get("id")==1:
                        return row["result"]

            rpc("initialize")
            for _ in range(50):
                if rpc("mcpServerStatus/list")["data"][0]["runtimeStatus"]=="connected":
                    break
                time.sleep(.05)
            tid=rpc("thread/start",cwd=str(root))["thread"]["id"]
            full=mode in ("full","stale","two","three","notes","plafox","autoClose","stopTurn")
            send(id=2,method="turn/start",params=dict(threadId=tid,approvalPolicy="never" if full else "on-request",
                 sandboxPolicy=dict(type="dangerFullAccess" if full else "workspaceWrite"),
                 input=[dict(type="text",text="verify project window and compare before and after")]))
            approvals=0
            resolved=0
            while True:
                row=receive()
                if row.get("method")=="turn/started":
                    turn_id=row["params"]["turn"]["id"]
                if (mode=="stopTurn" and row.get("method")=="item/started"
                    and row["params"]["item"].get("command","").startswith("plaos_open_project ")):
                    send(id=3,method="turn/interrupt",params=dict(threadId=tid,turnId=turn_id))
                if "id" in row and "method" in row:
                    assert not full, "full access stalled on approval"
                    if not approvals:
                        assert row["params"]["command"].startswith("plaos_open " if server.app else "plaos_open_project ")
                    assert "2 分钟" in row["params"]["reason"]
                    approvals+=1
                    if mode=="timeout":
                        started=time.monotonic()
                    elif mode=="clientError":
                        send(id=row["id"],error=dict(code=-32601,message="Unsupported client request"))
                    else:
                        decision={"ask":"accept","notesAsk":"accept","decline":"decline","invalidReply":"unknown",
                                  "denyAfterOpen":"accept" if approvals==1 else "decline"}[mode]
                        send(id=row["id"],result=dict(decision=decision))
                if row.get("method")=="serverRequest/resolved":
                    resolved+=1
                if row.get("method")=="turn/completed":
                    turn=row["params"]["turn"]
                    break
            assert resolved==approvals
            if mode in ("autoClose","stopTurn","denyAfterOpen"):
                assert turn["status"]=={"autoClose":"completed","stopTurn":"interrupted","denyAfterOpen":"failed"}[mode]
                def assert_closed(wid):
                    reply=rpc("mcpServer/tool/call",threadId=tid,server="plaos",tool="status",arguments={"workspace":wid})
                    assert reply["isError"] and "closed workspace" in reply["content"][0]["text"],reply
                for wid in range(1,server.window+1):
                    assert_closed(wid)
                if mode=="autoClose":
                    assert server.window==3
                    server.previous, server.plan, server.app = None, ["open","done"], "notes"
                    rpc("turn/start",threadId=tid,approvalPolicy="never",sandboxPolicy=dict(type="dangerFullAccess"),
                        input=[dict(type="text",text="next turn opens a new temporary window")])
                    while True:
                        row=receive()
                        if row.get("method")=="turn/completed":
                            assert row["params"]["turn"]["status"]=="completed"
                            break
                    assert_closed(4)
            elif full or mode in ("ask","notesAsk"):
                assert turn["status"]=="completed" and server.previous=="done"
                assert len(server.closed) == {"two":2,"three":3,"stale":0}.get(mode,1)
                assert not server.frames
                assert "data:image/png" not in json.dumps(rpc("thread/read",threadId=tid,includeTurns=True))
                assert approvals==(0 if full else server.index)
                if mode=="three":
                    server.previous, server.plan = None, ["done"]
                    rpc("turn/start",threadId=tid,approvalPolicy="never",
                        sandboxPolicy=dict(type="dangerFullAccess"),input=[dict(type="text",text="next turn")])
                    while True:
                        row=receive()
                        if row.get("method")=="turn/completed":
                            assert row["params"]["turn"]["status"]=="completed"
                            break
            else:
                assert approvals==1 and turn["status"]=="failed" and server.index==1
                item=turn["items"][-1]
                reason=turn["error"]["message"]
                if mode=="decline":
                    assert item["status"]=="declined" and "拒绝" in reason
                else:
                    assert item["status"]=="failed" and item["approvalOutcome"]==mode
                    assert "拒绝" not in reason and "未执行" in reason
                    if mode=="timeout":
                        assert time.monotonic()-started>=119 and "2 分钟" in reason
            proc.stdin.close()
            assert proc.wait(timeout=5)==0
            print("PASS",api,mode,"approval prompts",approvals,flush=True)
    server.shutdown()
