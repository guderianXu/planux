# Planux 和 Plaos 桌面规范

普通应用窗口默认在左上角放置红、黄、绿三个圆形控件。从左到右分别是关闭、最小化和全屏。默认只显示圆点，指针移入按钮区域或相应控件获得键盘焦点时显示符号。控件必须关联真实窗口动作，并保留键盘操作、无障碍名称和窗口拖动。内置、自研和第三方软件遵循同一规范。

应用的命令菜单属于屏幕顶部的系统菜单栏，随前台窗口切换。内置应用接入 Plaos 菜单模型，外部应用通过窗口关联的菜单导出协议接入。只有顶栏能够显示和执行原菜单命令后，才隐藏窗口内的重复命令菜单。页面侧栏、标签和内容工具栏仍属于应用窗口。没有命令菜单的应用无需补造菜单。

Plaos 独立合成器使用 `SystemTitleBar`、共享 `WindowControls` 和 Wayland AppMenu。普通 GTK 3、Qt 6 窗口走工具包原生标题栏，分别使用 Planux GTK 主题和 Qt Wayland 窗口装饰。绿键进入全屏，按住 Alt 点击绿键可缩放。工具包收起全屏标题栏时，可用 **Ctrl + Super + F** 退出全屏。自绘标题栏由应用适配。

Dock 默认保留固定的应用和正在运行的应用。未固定的应用退出后，图标随之消失。若要保留最近使用的三个未固定应用，可在“系统设置 → 桌面与程序坞”中打开“在程序坞中显示最近使用的 App”。

Dock 通过窗口事件更新运行指示和窗口列表。黄键默认将窗口最小化至原应用图标，单击图标可恢复窗口，右键可按标题选择窗口。在系统设置的“桌面与程序坞”中关闭“将窗口最小化至应用程序图标”后，每个最小化窗口会在分隔线后单独显示一个带黄色减号的图标。通过 Dock 隐藏应用时，重新显示只恢复这次隐藏的窗口。

Plaos 合成器在软件渲染（包括 RDP）、原生 Vulkan 和 WSLg 硬件加速模式下默认使用“神奇效果”，窗口朝程序坞图标弯曲收拢，恢复时反向展开。选择“缩放效果”或无法取得图标位置时，窗口使用缩放动画。开启“减少动态效果”时直接完成最小化或恢复。

应用未导出菜单时保留原命令入口，待其提供可用接入方式后再迁移。

顶栏右侧的软件托盘由 Plaos Shell 统一管理。新应用通过 StatusNotifierItem 的 `Menu` 属性导出 DBusMenu，不自行实现跨图标悬停切换。首次左键点击打开菜单，之后移到其他有菜单的托盘或状态图标直接切换。再次点击当前图标、按 Esc 或点击外部关闭；关闭后仅悬停不弹出。未导出菜单的图标保留原点击动作，悬停不得激活应用。

验收应从实际桌面启动入口打开内置和第三方应用，检查按钮顺序、点击行为、窗口拖动，以及含命令菜单的应用切换前台时顶栏内容与操作是否跟随。

桌面与访达共用文件操作，路径、快捷键、图标布局和移动卷识别见[桌面文件](desktop-files.md)。

## 窗口外观

窗口参数统一维护在 [metrics.json](../distro/window-style/metrics.json)。打包时由同目录的 `generate.py` 生成 QML 单例、C++ 常量、GTK 3 浅色和深色样式以及自绘标题栏的 CSS 变量。新增应用优先使用共享组件或会话主题。自绘应用按需使用相同参数，保留自己的标签栏和工具栏布局。

尺寸按逻辑像素计算。标准标题栏高 40，容纳多组操作的工具栏高 48，空间不足时允许换行。标题字号 14，字重 500。首个圆点左边缘距窗口 14，圆点直径 13，中心间距 23。浮窗使用 12 的圆角和 1 的细边框。失焦时减轻投影、边框和控件的视觉强度，保持窗口位置与内容尺寸不变。最大化和全屏时取消外部留白、投影与圆角。

## 统一动效

在 [motion.json](../distro/window-style/motion.json) 维护动效参数，尺寸和颜色仍在 `metrics.json`。修改后通过 `generate.py` 生成 QML、C++、GTK 和 Web 适配值，勿手改生成文件。以下是完整行程的默认时长，单位为毫秒：

| 动效 | 参数 | 时长 |
| --- | --- | ---: |
| 按钮反馈 | `pressDuration` | 100 |
| 顶栏菜单 | `menuDuration` | 160 |
| 右键菜单 | `contextMenuDuration` | 140 |
| 窗口出现 | `windowOpenDuration` | 220 |
| 窗口关闭 | `windowCloseDuration` | 180 |
| Dock 图标增减 | `dockItemDuration` | 255 |
| 最小化与恢复 | `minimizeDuration` | 380 |
| 全屏切换 | `fullscreenDuration` | 450 |
| 桌面切换 | `spaceDuration` | 350 |
| 启动器展开 | `launcherDuration` | 280 |

