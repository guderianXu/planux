#include "common.h"
#include "power.h"

#include <errno.h>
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

static void report_runtime_pm(const char *path)
{
    char active[32], suspended[32], wake[32];
    printf("    runtime totals (ms): active=%s suspended=%s wakeup=%s\n",
           attribute(path, "power/runtime_active_time", active, sizeof(active)),
           attribute(path, "power/runtime_suspended_time", suspended, sizeof(suspended)),
           attribute(path, "power/wakeup", wake, sizeof(wake)));
}

static void report_checkpoint(const char *path, const char *label)
{
    char row[384], boot[40];
    if (power_read(path, row, sizeof(row))) {
        if (errno != ENOENT) printf("%s: unavailable (%s)\n", label, strerror(errno));
        return;
    }
    const char *phase = power_trace_phase(row);
    if (!phase || strpbrk(phase, "\r\n\033")) {
        printf("%s: invalid checkpoint\n", label);
        return;
    }
    const char *scope = power_read(POWER_BOOT_ID, boot, sizeof(boot)) || strlen(boot) != 36 ?
                        "unknown boot" : !strncmp(row + 3, boot, 36) ? "this boot" : "other boot";
    printf("%s (%s): %s%s\n", label, scope, phase,
           !strncmp(phase, "pending ", 8) ? " (no completion recorded; cause unknown)" : "");
}

static int power_pci_class(const char *type)
{
    return !strncmp(type, "0x0604", 6) || !strncmp(type, "0x0c03", 6) ||
           !strncmp(type, "0x03", 4) || !strncmp(type, "0x02", 4) ||
           !strncmp(type, "0x0403", 6) || !strncmp(type, "0x0108", 6);
}

static void report_sleep_drivers(void)
{
    glob_t devices = {0};
    puts("PCI bridges and USB4 hosts, GPUs, audio, USB, storage and network (awake state, not suspend residency):");
    if (!glob("/sys/bus/pci/devices/*", 0, NULL, &devices)) {
        for (size_t i = 0; i < devices.gl_pathc; ++i) {
            const char *path = devices.gl_pathv[i];
            char code[16], target[PATH_MAX], state[32], name[256];
            const char *type = attribute(path, "class", code, sizeof(code));
            if (!power_pci_class(type)) continue;
            char control[32], runtime[32];
            printf("  %s %s: driver %s, %s, runtime %s (%s)\n", leaf_name(path),
                   attribute(path, "firmware_node/path", name, sizeof(name)),
                   driver(path, target, sizeof(target)),
                   attribute(path, "power_state", state, sizeof(state)),
                   attribute(path, "power/runtime_status", runtime, sizeof(runtime)),
                   attribute(path, "power/control", control, sizeof(control)));
            report_runtime_pm(path);
        }
    }
    globfree(&devices);
    devices = (glob_t){0};
    puts("USB device runtime PM (awake state; excludes interface entries):");
    if (!glob("/sys/bus/usb/devices/*", 0, NULL, &devices)) {
        for (size_t i = 0; i < devices.gl_pathc; ++i) {
            const char *path = devices.gl_pathv[i];
            if (strchr(leaf_name(path), ':')) continue;
            char state[32], control[32];
            printf("  %s: runtime %s (%s)\n", leaf_name(path),
                   attribute(path, "power/runtime_status", state, sizeof(state)),
                   attribute(path, "power/control", control, sizeof(control)));
            report_runtime_pm(path);
        }
    }
    globfree(&devices);
}

static void report_wakeup_sources(void)
{
    // A power/wakeup change can recreate a source and reset its counter.
    // A count includes aborted entries and cannot identify the last IRQ.
    glob_t sources = {0};
    if (!glob("/sys/class/wakeup/wakeup*", 0, NULL, &sources)) {
        for (size_t i = 0; i < sources.gl_pathc; ++i) {
            const char *dir = sources.gl_pathv[i];
            char value[32], name[128];
            const char *count = attribute(dir, "wakeup_count", value, sizeof(value));
            if (count[0] >= '1' && count[0] <= '9')
                printf("Possible suspend interruptions for current source: %s (%s): %s\n",
                       attribute(dir, "name", name, sizeof(name)), leaf_name(dir), count);
        }
    }
    globfree(&sources);
}

