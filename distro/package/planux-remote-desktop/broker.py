#!/usr/bin/python3 -I
"""Planux session broker. The privileged process never parses RDP packets."""
import ctypes as C
from contextlib import ExitStack
import fcntl
import os
from pathlib import Path
import pwd
import re
import select
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time

CONF = Path("/etc/planux-rdp")
RUN = Path("/run/planux-rdp")
LOCAL = Path("/run/planux-session")
GREETER = Path("/run/planux-greeter-compositor")
LIB = "/usr/libexec/"
SESSION_PORT = 3389
CONTROL_PORT = 3390
virtual = {}
reservations = set()
mutex = threading.Lock()
slots = threading.BoundedSemaphore(12)


class Request(C.Structure):
    _fields_ = [('uid', C.c_uint), ('mode', C.c_int), ('authorized', C.c_bool), ('grant', C.c_uint64)]


class Session(C.Structure):
    _fields_ = [('id', C.c_uint64), ('uid', C.c_uint), ('state', C.c_int)]


class Decision(C.Structure):
    _fields_ = [('action', C.c_int), ('id', C.c_uint64)]


policy = C.CDLL(LIB + 'planux-remote-policy.so').plan_remote_session
policy.argtypes = [Request, C.POINTER(Session), C.c_size_t]
policy.restype = Decision


def identity(account):
    return dict(user=account.pw_uid, group=account.pw_gid, extra_groups=[], umask=0o077,
                cwd=account.pw_dir, start_new_session=True, stdin=subprocess.DEVNULL)


def environment(account, run):
    return dict(PATH='/usr/bin:/bin', HOME=account.pw_dir, USER=account.pw_name,
                LOGNAME=account.pw_name, LANG='C.UTF-8', XDG_RUNTIME_DIR=str(run))


def local_session(uid):
    # The greeter leaves the previous user's runtime directory and socket
    # names behind. Only a live native compositor is a physical session.
    for path in Path('/proc').glob('[0-9]*'):
        try:
            if path.stat().st_uid != uid:
                continue
            exe = os.readlink(path / 'exe').removesuffix(' (deleted)')
            if exe != '/usr/bin/plaos-desktop-compositor':
                continue
            env = (path / 'environ').read_bytes().split(b'\0')
            if b'QT_QPA_PLATFORM=plaos-drm' in env and b'XDG_RUNTIME_DIR=/run/planux-session' in env:
                start = int((path / 'stat').read_text().rsplit(')',1)[1].split()[19])
                return Session((start << 24) | int(path.name), uid, 1)
        except (FileNotFoundError, ProcessLookupError):
            continue
    return None


def desktop(account, width, height):
    uid = account.pw_uid
    run = RUN / str(uid)
    old = virtual.get(uid)
    if old and old.poll() is None:
        return old, run
    # A restarted broker does not own the old dbus-run-session child. Match
    # the live process and the private endpoint before reusing its workspace.
    if run.is_dir() and run.stat().st_uid == uid and (run / 'planux-rdp.sock').is_socket():
        for path in Path('/proc').glob('[0-9]*'):
            try:
                if path.stat().st_uid != uid or os.readlink(path / 'exe').removesuffix(' (deleted)') not in (
                        LIB + 'planux-remote-compositor','/usr/bin/plaos-desktop-compositor'):
                    continue
                env = (path / 'environ').read_bytes().split(b'\0')
                if b'XDG_RUNTIME_DIR=' + bytes(run) in env and b'QT_QPA_PLATFORM=offscreen' in env:
                    return None, run
            except (FileNotFoundError, ProcessLookupError):
                continue
    # The parent is root-only. Do not follow user-controlled paths as root.
    if not run.exists():
        run.mkdir(mode=0o700)
        (run / 'plaos').mkdir(mode=0o700)
        for directory in (run / 'plaos', run):
            os.chown(directory, uid, account.pw_gid)
    if run.stat().st_uid != uid or run.stat().st_mode & 0o077:
        raise PermissionError("invalid runtime ownership")
    env = environment(account, run)
    env.update(QT_QPA_PLATFORM='offscreen', QT_QUICK_BACKEND='software',
               PLAOS_DESKTOP_RENDER_MODE='software-raster', PLANUX_REMOTE_DESKTOP='1',
               PLANUX_WINDOW_DECORATIONS='1', PLANUX_DESKTOP_MENU='1',
               XDG_SESSION_TYPE='wayland', XDG_CURRENT_DESKTOP='Plaos', GSETTINGS_BACKEND='keyfile')
    command = ['/usr/bin/dbus-run-session', '--', LIB + 'planux-remote-compositor',
               '--width', str(width), '--height', str(height),
               '--ime-rime', '--ime-helper', '/usr/bin/plaos-desktop-ime-engine',
               '--ime-state-json', str(run / 'plaos/ime-state.json'),
               '--shell', LIB + 'planux-remote-shell', '--state-json', str(run / 'plaos/state.json')]
    with (RUN / ('desktop-%s.log' % uid)).open('wb') as log:
        proc = subprocess.Popen(command, env=env, stdout=log, stderr=log, **identity(account))
    virtual[uid] = proc
    return proc, run


