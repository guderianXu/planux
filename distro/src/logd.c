#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

// Only operate on the fixed names below, in a root-owned directory.
enum { LIMIT = 2 * 1024 * 1024, KEEP = 7, DAY = 86400 };
static const char *base = "planux-system.log";
static int output = -1, dirty;
static time_t last_sync;

static void flush_log(time_t tick)
{
    if (!dirty || output < 0) return;
    last_sync = tick;
    if (fdatasync(output) == 0) dirty = 0;
}

static void close_log(void)
{
    if (output >= 0) {
        flush_log(0);
        close(output);
        output = -1;
    }
}

static void expire(const char *name, time_t now)
{
    char path[64];
    struct stat st;
    for (int i = 0; i <= KEEP; ++i) {
        if (i) snprintf(path, sizeof(path), "%s.%d", name, i);
        else snprintf(path, sizeof(path), "%s", name);
        if (!lstat(path, &st) && S_ISREG(st.st_mode) && now - st.st_mtime >= KEEP * DAY) {
            if (!i && !strcmp(name, base)) close_log();
            unlink(path);
        }
    }
}

static int rotate(void)
{
    close_log();
    char from[64], to[64];
    for (int i = KEEP; i > 0; --i) {
        snprintf(to, sizeof(to), "%s.%d", base, i);
        if (i == 1) snprintf(from, sizeof(from), "%s", base);
        else snprintf(from, sizeof(from), "%s.%d", base, i - 1);
        if (rename(from, to) && errno != ENOENT) return -1;
    }
    return 0;
}

