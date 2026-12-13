"""Install the matching x86-64 Buildroot GCC after development-file cleanup."""

import shutil
import subprocess
import sys
from pathlib import Path


TRIPLE = "x86_64-buildroot-linux-gnu"
VERSION = "15.3.0"


def install(target, staging, host):
    # Only the Linux x86-64 SDK can run directly on this Planux profile.
    # Use its real drivers, never the wrappers that inject cross-build flags.
    prefix = target / "opt/planux-gcc"
    drivers = prefix / "bin"
    commands = target / "usr/bin"
    drivers.mkdir(parents=True, exist_ok=True)
    commands.mkdir(parents=True, exist_ok=True)
    for name in ("gcc", "g++", "cpp"):
        binary = host / "bin" / f"{TRIPLE}-{name}.br_real"
        with binary.open("rb") as stream:
            elf = stream.read(20)
        if elf[:6] != b"\x7fELF\x02\x01" or elf[18:20] != b"\x3e\x00":
            raise SystemExit(f"Planux requires a Linux x86-64 GCC build host: {binary}")
        for option, expected in (("-dumpmachine", TRIPLE), ("-dumpfullversion", VERSION)):
            actual = subprocess.check_output([binary, option], text=True).strip()
            if actual != expected:
                raise SystemExit(f"{binary} {option}: expected {expected}, found {actual}")
        shutil.copy2(binary, drivers / name)
        command = commands / name
        command.unlink(missing_ok=True)
        command.write_text(f'#!/bin/sh\nexec /opt/planux-gcc/bin/{name} --sysroot=/ "$@"\n')
        command.chmod(0o755)

    # Preserve the driver's relative search paths for cc1, cc1plus, collect2,
    # LTO, compiler headers, start files and the matching C++ standard library.
    for relative in (Path("lib/gcc") / TRIPLE / VERSION,
                     Path("libexec/gcc") / TRIPLE / VERSION,
                     Path(TRIPLE) / "include/c++" / VERSION):
        shutil.copytree(host / relative, prefix / relative, dirs_exist_ok=True,
                        ignore=shutil.ignore_patterns("install-tools", "plugin", "*.la"))
    # The native assembler and linker are provided by target binutils.
    native = prefix / TRIPLE / "bin"
    native.mkdir(parents=True, exist_ok=True)
    for name in ("as", "ld"):
        (native / name).unlink(missing_ok=True)
        (native / name).symlink_to("/usr/bin/" + name)

    lib = target / "usr/lib"
    lib.mkdir(parents=True, exist_ok=True)
    for name in ("crt1.o", "Scrt1.o", "rcrt1.o", "crti.o", "crtn.o", "libc.so",
                 "libm.so", "libc_nonshared.a", "libpthread.a", "libdl.a", "librt.a",
                 "libutil.a", "libc.a", "libm.a", "libmvec.a", "libstdc++.a",
                 "libstdc++fs.a", "libstdc++exp.a"):
        shutil.copy2(staging / "usr/lib" / name, lib / name)
    for alias, compiler in (("cc", "gcc"), ("c++", "g++")):
        link = commands / alias
        link.unlink(missing_ok=True)
        link.symlink_to(compiler)


if __name__ == "__main__":
    install(*(Path(arg).resolve() for arg in sys.argv[1:]))