def connect_display(run, uid, proc, takeover_id=0):
    path = run / ('planux-takeover.sock' if takeover_id else 'planux-rdp.sock')
    for attempt in range(100):
        if proc and proc.poll() is not None:
            raise RuntimeError('virtual compositor stopped')
        stream = socket.socket(socket.AF_UNIX)
        try:
            stream.settimeout(2)
            stream.connect(str(path))
            pid, owner, _ = struct.unpack('3i', stream.getsockopt(socket.SOL_SOCKET, socket.SO_PEERCRED, 12))
            if owner != uid or run.stat().st_uid != uid or pid <= 1:
                raise PermissionError("wrong display owner")
            if takeover_id and pid != (takeover_id & 0xffffff):
                raise PermissionError("physical compositor changed")
            stream.settimeout(None)
            return stream
        except (FileNotFoundError, ConnectionRefusedError):
            stream.close()
            if not proc:
                raise
            time.sleep(.1)
    raise TimeoutError('virtual compositor unavailable')


def route(account, mode, width, height):
    uid = account.pw_uid
    local = local_session(uid)
    if mode == 'share' and (CONF / 'console').exists():
        raise PermissionError('desktop-only sharing requires console access disabled')
    if mode == 'console':
        if not (CONF / 'console').is_file() or account.pw_dir != '/home/planux' or Path(account.pw_dir).stat().st_uid != uid:
            raise PermissionError('console not authorized')
        if not local:
            return connect_display(GREETER, pwd.getpwnam('plaos-display').pw_uid, None)
        mode = 'share'
    old = virtual.get(uid)
    target = local or (Session(old.pid, uid, 4) if old and old.poll() is None else None)
    grant = local.id if local and mode == 'share' else 0
    result = policy(Request(uid, 1 if mode == 'share' else 2, True, grant),
                    C.byref(target) if target else None, int(target is not None))
    if not result.action:
        raise PermissionError("session not eligible")
    if result.action == 1:
        return connect_display(LOCAL, uid, None)
    if result.action == 2:
        # The compositor confirms both the physical lock and the new render
        # target before any file descriptor reaches the network worker.
        display = connect_display(LOCAL, uid, None, result.id)
        try:
            display.settimeout(12)
            display.sendall(f'T {width} {height}\n'.encode('ascii'))
            # A timed stream socket may return a partial acknowledgement.
            reply = bytearray()
            deadline = time.monotonic() + 12
            while len(reply) < 3:
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    raise TimeoutError('physical takeover timed out')
                display.settimeout(remaining)
                chunk = display.recv(3 - len(reply))
                if not chunk:
                    break
                reply.extend(chunk)
            if reply != b'OK\n':
                raise PermissionError('physical takeover not confirmed')
            current = local_session(uid)
            if not current or current.id != result.id:
                raise PermissionError('local session changed')
            display.settimeout(None)
        except Exception:
            display.close()
            raise
        print('physical lock and takeover confirmed uid=%d' % uid, flush=True)
        return display
    proc, run = desktop(account, width, height)
    return connect_display(run, uid, proc)


def system_profile(name):
    """Only an explicit same-name, same-UID independent profile can use PAM."""
    if not re.fullmatch('[a-z0-9_-]{1,47}', name):
        raise PermissionError('invalid system login')
    account = pwd.getpwnam(name)
    matches = [s.split() for s in (CONF / 'profiles').read_text().splitlines()
               if s.split()[:1] == [name]]
    if (not account.pw_uid or account.pw_uid == pwd.getpwnam('planuxrdp').pw_uid or
            matches != [[name, name, str(account.pw_uid), 'independent']]):
        raise PermissionError('system login needs an independent profile for this UID')
    return account.pw_uid


