"""One private desktop companion. No subprocess execution or filesystem API."""
import hashlib
import json
from pathlib import Path
import queue
import secrets
import sys
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

ASSETS = {"/": ("index.html", "text/html; charset=utf-8"),
          "/app.js": ("app.js", "text/javascript; charset=utf-8"),
          "/style.css": ("style.css", "text/css"),
          "/icon.svg": ("planux-codex.svg", "image/svg+xml")}
ROOT = Path(__file__).resolve().parent


def send(packet):
    print(json.dumps(packet, ensure_ascii=False, separators=(",", ":")), flush=True)


class Server(ThreadingHTTPServer):
    allow_reuse_address = True
    tls = None

    def process_request(self, sock, address):
        if not self.slots.acquire(False):
            self.shutdown_request(sock)
            return
        super().process_request(sock, address)

    def process_request_thread(self, sock, address):
        try:
            sock.settimeout(8)
            if self.tls:
                sock = self.tls.wrap_socket(sock, server_side=True)
            super().process_request_thread(sock, address)
        except OSError:
            sock.close()
        finally:
            self.slots.release()

    def handle_error(self, *args):
        pass

    def desktop(self, body):
        result = queue.Queue(1)
        with self.lock:
            self.serial += 1
            serial = self.serial
            self.pending[serial] = result
            send({"id": serial, "body": body})
        try:
            return result.get(timeout=45 if body.get("images") else 12)
        finally:
            with self.lock:
                self.pending.pop(serial, None)


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, status, data=b"", mime="application/json"):
        self.send_response(status)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(data)))
        self.send_header("Cache-Control", "no-store")
        self.send_header("Referrer-Policy", "no-referrer")
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Content-Security-Policy", "default-src 'self'; img-src 'self' blob: data:; frame-ancestors 'none'; object-src 'none'; base-uri 'none'; form-action 'none'")
        self.end_headers()
        self.wfile.write(data)

    def do_GET(self):
        asset = ASSETS.get(self.path)
        if not asset:
            return self.respond(404)
        file = ROOT / asset[0]
        if self.path == "/icon.svg" and not file.exists():
            # An uninstalled developer build uses the adjacent Qt source icon.
            file = ROOT.parent / asset[0]
        self.respond(200, file.read_bytes(), asset[1])

    def do_POST(self):
        if self.path != "/session":
            return self.respond(404)
        if self.headers.get("Sec-Fetch-Site", "same-origin") != "same-origin":
            return self.respond(403)
        if not secrets.compare_digest(self.headers.get("Authorization", "").encode(),
                                      self.server.authorization):
            return self.respond(401)
        if self.headers.get_content_type() != "application/json" or "Transfer-Encoding" in self.headers:
            return self.respond(400)
        try:
            size = int(self.headers.get("Content-Length", "0"))
            # Allow base64 overhead only for inline attachments. The native
            # decoder enforces the actual image formats, dimensions and bytes.
            if not 0 < size <= 65536 + 16 * 1024 * 1024 * 4 // 3 + 512:
                return self.respond(413)
            body = json.loads(self.rfile.read(size))
            if not isinstance(body, dict):
                return self.respond(400)
            if body.get("action") not in ("state", "new", "resume", "send", "stop", "answer", "image",
                                          "manage", "archiveList", "usage", "servers", "compact"):
                return self.respond(400)
            if "images" in body:
                images = body["images"]
                if (body["action"] != "send" or not isinstance(images, list) or len(images) > 8
                        or not all(isinstance(v, str) and v.startswith("data:image/") for v in images)):
                    return self.respond(400)
                size -= sum(map(len, images))
            if size > 65536:
                return self.respond(413)
            if not all(type(v) in (str, bool) for k, v in body.items() if k != "images"):
                return self.respond(400)
        except (ValueError, RecursionError):
            return self.respond(400)
        try:
            result = self.server.desktop(body)
        except queue.Empty:
            return self.respond(504)
        if body["action"] == "state":
            raw = json.dumps(result, ensure_ascii=False).encode()
            version = hashlib.sha256(raw).hexdigest()
            if version == body.get("version"):
                return self.respond(204)
            result["version"] = version
        self.respond(200, json.dumps(result, ensure_ascii=False).encode())


def run(config):
    tls = None
    if config["network"]:
        import ssl
        tls = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        tls.minimum_version = ssl.TLSVersion.TLSv1_2
        tls.load_cert_chain(config["cert"], config["pem"], password=lambda: b"")
    addr = "0.0.0.0" if tls else "127.0.0.1"
    with Server((addr, config["port"]), Handler) as server:
        server.lock = threading.Lock()
        server.slots = threading.BoundedSemaphore(12)
        server.pending = {}
        server.serial = 0
        server.tls = tls
        key = secrets.token_urlsafe(24)
        server.authorization = ("Bearer " + key).encode()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        send({"key": key})
        for line in sys.stdin:
            reply = json.loads(line)
            with server.lock:
                target = server.pending.get(reply["id"])
                if target is not None:
                    target.put_nowait(reply["result"])


if __name__ == "__main__":
    try:
        run(json.loads(sys.stdin.readline()))
    except (OSError, ValueError, ImportError):
        send({"error": "无法启动，请检查端口、TLS 证书和私钥。"})
        sys.exit(1)
