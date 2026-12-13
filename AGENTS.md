# Planux desktop conventions

Planux follows the Plaos [window and application menu convention](docs/desktop-conventions.md).
Apply it to built-in, first-party and bundled third-party desktop applications.
Use the shared Plaos controls and menu model when the application can use them.
For other toolkits, prefer the session theme or a supported window and menu
protocol. Adapt self-drawn controls at the integration boundary when necessary.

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

- 独立 Qt 应用参考 Planux Codex，链接 `Planux::FileDialogs`，在创建 `QGuiApplication` 前调用 [PlanuxFileDialogs::configure()](distro/qt-common/PlanuxFileDialogs.h)。QML 使用 `QtQuick.Dialogs` 的 `FolderDialog` 和 `FileDialog`，保留原生对话框支持。其他工具包使用相应的原生选择接口。
- 应用负责传入父窗口、初始目录、单选或多选模式及文件类型过滤条件。只在确认后处理返回的 URL，取消时保留原有路径、草稿和配置。最近项目和云工作区可保留快捷菜单。不要在应用内另写目录浏览窗口、复制访达界面，或直接调用私有的 `org.freedesktop.impl.portal` 后端。
- 在 Plaos 会话中验证请求确实到达访达，覆盖目录选择、文件单选和多选、过滤、取消及含中文和空格的路径。无 Plaos 会话时沿用所在平台的标准选择器。网页上传使用浏览器的文件选择接口。

## Planux 文件定位规范

独立 Qt 系统应用的“在访达中显示”和“定位”操作共用 [PlanuxFinder](distro/qt-common/PlanuxFinder.h)。CMake 链接 `Planux::Finder`，每个窗口持有一个实例。QML 可通过上下文对象调用 `planuxFinder.reveal(path)` 并显示 `pending` 和 `notice`，示例见磁盘清理的 main.cpp 和 Main.qml。

- 输入原始绝对本地路径，调用方不拼接 file URI，也不预先转义。共享接口统一完整编码，异步调用当前会话的 Plaos 访达。优先 ShowItems，出错或超时只尝试一次 ShowFolders 打开父目录。响应成功表示访达受理请求，不能据此宣称界面已完成选中。
- 两次请求都失败时向用户显示原因。文件定位不得回退到浏览器、默认 URL 处理器或命令行拼接。访达进程内部已有的模型定位操作可继续使用。用户主动打开文件、网页和登录链接的逻辑保持独立。
- 修改接口后运行 qt-common 下的 finder-check（通过 CTest 的隔离 D-Bus 会话），覆盖空格、中文、百分号、井号、问号、超时、访达不可用及重复点击；同时检查列表和空间透视两处调用。
