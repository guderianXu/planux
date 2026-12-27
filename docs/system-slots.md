# Planux 本机系统升级与回滚

## 适用范围

本工具针对 x86_64、UEFI、Secure Boot 关闭、同盘 Planux-EFI 与 Planux-Root 分区、直接挂载的 ext4 根和 NVIDIA 驱动。使用标准的 8002 MiB 无交换分区 UEFI 镜像。系统版本放在原分区的独立目录里，不缩小分区，不写裸盘，不改原内核和 rEFInd 配置。新内核使用原根的 PARTUUID 和单独的 init 入口。原版 Linux、Python 和引导目录仍是恢复链的一部分，不能清理。

**建议先验证独立备份。** 两个版本共用一块盘。硬盘故障、用户删除文件、应用迁移用户数据库不受系统回滚保护。工具不会创建外部备份或自动验证恢复能力。磁盘外应保留能恢复的所有个人数据、配置、密钥、项目、未提交改动和旧 EFI 文件。保留可用的应急启动介质。首次升级必须验证备份。

## 只读检查与预检

- 在系统设置的「通用 → 软件更新」中按「检查更新」。只读取当前用户目录下的标准构建产物 `~/planux-build/release-plaos/release/uefi-plaos-nvidia-0.2/planux-uefi-plaos-nvidia-x86_64.img` 和同目录的 SHA256SUMS。检查通过表示文件一致，不代表新版一定更新或来自可信发布者。
- 旧系统可从已核实的工具包目录运行 `usr/bin/planux-update check`。生产管理命令使用由管理员安装并持有的 `/usr/bin/planux-update`、`/usr/libexec/planux-system-update` 和 `/usr/libexec/planux-update-extract`。不把普通用户的源码目录直接作为有权限的部署服务。
- 通过可信构建记录独立核对完整 SHA-256。不得仅凭镜像旁边的校验文件授权安装。当前不提供在线签名分发。

```sh
planux-update check --image "$IMAGE"
planux-update preview --image "$IMAGE" --sha256 "$TRUSTED_SHA256" --report "$HOME/planux-changes.json"
```

预检用普通用户的临时目录读取镜像，预留约 16 GiB。它核对 GPT 布局、EFI 内核版本、NVIDIA 模块、登录组件和账号编号，并比较本机系统目录中的实际文件内容。报告只以 0600 权限新建，包含路径，不包含文件内容。普通用户不能读取的文件单列，权限差异不计入内容变化。检查 previous_only 和 changed 中的自装工具、依赖及本机定制。覆盖范围内的旧文件保留在原版本中，切到新版时不会自动加载。必要时先单独迁移或暂停升级。没有经过验证的旧发布清单，无法自动区分可淘汰系统文件与用户定制。

## 暂存、试启动、确认

核对差异并确认旧版能独立启动后，每步分开操作。只有 trial 及后续的确认、回退会修改启动设置。命令本身不会主动重启正在运行的桌面。

已从确认过的版本启动时，管理员可明确接受本次没有盘外备份的风险，将第 1 步的 `--backup-verified` 换成 `--accept-shared-data-risk <当前版本ID>`。从 `sudo planux-update status` 核对 machine.active。暂存和试启动前都会复核当前启动项、系统分区、启动程序和 EFI 内核。此选择仅绑定这一轮升级，不会成为默认值。**回退无法恢复共享的个人文件。**

1. 管理员使用 `sudo planux-update stage --image "$IMAGE" --sha256 "$TRUSTED_SHA256" --backup-verified`。备份参数是操作人的明确声明。输入先复制到私有目录，再校验副本。记录输出中的 16 位版本 ID。保留 20 GiB 加 /etc 和 /var 的副本空间。
2. `sudo planux-update status` 查看状态。检查 `/.planux-updates/<ID>/changes.json`。未完成的 preparing 目录不能激活。发生错误时保留诊断，确认没有进行中的事务后才重新暂存。
3. `sudo planux-update trial "$ID"` 复核已暂存内容、账号映射、原 EFI 程序和固件顺序。在同一 ESP 中创建独立内核，通过 create-only 建立启动项，再设置 BootNext。已有其他一次性启动计划、固件顺序漂移或签名策略不符合时停止。关机前保存全部工作，主动重启一次。
4. 首次进入新版时，PID 1 在服务启动前复制并核对 /etc 与 /var。准备失败时尝试重启回旧版。固件正常消费 BootNext 后，未确认时下一次开机会选择旧默认项。硬件卡死或内核早期故障可能需要人工重启或使用固件菜单选择原启动项。
5. 登录后验证显示、网络、输入、用户目录、应用和项目，检查 `sudo planux-update status` 的 active 与内核。只有本次试启动环境能执行 `sudo planux-update confirm "$ID" --verified`。它检查当前启动项、PID 1、桌面套接字、个人目录属主、网卡和 NVIDIA 模块，确认后把新版放在原顺序之前。实际画面、联网能力、配置和项目可用性仍需人工验收。
6. `sudo planux-update rollback "$ID"` 可以取消已安排的试启动、结束未确认的试用或恢复确认前的固件顺序。保存工作后手动重启生效。不清空版本目录，不主动删除固件项。若断电时停在 arming、confirming 或 rolling-back，检查状态与固件顺序后可以回退；confirming 也可以在已验证的新版本中再次确认。固件项被第三方改动时先人工核查。

