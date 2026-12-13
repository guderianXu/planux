"""Install CUDA archives under the standard toolkit prefix."""

import shutil
import sys
from pathlib import Path


def ignore_files(component, names):
    if component.name.startswith("libcublas-"):
        return [name for name in names if name.endswith(".a")]
    return []


def install(payload, target, version):
    prefix = target / "usr/local" / f"cuda-{version.rsplit('.', 1)[0]}"
    if prefix.is_dir():
        shutil.rmtree(prefix)
    platform = prefix / "targets/x86_64-linux"
    license_dir = target / "usr/share/licenses/planux-cuda"
    license_dir.mkdir(parents=True, exist_ok=True)
    for component in sorted(payload.iterdir()):
        shutil.copyfile(component / "LICENSE", license_dir / f"{component.name}.txt")
        for name in ("bin", "nvvm", "include", "lib"):
            source = component / name
            if source.is_dir():
                destination = (prefix if name in ("bin", "nvvm") else platform) / name
                shutil.copytree(source, destination, symlinks=True, dirs_exist_ok=True,
                                ignore=lambda _, names: ignore_files(component, names))

    def symlink(path, destination):
        if path.is_symlink():
            path.unlink()
        path.symlink_to(destination)

    for name in ("include", "lib"):
        symlink(prefix / name, f"targets/x86_64-linux/{name}")
    symlink(prefix / "lib64", "lib")
    symlink(prefix.with_name("cuda"), prefix.name)

    # Install the real libraries' SONAME paths in the system loader's search path.
    # The driver's libcuda remains in /usr/lib. CUDA linker stubs stay private.
    system_lib = target / "usr/lib"
    system_lib.mkdir(parents=True, exist_ok=True)
    for link in system_lib.glob("lib*.so*"):
        if link.is_symlink() and str(link.readlink()).startswith("../local/cuda/lib/"):
            link.unlink()
    for library in sorted((platform / "lib").glob("lib*.so*")):
        if library.name.startswith("libcuda.so"):
            raise ValueError(f"Unexpected CUDA driver library in toolkit: {library}")
        symlink(system_lib / library.name, f"../local/cuda/lib/{library.name}")

    # Set nvcc's default host compiler for direct callers and build systems.
    # Resolve the entry point when invoked through the symlink in /usr/bin.
    nvcc = prefix / "bin/nvcc"
    nvcc.rename(nvcc.with_name("nvcc.bin"))
    nvcc.write_text(
        "#!/bin/dash\n"
        'export NVCC_CCBIN="${NVCC_CCBIN:-/usr/local/cuda/host/bin/clang++}"\n'
        'exec /usr/local/cuda/bin/nvcc.bin "$@"\n'
    )
    nvcc.chmod(0o755)
    system_bin = target / "usr/bin"
    system_bin.mkdir(parents=True, exist_ok=True)
    for name in ("nvcc", "cuobjdump", "nvdisasm"):
        symlink(system_bin / name, f"../local/cuda/bin/{name}")

    profile = target / "etc/profile.d/cuda.sh"
    profile.parent.mkdir(parents=True, exist_ok=True)
    profile.write_text("export CUDA_HOME=/usr/local/cuda\nexport CUDA_PATH=/usr/local/cuda\n")


if __name__ == "__main__":
    install(Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3])
