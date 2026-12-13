"""Test the Planux Vulkan fix even with a pre-patch Qt 6.12 build cache.

Only recompile the changed translation unit. Keep the object, depfile and
relinked QtGui in the test's temporary directory, never in the SDK or target.
"""
from pathlib import Path
import shlex
import shutil
import subprocess
import sys

qt = Path(sys.argv[1]).resolve() / "build/qt6base-6.12.0"
tmp = Path(sys.argv[2]).resolve()
patch = (Path(__file__).resolve().parents[1] /
         "patches-desktop/qt6base/6.12.0/0003-vulkan-color-attachment-sync.patch")
src = Path("src/gui/rhi/qrhivulkan.cpp")
obj = "src/gui/CMakeFiles/Gui.dir/rhi/qrhivulkan.cpp.o"
lib = "lib/libQt6Gui.so.6.12.0"

# A standalone SDK only has the staged library. A refreshed Buildroot
# tree already contains the fix. Test those libraries directly.
if not (qt / src).exists():
    sys.exit(0)
(tmp / src).parent.mkdir(parents=True)
shutil.copyfile(qt / src, tmp / src)
apply = ["patch", "--batch", "--fuzz=0", "-s", "-p1", "-i", str(patch)]
if subprocess.run(apply + ["-R", "--dry-run", "--force"], cwd=tmp,
                  stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL).returncode == 0:
    sys.exit(0)
subprocess.run(apply + ["--forward"], cwd=tmp, check=True)
print("Testing the Vulkan patch with a temporary QtGui from the cached Qt build.", flush=True)


def command(target):
    # Read the existing cross-compiler flags and Qt-private include paths.
    text = subprocess.check_output(["ninja", "-t", "commands", "-s", target],
                                   cwd=qt, text=True).strip()
    args = shlex.split(text.removeprefix(": && ").removesuffix(" && :"))
    if args[args.index("-o") + 1] != target or "&&" in args:
        raise SystemExit(f"Unexpected Qt build rule for {target}")
    return args


compile_args = command(obj)
link_args = command(lib)
if compile_args[-1] != str(qt / src) or obj not in link_args:
    raise SystemExit("Unexpected Qt Vulkan source or link inputs")
compile_args[-1] = str(tmp / src)
compile_args[1:1] = ["-iquote", str((qt / src).parent)]
# Redirect -MT and -MF as well as -o. Reuse every other object read-only.
new_obj = str(tmp / "qrhivulkan.cpp.o")
compile_args = [arg.replace(obj, new_obj) for arg in compile_args]
outputs = {obj: new_obj, lib: str(tmp / "libQt6Gui.so.6")}
subprocess.run(compile_args, cwd=qt, check=True)
subprocess.run([outputs.get(arg, arg) for arg in link_args], cwd=qt, check=True)
