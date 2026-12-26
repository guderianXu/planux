# Planux 与 Plaos 空闲性能基线

`planux-bench` 在采样开始和结束时各读一次 Linux 计数器，中间休眠。默认采样 60 秒，可指定 1 到 86400 秒。工具只向标准输出写报告，不需要常驻进程。

## 采样与比较

在同一台机器上，固定显示器、分辨率、刷新率、亮度、电源模式、网络和应用集合。登录并等后台启动任务结束后，在可写目录中运行以下命令。采样期间让终端保持静止，避免鼠标移动或通知影响结果。

```sh
planux-bench idle 60 > before.txt
# 应用改动后，在相同条件下重新测量
planux-bench idle 60 > after.txt
planux-bench compare before.txt after.txt
```

每个版本建议测三次，比较各指标的中位数，同时保留单次报告和构建版本。报告首行记录采样时长、在线 CPU 数、内核、合成器进程名、合成器与 Shell 渲染后端、电池状态。首行不同，比较命令会列出差异并停止。它无法自动核对亮度、外接设备和后台应用。跨桌面方案比较时分别保留原始报告。

可以在已有命令行环境和 Plaos 原生会话中分别采样。没有桌面进程时仍会报告系统指标。建议用运行桌面的用户采样，避免进程信息因权限而缺失。

## 指标含义

| 指标 | 口径 |
|---|---|
| `system_cpu_pct` | 全机 CPU 忙碌时间占比，满载为 100%。空闲和 I/O 等待不计入忙碌时间 |
| `context_switches_per_s` | 全机每秒上下文切换次数，不能直接换算为唤醒次数或耗电量 |
| `mem_available_mib` | 结束时内核估计可供使用的内存 |
| `shell_cpu_pct`、`compositor_cpu_pct` | 进程 CPU 时间除以实际采样时长，单核满载为 100%，多线程可以超过 100% |
| `*_pss_mib`、`*_pss_delta_mib` | 进程按比例分摊共享页后的内存，分别为结束值和本次采样内的变化量。不能单凭一次增长判断内存泄漏 |
| `battery_w` | 同一块系统电池两次 `energy_now` 读数的差值折算为平均放电功率，单位为瓦。建议在持续放电时采样 300 秒以上 |

比较表中 `delta` 为后一次减前一次，CPU 的差值单位是百分点。缺测显示 `NA`。例如，进程发生重启或存在多个同类进程时不计算该进程的增量。内核未提供可读的 `smaps_rollup` 时无法报告 PSS。充电、多块系统电池、缺失能量计数或读数没有下降时不估算功率。工具只检查两个端点，期间应保持供电方式不变。检测到挂起或渲染环境切换时，请重新采样。

## 空闲优化与验证

- Dock 复用 `RuntimeServices` 提供的设置写入后刷新。正常状态下每 30 秒检查一次外部改动，服务不可用时每 3 秒重试。隐藏、读取中或等待写入时暂停定时检查。直接修改外部设置文件可能需要等到下次检查。
- 桌面通过 `/proc/self/mountinfo` 的 `POLLPRI` 事件获取挂载表变化。后台扫描期间的新事件会合并为一次后续扫描，失败时保留已显示的卷并重试。

在仓库根目录执行以下 Linux 检查，无需构建系统镜像。

```sh
bash distro/tests/bench.sh
bash distro/tests/dock-windows.sh --idle
bash distro/tests/desktop-files.sh
```

第一项覆盖本机采样和固定计数器测试。第二项用实际 Dock 组件和可计数的设置服务替身验证空闲读取、状态回传及失败重试。去掉 `--idle` 可在离屏环境检查窗口快照与进程退出。第三项覆盖桌面文件和挂载卷更新，环境要求见[桌面文件说明](desktop-files.md)。

## 原生测试的 Qt 版本

Plaos 通用桌面组件的最低版本是 Qt 6.4。原生会话和 Wayland 合成器要求 Qt 6.12.0。下文较早的 Qt 6.4.2 数据来自 WSL 宿主环境里的独立组件测试，不能据此判断系统镜像中的 Qt 版本。

原生启动、Vulkan 客户端、帧调度和栅栏测试会显示所用的宿主 Qt 版本。它们优先选择当前构建目录或已有桌面缓存中的 Qt 6.12.0，也可通过 `PLANUX_QT_HOST` 指定带有 `bin/qmake6` 和 `lib/pkgconfig` 的宿主前缀。前面三项在找不到 6.12.0 时会标明兼容性测试。栅栏测试依赖 Qt 私有头文件，要求编译和运行时均使用 6.12.0。

## Vulkan 客户端图像交接

Plaos 原生 Vulkan 会话启用 GPU 客户端。PlaOS 的 GPU 客户端提交逻辑让同一个合成器客户端导入服务在渲染线程上复用一对命令缓冲和栅栏。每次接收或归还 DMA-BUF 仍重新录制当前图像的屏障，提交后等待该次栅栏完成。等待失败时禁止复用。输出端继续使用独立的逐图像提交资源。

