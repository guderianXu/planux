#include "power.h"
#include "proxy.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/vt.h>
#include <mntent.h>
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
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t shutdown_mode;

// The system bus outlives the greeter and each user's dbus-run-session.
// Keep the nofork process under PID 1, without a polling supervisor.
static pid_t bus_pid = -1;
static time_t bus_started;
static unsigned bus_delay;

static pid_t log_pid = -1;

static void start_logger(unsigned delay)
{
    log_pid = fork();
    if (!log_pid) {
        if (delay) sleep(delay);
        execl("/sbin/planux-logd", "planux-logd", (char *)NULL);
        perror("init: planux-logd");
        _exit(127);
    }
    if (log_pid < 0) perror("init: fork logger");
}

static void log_event(const char *name, int status)
{
    int saved = errno;
    int fd = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        dprintf(fd, "<5>planux-init: %s %s=%d\n", name,
                WIFSIGNALED(status) ? "signal" : "exit",
                WIFSIGNALED(status) ? WTERMSIG(status) : WEXITSTATUS(status));
        close(fd);
    }
    errno = saved;
}

static void service_exit(pid_t pid, int status, pid_t desktop, pid_t power, pid_t proxy)
{
    if (pid <= 0 || shutdown_mode) return;
    if (pid == desktop) log_event("desktop", status);
    if (pid == power) log_event("powerd", status);
    if (pid == proxy) log_event("proxy", status);
    if (pid == bus_pid) log_event("system-bus", status);
    if (pid == log_pid) {
        log_pid = -1;
        if (!WIFSIGNALED(status) || WTERMSIG(status) != SIGTERM) start_logger(15);
    }
}

static void start_system_bus(void)
{
    const char *script = "/usr/libexec/planux-system-bus";
    if (shutdown_mode || access(script, R_OK) != 0) return;
    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    bus_started = now.tv_sec + bus_delay;
    bus_pid = fork();
    if (bus_pid == 0) {
        if (bus_delay) sleep(bus_delay);
        execl("/bin/dash", "dash", script, (char *)NULL);
        perror("init: system bus");
        _exit(127);
    }
    if (bus_pid < 0) perror("init: fork system bus");
}

static void check_system_bus(pid_t finished)
{
    if (finished <= 0 || finished != bus_pid) return;
    bus_pid = -1;
    if (shutdown_mode) return;
    struct timespec now = {0};
    clock_gettime(CLOCK_MONOTONIC, &now);
    if (now.tv_sec - bus_started >= 60) bus_delay = 0;
    bus_delay = !bus_delay ? 1 : bus_delay >= 16 ? 30 : bus_delay * 2;
    if (bus_delay == 1 || bus_delay == 16)
        fprintf(stderr, "init: system bus exited, retry in %us\n", bus_delay);
    start_system_bus();
}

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

