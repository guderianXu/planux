# 在 Planux 中开发 Plafox

应用名为 Plafox，桌面文件为 `plafox.desktop`，公开命令为 `/usr/bin/plafox`。
旧的 `firefox` 命令链接到同一启动脚本。品牌文案与字标位于
[`browser/branding/plafox`](../../3rdparty/plafox/browser/branding/plafox/)。
浏览器继续使用原有的 Mozilla 配置和缓存目录，按旧的安装路径识别默认配置。
站点兼容标识、扩展 ID 和上游发布标签保持不变。

## 桌面集成

默认界面语言为简体中文，缺少翻译时使用英语。用户可以在设置中更换语言。
应用偏好安装在 `/usr/lib/plafox/browser/defaults/preferences/planux.js`，
在浏览器内置默认值之后读取，不改写用户配置。新标签页保留搜索、常用网站
和用户固定的快捷方式。首次启动不打开欢迎页，默认不展示赞助内容和推荐文章。

Plaos 会话使用 GTK 的门户设置调用访达。Plafox 通过 Wayland AppMenu 和
会话 D-Bus 导出每个窗口的命令，运行时需要 `planux-dbusmenu` 提供的两项库。
只要合成器提供 AppMenu 协议，Wayland 窗口就能关联菜单，无需 X11 的
`com.canonical.AppMenu.Registrar`。Wayland 不返回顶栏加载确认，保留 Alt
调出本地菜单的入口。更新菜单状态时保留已有项目的编号，避免展开的菜单意外关闭。

顶栏首先显示「Plafox」，提供关于、设置、性能和退出命令。「窗口」菜单位于「帮助」之前，
提供最小化、最大化或还原、退出全屏和标签页操作。
只有一个可见标签页时，「上一个标签页」和「下一个标签页」不可用。窗口按钮与菜单共用浏览器命令。
绿色按钮切换全屏，Alt 点击切换最大化，F11 沿用浏览器全屏命令。
在 `PLANUX_WINDOW_DECORATIONS=1` 的会话中，GTK 标题栏按关闭、最小化、全屏的顺序
在左侧排列按钮，其他环境沿用 GTK 设置。按钮命中区与拖动区分开，标准密度横向标签页
的关闭按钮在悬停前后保持相同宽度。

升级 ESR 时同步更新 `planux-plafox.hash` 中对应版本的 `linux-x86_64/xpi/zh-CN.xpi`
校验值。构建从已校验的语言包中提取翻译，应用 Plafox 品牌和窗口文案，再将两种语言
一同打包。打包后 `check-locales.py` 检查两个 `omni.ja` 的语言注册、品牌和窗口文案。

