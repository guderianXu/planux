# Planux desktop conventions

Planux follows the Plaos [window and application menu convention](docs/desktop-conventions.md).
Apply it to built-in, first-party and bundled third-party desktop applications.
Use the shared Plaos controls and menu model when the application can use them.
For other toolkits, prefer the session theme or a supported window and menu
protocol. Adapt self-drawn controls at the integration boundary when necessary.

## 项目依赖管理

- 项目依赖统一存放在仓库根目录的 `deps/` 下。新增或更新依赖时，只允许在该目录中下载、解压和存放依赖，构建和测试也只能使用该目录中的项目依赖。
- 依赖升级成功后，立即清理被替换的旧版本及其压缩包、解压目录和缓存，不保留冗余副本。

## Pla 系列软件：直接修改源码再编译

- 适用于所有 Pla 系列项目（包括 PlaAgent、PlaCode、PlaDesk、PlaFox、PlaOS 等），也适用于 `3rdparty/` 下的独立仓库和子模块。先确认实际源码目录、版本和已有改动，直接在对应项目的正式源码中修改。
- 禁止通过新增、修改或套用 `.patch`、补丁链、构建时文本替换或修改编译缓存、二进制来实现功能。遇到旧补丁依赖，先将需要保留的行为整合进源码，移除对应构建注入，避免重复应用或丢失现有功能。构建脚本只负责配置、生成资源、编译和安装。
- 从修改后的源码重新编译并验证，核对构建输入和安装产物。发布时先提交子项目源码，再同步父仓库的子模块引用；不得只提交打包脚本。分别说明编译、测试、安装和实机验收情况。

## Planux 测试环境

当前运行 Planux 的华硕笔记本（FX507VV）就是默认测试机。直接在本机编译测试目标、运行测试并验收桌面功能。不要用 WSL 或 WSLg 代替实机测试。需要连接当前用户的桌面服务时，先核对登录会话和 `XDG_RUNTIME_DIR`。测试优先使用独立临时目录，保留实机上的已有改动和运行中的会话。实机不可达或设备权限不足时，说明受阻项目，区分自动化测试、部署和实际硬件验收。

## Plaos 统一窗口管理

新建、移植或修改应用窗口时，先确定由合成器、工具包还是应用绘制外框。每个窗口只保留一套装饰。具体尺寸、交互和接入示例见[桌面规范](docs/desktop-conventions.md)。

- **实现入口**　系统级窗口行为在 Plaos 合成器统一实现。Planux 的适配直接修改 `3rdparty/plaos/linux-desktop/` 源码。不要只改构建缓存，也不要为单个应用复制吸附、缩放或全屏逻辑。
- **外框与焦点**　共用 [metrics.json](distro/window-style/metrics.json) 生成的样式参数。浮窗使用统一圆角、边框和焦点阴影，失焦不改变几何。最大化和全屏时去掉外部留白、阴影及圆角。只裁剪主窗口内容，不截断菜单和弹出层。仅自绘标题栏、没有外框和阴影留白的 Wayland 主窗口可通过 `PLANUX_CLIENT_TITLE_APPS` 接入；不要对完整自绘外框重复装饰。
- **窗口控件**　优先复用 `SystemTitleBar` 和 `WindowControls`，其他工具包通过主题或适配层对齐尺寸、位置及命中区。普通应用左上角红、黄、绿依次关闭、最小化、切换全屏，Alt 点击绿键或双击标题栏切换最大化。保留键盘操作、无障碍名称和可拖动空白区。
- **拖动与缩放**　应用发起系统移动或缩放请求，由合成器处理四边、四角和拖动阈值。仅在有效窗口移动中预览吸附，左右半屏、四角四分屏、顶部中段最大化。预览与松开落点按指针所在显示器的工作区计算，避开菜单栏和 Dock，遵守窗口尺寸限制。点击、内容拖拽、边缘缩放和取消操作不得触发吸附。
- **全屏与还原**　区分最大化和独立全屏桌面。顶部最大化应可还原到拖动前的几何；退出全屏应恢复原桌面和窗口状态。过渡遵循减少动态效果设置，不由应用模拟桌面切换。
- **验收**　修改公共窗口行为后运行 `bash distro/tests/window-style.sh` 和 `bash distro/tests/plaos-minimize.sh`。涉及合成器时从修改后的源码重新编译合成器。实机检查系统标题栏和自绘标题栏、焦点切换、八向缩放、跨屏吸附与取消、最大化还原、全屏返回和弹出菜单。明确区分编译通过、自动化测试、已部署和实机验收。

## Plaos 统一动效

