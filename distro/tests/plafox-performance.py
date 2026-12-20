"""Compare Plafox defaults on Linux using disposable browser profiles."""

import argparse
import os
import signal
import subprocess
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, HTTPServer
from pathlib import Path
from statistics import median


class Page(BaseHTTPRequestHandler):
    def do_GET(self):
        self.send_response(200)
        self.send_header("Content-Type", "text/html")
        self.end_headers()
        if self.path == "/ready":
            self.server.ready.set()
        elif self.path.startswith("/tab/"):
            self.wfile.write(b"""<!doctype html><title>Plafox test</title>
              <h1>Local page</h1><script>
              requestAnimationFrame(() => requestAnimationFrame(() => fetch('/ready')));
              </script>""")

    def log_message(self, *args):
        pass


def memory(pid):
    children = {}
    for stat in Path("/proc").glob("[0-9]*/stat"):
        try:
            parent = int(stat.read_bytes().rsplit(b") ", 1)[1].split()[1])
            children.setdefault(parent, []).append(int(stat.parent.name))
        except (FileNotFoundError, ProcessLookupError):
            continue
    pids = [pid]
    total = 0
    for child in pids:
        pids.extend(children.get(child, []))
        try:
            lines = Path(f"/proc/{child}/smaps_rollup").read_text().splitlines()
            total += int(next(line for line in lines if line.startswith("Pss:")).split()[1])
        except (FileNotFoundError, ProcessLookupError):
            continue
    return total / 1024, len(pids)


def run(args, server, prefs):
    with tempfile.TemporaryDirectory(prefix="plafox-perf-") as tmp:
        profile = Path(tmp) / "profile"
        profile.mkdir()
        (profile / "user.js").write_text(
            prefs.read_text().replace("pref(", "user_pref(")
            + 'user_pref("network.proxy.type", 0);\n'
        )
        env = dict(os.environ, HOME=tmp, XDG_CONFIG_HOME=tmp, XDG_CACHE_HOME=tmp,
                   XDG_DATA_HOME=tmp, MOZ_CRASHREPORTER_DISABLE="1")
        env.pop("PLANUX_CODEX_BROWSER", None)
        pages = [f"http://127.0.0.1:{server.server_port}/tab/{i}" for i in range(args.tabs)]
        server.ready.clear()
        start = time.monotonic()
        proc = subprocess.Popen(
            [args.binary, "-headless", "-no-remote", "-profile", str(profile), *pages],
            start_new_session=True, env=env, stdout=subprocess.DEVNULL,
        )
        try:
            if not server.ready.wait(25):
                raise RuntimeError(f"Local page did not signal readiness, exit={proc.poll()}")
            ready = time.monotonic() - start
            time.sleep(10)
            if proc.poll() is not None:
                raise RuntimeError("Browser exited during measurement")
            return ready * 1000, *memory(proc.pid)
        finally:
            if proc.poll() is None:
                os.killpg(proc.pid, signal.SIGTERM)
                try:
                    proc.wait(5)
                except subprocess.TimeoutExpired:
                    os.killpg(proc.pid, signal.SIGKILL)
                    proc.wait()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary")
    parser.add_argument("--before", type=Path, help="Optional baseline defaults file for A/B runs")
    parser.add_argument("--after", type=Path, default=Path(__file__).resolve().parents[1]
                        / "package/planux-plafox/planux-prefs.js")
    parser.add_argument("--tabs", type=int, default=1)
    parser.add_argument("--rounds", type=int, default=3)
    args = parser.parse_args()
    if args.rounds < 1 or not 1 <= args.tabs <= 50:
        parser.error("Expected at least one round and between 1 and 50 tabs")
    results = {"before": [], "after": []} if args.before else {"after": []}
    with HTTPServer(("127.0.0.1", 0), Page) as server:
        server.ready = threading.Event()
        threading.Thread(target=server.serve_forever, daemon=True).start()
        for index in range(args.rounds):
            for label in (results if index % 2 == 0 else reversed(results)):
                sample = run(args, server, getattr(args, label))
                results[label].append(sample)
                print("%s ready_ms=%.0f pss_MiB=%.1f processes=%d" % (label, *sample), flush=True)
        server.shutdown()
    for label, rows in results.items():
        print("median %s ready_ms=%.0f pss_MiB=%.1f processes=%.1f"
              % (label, *map(median, zip(*rows))))
