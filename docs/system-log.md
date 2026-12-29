# Planux 系统故障日志

`init` 在挂载 `/proc`、`/sys` 和 `/run` 后启动 `/sbin/planux-logd`。
桌面会话将 RDP broker 的原始输出交给同一个程序的 `--rdp` 模式。
安装时同步更新 `init`、`planux-logd` 和 `planux-session`。需要可持久写入的 `/var/log`；
临时文件系统不能跨重启保存记录。日志默认仅 root 可读，分享前检查设备、网络和账户信息。

## 重启后定位

以管理员身份按从旧到新的顺序查看系统日志，例如在 Bash 中：

```bash
for suffix in .7 .6 .5 .4 .3 .2 .1 ''; do
    f=/var/log/planux-system.log$suffix
    if [ -f "$f" ]; then cat "$f"; fi
done | grep -Ei 'logger-start|planux-init|Xid|hang|lockup|oom|I/O error|blocked for|panic|timeout|overrun|rate limited'
```

去掉 `grep` 管道可查看故障前后的 `sample` 和完整上下文。以 `boot=` 区分启动；同一 ID
重复出现表示记录器重新启动，内核环形缓冲区可能重读。按日期和大小轮转，`.1` 不是上次启动的代号。
时间前缀为采集时 UTC。`kernel` 后保留 `/dev/kmsg` 的优先级、序号、启动后微秒数、标志；
启动早期事件以该微秒数为准。只收集 notice 及更严重的内核消息和选定的电源、显卡、文件系统等信息。
`planux-init:` 记录受跟踪服务退出和关机请求，不能证明关机已完成。缺少关机记录也不能单独证明崩溃。

每约 30 秒记录开机秒数、可用内存、剩余交换空间、`/proc/loadavg`、等待 I/O 的任务数以及
`/proc/stat` 的累计 CPU 计数（用相邻样本差值分析）。正常情况下有新数据约每 5 秒同步，
高优先级内核错误提前请求同步，每秒最多一次提前同步。内核消息每 10 秒限 200 条，严重错误可用至 220 条。
磁盘故障、日志风暴、瞬间断电或内核完全卡死仍可能丢失记录。此服务不采集应用正文或完整桌面跟踪。

## 清理范围

`planux-system.log` 和 `planux-rdp.log` 分别在下一次写入跨 UTC 日或将超过 2 MiB 时轮转，
每组当前文件加最多 7 个归档，共计最多 32 MiB 正文（不含迁移临时文件、文件系统开销及其他软件日志）。
系统记录器启动时和每小时按文件最后修改时间删除已满 7 天的日志，满额时更早淘汰。
旧版超大 RDP 日志在首次写入时仅保留末尾 2 MiB。RDP 流保留原始格式，跨文件的行可能被拆开。
不递归扫描或清理其他目录。运行 `bash distro/tests/system-log.sh` 在临时目录验证。

## 系统设置 → 通用 → 诊断与日志

同时安装 Plaos Shell、`/usr/libexec/planux-actions/system-logs` 与对应的
`/usr/share/planux/actions/system-logs.txt`。通过 `planux-admin` 手动授权读取一次快照；
离开页面后重新进入需再次授权。占用显示为当前文件及归档的正文长度之和，不是磁盘分配量。
RDP 只统计大小。页面不修改日志，也不更改自动清理策略。

按首次留存记录的 UTC 时间和启动 ID 前缀选择启动周期（最多最近 256 组）。同一 ID 的相邻
记录器启动合并，缺失启动标记的最早片段单列。默认筛选内核警告及更严重的消息、部分故障
关键词和服务异常退出；取消筛选可查看采样及上下文。每页 10 条，长行预览截短。
导出按钮以普通用户身份在下载目录（不存在则主目录）生成仅用户可读写的
`Planux-diagnostics-*.txt`，包含所选周期全部留存系统记录，按时间从旧到新，不随筛选截断。
文件未脱敏，导出后不受日志轮转管理；分享前请检查，使用后自行清理。

## 休眠黑屏与紧急显示恢复

配套更新 `planux-powerd` 与 Plaos 原生 `libqplaos-drm.so` 后，在使用桌面锁的本机会话中，
如果主机仍在运行但内屏黑屏，可在**同一把键盘**上按住 Ctrl、左 Alt 和 Shift，再按一次 B。
此操作会锁屏，需要重新验证身份。电源服务不直接操作 DRM、不重置 GPU，也不请求休眠。
只有收到合成器的锁屏确认后，才要求跳过内屏复用并通过原有显示重建流程重新验证锁屏帧。
请求间隔至少 10 秒，等待确认和回读合计最多 8 秒，超时仅停止等待，不代表 GPU 已复位。
该组合键不能从关机或磁盘休眠中开机，也无法修复内核或合成器完全无响应的情况。

在系统日志中取消故障筛选，查找 `planux-powerd: display` 和 `planux-powerd: panel`：

- `manual-sleep`、`manual-hibernate`、`idle`、`critical`、`lid` 是请求来源；
  `sleep-return` 表示调用返回，可能取消或失败，需结合 errno、休眠恢复计数和内核 PM 记录判断。
- 非合盖路径记录进入前与回读后的 eDP、DPMS、NVIDIA 背光和恢复计数，`?` 表示不可用。
  合盖沿用已有的提前释放锁和合盖历史，不等待该回执。
- `recovery-key` → `rebuild-requested` 是收到快捷键并通过锁屏确认；`lock-verified` 或
  `rebuilt-verified` 表示普通或强制重建后的锁屏帧通过 KMS 验证，不证明物理背光已经点亮。
  耗时从请求紧急恢复或发送唤醒通知开始，不是从按下电源键开始。
- `lock-timeout`、`readback-timeout`、`readback-failed` 和 `no-receipt` 分别表示未等到锁屏、
  未等到回读、回读失败或中断、未获得有效回执（含旧版插件）。不能据此直接归因于 NVIDIA。
- `retained-frame-failed` 表示复用内屏时锁屏帧验证未通过，安全清屏已通过，准备完整重建。
  它不是完成回执，也不会重置 8 秒期限。之后的 `rebuild-timeout` 表示未等到重建验证，
  只有 `rebuilt-verified` 才表示重建验证通过。紧急快捷键请求重建后也遵循这一规则。
- 显示阶段的异常按错误优先级写入内核日志，沿用日志服务的限流与同步策略。`errno` 可能是
  电源服务对回执状态的归类（如 EIO、EPROTO、ETIMEDOUT），不一定来自显卡驱动。
