# Plaos 原生桌面会话

## 启动选择

Planux 桌面版默认通过图形登录界面进入 Plaos 原生会话。合成器和 Shell 默认使用
Vulkan。首次显示失败时，用 Plaos 软件渲染重试一次。纯命令行版仍进入控制台。

UEFI 默认写入 `planux.desktop=plaos`，保留 `--plaos` 选项以兼容原有输出文件名。

| 选项 | 行为 |
| --- | --- |
| `planux.desktop=plaos` | 登录后启动 Plaos，合成器和 Shell 默认使用 Vulkan |
| `planux.desktop=plaos planux.outputs=extend` | 从左向右扩展桌面，所有屏幕顶部对齐（默认） |
| `planux.desktop=plaos planux.outputs=mirror` | 在各屏共同支持的分辨率下镜像显示 |
| `planux.desktop=plaos planux.gpu=card1` | 指定 Vulkan 渲染卡，其他显卡仍可负责显示。卡号以本机为准 |
| `planux.desktop=plaos planux.render=software` | 使用原生 DRM 输出和软件渲染，仍由 Plaos 管理窗口 |

## 会话与设备

PID 1 选择会话，传给 `desktop-preview`。独立的 `planux-session` 包负责
桌面账户、密码配置和登录管理。`planux-session` 调用图形登录界面，
通过验证后准备用户运行目录、启动 seatd 和桌面服务。`planux-start-session`
切换到普通用户并通过 D-Bus 启动选定会话。锁屏、电源管理和诊断共用
`/run/planux-session`，与桌面服务控制目录 `/run/planux-desktop` 分开。
选中 Plaos 后由 `planux-run-plaos` 直接启动 `plaos-desktop-compositor`。
合成器创建 Wayland 显示，启动 `planux-plaos-shell` 并传入
`--qt-compositor-session`。

[Planux 远程桌面](../distro/package/planux-remote-desktop/README.md) 在系统层管理
控制台共享、同账号接管和独立会话。接管期间原合成器保留应用连接，实体屏幕保持锁定，
远程输出按连接协商的尺寸渲染。管理员配置并启用后，服务在登录界面之前启动，
控制台连接可在登录界面、物理桌面和原生锁屏之间切换。

登录前只运行 [Plaos 登录合成器](../3rdparty/plaos/linux-desktop/greeter-compositor/main.cpp)。
它以 `plaos-display` 身份通过 seatd 和 `plaos-drm` 管理显示与输入，使用软件渲染。
认证代理向 `planux-greeter` 用户的界面传递已连接的 Wayland 文件描述符，密码仍由代理校验。
登录、首次设置和安装界面共用这一通道。退出时先停止登录合成器，再释放 seatd，
认证成功或明确选择试用后才允许启动用户桌面。故障日志见 `/run/plaos-greeter.log`。

已安装系统停在普通登录界面时，合盖由登录代理与电源服务通过
`/run/planux-greeter-sleep.sock` 协调。两端核验对方的 root 身份和已安装的可执行文件。
电源服务仅在合盖且桌面锁屏接口缺失或拒绝连接时尝试此通道。已经连接的桌面若未能完成锁屏，
不会改由登录代理确认。等待验证的登录请求优先于新休眠请求。代理确认休眠后，连接存续期间
不进入 PAM，也不缓存登录请求供唤醒后重放。安装介质和首次设置不提供此接口。

## 桌面名称与升级

[PlaOS 正式源码](../3rdparty/plaos/linux-desktop/)直接定义桌面标识、QML 模块、原生会话与硬件适配。
发行版构建从 Git 固定的子模块版本导出 `linux-desktop`。开发工具与回归测试直接读取同一源码结构。
独立构建时可用 `-DPLANUX_DISTRO_DIR=/path/to/planux/distro` 指定配套公共组件和样式参数。
窗口样式仅生成在构建目录。详见[源码边界](../3rdparty/plaos/linux-desktop/docs/planux-source-integration.md)。

会话使用 `XDG_CURRENT_DESKTOP=Plaos`，Qt 平台和输入法插件分别使用
`plaos-drm` 和 `plaos-wayland`，访达导出 `org.plaos.Finder`。
升级时要一起更新 Shell、合成器、锁屏客户端、插件、会话脚本和依赖这些接口的应用。

