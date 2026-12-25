"""Exercise the real greeter with a private display and a fake auth socket."""
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import time


def check(build, runtime, page):
    env = dict(os.environ, XDG_RUNTIME_DIR=runtime, QT_QPA_PLATFORM="offscreen",
               QT_QUICK_BACKEND="software", LANG="C.UTF-8", TEST_LOGIN_PAGE=page)
    for name in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY"):
        env.pop(name, None)
    server = subprocess.Popen([build / "greeter-display-test"], env=env)
    try:
        path = Path(runtime) / "wayland-0"
        for _ in range(100):
            if path.is_socket() or server.poll() is not None:
                break
            time.sleep(.05)
        broker, auth = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        with broker, auth, socket.socket(socket.AF_UNIX) as display:
            display.connect(str(path))
            env.update(QT_QPA_PLATFORM="wayland", WAYLAND_SOCKET="4")

            def connect_ui():
                os.dup2(auth.fileno(), 3)
                os.dup2(display.fileno(), 4)

            ui = subprocess.Popen([build / "planux-greeter-ui", page, "planux"],
                                  env=env, preexec_fn=connect_ui, close_fds=False)
            try:
                if page == "--install":
                    # The test compositor exits as soon as a real frame is visible.
                    assert server.wait(timeout=8) == 0
                else:
                    broker.settimeout(8)
                    expected = b"a\0b" if page == "--setup" else b"a"
                    assert broker.recv(512) == expected, "Unexpected login input"
                    broker.sendall(b"\1")
                    assert ui.wait(timeout=3) == 0
                print("PASS", page)
            finally:
                ui.terminate()
                ui.wait(timeout=3)
    finally:
        server.terminate()
        assert server.wait(timeout=3) == 0


for mode in ("--login", "--setup", "--install"):
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), directory, mode)
