#define _GNU_SOURCE
#include "desktop-account.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

static const char *desktop_runner(const char *desktop)
{
    return desktop && strcmp(desktop, "sway") == 0
        ? "/usr/libexec/planux-run-sway" : "/usr/libexec/planux-run-plaos";
}

int main(int argc, char **argv)
{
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
    if (setenv("HOME", account->pw_dir, 1) < 0 ||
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
    const char *runner = desktop_runner(getenv("PLANUX_DESKTOP"));
    execl("/usr/bin/dbus-run-session", "dbus-run-session", "--", runner, (char *)NULL);
    perror("Planux: start desktop");
    return 1;
}