首次启动新版会话时，[迁移程序](../distro/package/planux-desktop-preview/migrate-plaos)
导入缺失的桌面配置，并为已有的输入法词库、桌面数据和废纸篓记录建立链接。
已有的新配置优先。旧数据目录仍在使用，请保留。

## 声效与录音设备

原生登录会话通过 `planux-audio` 启动 PipeWire、WirePlumber 和
`pipewire-pulse`，供 ALSA 默认设备和 Pulse 客户端共用。切换渲染器时
保留同一组服务，注销时关闭。已有 `PULSE_SERVER` 的会话沿用指定服务。
没有安装 WirePlumber 的旧系统使用用户级 PulseAudio。

「系统设置 → 声效」按应用汇总尚未暂停的播放流。多路播放显示最高音量，
拖动滑块调整该应用的所有活跃流。已静音或音量为零的应用仍可恢复。
应用持续提交静音数据时也会列出，面板只读取流状态，不采集声音。
「输入」排除输出回听通道。切换默认输入后，已开始录音的应用可能需要重新选设备。

通过 SSH 排查时，先确认目标用户已经登录桌面。以下命令只读取当前会话。

```sh
id
cat /proc/asound/pcm
ls -l /dev/snd
export XDG_RUNTIME_DIR=/run/planux-session
export PULSE_SERVER=unix:$XDG_RUNTIME_DIR/pulse/native
pactl list short sources
pactl list short sink-inputs
```

只有 `auto_null.monitor` 时，声音服务没有提供真实输入。如果内核已列出
`capture`，检查当前用户能否读写 `/dev/snd/controlC*` 和录音节点
`pcmC*D*c`。旧系统账户需要管理员检查 `audio` 组成员关系，变更后重新登录。

在 Planux 实机运行 `bash distro/tests/audio-mixer.sh`，使用独立服务、虚拟设备和
离屏界面测输入切换、分组、音量、静音、应用退出和服务中断。实机验收另需检查
物理麦克风、USB 热插拔、扬声器和不同应用的实际播放。

## 设备与内屏亮度

Planux 打包时将 Plaos 原生 Qt 平台插件的设备获取方式切换到 libseat。
上游的 GDM/logind 入口继续保留在固定版本的子模块中。适配层沿用 Plaos 的设备
借用和代际校验，按设备号通过 udev 定位节点，由 seatd 打开。失去席位时先暂停
输入和显示，再确认停用。重新激活后重开设备并更新代际，全部就绪后恢复。

内屏亮度由控制中心、设置和亮度键共用。原生会话通过 `planux-desktopctl` 请求
当前登录用户的桌面服务写入背光设备。服务校验设备名并按该设备的最大值换算
10% 至 100% 的亮度。其他发行版保留 logind 接口。可通过
`bash distro/tests/desktop-brightness.sh` 在临时目录测试，测试不会调节真实屏幕。
席位连接丢失时结束会话。窗口、焦点、手势和应用菜单继续由 Plaos 管理。

## 多显卡与显示器

原生插件在登录时枚举 DRM 显卡、已连接的接口和显示模式。自动选择 Vulkan
渲染卡时，优先考虑连接内屏的可用显卡，其次考虑启动显卡。渲染节点必须可访问，
且相应驱动已安装。Planux 提供 AMD RADV 和 NVIDIA 官方驱动，Intel ANV 取决于
现有的 `PLANUX_DESKTOP_INTEL_IRIS=1` 配置。也可以指定没有直连显示器的独显，
由核显驱动内屏。切换渲染卡会影响整个会话，暂不支持按应用指定显卡。

每个接口分配独立的编码器和 CRTC。原生 Vulkan 多屏会话为每块屏幕分配两张
物理模式大小的 GBM 图像。跨卡时，接屏显卡只导入该输出的 DMA-BUF。
所有屏幕仍共用一个 Wayland 逻辑桌面。顶栏、Dock 和控制中心跟随主屏。窗口最大化和全屏按
窗口重叠面积最大的屏幕计算。
镜像模式允许各屏使用不同的刷新率。

### 刷新率和 VRR

