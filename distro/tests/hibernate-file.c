// Exercise real FIEMAP on a temporary ext4 file, with no live swap or sysfs.
#include "../src/power.c"
#include <assert.h>

static unsigned activations;
static const char *local(const char *path)
{
    assert(path[0] == '/' && path[1] != '/' && !strstr(path, ".."));
    return path + 1;
}

int __wrap_open(const char *path, int flags, ...)
{
    assert(!(flags & (O_CREAT | O_WRONLY | O_RDWR | O_TRUNC)));
    return openat(AT_FDCWD, local(path), flags);
}

int __wrap_lstat(const char *path, struct stat *st)
{
    return fstatat(AT_FDCWD, local(path), st, AT_SYMLINK_NOFOLLOW);
}

FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *mode)
{
    return __real_fopen(local(path), mode);
}

int __wrap_swapon(const char *path, int flags)
{
    assert(!strcmp(path, RESUME_FILE) && !flags);
    ++activations;
    return 0;
}

static void put(const char *file, const char *value)
{
    FILE *stream = fopen(file, "w");
    assert(stream && fprintf(stream, "%s\n", value) > 0 && !fclose(stream));
}

int main(int argc, char **argv)
{
    assert(argc == 2 && !geteuid());
    assert(!mkdir("proc", 0700) && !mkdir("sys", 0700) && !mkdir("sys/power", 0700));
    struct stat st;
    assert(!lstat(RESUME_FILE, &st));
    char dev[64], boot[256], wrong[32];
    snprintf(dev, sizeof(dev), "%u:%u", major(st.st_dev), minor(st.st_dev));
    snprintf(boot, sizeof(boot), "resume=PARTUUID=local resume_offset=%s resumewait "
             "init=/.planux-updates/0123456789abcdef/boot", argv[1]);
    put("/proc/cmdline", boot);
    put("/sys/power/resume", dev);
    put("/sys/power/resume_offset", argv[1]);
    put(POWER_DISK, "[platform] shutdown suspend");
    put(POWER_STATE, "freeze mem disk");
    put("/proc/swaps", "");
    assert(!power_can_hibernate());
    power_enable_swap();
    assert(activations == 1);
    put("/proc/swaps", RESUME_FILE " file 16380 0 -2");
    assert(power_can_hibernate());
    put("/proc/cmdline", "noresume");
    power_enable_swap();
    assert(activations == 1 && !power_can_hibernate());
    snprintf(wrong, sizeof(wrong), "%llu", strtoull(argv[1], NULL, 10) + 1);
    put("/sys/power/resume_offset", wrong);
    put("/proc/cmdline", boot);
    assert(!power_can_hibernate());
    snprintf(boot, sizeof(boot), "resume=PARTUUID=local resume_offset=%s resumewait "
             "init=/.planux-updates/0123456789abcdef/boot", wrong);
    put("/proc/cmdline", boot);
    power_enable_swap();
    assert(activations == 1 && !power_can_hibernate());
    put("/sys/power/resume_offset", argv[1]);
    snprintf(boot, sizeof(boot), "resume=PARTUUID=local resume_offset=%s resumewait "
             "init=/.planux-updates/ffffffffffffffff/boot", argv[1]);
    put("/proc/cmdline", boot);
    assert(!power_can_hibernate());
    puts("ext4 file, kernel page offset, simulated swapon and confirmed-slot gate passed");
}
