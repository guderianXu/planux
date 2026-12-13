#!/usr/bin/env python3
"""Offline app-server peer for the native GUI test. Never launches a command."""
import json
import os
from pathlib import Path
import sys

root = Path(os.environ["HOME"])
assert sys.argv[-3:] == ["app-server", "--listen", "stdio://"]
desktop = "mcp_servers.plaos.enabled=true" in sys.argv
assert ("mcp_servers.plaos.enabled=false" in sys.argv) != desktop
assert ('mcp_servers.plaos.args=["--auto-approve"]' in sys.argv) == desktop
assert ('mcp_servers.plaos.default_tools_approval_mode="approve"' in sys.argv) == desktop
if not os.environ.get("WAYLAND_DISPLAY"):
    assert not desktop
turn = 0
thread = {"id": "local", "name": "检查项目", "cwd": str(root), "updatedAt": 1765000000,
          "turns": [{"id": "past", "status": "completed", "items": [
              {"type": "userMessage", "id": "first", "content": [{"type": "text", "text": "运行项目测试"}]},
              {"type": "agentMessage", "id": "second", "text": "测试已通过。"}]}]}


def emit(packet):
    data = (json.dumps(packet, ensure_ascii=False) + "\n").encode()
    sys.stdout.buffer.write(data[:17])
    sys.stdout.buffer.flush()
    sys.stdout.buffer.write(data[17:])
    sys.stdout.buffer.flush()


def event(method, **params):
    emit({"method": method, "params": dict(params, threadId="local")})


def complete(status):
    event("turn/completed", turn={"id": str(turn), "status": status})


for line in sys.stdin:
    packet = json.loads(line)
    method = packet.get("method")
    params = packet.get("params", {})

    def reply(**result):
        emit({"id": packet["id"], "result": result})

    if method == "initialize":
        assert params["clientInfo"]["name"] == "planux_codex"
        reply(userAgent="offline-test")
    elif method == "initialized":
        continue
    elif method == "model/list":
        reply(data=[{"model": "local-model", "isDefault": True}])
    elif method == "account/read":
        reply(account={"type": "apiKey"}, requiresOpenaiAuth=True)
    elif method == "thread/list":
        reply(data=[thread])
        (root / "connected").touch()
        if not desktop and os.environ.get("WAYLAND_DISPLAY"):
            (root / "control-off").touch()
    elif method == "skills/list":
        assert desktop and params["cwds"] == [str(root)]
        reply(data=[{"cwd": str(root), "skills": [{"name": "plaos-computer-use", "scope": "admin",
               "path": "/etc/codex/skills/plaos-computer-use/SKILL.md", "enabled": True}]}])
        (root / "skill-checked").touch()
    elif method == "mcpServerStatus/list":
        assert desktop
        reply(data=[{"name": "plaos", "tools": {"open": {}, "status": {}}}])
        (root / "control-on").touch()
    elif method == "thread/resume":
        assert params["threadId"] == "local"
        reply(thread=thread, model="local-model")
        (root / "resumed").touch()
    elif method == "thread/start":
        assert params["cwd"] == str(root)
        reply(thread=thread)
    elif method == "turn/start":
        turn += 1
        if desktop:
            assert params["input"][0]["text"] == "$plaos-computer-use test"
            assert params["input"][1:] == [{"type": "skill", "name": "plaos-computer-use",
                                           "path": "/etc/codex/skills/plaos-computer-use/SKILL.md"}]
            reply(turn={"id": str(turn)})
            complete("completed")
            (root / "skill-sent").touch()
            continue
        assert params["input"][0]["text"] == "test"
        assert params["threadId"] == "local" and params["model"] == "local-model"
        reply(turn={"id": str(turn)})
        event("turn/started", turn={"id": str(turn)})
        event("item/started", turnId=str(turn), item={"type": "userMessage",
              "id": f"u{turn}", "content": params["input"]})
        event("item/agentMessage/delta", turnId=str(turn), itemId=f"a{turn}", delta="正在检查")
        event("item/agentMessage/delta", turnId=str(turn), itemId=f"a{turn}", delta="本地项目…")
        if turn == 1:
            emit({"method": "item/commandExecution/requestApproval", "id": "approval",
                  "params": {"threadId": "local", "turnId": "1", "command": "git status"}})
        (root / f"turn{turn}").touch()
    elif method is None and packet["id"] == "approval":
        assert packet["result"] == {"decision": "decline"}
        emit({"method": "item/tool/requestUserInput", "id": "question",
              "params": {"threadId": "local", "turnId": "1", "questions": [
                  {"id": "note", "header": "下一步", "question": "希望接下来做什么？",
                   "isSecret": False, "options": []}]}})
        (root / "declined").touch()
    elif method is None and packet["id"] == "question":
        assert packet["result"]["answers"]["note"]["answers"] == ["status"]
        event("item/completed", turnId="1", item={"type": "mcpToolCall", "id": "mcp",
              "server": "plaos", "tool": "status", "status": "completed"})
        event("item/completed", turnId="1", item={"type": "agentMessage",
              "id": "a1", "text": "已取消执行命令。"})
        complete("completed")
        (root / "answered").touch()
    elif method == "turn/interrupt":
        assert params == {"turnId": "2", "threadId": "local"}
        reply()
        complete("interrupted")
        (root / "interrupted").touch()
    else:
        raise AssertionError(packet)
