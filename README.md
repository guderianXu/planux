# Planux

Planux 是面向 x86_64 的 Linux 系统，提供命令行版和带 Plaos 桌面的图形版。项目用 Buildroot 从源码构建内核、用户空间和应用，维护自己的 C 语言 init、命令解释器和基础命令。桌面版支持从 UEFI 启动。

**Plaos 是 Planux 的默认桌面环境。** 独立的 Wayland 合成器负责显示、输入和窗口管理，Qt Quick Shell 提供系统菜单栏、Dock、访达和设置。Planux 负责把这些组件与图形登录、设备访问、D-Bus 和桌面门户集成到同一会话中。

## 获取源码

主仓库记录各子项目的提交版本。完整检出需要具有相关 GitHub 仓库读取权限的账号。

```bash
git clone https://github.com/guderianXu/planux.git
cd planux
git submodule update --init --recursive
git submodule status --recursive
```

已有工作区先用 `git status` 检查本地修改，再同步主分支和子模块。

```bash
git pull --ff-only
git submodule update --init --recursive
```

如果 HTTPS 认证失败，而本机已配置 GitHub SSH 密钥，可以只对本次子模块下载使用 SSH。

```bash
git -c url."git@github.com:".insteadOf=https://github.com/ submodule update --init --recursive
```

`git submodule status` 每行开头的空格表示版本匹配，`-` 表示尚未初始化，`+` 表示当前提交与主仓库记录不同。

## 从哪里开始

| 目标 | 入口 |
| --- | --- |
| 了解系统组成、构建依赖和启动方式 | [发行版说明](distro/README.md) |
| 在已安装的 Planux 上单独开发应用或 Shell | [实机开发与回退](docs/planux-dev.md) |
| 在其他 Linux 发行版上研究或试运行桌面 | [Plaos Linux 源码与构建说明](https://github.com/guderianXu/plaos/blob/main/linux-desktop/README.md) |
| 理解登录、显示输出和软件渲染回退 | [Plaos 原生会话](docs/plaos-native-session.md) |
| 接入应用、菜单和窗口管理 | [应用集成](docs/plaos-apps.md) · [桌面规范](docs/desktop-conventions.md) · [应用生命周期](docs/application-lifecycle.md) |
| 评估更新范围和回退方案 | [分层更新与回退](docs/update-design.md) |

### 先做一次轻量检查

在仓库根目录使用 Python 3 和 Git 运行更新规划测试。测试无需图形会话，也不会构建系统镜像。

```bash
python3 distro/tests/planux-update.py
```

### 开发 Plaos

桌面源码位于 `3rdparty/plaos/linux-desktop/`。在其他发行版上试运行时，先区分 Shell 预览和完整 Wayland 会话。预览可用于检查界面，完整会话还需要合成器、输入设备和显示输出。当前启用独立 Qt 合成器时，CMake 要求 Qt WaylandCompositor **6.12.0** 精确匹配。请先核对本机 Qt 版本及对应的私有开发头文件。

在已备好依赖的 Linux 图形会话中，可以从主仓库根目录单独构建并启动 Shell 预览。保留当前目录结构，CMake 会从主仓库加载共享 Qt 组件和窗口样式生成器。

```bash
build_dir=$(mktemp -d)
cmake -S 3rdparty/plaos/linux-desktop -B "$build_dir"
cmake --build "$build_dir" --target plaos-desktop-shell
"$build_dir/plaos-desktop-shell" --preview
```

预览构建需要 CMake 3.21 及以上版本、C++17 编译器、Python 3、pkg-config、Qt 6 开发组件和私有头文件，以及 Vulkan、libheif、libpulse、GIO、X11、Xext、libvterm 等开发库。完整依赖以当前检出的 `linux-desktop/CMakeLists.txt` 为准。

### 构建系统镜像

仅在需要系统镜像时选择对应入口。构建前请阅读[发行版说明](distro/README.md)中的宿主机依赖、缓存目录和输出位置。日常应用开发可单独编译目标。

| 脚本 | 用途 |
| --- | --- |
| [build.sh](distro/build.sh) | 构建命令行系统 |
| [build-desktop.sh](distro/build-desktop.sh) | 构建桌面系统 |
| [build-uefi.sh](distro/build-uefi.sh) | 生成可从 UEFI 启动的磁盘镜像 |

## 源码布局

- [distro/src](distro/src) 存放 init、命令解释器和基础命令的 C 源码。
- [distro/package](distro/package) 包含系统服务、桌面应用和 Buildroot 软件包集成规则。
- [distro/qt-common](distro/qt-common) 提供应用菜单、文件选择和访达定位等共享接口。
- [distro/window-style](distro/window-style) 定义窗口尺寸和动效参数。
- [3rdparty](3rdparty) 通过 Git 子模块管理 Plaos、PlaAgent、PlaCode、PlaFox 等独立项目。
- [distro/tests](distro/tests) 包含宿主机检查、组件测试和桌面集成测试。各测试依赖见对应脚本。

参与开发前请阅读 [AGENTS.md](AGENTS.md)。修改子项目时直接编辑其源码并重新编译验证，先提交子项目，再更新主仓库中的子模块引用。
