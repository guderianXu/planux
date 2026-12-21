#ifndef PLANUX_IDLE_EPP_H
#define PLANUX_IDLE_EPP_H

#include "power.h"
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* Track just the policies we changed. Never overwrite a user's custom EPP. */
struct idle_epp {
    glob_t paths;
    int active;
};

static int idle_matches(const char *path, const char *expected)
{
    char value[64];
    return power_read(path, value, sizeof(value)) == 0 && !strcmp(value, expected);
}

static int idle_write(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC | O_TRUNC);
    if (fd < 0) return 0;
    ssize_t n = write(fd, value, strlen(value));
    close(fd);
    return n == (ssize_t)strlen(value);
}

static void idle_update(struct idle_epp *state, int idle, const char *pattern)
{
    if (!!idle == state->active) return;
    if (idle && glob(pattern, 0, NULL, &state->paths) != 0) {
        globfree(&state->paths);
        state->paths = (glob_t){0};
        return;
    }
    for (size_t i = 0; i < state->paths.gl_pathc; ++i) {
        char *path = state->paths.gl_pathv[i];
        if (idle) {
            if (!idle_matches(path, "balance_performance") || !idle_write(path, "balance_power"))
                path[0] = '\0';
        } else if (*path && idle_matches(path, "balance_power")) {
            if (!idle_write(path, "balance_performance"))
                fprintf(stderr, "Planux: could not restore %s\n", path);
        }
    }
    if (!idle) {
        globfree(&state->paths);
        state->paths = (glob_t){0};
    }
    state->active = !!idle;
}

/* Use CPU time, not loadavg (which also counts blocked I/O). */
static int idle_load_low(void)
{
    static unsigned long long previous, previous_busy;
    char line[512];
    unsigned long long user, nice, system, idle, io, irq, soft, steal;
    if (power_read("/proc/stat", line, sizeof(line)) ||
        sscanf(line, "cpu %llu %llu %llu %llu %llu %llu %llu %llu",
               &user, &nice, &system, &idle, &io, &irq, &soft, &steal) != 8) return 0;
    unsigned long long busy = user + nice + system + irq + soft + steal;
    unsigned long long total = busy + idle + io;
    long cpus = sysconf(_SC_NPROCESSORS_ONLN);
    int low = previous && cpus > 0 && total > previous && busy >= previous_busy &&
              (busy - previous_busy) * cpus < total - previous;
    previous = total;
    previous_busy = busy;
    return low;
}

#define IDLE_POLICIES "/sys/devices/system/cpu/cpufreq/policy*/energy_performance_preference"
#endif