在 Linux 上安装 C++17 编译器、pkg-config、Qt 6 Core、GBM、libdrm、Vulkan 开发包和 Vulkan 驱动。使用支持 `VK_EXT_queue_family_foreign` 与 `VK_KHR_external_memory_fd` 的设备。安装 Khronos 验证层后可运行以下测试。

```sh
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation bash distro/tests/vulkan-client.sh
```

测试在临时目录编译 PlaOS 源码，使用两张合成图像交替接收和归还，分别在每次完成后销毁资源或保留资源。通过链接器包装 Vulkan 函数，统计实际分配调用。另测栅栏创建失败、未完成提交的重复使用保护和输出端提交。2026-12-12 在 WSL 2 的 Mesa Lavapipe 上启用验证层，得到以下结果。

| 策略 | 图像交接 | 命令缓冲分配 | 栅栏创建 |
|---|---:|---:|---:|
| 每次销毁 | 512 | 512 | 512 |
| 完成后复用 | 512 | 1 | 1 |

测试没有连接 Wayland 生产者或物理显示器。它验证了分配次数和资源生命周期，帧时间和功耗需要在实机上单独测量。

在原生会话中可用下面的命令检查当前渲染路径和累计计数。固定分辨率和刷新率，运行同一段 GPU 客户端滚动或窗口拖动操作，比较操作前后的差值。

```sh
cat "$XDG_RUNTIME_DIR/renderer.status"
jq '.gpu_client_dmabuf | {imports, acquires, releases, failures, client_barrier_allocations, client_barrier_reuses, ownership_queue_wait_scope, ownership_queue_wait_distribution}' "$XDG_RUNTIME_DIR/plaos/vulkan.json"
```

先确认 `imports` 非零且交接次数持续增加。正常情况下首次提交创建一对资源，之后主要增长的是 `client_barrier_reuses`，`failures` 应保持不变。启动合成器前设置 `PLAOS_LOGIN_TIMING_TELEMETRY=1` 可采集等待分布。标记为 `fence_wait_only` 的数据只计入栅栏等待，旧版本还计入了栅栏创建、队列提交和销毁等开销，两种口径不能直接比较。

## Vulkan 空闲帧调度与平台状态

PlaOS 的事件驱动调度让原生 Vulkan 会话在首帧呈现、暂停、恢复等状态切换时立即发布平台状态。后续帧、指针移动和硬件光标计数变化共用一个 250 毫秒的单次定时器。连续事件不会推迟已安排的写入。最后一次更新完成后定时器停止，写入失败可再尝试一次。启用 `PLAOS_LOGIN_TIMING_TELEMETRY` 的采样会话和软件渲染会话仍使用周期定时器。没有状态文件路径时不用定时器。

输出可用通知在 GUI 线程执行现有的帧调度检查。只有场景需要绘制且没有待完成的呈现时，才会安排单次帧定时器。回调内不会直接渲染，也不会把可用通知当作呈现完成。

在安装 Qt 6 Core 开发包、`qmake6`、`moc` 和 C++17 编译器的 Linux 环境运行以下回归。

```sh
bash distro/tests/vulkan-pacing.sh
bash distro/tests/plaos-native.sh
```

第一项将渲染器的调度方法直接编入 Qt 事件循环测试。要运行历史对照，可将 `PLAOS_PACING_BASELINE` 指向此前版本的 `compositor_vulkan_renderer.cpp`。2026-12-12 在 WSL 2 上，向无变化场景发送 512 次可用通知，额外投递的 Qt 调用从 512 次降至 0 次，两组都没有触发绘制。平台计时器在 1.1 秒静止窗口中，周期模式触发 4 次，按需模式触发 0 次。连续 512 次更新合并为一次，读取到最后的计数。第二项用模拟输出验证启动、首次呈现检查和回退。

这些计数只覆盖被测的 Qt 事件和定时器。实机测空闲功耗时应取消设置 `PLAOS_LOGIN_TIMING_TELEMETRY`，保持输入和画面静止。在最后一次更新后等一秒，再对照 `$XDG_RUNTIME_DIR/plaos/platform.json` 的修改时间和 `presentedFrames`。鼠标移动可以只更新光标计数，不必增加桌面呈现次数。

## Vulkan 栅栏与显示提交

PlaOS 原生输出模块把原生输出的第一次栅栏检查安排在下一轮 Qt 事件循环。已经完成的提交可直接进入显示队列。对于尚未完成的 Vulkan 栅栏，一个可复用的工作线程负责等待，GUI 线程收到通知后再检查图像所有权、撤销状态和提交标识。只有仍有效且已完成的帧才能交给 KMS。显示完成仍由实际翻页事件确认。

