#!/usr/bin/env python3
"""Run inside Planux with the installed client. Uses no user credentials or paid model."""
import http.client
import http.server
import json
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import time

PROVIDER = "planux_fixture"


class Model(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        assert self.path == "/v1/responses" and body["model"] in ("alpha", "beta")
        assert self.headers.get("Authorization") == "Bearer fixture-only"
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        message = {"type": "message", "role": "assistant", "id": "m",
                   "content": [{"type": "output_text", "text": "ok"}]}
        for event in [{"type": "response.created", "response": {"id": "r"}},
                      {"type": "response.output_item.done", "item": message},
                      {"type": "response.completed", "response": {"id": "r", "status": "completed"}}]:
            self.wfile.write(f"event: {event['type']}\ndata: {json.dumps(event)}\n\n".encode())


def second_client(env, url, first):
    """Use the same persisted Codex store, with a separate stdio client."""
    proc = subprocess.Popen(["/usr/bin/codex", "app-server", "--listen", "stdio://"],
                            cwd=env["HOME"], env=env, stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE, text=True, stderr=subprocess.DEVNULL)

    def rpc(seq, method, **params):
        msg = {"method": method, "params": params}
        if seq:
            msg["id"] = seq
        print(json.dumps(msg), file=proc.stdin, flush=True)
        if seq:
            for line in proc.stdout:
                response = json.loads(line)
                if response.get("id") == seq:
                    assert "error" not in response, response
                    return response["result"]
            raise AssertionError("Codex exited")

    try:
        rpc(1, "initialize", clientInfo={"name": "planux_codex", "version": "0.1.0"})
        rpc(None, "initialized")
        threads = rpc(2, "thread/list", modelProviders=[], currentAccountOnly=True)
        assert first in [t["id"] for t in threads["data"]]
        service = {"name": "Fixture", "wire_api": "responses", "base_url": url,
                   "requires_openai_auth": False,
                   "auth": {"command": "/usr/bin/python3", "args": ["-I", "-c", "print('fixture-only')"], "cwd": "/"}}
        thread = rpc(3, "thread/start", modelProvider=PROVIDER, cwd=env["HOME"], model="beta",
                     config={"model_providers." + PROVIDER: service})["thread"]
        rpc(4, "turn/start", threadId=thread["id"], input=[{"type": "text", "text": "second", "text_elements": []}])
        for line in proc.stdout:
            if json.loads(line).get("method") == "turn/completed":
                break
        return thread["id"]
    finally:
        proc.stdin.close()
        try:
            proc.wait(4)
        except subprocess.TimeoutExpired:
            proc.terminate()
            proc.wait(4)


def check(home, url):
    config = home / ".config/Planux/Planux Codex"
    config.mkdir(parents=True)
    (config / "providers.json").write_text(json.dumps({PROVIDER: {
        "name": "Fixture", "models": ["alpha", "beta"], "url": url, "key": "fixture-only"}}))
    env = dict(HOME=str(home), CODEX_HOME=str(home), XDG_RUNTIME_DIR=str(home),
               LANG="C.UTF-8", PATH="/usr/bin:/bin")
    with socket.socket() as probe:
        probe.bind(("127.0.0.1", 0))
        port = probe.getsockname()[1]
    child = subprocess.Popen(["/usr/bin/planux-codex", "--web", str(port)],
                             env=env, cwd=home, stdout=subprocess.DEVNULL)

    def wait(condition):
        for _ in range(160):
            assert child.poll() is None
            if condition():
                return
            time.sleep(.1)
        raise TimeoutError("Web service did not reach expected state")

    try:
        wait(lambda: (config / "web.sock").exists())
        with socket.socket(socket.AF_UNIX) as control:
            control.settimeout(6)
            control.connect(str(config / "web.sock"))
            with control.makefile("rb") as stream:
                info = json.loads(stream.readline())
                if not info["key"]:
                    info = json.loads(stream.readline())
                assert info["key"], info["error"]

            def request(action="state", authorized=True, **args):
                connection = http.client.HTTPConnection("127.0.0.1", port, timeout=6)
                key = info["key"] if authorized else "wrong"
                connection.request("POST", "/session", json.dumps(dict(args, action=action)),
                                   {"Content-Type": "application/json", "Authorization": "Bearer " + key})
                response = connection.getresponse()
                data = response.read()
                connection.close()
                assert response.status == (200 if authorized else 401)
                assert b"fixture-only" not in data
                return json.loads(data) if data else None

            request(authorized=False)
            wait(lambda: request()["online"])
            state = request()
            assert "error" in request("send", revision="stale", text="no", provider=PROVIDER, model="alpha")
            assert request("send", revision=state["revision"], text="first", provider=PROVIDER, model="alpha")["ok"]
            wait(lambda: not request()["busy"] and request()["history"])
            state = request()
            assert state["messages"][-1]["body"] == "ok"
            other = second_client(env, url, state["thread"])
            wait(lambda: len(request()["history"]) == 2)
            assert request()["thread"] == state["thread"]
            assert request("resume", revision=request()["revision"], thread=other)["ok"]
            wait(lambda: not request()["busy"])
            state = request()
            assert state["thread"] == other and state["model"] == "beta"
            assert state["provider"] == PROVIDER and state["messages"][-1]["body"] == "ok"
            control.sendall(b"stop\n")
            assert child.wait(5) == 0
    finally:
        if child.poll() is None:
            child.terminate()
            child.wait(5)


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as root, http.server.ThreadingHTTPServer(("127.0.0.1", 0), Model) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try:
            check(Path(root), f"http://127.0.0.1:{server.server_port}/v1")
        finally:
            server.shutdown()
    print("Codex web, provider and two-way history tests passed")