- **唯一参数来源**　桌面动效的时长、缓动曲线和弹簧参数改在 [motion.json](distro/window-style/motion.json)，通过 [生成器](distro/window-style/generate.py) 提供给 QML 的 `WindowStyle`、C++ 的 `PlanuxFrame` 和样式适配层。新增同类组件复用已有语义参数，不在各自实现中重复填写毫秒数。不要把功能超时、采样周期和输入防抖当作动画时长。
- **中断与反向**　目标改变时从当前显示进度继续，避免先跳到端点再重播。往返共用同一进度，弹簧保留速度，清除旧的完成回调。不要用独立固定延时猜测动画何时完成。关闭必须尊重保存确认、客户端拒绝关闭和表面生命周期。
- **减少动态效果**　遵循会话和 Qt 的减少动态效果偏好。关闭动画仍须提交最终几何、焦点、输入和可见状态，不允许停在透明、不可交互或半收起状态。检查连续点击、快速反向、播放中更改偏好；运行窗口规范中的两项测试，实机结果单独说明。

## Plaos 应用生命周期

- **统一入口**　桌面应用的启动、窗口映射、响应、退出与恢复统一接入 Plaos 源码中的 `ApplicationModel`。Dock 和启动器使用同一份状态，不按标题、计时器或单一 PID 自行判断。详见[生命周期约定](docs/application-lifecycle.md)。
- **身份与证据**　主进程、渲染器、图形进程与后台服务分开跟踪，复核 PID、启动时刻及父子关系。未显示窗口、窗口隐藏、未响应和崩溃是不同事件。无退出证据不得报崩溃，未知身份不得用于结束进程或自动重启。
- **恢复与验收**　恢复操作绑定应用和启动请求，等待旧实例正常退出；兼容模式只改变本次启动的子进程环境。不记录完整命令行。修改后运行 `bash distro/tests/plaos-lifecycle.sh --with-model`，说明哪些行为仍需桌面实测。

## Planux 应用菜单规范

所有带命令菜单的应用以访达为基准，包括内置应用、独立窗口和随系统分发的第三方应用。新建应用、移植应用或修改菜单时，先检查前台窗口与系统顶栏的接入方式。

- **位置与层级**　应用主菜单统一显示在屏幕最上沿的 Plaos 系统菜单栏。系统菜单右侧先显示当前应用名称，再横向排列命令分组。访达的顺序为「访达、文件、编辑、显示、前往、窗口、帮助」。其他应用沿用通用分组的相对顺序，按需增减专属命令。下拉菜单从对应标题下方展开。不要在窗口标题栏、红黄绿按钮旁、工具栏或内容区再绘制一排主菜单，也不要用汉堡按钮代替系统顶栏。
- **窗口内控件**　保留窗口控制、标签页、侧栏、搜索框、常用操作按钮、视图选择器及右键上下文菜单。工具栏可提供常用命令的快捷入口，与顶栏共用动作及状态。没有命令菜单的应用无需凑齐分组。
- **实现入口**　参考 [TopBar.qml](3rdparty/plaos/linux-desktop/qml/PlaosDesktop/TopBar.qml)、[BuiltinMenuCommands.qml](3rdparty/plaos/linux-desktop/qml/PlaosDesktop/BuiltinMenuCommands.qml) 和 [BuiltinAppMenu.qml](3rdparty/plaos/linux-desktop/qml/PlaosDesktop/BuiltinAppMenu.qml)。内置应用复用 Shell 的菜单模型、弹层和键盘交互。独立进程按窗口导出菜单，优先接入 Wayland AppMenu 或会话支持的原生菜单协议。应用提供命令和状态，由 Shell 负责布局、样式、缩放、多屏和全屏显隐。禁止应用另建置顶窗口模拟系统菜单栏。
- **焦点与命令**　顶栏跟随前台窗口，包括同一应用的不同窗口。切换、最小化、关闭窗口或回到桌面时，收起失效菜单并更新归属。激活桌面时恢复访达菜单。参考 [FinderMenuContext.qml](3rdparty/plaos/linux-desktop/qml/PlaosDesktop/FinderMenuContext.qml)，按当前选择、编辑焦点和操作状态更新可用性、勾选项、快捷键及子菜单。执行前复核目标，忽略已失效的异步结果。每次操作只触发一次，不能误操作后台窗口。
- **兼容与回退**　只有系统顶栏能完整显示并正确执行原有命令后，才隐藏窗口内的重复主菜单。未接入、协议失效或运行在无全局菜单的环境时，保留或恢复可用的本地菜单。发现重复菜单时应修复导出或接入逻辑，不能仅隐藏控件。
- **Qt Quick 接入**　独立窗口链接 `Planux::AppMenu`，每个窗口加载后调用一次 [Planux::attachAppMenu](distro/qt-common/PlanuxAppMenu.h)。用可通知变更的 `systemMenus` 导出分组和命令，保持位置稳定。仅在该窗口的 `systemMenuReady` 为真时收起本地命令菜单，状态失效时恢复。
- **验收**　在 Plaos 桌面上对照访达实测。切换访达、目标应用及其多个窗口，核对菜单位置、应用名、命令归属和状态。验证鼠标切换菜单、方向键、回车、Esc、快捷键、全屏显隐及导出失败时的回退。检查顶栏无重复、命令无丢失、操作只影响目标窗口。未实测的会话或平台需明确说明。

## System images

