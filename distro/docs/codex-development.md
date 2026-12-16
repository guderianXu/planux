# 在 Planux 中开发 Codex CLI

两个系统配置都使用 `3rdparty/plaagent/3rdparty/codex` 的本地工作树。初始版本为上游
`rust-v0.177.3`。首次检出 Planux 后，在仓库根目录运行
`git submodule update --init --recursive -- 3rdparty/plaagent`。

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

## 分支与发布

子模块有自己的 Git 历史。新的检出通常处于 detached HEAD，在改动前用
`git -C 3rdparty/plaagent/3rdparty/codex switch -c planux` 创建开发分支。已有本地分支时
用 `git -C 3rdparty/plaagent/3rdparty/codex switch planux`。将不同功能拆成独立提交。

长期维护时建议 fork 到自己的 GitHub 账户，保留 OpenAI 为上游。
先将子模块的开发分支推到 fork，确认其他开发者能从该仓库获取目标提交。
在 Planux 根目录用 `git -C 3rdparty/plaagent submodule set-url 3rdparty/codex <fork-url>` 更新共享地址。
随后在 PlaAgent 提交 `.gitmodules` 和 `3rdparty/codex` 的版本指针，推送 PlaAgent 后，
回到 Planux 提交 `3rdparty/plaagent` 指针。每一级只记录下一级的提交号。
仅使用上游公开提交时无需更换地址。

同步上游前先提交或保存本地改动。浅克隆需要按需补齐提交历史，再合并
指定的上游标签。升级版本时同步检查 `planux-codex.mk` 中的版本、
V8 修订、语音运行时、`planux-codex.hash`、Rust 工具链和桌面端协议。
