"""Test client replacement without executing the candidate or invoking sudo."""
from io import BytesIO
import os
from pathlib import Path
import runpy
import sys
from tempfile import TemporaryDirectory
from unittest.mock import patch

script = Path(__file__).resolve().parents[1] / 'package/planux-session/plaagent-update'
api = runpy.run_path(str(script))['commit'].__globals__
commit = api['commit']
digest = api['digest']
if len(sys.argv) == 3:
    first, second = (Path(path).read_bytes() for path in sys.argv[1:])
else:
    first = (b'\x7fELF\x02\x01\x01' + bytes(9) + b'\x02\0>\0' + bytes(48)
             + b'/plaagent-core\0/usr/libexec/plaagent-web\0')
    second = first + b'new'
old, new = digest(first), digest(second)
assert old != new
with TemporaryDirectory() as tmp:
    target = Path(tmp) / 'plaagent'
    backup = Path(tmp) / '.plaagent.previous'
    target.write_bytes(first)
    target.chmod(0o755)
    api.update(CLIENT=target, BACKUP=backup, OWNER=os.getuid())

    def rejected(*args):
        try:
            commit(*args)
        except (OSError, ValueError):
            return
        raise AssertionError('accepted invalid update')

    rejected('install', new, old, BytesIO(first))
    rejected('install', old, new, BytesIO(second+b'changed'))
    rejected('install', old, digest(b'bad'), BytesIO(b'bad'))
    rejected('rollback', old, new, BytesIO())
    assert target.read_bytes() == first and not backup.exists()
    candidate = target.with_name('.plaagent.candidate')
    candidate.write_bytes(second)
    with target.open('rb') as live, patch.object(os, 'geteuid', return_value=0):
        try:
            api['main'](['install-staged', old, old])
        except ValueError:
            pass
        else:
            raise AssertionError('accepted mismatched staged digest')
        assert api['main'](['install-staged', old, new]) == 0
        assert live.read() == first and not candidate.exists()
        assert os.fstat(live.fileno()).st_ino == backup.stat().st_ino
    assert target.read_bytes() == second and backup.read_bytes() == first
    assert target.stat().st_mode & 0o777 == 0o755
    replace = os.replace
    def fail(src, dst):
        if dst == target:
            raise OSError('simulated rename failure')
        replace(src, dst)
    with patch.object(os, 'replace', fail):
        rejected('rollback', new, old, BytesIO())
    assert target.read_bytes() == second and backup.read_bytes() == first
    commit('rollback', new, old, BytesIO())
    assert target.read_bytes() == first and backup.read_bytes() == second
    assert len(list(Path(tmp).iterdir())) == 2
print('PlaAgent local update checks passed')

with TemporaryDirectory() as tmp:
    target = Path(tmp) / 'plaagent'
    backup = Path(tmp) / '.plaagent.previous'
    target.write_bytes(first)
    api.update(CLIENT=target, BACKUP=backup, OWNER=os.getuid())
    action = ['apply', 'install-with-diagnostics', old, new]
    with patch.object(os, 'geteuid', return_value=0), patch.object(api['subprocess'], 'run') as run, patch.object(sys, 'stdin') as stream:
        stream.buffer = BytesIO(first)
        try:
            api['main'](action)
        except ValueError:
            pass
        else:
            raise AssertionError('invalid install granted permissions')
        run.assert_not_called()
        stream.buffer = BytesIO(second)
        assert api['main'](action) == 0
        assert run.call_args.args[0] == ['/usr/sbin/planux-agent-policy', 'grant-diagnostics']
        assert api['main'](action[:2]+[new,new]) == 0
        assert run.call_count == 2 and backup.read_bytes() == first
        assert api['main'](['apply','rollback',new,old]) == 0
        stream.buffer = BytesIO(second)
        assert api['main'](['apply','install',old,new]) == 0 and run.call_count == 2
    with patch.object(os, 'geteuid', return_value=108), patch.object(api['subprocess'], 'run') as run:
        run.return_value.returncode = 126
        assert api['main'](['install', str(target), '--grant-diagnostics']) == 126
        assert run.call_count == 1 and run.call_args.args[0][-4:] == action[:2]+[new,new]
print('Explicit installation profile and cancellation passed')

with TemporaryDirectory() as tmp:
    target = Path(tmp) / 'plaagent'
    backup = Path(tmp) / '.plaagent.previous'
    target.write_bytes(first)
    api.update(CLIENT=target, BACKUP=backup, OWNER=os.getuid())
    with patch.object(os, 'geteuid', return_value=0), patch.object(api['subprocess'], 'run') as run, patch.object(sys, 'stdin') as stream:
        stream.buffer = BytesIO(second)
        assert api['main'](['apply', 'install-with-admin', old, new]) == 0
        assert run.call_args.args[0] == ['/usr/sbin/planux-agent-policy', 'enable', 'admin-commands']
        assert api['main'](['apply', 'install-with-admin', new, new]) == 0
        assert run.call_count == 2
        assert api['main'](['apply', 'rollback', new, old]) == 0
        assert run.call_count == 2  # No implicit grant on rollback or ordinary update.
    with patch.object(os, 'geteuid', return_value=108), patch.object(api['subprocess'], 'run') as run:
        run.return_value.returncode = 126
        assert api['main'](['install', str(target), '--grant-admin']) == 126
        assert run.call_args.args[0][-4:] == ['apply', 'install-with-admin', old, old]
        assert run.call_count == 1
print('Explicit full-admin install enrollment and cancellation passed')
