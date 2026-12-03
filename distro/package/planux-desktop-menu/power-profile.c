#include "power-profile.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define POLICY_VALUE 64

struct knob {
    const char *path;
    char before[POLICY_VALUE];
    const char *target[3];
};

static const char *const names[] = {"power-saver", "balanced", "performance"};
static const char *const platform_targets[] = {"low-power", "balanced", "performance"};
static const char *const governor_targets[] = {"powersave", "schedutil", "performance"};

static int read_value(const char *path, char *buffer, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t count = read(fd, buffer, size - 1);
    close(fd);
    if (count <= 0 || (size_t)count == size - 1) return -1;
    buffer[count] = '\0';
    buffer[strcspn(buffer, "\r\n")] = '\0';
    return 0;
}

static int set_value(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    char line[POLICY_VALUE + 1];
    int count = snprintf(line, sizeof(line), "%s\n", value);
    ssize_t result = write(fd, line, (size_t)count);
    close(fd);
    return result == count ? 0 : -1;
}

static int contains_word(const char *text, const char *value)
{
    const size_t length = strlen(value);
    if (length == 0) return 0;
    for (const char *it = text; (it = strstr(it, value)); it += length) {
        if ((it == text || it[-1] == ' ' || it[-1] == '\t') &&
            (it[length] == '\0' || it[length] == ' ' || it[length] == '\t'))
            return 1;
    }
    return 0;
}

static int load_knob(struct knob *knob, const char *path, const char *choices_path,
                     const char *const targets[3])
{
    char choices[256];
    if (read_value(path, knob->before, sizeof(knob->before)) < 0 ||
        read_value(choices_path, choices, sizeof(choices)) < 0 ||
        !contains_word(choices, knob->before))
        return -1;
    knob->path = path;
    for (size_t i = 0; i < 3; ++i)
        knob->target[i] = contains_word(choices, targets[i]) ? targets[i] : NULL;
    return 0;
}

static int apply_profile(struct knob *knobs, size_t count, int mode)
{
    size_t attempted = 0;
    while (attempted < count) {
        const struct knob *knob = &knobs[attempted++];
        char current[POLICY_VALUE];
        if (set_value(knob->path, knob->target[mode]) == 0 &&
            read_value(knob->path, current, sizeof(current)) == 0 &&
            strcmp(current, knob->target[mode]) == 0)
            continue;

        // Include the failed write because its actual effect may be unknown.
        while (attempted > 0) {
            const struct knob *restore = &knobs[--attempted];
            if (set_value(restore->path, restore->before) < 0)
                fprintf(stderr, "desktop profile: could not restore %s\n", restore->path);
        }
        return -1;
    }
    return 0;
}

int desktop_power_profile(const char *operation, const char *profile, char *output, size_t size)
{
    struct knob platform = {0};
    struct knob *knobs = &platform;
    glob_t policies = {0};
    size_t count = 1;
    int result = -1;
    if (load_knob(&platform, "/sys/firmware/acpi/platform_profile",
                  "/sys/firmware/acpi/platform_profile_choices", platform_targets) < 0 ||
        !platform.target[0] || !platform.target[2]) {
        if (glob("/sys/devices/system/cpu/cpufreq/policy*/scaling_governor", 0, NULL, &policies) != 0)
            goto out;
        count = policies.gl_pathc;
        knobs = calloc(count, sizeof(*knobs));
        if (!knobs) goto out;
        for (size_t n = 0; n < count; ++n) {
            const char *path = policies.gl_pathv[n];
            const char *leaf = strrchr(path, '/');
            char choices[256];
            if (!leaf || snprintf(choices, sizeof(choices), "%.*s/scaling_available_governors",
                                  (int)(leaf - path), path) >= (int)sizeof(choices) ||
                load_knob(&knobs[n], path, choices, governor_targets) < 0)
                goto out;
        }
    }

    int current = -1, requested = -1, available = 0;
    size_t used = 0;
    for (int i = 0; i < 3; ++i) {
        int supported = 1, selected = 1;
        for (size_t n = 0; n < count; ++n) {
            if (!knobs[n].target[i]) { supported = 0; break; }
            if (strcmp(knobs[n].before, knobs[n].target[i]) != 0) selected = 0;
        }
        if (!supported) continue;
        available++;
        if (selected) current = i;
        if (strcmp(names[i], profile) == 0) requested = i;
        if (strcmp(operation, "list") == 0) {
            int written = snprintf(output + used, size - used, "%s:\n", names[i]);
            if (written < 0 || (size_t)written >= size - used) goto out;
            used += (size_t)written;
        }
    }
    if (strcmp(operation, "list") == 0) result = available > 0 ? 0 : -1;
    if (strcmp(operation, "get") == 0 && current >= 0) {
        snprintf(output, size, "%s\n", names[current]);
        result = 0;
    }
    if (strcmp(operation, "set") == 0 && requested >= 0)
        result = apply_profile(knobs, count, requested);
out:
    if (knobs != &platform) free(knobs);
    globfree(&policies);
    return result;
}
