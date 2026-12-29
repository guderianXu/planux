#ifndef PLANUX_LID_DEVICES_H
#define PLANUX_LID_DEVICES_H

// Optional one-cycle RAM report. No open sysfs handles across suspend. Compare
// only entries present at baseline; a USB port or wakeupN can be reused.
enum { DEVICE_LIMIT = 128, DEVICE_HEADER = 1024 };
struct device_sample {
    ino_t inode;
    char label[48];
    uint64_t events, wakes;
};
struct device_entry {
    char path[96];
    struct device_sample before;
    int source;
};
struct device_log {
    struct device_entry entries[2 * DEVICE_LIMIT];
    unsigned count, skipped;
    size_t used;
    char text[65536];
};

static int device_attr(int dir, const char *name, char *buf, size_t size)
{
    int fd = openat(dir, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n = read(fd, buf, size);
    close(fd);
    if (n <= 0 || (size_t)n >= size) return 0;
    if (buf[n - 1] == '\n') --n;
    buf[n] = 0;
    return n && strspn(buf, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789:_-.") == (size_t)n;
}

static int device_sample(const struct device_entry *entry, struct device_sample *sample)
{
    int dir = open(entry->path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0) return 0;
    struct stat st;
    char value[32];
    int valid = !fstat(dir, &st) && device_attr(dir, entry->source ? "name" : "power/runtime_status",
                                                sample->label, sizeof(sample->label));
    if (valid) sample->inode = st.st_ino;
    if (valid && entry->source)
        valid = device_attr(dir, "event_count", value, sizeof(value)) && power_parse_u64(value, &sample->events) &&
                device_attr(dir, "wakeup_count", value, sizeof(value)) && power_parse_u64(value, &sample->wakes);
    close(dir);
    return valid;
}

static void device_baseline(struct device_log *log, const char *pattern, int source)
{
    glob_t paths = {0};
    if (!glob(pattern, 0, NULL, &paths)) {
        unsigned limit = source ? DEVICE_LIMIT : 2 * DEVICE_LIMIT;
        for (size_t i = 0; i < paths.gl_pathc; ++i) {
            if (log->count >= limit) { log->skipped += paths.gl_pathc - i; break; }
            const char *path = paths.gl_pathv[i];
            struct device_entry *e = &log->entries[log->count];
            if (strstr(path, "/usb/") && strchr(strrchr(path, '/'), ':')) continue; // USB interface
            if (strlen(path) >= sizeof(e->path)) { log->skipped++; continue; }
            strcpy(e->path, path);
            e->source = source;
            if (device_sample(e, &e->before)) log->count++;
            else log->skipped++;
        }
    }
    globfree(&paths);
}

static struct device_log *device_begin(void)
{
    struct device_log *log = calloc(1, sizeof(*log));
    if (log) {
        log->used = DEVICE_HEADER;
        device_baseline(log, "/sys/class/wakeup/wakeup[0-9]*", 1);
        device_baseline(log, "/sys/bus/pci/devices/*:*", 0);
        device_baseline(log, "/sys/bus/usb/devices/[0-9]*-[0-9]*", 0);
    }
    return log;
}

// Both windows start at the same baseline. Events include ordinary activity;
// wakeup_count includes aborted entries and is not a causal attribution.
static void device_delta(struct device_log *log, const char *window)
{
    unsigned invalid = 0, rows = 0;
    for (unsigned i = 0; i < log->count; ++i) {
        const struct device_entry *e = &log->entries[i];
        if (!e->source && !strcmp(window, "early")) continue;
        const struct device_sample *b = &e->before;
        struct device_sample a;
        if (!device_sample(e, &a) || a.inode != b->inode ||
            (e->source && (strcmp(a.label, b->label) || a.events < b->events || a.wakes < b->wakes))) {
            invalid++;
            continue;
        }
        const char *id = strrchr(e->path, '/') + 1;
        char line[224];
        if (e->source) {
            if (a.events == b->events && a.wakes == b->wakes) continue;
            snprintf(line, sizeof(line), "%s %s %s events=+%llu wakeups=+%llu\n", window, id, a.label,
                     (unsigned long long)(a.events - b->events), (unsigned long long)(a.wakes - b->wakes));
        } else {
            snprintf(line, sizeof(line), "%s %s runtime=%s->%s\n", window, id, b->label, a.label);
        }
        if (log->used + strlen(line) + 256 >= sizeof(log->text)) { invalid++; continue; }
        strcpy(log->text + log->used, line);
        log->used += strlen(line);
        rows++;
    }
    log->used += snprintf(log->text + log->used, sizeof(log->text) - log->used,
                          "%s rows=%u unavailable=%u\n", window, rows, invalid);
}
#endif
