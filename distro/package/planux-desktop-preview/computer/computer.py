#!/usr/bin/python3
"""Local stdio MCP server. Only the launcher selects the initial grant policy."""
import json
import os
import socket
import subprocess
import sys

VIEW = os.path.join(os.path.dirname(os.path.realpath(__file__)), "plaos-computer-view")
AUTO_APPROVE = sys.argv[1:] == ["--auto-approve"]
NUMBER = {"type": "integer", "minimum": 1}
POINT = {"x": {"type": "integer", "minimum": 0, "maximum": 1023},
         "y": {"type": "integer", "minimum": 0, "maximum": 639}}
ACTIONS = {
    "open": ("Open a temporary Wayland workspace. Check status until running and ready. "
             "If pending, wait for local approval. Never operate the preview controls.",
             {"app": {"type": "string", "enum": ["firefox", "notes"]}}),
    "status": ("Read workspace state. If manual or paused, wait for the user.", {}),
    "screenshot": ("Read the approved 1024x640 guest canvas. Use before input and to verify results.", {}),
    "click": ("Click within the guest. Coordinates are screenshot pixels.",
              {**POINT, "button": {"type": "string", "enum": ["left", "right"]}}),
    "move": ("Move only the workspace pointer.", POINT),
    "drag": ("Drag within one guest surface using the primary button.",
             {**POINT, "to_x": POINT["x"], "to_y": POINT["y"]}),
    "scroll": ("Scroll at this point. Positive steps scroll up, negative down.",
               {**POINT, "steps": {"type": "integer", "minimum": -10, "maximum": 10}}),
    "type": ("Paste text through the guest-only clipboard into the focused control.",
             {"text": {"type": "string", "minLength": 1, "maxLength": 4096}}),
    "key": ("Send one key or shortcut, e.g. Return, Tab, Ctrl+L, Ctrl+A.",
            {"key": {"type": "string", "minLength": 1, "maxLength": 48}}),
    "close": ("End an AI-controlled workspace. Discards the temporary profile and notes.", {}),
}


def schema(name):
    description, props = ACTIONS[name]
    if name != "open":
        props = {"workspace": NUMBER, **props}
    return {"name": name, "description": description,
            "inputSchema": {"type": "object", "properties": props,
                            "required": list(props), "additionalProperties": False}}


def validate(name, args):
    if name not in ACTIONS or not isinstance(args, dict):
        raise ValueError("Invalid tool call")
    props = schema(name)["inputSchema"]["properties"]
    if props.keys() != args.keys():
        raise ValueError("Unexpected or missing argument")
    for key, val in args.items():
        spec = props[key]
        if spec["type"] == "integer":
            if type(val) is not int or not spec["minimum"] <= val <= spec.get("maximum", 2**31):
                raise ValueError("Invalid " + key)
        elif (not isinstance(val, str) or val not in spec.get("enum", [val])
              or not spec.get("minLength", 0) <= len(val) <= spec.get("maxLength", 4096)):
            raise ValueError("Invalid " + key)


class Session:
    def __init__(self, app, index):
        self.epoch = -1
        self.sock, child = socket.socketpair()
        with child:
            command = [VIEW, app, str(child.fileno()), str(index)]
            if AUTO_APPROVE:
                command.append("--auto-approve")
            self.proc = subprocess.Popen(command, pass_fds=(child.fileno(),),
                                         stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL)
        self.sock.settimeout(8)
        self.reader = self.sock.makefile("rb")

    def call(self, op, args):
        request = dict(args, op=op, generation=self.epoch)
        self.sock.sendall(json.dumps(request).encode() + b"\n")
        line = self.reader.readline(5 * 1024 * 1024)
        if not line.endswith(b"\n"):
            raise OSError("Preview closed or request failed")
        result = json.loads(line)
        if op == "screenshot" and "image" in result:
            self.epoch = result["generation"]
        return result

    def close(self):
        self.reader.close()
        self.sock.close()
        try:
            self.proc.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()


sessions = {}
serial = 0


def execute(name, args):
    global serial
    validate(name, args)
    for index, session in list(sessions.items()):
        if session.proc.poll() is not None:
            sessions.pop(index).close()
    if name == "open":
        if len(sessions) >= 3:
            raise ValueError("At most three workspaces per server")
        serial += 1
        index = serial
        sessions[index] = Session(args["app"], index)
    else:
        index = args["workspace"]
    if index not in sessions:
        raise ValueError("Unknown, denied or closed workspace")
    session = sessions[index]
    try:
        result = session.call("status" if name == "open" else name, args)
    except (OSError, ValueError):
        sessions.pop(index).close()
        raise
    if name == "close" and not result.get("error"):
        sessions.pop(index).close()
    return dict(result, workspace=index)


def dispatch(method, params):
    if method == "initialize":
        return {"protocolVersion": "2025-06-18", "capabilities": {"tools": {}},
                "serverInfo": {"name": "plaos-computer", "version": "1.0.0"},
                "instructions": "Only operate authorized temporary workspaces. Never control "
                "the host or preview. Ask before sending data, purchases or destructive actions."}
    if method == "ping":
        return {}
    if method == "tools/list":
        return {"tools": [schema(name) for name in ACTIONS]}
    if method != "tools/call":
        raise KeyError(method)
    try:
        result = execute(params.get("name"), params.get("arguments", {}))
    except (ValueError, OSError, TypeError) as exc:
        result = {"error": str(exc)}
    image = result.pop("image", None)
    content = [{"type": "text", "text": json.dumps(result, ensure_ascii=False)}]
    if image:
        content.append({"type": "image", "mimeType": "image/png", "data": image})
    return {"content": content, "isError": "error" in result}


def main():
    try:
        for line in sys.stdin.buffer:
            response = {"jsonrpc": "2.0", "id": None}
            try:
                request = json.loads(line)
                if not isinstance(request, dict) or not isinstance(request.get("method"), str):
                    raise ValueError("Invalid request")
                if "id" not in request:
                    continue
                response["id"] = request["id"]
                params = request.get("params", {})
                if not isinstance(params, dict):
                    raise ValueError("Invalid parameters")
                response["result"] = dispatch(request["method"], params)
            except KeyError:
                response["error"] = {"code": -32601, "message": "Method not found"}
            except (ValueError, TypeError) as exc:
                response["error"] = {"code": -32600, "message": str(exc)}
            print(json.dumps(response, ensure_ascii=False), flush=True)
    finally:
        for session in sessions.values():
            session.close()


if __name__ == "__main__":
    main()
