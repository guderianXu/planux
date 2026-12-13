// Check the power daemon's admission policy with a real socket peer and
// synthetic installation metadata, without suspending the host.
#define _GNU_SOURCE
#define main powerd_main
#include "../src/powerd.c"
#undef main
#include <assert.h>

static struct passwd account = {.pw_name = "alice", .pw_gid = 123, .pw_dir = "/home/planux"};
static struct group desktop_group = {.gr_gid = 123};
static struct stat native, sway;
static char process[64];

struct group *__wrap_getgrnam(const char *name)
{
    assert(!strcmp(name, "planux"));
    return &desktop_group;
}

int __wrap_lstat(const char *path, struct stat *info)
{
    assert(!strcmp(path, "/home/planux"));
    *info = (struct stat){.st_mode = S_IFDIR, .st_uid = account.pw_uid};
    return 0;
}

struct passwd *__wrap_getpwuid(uid_t uid)
{
    assert(uid == account.pw_uid);
    return &account;
}

int __wrap_stat(const char *path, struct stat *info)
{
    if (!strcmp(path, process))
        *info = (struct stat){.st_dev = 5, .st_ino = 7};
    else if (!strcmp(path, "/usr/bin/macos-desktop-compositor"))
        *info = native;
    else if (!strcmp(path, "/usr/bin/sway"))
        *info = sway;
    else
        return -1;
    return 0;
}

int main(void)
{
    int pair[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, pair));
    snprintf(process, sizeof(process), "/proc/%ld/exe", (long)getpid());
    account.pw_uid = getuid();
    assert(account.pw_uid);
    native = (struct stat){.st_dev = 5, .st_ino = 7, .st_mode = S_IFREG | 0755};
    assert(trusted_compositor(pair[0]));
    account.pw_gid++;
    assert(!trusted_compositor(pair[0]));
    account.pw_gid--;
    native.st_mode |= 0020;
    assert(!trusted_compositor(pair[0]));
    native.st_mode &= ~0020;
    native.st_uid = getuid();
    assert(!trusted_compositor(pair[0]));
    native.st_uid = 0;
    native.st_dev++;
    assert(!trusted_compositor(pair[0]));
    sway = native;
    sway.st_dev--;
    assert(trusted_compositor(pair[0]));
    account.pw_uid++;
    assert(!trusted_compositor(pair[0]));
    close(pair[0]);
    close(pair[1]);
}
