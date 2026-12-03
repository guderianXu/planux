# Planux

Planux 0.2 is a source-built x86_64 command-line Linux system for QEMU. Its guest commands, shell, and init are maintained as C source in `src/`. The guest does **not** include BusyBox, Ubuntu, systemd, or a package manager. Buildroot runs only on the host to cross-compile the image, using upstream release archives without Git history.

## Components

| Component | Selection |
| --- | --- |
| Image builder | Buildroot 2026.08.1, pinned by SHA-256 in `build.sh` |
| Kernel | Linux 6.18.63 long-term branch, pinned by kernel.org SHA-256 |
| C library | musl, selected in the Buildroot defconfig |
| Guest init and commands | Planux C source in `src/`, MIT licensed |
| Filesystems | ext4 release image and separate ext4 persistent data disk |

Planux 0.2 provides `sh`, `ls`, `cp`, `cat`, `mkdir`, `rm`, `pwd`, `echo`, `printf`, `touch`, `uname`, `sleep`, `true`, `false`, `suspend`, `hibernate`, `poweroff`, and `reboot`. `sh` supports basic quoting, `$NAME` expansion, pipelines, `<`, `>`, `>>`, `;`, script files, and the `cd`, `export`, `unset`, `exit`, and `help` builtins. It is an initial shell, not yet a complete POSIX `sh`: globbing, functions, loops, job control, and command substitution are still to be implemented. See `docs/planux-c-design.md`.

For colored output, use `echo -e '\033[31mred\033[0m'` or `printf '\033[32m%s\033[0m\n' green`. `ls` colors file types on an interactive terminal; use `ls --color=always` to retain colors when redirecting output, or `ls --color=never` to suppress them. `printf` currently supports `%s`, `%d`, `%c`, `%b`, `%%`, and common backslash escapes.

## Build and run in WSL

From PowerShell:

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/build.sh
wsl.exe --exec bash /mnt/e/code/planux/distro/run.sh
```

The VM opens a root shell on the serial console. Type `help` to see the builtins and commands, and `poweroff` to shut down. There is no network service or password login in this development VM.

Type `suspend` to keep the current session in memory while the system sleeps. The bracketed value in `cat /sys/power/mem_sleep` shows the mode Linux uses. To wake the QEMU guest, press `Ctrl+A` then `C` to switch to the QEMU monitor, enter `system_wakeup`, then press `Ctrl+A` and `C` again to return to the guest. The launcher uses QEMU's PC machine, which was verified to support repeated ACPI S3 sleep and wake cycles.

Buildroot downloads and outputs live under `~/.cache/planux-dist` inside WSL. The release files are in `release/0.2`; `buildroot.config`, `components.json`, and `SHA256SUMS` record the configuration, component inventory, and output hashes. QEMU uses a disposable write layer so the release system image stays unchanged. Changes outside `/data` disappear when the VM shuts down. User files at `/data` persist in `release/data.qcow2`. Keep a backup of that disk before major upgrades.

The build script rebuilds the Planux C package on each run while reusing the cross compiler. A platform configuration change triggers a full rebuild from cached, pinned sources. Shut down the VM before publishing a rebuilt image. Run `wsl.exe --exec bash /mnt/e/code/planux/distro/tests/commands.sh` to check the C commands on the host before a full image build.

## Optional desktop preview image

The desktop profile builds Qt 6.12.0, its Linux graphics dependencies,
and the C++/QML Shell from pinned sources. Buildroot uses a separate
output directory and publishes the files to `release/desktop-0.2`.
The development session starts Weston on the QEMU virtio GPU and opens the
Shell with `--preview` using Qt Quick software rendering. The serial
console remains available for diagnostics and `poweroff`.

Open **Lock Screen Preview** from the desktop's application list, or run
`lock-preview` from the guest console while the desktop is active. The
window demonstrates the lock screen layout and simulated feedback.

From PowerShell with WSL and WSLg:

```powershell
git submodule update --init -- 3rdparty/plaos 3rdparty/clash-verge-rev
wsl.exe --exec bash /mnt/e/code/planux/distro/build-desktop.sh
wsl.exe --exec bash /mnt/e/code/planux/distro/run-desktop.sh
```

The desktop build snapshots the commit pinned by Planux's
[`plaos` submodule](https://github.com/guderianXu/plaos)
under `3rdparty/`. Use `--sway` on both commands to build and run the
Sway development image.

The preview VM uses a temporary root overlay and a separate disposable
data disk. If the owner's private UI ZIP is available under
`desktop-source/releases/private-ui-assets-27.0.1-26A434/`, the launcher
checks its SHA-256 and seeds the data disk before starting the VM.
The desktop loads those files through `MACOS_UI_ASSETS_ROOT`.
Without the bundle, the desktop uses the project's Linux resources.

## Boot the desktop preview on x86-64 UEFI hardware

Build the desktop image once, then build the UEFI disk image:

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/build-uefi.sh
```