在「系统设置 → 显示器」选中一块屏幕，点击刷新率即可在当前分辨率支持的模式
和「自动」之间切换。自动选择该分辨率下最高的逐行刷新率。手工配置可填写
`"refreshHz": 59.94`，省略或设置为 0 表示自动。重新接入时若没有匹配的模式，
会选用当前可用的模式，不强制生成显示时序。

每块屏幕根据自己的刷新率、绘制耗时和翻页时间戳安排下一帧，分别等待 GPU
栅栏并向对应的 CRTC 提交。已启用 VRR 的屏幕有新内容且空闲时即可提交，无需
等待预测的固定刷新时间。比如 60 Hz 屏幕仍在等待翻页时，144 Hz 屏幕可以
继续绘制和提交。可定位的应用内容更新只标记相交屏幕。跨屏窗口的 Wayland
帧回调跟随相交屏幕中刷新率最高的一块。

多屏时，每块显示器都有自己的 Qt Quick 窗口、场景树、渲染控制器和 QRhi 上下文。
第一个输出沿用负责输入、焦点和窗口管理的主场景，场景线程完成前置绘制后，
通过 Vulkan 信号量把纹理交给该屏的输出线程。其余屏幕各自在
`Plaos-<接口名>` 线程上同步场景图、记录绘制命令并提交，通常直接画到扫描缓冲区，
旋转或应用色彩配置时才使用中间纹理。一个场景正在绘制时，其他场景可以继续出帧。

主场景使用实时窗口列表，负责整个桌面的输入和焦点。各副屏维护自己的 QML 窗口列表，
按视口和窗口装饰范围增删组件，保留未变化的窗口。相邻两帧之间的多次移动只在该屏
准备好下一帧时更新一次布局。弹出菜单、子表面、动画和全局面板可能超出窗口边界，
合成器会保留这些窗口，避免漏画。跨屏窗口共享客户端的底层图像，各场景分别管理纹理
和读取周期。内部场景不会增加应用看到的输出数量。

Qt Quick 的 QML 绑定和布局仍在同一个 GUI 线程上执行，场景图同步期间 GUI 也要等待。
多块屏幕同时准备好时，每次事件循环只处理一块屏幕的同步，让输入和翻页回调有机会
在两次同步之间执行。同步后，各渲染线程独立计算遮挡区域。某块屏幕的一次耗时布局
或同步仍可能拖慢其他屏幕，调度中心等全局效果也可能同时更新多屏。

合成器从同一图形队列族申请多条 Vulkan 队列。以双屏为例，若能创建三条队列，
主场景使用 0，两屏分别用 1 和 2 提交。只有两条时，第一个输出的前置绘制和最终
提交共用 0，另一屏使用 1。若驱动只提供一条队列或拒绝多队列设备，保留独立输出
线程，在提交时对同一条队列加锁。场景树和深度附件会增加内存开销。GPU 算力、
显存带宽和客户端图像同步仍可能影响各屏，独立队列不保证物理 GPU 并行执行。
单屏沿用原有渲染路径，软件渲染沿用逻辑画布和整组翻页。

