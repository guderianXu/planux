#include "common.h"
#include "power.h"

#include <glob.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include <sys/utsname.h>
#include <unistd.h>

static const char *leaf_name(const char *path)
{
    const char *slash = strrchr(path, '/');
    return slash ? slash + 1 : path;
}

static const char *attribute(const char *path, const char *name,
                             char *value, size_t size)
{
    char file[PATH_MAX + 32];
    snprintf(file, sizeof(file), "%s/%s", path, name);
    return power_read(file, value, size) == 0 && value[0] ? value : "unavailable";
}

static void report_cpu(void)
{
    static const struct {
        const char *path;
        const char *type;
    } intel_core_types[] = {
        {"/sys/bus/event_source/devices/cpu_core/cpus", "Intel P-core"},
        {"/sys/bus/event_source/devices/cpu_atom/cpus", "Intel E-core"},
        {"/sys/bus/event_source/devices/cpu_lowpower/cpus", "Intel low-power E-core"},
    };
    char cpus[4096], idle[64];
    int shown = 0;
    puts("CPU core types:");
    for (size_t i = 0; i < sizeof(intel_core_types) / sizeof(intel_core_types[0]); i++) {
        if (power_read(intel_core_types[i].path, cpus, sizeof(cpus)) < 0 || !cpus[0])
            continue;
        printf("  %s logical CPUs: %s\n", intel_core_types[i].type, cpus);
        shown = 1;
    }
    if (!shown) puts("  No Intel hybrid CPU lists reported by the kernel.");

    printf("CPU idle driver: %s\n",
           attribute("/sys/devices/system/cpu/cpuidle", "current_driver", idle, sizeof(idle)));
    puts("CPU frequency policies:");
    glob_t policies = {0};
    if (glob("/sys/devices/system/cpu/cpufreq/policy[0-9]*", 0, NULL, &policies) == 0) {
        for (size_t i = 0; i < policies.gl_pathc; i++) {
            const char *policy = policies.gl_pathv[i];
            char driver_name[64], governor[64], epp[64], amd_rank[32];
            printf("  %s (CPUs %s): driver %s, governor %s, EPP %s",
                   leaf_name(policy),
                   attribute(policy, "affected_cpus", cpus, sizeof(cpus)),
                   attribute(policy, "scaling_driver", driver_name, sizeof(driver_name)),
                   attribute(policy, "scaling_governor", governor, sizeof(governor)),
                   attribute(policy, "energy_performance_preference", epp, sizeof(epp)));
            const char *rank = attribute(policy, "amd_pstate_prefcore_ranking",
                                         amd_rank, sizeof(amd_rank));
            if (strcmp(rank, "unavailable") != 0)
                printf(", AMD preferred-core rank %s", rank);
            putchar('\n');
        }
    } else {
        puts("  No CPU frequency policies reported by the kernel.");
    }
    globfree(&policies);
}

static const char *driver(const char *device, char *target, size_t size)
{
    char path[PATH_MAX + 32];
    snprintf(path, sizeof(path), "%s/driver", device);
    ssize_t length = readlink(path, target, size - 1);
    if (length <= 0 || length == (ssize_t)(size - 1)) return "none reported";
    target[length] = '\0';
    return leaf_name(target);
}

static void report_network(void)
{
    glob_t paths = {0};
    puts("Network interfaces:");
    int shown = 0;
    if (glob("/sys/class/net/*", 0, NULL, &paths) == 0) {
        for (size_t i = 0; i < paths.gl_pathc; i++) {
            const char *path = paths.gl_pathv[i];
            const char *name = leaf_name(path);
            if (strcmp(name, "lo") == 0) continue;

            char phy[PATH_MAX + 32], device[PATH_MAX + 32];
            char target[PATH_MAX], state[32];
            snprintf(phy, sizeof(phy), "%s/phy80211", path);
            snprintf(device, sizeof(device), "%s/device", path);
            printf("  %s%s: driver %s, link %s\n", name,
                   access(phy, F_OK) == 0 ? " (Wi-Fi)" : "",
                   driver(device, target, sizeof(target)),
                   attribute(path, "operstate", state, sizeof(state)));
            shown = 1;
        }
    }
    if (!shown) puts("  No non-loopback interfaces reported.");
    globfree(&paths);

    puts("PCI network controllers:");
    shown = 0;
    if (glob("/sys/bus/pci/devices/*", 0, NULL, &paths) == 0) {
        for (size_t i = 0; i < paths.gl_pathc; i++) {
            const char *path = paths.gl_pathv[i];
            char class_value[32], vendor[16], model[16], target[PATH_MAX];
            const char *class = attribute(path, "class", class_value, sizeof(class_value));
            if (strncmp(class, "0x02", 4) != 0) continue;

            printf("  %s %s:%s (class %s%s): driver %s\n", leaf_name(path),
                   attribute(path, "vendor", vendor, sizeof(vendor)),
                   attribute(path, "device", model, sizeof(model)), class,
                   strncmp(class, "0x0280", 6) == 0 ? ", possible Wi-Fi" : "",
                   driver(path, target, sizeof(target)));
            shown = 1;
        }
    }
    if (!shown) puts("  No PCI network controllers reported.");
    globfree(&paths);
}

static void report_sleep(void)
{
    char value[256], resume[40], offset[32], actions[256];
    printf("Sleep states: %s\n",
           attribute("/sys/power", "state", value, sizeof(value)));
    printf("Suspend modes ([selected]): %s\n",
           attribute("/sys/power", "mem_sleep", value, sizeof(value)));
    if (power_read("/sys/power/resume", resume, sizeof(resume)) < 0 ||
        power_read("/sys/power/resume_offset", offset, sizeof(offset)) < 0) {
        puts("Resume swap: unavailable");
    } else if (strcmp(resume, "0:0") == 0) {
        puts("Resume swap: not configured");
    } else if (strcmp(offset, "0") != 0) {
        printf("Resume swap: device %s, offset %s (Planux requires block-device swap)\n",
               resume, offset);
    } else {
        printf("Resume swap: %s (device %s)\n",
               power_can_hibernate() ? "active" : "no matching active swap", resume);
    }
    printf("Disk restores recorded: %s\n",
           attribute("/sys/power", "hibernate_restore_count", value, sizeof(value)));
    if (power_read("/run/planux-last-wake", value, sizeof(value)) == 0)
        printf("Last sleep transition: %s\n", value);

    if (power_read("/sys/power/pm_wakeup_irq", value, sizeof(value)) < 0 ||
        !value[0] || value[strspn(value, "0123456789")] || strcmp(value, "0") == 0) {
        puts("Last wake IRQ: no IRQ reported by the kernel");
        return;
    }
    char path[sizeof(value) + 32];
    snprintf(path, sizeof(path), "/sys/kernel/irq/%s", value);
    printf("Last wake IRQ: %s (handlers: %s)\n", value,
           attribute(path, "actions", actions, sizeof(actions)));
}

int cmd_doctor(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        puts("Usage: doctor\nReport CPU power, network hardware, and sleep status.");
        return 0;
    }
    if (argc != 1) {
        fputs("Usage: doctor\n", stderr);
        return 2;
    }

    struct utsname system;
    printf("Kernel: %s\n", uname(&system) == 0 ? system.release : "unavailable");
    char renderer[384];
    if (power_read("/run/planux-session/renderer.status", renderer, sizeof(renderer)) == 0 ||
        power_read("/run/planux-preview/renderer.status", renderer, sizeof(renderer)) == 0)
        printf("Desktop renderer\n%s\n", renderer);
    report_cpu();
    report_network();
    report_sleep();
    return 0;
}