static void load_network_drivers(void)
{
    glob_t devices = {0};
    if (glob("/sys/bus/pci/devices/*/modalias", 0, NULL, &devices) == 0) {
        for (size_t i = 0; i < devices.gl_pathc; i++) {
            char alias[256];
            if (power_read(devices.gl_pathv[i], alias, sizeof(alias)) < 0 ||
                strncmp(alias, "pci:", 4) ||
                (!strstr(alias, "bc02sc00") && !strstr(alias, "bc02sc80")))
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

static const char *desktop_session(char *cmdline, int desktop_installed)
{
    const char *session = NULL;
    char *save;
    for (char *arg = strtok_r(cmdline, " \t", &save); arg;
         arg = strtok_r(NULL, " \t", &save)) {
        if (!strcmp(arg, "planux.desktop=plaos")) session = "plaos";
    }
    if (session) return session;
    // The command-line profile shares this init and has no desktop launcher.
    return desktop_installed ? "plaos" : NULL;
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

static pid_t start_desktop(const char *session)
{
    const char *launcher = "/usr/bin/desktop-preview";
    if (access(launcher, X_OK) < 0) return -1;

    pid_t pid = fork();
    if (pid == 0) {
        open_console("/dev/tty1");
        execl(launcher, launcher, session, (char *)NULL);
        perror("init: desktop");
        _exit(127);
    }
    if (pid < 0) perror("init: fork desktop");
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

// sync() alone does not close an NTFS volume. Re-read the mount table on
// retries so nested mounts and applications exiting after SIGTERM get time.
static void unmount_ntfs_media(const char *table)
{
    for (int attempt = 0; attempt <= 30; ++attempt) {
        FILE *fp = setmntent(table, "r");
        if (!fp) {
            perror("init: open mount table");
            return;
        }
        int retry = 0;
        struct mntent entry;
        char buffer[32768];
        while (getmntent_r(fp, &entry, buffer, sizeof(buffer))) {
            const char *path = entry.mnt_dir;
            if (strcmp(entry.mnt_type, "ntfs3") ||
                (strncmp(path, "/run/media/", 11) && strncmp(path, "/media/", 7)))
                continue;
            if (umount2(path, UMOUNT_NOFOLLOW) == 0) continue;
            if (errno == ENOENT || errno == EINVAL) continue;
            if ((errno == EBUSY || errno == EINTR) && attempt < 30) {
                retry = 1;
                continue;
            }
            fprintf(stderr, "init: cannot unmount %s: %s\n", path, strerror(errno));
        }
        if (ferror(fp)) perror("init: read mount table");
        endmntent(fp);
        if (!retry) break;
        usleep(100000);
    }
}

// The launcher is a session leader. Its compositor can outlive the launcher
// while releasing KMS, so wait for the original group, including children
// reparented to init. Never signal a reused PID or block reboot indefinitely.
static int wait_for_desktop_exit(pid_t group, int timeout_ms)
{
    if (group <= 1) return 1;
    struct timespec start, now;
    if (clock_gettime(CLOCK_MONOTONIC, &start) < 0) return 0;
    for (;;) {
        if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) return 0;
        long long elapsed = (long long)(now.tv_sec - start.tv_sec) * 1000 +
                            (now.tv_nsec - start.tv_nsec) / 1000000;
        if (elapsed >= timeout_ms) return 0;
        pid_t reaped = waitpid(-group, NULL, WNOHANG);
        if (reaped > 0 || (reaped < 0 && errno == EINTR)) continue;
        if (reaped < 0 && errno != ECHILD) return 0;
        if (kill(-group, 0) < 0) return errno == ESRCH;
        long remaining = (long)(timeout_ms - elapsed);
        struct timespec pause = {.tv_nsec = (remaining < 20 ? remaining : 20) * 1000000L};
        if (nanosleep(&pause, NULL) < 0 && errno != EINTR) return 0;
    }
}

static void finish_shutdown(pid_t shell_pid, pid_t power_pid, pid_t proxy_pid,
                            pid_t desktop_pid)
{
    if (power_pid > 0) kill(power_pid, SIGTERM);
    if (bus_pid > 0) kill(bus_pid, SIGTERM);
    if (proxy_pid > 0) kill(proxy_pid, SIGTERM);
    if (desktop_pid > 0) {
        kill(-desktop_pid, SIGTERM);
        kill(desktop_pid, SIGTERM);
    }
    if (shell_pid > 0) {
        kill(-shell_pid, SIGTERM);
        kill(shell_pid, SIGTERM);
    }
    if (!wait_for_desktop_exit(desktop_pid, 3000))
        fputs("init: desktop shutdown grace period ended\n", stderr);
    unmount_ntfs_media("/proc/self/mounts");
    log_event(shutdown_mode == 2 ? "reboot-request" : "poweroff-request", 0);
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
    start_logger(0);
    power_enable_swap();
    load_network_drivers();
    make_directory("/data");
    char cmdline[4096];
    if (power_read("/proc/cmdline", cmdline, sizeof(cmdline)) != 0) {
        perror("init: read boot options");
        cmdline[0] = '\0';
    }
    const char *session = desktop_session(cmdline, access("/usr/bin/desktop-preview", X_OK) == 0);
    int desktop_boot = session != NULL;
    pid_t proxy_pid = start_default_proxy();
    if (sethostname("planux", 6) < 0) perror("init: hostname");
    if (!desktop_boot) puts("Planux 0.2");
    /* Graphical sessions restore Wi-Fi after udev has assigned interface names. */
    if (!session && access("/etc/planux-wifi", F_OK) == 0 && fork() == 0) {
        setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
        execl("/sbin/wifi", "wifi", "auto", (char *)NULL);
        _exit(127);
    }

    pid_t power_pid = fork();
    if (power_pid == 0) {
        if (desktop_boot)
            execl("/sbin/planux-powerd", "planux-powerd", "--lock-desktop", (char *)NULL);
        else
            execl("/sbin/planux-powerd", "planux-powerd", (char *)NULL);
        perror("init: planux-powerd");
        _exit(127);
    }
    if (power_pid < 0) perror("init: fork planux-powerd");
    if (session) start_system_bus();
    pid_t desktop_pid = session ? start_desktop(session) : -1;
    if (!desktop_boot && desktop_pid < 0) show_native_console();

    pid_t shell_pid = -1;
    while (!shutdown_mode) {
        if (desktop_boot) {
            if (desktop_pid < 0) {
                sleep(1);
                desktop_pid = start_desktop(session);
                continue;
            }
            int status = 0;
            pid_t finished = waitpid(-1, &status, 0);
            service_exit(finished, status, desktop_pid, power_pid, proxy_pid);
            check_system_bus(finished);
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
            open_console("/dev/tty1");
            setenv("PATH", "/bin:/sbin:/usr/bin:/usr/sbin", 1);
            setenv("HOME", "/data", 1);
            setenv("LANG", "C.UTF-8", 0);
            setenv("TERM", "linux", 0);
            if (chdir("/data") < 0 && chdir("/") < 0)
                perror("init: chdir");
            execl("/bin/sh", "sh", (char *)NULL);
            perror("init: /bin/sh");
            _exit(127);
        }
        for (;;) {
            int status = 0;
            pid_t finished = waitpid(-1, &status, 0);
            service_exit(finished, status, desktop_pid, power_pid, proxy_pid);
            check_system_bus(finished);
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
