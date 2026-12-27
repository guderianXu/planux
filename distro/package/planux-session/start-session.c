#define _GNU_SOURCE
#include "desktop-account.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <limits.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/inotify.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <time.h>
#include <unistd.h>

static int64_t monotonic_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) < 0)
        return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

/* Wait only for the supervisor's local socket. A probe connection would
 * consume a client slot. Watch before checking to cover a concurrent bind,
 * and always re-check the actual path, including after unrelated events. */
static int wait_socket(const char *path, const char *pid_arg, const char *timeout_arg)
{
    char *end;
    long pid = strtol(pid_arg, &end, 10);
    if (*end || pid <= 0 || pid > INT_MAX)
        return 1;
    long timeout = strtol(timeout_arg, &end, 10);
    int64_t start = monotonic_ms();
    if (*end || timeout <= 0 || timeout > 10000 || start < 0)
        return 1;
    const char *slash = strrchr(path, '/');
    if (!slash || slash == path || !slash[1])
        return 1;
    char *directory = strndup(path, (size_t)(slash - path));
    if (!directory)
        return 1;
    struct pollfd fds[] = {
        { .fd = inotify_init1(IN_CLOEXEC | IN_NONBLOCK), .events = POLLIN },
        { .fd = -1, .events = POLLIN }
    };
#ifdef SYS_pidfd_open
    fds[1].fd = syscall(SYS_pidfd_open, (pid_t)pid, 0);
#endif
    int result = 1, watch = -1;
    for (;;) {
        if (watch < 0 && fds[0].fd >= 0)
            watch = inotify_add_watch(fds[0].fd, directory,
                                     IN_CREATE | IN_MOVED_TO | IN_MOVE_SELF | IN_ONLYDIR | IN_DONT_FOLLOW);
        struct stat st;
        if (kill((pid_t)pid, 0) < 0)
            break;
        if (lstat(path, &st) == 0 && S_ISSOCK(st.st_mode)) {
            result = 0;
            break;
        }
        int64_t now = monotonic_ms();
        if (now < 0 || now - start >= timeout)
            break;
        int remaining = (int)(start + timeout - now);
        /* desktopd may still be creating its directory. Also bound the
         * fallback when the kernel cannot supply one of the two watches. */
        if ((watch < 0 || fds[1].fd < 0) && remaining > 10)
            remaining = 10;
        int rc = poll(fds, 2, remaining);
        if (rc < 0 && errno == EINTR)
            continue;
        if (rc < 0 || fds[1].revents)
            break;
        if (fds[0].revents) {
            char events[4096];
            if (read(fds[0].fd, events, sizeof(events)) < 0 && errno != EINTR && errno != EAGAIN)
                break;
            watch = -1;
        }
    }
    for (int i = 0; i < 2; ++i)
        if (fds[i].fd >= 0)
            close(fds[i].fd);
    free(directory);
    return result;
}

static int prepare_runtime(uid_t uid, gid_t gid)
{
    const char *directory = "/run/planux-session";
    if (mkdir(directory, 0700) < 0 && errno != EEXIST)
        return -1;
    int fd = open(directory, O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0)
        return -1;
    int result = fchmod(fd, 0700);
    if (result == 0)
        result = fchown(fd, uid, gid);
    int error = errno;
    close(fd);
    errno = error;
    return result;
}

int main(int argc, char **argv)
{
    if (argc == 5 && !strcmp(argv[1], "--wait-socket"))
        return wait_socket(argv[2], argv[3], argv[4]);

    const struct passwd *account = desktop_account();
    if (!account || account->pw_uid == 0 || account->pw_gid == 0) {
        fprintf(stderr, "Planux: missing unprivileged desktop account\n");
        return 1;
    }

    uid_t uid = account->pw_uid;
    gid_t gid = account->pw_gid;
    if (argc == 2 && !strcmp(argv[1], "--prepare")) {
        if (prepare_runtime(uid, gid) < 0) {
            perror("Planux: initialize desktop runtime directory");
            return 1;
        }
        return puts(account->pw_name) < 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--account"))
        return puts(account->pw_name) < 0;
    if (argc != 1)
        return 1;
    if (setenv("HOME", account->pw_dir, 1) < 0 || setenv("SHELL", account->pw_shell, 1) < 0 ||
        setenv("USER", account->pw_name, 1) < 0 || setenv("LOGNAME", account->pw_name, 1) < 0) {
        perror("Planux: set desktop environment");
        return 1;
    }
    if (initgroups(getenv("USER"), gid) < 0 || setresgid(gid, gid, gid) < 0 ||
        setresuid(uid, uid, uid) < 0) {
        perror("Planux: drop desktop privileges");
        return 1;
    }
    if (chdir(getenv("HOME")) < 0) {
        perror("Planux: enter desktop home");
        return 1;
    }
    const char *runner = "/usr/libexec/planux-run-plaos";
    execl("/usr/bin/dbus-run-session", "dbus-run-session", "--", runner, (char *)NULL);
    perror("Planux: start desktop");
    return 1;
}