static void report_sleep(void)
{
    char value[512], resume[40], offset[32], actions[256];
    printf("Sleep states: %s\n",
           attribute("/sys/power", "state", value, sizeof(value)));
    printf("Suspend modes ([selected]): %s\n",
           attribute("/sys/power", "mem_sleep", value, sizeof(value)));
    glob_t lids = {0};
    if (!glob("/proc/acpi/button/lid/*/state", 0, NULL, &lids)) {
        for (size_t i = 0; i < lids.gl_pathc; ++i)
            if (!power_read(lids.gl_pathv[i], value, sizeof(value)))
                printf("ACPI lid %s\n", value);
    }
    globfree(&lids);
    power_lid_wake_info(value, sizeof(value));
    printf("Recognized device wake switches: %s\n", value);
    printf("Lid wake filter eligibility: %s\n", power_lid_filter_status());
    if (!power_read("/sys/module/nvidia/parameters/NVreg_EnableS0ixPowerManagement",
                    value, sizeof(value)))
        printf("NVIDIA S0ix module option: %s\n", value);
    if (!power_read("/sys/module/nvidia/parameters/NVreg_S0ixPowerManagementVideoMemoryThreshold",
                    value, sizeof(value)))
        printf("NVIDIA S0ix video memory threshold: %s MiB\n", value);
    if (!power_read(POWER_LPIT_CPU, value, sizeof(value)))
        printf("ACPI LPIT CPU residency (cumulative): %s us\n", value);
    if (!power_read(POWER_LPIT_SYSTEM, value, sizeof(value)))
        printf("ACPI LPIT system residency (cumulative): %s us\n", value);
    const char *stats = "/sys/power/suspend_stats";
    char failures[32] = "";
    printf("Kernel suspend attempts: %s successful, %s failed\n",
           attribute(stats, "success", value, sizeof(value)),
           attribute(stats, "fail", failures, sizeof(failures)));
    if (failures[0] && strcmp(failures, "0"))
        printf("Last suspend failure: step %s, device %s, errno %s\n",
               attribute(stats, "last_failed_step", value, sizeof(value)),
               attribute(stats, "last_failed_dev", actions, sizeof(actions)),
               attribute(stats, "last_failed_errno", offset, sizeof(offset)));
    if (!access("/sys/bus/platform/devices/INT33A1:00", F_OK))
        printf("Intel power management controller: %s\n",
               driver("/sys/bus/platform/devices/INT33A1:00", value, sizeof(value)));
    if (!power_read("/sys/power/suspend_stats/max_hw_sleep", value, sizeof(value)) &&
        value[0] && strcmp(value, "0")) {
        printf("Hardware sleep counter: last %s us, maximum %s us\n",
               attribute(stats, "last_hw_sleep", actions, sizeof(actions)), value);
    } else if (!power_read("/sys/power/suspend_stats/last_hw_sleep", value, sizeof(value)) &&
               value[0] && strcmp(value, "0")) {
        printf("Last hardware sleep reported: %s us\n", value);
    }
    if (power_read("/sys/power/resume", resume, sizeof(resume)) < 0 ||
        power_read("/sys/power/resume_offset", offset, sizeof(offset)) < 0) {
        puts("Resume swap: unavailable");
    } else if (strcmp(resume, "0:0") == 0) {
        puts("Resume swap: not configured");
    } else {
        printf("Resume target: %s on %s, page offset %s\n",
               strcmp(offset, "0") ? "swap file" : "swap partition", resume, offset);
    }
    const char *blocker = power_hibernate_blocker();
    int nvidia = !blocker && power_fx507vv_nvidia();
    const char *deferred = nvidia ? power_nvidia_hybrid_blocker() : NULL;
    printf("Disk hibernation: %s\n", blocker ? blocker : "ready");
    printf("Initial sleep: %s\n", blocker ? "memory only" :
           nvidia ? "memory first for menu and command-line sleep (FX507VV NVIDIA)" :
                      "hybrid (disk snapshot and memory)");
    if (nvidia) {
        if (deferred) printf("Lid sleep: memory first, snapshot deferred (%s)\n", deferred);
        else puts("Lid sleep: hybrid (disk snapshot, wake from memory)");
    }
    printf("Lid hibernation deadline: %u seconds\n", power_delay());
    unsigned int budget = power_lid_budget_mwh();
    if (budget) printf("Lid battery budget: %u mWh at existing wakes%s\n", budget,
                       blocker ? " (inactive: no disk save)" : "");
    if (nvidia)
        puts("Lid on AC: recheck power and sleep again while the battery is not discharging");
    printf("Disk restores recorded: %s\n",
           attribute("/sys/power", "hibernate_restore_count", value, sizeof(value)));
    if (power_read("/run/planux-last-lid", value, sizeof(value)) == 0)
        printf("Last lid request: %s\n", value);
    if (power_read("/run/planux-last-closed-wake", value, sizeof(value)) == 0)
        printf("Last request with early wakes while closed: %s\n", value);
    if (power_read("/run/planux-last-wake", value, sizeof(value)) == 0)
        printf("Last sleep transition: %s\n", value);

    printf("Lid checkpoint option: %s\n", power_lid_trace_enabled() ? "on" : "off");
    report_checkpoint(POWER_LID_TRACE, "Latest lid checkpoint");
    report_checkpoint(POWER_LID_INCOMPLETE, "Archived incomplete lid cycle");
    printf("Lid zero-residency drain guard (0=off): %u mW\n", power_lid_zero_mw());
    unsigned usb_mode = power_lid_usb_mode();
    printf("Lid USB runtime PM: %s\n", usb_mode == 2 ? "apply" : usb_mode ? "audit" : "off");
    if (!power_read(POWER_LID_USB, value, sizeof(value))) {
        value[strcspn(value, "\n")] = 0;
        printf("Last lid USB policy: %s (see %s)\n", value, POWER_LID_USB);
    }
    printf("Lid device sampling: %s\n", power_lid_devices_enabled() ? "on" : "off");
    if (!power_read(POWER_LID_DEVICES, value, sizeof(value))) {
        value[strcspn(value, "\n")] = 0;
        printf("Last sampled lid cycle: %s (see %s)\n", value, POWER_LID_DEVICES);
    }
    report_sleep_drivers();
    report_wakeup_sources();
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

/* Explicit audit only: querying a driver can itself perturb runtime PM. */
static const char *link_setting(const char *path, const char *key)
{
    char value[16];
    const char *raw = attribute(path, key, value, sizeof(value));
    if (!strcmp(raw, "1")) return "on";
    if (!strcmp(raw, "0")) return "off";
    return "unknown";
}

static void audit_gpu(const char *root, const char *bdf)
{
    char file[PATH_MAX], text[4096];
    snprintf(file, sizeof(file), "%s/proc/driver/nvidia/gpus/%s/power", root, bdf);
    const char *d3 = "unknown", *memory = "unknown", *refresh = "unknown";
    const char *off = "unknown", *platform = "unknown", *status = "unknown";
    if (!power_read(file, text, sizeof(text))) {
        int s0ix = 0;
        char *rest = text, *line;
        while ((line = strsep(&rest, "\n"))) {
            line += strspn(line, " \t");
            char *value = strchr(line, ':');
            if (!value) continue;
            *value++ = 0;
            value += strspn(value, " \t");
            if (!*value) {
                s0ix = !strcmp(line, "S0ix Power Management");
                continue;
            }
            if (!strcmp(line, "Runtime D3 status")) d3 = value;
            else if (!strcmp(line, "Video Memory")) memory = value;
            else if (!strcmp(line, "Video Memory Self Refresh")) refresh = value;
            else if (!strcmp(line, "Video Memory Off")) off = value;
            else if (s0ix && !strcmp(line, "Platform Support")) platform = value;
            else if (s0ix && !strcmp(line, "Status")) status = value;
        }
    }
    printf("nvidia %s: runtime-D3=%s; VRAM=%s; self-refresh=%s; memory-off=%s; S0ix-platform=%s; S0ix-status=%s\n",
           bdf, d3, memory, refresh, off, platform, status);
}

static void audit_nvme(const char *path)
{
    glob_t controllers = {0};
    char pattern[PATH_MAX + 32];
    snprintf(pattern, sizeof(pattern), "%s/nvme/nvme[0-9]*", path);
    if (glob(pattern, 0, NULL, &controllers))
        printf("nvme %s: controller unavailable\n", leaf_name(path));
    for (size_t i = 0; i < controllers.gl_pathc; ++i) {
        const char *dev = controllers.gl_pathv[i];
        char state[32], latency[32];
        printf("nvme %s %s: state=%s latency_tolerance_us=%s APST=unverified\n",
               leaf_name(path), leaf_name(dev), attribute(dev, "state", state, sizeof(state)),
               attribute(dev, "power/pm_qos_latency_tolerance_us", latency, sizeof(latency)));
    }
    globfree(&controllers);
}

static void report_power_audit(const char *root)
{
    static const char *const fields[][2] = {
        {"uptime_s (total, idle)", "/proc/uptime"},
        {"sleep", "/sys/power/mem_sleep"},
        {"cpuidle", "/sys/devices/system/cpu/cpuidle/current_driver"},
        {"intel_idle max_cstate (driver index)", "/sys/module/intel_idle/parameters/max_cstate"},
        {"LPIT CPU cumulative us", POWER_LPIT_CPU},
        {"LPIT system cumulative us", POWER_LPIT_SYSTEM},
        {"PMC S0ix failure logging", "/sys/module/intel_pmc_core/parameters/warn_on_s0ix_failures"},
        {"Hardware sleep cumulative us", "/sys/power/suspend_stats/total_hw_sleep"},
        {"PMC SLP_S0 cumulative us", "/sys/kernel/debug/pmc_core/slp_s0_residency_usec"},
        {"ASPM policy", "/sys/module/pcie_aspm/parameters/policy"},
        {"NVMe default_ps_max_latency_us", "/sys/module/nvme_core/parameters/default_ps_max_latency_us"},
        {"NVIDIA S0ix option", "/sys/module/nvidia/parameters/NVreg_EnableS0ixPowerManagement"},
    };
    char path[PATH_MAX], value[256], target[PATH_MAX];
    puts("Planux power audit v1 (awake snapshot; settings are not sleep residency)");
    for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
        snprintf(path, sizeof(path), "%s%s", root, fields[i][1]);
        printf("%s: %s\n", fields[i][0], power_read(path, value, sizeof(value)) || !*value ?
               "unavailable" : value);
    }
    struct power_idle_sample idle;
    power_sample_cpu0(root, &idle);
    for (unsigned i = 0; i < sizeof(idle.time_us) / sizeof(idle.time_us[0]); ++i)
        if (idle.mask & (1u << i))
            printf("CPU0 state%u s2idle software cumulative us (not S0ix): %llu\n",
                   i, (unsigned long long)idle.time_us[i]);
    snprintf(path, sizeof(path), "%s/sys/bus/platform/devices/INT33A1:00", root);
    printf("Intel PMC driver: %s\n", driver(path, target, sizeof(target)));
    glob_t devices = {0};
    snprintf(path, sizeof(path), "%s/sys/bus/pci/devices/*", root);
    if (glob(path, 0, NULL, &devices)) puts("PCI inventory unavailable");
    for (size_t i = 0; i < devices.gl_pathc; i++) {
        const char *dev = devices.gl_pathv[i], *bdf = leaf_name(dev);
        char code[16], vendor[16], runtime[32], control[32], state[32];
        const char *type = attribute(dev, "class", code, sizeof(code));
        if (!power_pci_class(type)) continue;
        printf("pci %s %s driver=%s state=%s runtime=%s control=%s ASPM[L1=%s L1.1=%s L1.2=%s] PCI-PM[L1.1=%s L1.2=%s] clkpm=%s\n",
               bdf, type, driver(dev, target, sizeof(target)),
               attribute(dev, "power_state", state, sizeof(state)),
               attribute(dev, "power/runtime_status", runtime, sizeof(runtime)),
               attribute(dev, "power/control", control, sizeof(control)),
               link_setting(dev, "link/l1_aspm"),
               link_setting(dev, "link/l1_1_aspm"), link_setting(dev, "link/l1_2_aspm"),
               link_setting(dev, "link/l1_1_pcipm"), link_setting(dev, "link/l1_2_pcipm"),
               link_setting(dev, "link/clkpm"));
        if (!strncmp(type, "0x0108", 6)) audit_nvme(dev);
        if (!strncmp(type, "0x03", 4) &&
            !strcmp(attribute(dev, "vendor", vendor, sizeof(vendor)), "0x10de")) audit_gpu(root, bdf);
    }
    globfree(&devices);
}

int cmd_doctor(int argc, char **argv)
{
    if (argc == 2 && strcmp(argv[1], "--help") == 0) {
        puts("Usage: doctor [--power-audit]\nReport CPU power, network hardware, and sleep status.\n  --power-audit   Read platform, PCIe, NVIDIA and NVMe power settings only.");
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--power-audit")) {
        report_power_audit("");
        return 0;
    }
    if (argc != 1) {
        fputs("Usage: doctor [--power-audit]\n", stderr);
        return 2;
    }

    struct utsname system;
    printf("Kernel: %s\n", uname(&system) == 0 ? system.release : "unavailable");
    char renderer[384];
    if (power_read("/run/planux-session/renderer.status", renderer, sizeof(renderer)) == 0)
        printf("Desktop renderer\n%s\n", renderer);
    report_cpu();
    report_network();
    report_sleep();
    return 0;
}
