# Planux 最小虚拟机

这是打造自己系统的起点：`../linux-source` 中的 Linux 7.4-rc3 内核、从 `vendor/busybox-1.37.0` 上游源码编译的静态 BusyBox 命令行工具，以及一个很小的根文件系统。构建配置关闭了 BusyBox 的 `dpkg` 和 `rpm` 入口。客体不包含 Ubuntu、systemd、包管理器或图形桌面。

在 PowerShell 中构建并启动：

```powershell
wsl.exe --exec bash /mnt/e/code/planux/vm/build.sh
wsl.exe --exec bash /mnt/e/code/planux/vm/run.sh
```

启动后直接进入串口 shell。输入 `poweroff -f` 关机。`out/rootfs.qcow2` 是 1 GB 的可持久化虚拟磁盘，客体里保存的文件在重启后仍会保留。首次构建会创建它，后续构建不会覆盖它。`out/bzImage` 是编译出的内核。

`vm/init` 是客体的第一个用户空间进程。你可以从它和 `vm/build.sh` 开始逐步替换 BusyBox、添加服务和组织目录。内核源码与虚拟机文件均不包含 Git 历史。

内核快速自检：

```powershell
wsl.exe --exec bash /mnt/e/code/planux/vm/run.sh --smoke
```
