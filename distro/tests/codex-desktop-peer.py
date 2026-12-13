#!/usr/bin/env python3
"""Offline app-server peer for the native GUI test. Never launches a command."""
import json
import os
from pathlib import Path
import sys

root = Path(os.environ["HOME"])
if sys.argv[1:] == ["login", "status"]:
    staged = Path(os.environ["CODEX_HOME"])
    assert staged.parent == root / ".codex" and staged.name.startswith(".import-")
    assert json.loads((staged / "auth.json").read_text()) == {"OPENAI_API_KEY": "offline-paste-fixture"}
    assert (staged / "auth.json").stat().st_mode & 0o777 == 0o600
    (root / "checked-login").touch()
    sys.exit(0)
assert sys.argv[-3:] == ["app-server", "--listen", "stdio://"]
desktop = "mcp_servers.plaos.enabled=true" in sys.argv
assert ("mcp_servers.plaos.enabled=false" in sys.argv) != desktop
assert ('mcp_servers.plaos.args=["--auto-approve"]' in sys.argv) == desktop
assert ('mcp_servers.plaos.default_tools_approval_mode="approve"' in sys.argv) == desktop
if not os.environ.get("WAYLAND_DISPLAY"):
    assert not desktop
turn = 0
archived = False
thread = {"id": "local", "name": "检查项目", "cwd": str(root), "updatedAt": 1765000000,
          "turns": [{"id": "past", "status": "completed", "startedAt": 1764999885,
                     "completedAt": 1765000000, "durationMs": 115000, "items": [
              {"type": "userMessage", "id": "first", "content": [{"type": "text", "text": "运行项目测试"}]},
              {"type": "agentMessage", "id": "intro", "text": "我会先检查应用入口，再运行测试。"},
              {"type": "commandExecution", "id": "check", "command": "python3 -m unittest discover",
               "status": "completed", "exitCode": 0, "aggregatedOutput": "Running tests…\n3 tests passed."},
              {"type": "commandExecution", "id": "version", "command": "python3 --version",
               "status": "completed", "exitCode": 0, "aggregatedOutput": "Python 3"},
              {"type": "imageGeneration", "id": "illustration", "status": "completed",
               "result": "iVBORw0KGgoAAAANSUhEUgAAACAAAAAgCAIAAAD8GO2jAAAAKUlEQVR4nO3NQQkAAAgEsItoI6NrCh/CYP9luk5FIBAIBAKBQCAQfAkW2Ng4aj4pvAkAAAAASUVORK5CYII="},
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
    assert "offline-paste-fixture" not in line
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
        reply(data=[{"model": "local-model", "isDefault": True,
                     "supportedReasoningEfforts": [{"reasoningEffort": e} for e in ("low", "medium", "high")],
                     "defaultReasoningEffort": "medium", "serviceTiers": [{"id": "priority"}]},
                    {"model": "standard-only"}])
    elif method == "account/read":
        reply(account={"type": "chatgpt", "email": "Planux"}, requiresOpenaiAuth=True)
    elif method == "account/rateLimits/read":
        assert params["excludeResetCreditDetails"]
        reply(rateLimitsByLimitId={"codex": {
            "primary": {"windowDurationMins": 300, "usedPercent": 18, "resetsAt": 1901000000},
            "secondary": {"windowDurationMins": 10080, "usedPercent": 74, "resetsAt": 1901200000}}})
        (root / "quota").touch()
    elif method == "account/login/start":
        assert params["type"] == "chatgptDeviceCode"
        reply(loginId="test-login", userCode="TEST-CODE", verificationUrl="https://example.invalid/device")
        (root / "login-pending").touch()
    elif method == "account/login/cancel":
        assert params["loginId"] == "test-login"
        reply(status="canceled")
        (root / "login-canceled").touch()
    elif method == "config/read":
        reply(config={"cli_auth_credentials_store": "file"})
    elif method == "thread/list":
        assert params["currentAccountOnly"] and params["modelProviders"] == []
        if params["archived"]:
            reply(data=[thread] if archived else [])
            continue
        visible = [] if archived else [thread]
        if params.get("cursor"):
            assert params["cursor"] == "older"
            project = root / "archive" / "demo"
            project.mkdir(parents=True, exist_ok=True)
            # A cursor boundary may repeat a row. Keep the older project distinct.
            reply(data=visible + [dict(thread, id="old", name="Archive tests", cwd=str(project))])
            (root / "paged").touch()
        else:
            project = root / "src" / "demo"
            project.mkdir(parents=True, exist_ok=True)
            reply(data=visible + [dict(thread, id="src", name="Source tests", cwd=str(project))], nextCursor="older")
        (root / "connected").touch()
        if not desktop and os.environ.get("WAYLAND_DISPLAY"):
            (root / "control-off").touch()
    elif method == "skills/list":
        cwd, = params["cwds"]
        skills = [{"name":"planux-docs", "scope":"repo", "path":str(root / "docs/SKILL.md"),
                   "enabled":True, "description":"为当前项目整理开发文档和使用说明", "interface":{"displayName":"项目文档"}},
                  {"name":"writing", "scope":"user", "path":str(root / "writer/SKILL.md"),
                   "enabled":True, "description":"润色文字，统一文档格式"},
                  {"name":"disabled", "scope":"repo", "path":str(root / "disabled/SKILL.md"), "enabled":False},
                  {"name":"plaos-computer-use", "scope":"admin", "description":"在独立的 Plaos 工作区中操作桌面",
                   "path":"/etc/codex/skills/plaos-computer-use/SKILL.md", "enabled":True}]
        reply(data=[{"cwd":cwd,"skills":skills}])
        (root / "skill-checked").touch()
    elif method == "mcpServerStatus/list":
        if not desktop:
            reply(data=[])
            continue
        reply(data=[{"name": "plaos", "tools": {"open": {}, "status": {}}}])
        (root / "control-on").touch()
    elif method == "thread/name/set":
        assert params == {"threadId": "local", "name": "Lab"}
        thread["name"] = params["name"]
        reply()
        (root / "renamed").touch()
    elif method in ("thread/archive", "thread/unarchive"):
        assert params == {"threadId": "local"}
        archived = method == "thread/archive"
        reply()
        (root / ("archived" if archived else "restored")).touch()
    elif method == "thread/resume":
        if params["threadId"] == "old":
            reply(thread=dict(thread, id="old", name="Archive tests", cwd=str(root / "archive" / "demo")),
                  model="local-model")
            (root / "opened-archive").touch()
            continue
        assert params["threadId"] == "local"
        reply(thread=thread, model="local-model", reasoningEffort="low", serviceTier="priority")
        (root / "resumed").touch()
    elif method == "thread/start":
        assert params["cwd"] == str(root)
        reply(thread=thread)
    elif method == "turn/start":
        turn += 1
        if params["input"][0].get("text") == "full-access-test":
            assert params["approvalPolicy"] == "never"
            assert params["sandboxPolicy"] == {"type": "dangerFullAccess"}
            assert params["approvalsReviewer"] == "user"
            reply(turn={"id": str(turn)})
            complete("completed")
            (root / "full-access").touch()
            continue
        assert params["approvalPolicy"] == "on-request"
        assert params["approvalsReviewer"] == ("auto_review" if desktop else "user")
        assert params["sandboxPolicy"] == {"type":"workspaceWrite", "networkAccess":False}
        if desktop:
            assert params["effort"] == "high" and params["serviceTier"] == "priority"
            assert params["input"][0]["text"] == "$plaos-computer-use test"
            assert params["input"][1:] == [{"type": "skill", "name": "plaos-computer-use",
                                           "path": "/etc/codex/skills/plaos-computer-use/SKILL.md"}]
            reply(turn={"id": str(turn)})
            complete("completed")
            (root / "skill-sent").touch()
            continue
        if params["input"][0].get("text") == "permission-test":
            reply(turn={"id": str(turn)})
            emit({"method": "item/permissions/requestApproval", "id": "permissions",
                  "params": {"threadId": "local", "turnId": str(turn), "permissions": {
                      "network": {"enabled": True}, "fileSystem": {"entries": [
                          {"access": "read", "path": {"type": "path", "path": "/example/file"}}]}}}})
            continue
        if turn == 1:
            assert params["input"][0]["text"] == "test"
            assert params["effort"] == "medium" and params["serviceTier"] == "default"
        else:
            assert params["input"][0]["text"] == "test\nline2"
            assert params["effort"] == "low" and params["serviceTier"] == "priority"
        if turn == 1:
            first, second = params["input"][1:]
            assert first["type"] == second["type"] == "image"
            assert first["url"].startswith("data:image/png;base64,")
            assert second["url"].startswith("data:image/jpeg;base64,")
        assert params["threadId"] == "local" and params["model"] == "local-model"
        reply(turn={"id": str(turn)})
        event("turn/started", turn={"id": str(turn)})
        event("item/started", turnId=str(turn), item={"type": "userMessage",
              "id": f"u{turn}", "content": params["input"]})
        event("item/agentMessage/delta", turnId=str(turn), itemId=f"a{turn}", delta="正在检查")
        event("item/agentMessage/delta", turnId=str(turn), itemId=f"a{turn}", delta="本地项目…")
        event("item/started", turnId=str(turn), item={"type": "commandExecution", "id": f"cmd{turn}",
              "command": "git status", "status": "inProgress", "cwd": str(root)})
        if turn == 1:
            emit({"method": "item/commandExecution/requestApproval", "id": "approval",
                  "params": {"threadId": "local", "turnId": "1", "command": "git status"}})
        else:
            event("item/commandExecution/outputDelta", turnId="2", itemId="cmd2", delta="Working…")
        (root / f"turn{turn}").touch()
    elif method is None and packet["id"] == "permissions":
        assert packet["result"] == {"scope": "turn", "permissions": {
            "network": {"enabled": True}, "fileSystem": {"read": ["/example/file"], "write": []}}}
        complete("completed")
        (root / "permission-sent").touch()
    elif method is None and packet["id"] == "approval":
        assert packet["result"] == {"decision": "decline"}
        event("item/completed", turnId="1", item={"type": "commandExecution", "id": "cmd1",
              "command": "git status", "status": "declined"})
        event("item/completed", turnId="1", item={"type": "fileChange", "id": "edit1", "status": "completed",
              "changes": [{"path":"Main.qml", "kind":{"type":"update"}, "diff":"@@ -1 +1 @@\n-old\n+new"}]})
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
