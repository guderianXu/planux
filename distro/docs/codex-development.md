# 在 Planux 中开发 PlaAgent CLI

从 Planux 根目录执行 `git submodule update --init -- 3rdparty/plaagent`。
命令行、桌面和 Web 后台共用 [C++20 核心](../../3rdparty/plaagent/plaagent-core/README.md)。
已移除旧 Codex 子模块。构建与运行均不需要 Rust 工具链或外部 CLI。

## 独立验证

Linux 需要 CMake 3.21、Qt 6.4 以上的 Core 和 Network、C++20 编译器、Ninja 和 Python 3。
工作区命令测试还需要 bubblewrap 及可用的用户命名空间。

```bash
cmake -S 3rdparty/plaagent/plaagent-core -B /tmp/plaagent-core-build -G Ninja
cmake --build /tmp/plaagent-core-build
ctest --test-dir /tmp/plaagent-core-build --output-on-failure
```

测试使用回环地址和模拟服务。真实账号、外部模型、桌面会话和硬件仍需分别验证。
Windows 在 PlaAgent 目录使用 x64 MSVC 开发者 PowerShell 运行
`./packaging/windows/build.ps1 -QtDir <Qt目录> -Check -VerifyOnly`，只检查暂存包。

## 打包与版本

Buildroot 继续使用包名 `planux-codex`。命令行构建读取本地 PlaAgent 源码。
桌面构建按 Planux 索引中的 PlaAgent 提交导出源码，客户端与核心使用同一快照。
修改后先在 PlaAgent 仓库提交，再在 Planux 根目录执行 `git add -- 3rdparty/plaagent`。
发布时先推送子模块提交，确保其他开发者能取得该版本，再发布 Planux 引用。

`/usr/bin/codex` 和 `/usr/bin/plaagent-cli` 都执行 `/usr/libexec/plaagent-core`。
旧历史文件保留在原处。导入前用 `plaagent-cli migrate-rollouts 路径.jsonl` 预览，
确认后添加 `--apply`。仅导入支持的文本记录，不复制登录凭据或定时任务。
完整命令范围和限制见核心说明。单独验证 CLI 的依赖可运行 `bash distro/tests/nvidia.sh`。
