// Two snapshots only. No sampler daemon or periodic timer during idle.
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "power.h"
#include <errno.h>
#include <glob.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/utsname.h>
#include <time.h>
#include <unistd.h>

#ifndef BENCH_ROOT
#define BENCH_ROOT ""
#endif

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))
static const char *const compositors[] = {"sway", "weston", "macos-desktop-compositor"};

struct process {
    int pid;
    unsigned long long start, ticks;
    long pss;
};

struct sample {
    unsigned long long busy, total, switches;
    double time, boot_time;
    long memory, energy;
    char battery[256], renderer[64], wm_renderer[64];
    const char *compositor, *supply;
    struct process shell, wm;
};

static long read_kib(const char *path, const char *key)
{
    FILE *fp = fopen(path, "r");
    if (!fp) return -1;
    char line[512];
    long amount = -1;
    while (fgets(line, sizeof(line), fp)) {
        if (!strncmp(line, key, strlen(key)) &&
            sscanf(line + strlen(key), "%ld", &amount) == 1) break;
    }
    fclose(fp);
    return amount;
}

static void process_sample(struct process *p, int pid)
{
    // Never combine different sessions or subtract CPU time across a restart.
    if (p->pid) { p->pid = -1; return; }
    p->pid = -1;
    char path[PATH_MAX], line[4096];
    snprintf(path, sizeof(path), BENCH_ROOT "/proc/%d/stat", pid);
    if (power_read(path, line, sizeof(line))) return;
    // comm (field 2) can contain both spaces and closing parentheses.
    char *end = strrchr(line, ')');
    if (!end) return;
    char *save = NULL;
    char *token = strtok_r(end + 1, " ", &save);
    for (int field = 3; field <= 22; ++field) {
        if (!token) return;
        if (field == 14 || field == 15 || field == 22) {
            char *tail;
            unsigned long long value = strtoull(token, &tail, 10);
            if (*tail) return;
            if (field == 22) p->start = value;
            else p->ticks += value;
        }
        token = strtok_r(NULL, " ", &save);
    }
    snprintf(path, sizeof(path), BENCH_ROOT "/proc/%d/smaps_rollup", pid);
    p->pss = read_kib(path, "Pss:");
    p->pid = pid;
}

static void desktop(struct sample *s)
{
    glob_t files = {0};
    s->compositor = "none";
    strcpy(s->renderer, "unknown");
    strcpy(s->wm_renderer, "unknown");
    // Both Plaos executable names truncate to the same Linux comm.
    glob(BENCH_ROOT "/proc/[0-9]*/exe", GLOB_NOSORT, NULL, &files);
    for (size_t i = 0; i < files.gl_pathc; ++i) {
        char exe[PATH_MAX];
        const char *path = files.gl_pathv[i];
        ssize_t n = readlink(path, exe, sizeof(exe) - 1);
        if (n <= 0) continue;
        exe[n] = 0;
        const char *base = strrchr(exe, '/');
        if (!base) continue;
        ++base;
        int pid = atoi(path + strlen(BENCH_ROOT "/proc/"));
        if (!strcmp(base, "macos-desktop-shell")) process_sample(&s->shell, pid);
        for (size_t k = 0; k < COUNT(compositors); ++k) {
            if (strcmp(base, compositors[k])) continue;
            process_sample(&s->wm, pid);
            s->compositor = s->wm.pid > 0 ? compositors[k] : "unknown";
        }
    }
    globfree(&files);
    if (s->shell.pid <= 0) return;
    char status[512];
    if (power_read(BENCH_ROOT "/run/planux-session/renderer.status", status, sizeof(status)) &&
        power_read(BENCH_ROOT "/run/planux-preview/renderer.status", status, sizeof(status))) return;
    for (char *line = strtok(status, "\n"); line; line = strtok(NULL, "\n")) {
        if (!strncmp(line, "shell=", 6) && line[6] && strlen(line + 6) < sizeof(s->renderer))
            strcpy(s->renderer, line + 6);
        if (!strncmp(line, "compositor=", 11) && line[11] && strlen(line + 11) < sizeof(s->wm_renderer))
            strcpy(s->wm_renderer, line + 11);
    }
}

