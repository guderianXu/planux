#include "power.h"
#include "proxy.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/vt.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mount.h>
#include <sys/reboot.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

static volatile sig_atomic_t shutdown_mode;

static void request_shutdown(int signal_number)
{
    shutdown_mode = signal_number == SIGUSR2 ? 2 : 1;
}

static void make_directory(const char *path)
{
    if (mkdir(path, 0755) < 0 && errno != EEXIST)
        fprintf(stderr, "init: mkdir %s: %s\n", path, strerror(errno));
}

static void mount_filesystem(const char *source, const char *target,
                             const char *type)
{
    make_directory(target);
    if (mount(source, target, type, 0, NULL) < 0 && errno != EBUSY)
        fprintf(stderr, "init: mount %s: %s\n", target, strerror(errno));
}

static void load_wireless_drivers(void)
{
    glob_t devices = {0};
    if (glob("/sys/bus/pci/devices/*/modalias", 0, NULL, &devices) == 0) {
        for (size_t i = 0; i < devices.gl_pathc; i++) {
            char alias[256];
            if (power_read(devices.gl_pathv[i], alias, sizeof(alias)) < 0 ||
                strncmp(alias, "pci:", 4) || !strstr(alias, "bc02sc80"))
                continue;
            pid_t child = fork();
            if (child == 0) {
                execl("/sbin/modprobe", "modprobe", "-q", "-b", alias, (char *)NULL);
                perror("init: modprobe");
                _exit(127);
            }
            if (child < 0) perror("init: fork modprobe");
            else while (waitpid(child, NULL, 0) < 0 && errno == EINTR) {}
        }
    }
    globfree(&devices);
}

static int setup_codex_guest(void)
{
    char cmdline[4096], *save;
    int requested = 0;
    unsigned int proxy_port = 0;
    if (power_read("/proc/cmdline", cmdline, sizeof(cmdline)) < 0) return 0;
    for (char *arg = strtok_r(cmdline, " ", &save); arg;
         arg = strtok_r(NULL, " ", &save)) {
        if (strcmp(arg, "planux.codex=1") == 0) requested = 1;
        const char key[] = "planux.codex_proxy_port=";
        if (strncmp(arg, key, sizeof(key) - 1) != 0) continue;
        const char *number = arg + sizeof(key) - 1;
        char *end;
        unsigned long port = strtoul(number, &end, 10);
        if (end != number && !*end && port > 0 && port <= 65535)
            proxy_port = (unsigned int)port;
    }
    if (!requested) return 0;
    if (access("/data/codex-dist/bin/codex", X_OK) < 0) {
        perror("Planux: Codex debug disk");
        return 0;
    }

    char netinfo[1024];
    if (power_read("/proc/net/pnp", netinfo, sizeof(netinfo)) == 0) {
        FILE *resolver = fopen("/etc/resolv.conf", "w");
        if (resolver) {
            for (char *line = strtok_r(netinfo, "\n", &save); line;
                 line = strtok_r(NULL, "\n", &save)) {
                if (strncmp(line, "nameserver ", 11) == 0)
                    fprintf(resolver, "%s\n", line);
            }
            if (fclose(resolver) != 0) perror("Planux: write /etc/resolv.conf");
        } else perror("Planux: open /etc/resolv.conf");
    } else perror("Planux: DHCP DNS");

    setenv("CODEX_HOME", "/data/.codex", 1);
    setenv("SSL_CERT_FILE", "/data/ca-certificates.crt", 1);
    setenv("SHELL", "/bin/sh", 1);
    setenv("TERM", "xterm-256color", 1);
    if (proxy_port) {
        char proxy[48];
        snprintf(proxy, sizeof(proxy), "http://10.0.2.2:%u", proxy_port);
        setenv("HTTPS_PROXY", proxy, 1);
        setenv("HTTP_PROXY", proxy, 1);
        setenv("NO_PROXY", "localhost,127.0.0.1,::1", 1);
    }
    puts("Planux: Codex debug guest (codex login --device-auth)");
    return 1;
}

