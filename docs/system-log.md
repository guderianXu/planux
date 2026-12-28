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
