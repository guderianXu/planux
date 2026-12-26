"""Run only from remote-password-sync.sh inside its disposable /etc."""
import hashlib
import os
from pathlib import Path
import pwd
import runpy
import secrets
import signal
import socket
import ssl
import subprocess as sp
import sys
import time

conf = Path('/etc/planux-rdp')
sam = conf / 'system-accounts'
profiles = conf / 'profiles'
client = Path(sys.argv[1])
if not (os.stat('/etc').st_dev == client.stat().st_dev != os.stat('/').st_dev
        and os.stat('/etc').st_dev != os.stat('/run').st_dev
        and os.path.ismount('/etc') and client.parent.name.startswith('rdp-password.')):
    sys.exit('Private test mounts required')
broker = '/usr/libexec/planux-rdp-broker'
authenticate = runpy.run_path(broker)['authenticate_system']
service = pwd.getpwnam('planuxrdp')
cert = ssl.PEM_cert_to_DER_cert((conf / 'server.crt').read_text())
pin = 'sha256:' + hashlib.sha256(cert).hexdigest()
name = 'rdptest' + secrets.token_hex(4)
sp.run(['useradd', '-M', '-l', '-s', '/bin/bash', name], check=True)
uid = pwd.getpwnam(name).pw_uid
original = sam.read_bytes()
independent = (conf / 'accounts').read_bytes()
entry = f'{name} {name} {uid} independent\n'
with profiles.open('a') as out:
    out.write(entry)


def change(password, batch=False):
    if batch:
        sp.run(['chpasswd'], input=f'{name}:{password}\n'.encode(), check=True)
    else:
        sp.run(['passwd', '--stdin', name], input=(password+'\n').encode(), check=True)


def login(password, expected, rejection='NLA did not complete'):
    # Stop at the broker's actual NLA + PAM decision. No GUI is started.
    with socket.socket() as listener:
        listener.bind(('127.0.0.1', 0))
        listener.listen()
        listener.settimeout(6)
        proc = sp.Popen([client, str(listener.getsockname()[1]), pin, name],
                        stdin=sp.PIPE, stdout=sp.DEVNULL, stderr=sp.DEVNULL)
        try:
            proc.stdin.write((password+'\n').encode())
            proc.stdin.close()
            conn, _ = listener.accept()
            parent, child = socket.socketpair()
            with conn, parent, child:
                worker = sp.Popen(['/usr/libexec/planux-rdp-peer', str(conn.fileno()),
                                   str(child.fileno()), '--system'],
                                  pass_fds=(conn.fileno(), child.fileno()),
                                  user=service.pw_uid, group=service.pw_gid, extra_groups=[],
                                  stdin=sp.DEVNULL, stdout=sp.DEVNULL, stderr=sp.DEVNULL,
                                  env={'HOME': '/nonexistent', 'LANG': 'C.UTF-8', 'WLOG_LEVEL': 'ERROR'})
                try:
                    conn.close()
                    child.close()
                    parent.settimeout(10)
                    try:
                        accepted = authenticate(parent) == (name, uid)
                    except PermissionError as error:
                        if str(error) != rejection:
                            raise
                        accepted = False
                    assert accepted == expected, f'NLA + PAM expected {expected}, got {accepted}'
                finally:
                    worker.kill()
                    worker.wait()
        finally:
            proc.kill()
            proc.wait()


