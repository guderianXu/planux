#!/usr/bin/env python3
"""Isolated workflow check using a local Git remote and a tiny CMake app."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

tool = Path(__file__).resolve().parents[1] / "tools/planux-dev"
with tempfile.TemporaryDirectory(prefix="planux dev ") as tmp:
    root = Path(tmp)
    repo = root / "checkout"
    remote = root / "upstream"
    src = remote / "distro/package/planux-player"
    src.mkdir(parents=True)
    env = dict(os.environ, PLANUX_REPO=str(repo), XDG_CACHE_HOME=str(root / "cache"),
               XDG_DATA_HOME=str(root / "data"), HOME=tmp, GIT_CONFIG_NOSYSTEM="1")
    runner = root / "qt-run"
    runner.write_text('#!/bin/sh\nexec "$@"\n')
    runner.chmod(0o755)
    # Exercise the actual CLI with an isolated substitute for the installed Qt launcher.
    script = root / "cli"
    script.write_text(tool.read_text().replace('Path("/usr/libexec/planux-qt-run")',
                                                f"Path({str(runner)!r})"))

    def call(*args, fail=False):
        result = subprocess.run(args, cwd=root, env=env, text=True, stdout=subprocess.PIPE,
                                stderr=subprocess.STDOUT)
        assert bool(result.returncode) == fail, (args, result.stdout)
        return result.stdout

    def dev(*args, fail=False):
        return call(sys.executable, script, *args, fail=fail)

    def commit(message):
        call("git", "-C", remote, "add", ".")
        call("git", "-C", remote, "-c", "user.name=Test", "-c", "user.email=test@example.org",
             "commit", "-m", message)

    call("git", "init", remote)
    (src / "CMakeLists.txt").write_text("""cmake_minimum_required(VERSION 3.21)
project(sample CXX)
add_executable(planux-player main.cpp)
""")
    code = '#include <cstdio>\nint main(int n,char** v){puts(n>1?v[1]:"one");}\n'
    (src / "main.cpp").write_text(code)
    commit("first")
    dev("init", "--url", str(remote))
    dev("apply", "player")
    entry = root / "data/applications/planux-dev-player.desktop"
    first = entry.read_text()
    assert "no work to do" in dev("build", "player")
    assert "a b" in dev("run", "player", "a b")
    assert "a b" in dev("logs", "player")
    (src / "main.cpp").write_text(code.replace("one", "two"))
    commit("second")
    dev("pull")
    assert "two" in dev("run", "player").splitlines()
    dev("apply", "player")
    second = entry.read_text()
    assert first != second
    local = repo / "distro/package/planux-player/main.cpp"
    local.write_text("broken")
    assert "Local changes" in dev("pull", fail=True)
    dev("apply", "player", fail=True)
    assert entry.read_text() == second
    dev("rollback", "player")
    assert entry.read_text() == first
    dev("rollback", "player")
    assert not entry.exists()
    entry.write_text("unrelated")
    dev("rollback", "player", fail=True)
    assert entry.read_text() == "unrelated"
    print("Planux development workflow passed")
