#ifndef PLANUX_DESKTOP_ACCOUNT_H
#define PLANUX_DESKTOP_ACCOUNT_H

#include <grp.h>
#include <pwd.h>
#include <string.h>
#include <sys/stat.h>

/* Buildroot assigns the IDs. Only the login name changes at first boot.
 * Resolve the owner of the fixed home in /home, never a name from the UI. */
static inline const struct passwd *desktop_account(void)
{
    static const char home[] = "/home/planux";
    struct stat info;
    const struct group *group = getgrnam("planux");
    if (!group || !group->gr_gid || lstat(home, &info) || !S_ISDIR(info.st_mode) ||
        !info.st_uid)
        return NULL;
    const gid_t gid = group->gr_gid;
    const struct passwd *user = getpwuid(info.st_uid);
    if (!user || user->pw_gid != gid || strcmp(user->pw_dir, home))
        return NULL;
    return user;
}

#endif
