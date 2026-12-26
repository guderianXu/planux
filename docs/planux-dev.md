# Planux 实机开发与回退

支持视频播放器（`player`）、磁盘清理（`cleaner`）和 Plaos 桌面开发会话（`shell`）。使用桌面版自带的 Git、Python 3、G++、CMake、Ninja 和 Qt 开发文件。播放器还需 libmpv 开发文件，磁盘清理需 SQLite 开发文件和主仓库指定版本的 Plaos。以日常桌面用户运行。先确认源码可信，编译过程会执行仓库内的代码。

## 首次使用

新版桌面镜像通过 post-build 安装 `/usr/bin/planux-dev`。在源码目录之外运行以下命令，默认克隆到 `~/src/planux`。如已有仓库，先进入仓库根目录或设置 `PLANUX_REPO`。若使用其他远端，给 init 传入 `--url <地址>`。

```sh
planux-dev doctor
planux-dev init --cleaner
```

现有系统无需重装。把包含本次修改的源码放到实机，在仓库根目录执行以下命令。这个别名只在当前终端有效，始终使用该仓库内的工具。

```sh
export PLANUX_REPO="$PWD"
alias planux-dev='/usr/bin/python3 "$PLANUX_REPO/distro/tools/planux-dev"'
planux-dev doctor
planux-dev init --cleaner
```

也可以在仓库根目录直接使用 `/usr/bin/python3 distro/tools/planux-dev` 代替 `planux-dev`。只开发播放器时可以省略 `--cleaner`，不需要其他应用的子模块。doctor 只检查基础命令和 Qt 启动器，具体库由 CMake 检查。

## 独立应用的修改、运行和回退

```sh
planux-dev pull --cleaner
planux-dev run player "/data/测试 片段.mp4"
planux-dev run cleaner
planux-dev logs player
planux-dev apply player
planux-dev status player
planux-dev rollback player
```

- 本地修改后直接执行 run。仅需要编译时使用 `planux-dev build -j 2 player`。首次配置后复用 Ninja 构建目录，默认最多四个并行任务。切换 SDK 或编译器时，设置新的 `XDG_CACHE_HOME` 重新配置。
- pull 只允许当前分支快进，工作区存在修改或未跟踪文件时会退出。先用 `git status` 检查并自行保留修改。工具不会自动提交、暂存、推送或强制重置。带 `--cleaner` 时主仓库更新后再检出锁定的 Plaos 版本。如子模块下载失败，修复网络或权限后重试 `init --cleaner`。
- run 在前台通过系统 Qt 启动器运行构建目录中的程序。关闭窗口返回终端。logs 显示当前仓库该应用的编译和前台运行日志末尾。日志可能包含文件路径，分享前先检查。
- apply 先编译，再把二进制复制到用户数据目录，通过原子替换新增或更新独立的“开发版”桌面项。重新打开开发版才使用新程序。系统菜单原入口、默认文件关联、运行中的进程和 /usr 均保持原样。若桌面没有立即刷新，可继续使用 run。
- rollback 逐次恢复上一开发版，回退第一版时移除开发入口。回退只影响启动项，不撤销用户文件、应用数据或配置变化。开发版和正式版使用同一个用户配置，测试清理操作时请使用专门的测试目录。
- 默认构建与日志在 `~/.cache/planux-dev/<仓库路径摘要>/<应用>`。发布快照在 `~/.local/share/planux-dev/<应用>`，入口在 `~/.local/share/applications/`，遵循 XDG 目录设置。不同仓库共享同一用户的开发入口。快照保留用于回退，占用空间会随发布次数增加。版本名包含 HEAD 短哈希和随机后缀，未提交修改也会编入程序。

## 访达、设置、Dock 和顶栏

这四部分是同一个 `plaos-desktop-shell` 的内置组件。`finder`、`settings`、`dock`、`topbar` 都指向 `shell`，共用构建缓存和发布历史。每次发布都包含当前源码里的全部 Shell 改动。回退会一起回退。工具持有桌面主构建目录的锁，直接从当前 PlaOS 源码配置 CMake，并在 `linux-desktop/build/` 下生成样式和编译 Shell。涉及合成器的更改还需要重新编译合成器。

```sh
planux-dev init --plaos
# 仅旧环境缺少 /usr/lib/libvterm.a 时执行下一行
planux-dev deps shell
planux-dev build finder
planux-dev apply shell
planux-dev session shell
```

`deps shell` 下载仓库锁定的 libvterm，校验 SHA-256 后编译到当前仓库缓存。也可设置 `VTERM_ROOT` 指向包含 include/vterm.h 和 lib/libvterm.a 的目录。Shell 还需要 CMake、Ninja、Wayland 协议、PlaCV 和与本机匹配的 Qt 私有开发文件。先确认 Plaos 子模块与主仓库索引一致。已初始化的仓库无需反复执行 init。