static int has_boot_argument(const char *argument)
{
    char cmdline[4096], *save;
    if (power_read("/proc/cmdline", cmdline, sizeof(cmdline)) < 0) return 0;
    for (char *arg = strtok_r(cmdline, " ", &save); arg;
         arg = strtok_r(NULL, " ", &save))
        if (strcmp(arg, argument) == 0) return 1;
    return 0;
}

static void open_console(const char *device)
{
    if (setsid() < 0) perror("init: setsid");
    int fd = open(device, O_RDWR | O_NOCTTY);
    if (fd < 0) fd = open("/dev/console", O_RDWR | O_NOCTTY);
    if (fd < 0) {
        perror("init: console");
        _exit(1);
    }
    if (ioctl(fd, TIOCSCTTY, 0) < 0)
        perror("init: controlling terminal");
    for (int i = 0; i < 3; i++)
        if (dup2(fd, i) < 0) { perror("init: dup2"); _exit(1); }
    if (fd > 2) close(fd);
}

static pid_t start_desktop_preview(int native_boot)
{
    const char *launcher = "/usr/bin/desktop-preview";
    if (access(launcher, X_OK) < 0) return -1;

    pid_t pid = fork();
    if (pid == 0) {
        if (native_boot) {
            open_console("/dev/tty1");
            if (setenv("SEATD_VTBOUND", "1", 1) < 0) {
                perror("init: desktop seat");
                _exit(1);
            }
        } else if (setsid() < 0) {
            perror("init: desktop preview session");
            _exit(1);
        }
        execl(launcher, launcher, (char *)NULL);
        perror("init: desktop preview");
        _exit(127);
    }
    if (pid < 0) perror("init: fork desktop preview");
    return pid;
}

static void show_native_console(void)
{
    int fd = open("/dev/tty0", O_RDWR | O_CLOEXEC | O_NOCTTY);
    if (fd < 0) {
        perror("init: open VT");
        return;
    }
    if (ioctl(fd, VT_ACTIVATE, 1) < 0)
        perror("init: activate console");
    close(fd);
}

static void finish_shutdown(pid_t shell_pid, pid_t power_pid, pid_t proxy_pid,
                            pid_t desktop_pid)
{
    if (power_pid > 0) kill(power_pid, SIGTERM);
    if (proxy_pid > 0) kill(proxy_pid, SIGTERM);
    if (desktop_pid > 0) {
        kill(-desktop_pid, SIGTERM);
        kill(desktop_pid, SIGTERM);
    }
    if (shell_pid > 0) {
        kill(-shell_pid, SIGTERM);
        kill(shell_pid, SIGTERM);
    }
    sync();
    if (umount2("/data", MNT_DETACH) < 0 && errno != EINVAL)
        fprintf(stderr, "init: unmount /data: %s\n", strerror(errno));
    sync();
    int command = shutdown_mode == 2 ? RB_AUTOBOOT : RB_POWER_OFF;
    fprintf(stderr, "Planux: %s\n", shutdown_mode == 2 ? "rebooting" :
            "powering off");
    if (reboot(command) < 0) perror("init: reboot");
    for (;;) pause();
}