原来的 1 毫秒定时器只在有待处理的提交时轮询。新路径保留 2 秒超时保护。只有不能提供可等待栅栏的适配器仍按 1 毫秒重试。拆除图像池时先等工作线程结束，再释放栅栏和设备资源。

以下测试需要 Qt 6.12.0 Core、Gui、DBus 和私有开发头文件，C++20 编译器，Vulkan、GBM、libdrm、libinput 和 xkbcommon 开发包。测试用 Vulkan 1.2 时间线信号量控制 GPU 工作何时完成。该信号量只用于测试，不会增加原生会话的设备要求。

```sh
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation bash distro/tests/vulkan-fence.sh
```

测试使用真实 Vulkan 队列与栅栏，替代图像池和 DRM 显示设备，编译当前分配器。要运行历史对照，可将 `PLAOS_FENCE_BASELINE` 指向旧版 `vulkan_output_platform.cpp` 的绝对路径。2026-12-12 在 WSL 2、Qt 6.12.0 和 Mesa Lavapipe 上，人为延迟约 40 毫秒的一次对照中，GUI 定时器触发 36 → 1 次，栅栏状态查询 36 → 2 次，后台等待 0 → 1 次，两组都只提交一次。栅栏预先完成时，两组均只检查一次，新路径没有启动后台等待。

轮询次数随调度负载变化。测试还覆盖撤销、暂停、等待超时和设备丢失。上述数字用于验证事件处理次数，无法推算真实 GPU 的呈现延迟、帧率或功耗。

## Vulkan 合成器局部重绘

原生 Vulkan 输出默认启用局部重绘。合成器合并同一 GPU 客户端在采样前提交的 Wayland 损伤区域，映射到输出像素并向外扩一像素，覆盖线性过滤和小数坐标。无法精确换算的源裁剪或翻转会扩大到整个窗口内容。

窗口平移时，合成器合并窗口新旧位置的可见边界，包括标题栏、阴影和超出父窗口的可见子项。同帧移动多个窗口或更新客户端内容时，用覆盖所有变化的最小外接矩形裁剪。每张输出图像记录上次绘制的帧号，复用时将最多五个中间帧的变化一并补画，支持 2、4、6 张图像轮换。局部绘制保留裁剪框外的颜色，框内从背景开始重画，恢复旧位置露出的内容和上层透明叠加。

首次使用、历史不足、修复矩形达到屏幕面积的 50%、缩放旋转或无法定位的场景变化都会触发全量重绘。需要预处理的特效、无法确认不透明底色、非单位像素比例、截图和输出颜色或布局变换也走全量路径。50% 是初始策略，可用实机数据重新评估。

对照时在启动合成器前设置环境变量 `PLANUX_VULKAN_DAMAGE=0` 并重新登录，恢复默认时移除该变量。保持窗口位置和显示配置一致，重复小区域更新，比较操作前后计数器的差值。

```sh
jq '.damage' "$XDG_RUNTIME_DIR/plaos/vulkan.json"
```

`partial_enabled` 表示开关状态，`fallback_reason` 说明回退策略。`full_redraws` 和 `partial_redraws` 记录两类绘制次数，其中 `partial_moves` 只统计本帧包含窗口平移的局部绘制，每帧最多计一次。`last_clip` 按 x、y、宽、高记录最近的裁剪框，全量时为四个零。`pixels_outside_clip` 累计局部帧中裁剪框外的像素数，不能直接换算为显存流量或功耗。

独立测试使用已有的 Planux x86_64 glibc 工具链和启用 Vulkan 的 Qt 6.12.0，需可用的 Wayland 会话和 Vulkan 驱动。脚本在临时目录读取 PlaOS 源码，有 Mesa Lavapipe 且未指定驱动时优先使用它。验证层需单独提供，计时请关闭验证层。

```sh
bash distro/tests/vulkan-damage.sh
bash distro/tests/vulkan-damage.sh --sync-validation
bash distro/tests/vulkan-damage.sh --profile
```

`--sync-validation` 要求主机提供 Khronos Vulkan 验证层，并启用同步校验。验证层缺失、出现同步错误或像素不一致时，测试会失败。可以同时传入 `--profile` 覆盖连续提交路径，启用校验时的耗时不用于性能比较。

Planux 的 [Qt 6.12 Vulkan 补丁](../distro/patches-desktop/qt6base/6.12.0/0003-vulkan-color-attachment-sync.patch) 让颜色附件屏障覆盖局部重绘时的读取，并让清屏操作沿用纹理屏障已设置的布局。回归测试使用实机上已安装的 Qt 或指定 SDK 的现有 Qt 库。测试过程中不重新链接 Qt。用 `PLANUX_TEST_NATIVE_QT=1` 选择本机库，用 `PLANUX_TEST_NATIVE_QT=0` 选择 SDK。

