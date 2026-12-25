# PlaAgent 独立仓库设计

已迁移到私有仓库 [PlaAgent](https://github.com/guderianXu/plaagent)。独立安装和 Planux 均使用 `plaagent`。
Qt 6 桌面应用和独立网页端使用随源码构建的 PlaAgent C++ 核心执行任务。
开发者可以只检出并编译 PlaAgent，在普通 Linux 桌面运行和测试。
Planux 发行版额外提供 Plaos 的桌面集成。

访达、Placode、Dock、系统通知、独立工作区、截图和顶栏的联动方案见[桌面集成设计](plaagent-desktop-integration.md)。

## 仓库边界

| 仓库 | 维护内容 | 交付方式 |
| --- | --- | --- |
| **plaagent** | 工作区、对话、模型服务、额度、技能、权限交互、图片、桌面和网页界面 | 独立构建、测试和发布 Linux 应用 |
| **plaagent-core** | C++20 CLI、会话、技能、MCP 和已支持的 app-server 请求 | 位于 PlaAgent 仓库，Planux 通过 `planux-plaagent-core` 包独立编译 |
| **plaos** | 窗口控件、输入路由、终端组件、访达和桌面环境 | 在 Planux 构建时提供平台组件 |
| **planux** | PlaAgent 版本、CLI 编译配方、安装路径、Qt 启动入口、系统菜单、门户、桌面控制服务和系统测试 | `3rdparty/plaagent` 加发行版打包配方 |

修改界面、接入一个兼容现有协议的模型服务、增加快捷命令，优先在 PlaAgent 完成。
修改执行策略、增加 CLI 协议字段或修改沙箱行为，在 `3rdparty/plaagent/plaagent-core` 中完成。
在 Planux 根目录运行 `git submodule update --init -- 3rdparty/plaagent`，
一次检出客户端与核心。命令行版只需 Qt Core 和 Network，无需编译桌面应用。
[CLI 开发说明](../distro/docs/plaagent-development.md) 介绍本地快照、版本升级和发布顺序。

## 当前目录结构

```text
plaagent/
├── plaagent-core/        C++20 CLI 和 app-server
├── src/                  C++ 入口、会话、平台接入、工作区与网页桥接
├── qml/
│   ├── app/              主窗口和系统分享
│   ├── session/          桌面与网页共用的会话逻辑、网页服务入口
│   ├── chat/             输入框、对话、图片和活动记录
│   ├── workspace/        项目、终端、浏览器和差异预览
│   ├── settings/         设置、主题与模型服务
│   └── common/           通用控件
├── web/                  网页前端、Python 服务及用量预测
├── android/              Android 客户端
├── placode/              项目浏览、图标主题和终端依赖
├── firefox/              独立浏览器工作区
├── render/               富文本渲染依赖
├── assets/               应用图标
├── packaging/linux/      desktop 文件和启动脚本
└── tests/                桌面、网页和协议测试
```

[QML 资源清单](../3rdparty/plaagent/qml/sources.cmake) 将组件映射到原有的 `qrc:/plaagent/` 命名空间。
新增组件时应注册相对路径，并保持文件名唯一。

## 运行方式

```text
plaagent                  Qt 桌面界面 ── 会话逻辑 ── plaagent-core app-server A
                                              │
                                  共享历史、项目元数据和会话锁
                                              │
plaagent --web 8765       独立网页服务 ── 会话逻辑 ── plaagent-core app-server B
```

两端各有自己的进程、当前项目、选中会话和草稿。每个进程通过
`plaagent-core app-server --listen stdio:// --desktop` 与自己的后端通信。两端可以同时处理不同会话。
同一会话只有一端能发起任务和处理审批，另一端可通过现有 `LiveReply` 和
`thread/read` 跟随进度。网页服务可在桌面窗口关闭时继续运行。

在桌面和网页端，已发送的文字可以直接复制。任务停止或完成后，点击「重新编辑」可将原文放回空白输入框，修改后再手动发送。此操作不撤销旧消息或工具操作。历史记录只保存图片数量，需要重新附图。

Planux 默认允许向模型发送图片，普通提问和补充指令均无需配置视觉开关。客户端不再设定附件张数、像素数和总字节数上限，仍会校验图片内容。可处理的图片受解码器、内存、代理及模型服务能力约束。桌面端 GIF、BMP 输入转为静态 PNG。

网页端和 Android 默认在本机按主机、会话保存文字、选区和图片，新对话按项目保存。
需要接续编辑时，在两台设备的「视图 → 草稿与同步」分别开启同步。主机将共享副本保存在
`web-drafts/`，持有该网页服务访问权限的设备可读取。发生冲突时由用户选择保留版本。
断开连接不会删除本机草稿，关闭同步也会保留主机副本。要清除两端副本，请在同步开启时
清空当前草稿。桌面端私有草稿保持独立。

**任务中提问。** 桌面端和网页端发起对话时在 `turn/start` 中设置 `interactive: true`。
Android 通过网页端使用相同的问题卡片。模型需要支持工具调用，具体何时提问由模型决定。
无人值守任务默认不启用这些交互，审查和排队执行的消息也不会等待用户答题。

| 核心工具 | 任务如何继续 |
|---|---|
| `request_user_input` | 等待用户回答或跳过，再继续当前轮次。 |
| `request_user_input_async` | 先处理不依赖答案的工作。若工作已完成，保留问题并等待回复。 |
| `send_message_to_user_async` | 将进度写入当前对话，继续执行，不弹出问题卡片。 |

每轮同时保留一组待答问题，每组最多 4 题，每题最多 6 个选项。选项只填入输入框，
可以改写后再提交。跳过只影响当前题。回答会进入对话历史，请勿填写密码或密钥。
回答不会批准命令。异步回复到达时，正在运行的工具先执行完毕，核心再把工具结果和回答
按顺序交给模型。如果模型正在生成文字，核心保留已输出的部分，带着回答重新请求模型。
停止任务会撤销待答问题，迟到的回复不会进入下一轮。

**模型服务与执行引擎分开处理。** 第一版仅适配 PlaAgent 引擎，官方账户、本地模型
和第三方兼容接口沿用现有服务配置。保留旧的 `planux_` 服务 ID。由引擎报告
模型能力，界面按能力显示额度、思考强度和 Fast。未来有第二个执行引擎时，
再根据真实差异提取公共接口。历史会话保留原有服务绑定，不自动切换目标端点。

**权限由执行端落实。** 两端保留请求批准、帮我批准和完全访问三档，完全访问
需要明确确认。网页服务沿用独立鉴权和 TLS 配置，登录凭据保留在主机端。
浏览器只能提交已支持的操作，桌面控制由宿主环境单独授权。

**内置工具与桌面控制分开。** 桌面端在主窗口内运行终端和 Qt WebEngine 网页标签，
不需要开启桌面控制。网页端浏览器使用隔离框架，不代理主机网络，站点可以拒绝嵌入。
网页终端在「视图 → 隔离终端」申请，必须在主机「设置 → 网页访问」核对申请码和项目路径，
逐次批准。只读项目包括隐藏文件，临时目录可写，网络隔离。主机可随时撤销；
失联 60 秒或授权满 30 分钟即关闭。该限制只针对终端，不改变 PlaAgent 任务权限。

**按对话分配工具。** 即使目录相同，桌面端每个对话的终端进程、分屏、浏览器标签页和
浏览器临时站点数据也互相独立。首次发送消息沿用该草稿的工具；退出应用不持久化进程。
网页端按对话切换隔离框架与独立授权的终端。离开对话后暂停轮询，60 秒内切回可恢复。

## 如何解除对 Planux 源码目录的依赖

[PlaAgent 的 CMake 配置](../3rdparty/plaagent/CMakeLists.txt) 默认构建独立 Linux 版。
Planux 打包配方传入 `-DPLAAGENT_PLANUX=ON`、Plaos 源码目录和 `qt-common` 路径。

| 能力 | 独立 Linux 版 | Planux 版 |
| --- | --- | --- |
| 构建输入 | Qt 6、Qt WebEngine Quick、GIO、WebP、Python 和 C++20 编译器 | 由发行版提供专用 Qt WebEngine 运行库、固定的 Plaos 源码目录、`qt-common` 及 CLI 路径 |
| 窗口与菜单 | 系统装饰与原生菜单 | 共享左上角红黄绿控件和顶部全局菜单 |
| 文件操作 | Qt 原生文件对话框与系统文件管理器接口 | `Planux::FileDialogs` 和 `Planux::Finder` |
| 终端与独立工作区 | 桌面使用内置 PTY，网页终端要求 bubblewrap 和用户命名空间，隔离失败不降级 | 使用发行版 libvterm、bubblewrap，另接入 Plaos 输入路由和桌面控制 MCP |
| 启动 | 普通桌面启动，无需安装 Plaos | `/usr/bin/plaagent` 通过 `planux-qt-run` 启动 `/usr/libexec/plaagent`，无窗口的 `--web` 直接启动 |

在 Planux 构建中缺少必需组件应明确报错。独立版的默认 CMake 配置不能假设
上级目录有 Planux 或 Plaos，也不应在配置阶段自动拉取整套桌面源码。

## 分仓后的开发与发布

1. **应用开发。** 在 `3rdparty/plaagent` 内修改桌面、网页和应用测试。Qt 源码在 `src/` 和 `qml/`，网页资源在 `web/`，测试在 `tests/`。
   Planux 的 `distro/package/planux-plaagent-desktop/` 只保留发行版配置和打包规则。
2. **验证与更新。** 在应用仓库提交并推送，再在 Planux 用 `git add -- 3rdparty/plaagent` 更新版本。
   桌面构建读取索引里固定的提交，用 `git archive` 导出源码。未提交的子模块修改只用于本地开发与测试。
   在 Planux 运行 `bash distro/tests/plaagent-desktop.sh` 验证桌面集成，在已安装的系统里运行 `python3 3rdparty/plaagent/tests/plaagent-web.py` 验证网页端。
3. **统一名称。** 应用入口为 `/usr/bin/plaagent`，桌面文件为 `plaagent.desktop`。
   不安装独立的旧版或验收版入口。
   启动器只显示一个图标。保留桌面 Qt 设置标识、通信套接字和运行锁。
   原生核心和桌面端共享 `~/.plaagent` 下的账号、模型配置和会话，首次使用需重新登录。
   不读取旧版主目录变量，不自动导入或更改旧目录。
4. **发布记录。** 原版请求清单见 [协议基线](../3rdparty/plaagent/tests/app-server-methods.txt)。请求名识别与行为验证分别记录。
   打包缓存同时跟踪应用、平台依赖和配方。记录验证过的应用版本与 CLI 版本组合，
   出现回归时可以回退指针，无需回退用户数据。

发布前验证新目录启动时不继承旧账号和会话，再验证重新登录、第三方模型配置与历史会话持久化。
分别测试仅启动网页端、两端新建对话、同一会话互斥、另一端跟随、
切换项目重置权限、关闭桌面后网页继续运行，以及旧命令启动时不会重复执行任务。