QML 使用 `WindowStyle` 和 `MotionPopup`。中断时从当前值重新定向，按需用 `WindowStyle.remaining` 按剩余距离缩短时长。合成器和备用窗口控制器使用 `PlanuxFrame`。桌面切换使用临界阻尼弹簧，`springResponse` 控制相对于完整时长的收敛速度，反向时保留当前位移与速度。

会话或 Qt 请求减少动态效果时，省略非必要动画，并将窗口及 Dock 置于目标状态。关闭动效用于由 Shell 控制生命周期的窗口；不为播放动画延迟第三方客户端退出或强留已销毁的表面。

运行 `bash distro/tests/window-style.sh` 检查参数、菜单和窗口反向，运行 `bash distro/tests/plaos-minimize.sh` 检查合成器缩放、神奇效果、桌面弹簧和中途关闭动画。实机还需检查高刷新率、跨屏和多窗口下的连续操作。

Plaos 为系统标题栏窗口绘制完整外框，只裁剪主窗口缓冲区，不裁剪弹出菜单。仅自绘标题栏、不自带阴影留白的 Wayland 应用，可在合成器启动前通过 `PLANUX_CLIENT_TITLE_APPS=clash-verge:应用ID` 指定。这个列表按冒号分隔，默认只有 `clash-verge`，设置后替换默认值。应用保留自己的内容和按钮，外框、焦点阴影和缩放由系统处理。已绘制整套外框的应用不要重复接入。

## 拖动、缩放与全屏

普通浮窗的系统缩放热区为四边 5、四角 10×10 逻辑像素。拖动系统标题栏，或由应用发起 Wayland 窗口移动，移动至少 8 个逻辑像素后可吸附。靠近左右边缘预览半屏，靠近四角预览四分屏，顶部中段预览最大化。松开左键应用，拖离热区取消。点击、拖动文档内容和边缘缩放不触发吸附。

落点按指针所在显示器的工作区计算，避开保留给菜单栏和 Dock 的空间。窗口最小或最大尺寸不允许时不显示预览，也不强制改变大小。顶部最大化后还原到本次拖动前的尺寸与位置。绿键全屏进入独立桌面，退出后回到原桌面和窗口状态。

## 独立应用菜单接入

Qt Quick 应用链接 `Planux::AppMenu`，每个窗口加载后调用一次 `Planux::attachAppMenu(window)`。窗口声明 `property bool systemMenuReady: false` 和可通知变更的 `systemMenus`，例如：

```qml
readonly property var systemMenus: [
    { label: "文件", items: [
        { label: "保存", hint: "Ctrl+S", enabled: editor.modified, run: () => editor.save() }
    ] }
]
```

分组和命令保持固定顺序，用 `visible`、`enabled`、`checked` 表达状态。修改状态应触发菜单属性通知。每层最多 1023 项，含根节点总计最多 4096 个节点。仅在 `systemMenuReady` 为真时收起本地命令菜单。布局无效、没有可见命令或 Shell 失去服务名时恢复本地入口。其他工具包可通过 Wayland 的 `org_kde_kwin_appmenu_manager` 给对应的窗口表面关联 `com.canonical.dbusmenu` 服务和对象路径。

在 Linux 下运行 `bash distro/tests/window-style.sh` 检查分屏几何、缩放热区、控件对齐、焦点、减少动态效果和最大化还原。需要 C++17 编译器及 Qt 6 开发环境，可通过 `QML_RUNNER` 指定 Qt 6 的 `qml` 路径。实机验收时还需对比 GTK、Qt 和自绘窗口在浅色、深色、前后台叠放与最大化状态下的四角和标题栏，检查跨屏拖动、全屏返回、弹出菜单及同一应用不同窗口的菜单归属。

## WSLg 桌面窗口

在安装了 [WSL 启动脚本](../distro/tools/plaos-wsl) 的 planux_os 中，运行 `wsl -d planux_os -- plaos` 打开桌面。拖动最上方「Planux · Plaos」标题栏的空白处可以移动整个桌面，拖动外框或四角可以调整大小。Vulkan 模式下，外层窗口的红、黄、绿按钮分别用于关闭、最小化、最大化或还原。双击标题栏也可以在最大化与还原之间切换。标题栏下方的菜单仍由当前 Plaos 应用控制。窗口未最大化或全屏时，也可以在桌面内按住 Ctrl + Alt，左键拖动窗口，右键拖动离指针最近的角。

