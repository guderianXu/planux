// Password management only. Runs after pam_unix commits the new password.
// Enrollment, login and authorization remain the broker's responsibility.
#define _GNU_SOURCE
#include <security/pam_modules.h>
#include <security/pam_ext.h>
#include <fcntl.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <syslog.h>
#include <unistd.h>
#include "system-record.h"

#define CONF "/etc/planux-rdp/"
#define SAM CONF "system-accounts"

static int protected_file(int fd, struct stat *st)
{
    return fd >= 0 && !fstat(fd, st) && S_ISREG(st->st_mode) &&
           st->st_uid == 0 && !(st->st_mode & 0022);
}

/* Match broker.system_profile, including rejection of duplicate profiles. */
static int eligible(const char *name, uid_t uid)
{
    struct stat st;
    int fd = open(CONF "profiles", O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    FILE *fp = protected_file(fd, &st) ? fdopen(fd, "r") : NULL;
    if (!fp) {
        if (fd >= 0) close(fd);
        return -1;
    }
    char id[32], *line = NULL;
    snprintf(id, sizeof(id), "%lu", (unsigned long)uid);
    size_t size = 0;
    int matched = 0;
    const char *ws = " \t\r\n";
    ssize_t n;
    while ((n = getline(&line, &size, fp)) >= 0) {
        char *save;
        if (memchr(line, 0, n)) { matched = -1; break; }
        char *login = strtok_r(line, ws, &save);
        if (!login || strcmp(login, name)) continue;
        char *account = strtok_r(NULL, ws, &save);
        char *number = strtok_r(NULL, ws, &save);
        char *mode = strtok_r(NULL, ws, &save);
        if (matched || !mode || strcmp(account, name) || strcmp(number, id) ||
            strcmp(mode, "independent") || strtok_r(NULL, ws, &save)) {
            matched = 0;
            break;
        }
        matched = 1;
    }
    if (n < 0 && !feof(fp)) matched = -1;
    free(line);
    fclose(fp);
    return matched;
}

static int replace_records(const char *data, size_t size, gid_t group)
{
    char tmp[] = CONF ".rotate-XXXXXX";
    int fd = mkostemp(tmp, O_CLOEXEC);
    if (fd < 0) return -1;
    int ok = write(fd, data, size) == (ssize_t)size && !fchown(fd, 0, group) &&
             !fchmod(fd, 0640) && !fsync(fd);
    if (close(fd) || !ok || rename(tmp, SAM)) {
        unlink(tmp);
        return -1;
    }
    fd = open(CONF, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int result = fsync(fd);
    close(fd);
    return result;
}

/* Called with the same exclusive lock as manual enrollment. Never append. */
static int rotate(pam_handle_t *pamh, const char *name, gid_t group)
{
    struct stat st;
    int fd = open(SAM, O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    int result = -1;
    char *data = NULL;
    if (!protected_file(fd, &st) || st.st_gid != group || (st.st_mode & 0007) ||
        st.st_size > 1024 * 1024) goto done;
    size_t size = st.st_size, len = strlen(name);
    data = malloc(size + 1);
    if (!data || read(fd, data, size) != (ssize_t)size || memchr(data, 0, size)) goto done;
    data[size] = 0;
    char *field = NULL;
    for (char *row = data, *end; *row; row = end + 1) {
        end = strchr(row, '\n');
        if (!end) goto done;
        if (strncmp(row, name, len) || row[len] != ':') continue;
        if (field || (size_t)(end - row) != len + 38 || memcmp(row+len, ":::", 3) ||
            memcmp(end-3, ":::", 3) || strspn(row+len+3, "0123456789abcdef") != 32)
            goto done;
        field = row + len + 3;
    }
    if (!field) { result = 0; goto done; }
    const void *token = NULL;
    if (pam_get_item(pamh, PAM_AUTHTOK, &token) != PAM_SUCCESS || !token ||
        !system_record_field(token, field)) goto done;
    result = replace_records(data, size, group);
done:
    if (data) {
        explicit_bzero(data, size);
        free(data);
    }
    if (fd >= 0) close(fd);
    return result;
}

PAM_EXTERN int pam_sm_chauthtok(pam_handle_t *pamh, int flags, int argc, const char **argv)
{
    (void)argc;
    (void)argv;
    const void *service = NULL, *user = NULL;
    struct stat st;
    if (!(flags & PAM_UPDATE_AUTHTOK) || (flags & PAM_PRELIM_CHECK) || geteuid() ||
        pam_get_item(pamh, PAM_SERVICE, &service) != PAM_SUCCESS || !service ||
        (strcmp(service, "passwd") && strcmp(service, "chpasswd")) ||
        pam_get_item(pamh, PAM_USER, &user) != PAM_SUCCESS || !user ||
        lstat(CONF "system-login", &st) || !S_ISREG(st.st_mode)) return PAM_IGNORE;
    const char *name = user;
    if (!*name || strlen(name) > 47 ||
        strspn(name, "abcdefghijklmnopqrstuvwxyz0123456789_-") != strlen(name)) return PAM_IGNORE;
    struct passwd *pw = getpwnam(name);
    if (!pw || !pw->pw_uid) return PAM_IGNORE;
    uid_t uid = pw->pw_uid;
    pw = getpwnam("planuxrdp");
    if (!pw || uid == pw->pw_uid) return PAM_IGNORE;
    gid_t group = pw->pw_gid;
    int lock = open(CONF "enroll.lock", O_CREAT | O_WRONLY | O_CLOEXEC | O_NOFOLLOW, 0600);
    int result = -1;
    if (protected_file(lock, &st) && !flock(lock, LOCK_EX)) {
        result = eligible(name, uid);
        if (result == 1) result = rotate(pamh, name, group);
    }
    if (lock >= 0) close(lock);
    if (result < 0) {
        pam_syslog(pamh, LOG_ERR, "System password changed but RDP sync failed for %s", name);
        if (!(flags & PAM_SILENT))
            pam_error(pamh, "System password changed. RDP sync failed. Ask an administrator to re-enroll RDP.");
    }
    // A failure here cannot undo a successful local password change.
    return PAM_IGNORE;
}
