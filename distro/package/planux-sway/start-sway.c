#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <security/pam_appl.h>
#include <security/pam_misc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static int prepare_runtime(uid_t uid, gid_t gid)
{
    const char *directory = "/run/planux-sway";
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

static int authenticate_console(void)
{
    const struct pam_conv conversation = {misc_conv, NULL};
    pam_handle_t *handle;
    int result = pam_start("planux-lock", "planux", &conversation, &handle);
    if (result != PAM_SUCCESS)
        return -1;
    result = pam_authenticate(handle, PAM_DISALLOW_NULL_AUTHTOK);
    if (result == PAM_SUCCESS)
        result = pam_acct_mgmt(handle, PAM_DISALLOW_NULL_AUTHTOK);
    pam_end(handle, result);
    return result == PAM_SUCCESS ? 0 : -1;
}

int main(int argc, char **argv)
{
    const struct passwd *account = getpwnam("planux");
    if (!account || account->pw_uid == 0 || account->pw_gid == 0) {
        fprintf(stderr, "Planux: missing unprivileged desktop account\n");
        return 1;
    }

    uid_t uid = account->pw_uid;
    gid_t gid = account->pw_gid;
    if (argc == 2 && strcmp(argv[1], "--prepare") == 0) {
        if (prepare_runtime(uid, gid) == 0)
            return 0;
        perror("Planux: initialize Sway runtime directory");
        return 1;
    }
    if (argc == 2 && strcmp(argv[1], "--login") == 0) {
        puts("Planux desktop account: planux");
        if (authenticate_console() < 0) {
            fprintf(stderr, "Planux: desktop login failed\n");
            return 1;
        }
    } else if (argc != 1) {
        return 1;
    }
    if (initgroups("planux", gid) < 0 || setresgid(gid, gid, gid) < 0 ||
        setresuid(uid, uid, uid) < 0) {
        perror("Planux: drop desktop privileges");
        return 1;
    }
    if (chdir("/home/planux") < 0 || setenv("HOME", "/home/planux", 1) < 0 ||
        setenv("USER", "planux", 1) < 0 || setenv("LOGNAME", "planux", 1) < 0) {
        perror("Planux: set desktop environment");
        return 1;
    }
    execl("/usr/bin/dbus-run-session", "dbus-run-session", "--",
          "/usr/bin/sway", "--config", "/etc/planux-sway.conf", (char *)NULL);
    perror("Planux: start Sway");
    return 1;
}
