# PlaAgent 独立仓库设计

已迁移到私有仓库 [PlaAgent](https://github.com/guderianXu/plaagent)。独立安装使用 `plaagent`，Planux 继续使用 `planux-codex`。
第一版延续现有 Qt 6 桌面应用和独立网页端，用 Codex CLI 执行任务。
开发者可以只检出 PlaAgent、安装 CLI，在普通 Linux 桌面运行和测试。
Planux 发行版额外提供 Plaos 的桌面集成。

## 仓库边界

| 仓库 | 维护内容 | 交付方式 |
| --- | --- | --- |
| **plaagent** | 工作区、对话、模型服务、额度、技能、权限交互、图片、桌面和网页界面 | 独立构建、测试和发布 Linux 应用 |
| **codex** | Rust CLI、任务执行、沙箱、技能发现、MCP 调用、历史记录及 app-server 协议 | Planux 通过 `3rdparty/codex` 固定版本，PlaAgent 通过公开命令启动 |
| **plaos** | 窗口控件、输入路由、终端组件、访达和桌面环境 | 在 Planux 构建时提供平台组件 |
| **planux** | 两个子模块的版本组合、安装路径、Qt 启动入口、系统菜单、门户、桌面控制服务和系统测试 | `3rdparty/plaagent` 加发行版打包配方 |

修改界面、接入一个兼容现有协议的模型服务、增加快捷命令，优先在 PlaAgent 完成。
修改执行策略、增加 CLI 协议字段或修改沙箱行为，在 Codex 子模块中完成。
Planux 负责验证这两个版本能配合工作。PlaAgent 仓库不再嵌套一份 Codex 源码。

## 后续目录规划

```text
plaagent/
├── CMakeLists.txt
├── apps/
│   ├── desktop/           Qt Quick 主窗口、项目、对话、设置和预览
│   └── web/               WebSession.qml、webbridge.h、Python 服务及浏览器前端
├── src/
│   ├── session/           两端共用的会话状态、消息、活动记录、审批与互斥
│   ├── codex/             app-server 进程、协议、事件转换和能力检测
│   ├── services/          模型配置、图片、额度、预测和偏好设置
│   └── platform/
│       ├── linux/         通用 Qt、原生文件选择、系统窗口装饰
│       └── plaos/         Planux 共享组件、菜单、访达、终端和桌面控制适配
├── assets/                图标和共享资源
├── packaging/linux/       独立安装所需的 desktop 文件与启动脚本
├── tests/                 模拟 app-server、桌面、网页和协议测试
└── docs/                  开发、版本兼容、数据迁移和发布说明
```

这是拆分后的目标结构。首次导出保留现有文件布局和历史，先在独立目录跑通测试，
再逐步从 `main.cpp` 和 `Client.qml` 中分离进程通信与会话逻辑。
保留 Qt Quick、现有共享 QML 和网页前端，无需同步切换语言或引入新框架。

## 运行方式

```text
plaagent                  Qt 桌面界面 ── 会话逻辑 ── codex app-server A
                                              │
                                  共享历史、项目元数据和会话锁
                                              │
plaagent --web 8765       独立网页服务 ── 会话逻辑 ── codex app-server B
```

两端各有自己的进程、当前项目、选中会话和草稿。每个进程通过
`codex app-server --listen stdio://` 与自己的后端通信。两端可以同时处理不同会话。
同一会话只有一端能发起任务和处理审批，另一端可通过现有 `LiveReply` 和
`thread/read` 跟随进度。网页服务可在桌面窗口关闭时继续运行。
第一版无需新增常驻守护进程，也无需自行维护第二份完整对话数据库。

**模型服务与执行引擎分开处理。** 第一版仅适配 Codex 引擎，官方账户、本地模型
和第三方兼容接口沿用现有服务配置。保留旧的 `planux_` 服务 ID。由引擎报告
模型能力，界面按能力显示额度、思考强度和 Fast。未来有第二个执行引擎时，
再根据真实差异提取公共接口。历史会话保留原有服务绑定，不自动切换目标端点。

**权限由执行端落实。** 两端保留请求批准、帮我批准和完全访问三档，完全访问
需要明确确认。网页服务沿用独立鉴权和 TLS 配置，登录凭据保留在主机端。
浏览器只能提交已支持的操作，桌面控制由宿主环境单独授权。

## 如何解除对 Planux 源码目录的依赖

[PlaAgent 的 CMake 配置](../3rdparty/plaagent/CMakeLists.txt) 默认构建独立 Linux 版。
Planux 打包配方传入 `-DPLAAGENT_PLANUX=ON`、Plaos 源码目录和 `qt-common` 路径。

| 能力 | 独立 Linux 版 | Planux 版 |
| --- | --- | --- |
| 构建输入 | Qt 6、GIO、WebP、Python，运行时从 PATH 或显式路径找 Codex | 由发行版传入固定的 Plaos 源码目录、`qt-common` 及 CLI 路径 |
| 窗口与菜单 | 系统装饰与原生菜单 | 共享左上角红黄绿控件和顶部全局菜单 |
| 文件操作 | Qt 原生文件对话框与系统文件管理器接口 | `Planux::FileDialogs` 和 `Planux::Finder` |
| 终端与独立工作区 | 缺少对应组件时隐藏相关入口，保留普通聊天 | 接入 Plaos 终端、输入路由和桌面控制 MCP |
| 启动 | 普通桌面启动，无需安装 Plaos | `/usr/bin/plaagent` 通过 `planux-qt-run` 启动 `/usr/libexec/plaagent`，无窗口的 `--web` 直接启动 |

在 Planux 构建中缺少必需组件应明确报错。独立版的默认 CMake 配置不能假设
上级目录有 Planux 或 Plaos，也不应在配置阶段自动拉取整套桌面源码。

## 分仓后的开发与发布

1. **应用开发。** 在 `3rdparty/plaagent` 内修改桌面、网页和应用测试。当前 Qt 源码在仓库根目录，网页资源在 `web/`，测试在 `tests/`。
   Planux 的 `distro/package/planux-codex-desktop/` 只保留发行版配置和打包规则。
2. **验证与更新。** 在应用仓库提交并推送，再在 Planux 用 `git add -- 3rdparty/plaagent` 更新版本。
   桌面构建读取索引里固定的提交，用 `git archive` 导出源码。未提交的子模块修改只用于本地开发与测试。
   在 Planux 运行 `bash distro/tests/codex-desktop.sh` 验证桌面集成，在已安装的系统里运行 `python3 3rdparty/plaagent/tests/codex-web.py` 验证网页端。
3. **后续更名。** 在发行版引入 `plaagent` 命令时，保留 `planux-codex` 兼容入口。
   同步更新应用内部拉起网页服务的命令、图标、通知、Dock 映射和版本检查。
   启动器只显示一个图标。保留旧的 Qt 设置标识与私有目录，避免仅因品牌变化
   导致 `QSettings`、`providers.json`、`web.sock`、运行锁和实时回复路径分离。
   继续尊重 `CODEX_HOME`，不移动登录凭据和 CLI 历史。
4. **发布记录。** 首次兼容基线为 Codex CLI 0.177.3。
   打包缓存同时跟踪应用、平台依赖和配方。记录验证过的应用版本与 CLI 版本组合，
   出现回归时可以回退指针，无需回退用户数据。

发布前用旧版配置验证已登录账户、第三方模型、项目置顶和历史会话可用。
分别测试仅启动网页端、两端新建对话、同一会话互斥、另一端跟随、
切换项目重置权限、关闭桌面后网页继续运行，以及旧命令启动时不会重复执行任务。