2026-12-13 在 WSL 2 和 Mesa Lavapipe 上，同一测试程序使用旧 QtGui 时报告 34 条先写后读冲突（`READ_AFTER_WRITE`）和 1 条连续写入冲突（`WRITE_AFTER_WRITE`）。换用修复后的 QtGui，两项均为 0，逐像素对照通过。

2026-12-13 在 WSL 2、Qt 6.12.0 和 Mesa Lavapipe 上，两张 320×180 纹理轮换的 21 帧中，5 帧局部绘制、16 帧全量绘制，每帧与独立全量参考逐像素相同。另有测试故意少报变化范围，验证框内更新、框外保留旧值。测试还覆盖多次提交合并、历史失效、透明叠加、移动和隐藏恢复。

拖拽场景另测 18 帧，其中 7 帧局部绘制、11 帧全量绘制，逐像素对照全部通过。场景包含两个窗口同时移动、阴影越界、拖出屏幕、小数坐标、大幅跳转、缩放和半透明遮挡。另用独立的历史记录测试覆盖 2、4、6 张图像的循环复用和第 7 张图像触发的历史不足回退。

`--profile` 在 1920×1080 下先测试两种局部重绘场景，分别是逐帧改变一块 32×20 的内容，以及将 640×390 的窗口每帧向右移动 6 像素、向下移动 2 像素。每个场景按全量、局部、局部、全量的顺序测四轮。每轮预热 8 帧，统计 60 帧从设置渲染目标到 `endFrame()` 返回的时间，另读回末帧校验。上述环境中关闭验证层后的一次运行结果如下。

| 绘制方式 | 两轮中位数（毫秒） | 两轮 P95（毫秒） |
|---|---|---|
| 内容更新，全量 | 4.026、4.408 | 6.339、6.789 |
| 内容更新，局部 | 3.046、2.931 | 3.502、3.395 |
| 窗口拖拽，全量 | 4.314、3.841 | 5.278、5.518 |
| 窗口拖拽，局部 | 3.067、2.940 | 3.680、3.404 |

这组数据只覆盖 Qt Quick 离屏渲染，使用 CPU 软件 Vulkan 驱动，受宿主机负载影响。测试没有经过真实客户端 DMA-BUF 导入、硬件 GPU 和 KMS 翻页，无法据此推算桌面帧率、呈现延迟或功耗。

## Vulkan 窗口遮挡剔除

原生输出默认启用遮挡裁剪。Qt Quick 同步后，合成器按从前到后的顺序合并 GPU 客户端表面的不透明区域。RGBX 内容可以覆盖整个矩形。带透明通道的内容只采用与当前缓冲区匹配、无需缩放或翻转的 Wayland 不透明区域，保留孔洞。线性过滤时只接受整面不透明的声明。半透明父项、局部裁剪、旋转、缩放和小数平移的表面不贡献遮挡。

完全被覆盖的客户端绘制节点会被跳过。部分露出的窗口按下文的可见区域裁剪。标题栏、阴影和子窗口仍按各自的层级绘制。客户端缓冲区继续更新，移动前景窗口后可以直接显示最新内容。截图、独立图层和无法确认绘制顺序的场景保留原绘制路径。

在启动合成器前设置 `PLANUX_VULKAN_OCCLUSION=0` 可关闭剔除，与 `PLANUX_VULKAN_DAMAGE` 独立。实机对照时固定显示配置和客户端负载，在相同时间内反复覆盖、移开前景窗口，比较两次采样间的计数增量。

```sh
jq '.occlusion, .damage' "$XDG_RUNTIME_DIR/plaos/vulkan.json"
```

`tested_surfaces` 和 `culled_surfaces` 分别累计参与判断和被剔除的表面次数。`culled_logical_pixels` 累计被跳过的表面逻辑面积，可能包含屏幕外区域、重复覆盖和局部重绘范围外的像素，不能直接换算为 GPU 利用率或节电量。

2026-12-13 在 WSL 2、Qt 6.12.0 和 Mesa Lavapipe 上，启用 Vulkan 验证层的 25 帧遮挡测试与独立全量参考逐像素相同，共剔除 11 次，6 帧保留局部重绘。测试覆盖两窗联合遮挡、一像素缝隙、透明区域孔洞、层级变化、裁剪、变换、特效预处理和持续更新后的重新露出。

`--profile` 的 `overlap` 场景关闭局部重绘，用九层 1920×1080 的混合矩形模拟重叠窗口，每帧前景覆盖八层背景。按关、开、开、关的顺序测试，预热和采样方式同上。此次软件 Vulkan 离屏测试的每轮末帧均与参考一致。真实 GPU 负载、DMA-BUF 导入和功耗仍需实机测量。

| 遮挡剔除 | 两轮中位数（毫秒） | 两轮 P95（毫秒） |
|---|---|---|
| 关闭 | 5.619、5.635 | 6.447、6.515 |
| 开启 | 3.342、3.251 | 4.035、3.766 |

