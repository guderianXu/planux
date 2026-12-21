# Plaos 空闲负载与功耗验证

活动监视器继续按原周期采样。图表根据时间窗口和显示宽度更新视口，每次约移动一个逻辑像素，间隔限制在 40 到 250 毫秒。每核历史窗口的四列图表共享时钟。暂停或停止显示时不需要持续平移。

只有活动监视器的进程采样和 CPU 采样两个专用线程会在启动时调整亲和性。它们要求 Linux 同时报告 cpu_core 和 cpu_atom 掩码，且线程获准使用的每个 CPU 都能明确分类。只使用原允许集合中的能效核。单类核心、拓扑不明或设置失败时保留原调度。界面、合成器、共享线程池和用户程序不受此限制。

UEFI 内核保留 SMT、集群调度和 Intel 核心优先级，启用 HFI 硬件反馈和 RAPL 功耗接口。HFI 提供能力信息，不能据此断定任务已经迁移到能效核。

## 电源策略

在固件处于 balanced、Intel P-state 为 active 且存在输入设备时，planux-powerd 每 10 秒检查一次负载。最近一个周期消耗不足一颗逻辑 CPU，且接电静置至少 60 秒或电池放电静置至少 20 秒，才将 balance_performance 改为 balance_power。出现输入、负载超过阈值或退出平衡模式时，仅恢复仍由该服务管理的值。不会修改睿频开关、最高频率或功耗限制。

## 复测

- 运行 `bash distro/tests/idle-epp.sh` 验证恢复及外部设置保护。运行 `PLANUX_TEST_API=software bash distro/tests/desktop-idle.sh` 验证图表滚动、停止渲染和画布重绘次数。
- 在相同供电、屏幕亮度、窗口、刷新率和后台任务下交替测试。分别记录活动监视器关闭和打开时的结果。用两次 /proc/stat 的差值计算各核心忙碌时间，以 cpu_core 和 cpu_atom 的 cpus 文件分组。整机 CPU 百分比需按逻辑 CPU 总数归一化。
- 使用 power PMU 的 energy-pkg 事件，计数差乘该事件的 scale 后除以单调时间差，得到 CPU 封装平均瓦数。新内核也可读取顶层 intel-rapl 包的 energy_uj，按 max_energy_range_uj 处理回绕。不要重复累加子域。封装功耗不包含屏幕或独立显卡。
- 启动新内核后核对 uname -r、无线连接、显卡驱动和桌面登录。检查采样线程的 Cpus_allowed_list、空闲时的 energy_performance_preference 及键鼠输入后的恢复。记录完整桌面负载和封装功耗，单独报告离屏图表与临时切换 EPP 的结果。
