"""No root, host policy, real sudo or real diagnostics."""
import os
from pathlib import Path
import runpy
import socket
import subprocess
import tempfile
import threading
from unittest.mock import Mock, patch

script = Path(__file__).resolve().parents[1] / 'package/planux-session/planux-agent-policy'


def load(folder):
    module = runpy.run_path(str(script))['dispatch'].__globals__
    module['CONFIG'] = Path(folder)
    module['audit'] = Mock()
    return module


with tempfile.TemporaryDirectory() as root:
    api = load(root)
    scope, proof = 'a'*64, 'b'*64
    api['set_review'](os.getuid(), scope, proof)
    record = Path(root) / ('planux-review-' + scope)
    assert record.read_text() == f'{os.getuid()}:{scope}:{proof}\n'
    assert record.stat().st_mode & 0o777 == 0o644
    assert 'remember-review' not in api['ACTIONS']
    for bad in ['../escape', '', 'a'*65, 'a'*63+'\n', 'A'*64]:
        for args in [(bad, proof), (scope, bad)]:
            try:
                api['set_review'](os.getuid(), *args)
            except ValueError:
                continue
            raise AssertionError('invalid review accepted')
    api['set_review'](os.getuid(), scope)
    assert not record.exists()
    recent = Path(root) / 'recent'
    with patch.dict(api, RECENT=recent):
        for i in range(35):
            api['publish']('run', 'update-status', i, os.getgid())
        lines = recent.read_text().splitlines()
        assert len(lines) == 30 and lines[0].endswith(' run update-status 34')
        assert lines[-1].endswith(' run update-status 5')
        assert recent.stat().st_mode & 0o777 == 0o640
        assert recent.stat().st_gid == os.getgid()
    name = 'update-status'
    uid = os.getuid()
    assert not api['enabled'](name, uid)
    api['configure'](name, uid, True)
    api = load(root)
    marker = api['marker'](name)
    if uid != 0:
        assert not api['enabled'](name, uid)
    with patch.dict(api, OWNER=uid):
        assert api['enabled'](name, uid)
        assert not api['enabled'](name, uid+1)
        assert not api['enabled']('system-space', uid)
        marker.chmod(0o666)
        assert not api['enabled'](name, uid)
        marker.chmod(0o644)
        left, right = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        with left, right, patch.object(subprocess, 'run') as run:
            left.settimeout(1)
            def request(data):
                left.sendall(data)
                api['dispatch'](right, uid)
            request(b'update-status')  # Not an installed worker.
            with patch.dict(api, worker=lambda *_: True):
                for data in (b'update-status extra', b'update-status\0', b'confirm', b'../status', b'system-space'):
                    request(data)
                run.assert_not_called()
                api['audit'].assert_called_once_with(uid, 'run', 'system-space', 'denied')
                run.return_value = subprocess.CompletedProcess([], 2, b'x'*16385)
                request(b'update-status')
                assert run.call_args.args == (['/usr/bin/planux-update', 'status'],)
                api['audit'].assert_called_with(uid, 'run', name, 2)
                assert left.recv(16385) == b'O' + b'x'*16384
                assert left.recv(16385) == b'Ox' and left.recv(2) == b'X\x02'
                api['configure'](name, uid, False)
                request(b'update-status')
                assert run.call_count == 1
                api['audit'].assert_called_with(uid, 'run', name, 'denied')
                api['configure']('system-space', uid, True)
                request(b'system-space')
                assert run.call_args.args == (['/usr/libexec/planux-actions/system-space'],)
                marker.symlink_to(api['marker']('system-space'))
                assert not api['enabled'](name, uid)
    with patch.object(os, 'getuid', return_value=0), patch.object(os, 'geteuid', return_value=0), \
            patch('pwd.getpwnam', return_value=Mock(pw_uid=108)):
        for op in ('enable', 'disable'):
            api['main']([op, 'system-space'])
            api['audit'].assert_called_with(108, op, 'system-space', 'ok')
    # Neither the summary nor the kernel log is required to revoke a grant.
    isolated = runpy.run_path(str(script))['main'].__globals__
    isolated['CONFIG'] = Path(root)
    isolated['configure'](name, uid, True)
    real_open = os.open
    def fail_log(path, *args, **kwargs):
        if path == '/dev/kmsg':
            raise OSError('kernel log unavailable')
        return real_open(path, *args, **kwargs)
    with patch.object(os, 'getuid', return_value=0), patch.object(os, 'geteuid', return_value=0), \
            patch('pwd.getpwnam', return_value=Mock(pw_uid=108, pw_gid=114)), \
            patch.dict(isolated, publish=Mock(side_effect=OSError)), \
            patch.object(os, 'open', side_effect=fail_log) as sink:
        isolated['main'](['disable', name])
        isolated['publish'].assert_called_once_with('disable', name, 'ok', 114)
        assert sink.call_args.args[0] == '/dev/kmsg'
    assert not isolated['marker'](name).exists()
