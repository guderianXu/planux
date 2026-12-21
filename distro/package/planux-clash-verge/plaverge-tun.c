/* Called by the login supervisor before dropping privileges. This program
 * is never setuid. Only the two packaged cores need to configure routes. */
#define _GNU_SOURCE
#include <fcntl.h>
#include <grp.h>
#include <stdbool.h>
#include <string.h>
#include <sys/capability.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/sysmacros.h>
#include <unistd.h>

static bool core_ready(const char *path, gid_t group, bool prepare, cap_t wanted)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    if (fd < 0) return false;
    struct stat st;
    bool ok = !fstat(fd, &st) && S_ISREG(st.st_mode) && st.st_uid == 0 &&
              st.st_gid == group && (st.st_mode & 07777) == 0750;
    if (ok) {
        cap_t actual = cap_get_fd(fd);
        ok = actual && cap_compare(actual, wanted) == 0;
        if (actual) cap_free(actual);
        if (!ok && prepare) ok = cap_set_fd(fd, wanted) == 0;
    }
    close(fd);
    return ok;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    bool prepare = !strcmp(argv[1], "--prepare");
    if (prepare ? geteuid() != 0 : strcmp(argv[1], "--check") != 0) return 2;
    if (prctl(PR_GET_NO_NEW_PRIVS, 0, 0, 0, 0) != 0 ||
        prctl(PR_CAPBSET_READ, CAP_NET_ADMIN, 0, 0, 0) != 1) return 1;
    const struct group *group = getgrnam("planux");
    if (!group || !group->gr_gid) return 1;
    int tun = open("/dev/net/tun", O_RDWR | O_CLOEXEC | O_NOFOLLOW);
    if (tun < 0) return 1;
    struct stat st;
    bool device = !fstat(tun, &st) && S_ISCHR(st.st_mode) && st.st_rdev == makedev(10, 200);
    if (device && prepare)
        device = fchown(tun, 0, group->gr_gid) == 0 && fchmod(tun, 0660) == 0;
    close(tun);
    if (!device) return 1;
    cap_t wanted = cap_from_text("cap_net_admin=ep");
    if (!wanted) return 1;
    bool ok = core_ready("/usr/bin/verge-mihomo", group->gr_gid, prepare, wanted)
           && core_ready("/usr/bin/verge-mihomo-alpha", group->gr_gid, prepare, wanted);
    cap_free(wanted);
    return ok ? 0 : 1;
}
