# Planux C Commands Implementation Plan

> **For agentic workers:** Implement the tasks below in order and verify each deliverable before moving on.

**Goal:** Boot Planux 0.2 with a C-written init, shell, and basic commands, with no BusyBox in the system image.

**Architecture:** Buildroot remains a host-only image builder and glibc is the C library. A local Buildroot package builds the Planux C programs. A separate defconfig and output directory preserve the working Planux 0.1 release.

**Tech Stack:** C11/POSIX APIs, glibc, Buildroot 2026.08.1, Linux 6.18.63 on x86_64.

**Spec:** `distro/docs/planux-c-design.md`

## Global Constraints

- No BusyBox package or init in Planux 0.2.
- No Git history or distribution binaries in the system image.
- Keep `/data` on the persistent root filesystem.
- Keep Planux 0.1 image and scripts usable as a fallback.

## Review Focus

- `cp` rejects copying a file onto itself and reports I/O errors.
- `rm -r` does not follow directory symlinks.
- The shell reports malformed quotes and redirections rather than executing partial input.
- The shell correctly waits for every process in a pipeline.
- Shutdown syncs the filesystems before powering off.

---

### Task 1: C command suite

**Files:** `distro/src/commands.c`, `distro/src/Makefile`

- [x] Implement `ls`, `cp`, `cat`, `mkdir`, `rm`, `pwd`, `echo`, `touch`, `uname`, `poweroff`, and `reboot` as Planux-owned C code.
- [x] Compile with the Buildroot cross compiler and check common success and error cases on the host and on Planux.

### Task 2: Shell and init

**Files:** `distro/src/sh.c`, `distro/src/init.c`

- [x] Implement interactive and `-c` shell execution with quotes, pipelines, redirection, and parent-process `cd`/`export`/`unset`/`exit`.
- [x] Mount `/proc`, `/sys`, and `/dev`, create `/data`, start the local console shell, and handle shutdown requests.
- [x] Verify command execution, pipelines, file creation, and clean poweroff.

### Task 3: Image integration

**Files:** `distro/Config.in`, `distro/external.mk`, `distro/package/planux-base/*`, `distro/configs/planux_c_x86_64_defconfig`, `distro/board/x86_64/overlay-c/*`, `distro/build.sh`, `distro/README.md`

- [x] Configure Buildroot custom init and disable BusyBox.
- [x] Build Planux 0.2 to its own release directory with a component inventory and hashes.
- [x] Verify the system contains no BusyBox executable or applets and release image hashes remain valid.
