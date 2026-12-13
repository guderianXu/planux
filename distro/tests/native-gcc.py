"""Exercise Planux desktop compiler defaults without a GPU or system build."""

import os
import subprocess
import tempfile
from pathlib import Path


def main():
    env = {"PATH": "/usr/bin:/bin", "LANG": "C.UTF-8", "HOME": os.environ["HOME"]}
    check = """\
#if defined(__clang__) || __GNUC__ != 15 || __GNUC_MINOR__ != 3
#error Expected GCC 15.3
#endif
"""
    with tempfile.TemporaryDirectory(prefix="planux-gcc-test-") as directory:
        def run(*args):
            subprocess.run(args, cwd=directory, env=env, check=True)

        root = Path(directory)
        (root / "check.c").write_text(check + """
#include <stdio.h>
int main(void) { return puts(__VERSION__) < 0; }
""")
        (root / "check.cpp").write_text(check + """
#include <vector>
int main() { return std::vector<int>{42}.front() != 42; }
""")
        (root / "check.cu").write_text(check + """
__global__ void write_answer(int *out) { *out = 42; }
int main() { return 0; }
""")
        for compiler in ("cc", "gcc"):
            run(compiler, "check.c", "-o", "c-test")
            run("./c-test")
        for compiler in ("c++", "g++"):
            run(compiler, "-std=c++20", "-flto", "check.cpp", "-o", "cpp-test")
            run("./cpp-test")
        run("nvcc", "check.cu", "-o", "cuda-test")
    print("C, C++ and CUDA host compiler defaults passed")


if __name__ == "__main__":
    main()