### 部分遮挡与局部重绘

合成器先根据当前输出缓冲区的历史计算补画范围，再从窗口矩形中减去前景的不透明区域，将剩余区域与补画范围求交。即使窗口仍露出一角，只要这次需要补画的部分全部被盖住，就可以跳过该客户端的绘制。独立输出使用本屏的逻辑视口。

对具有一比一纹理映射的 GPU 客户端，合成器将交集中的矩形连成一条三角形带，保留原纹理坐标映射。只有局部重绘裁剪起作用时沿用原有的共享裁剪框。可见区域超过 16 个矩形，或存在缩放、翻转、非单位像素比例或输出颜色映射时，保留原始几何。16 是控制顶点数量和 CPU 开销的初始上限。

设置 `PLANUX_VULKAN_PARTIAL_OCCLUSION=0` 并重新登录，可单独关闭部分剔除。对照时保持整窗剔除和局部重绘开启。查看 `.occlusion` 中这些累计值的增量。

| 字段 | 含义 |
|---|---|
| `trimmed_surfaces` | 按可见矩形绘制的表面次数 |
| `covered_repairs` | 窗口仍部分可见，但本次补画范围被完全遮挡的次数 |
| `partial_skipped_pixels` | 上述两类操作在补画范围内额外跳过的逻辑像素，按表面累加，不含整窗剔除 |
| `fragmented_fallbacks` | 可见矩形超过上限而恢复原始几何的次数 |

2026-12-13 在 Qt 6.12.0 和 Mesa Lavapipe 上开启 Vulkan 验证层，`cutout` 场景 22 帧与全量参考逐像素一致。14 帧采用局部重绘，14 次裁剪表面，1 次跳过被完全覆盖的补画范围，累计额外跳过 43,181 个逻辑像素。测试覆盖分离的纹理片段、透明孔洞、碎片回退、前窗移开后静止后窗的恢复，以及两张输出缓冲区交替使用。

`--profile` 的 `cutout` 场景使用 1920×1080 输出，六层带透明度的全屏纹理前有一个 930×640 的不透明窗口。两组均开启局部重绘和整窗剔除，每帧改变 1200×720 的背景区域和前窗颜色。仅切换部分剔除，按关、开、开、关测试，每轮预热 8 帧、采样 60 帧并校验末帧。

| 部分遮挡剔除 | 两轮中位数（毫秒） | 两轮 P95（毫秒） |
|---|---|---|
| 关闭 | 5.003、5.804 | 5.902、7.117 |
| 开启 | 3.387、3.301 | 4.055、3.745 |

本次两轮中位数的均值降低约 38%。测试断言每帧额外跳过 6 × 930 × 640 个逻辑像素。数据来自 WSL 2 上的软件 Vulkan 离屏渲染，未测量硬件 GPU 利用率、KMS 呈现延迟或功耗。

## 全屏应用直接扫描输出

原生 Vulkan 会话默认尝试 Direct Scanout。合成器完成 Qt 场景同步后，检查最前方是否为覆盖整屏的不透明 XDG 全屏客户端。符合条件时，平台将该客户端的 DMA-BUF 注册成 DRM 帧缓冲并提交主平面翻页，跳过这帧的 Qt Quick 合成绘制和合成图像的 Vulkan 呈现屏障。仍保留场景同步、原生目标获取及 Qt 帧的开始和结束。

扩展桌面按屏幕独立判断。主屏全屏游戏直出时，副屏可以继续按自己的刷新率进行 Vulkan 合成。副屏的缩放或旋转不会单独阻止主屏直出。游戏也可以在符合条件的副屏直出。各屏独立记录翻页、客户端缓冲引用和拒绝后的重试时间。

直出要求该屏连接到渲染 GPU、硬件光标可用、无旋转，且客户端与屏幕像素一比一对齐。客户端须提供生产者栅栏已就绪的单平面 XRGB8888 缓冲，或对整面声明不透明的 ARGB8888 缓冲。后者按 XRGB8888 导入，要求主平面接受对应的格式和修饰符。镜像或重叠输出、跨屏窗口、可见弹窗或面板、无法证明与该屏分离的前景特效、截图、颜色变换和不支持的设备状态都会触发保守合成。

默认桌面继续为全屏应用预留顶部菜单带。占用部分屏幕的窗口不符合直出条件。实机对照时，可在两次启动中都使用内核参数 `planux.fullscreen=exclusive` 让应用铺满屏幕，分别配合 `planux.direct_scanout=0` 和 `planux.direct_scanout=1`。也可在启动原生会话前设置 `PLANUX_FULLSCREEN_COVERS_MENU=1` 和 `PLANUX_DIRECT_SCANOUT=0` 或 `1`。省略全屏选项或设置 `planux.fullscreen=reserved` 可恢复预留菜单带的布局。铺满屏幕时，Shell 在菜单、Dock、通知等都收起后才停绘透明面板，边缘悬停输入仍保留。

