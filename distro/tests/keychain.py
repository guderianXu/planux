#!/usr/bin/env python3
"""Exercise the actual Qt client and encrypted vault in an isolated fake home."""
import sys, shutil, os, pathlib, pty, select, shlex, socket, subprocess as sp, tempfile, time

root = pathlib.Path(__file__).resolve().parents[2]
source = root / 'distro/package/planux-keychain/keychain.c'
headers = root / '3rdparty/plaagent/src/web'
desk_test = pathlib.Path(sys.argv[1]).resolve() if len(sys.argv) > 1 else None
with tempfile.TemporaryDirectory() as tmp:
    os.chdir(tmp)
    os.environ.update(HOME=tmp, XDG_RUNTIME_DIR=tmp, XDG_CONFIG_HOME=tmp)
    flags = ['-Wall','-Wextra','-Werror']
    sp.run(['gcc',*flags, f'-DAGENT_PATH="{tmp}/agent"',f'-DDESK_PATH="{tmp}/desk"',source,'-lcrypto','-o','server'],check=True)
    pathlib.Path('agent.cpp').write_text('''
#include "cloudlogin.h"
int main(int argc, char **argv) {
    if (argc==4) {
        QByteArray data(argv[3]);
        auto op=*argv[1];
        if (!PlanuxKeychain::request(op,data,argv[2])) return 1;
        return op=='G' && data!=argv[3] ? 2 : 0;
    }
    if (argc!=2) return 2;
    QJsonObject item{{"name","test"},{"password","fixture-cloud-credential"}};
    QByteArray data;
    switch (*argv[1]) {
    case 'p': return !CloudLogin::available();
    case 's': return !CloudLogin::save(item);
    case 'g': return CloudLogin::load()!=item;
    case 'd': return !CloudLogin::save({});
    case 'e': return !CloudLogin::load().isEmpty();
    }
    return 2;
}
''')
    qt = shlex.split(sp.check_output(['pkg-config','--cflags','--libs','Qt6Core','Qt6DBus'],text=True))
    sp.run(['g++','-fPIC','-std=c++17',*flags,'-DPLAAGENT_NATIVE_KEYCHAIN','-I',headers,'agent.cpp',*qt,'-o','agent'],check=True)
    shutil.copy('agent','desk')
    def named(app,op,name,value='',expected=0):
        assert sp.run(['./'+app,op,name,value],timeout=4).returncode == expected, (app,op,name)
    def agent(op, expected=0):
        assert sp.run(['./agent',op],timeout=4).returncode == expected, op
    def start(mode='unlock',password=b'fixture-passphrase',fail=False):
        master,slave=pty.openpty()
        p=sp.Popen(['./server',mode],stdin=slave,stdout=slave,stderr=slave,start_new_session=True)
        os.close(slave)
        try:
            prompts=[password] * (2 if mode=='init' else 1)
            if mode=='passwd' and not fail: prompts += [b'changed-passphrase'] * 2
            for secret in prompts:
                output=b''
                while b'passphrase: ' not in output:
                    assert select.select([master],[],[],4)[0]
                    output+=os.read(master,1024)
                os.write(master,secret+b'\n')
            if mode=='passwd' and not fail:
                assert p.wait(5)==0
                os.close(master)
                return
            if fail:
                assert p.wait(5)==1
                os.close(master)
                return
            for _ in range(200):
                if os.path.exists('planux-keychain.sock'): return p,master
                assert p.poll() is None
                time.sleep(.02)
            raise TimeoutError()
        except BaseException:
            p.kill(); p.wait(); os.close(master); raise
    def stop(pair):
        p,master=pair
        p.terminate(); assert p.wait(3)==0; os.close(master)
    agent('p',1)
    server=start('init')
    try:
        agent('p'); agent('e'); agent('s'); agent('g')
        named('agent','S','alpha','one')
        named('agent','S','beta','two')
        named('desk','G','alpha',expected=1)
        named('desk','S','alpha','desk-only')
        named('agent','G','alpha','one')
        named('agent','S','alpha','updated')
        named('agent','S','x'*256,'bad',1)
        named('agent','S','x','',1)
        named('agent','S','full','x'*16384)
        named('agent','S','full2','x'*16384)
        named('agent','S','full3','x'*16384)
        named('agent','S','full4','x'*16384,1)
        named('agent','G','full','x'*16384)
        with socket.socket(socket.AF_UNIX,socket.SOCK_SEQPACKET) as s:
            s.settimeout(2); s.connect('planux-keychain.sock')
            try:
                s.send(b'G'); assert not s.recv(128)
            except (BrokenPipeError, ConnectionResetError): pass
    finally: stop(server)
    agent('p',1)
    vault=pathlib.Path('.planux-keychain/cloud.v1')
    raw=vault.read_bytes()
    assert b'fixture-cloud-credential' not in raw and vault.stat().st_mode & 0o777 == 0o600
    start(password=b'wrong-passphrase',fail=True)
    assert vault.read_bytes()==raw
    vault.write_bytes(raw[:-1]+bytes([raw[-1]^1]))
    start(fail=True)
    vault.write_bytes(raw)
    server=start()
    try: agent('g'); agent('d'); agent('e')
    finally: stop(server)
    server=start()
    try:
        agent('e')
        named('agent','G','alpha','updated')
        named('agent','D','alpha')
        named('desk','G','alpha','desk-only')
        sp.run(['./server','lock'],check=True,timeout=3)
        assert server[0].wait(3)==0
    finally: stop(server)
    agent('p',1)
    before=vault.read_bytes()
    start('passwd',b'wrong-passphrase',True)
    assert vault.read_bytes()==before
    start('passwd')
    assert before[4:20]!=vault.read_bytes()[4:20]
    start(fail=True)
    server=start(password=b'changed-passphrase')
    try:
        named('agent','G','beta','two')
        named('agent','G','alpha',expected=1)
        named('desk','G','alpha','desk-only')
    finally: stop(server)
    # Produced using the unmodified PK01 service, fixture-passphrase and agent('s').
    legacy=bytes.fromhex('504b3031f7404b1e2e6573cb780ddbab69e97e05ce415715b01ad9b5da6bf0ac'
                         '62ad6809d1d2e96a41f0ae8fc1c1c2e06b195f2906a0cf0695c7c90ea94f5231'
                         '31378fd3030f34f097b5425c90b99324f4542783edd76f249cbb6ab43d14fe7fe0ff6d02b2')
    vault.write_bytes(legacy)
    start(password=b'wrong-passphrase',fail=True)
    assert vault.read_bytes()==legacy
    server=start()
    try:
        assert vault.read_bytes().startswith(b'PK02')
        agent('g')
        named('desk','G','',expected=1)
        # Native compositor sends the lock event without waiting for a reply.
        with socket.socket(socket.AF_UNIX,socket.SOCK_SEQPACKET) as s:
            s.connect('planux-keychain.sock'); s.send(b'L')
        assert server[0].wait(3)==0
    finally: stop(server)
    if desk_test:
        # Exercise the native PlaDesk provider, including two separate processes
        # across lock/unlock. No desktop service or user data is accessible here.
        sp.run(['gcc', *flags, f'-DDESK_PATH="{desk_test}"', f'-DPROMPT_PATH="{tmp}/prompt"',
                source, '-lcrypto', '-o', 'server'], check=True)
        def desk(*tests):
            sp.run([desk_test, *tests], check=True, timeout=10)
        desk('unavailableSession')
        server=start()
        try:
            desk('persist')
            assert b'updated-fixture' not in vault.read_bytes()
        finally: stop(server)
        desk('unavailableSession')
        server=start()
        try: desk('restored', 'identityBindingAndRemoval', 'agentBinaryPayload')
        finally: stop(server)
        # Simulate only the private dialog endpoint, including cancellation on lock.
        prompt=pathlib.Path('prompt')
        prompt.write_text("""#!/usr/bin/python3
import os, socket, sys
s=socket.socket(fileno=3)
if os.getenv('WAIT_LOCK'):
    s.recv(1)
else:
    s.send(b'fixture-passphrase')
    if s.recv(1)==b'+': open(os.path.join(os.environ['HOME'],'opened'),'w').close()
""")
        prompt.chmod(0o700)
        for wait in (True, False):
            proc=sp.Popen(['./server','open'],env=dict(os.environ,WAIT_LOCK='1' if wait else ''))
            try:
                for _ in range(200):
                    if os.path.exists('planux-keychain.sock' if wait else 'opened'): break
                    time.sleep(.02)
                else: raise TimeoutError('prompt')
                if not wait: desk('identityBindingAndRemoval')
                sp.run(['./server','lock'],check=True,timeout=3)
                assert proc.wait(3)==int(wait)
            finally:
                if proc.poll() is None: proc.kill(); proc.wait()
        print('PlaDesk native credential persistence, updates, identity, removal and dialog channel passed')
    # Short test-only deadline; successful probes must not keep the vault open.
    sp.run(['gcc',*flags,'-DKEYCHAIN_IDLE_MS=1200','-DSESSION_ATTACH_MS=1200',f'-DCOMPOSITOR_PATH="{os.path.realpath(sys.executable)}"',f'-DAGENT_PATH="{tmp}/agent"',source,'-lcrypto','-o','server'],check=True)
    server=start()
    try:
        time.sleep(.7)
        agent('g')
        time.sleep(.7)
        agent('p')
        for _ in range(12):
            time.sleep(.15)
            if server[0].poll() is not None: break
            sp.run(['./agent','p'],timeout=2)
        assert server[0].wait(.5)==0
        agent('p',1)
    finally: stop(server)
    # System login and lock-screen resume use a private packet, not a CLI password.
    def session(mode, secret):
        parent, child = socket.socketpair(socket.AF_UNIX, socket.SOCK_SEQPACKET)
        parent.sendall(secret)
        with child:
            proc = sp.Popen(['./server', mode], stdin=child, stderr=sp.DEVNULL)
        return proc, parent
    saved = vault.read_bytes()
    proc, peer = session('login', b'unrelated')
    peer.close()
    assert proc.wait(4) == 1 and vault.read_bytes() == saved
    vault.unlink()
    for secret in (b'', b'x'*512, b'a\0b'):
        proc, peer = session('login', secret)
        peer.close()
        assert proc.wait(4) == 1 and not vault.exists()
    proc, peer = session('login', b'test-login')
    peer.close()
    assert proc.wait(4) == 0  # missing compositor: bounded lifetime
    for mode in ('login', 'resume'):
        proc, peer = session(mode, b'test-login')
        try:
            if mode == 'login': peer.close()
            for _ in range(200):
                if os.path.exists('planux-keychain.sock'): break
                assert proc.poll() is None
                time.sleep(.02)
            if mode == 'login':
                agent('p',1)
                peer = socket.socket(socket.AF_UNIX, socket.SOCK_SEQPACKET)
                peer.connect('planux-keychain.sock')
                peer.sendall(b'T')
            agent('p')
            if mode == 'login': agent('s')
            time.sleep(1.5)
            agent('g')
            if mode == 'login': sp.run(['./server', 'lock'], check=True, timeout=3)
            else: peer.close()  # compositor exits without an explicit lock request
            assert proc.wait(3) == 0
            agent('p',1)
        finally:
            peer.close()
            if proc.poll() is None: proc.kill(); proc.wait()
    print('Automatic login, session idle, wrong-password preservation, lock and resume passed')
    print('Planux Keychain: isolation, capacity, idle lock, lifecycle, rotation, integrity and PK01 migration passed')
