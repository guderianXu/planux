"""Install enough of Buildroot's native Clang and glibc SDK to link CUDA code."""

import shutil
import sys
from pathlib import Path


def install(staging, build_host, target, triple, libgcc):
    sdk = target / "usr/local/cuda/host"
    compiler_bin = sdk / "bin"
    compiler_bin.mkdir(parents=True, exist_ok=True)
    shutil.copy2(staging / "usr/bin/clang", compiler_bin / "clang")
    compiler = compiler_bin / "clang++"
    if not compiler.is_symlink():
        compiler.symlink_to("clang")
    shutil.copytree(staging / "usr/lib/clang", sdk / "lib/clang", dirs_exist_ok=True, symlinks=True)
    shutil.copytree(staging / "usr/include", sdk / "usr/include", dirs_exist_ok=True, symlinks=True)

    gcc_dir = libgcc.parent
    gcc_version = gcc_dir.name
    gcc_rel = Path("lib/gcc") / triple / gcc_version
    shutil.copytree(gcc_dir, sdk / gcc_rel, dirs_exist_ok=True,
                    ignore=shutil.ignore_patterns("plugin", "install-tools"))
    cxx_headers = Path(triple) / "include/c++"
    shutil.copytree(build_host / cxx_headers, sdk / cxx_headers, dirs_exist_ok=True, symlinks=True)

    # Keep the toolchain's library layout for glibc linker scripts and start files.
    # Exclude unrelated staging libraries, including the CUDA driver stubs.
    patterns = (
        "crt*.o", "Scrt1.o", "rcrt1.o", "ld-linux-x86-64.so.2", "libc.*", "libc_nonshared.a",
        "libm.*", "libmvec.*", "libpthread.*", "libdl.*", "librt.*", "libutil.*", "libgcc_s.*",
        "libstdc++.*",
    )
    for directory in ("lib", "usr/lib"):
        dest = sdk / directory
        dest.mkdir(parents=True, exist_ok=True)
        for pattern in patterns:
            for source in (staging / directory).glob(pattern):
                # Follow the staging symlink so it cannot escape the private sysroot.
                shutil.copy2(source, dest / source.name)
    for alias, destination in (("lib64", "lib"), ("usr/lib64", "lib")):
        path = sdk / alias
        if not path.is_symlink():
            path.symlink_to(destination)

    # Clang resolves <CFGDIR> relative to the configuration file in its bin directory.
    config = (
        f"--target={triple}\n"
        "--sysroot=<CFGDIR>/..\n"
        f"--gcc-install-dir=<CFGDIR>/../{gcc_rel.as_posix()}\n"
        "--ld-path=/usr/bin/ld\n"
    )
    (compiler_bin / "clang.cfg").write_text(config)
    (compiler_bin / "clang++.cfg").write_text(config)

    # The normal C and C++ entry points also support CMake and CUDA samples.
    for name, executable in (("cc", "clang"), ("c++", "clang++")):
        path = target / "usr/bin" / name
        if not path.exists():
            path.write_text(f'#!/bin/dash\nexec /usr/local/cuda/host/bin/{executable} "$@"\n')
            path.chmod(0o755)


if __name__ == "__main__":
    staging, build_host, target, triple, libgcc = sys.argv[1:]
    install(Path(staging), Path(build_host), Path(target), triple, Path(libgcc))