The result is `release/uefi-0.2/planux-uefi-x86_64.img`. Write the entire
image to a dedicated USB drive of at least 4 GB using a raw image writer,
then select that drive's UEFI entry from the firmware boot menu. Writing
the image replaces the drive's contents. The firmware must allow the
unsigned EFI executable.

The EFI System Partition contains the Linux EFI stub. The kernel finds
the ext4 root partition by GPT partition UUID. It includes USB mass
storage, NVMe, AHCI, the firmware framebuffer and Intel/AMD DRM drivers.
The image boots the desktop preview with Weston and uses the USB root
filesystem for persistent `/data`. Closing the preview or losing the
graphics session returns to the local Planux root console. This is a
development image with a root preview session.

For a local UEFI image containing the same private resources, run:

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/build-uefi.sh --private-assets
```

The private image is written to
`release/uefi-private-0.2/planux-uefi-private-x86_64.img`.
Keep it with the other owner-only resources.

### Sway laptop image

Build the desktop and UEFI images with `--sway`. On first boot the
graphical greeter asks for a password for `planux`. Use the same password
to log in on subsequent boots and unlock the desktop. The menu bar
shows kernel battery status and exposes Wi-Fi, power profiles, and session
actions when the corresponding device or service is available.

```bash
bash distro/build-desktop.sh --sway
bash distro/build-uefi.sh --sway
```

Sway confirms that every active output has presented a lock frame before
the power daemon sleeps. The compositor keeps the session covered until
the sleep request ends. `doctor` reports the active renderer and the last
sleep transition. Physical lid wake and external-display behavior depend
on the notebook and its firmware.
The Sway QEMU launcher uses standard VGA for suspend testing. Virtio VGA
is still available by setting `PLANUX_DESKTOP_VIDEO=virtio`.

Set `PLANUX_UEFI_SWAP_MIB` when building the UEFI image to add a dedicated
swap partition for disk hibernation. Choose enough space for the saved
session. The hibernation variant has a separate output name and requires a
USB drive that fits the expanded image.

Set `PLANUX_UEFI_RENDERER=gpu` when building a Sway UEFI image to try
Sway GLES2 and Qt OpenGL. Early Sway GPU failure falls back to Pixman.
Qt can fall back to software independently inside the existing session.
For Intel Crocus or Iris, set `PLANUX_DESKTOP_INTEL_IRIS=1` on both build
commands to select the separate LLVM-enabled build.

### Built-in desktop applications

The desktop follows the [Planux and Plaos window and menu convention](../docs/desktop-conventions.md).

Codex CLI is included in both the command-line and desktop images. Clash
Verge Rev is included in the desktop images and the UEFI images built from
them. Neither application needs to be installed after booting the system.
The pinned versions are Codex CLI 0.173.0 and Clash Verge Rev 2.5.10.

Open a terminal and run `codex`. The image includes OpenAI's standalone
x86-64 musl distribution, including the sandbox and search tools. Once
online, use `codex login --device-auth` to sign in from a browser on
another device.

Open **Clash Verge** from the application launcher, or run `clash-verge`
from the desktop terminal. Import a subscription and enable **System
Proxy** to use its local HTTP proxy. A new `codex` process uses that
loopback proxy unless the terminal already has a proxy configured.
Clash Verge runs its bundled Mihomo core as the desktop user. Planux's
desktop integration provides HTTP and SOCKS proxying.

The desktop build cross-compiles Clash Verge Rev from the pinned
[`3rdparty/clash-verge-rev`](https://github.com/clash-verge-rev/clash-verge-rev)
submodule. GTK and WebKitGTK come from Buildroot. The build uses the
upstream release's verified static Mihomo binaries and GeoIP/GeoSite data.
The build host needs Linux npm, `dpkg-deb`, and the Rust version listed
in the submodule's `rust-toolchain.toml` with the
`x86_64-unknown-linux-musl` target. Set `PLANUX_DESKTOP_TOOLS_PATH`
when these tools live outside the default host paths. The build uses the
Node and pnpm versions pinned in the submodule's `.tool-versions`.

The build checks that the applications are actually present in the ext4
image before publishing it. The UEFI builder also rejects older desktop
images without these applications; rebuild the desktop image first.
To repeat this check manually:

```bash
python3 distro/tools/check-builtin-apps.py distro/release/desktop-sway-0.2/rootfs.ext4
python3 distro/tests/guest_apps.py --screenshot distro/release/desktop-sway-0.2/builtin-apps.png
```

The second command boots a disposable Sway VM, runs Codex and Mihomo,
opens Clash Verge as the desktop user, and captures its window. It needs
QEMU with KVM access on the build host.

On the installed Sway system, Codex settings are stored in
`/home/planux/.codex`, and Clash Verge data in
`/home/planux/.local/share/io.github.clash-verge-rev.clash-verge-rev`.
These persist on the UEFI system disk. The preview VM remains disposable.
Account login and proxy subscriptions are configured by the user on first
use. This integration runs Mihomo as the desktop user; system service/TUN
mode requires additional integration and is not enabled by this image.

## Codex debug VM

This launcher uses the standalone Linux Codex CLI already installed in
WSL. Start it from PowerShell:

```powershell
wsl.exe --exec bash -lc 'bash /mnt/e/code/planux/distro/run-codex.sh'
```

In the guest, run `codex login --device-auth` and complete the sign-in
on your usual browser. Then run `codex`. The debug VM uses QEMU's
virtual network and DHCP. When WSL has an HTTP proxy on IPv4 loopback,
the launcher can pass the proxy port to the guest. To select a
different local port, set `PLANUX_CODEX_PROXY_PORT` in WSL.

The first boot copies the installed CLI bundle and the WSL CA bundle
into a separate data disk under `~/.cache/planux-dist/codex-vm`.
`/data/.codex` keeps the guest's login and settings on that disk.
The guest uses the Planux shell, whose limited shell syntax can affect
the scripts that Codex runs.

### Local subscription proxy

When the private WSL directory `~/.cache/planux-dist/private-proxy` contains
an executable `mihomo` and a `subscription.url` file, the Codex launcher
attaches them on a separate read-only disk. Init starts Mihomo on
`127.0.0.1:17890` and sets the shell's HTTP and HTTPS proxy after
the listener is ready. Mihomo refreshes the subscription in the background.
The existing WSL proxy can fetch the subscription and is used when the
subscription has no loaded nodes. Use `PLANUX_PROXY_BUNDLE` to point at
a different private directory.

For a physical boot with a mounted `/data`, keep those same two files
under `/data/.planux-proxy`. Init looks for that directory on boot.
Keep the directory and subscription file private. The common release
image contains only the startup code.

## SSH and Git

The image includes the OpenSSH client (`ssh`, `scp`, `sftp`, and
`ssh-keygen`) and Git with SSH and HTTPS transport. Connect to Wi-Fi on
hardware, or use the network-enabled Codex launcher for QEMU.

```sh
ssh-keygen -t ed25519
ssh researcher@workstation.example.org
git clone https://example.org/team/project.git
```

The shell account's home is `/data`. Keep your own SSH key under
`/data/.ssh` and working repositories under `/data` so they survive a
normal VM reboot. Before connecting with a new key, register its public
half with the destination account. Use `git commit -m 'message'` for
terminal commits. Git workflows that run shell scripts still depend on
the capabilities of the shell or interpreter used by those scripts.

## Wi-Fi

The x86-64 kernel includes `cfg80211`, `mac80211`, and `rfkill`.
The image carries PCIe driver modules for selected Intel (iwlwifi with
MVM and MLD), Realtek (rtw88 and rtw89), MediaTek (MT7921 and MT7925),
and Qualcomm Atheros (ath10k, ath11k, and ath12k) adapters, along with
selected firmware and the signed wireless regulatory database.
At boot Planux asks `modprobe` to match drivers to PCI wireless devices.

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
an IPv4 address, gateway, and DNS over DHCP. Network profiles are held in
memory and a fresh boot requires connecting again.

## System diagnostics

Run `doctor` from the Planux shell to list network interfaces, their link
states and drivers, and PCI network controllers even when they have no
driver bound. The report shows the kernel's available sleep states, the
selected suspend mode in brackets, and whether Planux has active swap
on the configured resume device.

The CPU report lists Intel performance and efficiency core IDs when exposed
by the kernel, the active CPU idle driver, and each frequency policy's
driver, governor, and energy-performance preference (EPP). It also shows
the AMD preferred-core ranking when available. Virtual machines can
omit these hardware attributes.

The kernel enables idle tick suppression and includes the `intel_idle`
driver for supported Intel processors.

`Last wake IRQ` shows the first wakeup interrupt the kernel recorded
during the latest suspend and resume cycle, with handler names when
available. A shared IRQ can list multiple handlers. The report is read-only.

## Sleep and disk hibernation

Start the separate persistent VM to try disk hibernation:

```powershell
wsl.exe --exec bash /mnt/e/code/planux/distro/run.sh --hibernate
```

With resume swap active, `suspend` uses safe sleep. It saves the session
to disk first and then puts the machine to sleep with memory powered.
A normal wake uses memory. If power is lost after the snapshot is saved,
start the same VM again to recover the session from disk.

Use `suspend --then-hibernate` for safe sleep with a two hour deadline
for powering off. Early wake cancels the deadline. Set
`PLANUX_HIBERNATE_AFTER` in WSL to change the delay in seconds. Use
`hibernate` to save and power off immediately.

This VM has its own `/data`, system disk, and 3 GiB resume swap in
`release/sleep-vm`. Its kernel is kept with the disks so rebuilt release
images cannot replace the kernel needed by a saved session. Keep the set
together and start it with the same QEMU version and host CPU. While a
session is hibernating, leave its disks for the resume boot to reopen.

On a laptop, the Planux C power process listens for the Linux lid switch.
A closed lid starts safe sleep when resume swap is active. Opening the
lid wakes the machine if the firmware exposes it as a wake source. A
timer checks the battery during sleep and switches to disk hibernation
after two hours with the lid still closed. When awake, two hours without
keyboard or pointer activity on a machine with a lid switch, or a
discharging system battery at 8% or less, triggers disk hibernation.
If a wake timer is unavailable, safe sleep still saves a disk copy.

If a device wakes the laptop while the lid is still closed, Planux tries
to put it back to sleep. Three rapid wakes or interrupted sleep attempts
trigger disk hibernation when resume swap is available. For transport,
`hibernate` saves the session and powers the machine off right away.

For this policy on physical hardware, use a dedicated swap partition and
pass its device or `PARTUUID` as `resume=` on the kernel command line.
The storage driver for that partition must be built into the kernel so
the early boot can restore the image before mounting the system disks.
Without an active resume swap, closing the lid can still suspend to memory.
Firmware lid wake and device recovery need validation on the target laptop.

## Planux 0.1 fallback

The previously verified BusyBox-based release remains in `release/0.1`. Its scripts are `build-0.1.sh` and `run-0.1.sh`. The even earlier Linux 7.4-rc3 experiment remains under `../vm/`. The 0.1 and 0.2 QEMU scripts share the same persistent `/data` disk, so run only one VM at a time.
