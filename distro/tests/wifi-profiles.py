#!/usr/bin/env python3
"""Run the native Wi-Fi worker against an isolated supplicant and fake DHCP."""
import os
from pathlib import Path
import socket
import subprocess
import tempfile
import threading

distro = Path(__file__).resolve().parents[1]
init = (distro / 'src/init.c').read_text()
launcher = (distro / 'board/x86_64/overlay-desktop/usr/bin/desktop-preview').read_text()
assert 'if (!session && access("/etc/planux-wifi"' in init
assert launcher.count('/sbin/wifi auto') == 1
assert launcher.index('udevadm settle') < launcher.index('/sbin/wifi auto') < launcher.index('exec /usr/bin/planux-session')

with tempfile.TemporaryDirectory() as tmp:
    root = Path(tmp)
    profile = root / 'profiles'
    run = root / 'run'
    run.mkdir(mode=0o700)
    (root / 'iface/lo/phy80211').mkdir(parents=True)
    source = (distro / 'src/wifi.c').read_text()
    source = source.replace('/run/udev', str(root / 'udev'))
    source = source.replace('/sys/class/net', str(root / 'iface')).replace('/run/planux-wifi', str(run))
    source = source.replace('/etc/planux-wifi', str(profile)).replace('/usr/share/planux/install-kernel.efi', str(root / 'media'))
    (root / 'wifi.c').write_text(source)
    subprocess.run(['cc', '-D_GNU_SOURCE', '-Werror', '-Wall', '-Wextra', 'wifi.c', '-lcrypto', '-o', 'wifi'],
                   cwd=root, check=True)
    (root / 'dhcpcd').write_text('#!/bin/sh\necho "$@" >>dhcp.log\n')
    (root / 'dhcpcd').chmod(0o700)
    server = socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM)
    server.bind(str(run / 'lo'))
    commands = []
    def simulate():
        while True:
            data, addr = server.recvfrom(512)
            if data == b'quit':
                break
            commands.append(data)
            reply = b'OK\n'
            if data == b'ADD_NETWORK':
                reply = b'1\n'
            if data == b'STATUS':
                reply = b'ifname=lo\nid=1\nwpa_state=COMPLETED\n' if b'SELECT_NETWORK 1' in commands else b'wpa_state=INACTIVE\n'
            if data == b'SELECT_NETWORK 1' and (root / 'reject').exists():
                reply = b'FAIL\n'
            server.sendto(reply, addr)
    thread = threading.Thread(target=simulate, daemon=True)
    thread.start()
    def wifi(*args, password=b'', ok=True):
        result = subprocess.run(['./wifi', *args], input=password, capture_output=True, cwd=root,
                                env={**os.environ, 'PATH':str(root)+':/usr/bin:/bin'}, timeout=5)
        assert (result.returncode == 0) == ok, result.stderr
        assert not password.strip() or password.strip() not in result.stdout+result.stderr
    wifi('auto')
    assert not commands
    wifi('connect', 'sample', '--password-stdin', password=b'test-only-12345\n')
    saved = profile / 'wpa2-73616d706c65'
    key = saved.read_bytes()
    assert len(key) == 64 and b'test-only' not in key
    assert saved.stat().st_mode & 0o777 == 0o600 and profile.stat().st_mode & 0o777 == 0o700
    (root / 'reject').touch()
    wifi('connect', 'sample', '--password-stdin', password=b'wrong-password\n', ok=False)
    assert saved.read_bytes() == key
    (root / 'reject').unlink()
    wifi('disconnect')
    commands.clear()
    # A newly registered interface must not be opened before udev finalizes its name.
    (root / 'udev/data').mkdir(parents=True)
    (root / 'udev/control').touch()
    record = root / 'udev/data' / ('n%d' % socket.if_nametoindex('lo'))
    premature = []
    def initialized():
        premature.extend(commands)
        record.touch()
    ready = threading.Timer(0.2, initialized)
    ready.start()
    wifi('auto')
    ready.join()
    assert not premature and record.exists()
    assert b'ENABLE_NETWORK 1' in commands and b'SET_NETWORK 1 psk '+key in commands
    assert '-4 -b -L -t 0' in (root / 'dhcp.log').read_text()
    commands.clear()
    commands.append(b'SELECT_NETWORK 1')
    wifi('auto')
    assert commands[1:] == [b'STATUS']
    wifi('connect', 'sample', '--password-stdin', password=b'\n')
    wifi('connect', 'public', '--open')
    assert len(list(profile.iterdir())) == 1
    wifi('connect', 'office', '--wpa3', '--password-stdin', password=b'sample-3\n')
    commands.clear()
    wifi('auto')
    assert b'SET_NETWORK 1 ieee80211w 2' in commands
    assert commands.count(b'ENABLE_NETWORK 1') == 2
    saved.chmod(0o644)
    commands.clear()
    wifi('auto')
    assert commands.count(b'ENABLE_NETWORK 1') == 1
    assert b'SET_NETWORK 1 scan_ssid 1' not in commands
    hidden = ' 隐藏 WiFi '
    for mode in [('--wpa3',), ()]:
        commands.clear()
        wifi('connect', hidden, '--hidden', *mode, '--password-stdin', password=b'sample-123\n')
        probe = b'SET_NETWORK 1 scan_ssid 1'
        assert commands.index(probe) < commands.index(b'SELECT_NETWORK 1')
        assert b'SET_NETWORK 1 ssid ' + hidden.encode().hex().encode() in commands
        commands.clear()
        wifi('connect', hidden, *mode, '--password-stdin', password=b'\n')
        assert probe in commands
    commands.clear()
    wifi('auto')
    assert commands.count(probe) == 2 and commands.count(b'ENABLE_NETWORK 1') == 3
    wifi('connect', 'open', '--hidden', '--open')
    assert commands.count(probe) == 3
    wifi('connect', 'bad', '--hidden', '--bad', ok=False)
    (root / 'media').touch()
    wifi('connect', 'trial', '--password-stdin', password=b'trial-only\n')
    assert len(list(profile.iterdir())) == 4
    with socket.socket(socket.AF_UNIX, socket.SOCK_DGRAM) as end:
        end.sendto(b'quit', str(run / 'lo'))
    thread.join(timeout=1)
    server.close()
    print('WPA2, SAE, saved reconnect, boot DHCP, rejected credentials, modes and installer isolation passed')
