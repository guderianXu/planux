# Planux 0.2: Own C Commands

Planux 0.2 replaces the guest's BusyBox commands and init with code maintained in this repository. Buildroot remains the host-side cross compiler and image builder; Linux 6.18.63 and musl remain selected components. The Planux 0.1 image stays available as a fallback.

The first command set is `ls`, `cp`, `cat`, `mkdir`, `rm`, `pwd`, `echo`, `touch`, `uname`, `poweroff`, and `reboot`. A Planux shell runs commands and scripts line by line, supports single and double quotes, simple environment expansion, pipelines, `<`, `>`, `>>`, and `;`, plus `cd`, `export`, `unset`, and `exit`. It is an initial shell, not yet a complete POSIX `sh`: globbing, functions, loops, job control, and command substitution are deferred.

The C init mounts kernel filesystems and the existing persistent `/dev/vdb` at `/data`, then opens a root shell on the serial console. This development VM has no network services or password login. The shell and commands use musl, not BusyBox. Each QEMU run uses a temporary root write layer; only `/data` survives reboot. The `poweroff` and `reboot` commands request shutdown from PID 1, which syncs and detaches `/data` first.
