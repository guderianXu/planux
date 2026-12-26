"""Test the file worker in an isolated home, including its actual wire framing."""
import os
import pathlib
import socket
import struct
import subprocess
import sys
import tempfile
from urllib.parse import unquote, urlsplit

with tempfile.TemporaryDirectory() as home:
    root = pathlib.Path(home)
    parent, child = socket.socketpair()
    parent.settimeout(8)
    proc = subprocess.Popen([sys.executable, "-I", sys.argv[1], str(child.fileno())],
                            env=dict(os.environ, HOME=home), pass_fds=(child.fileno(),),
                            stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    child.close()

    def call(tag, data=b"", fail=False):
        parent.sendall(struct.pack("<cI", tag, len(data)) + data)
        n, = struct.unpack("<I", parent.recv(4, socket.MSG_WAITALL))
        assert fail == (n == 0xffffffff)
        return b"" if fail else parent.recv(n, socket.MSG_WAITALL)

    def notice(tag):
        t, n = struct.unpack("<cI", proc.stdout.read(5))
        assert t == tag
        return proc.stdout.read(n)

    def offer(path, serial):
        uri = path.as_uri().encode()
        proc.stdin.write(struct.pack("<II", serial, len(uri)) + uri)
        proc.stdin.flush()

    try:
        folder = root / "测试 folder"
        folder.mkdir()
        (folder/"empty").mkdir()
        (folder/"zero").touch()
        (folder/"empty"/"sub").mkdir()
        (folder/"a").write_bytes(b"hello")
        for i in range(70):
            (folder/str(i)).touch()
        offer(folder, 1)
        desc = notice(b"L")[4:]
        count, = struct.unpack_from("<I", desc)
        assert count == 75
        call(b"B", desc)
        call(b"W", b"hello")
        call(b"D")
        out = pathlib.Path(unquote(urlsplit(notice(b"U").decode().strip()).path))
        assert out.name == folder.name and (out/"empty"/"sub").is_dir()
        assert (out/"a").read_bytes() == b"hello" and (out/"zero").stat().st_size == 0
        bad = bytearray(desc)
        bad[76:84] = "..\\a".encode("utf-16le")
        call(b"B", bad, True)
        call(b"B", desc)
        call(b"W", b"ab")
        call(b"D", fail=True)
        assert (out/"a").read_bytes() == b"hello"
        (folder/"link").symlink_to(folder/"a")
        offer(folder, 2)
        notice(b"!")
        big = root/"sparse"
        with big.open("wb") as f:
            f.seek(2**32+32)
            f.write(b"xyz")
        offer(big, 3)
        assert struct.unpack_from("<II", notice(b"L"), 72) == (1,35)
        request = struct.pack("<IIQI", 3, 0, 2**32+32, 3)
        assert call(b"R", request) == b"xyz"
        big.unlink()
        big.symlink_to(folder/"a")
        call(b"R", request, True)
    finally:
        parent.close()
        proc.stdin.close()
        assert proc.wait(timeout=8) == 0
    assert not out.exists()
    print("RDP nested tree, empty items, cancellation, containment and >4 GiB range passed")
