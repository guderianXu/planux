"""Single-user RDP endpoint with optional source-restricted IPv4 access. Never handles console access or PAM."""
import ipaddress
import os
import selectors
from pathlib import Path
import pwd
import re
import socket
import struct
import subprocess
import time
import threading

uid = os.getuid()
runtime = Path(os.environ['XDG_RUNTIME_DIR'])
build = Path(os.environ['PLAOS_BUILD'])
tools = Path(__file__).resolve().parents[3] / 'deps/rdp'
profile = pwd.getpwuid(uid).pw_name.encode('ascii')
if not uid or runtime.stat().st_uid != uid or runtime.stat().st_mode & 0o077:
    raise PermissionError('private user runtime required')


def desktop(width, height):
    """Start one offscreen compositor in a private D-Bus session."""
    env = dict(os.environ, QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software',
               PLAOS_RIME_DATA_DIR=str(tools.parent / 'rime-data'),
               PLAOS_DESKTOP_RENDER_MODE='software-raster', PLANUX_REMOTE_DESKTOP='1',
               PLANUX_WINDOW_DECORATIONS='1', PLANUX_DESKTOP_MENU='1',
               XDG_SESSION_TYPE='wayland', XDG_CURRENT_DESKTOP='Plaos', GSETTINGS_BACKEND='memory')
    return subprocess.Popen(['/usr/bin/dbus-run-session', '--',
        build / 'compositor/plaos-desktop-compositor', '--width', width, '--height', height,
        '--shell', Path(__file__).with_name('planux-remote-shell').resolve(),
        '--ime-rime', '--ime-helper', build / 'input-method/plaos-desktop-ime-engine',
        '--ime-state-json', runtime / 'ime-state.json', '--control-socket', runtime / 'control.sock',
        '--state-json', runtime / 'state.json'], env=env, cwd=Path.home())


def attach(parent, proc):
    """Pass the local display socket only after the peer has verified NLA."""
    for _ in range(120):
        if proc.poll() is not None:
            raise RuntimeError('compositor stopped')
        with socket.socket(socket.AF_UNIX) as display:
            try:
                display.connect(str(runtime / 'planux-rdp.sock'))
            except (ConnectionRefusedError, FileNotFoundError):
                time.sleep(.1)
                continue
            _, owner, _ = struct.unpack('3i', display.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            if owner != uid:
                raise PermissionError('wrong display owner')
            socket.send_fds(parent, [b'1'], [display.fileno()])
            return
    raise TimeoutError('display unavailable')


def connections():
    """Keep the SSH tunnel local and filter direct peers before starting FreeRDP."""
    bind = os.environ.get('PLAOS_RDP_ADDRESS')
    allowed = {str(ipaddress.IPv4Address(ip)) for ip in
               os.environ.get('PLAOS_RDP_ALLOW', '').split()}
    endpoints = {'127.0.0.1': {'127.0.0.1'}}
    if bind:
        address = ipaddress.IPv4Address(bind)
        if not allowed or address.is_unspecified or address.is_loopback or address.is_multicast:
            raise ValueError('direct access needs a specific address and allowed clients')
        endpoints[str(address)] = allowed
    with selectors.DefaultSelector() as selector:
        try:
            for host, sources in endpoints.items():
                listener = socket.create_server((host, 3389), backlog=16)
                listener.setblocking(False)
                selector.register(listener, selectors.EVENT_READ, sources)
            while True:
                for key, _ in selector.select():
                    try:
                        client, remote = key.fileobj.accept()
                    except (BlockingIOError, ConnectionAbortedError):
                        continue
                    if remote[0] not in key.data:
                        client.close()
                        continue
                    client.setblocking(True)
                    yield client
        finally:
            for key in list(selector.get_map().values()):
                key.fileobj.close()


def serve():
    """Bound simultaneous handshakes while allowing only one desktop owner."""
    proc = None
    slots = threading.BoundedSemaphore(4)
    owner = threading.Lock()

    def handle(client):
        nonlocal proc
        started = time.monotonic()
        try:
            parent, child = socket.socketpair()
            with client, parent, child:
                peer = subprocess.Popen([tools / 'planux-rdp-peer', str(client.fileno()),
                    str(child.fileno())], pass_fds=(client.fileno(), child.fileno()),
                    env=dict(os.environ, WLOG_LEVEL='WARN'), stdin=subprocess.DEVNULL)
                client.close()
                child.close()
                acquired = False
                try:
                    print(f'RDP handshake started pid={peer.pid}', flush=True)
                    parent.settimeout(122)
                    with parent.makefile('rb') as stream:
                        request = stream.readline(80)
                    if not re.fullmatch(re.escape(profile) + rb' [0-9]{3,4} [0-9]{3,4}\n', request):
                        return
                    _, w, h = request.decode().split()
                    if not (640 <= int(w) <= 4096 and 480 <= int(h) <= 2160):
                        return
                    acquired = owner.acquire(timeout=2)
                    if not acquired:
                        print('RDP desktop busy', flush=True)
                        return
                    if proc is None or proc.poll() is not None:
                        proc = desktop(w, h)
                    attach(parent, proc)
                    print(f'Attached independent desktop {w}x{h}', flush=True)
                    peer.wait()
                finally:
                    if peer.poll() is None:
                        peer.kill()
                    peer.wait()
                    if acquired:
                        owner.release()
                    print(f'RDP peer ended pid={peer.pid} elapsed={time.monotonic()-started:.2f}s', flush=True)
        except (OSError, RuntimeError) as error:
            print(error, flush=True)
        finally:
            client.close()
            slots.release()

    for client in connections():
        if not slots.acquire(blocking=False):
            client.close()
            continue
        threading.Thread(target=handle, args=(client,), daemon=True).start()


if __name__ == '__main__':
    serve()