默认开启高清模式，按 WSLg 提供的屏幕像素密度绘制。`--hidpi` 仍然可用。在 200% 缩放下，高清模式每帧需要绘制四倍的像素。需要降低绘制开销时，运行 `wsl -d planux_os -- plaos --lowdpi`。两种模式都可以在命令末尾添加 `--width 1024 --height 640` 指定桌面的逻辑尺寸。

WSLg 会话默认优先使用 Vulkan，通过 Mesa Dozen 访问 D3D12。若 Vulkan 探测失败或在 Shell 首帧前异常退出，启动器尝试 OpenGL，若 EGL 探测也失败则使用软件渲染。运行 `wsl -d planux_os -- plaos --gpu-info` 可查看启动器选中的渲染器。可用 `--vulkan`、`--opengl` 或 `--software` 单独测试各条路径。内外两层都能由 GPU 绘制，Wayland 窗口间仍通过共享内存传递画面。

WSLg 下，Plaos 桌面与 Windows 默认双向共享普通剪贴板，支持中文、表情、多行文本和图片。切回 Plaos 窗口时会更新剪贴板。普通应用使用 Ctrl+C 和 Ctrl+V，终端通常使用 Ctrl+Shift+C 和 Ctrl+Shift+V。此功能不传输文件，也不共享鼠标选中文字后用中键粘贴的内容。若需关闭共享，可运行 `wsl -d planux_os -- /bin/sh -c 'PLANUX_WSL_NO_CLIPBOARD=1 exec /usr/bin/plaos'`。

开发时可运行 `bash distro/tools/build-plaos-wsl-gpu.sh <已有的桌面构建输出目录> <独立工作目录>` 编译 WSLg 专用驱动。将工作目录中 `wsl-gpu` 的内容安装到 WSL 发行版的 `/usr/lib/plaos-wsl/gpu/`，配合 `plaos-wsl` 启动器、`planux-plaos-shell` 和从同一份 Plaos 源码构建的桌面与合成器使用。原生桌面继续使用自己的图形驱动和渲染策略。

系统设置中的动态壁纸开关独立于高清模式。开启动态播放后，播放器按源视频比例解码，最高支持 3840×2160。WSLg 的 Vulkan 和 OpenGL 会话在 NVIDIA 驱动可用时优先使用 NVDEC 解码 HEVC 和 H.264。硬件解码不可用或失败时自动回退到系统 FFmpeg 软件解码。`--software` 同时关闭硬件渲染和硬件解码。实际帧率受视频格式、显存与系统内存间的拷贝和窗口尺寸影响。

在已有 FFmpeg 6.1.5 源码和交叉工具链的构建环境中，运行 `bash distro/tools/build-plaos-wsl-nvdec.sh <已有的桌面构建输出目录> <独立工作目录>`。将生成的 `plaos-wsl-ffmpeg` 安装到 WSL 发行版的 `/usr/lib/plaos-wsl/plaos-wsl-ffmpeg`，权限设为 0755。该辅助程序只处理本地视频，不替换系统 FFmpeg。排查性能时可在启动前设置 `PLANUX_WALLPAPER_STATS=1`，在会话日志中查看壁纸纹理每秒更新次数。

## 实机 SSH 服务

桌面版内置 OpenSSH 服务端。将调试电脑的 Ed25519 公钥保存为仓库根目录的 `.private/planux-ssh.pub`，本机后续构建将默认授权这把公钥。公开分发前设置 `PLANUX_SSH_PUBLIC_KEY_FILE=` 清空授权，未配置公钥时不启动服务。安装介质和试用桌面不启动 SSH。

首次创建账户后启动服务，以后开机到登录界面就会监听标准端口 22。联网后运行 `ssh 用户名@笔记本局域网IP`，使用实际设置的桌面用户名。仅接受私有 IPv4 网络中的公钥登录，禁止 root 和密码登录。首次连接时在笔记本上运行 `ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub` 核对主机指纹。

对于已经安装的旧系统，可用下方 SSH 组件构建目录制作一次性升级包。

```sh
python3 distro/tools/make-ssh-install.py "$work/x86_64-buildroot-linux-gnu" \
    .private/planux-ssh.pub .private/planux-ssh-install.pyz
```

将该文件复制到笔记本，运行 `sudo python3 -I planux-ssh-install.pyz`。升级程序保存原登录脚本到 `/var/backups/planux-session.before-ssh`，使用与新安装相同的授权文件和启动方式。删除 `/etc/ssh/planux_authorized_keys` 可以撤销后续登录授权，重启后将不再监听。

### 实机临时 SSH 调试

仅需要单次连接时也可以使用临时调试包。用下方单独编译 SSH 组件步骤生成的目录制作离线包，传入调试电脑的 Ed25519 公钥和局域网 IPv4 地址。