## 为已安装的笔记本启用磁盘休眠

在支持该选项的更新工具中，首次启用时给第 1 步的 `stage` 命令加上 `--hibernate-file`，其余步骤相同。仍使用标准的 8002 MiB 镜像。工具只在本机直接挂载的 ext4 根分区上分配 `/.planux-hibernate/swap`，不改分区表。文件属于 root，权限为 0600。容量按物理内存向上取整到 4 GiB 的倍数，再加 4 GiB。**未加密的根分区会以未加密形式保存会话内容。**

试启动前核对文件身份、交换区标记和首个物理页。新内核通过 `resume=PARTUUID=…` 和 `resume_offset=…` 在挂载文件系统前尝试恢复。PID 1 仅启用已经核对过的交换文件。确认新版本为默认启动项后，`doctor` 应显示 `Disk hibernation: ready`。试启动期间或回退到不同启动项后，电源服务不会为错误的启动项保存会话。后续升级沿用已确认的交换文件。

不要移动、重建或整理该文件的物理区段。休眠后须用保存时的同一内核和启动项恢复。在恢复前不要启动其他系统修改这些磁盘，也不要从已挂载根分区的用户空间写 `/sys/power/resume`。文件或启动项发生漂移时先暂停磁盘休眠并核对 `doctor`，不要在原位置重新格式化。

## 内屏登录交接与 144 Hz 启动项

有些双刷新率内屏在登录和桌面都使用 144 Hz，但切换会话时内核控制台会恢复到面板首选的 60 Hz。可以先在同一已确认版本、同一 EFI 内核上做一次性启动对照。以下操作仅适用于已经完成这项对照的机器。普通安装和升级不会主动启用 144 Hz。

1. 对照项须由管理员以 create-only 创建，名称为 `Planux-144Hz-once-<版本ID>`，仅在原启动参数末尾增加 `video=eDP-1:1920x1080@144`。原启动项的属性、设备路径、内核、根分区、恢复参数和 init 入口必须保持一致。使用 BootNext 试一次，保留默认启动顺序。不要把其他机器的设备路径、分区标识或内屏模式复制过来。
2. 登录后验证画面、输入、网络、应用、项目和个人配置。对照 `platform.json` 的 `initialActiveHz`、`initialPanelReused` 和 `initialCommitMs`。软件提交耗时与实际黑屏时长分别记录。
3. 只有本机验收通过后，执行 `sudo planux-update confirm "$ID" --panel-144 --verified`。工具检查当前版本、启动项、内屏 EDID、显卡、回退内核和恢复文件，将刚启动的对照项放在原项之前。原项保留，试验项的固件名称也保留。原版本 ID、PID 1 引导程序、磁盘休眠授权和之前版本的回退记录不变。此操作无需重启。
4. 只撤销本次显示设置可执行 `sudo planux-update rollback "$ID" --panel-144`，恢复原启动顺序，下次正常启动生效。若对照项无法显示，可以在固件菜单中选择同版本的原启动项，再撤销。省略 `--panel-144` 的 `rollback` 会按原流程回退整个系统版本。若修改顺序时断电，核对 `status` 中的 `panel_change` 后重试相同操作，或在原项取消未完成的显示确认。有其他启动项变更时先核对固件。

后续暂存仅在已确认版本使用该参数、内屏和驱动显卡匹配时继承此设置。新版本重新生成根分区、休眠参数和 init 路径。换屏、切换显示输出 GPU 或无法核实身份时不继承。暂存后硬件发生变化时应重新暂存。显示回退记录只属于做过独立对照的那个版本，后续版本仍走正常试启动和回退流程。

## 数据边界

| 路径 | 升级与回滚行为 |
|---|---|
| /home、/data、/root、/opt、/usr/local 和外部数据盘 | 沿用原位置。回滚不会恢复旧的用户文件，也不会撤销应用对共享数据做的写入。 |
| /etc、/var | 每个版本首次启动时从前一版本复制。现有内容优先，保留密码、Wi-Fi、SSH、机器 ID、应用配置、权限与扩展属性。只补缺失的 inputrc、指定的 PlaAgent 技能和缺失的锁定显示服务账号。不会导入安装介质的密码、公钥或订阅。回滚后新版独有的配置、服务数据留在该版本的 state 目录，不自动回写旧版。 |
| /bin、/sbin、/lib、/libexec、/usr | PID 1 用独立的系统目录做绑定挂载。按账号名映射镜像文件属主，不重编号现有用户。原系统目录保持原位。/usr/local 单独保留。 |
| EFI | 新内核单独存放。旧版启动文件、配置和旧启动顺序保留。 |

## 隔离测试

在 Planux 普通用户会话中执行。测试在独立目录模拟 EFI 状态，不操作真实启动项。最后一项使用独立 PID 和挂载命名空间，将控制权交给测试用 init。

```sh
python3 distro/tests/planux-update.py
PLANUX_TEST_MOUNTS=1 unshare -Urm python3 distro/tests/planux-system-update.py
bash distro/tests/planux-update-boot.sh
```