KMS 拒绝导入或翻页时，合成器在原帧重新同步客户端并绘制，一秒内不重复尝试直出。成功排队后，只有匹配当前提交身份和设备代次的 KMS 事件才计为完成。旧帧缓冲和客户端引用保留到下一次翻页确认替换，或输出安全退役。恢复合成时先全量修复，防止复用直出前的旧画面。

```sh
jq '{direct_scanout, render_outputs, native_present_completions, damage}' "$XDG_RUNTIME_DIR/plaos/vulkan.json"
bash distro/tests/vulkan-damage.sh
bash distro/tests/vulkan-fence.sh
bash distro/tests/vulkan-pacing.sh
bash distro/tests/plaos-scenes.sh
bash distro/tests/plaos-native.sh
```

比较固定时间内的计数增量。`direct_scanout.enabled` 仅表示开关状态，`queued` 和 `presented` 分别记录已提交和已确认的直出帧。`scene_blocked` 记录候选帧在最终场景检查中被拦下的次数，`kms_rejected` 记录平台拒绝候选的次数。前置条件不满足时不会产生候选。实机上应在同一全屏负载下记录 GPU 忙碌率、功耗与帧间隔，并检查唤出菜单、退出全屏、锁屏和唤醒后的画面。

双屏实测时，在主屏运行持续刷新的全屏游戏，同时在副屏拖动窗口。按 `render_outputs[].name` 对比两次采样。主屏的 `directPresented` 应增长，副屏的 `presented - directPresented - overlayPresented` 应增长。在主屏打开覆盖游戏的菜单，确认下一次合成翻页后 `directActive` 变为假，副屏仍然刷新。关闭菜单后检查直出恢复。`directPending` 只表示正在等待直出翻页，`directQueued` 和 `directRejected` 分别累计该屏接受和拒绝的直出提交。独立测试使用模拟 KMS 回调，真实显示器和驱动的兼容性、延迟及功耗需要在实机测量。

2026-12-13 在 WSL 2、Qt 6.12.0 和 Mesa Lavapipe 上测试了 12 帧场景切换，其中 4 帧模拟接受直出，8 帧通过 Vulkan 合成并读回像素。独立分配器测试注入了过期事件、尺寸和格式不符、KMS 拒绝及正常翻页，检查了同帧回退和缓冲区释放顺序。这里没有实际 KMS 主平面翻页或硬件 GPU 功耗数据。

## 副屏视频硬件叠加

扩展桌面默认允许副屏使用 DRM Overlay Plane。副屏先用 Vulkan 绘制一帧完整桌面。之后若只有一个不透明窗口更新缓冲，合成器保留当前桌面帧，只替换叠加层的帧缓冲。主屏仍可独立直出。此路径保留 Qt 场景同步和帧获取，跳过副屏本次合成绘制。判断依据是缓冲和场景条件，其他满足条件的持续更新窗口也可使用。

适用范围为连接到渲染 GPU 的副屏、无旋转和缩放、位置及尺寸稳定的表面。窗口化 XDG 顶层仍支持单平面 XRGB8888 或整面声明不透明的 ARGB8888，RGB 全屏应用按 Direct Scanout 条件处理。NV12 和 P010 可来自窗口化或全屏的 XDG 顶层，也可来自它的直接视频子表面。浏览器如果已将网页和视频合成一张 RGB 纹理，合成器无法从中提取原始视频帧。

首次提交要求驱动支持原子模式设置、有匹配格式的空闲叠加层、可验证的桌面与光标层序并通过试提交。其他场景内容变化、遮挡、无法排除的透明面板或特效、跨屏、截图和颜色转换都会保留或恢复合成。KMS 拒绝后在同帧绘制，当前屏一秒内暂停叠加尝试。恢复合成时在一个原子提交中切换主平面并关闭叠加层，翻页确认后才释放上一个视频缓冲。

### 硬解帧直送与颜色限制

播放器通过 linux-dmabuf 提交解码器导出的 NV12 或 P010 缓冲，保留每个内存平面的偏移、步幅和完整的 64 位 DRM Modifier。要求宽、高和输出内的左上角坐标均为偶数，源与目标大小一致。合成器检查生产者栅栏并将原始描述符导入 DRM 帧缓冲。叠加成功时无需将像素下载到 CPU、转成中间 RGB 帧或重绘副屏。客户端须等到 `wl_buffer.release` 才能回收解码表面。

仅按 **BT.709 有限范围 SDR** 解释输入。当前协议路径没有逐帧色彩元数据，P010 只表示 10 位存储。HDR、BT.2020、BT.601 或全范围内容须由播放器先转换或选择其他输出方式。KMS 需要可设置或已固定为匹配值的 `COLOR_ENCODING` 和 `COLOR_RANGE`。

### DRM Modifier 协商