```sh
python3 distro/tools/make-ssh-debug.py "$work/x86_64-buildroot-linux-gnu" \
    "$client_public_key" "$client_ipv4" .private/planux-ssh.pyz
```

将生成的文件复制到笔记本，在文件所在目录运行 `sudo python3 -I planux-ssh.pyz`。终端会打印主机指纹和连接命令。调试电脑与笔记本需位于同一局域网，调试电脑的地址变化后需重新打包。首次连接时核对指纹。

该工具仅允许指定来源地址和公钥以桌面用户身份登录，端口为 2223。它将个人授权文件和服务程序放在临时目录，保留本机 SSH 主机密钥，不修改用户原有的授权列表或注册开机服务。调试完成后先退出 SSH 连接，再在笔记本按 Ctrl+C 停止监听。

## WSL 局域网 SSH

桌面版注册名为 `planux_os`，默认用户为 `planux`。启动发行版时，WSL 的 `[boot]` 命令启动 OpenSSH。桌面和终端都关闭时，WSL 可能自动退出。只使用远程开发时，在 Windows 上运行 `wsl -d planux_os -- planux-ssh-session` 保持会话，按 Ctrl+C 退出。此命令不会注册 Windows 开机任务。

服务器使用 TCP 2223，只监听 IPv4 回环地址和安装时指定的局域网地址。只允许来自本机或指定子网的 `planux` 用户公钥登录。更换局域网或 DHCP 地址后，需要重新指定地址并重启该发行版。若 Windows 主机从本机连接，使用 `127.0.0.1`。

将客户端的 **公钥** 文件复制到宿主机，例如保存为 `client.pub`。在宿主机 PowerShell 中运行下列命令，核对输出的指纹。私钥应始终留在客户端。

```powershell
Get-Content -Raw .\client.pub | wsl -d planux_os -u planux -- planux-authorize-key
wsl -d planux_os -- ssh-keygen -lf /etc/ssh/ssh_host_ed25519_key.pub
```

从局域网客户端运行 `ssh -p 2223 planux@192.168.31.184`，地址替换为实际的宿主机局域网 IPv4。首次连接时核对主机指纹。服务日志位于发行版的 `/run/planux-sshd.log`。

### 单独编译和安装 SSH 组件

在 Ubuntu 构建环境中，使用与桌面版匹配的 glibc 工具链。构建脚本会校验 OpenSSH Portable 10.6p2 的源码摘要，只编译服务端和 SFTP 组件。以下示例在同一台 Windows 电脑的 Ubuntu WSL 中执行，项目路径和地址按实际环境调整。

```bash
set -o pipefail
cd /mnt/e/code/planux
build="$HOME/.cache/planux-dist"
work="$build/openssh-planux-10.6p2"
bash distro/tools/build-openssh-wsl.sh "$build/output-desktop-glibc-native-nvidia-only" "$work" &&
tar -C "$work/x86_64-buildroot-linux-gnu" -cf - sshd sshd-auth sshd-session sftp-server LICENCE |
    wsl.exe -d planux_os -u root --exec /usr/bin/python3 -I \
    /mnt/e/code/planux/distro/tools/openssh-wsl/install-openssh-wsl.py 192.168.31.184/24
```

安装器先验证服务端配置，再设置启动命令。已有其他 `[boot]` 配置时需要手动合并。重启发行版后生效。

## 字体与显示缩放

桌面界面的拉丁字母和数字优先使用 Inter，简体中文使用 Noto Sans CJK SC。两者都提供常规、中等和粗体字重。正文默认 14，说明文字 13，紧凑标签 12。文本编辑器首次使用时默认 15，保留用户已保存的字号和等宽设置。终端的西文等宽字体为 DejaVu Sans Mono。浏览器的界面样式只作用于工具栏，网页继续使用自身的字体设置。

原生界面通过 [planux_typography.h](../distro/window-style/planux_typography.h) 配置 Qt Quick 字形渲染。Fontconfig 通过 [56-planux-ui.conf](../distro/package/planux-desktop-preview/56-planux-ui.conf) 设置字体回退、灰度抗锯齿和轻微提示。桌面应用共用 Plafox 随附的 Twemoji Mozilla 字体显示彩色表情和状态符号，保留原始 Unicode 文本。使用屏幕提供的缩放比例，不在启动脚本中强制设置全局倍数。

在有 Qt 6 Quick 开发库、Fontconfig、DejaVu Sans Mono 和字体下载缓存的 Linux 主机上运行 `bash distro/tests/desktop-typography.sh`。可通过 `PLANUX_DOWNLOADS` 指定包含 `planux-cjk-font` 和 `planux-inter` 的下载目录。测试校验字体与许可证摘要，在 100%、125%、200% 缩放下核对混排字形及字重，使用临时目录，不构建系统镜像。
