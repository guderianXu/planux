#!/usr/bin/env python3
"""Run inside Planux with the installed client. Uses no user credentials or paid model."""
import base64
import http.client
import http.server
import json
import os
from pathlib import Path
import socket
import struct
import subprocess
import tempfile
import threading
import time
import zlib

PROVIDER = "planux_fixture"


def swatch(rgb):
    """A small RGB PNG for exercising the real inline image transport."""
    def chunk(tag, data):
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data))

    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 32, 32, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress((b"\0" + rgb * 32) * 32)) + chunk(b"IEND", b""))
    return "data:image/png;base64," + base64.b64encode(png).decode()


PHOTOS = [swatch(b"\x00\x80\x80"), swatch(b"\xff\x7f\x50")]


class Model(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_POST(self):
        body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
        assert self.path == "/v1/responses" and body["model"] in ("alpha", "beta", self.server.test_model)
        assert self.headers.get("Authorization") == "Bearer fixture-only"
        # Codex can pin the initial effort for cache reuse and send changes as input items.
        effort = (body.get("reasoning") or {}).get("effort")
        for item in body["input"]:
            if item.get("type") == "configuration_update":
                effort = item["reasoning"]["effort"]
        self.server.options = (body["model"], effort, body.get("service_tier"))
        self.server.used_skill = "fixture-writing-style" in json.dumps(body["input"])
        self.server.images = [part["image_url"] for message in body["input"] if message.get("role") == "user"
                              for part in message["content"] if part["type"] == "input_image"]
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.end_headers()
        message = {"type": "message", "role": "assistant", "id": f"m{time.monotonic_ns()}",
                   "content": [{"type": "output_text", "text": self.server.answer}]}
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
        other_project = Path(env["HOME"]) / "另一个项目"
        other_project.mkdir()
        thread = rpc(3, "thread/start", modelProvider=PROVIDER, cwd=str(other_project), model="beta",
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


def check(home, server):
    url = f"http://127.0.0.1:{server.server_port}/v1"
    server.test_model = None
    server.answer = "ok"
    skill = home / "skills" / "test-writing"
    skill.mkdir(parents=True)
    (skill / "SKILL.md").write_text("---\nname: test-writing\ndescription: Test local skill selection\n---\n\nUse fixture-writing-style.\n")
    (home / "config.toml").write_text(f'openai_base_url = "{url}"\n')
    (home / "auth.json").write_text(json.dumps({"OPENAI_API_KEY": "fixture-only"}))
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

            def request(action="state", authorized=True, status=200, **args):
                connection = http.client.HTTPConnection("127.0.0.1", port, timeout=48 if args.get("images") else 6)
                key = info["key"] if authorized else "wrong"
                connection.request("POST", "/session", json.dumps(dict(args, action=action)),
                                   {"Content-Type": "application/json", "Authorization": "Bearer " + key})
                response = connection.getresponse()
                data = response.read()
                connection.close()
                assert response.status == (status if authorized else 401), response.status
                assert b"fixture-only" not in data
                return json.loads(data) if data else None

            request(authorized=False)
            wait(lambda: request()["online"])
            wait(lambda: any(s["name"] == "test-writing" for s in request()["skills"]))
            state = request()
            appearance = state["appearance"]
            assert not appearance["light"]["dark"] and appearance["dark"]["dark"]
            assert appearance["light"]["bg"] != appearance["dark"]["bg"]
            assert appearance["light"]["accentText"] == "#ffffff"
            assert appearance["dark"]["accentText"] == "#000000"
            assert appearance["chatSize"] == 16 and appearance["codeSize"] == 13
            assert "error" in request("send", revision="stale", text="no", provider=PROVIDER, model="alpha")
            send = dict(revision=state["revision"], text="first", provider=PROVIDER, model="alpha")
            assert state["quota"]["remaining"] is None
            assert {m["id"] for m in state["accessModes"]} == {"ask","auto","full"}
            assert "error" in request("send", access="full", **send)
            assert "error" in request("send", access="other", **send)
            assert "error" in request("send", effort="invalid", **send)
            assert "error" in request("send", fast=True, **send)
            assert "error" in request("send", fast="false", **send)
            request("send", images=["file:///tmp/example.png"], status=400, **send)
            request("send", images=PHOTOS * 5, status=400, **send)
            request("new", images=PHOTOS, status=400)
            request("send", text="x"*65537, status=413)
            assert "error" in request("send", images=["data:image/png;base64,AAAA"], **send)
            send["text"] = "$test-writing first"
            assert request("send", images=PHOTOS, **send)["ok"]
            wait(lambda: not request()["busy"] and request()["history"])
            state = request()
            assert state["messages"][-1]["body"] == "ok"
            assert state["messages"][-1]["duration"].startswith("用时 ")
            assert state["messages"][-1]["completed"] and "完成于" in state["messages"][-1]["timeDetails"]
            assert server.used_skill
            assert server.images == PHOTOS, [s[:40] for s in server.images]
            first = state["thread"]
            ids = state["messages"][0]["images"]
            assert len(ids) == 2 and "base64," not in json.dumps(state)
            request("image", thread=first, id=ids[0], authorized=False)
            assert [request("image", thread=first, id=i)["url"] for i in ids] == PHOTOS
            other = second_client(env, url, state["thread"])
            wait(lambda: len(request()["history"]) == 2)
            groups = {g["dir"]: g["ids"] for g in request()["groups"]}
            assert groups[str(home)] == [first] and groups[str(home / "另一个项目")] == [other]
            assert request()["thread"] == state["thread"]
            assert request("resume", revision=request()["revision"], thread=other)["ok"]
            wait(lambda: not request()["busy"])
            state = request()
            assert state["thread"] == other and state["model"] == "beta"
            assert state["project"] == str(home / "另一个项目")
            assert state["provider"] == PROVIDER and state["messages"][-1]["body"] == "ok"
            assert "error" in request("image", thread=first, id=ids[0])
            assert request("resume", revision=state["revision"], thread=first)["ok"]
            wait(lambda: not request()["busy"])
            state = request()
            assert state["messages"][0]["images"] == ids
            assert request("send", revision=state["revision"], text="", images=PHOTOS[:1],
                           provider=PROVIDER, model="alpha")["ok"]
            wait(lambda: not request()["busy"])
            assert server.images[-1:] == PHOTOS[:1]
            assert request()["messages"][-2]["images"] == ids[:1]
            # The same PNG may appear as an inline image and as a text link.
            # Local references use opaque IDs and stay within the allowed directories.
            folder = home / "generated_images" / first
            folder.mkdir(parents=True, exist_ok=True)
            picture = folder / "chart.png"
            picture.write_bytes(base64.b64decode(PHOTOS[1].split(",")[1]))
            outside = home / "other.png"
            outside.write_bytes(picture.read_bytes())
            (folder / "link.png").symlink_to(outside)
            (home / "report (2).png").write_bytes(picture.read_bytes())
            (home / "alias.png").symlink_to(outside)
            server.answer = (f"Before\n\n![chart](sandbox:{picture})\n\n[download](sandbox:{picture})\n\nAfter"
                             f"\n\n[project](report%20(2).png)\n\n[unavailable](alias.png)"
                             f"\n\n![missing](sandbox:{folder}/link.png)")
            assert request("send", revision=request()["revision"], text="chart", model="alpha", provider=PROVIDER)["ok"]
            wait(lambda: not request()["busy"])
            for replay in (False, True):
                if replay:
                    assert request("new", revision=request()["revision"], project=str(home))["ok"]
                    assert request("resume", revision=request()["revision"], thread=first)["ok"]
                    wait(lambda: not request()["busy"])
                rows = request()["messages"]
                generated, = [m for m in rows if m["kind"] == "generated"]
                assert generated["body"] == "chart" and len(generated["images"]) == 1
                assert rows[-7]["body"] == "Before" and rows[-7]["duration"]
                assert rows[-4]["body"] == "After" and rows[-1]["completed"]
                links = [m for m in rows if m["kind"] == "imageLink"]
                assert [m["body"] for m in links] == ["download","project","unavailable"]
                for link in links[:2]:
                    assert request("image", thread=first, id=link["images"][0])["url"] == PHOTOS[1]
                assert "error" in request("image", thread=first, id=links[-1]["images"][0])
                assert "图片不可用" in rows[-1]["body"] and "sandbox:" not in json.dumps(rows)
                assert request("image", thread=first, id=generated["images"][0])["url"] == PHOTOS[1]
            server.answer = "ok"
            # Exercise the built-in provider against the same local Responses fixture.
            assert request("new", revision=request()["revision"], project=str(home))["ok"]
            server.test_model = next(c["model"] for c in request()["choices"]
                                     if not c["id"] and c["fastTier"] == "priority"
                                     and {"high", "low"} <= {e["id"] for e in c["efforts"]})
            for effort, fast in (("high", True), ("low", False)):
                server.options = None
                assert request("send", revision=request()["revision"], text="test", provider="",
                               model=server.test_model, effort=effort, fast=fast)["ok"]
                wait(lambda: not request()["busy"])
                state = request()
                assert state["effort"] == effort and state["fast"] is fast
                assert server.options == (server.test_model, effort, "priority" if fast else None)
            def manage(kind, target, op, **extra):
                wait(lambda: not request()["busy"])
                response = request("manage", revision=request()["revision"], kind=kind, target=target, op=op, **extra)
                assert response.get("ok"), response
                wait(lambda: not request()["busy"])
                assert not request()["error"], request()["error"]

            directory = str(home / "另一个项目")
            assert "error" in request("manage", revision=request()["revision"], kind="project",
                                      target="/not-a-listed-project", op="finder")
            manage("project", directory, "rename", name="演示项目")
            manage("project", directory, "pin")
            assert request()["groups"][0]["name"] == "演示项目" and Path(directory).is_dir()
            manage("chat", other, "pin")
            assert request()["history"][0]["id"] == other
            manage("chat", other, "rename", name="流程检查")
            wait(lambda: request()["history"][0]["title"] == "流程检查")
            manage("project", directory, "archive")
            assert all(t["id"] != other for t in request()["history"])
            assert request()["archivedProjects"][0]["dir"] == directory
            manage("project", directory, "restore")
            assert request()["history"][0]["id"] == other
            manage("chat", other, "archive")
            wait(lambda: all(t["id"] != other for t in request()["history"]))
            assert request("archiveList", revision=request()["revision"])["ok"]
            wait(lambda: any(t["id"] == other for t in request()["archivedChats"]))
            manage("chat", other, "restore")
            wait(lambda: request()["history"][0]["id"] == other)
            manage("project", directory, "unpin")
            manage("chat", other, "unpin")
            assert not any(t["pinned"] for t in request()["history"])
            assert not any(g["pinned"] for g in request()["groups"])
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
            check(Path(root), server)
        finally:
            server.shutdown()
    print("Codex web, multi-image, provider, two-way history, effort and Fast tests passed")