static void battery(struct sample *s)
{
    s->energy = -1;
    s->supply = "unknown";
    glob_t files = {0};
    glob(BENCH_ROOT "/sys/class/power_supply/*/type", GLOB_NOSORT, NULL, &files);
    for (size_t i = 0; i < files.gl_pathc; ++i) {
        char path[PATH_MAX], value[64];
        const char *type = files.gl_pathv[i];
        if (power_read(type, value, sizeof(value)) || strcmp(value, "Battery")) continue;
        size_t prefix = strlen(type) - 4;
        if (prefix >= sizeof(s->battery)) continue;
        memcpy(path, type, prefix);
        strcpy(path + prefix, "scope");
        if (!power_read(path, value, sizeof(value)) && !strcmp(value, "Device")) continue;
        strcpy(path + prefix, "present");
        if (!power_read(path, value, sizeof(value)) && !strcmp(value, "0")) continue;
        if (s->battery[0]) {
            s->supply = "multiple";
            s->energy = -1;
            break;
        }
        memcpy(s->battery, type, prefix);
        snprintf(path, sizeof(path), "%sstatus", s->battery);
        if (power_read(path, value, sizeof(value))) continue;
        if (strcmp(value, "Discharging")) {
            if (!strcmp(value, "Charging")) s->supply = "charging";
            if (!strcmp(value, "Full")) s->supply = "full";
            continue;
        }
        s->supply = "discharging";
        snprintf(path, sizeof(path), "%senergy_now", s->battery);
        if (power_read(path, value, sizeof(value))) continue;
        char *end;
        errno = 0;
        long energy = strtol(value, &end, 10);
        if (!errno && *value && !*end && energy >= 0) s->energy = energy;
    }
    globfree(&files);
}

static int snapshot(struct sample *s)
{
    desktop(s);
    battery(s);
    s->memory = read_kib(BENCH_ROOT "/proc/meminfo", "MemAvailable:");
    FILE *fp = fopen(BENCH_ROOT "/proc/stat", "r");
    if (!fp) return -1;
    char line[1024];
    unsigned long long user, nice, system, idle, wait, irq, soft, steal;
    int ok = fgets(line, sizeof(line), fp) &&
        sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
               &user, &nice, &system, &idle, &wait, &irq, &soft, &steal) == 8;
    if (ok) {
        // guest and guest_nice are already included in user and nice.
        s->busy = user + nice + system + irq + soft + steal;
        s->total = s->busy + idle + wait;
        while (fgets(line, sizeof(line), fp))
            if (sscanf(line, "ctxt %llu", &s->switches) == 1) break;
    }
    fclose(fp);
    struct timespec now;
    if (!ok || clock_gettime(CLOCK_MONOTONIC, &now)) return -1;
    s->time = now.tv_sec + now.tv_nsec / 1e9;
    if (clock_gettime(CLOCK_BOOTTIME, &now)) return -1;
    s->boot_time = now.tv_sec + now.tv_nsec / 1e9;
    return 0;
}

static const char *const metrics[] = {
    "system_cpu_pct", "context_switches_per_s", "mem_available_mib",
    "shell_cpu_pct", "shell_pss_mib", "shell_pss_delta_mib",
    "compositor_cpu_pct", "compositor_pss_mib", "compositor_pss_delta_mib",
    "battery_w"
};

static void process_metrics(const struct process *a, const struct process *b,
                            double elapsed, double *out)
{
    if (a->pid <= 0 || a->pid != b->pid || a->start != b->start || b->ticks < a->ticks) return;
    long hz = sysconf(_SC_CLK_TCK);
    if (hz > 0) out[0] = 100.0 * (b->ticks - a->ticks) / (hz * elapsed);
    if (b->pss >= 0) out[1] = b->pss / 1024.0;
    if (a->pss >= 0 && b->pss >= 0) out[2] = (b->pss - a->pss) / 1024.0;
}