默认 session 在前台打开预览。Planux WSL 下用 `planux-dev session shell --wsl` 启动独立的 WSLg 嵌套桌面。它使用已安装的合成器和仓库内的启动脚本。未发布或回退到第一版之前时使用系统 Shell。另开终端，在相同仓库和相同 XDG 环境中执行以下操作。

```sh
planux-dev apply dock
planux-dev restart shell
planux-dev status topbar
planux-dev logs shell
planux-dev report shell
planux-dev rollback shell
planux-dev restart shell
```

**重启前保存嵌套桌面内的工作。** restart 请求结束受管进程组并重新启动整个开发会话，嵌套桌面中的应用可能退出。它不会重启当前原生登录桌面。只有持有当前缓存目录会话锁的管理程序会处理请求。命令返回表示请求已提交，需通过日志和实际画面确认启动。正常退出不重启。开发版非零退出或无法启动时尝试上一版一次，首版则尝试系统 Shell。失败可能来自渲染器或启动环境，不能单凭退出码判断 Shell 崩溃。临时恢复不修改发布指针，status 显示下次启动选择。要保留回退结果请执行 rollback。

## 调试和问题报告

Debug 版本保留符号。请保留出问题时的发布目录，重新编译可能改变地址。`report` 适用于 Shell、播放器和磁盘清理，生成仅当前用户可读的本地 tar.gz，包含仓库 HEAD、内核版本、所选版本和每份日志末尾最多 64 KiB。不会自动上传，也不包含 core、符号文件或完整源码。日志可能包含路径、程序参数和应用输出，分享前先检查。未提交改动不会体现在 HEAD 中。

## 原生 UEFI 内核和驱动试启动

独立命令 `planux-dev-boot` 使用已编译好的 x86-64 EFI bzImage 和配套的 modules_install 目录。驱动随新内核版本一起试用。需要唯一的 kernel release，请移除暂存目录里的 build 和 source 符号链接。普通用户可先检查内核头、版本、模块目录和模块 vermagic。

```sh
planux-dev-boot check /opt/planux-trial/bzImage /opt/planux-trial/lib/modules/6.12.1-dev1
```

仅在原生 Planux 上由管理员执行 trial。将示例版本改成实际版本，确认原 Planux ESP 已挂载在指定位置，且默认启动项仍指向该分区的 `EFI/Planux/linux.efi` 和当前根分区。使用可信的 root 所有的暂存目录，父目录也不得由组或其他用户写入。检查不能保证签名受固件信任、驱动可用或新内核可启动。准备好恢复介质后再试。

```sh
/usr/sbin/planux-dev-boot trial /opt/planux-trial/bzImage /opt/planux-trial/lib/modules/6.12.1-dev1 --esp /boot/efi
# 如需在重启前取消本次试启动
/usr/sbin/planux-dev-boot cancel
```

trial 新增版本化模块目录、EFI 文件和独立启动项，核对 BootOrder 未变，再设置一次性 BootNext。已有 BootNext 时拒绝覆盖。工具不主动重启。固件消费 BootNext 后，再次启动按原启动顺序执行。若系统卡死可能需要手动复位。cancel 只清除待执行的开发试启动。试用结束或中途失败可能保留文件和启动项，不会自动清理或永久切换默认内核。WSL 无法验证固件行为。

### 试启动成功后保留双内核

使用 rEFInd 的安装系统可在试启动成功后手动调整 `EFI/Planux/refind.conf`。先通过 `uname -r` 确认当前版本，核对无线网卡、显卡及输入设备，再确认默认固件项指向同一 EFI 系统分区的 `EFI/Planux/refind_x64.efi`。备份菜单配置和原内核，保留两个版本各自的 `/lib/modules/<版本>`。

若原菜单使用 `default_selection 1` 和 `scanfor manual,internal`，可复制原 Planux 菜单项并放在首位，将副本的 `loader` 改为已试启动的 `/EFI/Planux/linux-<版本>.efi`。保留原根分区和启动参数。第二项标为 `Planux Fallback`，继续加载 `/EFI/Planux/linux.efi`。不要复制其他设备的分区标识。写入后重新挂载分区，核对两个文件和菜单顺序。若新版启动异常，在倒计时结束前选中回退项并按回车。

## 验证

在 Linux 仓库根目录运行 `python3 distro/tests/planux-dev.py` 和 `python3 distro/tests/planux-dev-session.py`。后者用临时进程验证重启和有限恢复，模拟固件与相关系统命令，不写入真实启动项。原生桌面、真实固件启动与驱动仍需单独验收。