Only build, rebuild, package, or modify a Planux system image when the user
explicitly requests a system image build. This includes command-line,
desktop, root filesystem, and UEFI disk images. For routine development
and verification, use checks and tests that leave system images untouched.

## Planux 系统 Qt 应用渲染规范

新建或修改独立的 Qt 6 Quick / QML 系统应用时，统一通过
[Planux Qt 渲染入口](distro/package/planux-desktop-preview/qt-render/planux-qt-run)
选择图形后端。参考磁盘清理的 [启动脚本](distro/package/planux-desktop-preview/cleaner/planux-cleaner-launch) 和 [安装规则](distro/package/planux-desktop-preview/cleaner/CMakeLists.txt)。

- 将真实可执行文件安装到 `/usr/libexec/<app>`，公开命令安装到 `/usr/bin/<app>`。启动脚本使用 `exec /usr/libexec/planux-qt-run /usr/libexec/<app> "$@"`，保留参数、退出码和进程身份。desktop 文件、Dock、设置、访达、通知及进程间调用均通过公开入口或等价包装启动。
- 在创建 QGuiApplication、QQuickWindow 或加载 QML 之前完成选择。Wayland 自动模式依次探测 Vulkan、OpenGL/EGL，最后使用 Qt Quick 软件渲染。WSLg 使用会话对应的驱动和探针，原生 Wayland 使用系统驱动。应用内不要写死显卡序号、驱动路径、软件渲染或第二套回退逻辑。不得因应用异常退出而重新执行用户操作。
- 不向全局会话注入应用的渲染变量。已有 Shell、合成器、纯 Widgets、第三方应用和具有独立图形上下文的工具按各自协议工作。进程内 QML 组件沿用宿主后端。
- 调试用 `PLANUX_QT_RENDERER=auto|vulkan|opengl|software`，显式指定的 GPU 后端不可用时报告失败。自动模式尊重已有 Qt 后端设置和系统软件渲染选择。测试时区分继承环境与启动器过滤后的环境。
- 修改公共入口后运行 `bash distro/tests/qt-renderer.sh`，检查桌面文件与命令行两条路径，验证后端回退、路径含空格的参数和应用只启动一次。用 `PLANUX_QT_TRACE=1` 和 Qt 场景图日志确认 QRhi、实际物理设备及交换链，并核对窗口已显示。只看到环境变量或进程存活不足以证明 Vulkan 正常。明确记录未验证的平台。

## Planux 文件和文件夹选择规范

打开文件、选择文件夹、批量选取和另存为时，优先复用当前系统的选择窗口。Plaos 会话由访达通过 XDG Desktop Portal 的公共 `org.freedesktop.portal.FileChooser` 接口提供窗口。内置应用、第一方应用和可适配的第三方软件遵循同一原则。

- 独立 Qt 应用参考 PlaAgent，链接 `Planux::FileDialogs`，在创建 `QGuiApplication` 前调用 [PlanuxFileDialogs::configure()](distro/qt-common/PlanuxFileDialogs.h)。QML 使用 `QtQuick.Dialogs` 的 `FolderDialog` 和 `FileDialog`，保留原生对话框支持。其他工具包使用相应的原生选择接口。
- 应用负责传入父窗口、初始目录、单选或多选模式及文件类型过滤条件。只在确认后处理返回的 URL，取消时保留原有路径、草稿和配置。最近项目和云工作区可保留快捷菜单。不要在应用内另写目录浏览窗口、复制访达界面，或直接调用私有的 `org.freedesktop.impl.portal` 后端。
- 在 Plaos 会话中验证请求确实到达访达，覆盖目录选择、文件单选和多选、过滤、取消及含中文和空格的路径。无 Plaos 会话时沿用所在平台的标准选择器。网页上传使用浏览器的文件选择接口。

## Planux 文件定位规范

独立 Qt 系统应用的“在访达中显示”和“定位”操作共用 [PlanuxFinder](distro/qt-common/PlanuxFinder.h)。CMake 链接 `Planux::Finder`，每个窗口持有一个实例。QML 可通过上下文对象调用 `planuxFinder.reveal(path)` 并显示 `pending` 和 `notice`，示例见磁盘清理的 main.cpp 和 Main.qml。

- 输入原始绝对本地路径，调用方不拼接 file URI，也不预先转义。共享接口统一完整编码，异步调用当前会话的 Plaos 访达。优先 ShowItems，出错或超时只尝试一次 ShowFolders 打开父目录。响应成功表示访达受理请求，不能据此宣称界面已完成选中。
- 两次请求都失败时向用户显示原因。文件定位不得回退到浏览器、默认 URL 处理器或命令行拼接。访达进程内部已有的模型定位操作可继续使用。用户主动打开文件、网页和登录链接的逻辑保持独立。
- 修改接口后运行 qt-common 下的 finder-check（通过 CTest 的隔离 D-Bus 会话），覆盖空格、中文、百分号、井号、问号、超时、访达不可用及重复点击；同时检查列表和空间透视两处调用。