def enroll_system(name):
    if os.geteuid() != 0:
        raise PermissionError('run as administrator')
    uid = system_profile(name)
    # The PAM helper reads directly from the terminal or a private pipe.
    result = subprocess.run([LIB+'planux-rdp-auth', '--enroll', name], stdout=subprocess.PIPE)
    prefix = name.encode() + b':::'
    if result.returncode or not re.fullmatch(prefix + rb'[0-9a-f]{32}:::\n', result.stdout):
        raise PermissionError('system authentication failed, no change made')
    path = CONF / 'system-accounts'
    with (CONF / 'enroll.lock').open('a') as lock:
        fcntl.flock(lock, fcntl.LOCK_EX)
        if system_profile(name) != uid:
            raise PermissionError('account changed')
        records = path.read_bytes().splitlines() if path.exists() else []
        fd, tmp = tempfile.mkstemp(dir=CONF)
        try:
            with os.fdopen(fd, 'wb') as out:
                for row in records:
                    if row and not row.startswith(prefix):
                        out.write(row+b'\n')
                out.write(result.stdout)
                out.flush()
                os.fchown(fd, 0, pwd.getpwnam('planuxrdp').pw_gid)
                os.fchmod(fd, 0o640)
                os.fsync(fd)
            os.replace(tmp, path)
            (CONF / 'system-login').touch(mode=0o600)
        finally:
            Path(tmp).unlink(missing_ok=True)
    print('System RDP login enabled for', name)


def authenticate_system(parent):
    # Do not buffer past the header into the PAM data. The socket is
    # blocking only for the bounded lifetime of the one-shot helper.
    with parent.makefile('rb', buffering=0) as fp:
        header = fp.readline(52)
    if not header:
        raise PermissionError('NLA did not complete')
    if not re.fullmatch(rb'P [a-z0-9_-]{1,47}\n', header):
        raise PermissionError('system authentication required')
    login = header[2:-1].decode('ascii')
    uid = system_profile(login)
    timeout = parent.gettimeout()
    try:
        parent.setblocking(True)
        result = subprocess.run([LIB+'planux-rdp-auth', '--check', login],
                                stdin=parent, stdout=subprocess.DEVNULL, timeout=12)
    finally:
        parent.settimeout(timeout)
    if result.returncode or system_profile(login) != uid:
        raise PermissionError('PAM authentication or account check failed')
    parent.sendall(b'+')
    return login, uid


def use_system_login(port, address):
    if port == CONTROL_PORT:
        if not (CONF / 'desktop-control').is_file() or not (CONF / 'system-login').is_file():
            raise PermissionError('desktop control disabled')
        return True
    if port != SESSION_PORT:
        raise PermissionError('unknown listener')
    # Keep the original SSH tunnel profile login. A dual-port deployment
    # must not fall back to those credentials on the LAN.
    if address == '127.0.0.1':
        return False
    if (CONF / 'system-login').is_file():
        return True
    if (CONF / 'desktop-control').exists():
        raise PermissionError('system login disabled')
    return False


def connection_profile(port, name, verified):
    """Bind the authenticated identity to the listener's policy, never a client mode."""
    rows = [line.split() for line in (CONF / 'profiles').read_text().splitlines()]

    def lookup(key):
        matches = [row for row in rows if row[:1] == [key]]
        if len(matches) != 1 or len(matches[0]) != 4:
            raise PermissionError('unknown or ambiguous profile')
        return matches[0]

    base = lookup(name)
    _, login, expected_uid, mode = base
    account = pwd.getpwnam(login)
    uid = account.pw_uid
    if (not uid or str(uid) != expected_uid or uid == pwd.getpwnam('planuxrdp').pw_uid
            or mode not in ('share', 'independent', 'console')):
        raise PermissionError('account mismatch')
    if verified is not None and (verified != (name, uid) or login != name
                                 or mode != 'independent' or not (CONF / 'system-login').is_file()):
        raise PermissionError('system identity changed')
    if port == SESSION_PORT:
        return account, mode, base
    if port != CONTROL_PORT or verified is None:
        raise PermissionError('system authentication required')
    grants = [line.split() for line in (CONF / 'desktop-control').read_text().splitlines()
              if line.split()[:1] == [name]]
    if len(grants) != 1 or len(grants[0]) != 2:
        raise PermissionError('desktop control not granted')
    target = lookup(grants[0][1])
    if target[1:3] != base[1:3] or target[3] not in ('share', 'console'):
        raise PermissionError('desktop control profile mismatch')
    if (target[3] == 'console') != (CONF / 'console').is_file():
        raise PermissionError('console policy changed')
    return account, target[3], target