static int retain_tail(off_t size)
{
    // Replace the old append-only log only after the tail is safely written.
    char tmp[64];
    snprintf(tmp, sizeof(tmp), ".%s-migration", base);
    char buf[16384];
    unlink(tmp);
    int fd = open(tmp, O_CREAT | O_EXCL | O_APPEND | O_WRONLY | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    for (off_t pos = size - LIMIT; pos < size; pos += sizeof(buf)) {
        if (pread(output, buf, sizeof(buf), pos) != sizeof(buf) ||
            write(fd, buf, sizeof(buf)) != sizeof(buf)) goto fail;
    }
    if (fdatasync(fd) || rename(tmp, base)) goto fail;
    close(output);
    output = fd;
    return 0;
fail:
    close(fd);
    unlink(tmp);
    return -1;
}

static int open_log(void)
{
    if (output >= 0) return 0;
    output = open(base, O_CREAT | O_NOFOLLOW | O_APPEND | O_RDWR | O_CLOEXEC | O_NONBLOCK, 0600);
    if (output < 0) return -1;
    struct stat st;
    if (fstat(output, &st) || !S_ISREG(st.st_mode) || st.st_nlink != 1 ||
        st.st_uid != geteuid() || fchmod(output, 0600)) {
        close_log();
        return -1;
    }
    if (st.st_size > LIMIT && retain_tail(st.st_size)) {
        close_log();
        return -1;
    }
    return 0;
}

static void append(const char *data, size_t size)
{
    struct stat st;
    if (size > LIMIT || open_log() || fstat(output, &st)) return;
    if (!st.st_nlink) {
        close_log();
        if (open_log() || fstat(output, &st)) return;
    }
    if (st.st_size && (st.st_size + (off_t)size > LIMIT || st.st_mtime / DAY != time(NULL) / DAY)) {
        if (rotate() || open_log()) return;
    }
    while (size) {
        ssize_t n = write(output, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { close_log(); return; }
        dirty = 1;
        data += n;
        size -= n;
    }
}

static void event(const char *text)
{
    time_t now = time(NULL);
    char stamp[32], line[8192];
    strftime(stamp, sizeof(stamp), "%FT%TZ", gmtime(&now));
    snprintf(line, sizeof(line), "%s %.8100s\n", stamp, text);
    append(line, strlen(line));
}

static void sample(void)
{
    unsigned long available = 0, swap = 0;
    char line[512], cpu[192] = "?", load[96] = "?";
    FILE *fp = fopen("/proc/meminfo", "r");
    if (fp) {
        while (fgets(line, sizeof(line), fp)) {
            if (sscanf(line, "MemAvailable: %lu", &available) == 1) continue;
            if (sscanf(line, "SwapFree: %lu", &swap) == 1) break;
        }
        fclose(fp);
    }
    fp = fopen("/proc/loadavg", "r");
    if (fp) {
        if (fgets(load, sizeof(load), fp)) load[strcspn(load, "\n")] = 0;
        fclose(fp);
    }
    unsigned blocked = 0;
    fp = fopen("/proc/stat", "r");
    if (fp) {
        if (fgets(cpu, sizeof(cpu), fp)) cpu[strcspn(cpu, "\n")] = 0;
        while (fgets(line, sizeof(line), fp))
            if (sscanf(line, "procs_blocked %u", &blocked) == 1) break;
        fclose(fp);
    }
    struct timespec up;
    clock_gettime(CLOCK_BOOTTIME, &up);
    snprintf(line, sizeof(line), "sample up=%lld available_kB=%lu swap_free_kB=%lu load=%s blocked=%u %s",
             (long long)up.tv_sec, available, swap, load, blocked, cpu);
    event(line);
}

static void kernel_record(char *record, time_t tick)
{
    static time_t window;
    static unsigned count, dropped;
    char *msg = strchr(record, ';');
    if (!msg) return;
    *msg++ = 0;
    msg[strcspn(msg, "\n")] = 0; // omit device dictionary
    int priority = atoi(record) & 7;
    if (strcasestr(msg, "command line") || strcasestr(msg, "cmdline=")) return;
    if (priority > 5 && !strstr(msg, "planux-init:") && !strstr(msg, "PM:") &&
        !strstr(msg, "EXT4-fs") && !strstr(msg, "NVRM") && !strstr(msg, "oom-kill")) return;
    if (tick - window >= 10) {
        if (dropped) {
            char summary[96];
            snprintf(summary, sizeof(summary), "kernel rate limited: %u dropped", dropped);
            event(summary);
        }
        window = tick;
        count = dropped = 0;
    }
    if (count >= (priority <= 3 ? 220u : 200u)) { ++dropped; return; }
    ++count;
    char line[8192];
    snprintf(line, sizeof(line), "kernel %.96s %.8000s", record, msg);
    event(line);
    if (priority <= 3 && tick != last_sync) flush_log(tick);
}

static void boot(void)
{
    char id[48] = "unknown", line[256];
    FILE *fp = fopen("/proc/sys/kernel/random/boot_id", "r");
    if (fp) {
        if (fgets(id, sizeof(id), fp)) id[strcspn(id, "\n")] = 0;
        fclose(fp);
    }
    struct utsname name;
    snprintf(line, sizeof(line), "logger-start boot=%s kernel=%s", id,
             uname(&name) ? "unknown" : name.release);
    event(line);
}

static int collect(int rdp)
{
    if (rdp) base = "planux-rdp.log";
    else {
        expire(base, time(NULL));
        if (open_log()) perror("planux-logd: open");
    }
    struct pollfd input = { .fd = rdp ? STDIN_FILENO : -1, .events = POLLIN };
    time_t next_sample = 0, next_clean = 0, retry = 0;
    if (!rdp) boot();
    for (;;) {
        struct timespec ts;
        clock_gettime(CLOCK_BOOTTIME, &ts);
        time_t tick = ts.tv_sec;
        if (!rdp && tick >= next_clean) {
            expire(base, time(NULL));
            expire("planux-rdp.log", time(NULL));
            next_clean = tick + 3600;
        }
        if (!rdp && tick >= next_sample) {
            sample();
            next_sample = tick + 30;
        }
        if (tick - last_sync >= 5) flush_log(tick);
        if (input.fd < 0 && tick >= retry) {
            input.fd = open("/dev/kmsg", O_RDONLY | O_NONBLOCK | O_CLOEXEC);
            if (input.fd < 0) event("kernel log unavailable");
            retry = tick + 60;
        }
        if (poll(&input, 1, dirty ? 1000 : 5000) <= 0) continue;
        char buf[16384];
        ssize_t n = read(input.fd, buf, sizeof(buf) - 1);
        if (n > 0) {
            buf[n] = 0;
            if (rdp) append(buf, n);
            else kernel_record(buf, tick);
        } else if (n < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        else if (rdp) break;
        else if (n < 0 && errno == EPIPE) event("kernel ring overrun");
        else {
            close(input.fd);
            input.fd = -1;
            retry = tick + 60;
            event("kernel log disconnected");
        }
    }
    close_log();
    return 0;
}

int main(int argc, char **argv)
{
    int rdp = argc == 2 && !strcmp(argv[1], "--rdp");
    if (!rdp && argc != 1) return 2;
    umask(077);
    if (chdir("/var/log")) { perror("planux-logd: /var/log"); return 1; }
    return collect(rdp);
}