| 布局 | 接收条件 | 遮挡或截图时的 Vulkan 回退 |
| --- | --- | --- |
| LINEAR | 两个平面可共用或分属不同的 DMA-BUF，Vulkan 支持两个分量的导入和过滤 | 直接采样原缓冲的 R8/RG8 或 R16/RG16 视图 |
| 平铺或压缩 | 同一 DMA-BUF 的 2 至 4 个内存平面，修饰符一致，平面数与 Vulkan 报告相符，副屏叠加层明确支持该组合 | 以完整的多平面图像导入，仅在合成时通过 GPU 复制亮度和色度到可采样纹理，由驱动处理压缩元数据 |

合成器按像素格式和修饰符精确匹配同一渲染设备上副屏叠加层的 `IN_FORMATS` 与 Vulkan 外部图像导入能力。缺失或无效的能力表不会启用非线性布局。Wayland linux-dmabuf v4 优先发送带 `SCANOUT` 标志的候选组合，热插拔或唤醒后若能力变化则重新发送反馈。v3 客户端在绑定时获取列表，必要时重连刷新。应用仍需导出已协商的布局。未知修饰符、分散在不同内存对象的非线性布局和不匹配的元数据平面无法按线性缓冲处理。

选择某块屏幕后，首次叠加和修饰符切换都要通过该屏的 KMS 原子试提交。相同布局连续播放时只替换帧缓冲。已导入的帧遇到试提交失败时可在同帧回退。设置 `PLANUX_VIDEO_MODIFIERS=0` 可仅保留线性 YUV，设置 `PLANUX_YUV_DMABUF=0` 可关闭两种 YUV 格式的公布。

桌面配置通过 Gallium VA 启用 Radeon 视频加速和 FFmpeg VA-API，Intel 配置另选用 Intel Media Driver。实际可用性取决于显卡、驱动、编码格式和播放器的导出方式。已有安装和旧的 FFmpeg 缓存不会因源码修改而自动生效。

在有 FFmpeg 6.1 或更新版开发库、libdrm、Wayland 客户端开发库、wayland-scanner 和 wayland-protocols 的 Linux 环境中，可运行以下独立测试。无参数时仅检查 DRM PRIME 描述符与引用释放。实机测试在 Plaos 会话中运行，使用明确标记为 BT.709 有限范围的逐行 SDR 视频，将测试窗口移至副屏并保持原始尺寸。第二个参数也可指定直接输出 DRM PRIME 的 FFmpeg 解码器名称。测试客户端拒绝软件帧和间接映射，退出时核对已提交和已释放的缓冲数。客户端成功提交后还需核对翻页计数才能确认命中硬件叠加。

```sh
bash distro/tests/plaos-yuv.sh
bash distro/tests/plaos-yuv.sh "$VIDEO_8BIT" /dev/dri/renderD128
bash distro/tests/plaos-yuv.sh "$VIDEO_10BIT" /dev/dri/renderD128
```

### 实机基线

实机比较布局协商时，保持 `PLANUX_OVERLAY_PLANE=1`，在会话启动前分别设置 `PLANUX_VIDEO_MODIFIERS=0` 和 `PLANUX_VIDEO_MODIFIERS=1`。若强制 LINEAR 后测试客户端无法提交该视频，记录为不兼容。要单独比较同一非线性布局下的合成开销，保持修饰符协商开启，再对比 `PLANUX_OVERLAY_PLANE=0` 和 `1`。主屏使用相同全屏负载，副屏使用相同窗口大小、视频和播放时长，保持其余桌面静止。采集两次计数差值，并同步记录 GPU 忙碌率、功耗和丢帧。

```sh
jq '{overlay_plane_enabled,
    video: (.gpu_client_dmabuf | {nv12_linear, p010_linear, video_buffers, video_texture_pairs,
        video_modifiers, modified_video_buffers, modified_video_copies, modified_video_rejected}),
    outputs: [.render_outputs[] |
    {name, directPresented, overlayActive, overlayPending, overlayQueued,
     overlayPresented, nv12Presented, p010Presented, modifiedVideoPresented, overlayBlocked, overlayRejected,
     composited: (.presented - .directPresented - .overlayPresented)}]}' \
    "$XDG_RUNTIME_DIR/plaos/vulkan.json"
bash distro/tests/plaos-displays.sh
bash distro/tests/vulkan-fence.sh
bash distro/tests/vulkan-client.sh
bash distro/tests/vulkan-damage.sh
bash distro/tests/vulkan-pacing.sh
```

`nv12_linear` 和 `p010_linear` 表示合成器的格式支持。`video_buffers` 统计成功创建的 YUV 缓冲，`video_texture_pairs` 统计为 Vulkan 创建的双纹理包装，两者都可能因缓冲复用而与帧数不同。

