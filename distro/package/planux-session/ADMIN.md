# Planux 管理员授权

桌面仍以普通账户启动。桌面版通过 Buildroot 的 sudo 与 PAM 验证调用者的本机账户密码。默认 planux 属于 sudoers 授权账户，允许以任意用户执行命令。锁定账户及空密码无法通过认证。发布前应确认 SSH 的登录策略，设置账户密码也可能启用该账户的远程密码登录。

## 初始化

在 Windows PowerShell 使用 `wsl -d planux_os -u root -- passwd planux` 设置密码。原生系统可在管理员控制台运行 `passwd planux`。已有可用密码时无须重新设置。需要同时启用桌面锁时使用现有 `lock-setup`。

在普通终端执行 `sudo -v` 验证，`sudo -l` 查看权限。每个终端独立缓存 5 分钟，`sudo -k` 撤销当前凭据，`sudo -K` 清除该账户所有 sudo 时间戳。撤销不会终止已经启动的管理员进程。编辑策略使用 `/usr/sbin/visudo`，用 `/usr/sbin/visudo -c` 检查语法。

## 图形应用

使用异步进程启动绝对路径 `/usr/bin/planux-admin`，传入唯一的操作 ID。示例为 `planux-admin system-space`。只在用户明确点击时请求授权。进程退出码为 0 且输出格式正确时使用结果。取消、超时和验证失败均不得自动重试或降级执行。

此入口以 `sudo -A -k` 调用固定的系统程序，忽略并且不刷新终端授权缓存。Qt Quick 密码框通过 planux-qt-run 启动，口令仅通过 askpass 管道传给 sudo。操作描述由系统提供。90 秒后对话框关闭。图形程序本身不提权，禁止把密码放进命令行、日志、环境变量或配置。

新增操作时，将无参数、仅执行单一任务的程序安装为 `/usr/libexec/planux-actions/<id>`，并把面向用户的简短说明安装为 `/usr/share/planux/actions/<id>.txt`。文件及所有上级目录必须由 root 管理，普通账户不可修改。ID 以小写字母或数字起始，最长 64 位，允许小写字母、数字和连字符。不得使用可写目录中的代码、依赖调用方的工作目录或解释任意命令。该机制只覆盖已接入的程序，不是通用 polkit 代理。

当前磁盘清理在“磁盘健康”中明确请求统计 /var/log 与 /var/cache 的文件分配空间。跳过符号链接及其他设备，去重硬链接，不读取文件正文。该统计不表示可释放空间。
