"""Exercise broker routing with the real policy and a temporary display socket."""
import ctypes
import importlib.util
import os
from pathlib import Path
import socket
import sys
import tempfile
import threading
import time
from types import SimpleNamespace
from unittest.mock import patch

sys.dont_write_bytecode = True
spec = importlib.util.spec_from_file_location('broker', sys.argv[1])
broker = importlib.util.module_from_spec(spec)
with patch.object(ctypes, 'CDLL', return_value=ctypes.CDLL(sys.argv[2])):
    spec.loader.exec_module(broker)

uid = os.getuid()
account = SimpleNamespace(pw_uid=uid or 1001)
session = broker.Session((1 << 24) | os.getpid(), account.pw_uid, 1)
changed = broker.Session((2 << 24) | os.getpid(), account.pw_uid, 1)


def check(reply, current, success):
    def compositor():
        with listener.accept()[0] as stream:
            stream.settimeout(3)
            with stream.makefile('rb') as incoming:
                requests.append(incoming.readline(64))
                for part in reply:
                    stream.sendall(part)
                    time.sleep(.02)

    requests = []
    listener.settimeout(3)
    worker = threading.Thread(target=compositor)
    worker.start()
    with patch.object(broker, 'local_session', side_effect=[session, current]), \
            patch.object(broker, 'desktop', side_effect=AssertionError('unexpected virtual desktop')):
        try:
            with broker.route(account, 'independent', 1920, 1080) as stream:
                assert success and stream.gettimeout() is None
        except PermissionError:
            assert not success
    worker.join()
    assert requests == [b'T 1920 1080\n']


with tempfile.TemporaryDirectory() as tmp, socket.socket(socket.AF_UNIX) as listener:
    broker.LOCAL = Path(tmp)
    listener.bind(str(broker.LOCAL / 'planux-takeover.sock'))
    listener.listen()
    connect = broker.connect_display
    # A root-run test uses an unprivileged synthetic account for policy only.
    with patch.object(broker, 'connect_display', side_effect=lambda run, user, proc, target:
                      connect(run, uid, proc, target)):
        check([b'O', b'K\n'], session, True)
        check([b'NO\n'], session, False)
        check([b'O'], session, False)
        check([b'OK\n'], changed, False)
    try:
        broker.connect_display(broker.LOCAL, uid, None, session.id + 1)
    except PermissionError:
        pass
    else:
        raise AssertionError('wrong compositor PID accepted')
print('Physical takeover, split acknowledgement, denial and session replacement passed')


def check_login(profile, header, status, allowed):
    # Coalesce header and body to ensure the broker never buffers the secret.
    with tempfile.TemporaryDirectory() as tmp:
        directory = Path(tmp)
        (directory/'profiles').write_text(profile)
        parent, peer = socket.socketpair()
        accounts = {'planuxrdp': SimpleNamespace(pw_uid=998), 'alice': SimpleNamespace(pw_uid=108)}
        def helper(command, stdin, **options):
            assert command[1:] == ['--check', 'alice']
            assert stdin.recv(5) == b'\x04test'
            return SimpleNamespace(returncode=status)
        with parent, peer, patch.object(broker, 'CONF', directory), \
                patch.object(broker.pwd, 'getpwnam', side_effect=accounts.__getitem__), \
                patch.object(broker.subprocess, 'run', side_effect=helper) as auth:
            parent.settimeout(2)
            peer.sendall(header + b'\x04test')
            try:
                result = broker.authenticate_system(parent)
            except PermissionError:
                assert not allowed
                assert not auth.called or status != 0
            else:
                assert allowed and result == ('alice', 108) and peer.recv(1) == b'+'
                assert auth.call_count == 1
            assert parent.gettimeout() == 2


entry = 'alice alice 108 independent\n'
check_login(entry, b'P alice\n', 0, True)
check_login(entry, b'P alice\n', 1, False)
check_login(entry, b'alice 1024 768\n', 0, False)
for invalid in (entry*2, 'alice alice 109 independent', 'alice bob 108 independent',
                'alice alice 108 console', 'alice alice 108 share'):
    check_login(invalid, b'P alice\n', 0, False)
print('System login framing, PAM rejection and profile binding passed')


def denied(function, *args):
    try:
        function(*args)
    except PermissionError:
        return
    raise AssertionError('unexpected authorization')


with tempfile.TemporaryDirectory() as tmp, patch.object(broker, 'CONF', Path(tmp)):
    directory = Path(tmp)
    system = directory / 'system-login'
    control = directory / 'desktop-control'
    console = directory / 'console'
    profiles = directory / 'profiles'
    identity = ('alice', 108)
    accounts = {'planuxrdp': SimpleNamespace(pw_uid=998),
                'alice': SimpleNamespace(pw_uid=108, pw_dir='/home/planux')}
    system.touch()
    console.touch()
    share = 'shared alice 108 console\n'
    profiles.write_text(entry + share)
    denied(broker.use_system_login, 3390, '127.0.0.1')
    control.write_text('alice shared\n')
    assert broker.use_system_login(3389, '192.0.2.1')
    assert not broker.use_system_login(3389, '127.0.0.1')
    assert broker.use_system_login(3390, '192.0.2.1')
    assert broker.use_system_login(3390, '127.0.0.1')
    with patch.object(broker.pwd, 'getpwnam', side_effect=accounts.__getitem__):
        resolve = broker.connection_profile
        assert resolve(3389, 'alice', identity)[1] == 'independent'
        assert resolve(3389, 'shared', None)[1] == 'console'
        assert resolve(3390, 'alice', identity)[1] == 'console'
        denied(resolve, 3390, 'alice', None)
        denied(resolve, 3390, 'alice', ('bob', 108))
        denied(resolve, 3390, 'alice', ('alice', 109))
        denied(resolve, 3390, 'shared', identity)
        for invalid in ('', 'alice alice', 'alice shared\nalice shared', 'bob shared'):
            control.write_text(invalid)
            denied(resolve, 3390, 'alice', identity)
        control.write_text('alice shared\n')
        for invalid in (share*2, 'shared bob 108 console', 'shared alice 109 console',
                        'shared alice 108 independent', 'shared alice 108 share'):
            profiles.write_text(entry + invalid)
            denied(resolve, 3390, 'alice', identity)
        profiles.write_text(entry + share)
        console.unlink()
        denied(resolve, 3390, 'alice', identity)
        profiles.write_text(entry + 'shared alice 108 share\n')
        assert resolve(3390, 'alice', identity)[1] == 'share'
        system.unlink()
        denied(broker.use_system_login, 3389, '192.0.2.1')
        denied(broker.use_system_login, 3390, '192.0.2.1')
        denied(resolve, 3390, 'alice', identity)
print('3389 takeover, 3390 console/share, cross-user denial and grant revocation passed')
