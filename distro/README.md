# Planux

Planux 0.2 is a source-built x86_64 Linux system with a command-line image and a desktop image that boots directly on UEFI hardware. Its commands, shell, and init are maintained as C source in `src/`. The system omits BusyBox, Ubuntu, systemd, and a package manager. Buildroot runs on the build host and cross-compiles the image from pinned upstream release archives.

## Update planning

See [Planux 分层更新与回退](../docs/update-design.md). From the repository root,
`distro/tools/planux-update plan --base <commit>` compares committed sources only.
It does not build, install, or switch versions.

## Native application development

See [Planux 实机开发与回退](../docs/planux-dev.md) for the installed desktop workflow.
`planux-dev run player` and `planux-dev run cleaner` build and launch individual
applications. No Buildroot image build or system file replacement is needed.
`planux-dev apply shell` selects a development Shell for `planux-dev session shell`.
Use `--wsl` with the session command for a nested WSLg desktop. The separate
`planux-dev-boot` utility checks prebuilt kernel and module sets for one-time UEFI trials.

## Components

| Component | Selection |
| --- | --- |
| Image builder | Buildroot 2026.08.1, pinned by SHA-256 in `build.sh` |
| Kernel | Linux 6.18.63 long-term branch, pinned by kernel.org SHA-256 |
| C library | glibc for all x86_64 profiles |
| Init and commands | Planux C source in `src/` plus source-built GNU and Linux tools |
| Filesystems | Persistent ext4 root with `/data`, plus an EFI System Partition on UEFI images |

Planux 0.2 provides `sh`, `ls`, `cp`, `cat`, `mkdir`, `rm`, `pwd`, `echo`, `printf`, `touch`, `uname`, `sleep`, `true`, `false`, `suspend`, `hibernate`, `poweroff`, and `reboot`. `sh` supports basic quoting, `$NAME` expansion, pipelines, `<`, `>`, `>>`, `;`, script files, and the `cd`, `export`, `unset`, `exit`, and `help` builtins. It is an initial shell, not yet a complete POSIX `sh`: globbing, functions, loops, job control, and command substitution are still to be implemented. See `docs/planux-c-design.md`.

For colored output, use `echo -e '\033[31mred\033[0m'` or `printf '\033[32m%s\033[0m\n' green`. `ls` colors file types on an interactive terminal; use `ls --color=always` to retain colors when redirecting output, or `ls --color=never` to suppress them.

## Command compatibility

Both profiles build GNU coreutils, grep, sed, gawk and findutils from the
release sources pinned by Buildroot. The original Planux entry points remain
in `/bin`. Extended options for ls, cp, rm, cat, touch, sleep and printf use
the target's single-binary `/usr/bin/coreutils` with the original argument
vector. Shell builtins still take precedence; use `/bin/printf` to test the
external command. The host-only C tests do not need GNU dispatch enabled.

