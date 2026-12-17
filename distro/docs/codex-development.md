# 在 Planux 中开发 Codex CLI

两个系统配置都使用 `3rdparty/plaagent/3rdparty/codex` 的本地工作树。初始版本为上游
`rust-v0.177.3` 的[源码快照](https://github.com/openai/codex/commit/58a34cdec07973026e933ce8ee6d436df11d22b9)。
需要有 [PlaAgent CLI 私有仓库](https://github.com/guderianXu/plaagent-cli)的读取权限。
首次检出 Planux 后，在仓库根目录运行
`git submodule update --init --recursive -- 3rdparty/plaagent`。
已有检出从官方仓库切换到定制版本时，先更新 PlaAgent，再同步 CLI 地址。

```bash
git submodule update --init -- 3rdparty/plaagent
git -C 3rdparty/plaagent submodule sync -- 3rdparty/codex
git -C 3rdparty/plaagent submodule update --init --recursive -- 3rdparty/codex
```

## 修改放在哪里

| 开发内容 | 目录 |
| --- | --- |
| CLI 参数、命令入口 | `3rdparty/plaagent/3rdparty/codex/codex-rs/cli/` |
| 终端交互和界面 | `3rdparty/plaagent/3rdparty/codex/codex-rs/tui/` |
| 智能体行为、模型调用和会话 | `3rdparty/plaagent/3rdparty/codex/codex-rs/core/` |
| 桌面端与 CLI 的通信实现、协议定义 | `3rdparty/plaagent/3rdparty/codex/codex-rs/app-server/` 和 `app-server-protocol/` |
| Planux 系统适配、启动脚本、依赖版本和安装路径 | `distro/package/planux-codex/` |
| 桌面和网页界面 | `3rdparty/plaagent/qml/`、`3rdparty/plaagent/src/` 和 `3rdparty/plaagent/web/` |
| 跨组件回归测试 | `distro/tests/` |

小改动直接放到对应的 Rust 模块，测试放在同一 crate。只有当多个
crate 需要共享一项 Planux 专属逻辑时，再在 `codex-rs/planux-integration/`
新建独立 crate 并注册到工作区。能通过 CLI 配置、MCP、技能或启动器完成的
系统集成优先留在 Planux 主仓库，减少升级时需要合并的代码。

## 本地编译如何取源码

构建脚本用临时 Git 索引导出当前文件，包含已暂存和未暂存的改动、
删除与未被忽略的新文件。命令行版与桌面版都以导出的 Git 树 ID 和配方
内容判断是否要重建 CLI。原始索引不变，`codex-rs/target/` 不参与构建。
Planux 只在 Buildroot 工作目录调整 `Cargo.lock` 和 Cargo 配置。
首次构建仍需要下载 Cargo 依赖、V8 组件和 Linux 语音运行时。

在 WSL 的 Planux 根目录运行以下检查，仅导出源码并测试缓存逻辑。

```bash
tmp=$(mktemp -d)
bash distro/package/planux-codex/snapshot.sh 3rdparty/plaagent/3rdparty/codex "$tmp/codex.tar"
tar -xOf "$tmp/codex.tar" codex-rs/cli/src/main.rs | head
bash distro/tests/desktop-policy.sh
```

## 验证本地模型身份

Windows 和 Planux 共用 CLI 工作树里的默认提示词。Planux 的桌面端通过
`/usr/bin/codex` 启动同一个 app-server。可在 Planux 上对安装后的 CLI 运行
以下无界面测试，也可把最后一个参数换成解包后的 CLI 绝对路径。

```bash
python3 -B 3rdparty/plaagent/tests/cli-identity.py /usr/lib/planux-codex/bin/codex
```

测试使用临时配置和回环地址上的模拟服务，检查新会话发出的身份提示词和模型 ID。
提示词中的 `PlaAgent, based on Qwen` 是固定文案。切换模型不会改变这段文案，
也不会改变实际发送给服务的模型 ID。已有会话可能保留早先的指令。

## 分支与发布

子模块有自己的 Git 历史。新的检出通常处于 detached HEAD，在改动前用
`git -C 3rdparty/plaagent/3rdparty/codex switch -c planux` 创建开发分支。已有本地分支时
用 `git -C 3rdparty/plaagent/3rdparty/codex switch planux`。将不同功能拆成独立提交。

先将 CLI 的改动推到 `guderianXu/plaagent-cli`，确认其他开发者能从该仓库获取目标提交。
随后在 PlaAgent 提交 `3rdparty/codex` 的版本指针，推送 PlaAgent 后，
回到 Planux 提交 `3rdparty/plaagent` 指针。每一级只记录下一级的提交号。
仅使用上游公开提交时无需更换地址。

同步上游前先提交或保存本地改动。私有仓库以源码快照起步，未导入上游历史。
升级时从 OpenAI 仓库获取新旧版本标签，将两个标签间的差异应用到定制分支，
并同步检查 `planux-codex.mk` 中的版本、
V8 修订、语音运行时、`planux-codex.hash`、Rust 工具链和桌面端协议。
