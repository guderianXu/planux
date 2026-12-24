// Run only in the private user, mount and PID namespaces from greeter-account.sh.
#define main broker_main
#include "../greeter-broker.c"
#undef main
#include <assert.h>

int __real_lstat(const char *, struct stat *);
int __wrap_lstat(const char *path, struct stat *info)
{
    // A single-ID namespace cannot chown a directory to the simulated user.
    if (!strcmp(path, "/home/planux")) {
        *info = (struct stat){.st_mode = S_IFDIR, .st_uid = 1234};
        return 0;
    }
    return __real_lstat(path, info);
}

#define TRY(packet, mode) attempt(packet, sizeof(packet) - 1, mode)
int main(void)
{
    if (getpid() != 1 || getuid() != 0 || access("/etc/planux-test-only", F_OK))
        return 1;
    assert(current_mode() == GREETER_SETUP && !strcmp(account, "planux"));
    assert(TRY("demo", GREETER_SETUP) == GREETER_REJECTED);
    assert(TRY("Bad name\0example8", GREETER_SETUP) == GREETER_REJECTED);
    assert(TRY("alice\0example8\0", GREETER_SETUP) == GREETER_REJECTED);
    assert(TRY("alice\0", GREETER_SETUP) == GREETER_REJECTED);
    assert(TRY("root\0example8", GREETER_SETUP) == GREETER_NAME_TAKEN);
    assert(!strcmp(account, "planux"));
    // Interrupted setup after usermod. A new broker must find the same UID.
    assert(choose_name("traveler") == GREETER_ACCEPTED);
    desktop_uid = 0;
    assert(current_mode() == GREETER_SETUP && !strcmp(account, "traveler"));
    assert(TRY("alice\0x", GREETER_SETUP) == GREETER_ACCEPTED);
    assert(current_mode() == GREETER_LOGIN && !strcmp(account, "alice"));
    assert(!enable_lock() && !getpwnam("planux") && !getpwnam("traveler"));
    assert(desktop_account()->pw_uid == 1234);
    const struct group *video = getgrnam("video");
    assert(video && video->gr_mem[0] && !strcmp(video->gr_mem[0], "alice"));
    const struct group *audio = getgrnam("audio");
    assert(audio && audio->gr_mem[0] && !strcmp(audio->gr_mem[0], "alice"));
    assert(TRY("alice\0example8", GREETER_LOGIN) == GREETER_REJECTED);
    assert(TRY("bob\0example8", GREETER_SETUP) == GREETER_REJECTED);
    assert(TRY("x", GREETER_LOGIN) == GREETER_ACCEPTED);
    assert(TRY("incorrect", GREETER_LOGIN) == GREETER_REJECTED);
    return 0;
}