可变刷新率默认关闭。仅在接口报告支持且 CRTC 提供相应属性时显示开关，
也可为对应屏幕填写 `"vrr": true`。合成器先测试再提交 KMS 属性并读回。
设置页不会保存驱动未接受的开关变更。锁屏期间请求关闭，解锁后恢复偏好。
读回的启用状态表示驱动接受了请求，实际变频范围和效果要用显示器或硬件工具
确认。相关属性见 [Linux KMS 文档](https://docs.kernel.org/gpu/drm-kms.html)。

### 热插拔和扩展坞

登录后会监听 DRM 的 udev 事件，并定期核对连接状态、模式和显示器识别数据。
扩展坞可能连续报告多个接口变化，合成器在两次采样一致后重新分配输出，暂停
旧画面提交并更新桌面范围。移除最后一块屏幕时保留会话，暂停显示和输入，等待
重新连接。锁屏期间更换显示器会清除本次输入和在途认证，在新布局上重新验证锁屏。

### 自定义排列

在原生扩展模式打开「系统设置 → 显示器」。拖动屏幕可吸附到相邻边缘，白条
标记主屏。选中一块屏幕后可切换主屏、按 25 个百分点调整缩放或顺时针旋转。
「自动排列」会按接口名从左到右排放，保留每屏缩放和方向。镜像模式由启动
参数控制，设置页只显示当前模式。

点击「应用」先预览 15 秒。所有输出按新布局实际出帧后才能点「保留布局」。
只有确认后才会原子写入用户配置。预览期间可点「还原」，超时或连接变化也会
取消预览。若 Shell 无响应，合成器在临时配置满 20 秒后自动忽略它，并按正常
的轮询和防抖流程恢复。临时文件位于 `$XDG_RUNTIME_DIR/plaos/displays-preview.json`。

在原生会话中执行 `jq '.outputs' "$XDG_RUNTIME_DIR/plaos/platform.json"`
查看接口的 `name`。在 `~/.config/planux/displays.json` 中为对应接口设置布局。
保存后自动重读。下面的示例将 2560×1600 的内屏设为主屏并缩放到 200%，
把 1920×1080 的外屏顺时针旋转 90°，以 125% 缩放放在内屏左侧。

```json
{
  "outputs": {
    "card0-eDP-1": {"primary": true, "x": 0, "y": 0, "scale": 2, "refreshHz": 0, "vrr": false},
    "card0-DP-1": {"x": -864, "y": 0, "scale": 1.25, "rotation": 90}
  }
}
```

- `x` 和 `y` 使用缩放、旋转后的逻辑像素，需成对填写。允许负坐标，合成器将
  整组屏幕平移到以左上角为原点的坐标系。扩展模式下各屏不能重叠。未指定位置的
  屏幕向右依次排列。最多指定一块已连接的主屏。
- `scale` 支持 0.5 至 4，默认 1。`rotation` 支持顺时针 0、90、180 和 270 度。
  每屏逻辑宽高至少为 320，逻辑桌面和物理帧缓冲的宽高上限均为 16384。
  镜像模式共用主屏的逻辑画面，忽略独立位置。
- 删除配置文件清除所有组合，恢复自动排列。仅修改配置时，非法布局保留上一次
  生效的画面。登录或显示器变化时，非法配置采用自动排列。

### 多屏配置记忆

在设置页确认布局后，`setups` 按显示器组合保存位置、主屏、缩放、旋转、刷新率
及 VRR 偏好。单独使用内屏、接入办公室扩展坞和接入家中显示器可分别保存。
下次登录或热插拔时自动匹配。组合按显示器标识排序生成，与插入次序无关，
镜像和扩展模式分别匹配。未保存过的组合使用默认布局。

标识优先使用校验通过的 EDID 基础块的 SHA-256 摘要。读取失败时退回接口名。
同一组内多个标识相同的屏幕再按接口名区分，这种情况下更换接口可能需要重排。
旧版仅含 `outputs` 的配置仍按接口名读取。设置页保留最近确认组合的 `outputs`
以方便手工编辑，`activeSetup` 和 `outputIds` 记录它对应的组合与接口映射。

### 应用可见的输出与 HiDPI

普通 Wayland 客户端按接口收到独立的 `wl_output`，通过 `xdg-output` 获得名称、
逻辑位置和尺寸。物理模式和旋转由 `wl_output` 公布。窗口跨屏时更新
`wl_surface.enter/leave`，并通过 `wp_fractional_scale_v1` 提示所覆盖屏幕中的
最高缩放比例，精度为 1/120。支持 `wp_viewporter` 的应用可按此绘制高分辨率
缓冲区。只支持整数缩放的客户端收到向上取整的比例。Plaos Shell 继续使用覆盖
整个桌面的专用输出，以便顶栏、Dock 和桌面使用同一套坐标。

原生 Vulkan 多屏路径按每块屏幕的逻辑视口和实际像素尺寸绘制，按需单独处理
旋转和色彩。逻辑桌面的宽、高各限制在 16384 以内，各屏的物理宽度无需相加
后再分配整张纹理。不支持高分辨率缓冲区的应用仍可能模糊。请求桌面截图时，
合成器才读回各屏画面并按逻辑位置拼接，屏幕间的空隙填黑。各屏采样时刻可能不同。

重配时沿用当前 Vulkan 渲染设备。拔除渲染显卡本身、
驱动拒绝跨卡导入或无法重建显示模式，可能导致已登录的会话结束。实机验收应覆盖
扩展坞快速插拔、异分辨率双屏、跨卡输出、跨屏拖动、锁屏换屏及合盖唤醒。

## 原生输入法

顶栏 Wi-Fi 左侧的「拼」表示简体拼音，「A」表示英文直输。点击图标可在两种
模式之间切换。默认也可用 Ctrl+空格或 Caps Lock 切换。顶栏跟随合成器报告的
实际状态，输入服务暂不可用时显示「…」。

Plaos 通过 Wayland `text-input-v3` 接收应用的输入请求，由项目自带的
`plaos-desktop-ime-engine` 调用 librime 处理拼音。个人词典保存在
`~/.local/share/plaos-linux/ime/rime`。

## 首帧和回退

认证成功并交还设备后，`planux-session` 用 `planux-start-session --wait-socket`
等待 seatd 和桌面菜单服务。优先以 inotify 观察目录并通过 pidfd 监听服务退出，
每次通知都重新确认路径确实是本地套接字。目录还未建立或内核不支持监听时用短轮询兜底。
seatd 未能在 10 秒内就绪会中止此会话。菜单服务退出或在 3 秒内仍未就绪时继续启动桌面。

原生合成器在第一次映射桌面前可显示登录页的系统背景。锁屏或桌面映射后立即移除，
不复制登录界面的帧。桌面与顶栏的首帧都提交后才发起部分后台刷新及登录项调度。
`plaos/shell-render.json` 中的 `waitingForDesktopFrames` 表示是否还在等两扇窗口，
各窗口的 `firstSubmittedNsFromShellInit` 是从 Shell 渲染运行时初始化到 Qt 首次提交的纳秒数。
核对时应按本次会话 PID 关联。认证、显卡接管、首帧提交、物理显示和轮询确认分别计时。

`doctor` 读取共享运行目录的 `renderer.status`。原生启动成功时其中包含
`desktop=plaos` 和 `reason=native-ready`。同目录下的 `plaos/` 保存窗口、
平台、Shell 和 Vulkan 状态。启动器核对本次进程、桌面与顶栏映射、提交帧和
显示完成记录。Vulkan 路径还核对合成器和 Shell 的 GPU UUID、DMA-BUF 导入
和实际显示设备。`plaos/platform.json` 的 `outputs` 数组记录各屏的显卡、
渲染节点、接口、CRTC、位置、尺寸、刷新率和各自的完成帧数。`independent`
表示是否使用独立翻页，`perOutputRendering` 表示是否逐屏绘制，每块独立调度的屏幕
都有 `pacing=true`。Vulkan 报告的 `graphics_queue_count` 和 `output_render_threads`
记录已创建的图形队列数和独立输出线程数。`quick_scene_count` 是已创建的场景数，
全部输出首次呈现后应与显示器数量相同。`render_outputs` 逐屏记录 `queueIndex`、
物理尺寸、绘制中和待呈现状态、提交数、完成数、刷新间隔和绘制时间预算。
`guiSyncs` 统计各屏处理同步的帧数，`guiLastNs` 和 `guiMaxNs` 记录最近一次及最大
GUI 处理耗时，单位为纳秒，包含布局和等待渲染线程同步的时间。副屏的
`replicaWindows` 表示当前窗口条目数，`bindingUpdates` 统计已应用的窗口更新，
`coalescedChanges` 统计合并的变更通知数。移除或重配输出后重新计数。
验收时可在一屏运行高负载动画，在另一屏持续滚动，比较两屏的提交数和完成数，
并检查拔插后场景数、线程数及各屏队列编号是否随拓扑更新。把带有弹出菜单的窗口
拖过屏幕接缝，确认内容和菜单位置连续，点击只触发一次操作。
`vrrCapable`、`vrr` 和 `vrrEnabled` 分别表示可用性、
用户偏好及驱动属性读回值。所有输出均须激活并
完成首帧。分配失败、镜像无共同模式或跨卡导入失败均走启动回退流程。

每次启动若在首次显示确认前退出，或约 30 秒后仍未就绪，启动器先回收合成器。
在 Vulkan 启动失败时仅重试一次 Plaos
原生软件渲染，显式选择软件模式时只尝试一次。所有尝试都失败时，
`renderer.status` 记录 `reason=native-startup-failed` 并返回登录界面。
已确认的会话退出后始终交回登录管理，不在原登录中切换合成器。

### 显示故障恢复

短暂的 KMS 翻页失败（`EBUSY`、`EAGAIN`、`EINTR`）允许重新建立显示输出和
Vulkan 图像池。同一拓扑下 5 秒内最多触发一次这类重建。真正的接口变化仍可
触发重新探测。旧图像池的提交令牌和迟到的翻页事件失效，不能作为新帧呈现确认。

探测前后会核对接口、模式、EDID 和布局配置。探测期间发生变更时先保留原输出，
间隔 150、300、600、1200 毫秒重试。若已开始切换模式，先清理部分安装的输出，
再重试。锁屏、唤醒或已撤销旧输出后仍无法恢复时，结束会话并交回登录管理。

对于已正常呈现过画面的 Vulkan 会话，若合成器以状态码 70 退出，且本次
`vulkan.json` 报告致命渲染错误，启动器会在 `renderer.status` 记录
`reason=native-gpu-failed`。下一次通过认证并使用自动模式时，Plaos 改用
原生软件渲染一次。再下一次以自动模式登录时恢复 Vulkan，显式渲染选项始终优先。
这个过程需要重新登录，无法保留故障前的应用窗口。

## 锁屏、解锁和睡眠

登录后按 **Super + L** 或使用桌面菜单锁屏。输入当前 `planux` 账户的密码，按
**回车** 验证。**Esc** 清空输入并取消本次验证。锁屏只接收物理键盘输入，不使用
拼音输入法或剪贴板。首次设置密码及后续登录仍由 Planux 登录界面负责。

原生 Qt 平台插件先切断普通输入和显示提交，暂停 Vulkan，再使用独立的 DRM
缓冲区绘制锁屏。它先关闭各接屏显卡的扫描输出，再为每一块屏幕显示锁屏，
逐卡读回连接器、CRTC、显示平面及缓冲区绑定。只有全部符合预期才确认锁屏。
若显卡不支持所需的原子
模式设置，或无法确认显示状态，会话结束并回到登录流程，电源服务不会收到确认。

菜单睡眠、合盖和低电量休眠共用 `planux-powerd` 的锁屏确认机制。电源服务校验
对端账户和可执行文件。原生合成器只为 root 请求保留睡眠连接，普通用户只能请求
锁屏。睡眠连接存续期间禁止解锁。唤醒、取消睡眠或重新获得席位后，先重新显示并
确认锁屏，之前输入的密码和在途认证结果全部失效。只有通过 `planux-lock` 的
PAM 密码和账户检查，才会恢复桌面渲染、窗口焦点和输入。磁盘休眠另需已启用的
恢复交换分区。默认会话和显式选择的 `--plaos` 均支持
`PLANUX_UEFI_SWAP_MIB`。

唤醒时合并同一批设备恢复通知，重新探测显示路由，即使显示器标识没有改变。
已锁定的单内屏在设备代际、布局、时序和整卡锁屏输出均通过读回核对时，
可保留设备和缓冲区，省去先关闭屏幕再点亮空白画面的步骤。随后仍要隔离
全部显示平面、清空缓冲区并重新绘制和验证锁屏。多屏、换屏、设备撤销或
无法核实路由时按原流程重建。详见[内屏恢复约定](../3rdparty/plaos/linux-desktop/docs/locked-panel-resume.md)。

seatd 比设备节点先恢复时，按 100、200、400、800 毫秒间隔重试，新的暂停会
取消上一轮重试。已移除的外接输入设备会释放旧设备句柄，libinput 恢复前重新枚举
当前设备。睡眠连接关闭时即使没有席位切换，也必须重新确认锁屏后才能输入密码。

## 不构建镜像的检查

- `bash distro/tests/vulkan-pacing.sh` 模拟图形队列选择和驱动拒绝，检查 60/144 Hz 独立调度、局部更新和过期帧。
- `bash distro/tests/vulkan-fence.sh` 用 Vulkan 队列测试栅栏，模拟逐屏队列绑定、提交中移除副屏、设备丢失和超时，检查旧令牌不会产生新的呈现确认。

- `bash distro/tests/plaos-native.sh` 在隔离目录中编译 Plaos 源码，测试模拟席位的设备
  交接、失效描述符和断连，再用模拟渲染报告检查 Vulkan、软件模式和原生回退。
  需要普通用户、Qt 6 开发工具、C++ 编译器、libseat 和 libudev 头文件及 jq。
  缺少头文件或 jq 时，脚本可从已有的桌面工具链读取。
- `bash distro/tests/plaos-lock.sh` 使用隔离的套接字、模拟 PAM 服务和模拟 DRM
  显卡，检查快捷键、菜单、失败重试、认证取消、睡眠连接和显示回读。需要普通
  用户、Qt 6 Core、libdrm 开发文件及 PAM 头文件。
- `bash distro/tests/plaos-displays.sh` 以模拟的 seatd 和 DRM 调用检查接口变化、
  扩展坞配置恢复、布局校验、跨卡导入、混合刷新率、VRR 拒绝与恢复、翻页和席位撤销。需要 Qt 6、
  libdrm 开发文件以及 libseat 和 libudev 头文件。
- `bash distro/tests/plaos-outputs.sh` 通过私有 Wayland 套接字检查独立输出、Shell
  画布、跨屏进入和离开、按屏幕回送帧回调、分数缩放与热插拔。需要 Qt 6.12 Wayland Compositor
  及私有头文件、wayland-scanner、wayland-protocols 和 Wayland 开发库。
- `bash distro/tests/plaos-arrangement.sh` 在隔离的用户目录加载真实 QML 控件，
  模拟拖动并检查缩放、主屏、预览过期、确认保存和拔屏。需要 Qt Quick 和 libdrm。
- `bash distro/tests/plaos-viewports.sh` 在主机 Qt Quick Vulkan 上交替渲染 1 倍、
  1.5 倍和 2 倍视口，读回像素检查跨屏接缝、视口恢复及桌面截图。需要 Qt Quick
  和 Qt Base 私有头文件，可用 `QT_PRIVATE_INCLUDE` 指定私有头文件目录。
- `bash distro/tests/plaos-bindings.sh` 使用主机 Qt Quick 验证副屏合并连续移动、
  跨屏窗口及阴影、相邻组件保留、关闭窗口、同步间的输入处理和拔屏取消。
- `bash distro/tests/plaos-scenes.sh` 分别阻塞一个场景的遮挡计算和 `beforeRendering`，检查另一场景
  能否连续绘制，并验证跨屏接缝、分数缩放、旋转路径及帧未结束时的销毁和重建。
  测试直接使用已缓存的 x86-64 glibc 工具链和目标 Qt 6.12，需主机提供 Wayland
  和 Vulkan 驱动。可用 `VK_DRIVER_FILES` 指定 Mesa lavapipe。
- `bash distro/tests/plaos-transform.sh` 在主机 Vulkan 上运行实际输出着色器并
  读回像素，检查 2 倍单像素条纹、分数缩放边界和四种旋转角度。测试还会阻塞一个
  输出线程，检查另一个线程能否连续绘制，并验证退出后重建。需要启用 Vulkan 的 Qt 6 开发环境、
  私有头文件、qsb 及可用的图形环境。可指定 `QSB` 和 `QT_PRIVATE_INCLUDE`，
  也可用 Xvfb 和 Mesa lavapipe 运行。
- `bash distro/tests/desktop-login.sh` 使用隔离的模拟登录和服务套接字，检查认证失败、会话退出、服务清理和重新登录。
- `bash distro/tests/desktop-policy.sh` 检查会话选择、独立配置路径和缓存失效。
- `bash distro/tests/nvidia.sh` 解析桌面和命令行的 Buildroot 配置，检查各显卡配置及 Plaos 的显示设备选择。
- 迁移前曾使用隔离的 Qt 6.12 工具链交叉编译合成器、原生插件和 Shell。
  离屏软件会话中观察到桌面和顶栏均已映射并提交帧。
  实际 seatd 授权、DRM 扫描输出、硬件 Vulkan、触控板及多屏仍需实机验证。
  实机验收还需覆盖真实 PAM、合盖唤醒、休眠恢复、错误密码和解锁后的窗口焦点。