`video_modifiers` 列出协商的非线性组合，修饰符以十六进制字符串保存。`modified_video_buffers`、`modified_video_rejected` 和 `modified_video_copies` 分别统计非线性缓冲创建成功、导入阶段拒绝和 GPU 回退复制。只有目标输出的 `modifiedVideoPresented` 增长才能确认非线性帧已通过叠加层翻页。它与按格式统计的计数重叠。单视频、固定布局实测时，可用同一时段内该计数的增量除以播放器实际提交的非线性帧数估算命中率，不要用缓冲创建次数作分母。

独立测试用模拟 KMS 检查 Intel Y 平铺、Gen12 媒体压缩 CCS、跨 64 项的格式掩码、错误属性表和布局切换。软件 Vulkan 用多平面测试图像检查两种格式回退后的字节与颜色。测试没有使用物理显卡的压缩解码器或显示引擎。

`overlayQueued` 表示提交已接受，`overlayPending` 表示等待翻页。只有匹配的翻页事件才能使 `overlayPresented` 增长、`overlayActive` 生效。`nv12Presented` 和 `p010Presented` 是其中按格式统计的子集，计算合成帧数时只扣除一次。`overlayBlocked` 统计最终场景检查拦下的候选，`overlayRejected` 统计平台拒绝。未通过前置筛选的帧不会增加这两个计数。拖动播放器、显示覆盖窗口、截图和锁屏唤醒后，检查桌面及视频没有残影。独立回归使用软件 Vulkan 和模拟 KMS，无法据此推算真机节电幅度。

## 壁纸内存、后台动画与背景采样

顶栏在新壁纸解码成功后释放旧图，加载失败时仍显示上一张可用的壁纸。只有需要壁纸图层的可见面板才会请求高清资源。Dock 和控制中心的玻璃组件在不可见时解除背景纹理绑定，恢复时重新采样。触控板设置沿用 `AppWindow.presentationVisible` 判断窗口是否正在显示。窗口隐藏时暂停该页的数据订阅，演示区域完全滚出视口时也会停止动画绘制。

在 Linux 上安装 Qt 6 Quick、Controls、Shapes、QtTest QML 模块、SVG 插件、`qmake6`、`qmltestrunner`、`qsb`、Xvfb、xauth、Python 3 及 Vulkan 和 OpenGL 驱动。下列命令在临时目录中验证 PlaOS 源码，优先测试 Vulkan，再运行软件渲染和 OpenGL。设置 `PLANUX_TEST_API=vulkan` 可单独测试 Vulkan。测试会校验 Qt 实际使用的图形 API，意外回退会导致测试失败。

```sh
bash distro/tests/desktop-idle.sh
PLAOS_IDLE_BASELINE=/path/to/previous/linux-desktop bash distro/tests/desktop-idle.sh --profile-before
bash distro/tests/desktop-idle.sh --profile
```

第一项验证壁纸切换、加载失败回退、玻璃背景恢复、触控板演示停绘和重新订阅。后两项分别使用指定的历史源码目录和当前源码目录。每组启动三个独立的 QML 测试进程，加载两张 3840×2160 合成壁纸，将触控板演示完全滚出视口，等待 350 毫秒后读取测试进程的 PSS，再统计一秒内该 Canvas 的 `painted` 信号次数。脚本输出各次读数和中位数。

这里的 PSS 包括 Qt 测试框架和同进程的渲染资源。绘制计数只覆盖触控板演示。Xvfb 下的 OpenGL 可由软件驱动提供。实机显存占用、整机功耗和桌面帧率需要分别测量。

### 2026-12-12 组件基线

使用 Plaos `9e6a4dd` 和当前 Planux 补丁，在 WSL 2、Ubuntu 24.04、Qt 6.4.2 和 Xvfb 上串行运行两组对照。下表取各组三次独立启动的中位数。测试窗口为 900×540，壁纸解码宽度为 3840 像素。Qt 6.4 测试副本移除了较新版本的 `Popup.popupType` 声明，测试未打开菜单。

| 渲染路径 | 改动前 PSS | 改动后 PSS | 减少量 | 演示滚出视口后一秒内的绘制次数 |
|---|---:|---:|---:|---:|
| Qt Vulkan（Lavapipe） | 241.42 MiB | 180.13 MiB | 61.29 MiB | 25 → 0 |
| Qt 软件渲染 | 155.17 MiB | 91.35 MiB | 63.82 MiB | 62 → 0 |
| Qt OpenGL | 250.40 MiB | 188.50 MiB | 61.90 MiB | 79 → 0 |

Vulkan 行在加入菜单图标补丁后单独复测，使用与原生 Shell 一致的 `QSG_RENDER_LOOP=basic`。各行只比较同一后端启用和跳过 `0023` 的结果，未运行合成器的 DMA-BUF 客户端路径。不同的壁纸尺寸、图像缓存和驱动都会影响结果。日常回归检查以资源是否释放、隐藏时是否停绘、恢复后是否正确刷新为准。