static int report(const struct sample *a, const struct sample *b, long seconds)
{
    double elapsed = b->time - a->time;
    // Suspend invalidates an idle power sample even when CPU counters survive.
    if (fabs(b->boot_time - a->boot_time - elapsed) > 0.1 ||
        strcmp(a->compositor, b->compositor) || strcmp(a->renderer, b->renderer) ||
        strcmp(a->wm_renderer, b->wm_renderer) || strcmp(a->supply, b->supply)) return -1;
    if (elapsed <= 0 || b->total <= a->total || b->busy < a->busy ||
        b->busy - a->busy > b->total - a->total) return -1;
    double values[COUNT(metrics)];
    for (size_t i = 0; i < COUNT(values); ++i) values[i] = NAN;
    values[0] = 100.0 * (b->busy - a->busy) / (b->total - a->total);
    if (a->switches && b->switches >= a->switches)
        values[1] = (b->switches - a->switches) / elapsed;
    if (b->memory >= 0) values[2] = b->memory / 1024.0;
    process_metrics(&a->shell, &b->shell, elapsed, values + 3);
    process_metrics(&a->wm, &b->wm, elapsed, values + 6);
    // energy_now is in micro-watt-hours. An unchanged gauge is inconclusive.
    if (a->energy > b->energy && b->energy >= 0 && !strcmp(a->battery, b->battery))
        values[9] = (a->energy - b->energy) * 0.0036 / elapsed;
    struct utsname host;
    if (uname(&host)) return -1;
    printf("planux-bench-v1 seconds=%ld cpus=%ld kernel=%s compositor=%s backend=%s renderer=%s battery=%s\n",
           seconds, sysconf(_SC_NPROCESSORS_ONLN), host.release, b->compositor,
           b->wm_renderer, b->renderer, b->supply);
    for (size_t i = 0; i < COUNT(values); ++i) {
        printf("%s=", metrics[i]);
        if (isfinite(values[i])) printf("%.4f\n", values[i]);
        else puts("NA");
    }
    return fflush(stdout);
}

struct baseline {
    char header[512];
    double values[COUNT(metrics)];
};

static int load_report(const char *path, struct baseline *out)
{
    FILE *fp = fopen(path, "r");
    if (!fp) { perror(path); return -1; }
    char line[256];
    int ok = fgets(out->header, sizeof(out->header), fp) &&
             !strncmp(out->header, "planux-bench-v1 ", 16) && strchr(out->header, '\n');
    for (size_t i = 0; ok && i < COUNT(metrics); ++i) {
        size_t len = strlen(metrics[i]);
        if (!fgets(line, sizeof(line), fp) || strncmp(line, metrics[i], len) || line[len] != '=') {
            ok = 0;
            break;
        }
        char *value = line + len + 1, *end;
        if (!strcmp(value, "NA\n")) out->values[i] = NAN;
        else {
            out->values[i] = strtod(value, &end);
            ok = end != value && !strcmp(end, "\n") && isfinite(out->values[i]);
        }
    }
    ok = ok && fgetc(fp) == EOF && !ferror(fp);
    fclose(fp);
    if (!ok) fprintf(stderr, "%s: invalid or incomplete planux-bench report\n", path);
    return ok ? 0 : -1;
}

static int compare(const char *before, const char *after)
{
    struct baseline a, b;
    if (load_report(before, &a) || load_report(after, &b)) return 1;
    if (strcmp(a.header, b.header)) {
        fprintf(stderr, "Different measurement conditions:\n%s%s", a.header, b.header);
        return 1;
    }
    printf("%s%-28s %12s %12s %12s\n", a.header, "metric", "before", "after", "delta");
    for (size_t i = 0; i < COUNT(metrics); ++i) {
        printf("%-28s", metrics[i]);
        double row[] = {a.values[i], b.values[i], b.values[i] - a.values[i]};
        for (size_t j = 0; j < COUNT(row); ++j) {
            if (isfinite(row[j])) printf(" %12.4f", row[j]);
            else printf(" %12s", "NA");
        }
        putchar('\n');
    }
    return fflush(stdout) != 0;
}

int main(int argc, char **argv)
{
    if (argc == 4 && !strcmp(argv[1], "compare")) return compare(argv[2], argv[3]);
    if ((argc == 2 || argc == 3) && !strcmp(argv[1], "idle")) {
        char *end;
        long seconds = strtol(argc == 3 ? argv[2] : "60", &end, 10);
        if (!*end && seconds >= 1 && seconds <= 86400) {
            struct sample a = {0}, b = {0};
            if (!snapshot(&a)) {
                struct timespec delay = {.tv_sec = seconds};
                while (nanosleep(&delay, &delay)) {
                    if (errno != EINTR) { perror("nanosleep"); return 1; }
                }
                if (!snapshot(&b) && !report(&a, &b, seconds)) return 0;
            }
            fputs("planux-bench: cannot collect a consistent sample\n", stderr);
            return 1;
        }
    }
    fputs("Usage: planux-bench idle [SECONDS (1..86400, default 60)]\n"
          "       planux-bench compare BEFORE AFTER\n", stderr);
    return 2;
}
