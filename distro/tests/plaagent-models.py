#!/usr/bin/env python3
"""Headless PlaAgent model routing tests. Only the loopback fixture receives a turn."""
import base64
import hashlib
import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, HTTPServer

core = str(Path(sys.argv[1]).resolve())
signal.alarm(30)


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        pictures = [part["image_url"] for item in body["input"] if isinstance(item.get("content"), list)
                    for part in item["content"] if part["type"] == "input_image"]
        assert pictures == [png] * 10
        assert body["model"] == "custom-model"
        self.send_response(400)
        self.send_header("Content-Type", "application/json")
        self.end_headers()
        self.wfile.write(b'{"error":{"code":"model_not_found",')
        self.wfile.flush()
        self.wfile.write(b'"message":"private fixture detail"}}')


def rpc(method, **params):
    packet = {"id": 1, "method": method, "params": params}
    proc.stdin.write(json.dumps(packet) + "\n")
    proc.stdin.flush()
    for line in proc.stdout:
        obj = json.loads(line)
        if obj.get("id") == 1:
            return obj
    raise AssertionError(method)


def start(**settings):
    env = {k: v for k, v in os.environ.items() if not k.startswith("PLAAGENT_")}
    env.update(HOME=str(home), PLAAGENT_HOME=str(home / "state"), **settings)
    return subprocess.Popen([core, "app-server", "--listen", "stdio://", "--desktop"],
                            env=env, cwd=home, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                            text=True, encoding="utf-8")


with tempfile.TemporaryDirectory() as directory:
    home = Path(directory)
    png = ("data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAIAAACQd1Pe"
           "AAAADElEQVR4nGNgYPgPAAEDAQAIicLsAAAAAElFTkSuQmCC")
    with HTTPServer(("127.0.0.1", 0), Fixture) as server:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        with start(PLAAGENT_CPP_URL=f"http://127.0.0.1:{server.server_port}/v1/responses",
                   PLAAGENT_CPP_MODEL="custom-model", PLAAGENT_CPP_API="responses",
                   PLAAGENT_CPP_API_KEY="fixture") as proc:
            assert "result" in rpc("initialize")
            model = rpc("model/list")["result"]["data"][0]
            assert model["model"] == "custom-model" and "image" in model["inputModalities"]
            row = rpc("thread/start", cwd=directory)["result"]["thread"]
            assert "result" in rpc("turn/start", threadId=row["id"], approvalPolicy="never",
                                   input=[{"type": "image", "url": png}] * 10)
            for line in proc.stdout:
                event = json.loads(line)
                if event.get("method") == "turn/completed":
                    msg = event["params"]["turn"]["error"]["message"]
                    assert "HTTP 400" in msg and "private fixture detail" not in msg
                    assert "不支持" in msg
                    break
            else:
                raise AssertionError("missing error")
        server.shutdown()

    # Create a legacy thread with a synthetic failure and a fake local login.
    # Never start a turn or request the online catalog in this second process.
    with start() as proc:
        assert "result" in rpc("initialize")
        row = rpc("thread/start", cwd=directory)["result"]["thread"]
        assert row["model"] == "gpt-5"
        path, = (home / "state/sessions").glob("*/" + row["id"] + ".json")
        data = json.loads(path.read_text())
        data["turns"] = [{"status": "failed", "error": {"message": "HTTP 400"}}]
        path.write_text(json.dumps(data))
        before = path.read_bytes()
        key = hashlib.sha256(b"https://chatgpt.com/backend-api/codex/responses\0").hexdigest()
        credential = home / "state/credentials" / (key + ".key")
        credential.parent.mkdir(mode=0o700, exist_ok=True)
        claims = base64.urlsafe_b64encode(b'{"name":"Fixture User","email":"private@example.org"}').rstrip(b"=")
        credential.write_bytes(b"device\nfixture." + claims + b".placeholder")
        credential.chmod(0o600)
        assert rpc("account/read")["result"]["account"]["name"] == "Fixture User"
        response = rpc("thread/resume", threadId=row["id"])["result"]
        assert response["model"] != "gpt-5" and path.read_bytes() == before
        assert "error" in rpc("thread/start", cwd=directory, model="unlisted-fixture")
        data["route"] = "wrong-route"
        path.write_text(json.dumps(data))
        assert "error" in rpc("thread/resume", threadId=row["id"])
    with start(PLAAGENT_CPP_MODEL="pinned") as proc:
        assert "result" in rpc("initialize")
        assert rpc("config/read")["result"]["config"]["model"] == "pinned"
print("PlaAgent model routing checks passed")