完整源码和浏览器定制由私有仓库 [Plafox](https://github.com/guderianXu/plafox) 维护。
Planux 通过 [`3rdparty/plafox`](../../3rdparty/plafox/) 子模块固定版本。
首次检出需要两个仓库的读取权限，在 Planux 根目录执行以下命令。

```bash
git submodule update --init -- 3rdparty/plafox
git submodule status -- 3rdparty/plafox
```

直接在子模块中建立开发分支并修改代码。先提交和推送 Plafox，再在 Planux 中
用 `git add 3rdparty/plafox` 记录新指针。旧工作区切换到子模块前，先保存
原目录中的本地修改。清理 Buildroot 缓存不会删除子模块源码。

| 开发内容 | 位置 |
| --- | --- |
| 窗口按钮和全屏命令 | `3rdparty/plafox/browser/base/content/titlebar-items.inc.xhtml` |
| 窗口菜单和状态 | `3rdparty/plafox/browser/base/content/browser-menubar.inc.xhtml`、`browser-menubar.js` |
| Wayland AppMenu 和 D-Bus 菜单导出 | `3rdparty/plafox/widget/gtk/NativeMenuGtk.cpp` |
| 标签栏与窗口样式 | `3rdparty/plafox/browser/themes/linux/browser.css` |
| 窗口按钮的英文提示和无障碍标签 | `3rdparty/plafox/browser/locales/en-US/browser/browser.ftl` |
| 渲染、DOM、JavaScript 引擎 | `3rdparty/plafox/layout/`、`dom/`、`js/src/` |
| Cargo 构建工具的宿主链接逻辑 | `3rdparty/plafox/build/cargo-linker` |
| GCC 与 Rust bindgen 适配 | `3rdparty/plafox/build/moz.configure/bindgen.configure`、`config/makefiles/rust.mk`、`third_party/rust/bindgen/` |
| Planux Codex Browser 内置扩展 | `3rdparty/plafox/browser/extensions/planux/`、`browser/components/BrowserGlue.sys.mjs` |
| 编译选项、启动器和默认偏好 | `distro/package/planux-plafox/` |

## 构建如何读取修改

桌面构建复制 Plafox 的 Git 索引，在临时副本中导出当前工作树，包含已暂存和未暂存的编辑、
文件删除以及未被忽略的新文件。Git 中的可执行权限会保留。
桌面构建对照上次成功构建的文件清单选择更新方式。

| 改动 | 处理方式 |
| --- | --- |
| 启动脚本、桌面入口或默认偏好 | 仅重新安装 |
| 已有界面脚本、样式、语言或品牌资源 | 导出差异，执行 `mach build faster` 和打包 |
| 已有 C++、头文件或 Rust 源码 | 保留对象目录，交给 `mach build` 做依赖分析和增量编译 |
| 文件新增、删除、移动、权限变化，或构建参数、共享样式变化 | 重新导出并清理包构建目录 |

未识别的改动、超过 64 个文件的变更及中断的增量构建也会走完整流程。
手动运行 `snapshot.sh` 时仅传入源码和输出路径，即可得到完整快照。
共享样式只追加到 Buildroot 工作副本。当前版本使用 GCC 和 GNU ld，
工具链选项和构建检查见 `distro/package/planux-plafox/`。

在 WSL 的 Planux 根目录可以单独检查导出的源码和缓存逻辑。首次导出需要
数 GiB 临时空间，以下命令不会构建系统镜像。

```bash
tmp=$(mktemp -d)
bash distro/package/planux-plafox/snapshot.sh 3rdparty/plafox "$tmp/plafox.tar"
tar -xOf "$tmp/plafox.tar" browser/config/version_display.txt
bash distro/tests/desktop-policy.sh
bash distro/tests/plafox-cache.sh
bash distro/tests/plafox.sh
bash distro/tests/dock-windows.sh --plafox
```

可将已生成浏览器资源的 `obj` 目录传给 `distro/tests/plafox.sh`，同时检查
构建产物中的程序名、窗口标识、网页兼容标识和字标。Dock 单项测试使用模拟启动器，
实际浏览器窗口和旧用户配置仍需在桌面会话里验证。

## 在 Plaos 会话中测试菜单

在有独立会话总线、提供 Wayland AppMenu 的 Plaos 测试桌面运行下列命令。
第二个参数是当前合成器通过 `--state-json` 写出的状态文件。测试需要 Python 的
`dbus` 模块、已打包中文资源的浏览器以及两个可动态加载的 dbusmenu 库。

```bash
python3 distro/tests/plafox-menu.py /usr/bin/plafox "$XDG_RUNTIME_DIR/plaos/state.json"
python3 distro/tests/plafox-menu.py /usr/bin/plafox "$XDG_RUNTIME_DIR/plaos/state.json" --idle-tab
python3 distro/tests/plafox-menu.py /usr/bin/plafox "$XDG_RUNTIME_DIR/plaos/state.json" --memory-saver
python3 distro/tests/plafox-menu.py /usr/bin/plafox "$XDG_RUNTIME_DIR/plaos/state.json" --batch-tabs
python3 distro/tests/plafox-menu.py /usr/bin/plafox "$XDG_RUNTIME_DIR/plaos/state.json" --saver-deadline
python3 distro/tests/plafox-menu.py /usr/bin/plafox "$XDG_RUNTIME_DIR/plaos/state.json" --site-awake
```

测试使用临时配置启动独立实例，核对菜单服务所属进程，再通过 D-Bus 发送打开、
点击和关闭事件。检查标签页命令的可用性、菜单编号、多窗口归属、失焦命令以及
最小化和最大化切换。第一条命令还会验证 10、30、60 分钟的单选状态以及新窗口
是否继承等待时间。测试期间保持测试窗口在前台。它不会操作已有的浏览器窗口。
还需在顶栏用鼠标和键盘展开、切换和关闭菜单，检查 Alt 回退、全屏返回和跨屏拖动。

第二条命令专测「Plafox → 性能 → 休眠一个空闲标签页」。它仅在临时配置中将
空闲阈值设为零，用回环网页分配并写入 48 MiB 内存，切到标签页内存详情后请求
休眠，再切回原网页等待新的加载信号。脚本在休眠前后各等待 5 秒，记录浏览器
进程树的 PSS 和进程数。预分配、进程退出及共享内存都会影响差值，验收依据是
命令状态和网页恢复，内存读数仅供对比。

第三条命令在临时配置中把自动休眠阈值缩短为 3 秒。它用系统菜单勾选「保持当前
标签页唤醒」并开启自动休眠，检查过了两轮定时检查后网页仍在。随后取消保护，
等待该网页自动休眠，关闭自动休眠，再切回并验证重新加载。手动和自动测试都在
相同的标签页组合下采样 PSS。默认配置仍需以真实等待时间检查休眠时机。

第四条命令将原网页标记为保持唤醒，再通过「窗口」菜单复制三次。切到内存详情页
前后分别核对批量菜单的数量为 2 和 3。执行「休眠 3 个空闲标签页」后，检查三次
切回均收到重新加载信号，回到受保护的原网页时没有新信号。每页写入 48 MiB，
进程树的 PSS 还包括内容进程开销。另用 `bash distro/tests/plafox.sh` 验证
1,000 个模拟标签页的遍历次数、候选顺序、五页上限和操作中断。

第五条命令约需两分半钟。它在临时配置中把自动阈值设为 135 秒，手动阈值设为零。
第 123 秒检查手动休眠命令仍可用，第 138 秒左右复查该页已休眠，随后切回验证
重新加载。按固定的 60 秒间隔检查要等到第 180 秒才会处理该页。

第六条命令用同一个临时配置启动六次浏览器。保存网站规则后，用 `-private-window`
和 `-private` 分别验证选项已禁用，再检查不同端口不继承规则。回到原网站后，
确认同源标签页均受保护，取消规则后能休眠并重新加载，最后重启验证规则已移除。

从终端以 `PLANUX_APP_TRACE=1 /usr/bin/plafox -no-remote -profile "$tmp/profile"`
启动新实例（先创建空的配置目录），查看 `Plafox graphics` 日志。对照「性能」
菜单中的实际渲染器和图形信息页，检查窗口协议、WebRender、DMA-BUF 和硬件视频
解码的状态与回退原因。可另用 `PLANUX_APP_RENDERER=software` 做对照。识别到
硬件适配器仍可能使用软件合成，实际视频解码还需播放相应格式的视频验证。

## 普通窗口网页点击验证

在 Plaos 中用 Plafox 打开 [九点点击测试页](../tests/plafox-clicks.html)，用鼠标点击每个
蓝色方块的中心。在普通窗口、调整大小、全屏和退出全屏后各验证一次，每轮应有九个
方块变绿。网页脚本直接调用 `click()` 不能验证合成器的指针映射。

若普通窗口越靠右下偏差越大，检查 `0140-xdg-client-geometry.patch`。GTK 的
`xdg_surface.window_geometry` 可以排除阴影。窗口布局使用可见尺寸，主表面按
`destinationSize` 保留阴影空间，子表面和输入都从同一个表面原点计算。

## 内存和启动验证

物理内存不超过 8 GiB 时，启用站点隔离的浏览器最多预留一个空闲内容进程。
更大内存沿用上游的预留数量，活跃站点的进程分配不受此限制。低内存时由 Gecko
选择可卸载的后台标签页。PlaAgent 软渲染工作区关闭新标签页和内容进程预加载。
性能菜单的手动休眠只处理前台窗口中空闲至少 10 分钟（默认值）的普通 HTTP(S)
网页。单页命令只处理最久未访问的合格网页。批量命令按空闲时间从长到短选出
最多 5 个网页，不足 2 个时禁用。两项命令都跳过固定、分屏、隐私、正在发声、
画中画和实时通信等标签页。切回后需要重新加载，网页内存中的临时状态可能丢失。

菜单展开时只保留本次候选。点击后重新核对名单，逐页保存并复核状态。处理中发生
导航、页面开始播放或拒绝卸载时跳过该页，不另选网页补位。切换标签页或窗口时
中止剩余操作。自动休眠只遍历一次标签页列表，仍在保存会话后单独复核目标。

「自动休眠空闲标签页」默认关闭，开关保存在当前配置的
`browser.plafox.memorySaver.enabled`。「自动休眠等待时间」提供 10、30、60 分钟
三个选项，默认 30 分钟。各窗口共用 `browser.plafox.memorySaver.delayMs`，实际
阈值不会短于 `browser.tabs.min_inactive_duration_before_unload`。低于下限的选项
会禁用，锁定偏好时不可改动。自定义值不匹配任何预设时保留原值，不勾选预设。

开启时整个浏览器共用一个低优先级定时器，每次只在前台窗口中尝试休眠一个网页。
通常每分钟检查一次。如果后台网页都未达到阈值，在同一次遍历中计算最早到期时间，
按剩余时长安排下次检查，最短间隔为 1 秒。若定时器提前触发，仍以实际空闲时间为准。
打开、切换、取消固定或恢复标签页以及窗口失焦时恢复常规检查。
有达到阈值的网页时继续定期检查，以便识别停止播放等状态变化。关闭或调整等待
时间会取消正在等待会话保存的自动操作。网页拒绝卸载后，经过一个自动休眠周期
才再次尝试该页。

开启 `PLANUX_APP_TRACE=1` 后，`Plafox memory saver` 日志中的 `nextCheckMs`
为本轮计划的下次检查间隔，`ready` 表示是否有候选网页。网页可以在保存状态时
拒绝卸载，因此仍需切回验证恢复行为。该日志不记录网页标题或地址。

手动和定时休眠在保存会话前后都检查表单缓存。网页脚本自行保存的草稿可能无法识别。
「保持当前标签页唤醒」只标记该标签页，不保存网址，不随浏览器重启恢复。
该标记同时阻止 Plafox 手动休眠、定时休眠和 Gecko 低内存卸载，不影响用户关闭网页。

「始终保持此网站唤醒」独立于单个标签页的标记。普通 HTTP(S) 页面使用 Gecko
权限管理器保存 `plafox-keep-awake`，仅匹配相同协议、主机和端口，不保存路径或
查询参数。会话、窗口或页面主体任一标记为隐私浏览时，均不读取或修改网站规则。
打开菜单后切换页面会使旧命令失效。每次扫描仅在本轮同步遍历中复用同源查询结果，
异步保存标签页状态后再次检查保护，避免误休眠刚受保护的页面。

在 Linux 上可单独测量当前版本，也可以用同一可执行文件对比两组默认偏好。脚本使用临时配置，
通过本机回环页面测量首次两次动画帧回调完成的时间，十秒后汇总进程树 PSS。
这项无头测试无法验证桌面首帧、硬件解码或不同浏览器二进制之间的性能变化。

```bash
python3 distro/tests/plafox-performance.py /usr/bin/plafox --rounds 3
git show 79dddf2f70:distro/package/planux-plafox/planux-prefs.js > "$tmp/before.js"
python3 distro/tests/plafox-performance.py /usr/bin/plafox --before "$tmp/before.js" --rounds 4
```

## 导入基线

Plafox 的 `firefox-153.8.0esr` 标签对应 Mozilla 的 [Firefox 153.8.0 ESR 源码发行包](https://ftp.mozilla.org/pub/firefox/releases/153.8.0esr/source/firefox-153.8.0esr.source.tar.xz)。
浅克隆可先运行 `git -C 3rdparty/plafox fetch origin tag firefox-153.8.0esr`，
再用 `git -C 3rdparty/plafox diff --stat firefox-153.8.0esr HEAD` 查看本地版本的改动。
导入前已按项目原有的 SHA-512 记录校验。上表中的窗口控件、样式、语言资源
和 Cargo 链接逻辑已合入源文件，升级时应保留这些修改。原始源码包的校验值为

```text
b6991b55e4a0bff7320ac5f3db1330ce63e274a9f77c6e7e623713ec05aca8d7433a9acdf3f6e12aa1b2878cd2d2b81e6fe78100a68a5384a2f327e8de5a02ce
```
