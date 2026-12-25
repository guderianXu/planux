# Planux 0.2: Own C Commands

Planux 0.2 replaces the BusyBox commands and init with code maintained in this repository. Buildroot provides the host-side cross compiler and image builder. All profiles use Linux 6.18.63 and glibc. The BusyBox-based 0.1 build is archived under `archive/0.1/`.

The first command set is `ls`, `cp`, `cat`, `mkdir`, `rm`, `pwd`, `echo`, `touch`, `uname`, `poweroff`, and `reboot`. A Planux shell runs commands and scripts line by line, supports single and double quotes, simple environment expansion, pipelines, `<`, `>`, `>>`, and `;`, plus `cd`, `export`, `unset`, and `exit`. It is an initial shell, not yet a complete POSIX `sh`: globbing, functions, loops, job control, and command substitution are deferred.

The C init mounts the kernel filesystems and creates `/data` on the persistent root filesystem. The command-line profile starts a root shell on tty1. The desktop defaults to Plaos with Vulkan and retries with native software rendering on startup failure. The session starts through the graphical greeter and returns to it on exit. The Plaos login compositor releases the seat before the authenticated desktop takes over. The `poweroff` and `reboot` commands ask PID 1 to stop the session and sync filesystem writes.