def accept(client):
    worker = None
    reserved = None
    try:
        with client:
            parent, child = socket.socketpair()
            with parent, child:
                service = pwd.getpwnam('planuxrdp')
                port = client.getsockname()[1]
                address = client.getpeername()[0]
                system = use_system_login(port, address)
                command = [LIB + 'planux-rdp-peer', str(client.fileno()), str(child.fileno())]
                if system:
                    command.append('--system')
                worker = subprocess.Popen(command,
                    user=service.pw_uid, group=service.pw_gid, extra_groups=[], stdin=subprocess.DEVNULL,
                    env={'PATH':'/usr/bin:/bin','LANG':'C.UTF-8','HOME':'/nonexistent','WLOG_LEVEL':'WARN'},
                    pass_fds=(client.fileno(),child.fileno()))
                child.close()
                client.close()
                parent.settimeout(120 if system else 40)
                verified = authenticate_system(parent) if system else None
                parent.settimeout(40)
                with parent.makefile('rb') as fp:
                    request = fp.readline(80)
                if not request:
                    return
                if not re.fullmatch(rb'[a-z0-9_-]{1,47} [0-9]{3,4} [0-9]{3,4}\n', request):
                    raise ValueError('invalid request')
                name, w, h = request.decode().split()
                if not (640 <= int(w) <= 4096 and 480 <= int(h) <= 2160):
                    raise ValueError('invalid dimensions')
                def authorized_profile():
                    if not (CONF / 'enabled').exists() or use_system_login(port, address) != system:
                        raise PermissionError('listener policy changed')
                    return connection_profile(port, name, verified)

                account, mode, profile = authorized_profile()
                uid = account.pw_uid
                with mutex:
                    if uid in reservations:
                        raise PermissionError('already attached')
                    reservations.add(uid)
                    reserved = uid
                with route(account, mode, int(w), int(h)) as display:
                    socket.send_fds(parent, [b'C' if mode == 'console' else b'1'], [display.fileno()])
                print('attached uid=%d mode=%s %sx%s auth=%s port=%d' %
                      (uid, mode, w, h, 'NLA+PAM' if system else 'profile', port), flush=True)
                while worker.poll() is None:
                    if authorized_profile()[2] != profile:
                        break
                    if not select.select([parent], [], [], .3)[0]:
                        continue
                    if parent.recv(1) != b'R' or mode != 'console':
                        break
                    # The login and session compositors release and reacquire
                    # the seat in separate processes. Recheck ownership on handoff.
                    for attempt in range(120):
                        time.sleep(.125)
                        if authorized_profile()[2] != profile:
                            raise PermissionError('profile revoked')
                        try:
                            with route(account, mode, int(w), int(h)) as display:
                                socket.send_fds(parent,[b'C'],[display.fileno()])
                                print('console reattached uid=%d' % uid, flush=True)
                                break
                        except (FileNotFoundError, ConnectionRefusedError):
                            continue
                    else:
                        raise TimeoutError('no authorized console')
    except Exception as error:
        print('session refused:', error, flush=True)
    finally:
        if worker and worker.poll() is None:
            worker.kill()
            worker.wait()
        if reserved is not None:
            with mutex:
                reservations.remove(reserved)
        slots.release()


def main():
    os.umask(0o077)
    RUN.mkdir(mode=0o711, exist_ok=True)
    RUN.chmod(0o711)
    with (RUN / 'broker.pid').open('a+') as lock, ExitStack() as stack:
        try:
            fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
        except BlockingIOError:
            return  # The broker outlives the local graphics login.
        lock.truncate(0)
        lock.write(str(os.getpid()) + '\n')
        lock.flush()
        listeners = []
        for port in (SESSION_PORT, CONTROL_PORT):
            if port == CONTROL_PORT and not ((CONF / 'desktop-control').is_file()
                                             and (CONF / 'system-login').is_file()):
                continue
            listener = stack.enter_context(socket.socket())
            listener.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
            try:
                listener.bind(('', port))
                listener.listen(12)
            except OSError as error:
                if port == SESSION_PORT:
                    raise
                print('desktop control unavailable:', error, flush=True)
                listener.close()
                continue
            listeners.append(listener)
            print('RDP listening on TCP', port, flush=True)
        recent = []
        while True:
            with mutex:
                for uid, proc in list(virtual.items()):
                    if uid not in reservations and proc.poll() is not None:
                        virtual.pop(uid, None)
            ready, _, _ = select.select(listeners, [], [], 5)
            if not ready:
                continue
            client, address = ready[0].accept()
            now = time.monotonic()
            recent = [t for t in recent if now-t < 60]
            try:
                allowed = (CONF / 'allow').read_text().split()
            except OSError:
                allowed = []
            if (not (CONF / 'enabled').exists() or address[0] not in allowed
                    or len(recent) >= 24 or not slots.acquire(False)):
                client.close()
                continue
            recent.append(now)
            threading.Thread(target=accept, args=(client,), daemon=True).start()


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--enable-system-login':
        try:
            enroll_system(sys.argv[2])
        except (PermissionError, KeyError) as error:
            sys.exit(str(error))
    elif len(sys.argv) == 1:
        main()
    else:
        sys.exit('usage: planux-rdp-broker [--enable-system-login USER]')
