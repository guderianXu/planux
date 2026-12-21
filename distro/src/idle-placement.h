#ifndef PLANUX_IDLE_PLACEMENT_H
#define PLANUX_IDLE_PLACEMENT_H

#include "power.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Hold proc directory descriptors so a reused TID cannot inherit a restore. */
struct idle_task {
    int dir;
    pid_t tid;
    cpu_set_t previous, applied;
};

struct idle_group {
    struct idle_task tasks[64];
    unsigned count;
    int active;
};

static int idle_cpu_list(const char *s, cpu_set_t *out)
{
    CPU_ZERO(out);
    for (;;) {
        char *end;
        if (*s < '0' || *s > '9') return 0;
        long first = strtol(s, &end, 10), last = first;
        if (*end == '-') {
            s = end + 1;
            if (*s < '0' || *s > '9') return 0;
            last = strtol(s, &end, 10);
        }
        if (last < first || last >= CPU_SETSIZE) return 0;
        for (long i = first; i <= last; ++i) CPU_SET(i, out);
        if (!*end) return 1;
        if (*end != ',') return 0;
        s = end + 1;
    }
}

static int idle_topology(cpu_set_t *efficiency, cpu_set_t *performance)
{
    char list[4096];
    cpu_set_t overlap;
    if (power_read("/sys/bus/event_source/devices/cpu_atom/cpus", list, sizeof(list)) ||
        !idle_cpu_list(list, efficiency) ||
        power_read("/sys/bus/event_source/devices/cpu_core/cpus", list, sizeof(list)) ||
        !idle_cpu_list(list, performance)) return 0;
    CPU_AND(&overlap, efficiency, performance);
    return !CPU_COUNT(&overlap);
}

static void idle_place(struct idle_group *group, pid_t tid, const cpu_set_t *efficiency,
                       const cpu_set_t *performance)
{
    if (group->count == sizeof(group->tasks) / sizeof(group->tasks[0])) return;
    struct idle_task *task = &group->tasks[group->count];
    char path[64];
    snprintf(path, sizeof(path), "/proc/%d", tid);
    int dir = open(path, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dir < 0) return;
    cpu_set_t all;
    CPU_OR(&all, efficiency, performance);
    /* Leave custom affinity, real-time and already restricted tasks alone. */
    if (sched_getscheduler(tid) == SCHED_OTHER &&
        !sched_getaffinity(tid, sizeof(task->previous), &task->previous) &&
        CPU_EQUAL(&task->previous, &all) && !faccessat(dir, "stat", F_OK, 0) &&
        !sched_setaffinity(tid, sizeof(*efficiency), efficiency)) {
        task->tid = tid;
        task->dir = dir;
        task->applied = *efficiency;
        ++group->count;
    } else close(dir);
}

static void idle_restore(struct idle_group *group)
{
    while (group->count) {
        struct idle_task *task = &group->tasks[--group->count];
        cpu_set_t current;
        if (!faccessat(task->dir, "stat", F_OK, 0) &&
            !sched_getaffinity(task->tid, sizeof(current), &current) &&
            CPU_EQUAL(&current, &task->applied) &&
            sched_setaffinity(task->tid, sizeof(task->previous), &task->previous) &&
            errno != ESRCH)
            perror("Planux: restore idle CPU affinity");
        close(task->dir);
    }
    group->active = 0;
}

static void idle_placement(struct idle_group *group, int idle)
{
    if (group->active == !!idle) return;
    if (!idle) { idle_restore(group); return; }
    group->active = 1;
    cpu_set_t efficiency, performance;
    if (!idle_topology(&efficiency, &performance)) return;
    static const char *const executables[] = {
        "/usr/bin/plaos-desktop-compositor", "/usr/bin/plaos-desktop-shell",
        "/usr/libexec/xdg-desktop-portal", "/usr/libexec/xdg-permission-store",
        "/usr/bin/dbus-daemon"
    };
    DIR *proc = opendir("/proc");
    if (!proc) return;
    struct dirent *entry;
    while ((entry = readdir(proc))) {
        pid_t pid = atoi(entry->d_name);
        if (pid <= 1) continue;
        char path[96], exe[256];
        snprintf(path, sizeof(path), "/proc/%d/exe", pid);
        ssize_t n = readlink(path, exe, sizeof(exe) - 1);
        if (n <= 0) continue;
        exe[n] = 0;
        /* An atomic upgrade leaves the previous session running until logout. */
        if (n >= 10 && !strcmp(exe + n - 10, " (deleted)")) exe[n - 10] = 0;
        size_t i = 0;
        while (i < sizeof(executables)/sizeof(executables[0]) && strcmp(exe, executables[i])) ++i;
        if (i == sizeof(executables)/sizeof(executables[0])) continue;
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || st.st_uid || (st.st_mode & 022)) continue;
        idle_place(group, pid, &efficiency, &performance);
        if (i != 0) continue;
        snprintf(path, sizeof(path), "/proc/%d/task", pid);
        DIR *threads = opendir(path);
        if (!threads) continue;
        struct dirent *t;
        while ((t = readdir(threads))) {
            pid_t tid = atoi(t->d_name);
            if (tid <= 1 || tid == pid) continue;
            char name[64];
            snprintf(path, sizeof(path), "/proc/%d/task/%d/comm", pid, tid);
            if (!power_read(path, name, sizeof(name)) && !strcmp(name, "CompositorVulka"))
                idle_place(group, tid, &efficiency, &performance);
        }
        closedir(threads);
    }
    closedir(proc);
}
#endif