int main(void)
{
    if (getpid() != 1) {
        fprintf(stderr, "init: must run as PID 1\n");
        return 1;
    }
    struct sigaction action = {.sa_handler = request_shutdown};
    sigemptyset(&action.sa_mask);
    sigaction(SIGUSR1, &action, NULL);
    sigaction(SIGUSR2, &action, NULL);
    mount_filesystem("devtmpfs", "/dev", "devtmpfs");
    mount_filesystem("proc", "/proc", "proc");
    mount_filesystem("sysfs", "/sys", "sysfs");
    make_directory("/run");
    if (mount("tmpfs", "/run", "tmpfs", MS_NOSUID | MS_NODEV, "mode=0755") < 0 &&
        errno != EBUSY)
        perror("init: mount /run");
    power_enable_swap();
    load_wireless_drivers();
    make_directory("/data");
    int native_boot = has_boot_argument("planux.native=1");
    int sway_boot = has_boot_argument("planux.sway=1");
    int protected_desktop = native_boot && sway_boot;
    if (!native_boot && mount("/dev/vdb", "/data", "ext4", 0, NULL) < 0)
        fprintf(stderr, "init: /data unavailable: %s\n", strerror(errno));
    int codex_guest = setup_codex_guest();
    pid_t proxy_pid = start_default_proxy();
    if (sethostname("planux", 6) < 0) perror("init: hostname");
    puts(native_boot ? "Planux 0.2 - UEFI desktop preview" :
         "Planux 0.2 - C commands (type help)");

    pid_t power_pid = fork();
    if (power_pid == 0) {
        if (sway_boot)
            execl("/sbin/planux-powerd", "planux-powerd", "--lock-desktop", (char *)NULL);
        else
            execl("/sbin/planux-powerd", "planux-powerd", (char *)NULL);
        perror("init: planux-powerd");
        _exit(127);
    }
    if (power_pid < 0) perror("init: fork planux-powerd");
    pid_t desktop_pid = start_desktop_preview(native_boot);
    if (native_boot && !protected_desktop && desktop_pid < 0) show_native_console();

    pid_t shell_pid = -1;
    while (!shutdown_mode) {
        if (protected_desktop) {
            if (desktop_pid < 0) {
                sleep(1);
                desktop_pid = start_desktop_preview(native_boot);
                continue;
            }
            pid_t finished = waitpid(-1, NULL, 0);
            if (finished == desktop_pid) desktop_pid = -1;
            if (finished == proxy_pid) proxy_pid = -1;
            if (finished == power_pid) power_pid = -1;
            continue;
        }
        shell_pid = fork();
        if (shell_pid < 0) {
            perror("init: fork");
            sleep(1);
            continue;
        }
        if (shell_pid == 0) {
            const char *console = "/dev/ttyS0";
            if (native_boot) console = desktop_pid > 0 ? "/dev/tty2" : "/dev/tty1";
            open_console(console);
            setenv("PATH", codex_guest ?
                   "/bin:/sbin:/usr/bin:/usr/sbin:/data/codex-dist/bin:/data/codex-dist/codex-path" :
                   "/bin:/sbin:/usr/bin:/usr/sbin", 1);
            setenv("HOME", "/data", 1);
            if (chdir("/data") < 0 && chdir("/") < 0)
                perror("init: chdir");
            execl("/bin/sh", "sh", (char *)NULL);
            perror("init: /bin/sh");
            _exit(127);
        }
        for (;;) {
            int status;
            pid_t finished = waitpid(-1, &status, 0);
            if (shutdown_mode) break;
            if (finished == shell_pid) break;
            if (finished == power_pid) {
                fprintf(stderr, "init: power policy exited\n");
                power_pid = -1;
            }
            if (finished == proxy_pid) {
                fprintf(stderr, "init: local proxy exited\n");
                proxy_pid = -1;
            }
            if (finished == desktop_pid && finished > 0) {
                fprintf(stderr, "init: desktop preview exited\n");
                desktop_pid = -1;
                if (native_boot) {
                    show_native_console();
                    kill(-shell_pid, SIGTERM);
                    kill(shell_pid, SIGTERM);
                }
            }
            if (finished < 0 && errno != EINTR) {
                perror("init: waitpid");
                break;
            }
        }
        if (!shutdown_mode) {
            shell_pid = -1;
            sleep(1);
        }
    }
    finish_shutdown(shell_pid, power_pid, proxy_pid, desktop_pid);
    return 0;
}