def check_ports(password):
    # Both TCP listeners, the production worker and PAM are real. Replace
    # only the display endpoint to avoid touching a physical user session.
    (conf / 'allow').write_text('192.0.2.1\n')
    (conf / 'enabled').touch()
    (conf / 'console').touch()
    (conf / 'desktop-control').write_text(f'{name} shared-test\n')
    with profiles.open('a') as out:
        out.write(f'shared-test {name} {uid} console\n')
    events, sender = socket.socketpair(socket.AF_UNIX, socket.SOCK_DGRAM)
    events.settimeout(10)
    pid = os.fork()
    if not pid:
        events.close()
        os.dup2(os.open(os.devnull, os.O_WRONLY), 2)

        def display(account, mode, width, height):
            assert account.pw_uid == uid
            stream, sink = socket.socketpair()
            sink.close()
            sender.send(mode.encode())
            return stream

        try:
            main = runpy.run_path(broker)['main']
            accept = main.__globals__['accept']

            def finished(conn):
                accept(conn)
                sender.send(b'closed')

            main.__globals__.update(route=display, RUN=client.parent/'broker', accept=finished)
            main()
        finally:
            os._exit(1)
    sender.close()
    try:
        for port, expected in [(3389, b'independent'), (3390, b'console')]:
            for _ in range(100):
                sockets = Path('/proc/net/tcp').read_text().splitlines()[1:]
                if any(row.split()[1] == f'00000000:{port:04X}' and row.split()[3] == '0A'
                       for row in sockets):
                    break
                time.sleep(.02)
            else:
                raise AssertionError('missing listener')
            with sp.Popen([client, str(port), pin, name, '--session'], stdin=sp.PIPE,
                          stdout=sp.DEVNULL, stderr=sp.DEVNULL) as proc:
                try:
                    proc.stdin.write((password+'\n').encode())
                    proc.stdin.close()
                    assert events.recv(32) == expected
                    print(f'PASS TCP {port} NLA + PAM routed to {expected.decode()}', flush=True)
                finally:
                    proc.kill()
            assert events.recv(32) == b'closed'
    finally:
        os.kill(pid, signal.SIGTERM)
        os.waitpid(pid, 0)
        events.close()


first, second, third = [secrets.token_urlsafe(22) for _ in range(3)]
change(first)
assert sam.read_bytes() == original
print('PASS password change does not grant RDP access', flush=True)
sp.run([broker, '--enable-system-login', name], input=(first+'\n').encode(), check=True)
login(first, True)
print('PASS explicit enrollment and initial NLA + PAM', flush=True)
before = sam.read_bytes()
failed = sp.run(['passwd', name], input=(second+'\n'+third+'\n').encode(),
                start_new_session=True, stdout=sp.DEVNULL, stderr=sp.DEVNULL, timeout=10)
assert failed.returncode and sam.read_bytes() == before
login(first, True)
print('PASS failed confirmation preserves current login', flush=True)
change(second)
assert sam.read_bytes() != before, 'passwd did not update SAM'
login(first, False)
login(second, True)
print('PASS passwd rejects previous password and accepts new password', flush=True)
change(third, True)
login(second, False)
login(third, True)
print('PASS chpasswd rejects previous password and accepts new password', flush=True)
interactive = '中文-' + secrets.token_urlsafe(20)
sp.run(['passwd', name], input=(interactive+'\n'+interactive+'\n').encode(),
       start_new_session=True, stdout=sp.DEVNULL, stderr=sp.DEVNULL, timeout=10, check=True)
login(third, False)
login(interactive, True)
print('PASS interactive passwd and UTF-8 password', flush=True)
check_ports(interactive)
rotated = sam.read_bytes()
assert rotated.startswith(original) and (conf / 'accounts').read_bytes() == independent
st = sam.stat()
assert st.st_uid == 0 and st.st_gid == service.pw_gid and st.st_mode & 0o777 == 0o640
assert all(p.encode() not in rotated for p in (first, second, third, interactive))
print('PASS unrelated credentials, file ownership and mode preserved', flush=True)
# Simulate an unsafe SAM file. Keep local access but never accept a stale
# verifier at the second, PAM-backed gate.
sam.chmod(0o660)
fourth = secrets.token_urlsafe(22)
change(fourth)
assert sam.read_bytes() == rotated
sam.chmod(0o640)
login(interactive, False, 'PAM authentication or account check failed')
sp.run(['/usr/libexec/planux-rdp-auth', '--enroll', name], input=(fourth+'\n').encode(),
       stdout=sp.DEVNULL, check=True)
print('PASS failed sync preserves local access and rejects stale login', flush=True)
profiles.write_text(profiles.read_text().replace(entry, f'{name} {name} {uid+1} independent\n'))
change(secrets.token_urlsafe(22))
assert sam.read_bytes() == rotated
print('PASS mismatched profile UID skipped', flush=True)