print('Persistent diagnostic policy checks passed')

# Fixed deployment: exercise actual file replacement, not actual executables.
with tempfile.TemporaryDirectory() as root:
    api = load(root)
    uid = os.getuid()
    stage = Path(root) / 'release'
    stage.mkdir()
    target = Path(root) / 'pladesk'
    backup = Path(root) / '.pladesk.previous'
    payload = stage / 'pladesk'
    manifest = stage / 'transition'
    api.update(OWNER=uid, STAGE=stage, TARGET=target, worker=lambda *_: True)
    old = b'old'
    new = b'\x7fELF\x02\x01' + bytes(12) + b'\x3e\x00' + bytes(64)
    target.write_bytes(old)
    transition = api['digest'](old) + b' ' + api['digest'](new) + b'\n'
    manifest.write_bytes(transition)
    payload.write_bytes(new)
    action = 'deploy-pladesk'
    left, right = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
    with left, right, patch.object(subprocess, 'run') as run:
        left.settimeout(1)
        def check(result):
            left.sendall(action.encode())
            api['dispatch'](right, uid)
            api['audit'].assert_called_with(uid, 'run', action, result)
            if result != 'denied':
                assert left.recv(512).startswith(b'O')
                assert left.recv(2) == b'X' + bytes([result])
            run.assert_not_called()
        check('denied')
        api['configure'](action, uid, True)
        payload.write_bytes(new+b'changed')
        def reject():
            left.sendall(action.encode())
            api['dispatch'](right, uid)
            api['audit'].assert_called_with(uid, 'run', action, 'failed')
            assert left.recv(512).startswith(b'O') and left.recv(2)==b'X\x01'
            assert target.read_bytes() == old
        reject()
        payload.unlink()
        payload.symlink_to(target)
        reject()
        payload.unlink()
        payload.write_bytes(new)
        stage.chmod(0o777)
        reject()
        stage.chmod(0o755)
        manifest.write_bytes(b'0'*64 + transition[64:])
        reject()
        manifest.write_bytes(transition)
        with patch.dict(api, enabled=Mock(side_effect=[True, False])):
            reject()
        check(0)
        assert target.read_bytes() == new and target.stat().st_mode & 0o777 == 0o755
        check(0)
        assert backup.read_bytes() == old
        api['configure'](action, uid, False)
        check('denied')
print('Fixed PlaDesk deployment checks passed')

with tempfile.TemporaryDirectory() as root:
    uid = os.getuid()
    api = load(root)
    api['OWNER'] = uid
    grant = api['grant_diagnostics']
    space = api['marker']('system-space')
    space.write_text(f'{uid+1}\n')
    try:
        grant(uid)
    except ValueError:
        pass
    else:
        raise AssertionError('overwrote foreign policy')
    assert not api['marker']('update-status').exists() and api['enabled']('system-space', uid+1)
    space.unlink()
    grant(uid)
    grant(uid)
    api = load(root)
    api['OWNER'] = uid
    assert {name for name in api['ACTIONS'] if api['enabled'](name, uid)} == {'update-status','system-space'}
    api['configure']('system-space', uid, False)
    assert api['enabled']('update-status', uid) and not api['enabled']('system-space', uid)
