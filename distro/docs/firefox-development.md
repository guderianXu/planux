# 在 Planux 中开发 Firefox

完整源码随 Planux 主仓库检出，位于 [`3rdparty/firefox`](../../3rdparty/firefox/)。
直接修改这里的文件。清理 Buildroot 缓存不会删除这份源码。

| 开发内容 | 位置 |
| --- | --- |
| 窗口按钮和全屏命令 | `3rdparty/firefox/browser/base/content/titlebar-items.inc.xhtml` |
| 标签栏与窗口样式 | `3rdparty/firefox/browser/themes/linux/browser.css` |
| 窗口按钮的英文提示和无障碍标签 | `3rdparty/firefox/browser/locales/en-US/browser/browser.ftl` |
| 渲染、DOM、JavaScript 引擎 | `3rdparty/firefox/layout/`、`dom/`、`js/src/` |
| Cargo 构建工具的宿主链接逻辑 | `3rdparty/firefox/build/cargo-linker` |
| 编译选项、启动器和默认偏好 | `distro/package/planux-firefox/` |

## 构建如何读取修改

桌面构建用临时 Git 索引导出 Firefox 子目录，包含已暂存和未暂存的编辑、
文件删除以及未被忽略的新文件。Git 中的可执行权限会保留。源码树 ID、
打包规则或共享窗口样式变化时，构建脚本会让 Firefox 的旧构建缓存失效。
共享样式只追加到 Buildroot 工作副本。WASI SDK 仍由 Buildroot 下载和校验。

在 WSL 的 Planux 根目录可以单独检查导出的源码和缓存逻辑。首次导出需要
数 GiB 临时空间，以下命令不会构建系统镜像。

```bash
tmp=$(mktemp -d)
bash distro/package/planux-firefox/snapshot.sh 3rdparty/firefox "$tmp/firefox.tar"
tar -xOf "$tmp/firefox.tar" browser/config/version_display.txt
bash distro/tests/desktop-policy.sh
```

## 导入基线

首次导入使用 Mozilla 的 [Firefox 153.8.0 ESR 源码发行包](https://ftp.mozilla.org/pub/firefox/releases/153.8.0esr/source/firefox-153.8.0esr.source.tar.xz)。
导入前已按项目原有的 SHA-512 记录校验。上表中的窗口控件、样式、语言资源
和 Cargo 链接逻辑已合入源文件，升级时应保留这些修改。原始源码包的校验值为

```text
b6991b55e4a0bff7320ac5f3db1330ce63e274a9f77c6e7e623713ec05aca8d7433a9acdf3f6e12aa1b2878cd2d2b81e6fe78100a68a5384a2f327e8de5a02ce
```