The desktop adds archive tools (including `7z` via p7zip's full `7za`),
editors, pagers, filesystem and network utilities. BIND supplies client
tools only, not a DNS service. Planux builds `xdg-open` and `xdg-mime` from
`src/xdg.c` against GIO. They open files and URIs, query file types and
default handlers, and set per-user defaults; they do not install MIME
definitions. The target Qt build provides native qmake and qtpaths, not
SDK wrappers referring to the builder's home directory.

Run `/bin/dash distro/tests/command-tools.sh` on a new desktop installation.
The build also checks the staged command paths before packaging. For an
isolated check of a staged directory, use
`sh distro/tests/command-tools.sh --check-root /path/to/target`.

## Build in WSL

Both builds need Python 3.11 or newer and Git. Initialize the C++ CLI and desktop sources with `git submodule update --init -- 3rdparty/plaagent`. Both profiles need read access to PlaAgent.

From PowerShell, run the host tests and build the command-line kernel and
ext4 filesystem with these commands.

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/tests/commands.sh
wsl.exe --exec bash /mnt/e/code/planux/distro/build.sh
```

Buildroot caches downloads and build output in `~/.cache/planux-dist` inside
WSL. The glibc builds use new cache directories named `output-c-glibc`,
`output-desktop-glibc*` and `output-uefi-glibc*`. Earlier build trees and
published images are left in place. The command-line build publishes `bzImage` and `rootfs.ext4` under
`release/0.2`, alongside `buildroot.config`, `components.json`, and
`SHA256SUMS`. The command-line system opens a local root shell on tty1.
Type `help` for the command list and `poweroff` to shut down.

## Desktop image

Initialize the pinned sources and build the desktop filesystem before
creating a bootable UEFI disk image.

```powershell
git submodule update --init --recursive -- 3rdparty/plaagent
git submodule update --init -- 3rdparty/placode 3rdparty/pladesk 3rdparty/plafox 3rdparty/plaos 3rdparty/placv 3rdparty/open-gpu-kernel-modules
wsl.exe --exec bash /mnt/e/code/planux/distro/build-desktop.sh
```

The desktop profile builds Qt 6.12.0 and the C++/QML shell from the
[pinned Plaos source](https://github.com/guderianXu/plaos). The image viewer uses
[PlaCV](https://github.com/guderianXu/placv) for TIFF windows and pyramid caches.
The desktop includes the CPU shared library, headers and CMake package for
`find_package(PlaCV CONFIG REQUIRED)` and `placv::placv`. The checkout needs
read access to the private PlaCV and Placode submodules. The default build
publishes to `release/desktop-nvidia-0.2`. The desktop uses native Plaos for
both login and the authenticated session. The UEFI builder still accepts
`--plaos` for scripts that request the explicit output name.

The desktop configuration defaults to GCC and G++ 15.3.0 for `cc` and
`c++`. It uses the matching Linux x86-64 Buildroot SDK drivers with the
installed system headers, libraries and binutils. It also ships CMake,
CTest, Ninja, Make, patch, pkg-config and Qt 6.12 development files.
Buildroot builds the target Qt tools alongside the host tools. After its
normal cleanup, the desktop profile restores the matching headers and
CMake packages from staging. The command-line profile stays unchanged.
To check a new desktop installation from the repository root, run

```sh
cmake -S distro/tests/qt-development -B "$HOME/planux-qt-check" -G Ninja
cmake --build "$HOME/planux-qt-check"
ctest --test-dir "$HOME/planux-qt-check" --output-on-failure
```

This checks native C++ compilation, moc, uic, rcc and Qt Widgets offscreen.
Run `python3 distro/tests/native-gcc.py` inside Planux to verify the C,
C++ and NVCC defaults without requiring GPU access. For CMake projects
previously configured with Clang, use a fresh build directory when switching.
It leaves the running desktop and system images untouched. The full system
builder still needs the separate Linux host prerequisites listed above.

The desktop account uses Bash for interactive terminals with Readline Tab
completion. System scripts keep Dash at `/bin/sh`. Plaos hosts the greeter.
If Vulkan fails before the first confirmed frame, Plaos retries once with
native software rendering.
An established session always returns to the login supervisor on exit.

The desktop terminal runs `ai` as a normal foreground command. Try
`ai 帮我查一下当前系统的CPU占用` or `ai 帮我找一下我做的游戏在哪个目录`.
Use `ai --new` to clear this pane's short conversation. For project tools and
approvals use `/agent` in the project directory or Ctrl+Shift+A. Plain commands
stay in Bash. Tab accepts the pale suffix, Right accepts a character, Ctrl+Right
accepts a word and Esc dismisses it. Enter submits only the typed line.
Ctrl+Shift+I opens AI settings for provider order, model, effort and completion.
See the [terminal integration notes](../3rdparty/plaos/linux-desktop/docs/terminal-assistant.md).

The desktop package builds CPU and Vulkan variants of llama.cpp and includes
the tested Qwen3.8 2B Q4_K_M weights. Install `glslc` on the build host, or
set `PLANUX_GLSLC` to its absolute executable path. The local build input is
`.private/terminal-ai/Qwen3.8-2B-Q4_K_M.gguf` in the Planux checkout, or the
absolute path supplied as `PLANUX_TERMINAL_GGUF`. The installer verifies the
SHA-256 digest before copying it. The private weights are excluded from Git.
A fresh checkout needs this build input. Installed machines need no model
download. The local server runs on demand on a per-user Unix socket. It uses
the AVX2 build when all online CPUs support the required instructions. Older
machines and systems with unavailable CPU flags use the baseline build.
The CPU path is the default and does not initialize Vulkan.
The build verifies the input and reads the weights back from the desktop image.
On Planux, run `bash distro/tests/terminal-ai-offline.sh` to check the installed
commands. An optional directory selects an extracted system root. The test
uses a disposable home and network namespace, loads the bundled weights,
and checks cold and concurrent requests, completion and history clearing.
On a machine with a supported GPU, add `--gpu` before the optional directory.
This exposes the graphics devices and read-only sysfs to the isolated test.
It also checks GPU startup, device selection, a missing GPU, CPU reuse and
idle GPU process exit.

### Shared AI inference

The terminal command and inline predictions use the same provider router as
`/usr/bin/planux-ai`. This is a one-shot JSON interface over standard I/O.
Clients share the per-user llama.cpp worker, not conversation history. The
router holds no project tools and starts no extra network listener. The
terminal owns its per-pane history, prefix checks and local observations.
PlaAgent project tasks and interactive approvals still use PlaAgent Core directly.

```sh
printf '%s\n' '{"prompt":"Explain chmod +x","provider":"local","effort":"none"}' | planux-ai
```

Send one UTF-8 object (up to 128 KiB, 1–16000 prompt characters) and close
stdin. Success returns `text` and `source`. Errors return `error` and exit 1.
The default `local` route uses the selected local backend followed by the
bundled model. To permit online inference, explicitly choose `auto` (PlaAgent
first) or `plaagent` (no fallback). Pinning `llama.cpp`, `ollama` or `strata`
also disables fallback. Effort accepts `none`, `low`, `medium` or `high`.
Ollama uses its own model settings.

Use the terminal AI settings to select the shared local backend. This writes
`[PlanuxAI]` in `$XDG_CONFIG_HOME/planux/ai.ini` (default `~/.config/planux/ai.ini`).
The default `backend=llama.cpp` needs no external service. Under
**终端 → AI 设置** (Ctrl+Shift+I), choose **仅本地**, **内置 Qwen3.8 2B**
and **内置模型推理设备** to run the next request on CPU or a specific GPU.
Other routing choices keep their normal provider priority. This setting only
controls the bundled model, including its inline predictions and fallback use.
Use `planux-ai --devices` to list compatible Vulkan adapters. The per-user
`inferenceDevice` value is `cpu` or `vulkan:` followed by the 32 lowercase
hexadecimal digits of the physical device UUID. Device numbers can change
across boots. A missing GPU produces an error and keeps the saved choice.
Select CPU explicitly to resume local inference without that device.
Requests already in flight finish on their original device. The GPU worker
exits after 45 idle seconds to release both the model and its driver context.

Optional
`backend=ollama` requires `ollamaModel` with an installed model name and
a running local server on port 11434. Optional `backend=strata` uses its
running model on port 8080. Both use `127.0.0.1/v1/chat/completions` on the
specified port without credentials, redirects or proxies. Only select a
trusted local service. Planux does not install or start these two providers.
Terminal-only settings remain in `terminal.ini`.

The [native Plaos session](../docs/plaos-native-session.md) runs its own
Wayland compositor on DRM through seatd. The compositor and Shell default
to Vulkan. Use `planux.render=software` to request raster rendering.
Connected displays extend horizontally by default (`planux.outputs=extend`).
Use `planux.outputs=mirror` for mirroring or `planux.gpu=card1` to select
a Vulkan renderer independently of the cards driving the displays. Cross-GPU
scanout requires compatible PRIME DMA-BUF import. Plaos watches DRM hotplug
events and reconfigures docked displays during the session. In extended mode,
use **System Settings → Displays** to drag monitors, choose the primary display
and adjust scale, rotation and refresh rate. VRR is opt-in on supported
outputs. Confirm the preview within 15 seconds to remember that monitor
combination across logins and dock changes. You can also edit
[`~/.config/planux/displays.json`](../docs/plaos-native-session.md#自定义排列).
Wayland applications see one output per connector, with logical geometry,
surface enter/leave events, fractional scale hints and viewporter support.
The Shell retains one logical desktop. Native Vulkan renders each monitor's
viewport at its own pixel size with a separate pair of scanout buffers,
frame deadlines, GPU fences and KMS page flips. A pending flip on one
monitor leaves the others free to submit. Each display has its own Qt Quick
scene graph and render control. The first scene handles input and window
management and passes its texture to its output worker. Each additional
worker records and submits its own scene, drawing directly to scanout unless
rotation or color processing needs an intermediate texture. Each additional
display keeps an incremental window model and coalesces changes until its
next frame. The shared GUI thread handles QML bindings and layout, yielding
between ready scenes. Each worker computes occlusion after synchronization
so the GUI can process input while the scene graph is traversed.
Outputs use distinct graphics queues where available and serialize host
submissions to any shared queue. Only a desktop screenshot requires
assembling the views. Software rendering keeps group flips.
If any output fails to present at startup, the configured recovery path runs.

The desktop starts with **潮汐 · 晨光**. Both coastal wallpapers are
available under **墙纸 → 自然景观**. A saved desktop selection takes
precedence. Login and the native Plaos lock use **潮汐 · 月色** from the
system directory. The lock preview follows a custom desktop
selection when one is available.

Press **Super+L** or use the desktop menu to lock. By default the native
session turns the displays off after five seconds of inactivity while locked.
Move the mouse or press a key to wake the lock screen. The wake key is
consumed. Enter your login password to resume the same desktop. In Lock Screen
settings you can change the delay or enable automatic locking (off by default).
Display power management does not request system sleep or stop applications.
Unsupported displays stay on with the session locked.

The native session checks
the lock framebuffer on every configured display before sleep. It requires
fresh PAM authentication after wake. Physical multi-GPU scanout, suspend
and resume still need hardware testing.

Open **Lock Screen Preview** from the desktop application list to see
the lock screen layout and simulated feedback.

## Boot the desktop on x86-64 UEFI hardware

Build the desktop image once, then build the UEFI disk image:

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/build-uefi.sh
```

The result is `release/uefi-nvidia-0.2/planux-uefi-nvidia-x86_64.img`. Write the entire
image to a dedicated USB drive large enough for the entire file (16 GB
recommended for the standard image) using a raw image writer,
then select that drive's UEFI entry from the firmware boot menu. Writing
the image replaces the drive's contents. The firmware must allow the
unsigned EFI executable.

The EFI System Partition contains the Linux EFI stub. The kernel finds
the ext4 root partition by GPT partition UUID. It includes USB mass
storage, NVMe, AHCI, the firmware framebuffer and Intel, AMD and NVIDIA
DRM drivers. NVIDIA hardware uses the official driver only.
On the first Plaos launch, the Moonveil splash runs alongside
device discovery. It puts the active tty1 in graphics mode, paints the full
background on each compatible 32-bit framebuffer and refreshes it after
display changes. The launcher stops it and restores text mode before the Plaos login
compositor starts, even if the intro is still playing. A missing framebuffer skips the
artwork. Device discovery logs go to `/run/planux-boot.log` and the login
compositor writes to `/run/plaos-greeter.log`.
To check the animation without building an image, run
`bash distro/tests/boot-splash.sh` from the repository root on a Linux host
with Qt 6 SVG. An optional output directory receives six seconds of preview frames.

### Install or try Planux

Plaos installation media open a graphical welcome screen. The
desktop uses Asia/Shanghai (UTC+08:00) and the existing language and keyboard
defaults. **试用 Planux** opens a temporary desktop. The home directory and
`/tmp` are held in memory. Log out to return to the installer. Save work to
another device before logging out. The USB system itself remains writable.
New desktop images reserve 2% of their ext4 blocks for root (about 159 MiB
on the standard UEFI root). This keeps space available to normal users with
the bundled model and GPU runtime. An in-place system upgrade does not
change the block reserve on the installed disk.

Choose **安装 Planux** to list idle internal disks. The source disk, USB,
removable, read-only and active devices are excluded. Back up important
files first. Verify the model, capacity, serial number and partition list.

Select a disk to see each partition's device name, format, label, size and
purpose. The installer checks NTFS, ext2/3/4, XFS and Btrfs read-only for
Windows or Linux system files. It displays the Linux distribution when
available. EFI, Microsoft reserved, recovery and swap partitions are labeled
separately. Encrypted volumes stay locked and logical volumes are not
activated. An unrecognized volume may still contain an installed system.
The review screen lists the detected systems affected by the selected plan.

- **与现有系统共存** uses the largest continuous area of unallocated GPT
  space, at least 12.5 GiB. Existing partitions keep their sizes. Free
  space inside a filesystem does not count.
- **自定义分区** lets you choose a free area and a whole number of GiB for
  the ext4 root (minimum 12 GiB). Remaining space stays unallocated.
  On GPT disks, select **删除** next to one or more partitions to preview
  the resulting free space. Use **撤销** to undo a selection. Adjacent
  free regions merge automatically. Check the listed partitions before
  confirming **删除并安装**. This permanently removes those partitions
  and their data. Removing a shared EFI partition can prevent other
  systems from booting.
  On a disk without recognized partitions or filesystem signatures this
  creates a new GPT and can destroy existing data.
- **清空整块磁盘** replaces the partition table and uses the disk for Planux.
  All existing partitions on the selected disk will be lost.

Review the plan, check the acknowledgement and enter the exact device name
shown, such as `nvme0n1`. Installation creates a separate 512 MiB FAT32 EFI
partition and an ext4 root. It leaves existing EFI files alone in coexistence
mode. The firmware must support writable UEFI boot variables. The installer
registers the rEFInd menu on the new Planux EFI partition as the first boot
entry. The installed system does not use the USB swap partition or configure
hibernation.

On each installed boot, the menu scans internal disks for Windows Boot
Manager and other EFI loaders, including Linux boot managers. Use the arrow
keys and Enter to select an entry. After eight seconds it starts Planux
using the installed root partition's UUID. Mouse input and the **UEFI Firmware
Settings (BIOS)** shortcut depend on firmware support. The USB continues to
boot directly into the installer. Earlier installations keep their original
boot entry until their EFI partition and entry are updated.

The installation and login screens draw their own pointer in the fullscreen
Qt view, independent of the hardware cursor plane and desktop theme.

After completion, restart and remove the USB drive when the display goes
dark. Set the local username and password on first boot from the internal
disk. Ending a desktop session returns to the greeter.

Run `bash distro/tests/greeter.sh`, `bash distro/tests/greeter-seat.sh` and
`bash distro/tests/desktop-login.sh`
to exercise the UI, synthetic partition plans, confirmation protocol and
trial handoff without building an image or writing to a disk device.
The greeter CMake option `-DPLANUX_TEST_GREETER=ON` also enables a CTest
that renders all three pages in an isolated Plaos login compositor and
checks keyboard input against a simulated authentication broker.

For a local image with private UI resources, place the owner's ZIP under
`desktop-source/releases/private-ui-assets-27.0.1-26A434/`. The UEFI
builder verifies its SHA-256 before installing it under `/data/.planux-ui-assets`.
Without this option the desktop uses the project's Linux resources.

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/build-uefi.sh --private-assets
```

The private image is written to
`release/uefi-private-nvidia-0.2/planux-uefi-private-nvidia-x86_64.img`.
Keep it with the other owner-only resources.

### Apple wallpaper gallery

Open Settings → Wallpaper to load Apple's aerial and classic DesktopPicture
catalogs. The Shell reads the existing local index at startup. Network setup
starts only when the page is visible and the catalog is incomplete. Navigation
away stops catalog work when the last viewer leaves. Reopen the page or use
Retry to resume. Local pictures and the photo picker work offline.

The desktop stores the index, Apple root certificate, previews and selected
media in `$XDG_DATA_HOME/Plaos/Plaos Desktop/apple-wallpaper-gallery/`
(`XDG_DATA_HOME` defaults to `~/.local/share`). Keep these private to the
user and out of Git and system images. Aerial previews are downloaded in
batches. Movies and classic HEIC archives are downloaded on selection.
Apple's classic catalog has no separate preview URLs, so these cards show
their names until the first selection generates local previews. Plaos reads
the HEIC appearance indices with libheif and renders the stills with vips.
Some movies are hundreds of megabytes.

For optional offline staging of the aerial catalog, run this on a development
host with Python 3.10+ and curl from the repository root.

```sh
python3 distro/tools/prepare-apple-wallpapers.py "$HOME/.cache/planux-dist/apple-wallpaper-gallery"
```

Copy the result to the user directory above before starting Plaos, keeping
any existing `media/` directory. The Shell adds missing classic entries on
the next online visit.

### Plaos laptop sessions

Use the shared desktop filesystem. On first boot choose a local username,
enter a nonempty password and confirm it. Passwords can use up to 511 UTF-8
bytes, matching the native lock screen. The username
starts with a lowercase ASCII letter and may contain lowercase ASCII letters,
digits, underscores and hyphens, up to 32 characters. You can keep `planux`.
The login name changes while the UID, primary group and `/home/planux` stay
the same. Existing accounts with a password go directly to the login screen.
Use that password for later logins and to unlock the desktop. The menu bar
shows kernel battery status and exposes Wi-Fi, power profiles, and session
actions when the corresponding device or service is available.

Run `bash distro/tests/greeter.sh` on a Linux Qt host for the form and
login protocol tests. `bash distro/tests/greeter-account.sh` exercises
user renaming and PAM in private Linux namespaces with disposable accounts.
It requires unprivileged user namespaces, shadow-utils and Linux-PAM.

Plaos confirms that every active output has presented a lock frame before
the power daemon sleeps. The compositor keeps the session covered until
the sleep request ends. `doctor` reports the active renderer and the last
sleep transition. Physical lid wake and external-display behavior depend
on the notebook and its firmware.

Set `PLANUX_UEFI_SWAP_MIB` for the default Plaos session to add a dedicated
swap partition for disk hibernation. Choose enough space for the saved
session. The hibernation variant has a separate output name and requires a
USB drive that fits the expanded image.

### Desktop rendering

With `PLANUX_UEFI_RENDERER=auto`, Plaos prefers a GPU with a
connected display and an accessible render node. It ignores disconnected
cards. When several cards drive displays, the compositor manages routing.
The compositor checks Vulkan support on the actual device. Planux includes
NVIDIA's official Vulkan driver and Mesa RADV for AMD. For Intel, set
`PLANUX_DESKTOP_INTEL_IRIS=1` on both desktop and UEFI build commands
to include Crocus, Iris and ANV.

The login compositor and lock UI use software rendering. After authentication,
Plaos checks both compositor presentation and the Shell's first frame. A
Vulkan startup failure triggers a native software retry. Set
`PLANUX_UEFI_RENDERER=gpu` to request acceleration explicitly or
`PLANUX_UEFI_RENDERER=software` for recovery. The desktop accepts `auto`, `gpu` or `software` in `/etc/planux-renderer`. A kernel option
such as `planux.render=software` takes priority. Use `doctor` to see the
selected compositor and Shell backends and the last fallback reason.

### NVIDIA graphics

The desktop and UEFI builds use the [NVIDIA 621.73.03 Vulkan
developer beta](https://developer.nvidia.com/vulkan-driver). The UEFI builder
compiles the [pinned Planux driver](../3rdparty/open-gpu-kernel-modules)
for its own kernel and checks the version, firmware list and dependency
index. This fork tracks [NVIDIA 621.73.03](https://github.com/NVIDIA/open-gpu-kernel-modules/tree/621.73.03)
with the hibernation callback fix. For existing checkouts, run
`git submodule sync -- 3rdparty/open-gpu-kernel-modules` before updating the submodule.
The desktop package verifies the matching x86-64 installer by SHA-256
and extracts it without running NVIDIA's installer on the host. The GSP
firmware, microcode and proprietary userspace are covered by the vendor
license installed under `/usr/share/licenses/planux-nvidia`. Buildroot
excludes the archive from source redistribution.

Desktop and UEFI releases retain the `-nvidia` suffix. GLVND dispatches
EGL and GLX between Mesa and NVIDIA. The package also installs the NVIDIA GBM and Wayland integration,
Vulkan ICD, NVML, `nvidia-smi` and CUDA driver libraries.

The desktop includes CUDA Toolkit 13.5.1 with the runtime, NVRTC,
NVJitLink, cuBLAS, CUPTI and NVIDIA development tools. NVCC uses
`/usr/bin/g++` by default. Set `NVCC_CCBIN=/usr/local/cuda/host/bin/clang++`
to select the bundled Clang toolchain, or pass `-ccbin` per invocation.
The toolkit is under `/usr/local/cuda`. `nvcc` is on the default
PATH and applications can load the CUDA libraries from the system library
path. The desktop uses Dash for `/bin/sh` so the POSIX shell commands
launched by `nvcc` work. The desktop session and login shells set
`CUDA_HOME` and `CUDA_PATH`. The following checks show the compiler
version and whether the driver sees your GPU.

```sh
nvcc --version
nvidia-smi
```

cuDNN and machine learning frameworks are separate packages.

Before udev coldplug, Planux tries the official modules on NVIDIA display
controllers. The open modules target supported Turing and newer GPUs.
If the driver cannot bind a card, Planux reports the failure and continues
desktop startup without loading another NVIDIA driver. A working Intel or
AMD GPU can still drive the display. Software rendering requires a usable
display device, such as the firmware framebuffer. The UEFI build uses the
versioned GSP firmware from the official package and requires `modinfo`
on the build host.

On the target, run `nvidia-smi` to verify communication with the official
driver.
Run `vulkaninfo --summary` to check the Vulkan driver and devices.
A Vulkan device listing alone does not identify the GPU
driving the desktop.

Run `bash distro/tests/desktop-policy.sh` to verify session selection,
shared paths and cache invalidation without building an image.
Run `bash distro/tests/nvidia.sh` for the Buildroot configurations and
native display selection tests. The latter also run separately with
`bash distro/tests/desktop-renderers.sh`. `bash distro/tests/nvidia-startup.sh` simulates PCI binding
and driver initialization failures. With the official archive in the Buildroot download cache,
`bash distro/tests/nvidia-userspace.sh` verifies firmware and loads the
vendor libraries on a glibc host with X11, Wayland, DRM and GBM libraries.
`bash distro/tests/nvidia-open-modules.sh` uses a prepared Planux UEFI
kernel and desktop toolchain to check the modules and their kmod index.
Add `--worktree` for local driver development. This compiles tracked
files from the NVIDIA checkout, checks the PM capability on the staged
module and runs the real notifier and PCI PM callbacks against synthetic
devices in userspace. The same test can run on a completed build with
`bash distro/tests/nvidia-pm.sh <kernel-output> <module-build> <cross-prefix>`.
Release builds still use the parent repository's pinned submodule revision.
These tests use temporary directories and never build images or load kernel modules.

### Built-in desktop applications

The native Plaos compositor runs the project's own text-input-v3 adapter
and `plaos-desktop-ime-engine` with librime and the Simplified Pinyin schema.
The top bar shows 拼音 or ABC. Both the input menu and the configured
shortcut (Ctrl+Space or Caps Lock by default) select the active input source.
ABC releases the Rime sessions and passes physical keys through. Selecting
Pinyin starts a fresh session. The user dictionary lives in
`~/.local/share/plaos-linux/ime/rime`.

The desktop follows the [Planux and Plaos window and menu convention](../docs/desktop-conventions.md).

PlaAgent CLI is included in both the command-line and desktop images. Plafox
and plaverge are included in the desktop and UEFI images. The pinned
versions are Plafox 153.8.0 and plaverge based on Clash Verge Rev 2.5.10.

Both profiles include Git and GitHub CLI (`gh`). The system installs the
official Linux amd64 release in `/usr/bin/gh`. Run `gh --version` to
check the installation and `gh auth login` to connect your own account.

Run `btop` in a terminal on either the command-line or desktop system to
monitor CPU, memory, disks, network activity, processes and supported
GPUs. The desktop also includes `nvitop` for GPU
utilization, VRAM and per-process activity. Its GPU data requires a
working NVIDIA driver and NVML. Use `nvidia-smi` to check the driver.

Open **Placode** from the application launcher or run `placode .` to edit the
current directory. The desktop build uses the [Placode source](https://github.com/guderianXu/placode)
pinned at `3rdparty/placode`, including Simplified Chinese and file icons.
The default Qt Quick application shares PlaAgent's Qt WebEngine libraries and
uses its own Node 24 service. Set PLANUX_WEBENGINE_HEADERS to the Qt WebEngine
6.140.1 SDK include directory containing QtWebEngineCore and QtWebEngineQuick
if they are absent from the staging sysroot. Existing Electron profiles remain intact.
The Linux x86-64 build host needs Python 3, a C++ compiler, pkg-config and
development headers for X11, libxkbfile, libsecret and Kerberos.

Open **PlaDesk** from the application launcher or run `pladesk`. The
[pinned client](../3rdparty/pladesk/) connects to an authorized Windows
or Linux desktop with RDP enabled. Enter the host and port separately
(default 3389), or use `192.168.1.10:3390` or `[2001:db8::10]:3390`.
Use the remote account and verify the certificate fingerprint with the
host owner before accepting it. Press Ctrl+Alt+Shift to release keyboard
capture. Saving passwords requires an unlocked Secret Service or KWallet.
The Planux launcher starts only the RDP client. It does not start an Agent
or open a listening port.

Open **Plafox** from the application launcher or run `plafox`. Plafox
is the desktop default for web links and HTML files. The private [Plafox repository](https://github.com/guderianXu/plafox)
is checked out as the [`3rdparty/plafox`](../3rdparty/plafox/) submodule.
The desktop build takes a snapshot of
the local Plafox working tree, including uncommitted edits, and compiles it
against the selected desktop sysroot. See the [Plafox development guide](docs/plafox-development.md)
for the import baseline and source checks. The
Linux build host needs GCC/G++, GNU ld and the libclang development
library from LLVM 20, plus Python 3.12, `cbindgen` 0.29.4 or newer, and Node.js. Set
`PLANUX_PLAFOX_PYTHON` for a different Python 3.12 location,
`PLANUX_PLAFOX_LLVM_DIR` if LLVM
is installed outside `/usr/lib/llvm-20`, and `PLANUX_PLAFOX_TOOLS_PATH` for
other locations of Node or cbindgen. Buildroot provides Rust, NASM, target
libraries and target GCC/G++. Rust bindgen uses libclang to parse headers.
Plafox requires Clang for WASI, so this GCC build disables the extra
WebAssembly sandbox for Graphite, Ogg, Hunspell, Expat, WOFF2 and SoundTouch.
These libraries run as native code with reduced isolation.
The browser receives updates through Planux
image builds. Right-click Plafox in the Dock to open a new window.

Use the Dock menu to select a specific window or restore a minimized window.
Run `bash distro/tests/dock-windows.sh` to check application identity, window
snapshots, idle settings and process exit tracking offscreen. It needs
CMake, Ninja, a C++20 compiler, pkg-config and development files for
GIO, X11, Wayland and Qt 6.4+ (Quick, Network, Test and Wayland support),
Qt Quick QML modules and the SVG image plugin. It leaves system images untouched.

Planux builds [PlaAgent CLI](docs/plaagent-development.md) from C++20 and Qt. `plaagent-cli` runs the native core. Configure a provider using the [core guide](../3rdparty/plaagent/plaagent-core/README.md).

### Standalone PlaAgent DEB (Ubuntu 26.04 amd64)

With the repository's Ubuntu amd64 SDK prepared under `deps/` (`env.sh`,
Qt 6.12 including Wayland Compositor, matching Qt Core built with `-DFEATURE_icu=ON
-DFEATURE_zstd=ON` and `tools/` sysroot), use Ubuntu 26.04 amd64 apt sources with
universe enabled. For the desktop browser, place the two pinned wheels from
`package/planux-webengine/planux-webengine.mk` in `deps/downloads/planux-webengine/`.
The packager checks their hashes and installs only the native modules and resources
under `lib/plaagent/webengine`, next to the application's `libexec`. The desktop
browser is independent of the computer-use guest's apt-managed Qt ABI.
Run `bash distro/tools/plaagent-web-sdk` once to populate `deps/webqt` if missing,
then `bash distro/tools/plaagent-deb` at the repository root.
This builds the desktop and bundled Core, not a system image. It replaces
`deps/plaagent-amd64.deb` only after unpacking the new package, checking the
private runtime and testing `$computer-use` registration, Notes and the built-in
WebPane on a private headless Wayland display. The WebPane check resolves apt
libraries from the extracted SDK and follows a link on a loopback HTTP server. The current SDK requires glibc 2.43; do not install
this build on Ubuntu 24.04 or lower the dependency without rebuilding the SDK.

On the destination machine, fully exit an older PlaAgent, then run
`sudo apt install ./plaagent-amd64.deb` from the download directory. Start
PlaAgent in a Wayland session, configure a vision and tool capable model and
try `$computer-use 打开临时便笺，输入你好并截图`. Approve the preview locally.
If desktop control was previously disabled, re-enable it in Settings. The
package includes the WebPane guest. Apt installs its Qt WebEngine runtime
separately, so the DEB alone is not an offline installer. Try
`$computer-use 用内置网页打开 https://example.org 并截图`. This uses a fresh
in-memory profile, not the existing chat tabs or the default browser. Firefox
is optional. The guest can read text, inspect visible controls and manage tabs.
WebPane supports bounded navigation waits, clicks and ordinary field fills by fresh element ID.
The package checks use `dbus-run-session` and the host test interpreter's
`python3-dbus` to verify preview ownership and control epochs on a private bus.
They also exercise sealed shared-memory frames with the unpacked Qt runtime,
legacy PNG reads and a drag-selection/delete in the isolated Notes guest.
On the target desktop check that the **电脑操作** tab appears only in the originating
chat and collapsing it leaves the guest running. Check the AI pointer, **接管**,
click-to-focus, wheel and keyboard in the scaled picture, and drag-select text.
A drag is sent on release. Test cancellation with Esc and the edge of the
picture, **独立窗口** for continuous input and **交还** to resume AI control.
In Notes and WebPane, focus a guest field and compose Chinese in the local field
below the preview. Check that candidate selection and **粘贴** do not submit,
**插入** delivers once, and switching chats discards unsent text. Use ordinary
text only. Test the session IME separately from the package checks, which use
an isolated Qt clipboard and verify Unicode commits via text-input-v3, not a
real desktop input method.


### plaagent desktop client

The desktop and web client live in the private [PlaAgent repository](https://github.com/guderianXu/plaagent).
Cloning the submodule requires access to that repository. The desktop build exports
the commit pinned in the Planux index. Push changes to PlaAgent first, then stage
the updated gitlink with `git add -- 3rdparty/plaagent` in Planux. The desktop and CLI use the same snapshot.

Launch **plaagent** from the application launcher or run `plaagent`.
For a WSLg session, launch it from PowerShell with
`wsl.exe -d planux_os -u planux --cd ~ --exec /usr/bin/plaagent`.
The desktop entry and command both launch through `planux-qt-run`. On Wayland,
automatic selection tries Vulkan, then OpenGL/EGL, then software rendering.
Run `PLANUX_QT_TRACE=1 plaagent` to inspect the selected backend and GPU.
The standalone `--web` service skips display and graphics probes.

PlaAgent loads the private Qt WebEngine runtime from
`/usr/lib/plaagent-webengine` for HTTP(S) tabs, diagrams and document previews.
Each conversation has an in-memory browser profile. Right-click a link to use
the external browser. WebKitGTK is not a desktop build dependency.

When updating Qt, match the WebEngine and add-on modules to the system Qt
version and update both archive hashes in `package/planux-webengine`.
Build the native `browser-vulkan-check` target and run
`bash tests/planux-vulkan-browser.sh /path/to/browser-vulkan-check` from the
PlaAgent checkout in an isolated Wayland workspace. The check uses local
pages and verifies Chromium's Vulkan output, texture import, painted pixels,
tab switching, the link menu and background freezing.

This is a Planux Qt Quick client for the local `plaagent-cli app-server`. It shares
the CLI account and local conversation history. Press **Ctrl+,** to open
settings. Use **Esc** to return from a form or go back to the conversation.
The current draft stays in place. In **设置 → 账户与登录**
use device login with the ChatGPT Responses endpoint or an API key for the configured provider.
Select a project with **Ctrl+O** or click the folder name in the composer.
The adjacent arrow lists recent projects and PlaAgent Cloud. In a Plaos session,
project selection, image attachments and TLS files use Finder
through the system FileChooser portal. Other desktops use their native Qt
dialog support. Start a conversation with **Ctrl+N** and send with **Enter**.
**Shift+Enter** inserts a newline. **Ctrl+.** interrupts a turn.
**Ctrl+K** searches the 60 most recently updated conversations. The client
handles one active turn at a time. Command and file approvals apply once.

Both the desktop and web composer accept pasted screenshots (**Ctrl+V**),
dropped images and multiple files selected with **+**. On mobile, the web
camera button requests a photo from the device. Tap a thumbnail to zoom
or browse, or use **×** to remove it before sending. Text is optional.
Use a model that accepts image input. Each message can contain up to eight
PNG, JPEG or WebP images totaling 16 MiB, with at most 50 megapixels and
16,384 pixels per side per image. WebP is converted to PNG and the size
limit also applies after conversion. The browser keeps drafts in memory
and uploads photos only on send. Sent images become part of PlaAgent history.

**桌面控制** starts enabled when the local `plaos` MCP server and Wayland
are available. plaagent and `plaagent-computer` automatically approve
the Plaos tools for temporary Plafox and Notes workspaces. Command and
file approvals are unchanged. Select **关闭控制** to turn it off in the
desktop client. The client remembers this choice until you select **启用控制**.
Switching restarts the connection and closes temporary workspaces.
Neither launcher writes to your PlaAgent configuration.

Run `bash distro/tests/plaagent-desktop.sh` for a host-only UI test with an
offline JSON-RPC peer. It needs Qt 6.4+ development files, Qt Quick Controls,
Dialogs, Shapes, the SVG image plugin, CMake, a C++17 compiler, Python 3,
Xvfb, xauth and xdotool. No account or model access is needed.

#### Models and cloud workspaces

Use **设置 → 模型服务** to add OpenAI, DeepSeek, Ollama or another
Responses API provider. Enter the base URL and a comma-separated list
of model IDs. The server must implement streaming `POST /responses` and
the tool features your tasks need. HTTP is accepted only on loopback.
Ollama usually uses `http://127.0.0.1:11434/v1` and needs a model already
installed on that host. DeepSeek uses `https://api.deepseek.com`.
Adding OpenAI here keeps the CLI's ChatGPT login active alongside an API key.
Keys are stored in plaintext in the user's private file
`~/.plaagent/providers.json` (or `$PLAAGENT_HOME/providers.json` when configured).
The browser never receives this file. Use trusted services
only, as PlaAgent can send project context and tool results to the selected provider.
Changing providers starts a separate conversation. Reopening an existing
conversation restores its provider and model.

**PlaAgent Cloud** in the folder menu opens the hosted workspace selector.
In a terminal use `plaagent-cli --cloud` or `plaagent-cli --cloud --env ENV_ID`. This
CLI release does not offer the same switch for the local app-server.
Hosted tasks have their own environment and history.

#### Independent web client

In **设置 → 网页访问**, choose a port from 1024 to 65535 and start the
service. The default is loopback on port 8765. Copy the access code into the
browser sign-in screen. Closing the native window leaves the service running.
Reopen settings to stop it and invalidate the code. Web access is off by default
and does not restart automatically when the host shuts down.

For a terminal-only session, run `plaagent --web 8765`. It prints the
access code on an interactive terminal. For remote access, use an encrypted
tunnel to the loopback listener, or select **网络 · HTTPS** and provide a
PEM certificate chain and matching unencrypted private key. The equivalent
command is `plaagent --web 8765 /path/fullchain.pem /path/privkey.pem`.
This mode listens on all IPv4 interfaces. Use a hostname covered by the
certificate and restrict access to trusted networks. The application does
not change firewall rules or WSL port forwarding.

Each host user has one web service. Anyone with the code can read the
user's visible conversations, work in host folders, and approve commands.
Web tabs share the web selection. The native window and web service have
separate selections, drafts and app-server processes. Both use the same
user's local history and refresh the last 60 conversations while idle.
Open a conversation again to read changes from the other client. A per-thread
lock prevents simultaneous turns in the same conversation. The web service
does not require Wayland and leaves Plaos desktop control off. Restart the
web service after switching the CLI account.

Run `python3 3rdparty/plaagent/tests/plaagent-web.py` inside Planux to exercise web
authentication, local model routing and bidirectional history with an isolated
profile and loopback Responses API fixture.

### Plaos Computer Use skill

The desktop package installs [`$computer-use`](package/planux-desktop-preview/computer/skills/computer-use/SKILL.md)
in `/etc/plaagent/skills` for all users. With desktop control enabled in Planux
PlaAgent or the CLI, ask for a task in a background workspace, or mention
`$computer-use` explicitly. The desktop client checks the system skill
for the selected project and attaches its path to explicit mentions when enabled.
Open **桌面控制** to check both the skill and the MCP tools. Use **刷新** after
updating the installed skill.

From a Wayland desktop terminal, run `plaagent-computer` to start PlaAgent with
the [Plaos workspace tools](package/planux-desktop-preview/computer/README.md)
enabled for that invocation. Try asking it to open a temporary Plafox
workspace and show the list at `about:about`, or to type into a temporary
note. Click the preview to take
over, then use **交还 AI** to resume. **暂停** blocks new input and screenshots.
**结束** discards the session. The ordinary `plaagent-cli` command is unchanged.

Each workspace uses a private Wayland compositor, clipboard and input seat.
It cannot take control of an existing host window through these tools. Guest
screenshots may go to the model. The application runs with the desktop
user's filesystem and network permissions. Use non-sensitive test data.

Open **plaverge** from the application launcher or run `plaverge`.
The C++/Qt Quick client in `distro/src/plaverge` uses yaml-cpp and the shared
Plaos application menu. Planux installs only the stable Mihomo core and its
data from the pinned upstream deb. Planux manages updates.

Paste an HTTPS subscription or import a local YAML with inline `proxies`.
Mihomo validates the generated configuration before switching. Settings can
import legacy Clash Verge subscriptions and compatible local profiles from
the current user's old data directory without changing the originals. Duplicate
entries, scripts and provider-only local files are skipped. The import does
not transfer external controllers or proxy settings.

While the core runs, the active remote profile refreshes daily by default.
Change its interval or disable refresh in Settings. A failed scheduled
download can retry after five minutes. To proxy traffic, use HTTP or SOCKS
at `127.0.0.1:7897`, enable TUN when supported, or enable system
proxy after startup. The latter applies to clients that honor the session's
GSettings proxy preferences on Planux or Internet Settings on Windows.
PlaVerge restores its changes on stop or exit and attempts recovery on
the next launch following an interruption.

By default, closing a running window leaves the core active. Launch plaverge
again to bring back the window. Use Stop and Quit in Settings to end the
session, or turn off background operation there.

On desktops with a status notifier host, click the flower to bring back the
window. Its context menu controls the core, proxy mode, system proxy, TUN
and manual node selection. The quick menu shows up to 100 node entries.
Use the full window to search larger lists. Hiding or minimizing the window
stops connection sampling and cancels latency probes. Subscription refreshes
use a separate timer set to the next deadline.

After an unexpected core failure, plaverge revalidates the last committed
profile and retries after 1, 2 and 4 seconds. The budget resets after a
minute of continuous operation. Cancel recovery from the home page or the
flower menu. An explicit stop or an uncertain configuration switch does
not trigger recovery. The system proxy is released while the core is down
and reclaimed only if its settings have not changed since release.

Set `PLANUX_PLAVERGE_SUBSCRIPTION_FILE` at image build time to override
`.private/plaverge.url`. Set it to an empty string for shareable images.
A private image contains the subscription URL in `/etc/plaverge/subscription.url`;
keep images, user profiles and subscription URLs private.

At login the supervisor runs `plaverge-tun --prepare`. It grants
`CAP_NET_ADMIN` only to `/usr/bin/verge-mihomo`, owned by root and restricted
to the planux group. The GUI runs without this capability. Run
`/usr/libexec/plaverge-tun --check` as the desktop user to check the device
and file permissions. Kernels without TUN retain HTTP/SOCKS support.

### Local subscription proxy

To configure a local proxy for the system shell, place an executable
`mihomo` and a private `subscription.url` file in `/data/.planux-proxy`.
Init checks that directory at boot. It starts the listener on
`127.0.0.1:17890` and sets the shell's HTTP and HTTPS proxy when ready.
The release image contains no subscription.

## SSH and Git

The installed desktop runs OpenSSH on TCP port 22 when the build has a
client key. Place one Ed25519 **public** key in the ignored file
`.private/planux-ssh.pub` at the repository root, or set
`PLANUX_SSH_PUBLIC_KEY_FILE` to its path. Anyone with the corresponding
private key can sign in to systems made from this build. For distribution
set `PLANUX_SSH_PUBLIC_KEY_FILE=` to remove cached authorization and keep
the listener off. Never copy a client private key into the build.

The service skips installer and trial sessions. It starts when initial
account setup succeeds, then at the login screen on subsequent boots.
The server generates its Ed25519 host key locally. Verify the fingerprint
with `ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub` on the laptop.
From a private IPv4 network, use `ssh username@address` with the desktop
login name. Password and root logins are disabled. The log is in
`/run/planux-sshd.log`. Removing `/etc/ssh/planux_authorized_keys`
revokes the key for new logins and prevents startup on the next boot.

The image includes the OpenSSH client (`ssh`, `scp`, `sftp`, and
`ssh-keygen`) and Git with SSH and HTTPS transport. Connect to a network before
using remote repositories.

```sh
ssh-keygen -t ed25519
ssh researcher@workstation.example.org
git clone https://example.org/team/project.git
```

The local root shell uses `/data` as its home. The Plaos desktop user
uses `/home/planux`. Keep SSH keys in the account's `~/.ssh` directory
and register the public key with the destination account. Use `git commit -m 'message'` for
terminal commits. Git workflows that run shell scripts still depend on
the capabilities of the shell or interpreter used by those scripts.

## Ethernet and Wi-Fi

On desktop boots, Planux waits for udev to name the interfaces, then starts
IPv4 DHCP in the background on each physical Ethernet port. A cable may
be plugged in later. Wi-Fi stays under the separate wireless controller.
The RTL8111H uses the r8169 and Realtek PHY modules. Intel AX201 systems
using the SO/HR pairing need iwlwifi-so-a0-hr-b0-89.ucode in addition to
the Qu/QuZ firmware. The native Network pane reads interface and route
state directly. It does not require NetworkManager.

The x86-64 kernel includes `cfg80211`, `mac80211`, and `rfkill`.
The image carries PCIe driver modules for selected Intel (iwlwifi with
MVM and MLD), Realtek (rtw88 and rtw89), MediaTek (MT7921 and MT7925),
and Qualcomm Atheros (ath10k, ath11k, and ath12k) adapters, along with
selected firmware and the signed wireless regulatory database.
At boot Planux asks `modprobe` to match drivers to PCI Ethernet and wireless devices.

```sh
wifi devices
wifi scan
wifi connect 'My Wi-Fi'
wifi status
wifi disconnect
```

`wifi connect` prompts for a WPA2 Personal password without echoing it.
Add `--wpa3` for a WPA3 Personal network or `--open` for an open network.
If more than one radio is present, select it with `wifi -i wlan0 scan`
or `wifi -i wlan0 connect 'My Wi-Fi'`. Once associated, the client requests
an IPv4 address, gateway, and DNS over DHCP. Installed systems save authenticated WPA2 and WPA3 profiles in
`/etc/planux-wifi` with root-only access. WPA2 stores the derived PSK. WPA3
requires a recoverable SAE secret. On graphical boots, the desktop launcher
starts Wi-Fi after udev has assigned the interface names, before login.
On console-only boots, PID 1 starts the worker directly. DHCP stays active
in the background while the access point is out of range. Check
`/run/planux-wifi-boot.log` as root for the graphical boot interface name.
Open networks and installer sessions
do not save credentials. Disconnecting leaves saved profiles intact.

## System diagnostics

Run `doctor` from the Planux shell to list network interfaces, their link
states and drivers, and PCI network controllers even when they have no
driver bound. The report shows the kernel's available sleep states, the
selected suspend mode in brackets, and whether Planux has active swap
on the configured resume device.

The CPU report lists Intel performance and efficiency core IDs when exposed
by the kernel, the active CPU idle driver, and each frequency policy's
driver, governor, and energy-performance preference (EPP). It also shows
the AMD preferred-core ranking when available.

The kernel enables idle tick suppression and includes the `intel_idle`
driver for supported Intel processors.

`Last wake IRQ` shows the first wakeup interrupt the kernel recorded
during the latest suspend and resume cycle, with handler names when
available. A shared IRQ can list multiple handlers. The report is read-only.

For a memory suspend in `s2idle`, `Last sleep transition` also shows
the increase in the kernel's hardware sleep counter when it exposes a
nonzero range. A long suspended interval with zero reported hardware
sleep warrants investigation. Neither figure measures watts. Compare
meter readings with a full battery and the same peripherals, or use the
battery drop over a longer unplugged cycle. Missing or reset counters
are omitted. PCI bridge and USB4 host driver names can be matched to
firmware paths in ACPI low-power idle diagnostics. Their displayed D-state
is sampled while running and does not establish the state during suspend.

The UEFI kernel includes PCIe port services, native hotplug and the USB4
host driver. This gives the kernel suspend callbacks for the bridges and
host controller that the FX507VV firmware expects to reach D3hot or lower.
Keep firmware ASPM policy and device authorization intact. Intel DMA and
interrupt remapping are enabled where the platform supports them.

### Idle performance baseline

Run `planux-bench idle 60 > before.txt` in a writable directory after the
session settles. Repeat under the same conditions after a change and run
`planux-bench compare before.txt after.txt`. The tool samples Linux counters
twice, with no background daemon. It reports whole-system and per-process
CPU, available memory, Shell and compositor PSS, context switches and battery
discharge power when available. See the [measurement guide](../docs/performance-baseline.md)
for units, limitations and host-only tests.

## Sleep and disk hibernation

Installed systems on a direct ext4 root can opt into a verified swap file
with `planux-update stage --hibernate-file`. Follow the [slot upgrade
procedure](../docs/system-slots.md). A 64 GiB laptop reserves 68 GiB on
its existing root partition. An unencrypted volume stores the session
unencrypted. For a dedicated swap partition on new media, use
`PLANUX_UEFI_SWAP_MIB`. Check the active resume target with `doctor`.

With resume swap active, the usual `suspend` policy writes a recovery
image before suspending to memory. If power is lost after a successful
save, boot the same system disk to recover the session. Leave the kernel
and filesystems unchanged while a session is hibernating.

Check `Initial sleep` and `Lid sleep` in `doctor`. On the ASUS FX507VV
with the RTX 4060 (PCI device 28e0) bound to NVIDIA, the original driver
failed to restore user channels on wake. Menu and command-line sleep
still use memory first. A lid close can use [Linux hybrid sleep](https://docs.kernel.org/admin-guide/pm/sleep-states.html)
when the kernel offers `suspend` in `/sys/power/disk`, the loaded NVIDIA
module reports `pm_hibernate_balanced=1` and video memory preservation
is on or automatic. Older builds with the same version lack this
capability and keep the timed memory policy. See the [callback tests](../docs/desktop-idle-power.md).

Hybrid sleep writes a recovery image before entering memory sleep.
A normal RAM wake invalidates it, so a closed-lid re-entry needs a new
image. If entering memory sleep fails after a successful write, Linux
may attempt platform hibernation or power-off. If the snapshot request
returns an error, Planux rechecks the lid and lock before falling back
to timed memory sleep. Check the last lid report for `RAM fallback`.
Loss of power without a valid image can lose unsaved work.

On that ASUS configuration, a timed disk save left the machine powered
and unresponsive with the lid closed. A test of ACPI S4 rolled back
after a wake event and the NVIDIA driver failed to restore GPU channels.
While the lid is closed, the adapter is online and the system battery
is present and not discharging, Planux keeps the session locked in
memory. At the deadline it checks power and sleeps again, with further
checks at most two hours apart and more often at lower charge. An open
lid cancels the next sleep. With no alarm, a hybrid snapshot can still
protect the session on AC. With only memory available, a failed alarm
causes a bounded retry delay and the machine may stay awake. Repeated
rapid wakes also trigger backoff on AC.

The original battery deadline stays in effect throughout that cycle.
If AC is lost, the next wake checks the battery and saves immediately
when the deadline or reserve has been reached. Unplugging does not
guarantee an immediate wake. Open-lid inactivity, explicit sleep commands
and other hardware retain their usual policies.

For a supervised test, an administrator can start the single
`planux-powerd --lock-desktop` instance with `--next-ac-check=90`.
The option brings forward only the first AC check on the next stable
lid close. It accepts 5 to 7200 seconds, expires unused after ten minutes,
and never shortens the battery deadline. Do not start a second daemon.
Check the power light and meter through the wake and return to sleep.
After opening, `doctor` reports AC rechecks in the last lid request.
If the lock confirmation expired, the daemon requests a fresh lock
before sleeping again. Only the latest request appears in that report.
Check both suspend intervals in the kernel log and verify that the disk
restore counter stayed unchanged.

Use `suspend --then-hibernate` to power off after two hours of sleep.
Early wake cancels the deadline. The kernel parameter
`planux.hibernate_after=<seconds>` overrides the delay (5 to 86400).
Use `hibernate` to save the session and power off immediately.

On a laptop, the Planux C power process listens for the Linux lid switch.
A closed lid starts the hardware-specific sleep policy above. Opening the
lid wakes the machine if the firmware exposes it as a wake source. A
timer checks the battery during sleep. Except for the powered ASUS lid
case above, Planux saves the session to disk and powers down after two
hours with the lid still closed. On battery it
does so earlier when the system packs reach 12%, report a critical level
or have at most ten minutes of estimated runtime left. An unreadable
percentage falls back to energy or charge gauges. With a working resume
target but no usable alarm, closing on battery goes directly to disk.
When awake, two hours without
keyboard or pointer activity on a machine with a lid switch, or a
discharging system battery at 8% or less, triggers disk hibernation.
After a disk save error, the lid policy attempts RAM suspend and arms a
two-minute retry when possible. RAM alone cannot survive loss of power.

At the installed login screen the login broker can acknowledge a lid
close before the desktop exists. While the power daemon holds that
connection the broker rejects login submissions and defers desktop
startup. An active desktop must still present its lock screen. The
installer and initial account setup never issue login-screen sleep
acknowledgments. Run `bash distro/tests/greeter-sleep.sh` to exercise
the two endpoints in a private namespace without suspending the machine.

If a device wakes the laptop while the lid is still closed, Planux tries
to put it back to sleep. Three rapid wakes or interrupted sleep attempts
trigger disk hibernation when resume swap is available. For transport,
`hibernate` saves the session and powers the machine off right away.

On battery with only the internal panel and confirmed lid and power
button wake sources, Planux temporarily filters device wake for recognized
mice, fixed Bluetooth controllers and physical PCI Wi-Fi and Ethernet
devices. `doctor` reports switch states, eligibility, the latest lid
request and the first IRQ of the last early wake sequence. Shared IRQs
can have several handlers. Normal opens and battery alarms do not replace
that early-wake record.

For a dedicated swap partition, pass its device or `PARTUUID` as `resume=`
on the kernel command line. For a managed swap file, the updater sets the
root partition and the physical page offset on the new boot entry.
The storage driver must be built into the kernel so
the early boot can restore the image before mounting the system disks.
Without an active resume swap, closing the lid can still suspend to memory.
Firmware lid wake and device recovery need validation on the target laptop.

## Archived Planux 0.1

The historical BusyBox recipe, defconfig and overlay live under `archive/0.1/`.
Its separate entry point is `archive/0.1/build-0.1.sh`. Existing 0.1 releases
remain in `release/0.1`.