print('Install profile isolation, rollback, reload and revocation passed')

# Full-root enrollment uses the same real dispatch/streaming code, but the
# commands here run only as the unprivileged test user, in temporary policy.
with tempfile.TemporaryDirectory() as root:
    uid = os.getuid()
    api = load(root)
    api['OWNER'] = uid
    api['configure']('admin-commands', uid, True)
    api = load(root)  # Reload simulates a fresh daemon, not an auth cache.
    api['OWNER'] = uid
    assert api['enabled']('admin-commands', uid)
    assert not api['enabled']('admin-commands', uid+1)
    for payload in (b'/usr/bin/id', b'/tmp/id\0', b'/usr/bin/sudo\0',
                    b'/bin/..\0', b'/bin/id\0a\nb\0',
                    b'/bin/id\0' + b'x'*4096 + b'\0',
                    b'/bin/id\0' + b'\0'*64, b'/bin/id\0\xff\0'):
        try:
            api['admin_argv'](payload)
        except (ValueError, UnicodeError):
            pass
        else:
            raise AssertionError('invalid admin argv accepted')

    def exchange(payload):
        left, right = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        with left, right:
            left.settimeout(5)
            left.sendall(payload)
            job = threading.Thread(target=api['dispatch'], args=(right, uid))
            job.start()
            output = b''
            while True:
                row = left.recv(16385)
                if row.startswith(b'X'):
                    code = row[1]
                    break
                assert row.startswith(b'O') and len(row) <= 16385
                output += row[1:]
            job.join(5)
            assert not job.is_alive()
            return code, output

    with patch.dict(api, worker=lambda *_: True):
        # Literal arguments, including spaces/metacharacters/empty strings.
        assert exchange(b'admin-commands\n/bin/dash\0-c\0printf "%s|%s|" "$1" "$2"\0test\0hello ; $(id)\0\0') == (0, b'hello ; $(id)||')
        code, output = exchange(b'admin-commands\n/usr/bin/id\0-u\0')
        assert code == 0 and output.strip() == str(uid).encode()
        code, output = exchange(b'admin-commands\n/usr/bin/env\0')
        env = dict(line.split(b'=', 1) for line in output.splitlines())
        assert code == 0 and env[b'HOME'] == b'/root' and b'SUDO_ASKPASS' not in env
        code, output = exchange(b'admin-commands\n/bin/dash\0-c\0i=0; while [ "$i" -lt 20000 ]; do printf xx; i=$((i+1)); done\0')
        assert code == 0 and output == b'x'*40000
        assert exchange(b'admin-commands\n/bin/dash\0-c\0exit 7\0')[0] == 7
        # Revocation and peer mismatch must not start any process.
        with patch.object(subprocess, 'Popen') as start:
            left, right = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
            with left, right:
                with patch.dict(api, worker=lambda *_: False):
                    left.sendall(b'admin-commands\n/usr/bin/id\0')
                    api['dispatch'](right, uid)
                api['configure']('admin-commands', uid, False)
                left.sendall(b'admin-commands\n/usr/bin/id\0')
                api['dispatch'](right, uid)
            start.assert_not_called()
        assert not api['enabled']('admin-commands', uid)
        api['configure']('admin-commands', uid, True)
        # Disconnect cancels and reaps a long-running process.
        left, right = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        real_start = subprocess.Popen
        started = threading.Event()
        children = []
        def track(*args, **kwargs):
            child = real_start(*args, **kwargs)
            children.append(child)
            started.set()
            return child
        with right, patch.object(subprocess, 'Popen', side_effect=track):
            left.sendall(b'admin-commands\n/bin/sleep\0' + b'10\0')
            job = threading.Thread(target=api['dispatch'], args=(right, uid))
            job.start()
            assert started.wait(5)
            left.close()
            job.join(5)
            assert not job.is_alive() and children[0].poll() is not None
print('Persistent admin commands: reload, literal argv, streaming, revocation and cancellation passed')
