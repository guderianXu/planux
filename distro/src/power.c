#include "power.h"
#include "hibernate.h"
#include "lid-wake.h"
#include "lid-devices.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <sys/sysmacros.h>
#include <sys/timerfd.h>
#include <unistd.h>

#define POWER_STATE "/sys/power/state"
#define POWER_DISK "/sys/power/disk"
#define POWER_RESTORES "/sys/power/hibernate_restore_count"
#define NVIDIA_PARAMS "/sys/module/nvidia/parameters/"
#define CRITICAL_PERCENT 8
#define LID_RESERVE_PERCENT 12
#define LID_RESERVE_SECONDS 600
#define DISK_RETRY_SECONDS 120
#define AC_RECHECK_SECONDS (2 * 60 * 60)
#define LID_SETTLE_MS 250
#define LID_LONG_WAKE_MS 1200
#define LAST_WAKE "/run/planux-last-wake"
#define LAST_LID "/run/planux-last-lid"
#define LAST_CLOSED_WAKE "/run/planux-last-closed-wake"

static int sleep_lease_fd = -1;

void power_set_sleep_lease(int fd)
{
    sleep_lease_fd = fd;
}

enum timed_sleep_result {
    ALARM_UNAVAILABLE = -2,
    SUSPEND_FAILED = -1,
    SUSPEND_CANCELED,
    WOKE_EARLY,
    WOKE_AT_DEADLINE,
    SUSPEND_INTERRUPTED,
    RESTORED_FROM_DISK,
};

int power_read(const char *path, char *value, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t count = read(fd, value, size - 1);
    int error = errno;
    close(fd);
    if (count < 0) {
        errno = error;
        return -1;
    }
    while (count > 0 && (value[count - 1] == '\n' || value[count - 1] == '\r'))
        count--;
    value[count] = '\0';
    return 0;
}

static int power_write(const char *path, const char *value)
{
    int fd = open(path, O_WRONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    size_t size = strlen(value);
    ssize_t count = write(fd, value, size);
    int error = errno;
    close(fd);
    if (count == (ssize_t)size) return 0;
    errno = count < 0 ? error : EIO;
    return -1;
}

// /sys/power/disk encloses the selected mode in brackets.
static int kernel_sleep_option(const char *path, const char *name)
{
    char value[128], *next;
    if (power_read(path, value, sizeof(value))) return 0;
    size_t len = strlen(name);
    for (char *word = strtok_r(value, " \t\n", &next); word; word = strtok_r(NULL, " \t\n", &next)) {
        if (!strcmp(word, name) || (word[0] == '[' && strlen(word) == len + 2 &&
            word[len + 1] == ']' && !memcmp(word + 1, name, len)))
            return 1;
    }
    return 0;
}

const char *power_hibernate_blocker(void)
{
    struct resume_target target;
    const char *reason = resume_target(&target);
    if (reason) return reason;
    if (!kernel_sleep_option(POWER_STATE, "disk") || !kernel_sleep_option(POWER_DISK, "shutdown"))
        return "kernel disk hibernation unavailable";
    return active_resume_swap(&target);
}

int power_can_hibernate(void)
{
    return !power_hibernate_blocker();
}

// Match the bound device on demand. The AC shutdown workaround remains
// necessary even when the loaded driver can safely pair freeze and thaw.
int power_fx507vv_nvidia(void)
{
    char value[80];
    if (power_read("/sys/class/dmi/id/board_name", value, sizeof(value)) ||
        strcmp(value, "FX507VV") ||
        power_read("/sys/class/dmi/id/sys_vendor", value, sizeof(value)) ||
        strcmp(value, "ASUSTeK COMPUTER INC."))
        return 0;

    glob_t devices = {0};
    int match = 0;
    if (!glob("/sys/bus/pci/drivers/nvidia/*:*/device", GLOB_NOSORT, NULL, &devices)) {
        for (size_t i = 0; i < devices.gl_pathc; ++i) {
            if (!power_read(devices.gl_pathv[i], value, sizeof(value)) &&
                !strcmp(value, "0x28e0")) {
                match = 1;
                break;
            }
        }
    }
    globfree(&devices);
    return match;
}

const char *power_nvidia_hybrid_blocker(void)
{
    // Stock and fixed builds share a version number. The driver exports
    // this capability only when the PM notifier owns the outer suspend.
    char value[32];
    if (power_read(NVIDIA_PARAMS "pm_hibernate_balanced", value, sizeof(value)) ||
        strcmp(value, "1"))
        return "balanced NVIDIA PM callbacks with kernel notifiers unavailable";
    if (power_read(NVIDIA_PARAMS "NVreg_PreserveVideoMemoryAllocations", value, sizeof(value)) ||
        (strcmp(value, "1") && strcmp(value, "2")))
        return "NVIDIA video memory preservation unavailable";
    if (!kernel_sleep_option(POWER_DISK, "suspend"))
        return "kernel hybrid sleep unavailable";
    return NULL;
}

void power_enable_swap(void)
{
    struct resume_target target;
    if (resume_target(&target)) return;
    if (target.offset) {
        // The kernel already checked for a saved image before mounting root.
        // Never write /sys/power/resume from this late boot stage.
        struct stat st;
        if (!verified_resume_file(&target, &st))
            fprintf(stderr, "Planux: resume file does not match the boot device and offset\n");
        else if (swapon(RESUME_FILE, 0) < 0 && errno != EBUSY)
            perror("Planux: activate resume file");
        return;
    }
    dev_t device = target.device;
    if (!active_resume_swap(&target)) return;
    char attribute[80], value[512], path[256];
    snprintf(attribute, sizeof(attribute), "/sys/dev/block/%u:%u/uevent",
             major(device), minor(device));
    if (power_read(attribute, value, sizeof(value)) < 0) {
        perror("Planux: resume device");
        return;
    }
    for (char *line = strtok(value, "\n"); line; line = strtok(NULL, "\n")) {
        if (strncmp(line, "DEVNAME=", 8) != 0) continue;
        int size = snprintf(path, sizeof(path), "/dev/%s", line + 8);
        struct stat st;
        if (size < 0 || size >= (int)sizeof(path) || stat(path, &st) < 0 ||
            !S_ISBLK(st.st_mode) || st.st_rdev != device) {
            fprintf(stderr, "Planux: invalid resume device\n");
            return;
        }
        if (swapon(path, 0) < 0) perror("Planux: activate resume swap");
        return;
    }
}

static int supply_value(const char *directory, const char *name,
                        char *value, size_t size)
{
    char path[512];
    int length = snprintf(path, sizeof(path), "%s/%s", directory, name);
    if (length < 0 || length >= (int)sizeof(path)) return -1;
    return power_read(path, value, size);
}

struct energy_sample {
    char source[128];
    long uwh;
};

static int valid_energy(const char *path, uint64_t now)
{
    char value[64];
    uint64_t full;
    if (!now || now > LONG_MAX) return 0;
    // Some packs expose only energy_now. Do not ignore I/O errors on packs
    // that do advertise a full-scale reading.
    if (supply_value(path, "energy_full", value, sizeof(value)) < 0) return errno == ENOENT;
    return power_parse_u64(value, &full) && now <= full;
}

static int gauge_capacity(const char *path)
{
    static const char *const gauges[][2] = {
        {"energy_now", "energy_full"}, {"charge_now", "charge_full"}
    };
    for (size_t i = 0; i < sizeof(gauges) / sizeof(gauges[0]); ++i) {
        char value[64];
        uint64_t full, now;
        if (supply_value(path, gauges[i][1], value, sizeof(value)) ||
            !power_parse_u64(value, &full) || !full || full > UINT64_MAX / 100 ||
            supply_value(path, gauges[i][0], value, sizeof(value)) ||
            !power_parse_u64(value, &now) || now > full) continue;
        return (int)(now * 100 / full);
    }
    return -1;
}

static struct battery read_battery(struct energy_sample *energy)
{
    struct battery battery = {.capacity = -1};
    if (energy) *energy = (struct energy_sample){0};
    glob_t supplies = {0};
    if (glob("/sys/class/power_supply/*", 0, NULL, &supplies) == 0) {
        int all_low = 1, all_reserve = 1;
        for (size_t i = 0; i < supplies.gl_pathc; i++) {
            const char *path = supplies.gl_pathv[i];
            char value[64];
            if (supply_value(path, "type", value, sizeof(value)) < 0) continue;
            if (strcmp(value, "Battery")) {
                if (supply_value(path, "scope", value, sizeof(value)) == 0 &&
                    !strcmp(value, "Device")) continue;
                if (!supply_value(path, "online", value, sizeof(value)) && strcmp(value, "0"))
                    battery.external_power = 1;
                continue;
            }
            if (supply_value(path, "scope", value, sizeof(value)) == 0 &&
                strcmp(value, "Device") == 0)
                continue;
            if (supply_value(path, "present", value, sizeof(value)) == 0 &&
                strcmp(value, "0") == 0)
                continue;
            if (supply_value(path, "status", value, sizeof(value)) == 0 &&
                strcmp(value, "Discharging") == 0)
                battery.discharging = 1;
            // Read energy at lid boundaries and budget checks. Multiple
            // packs, AC operation and missing gauges give no useful delta.
            if (energy && battery.present) energy->source[0] = '\0';
            else if (energy && battery.discharging && strlen(path) < sizeof(energy->source) &&
                     !supply_value(path, "energy_now", value, sizeof(value))) {
                uint64_t now;
                if (power_parse_u64(value, &now) && valid_energy(path, now)) {
                    energy->uwh = (long)now;
                    strcpy(energy->source, path);
                }
            }
            if (!battery.present) battery.capacity = 100;
            battery.present = 1;
            if (supply_value(path, "capacity", value, sizeof(value)) < 0)
                value[0] = '\0';
            char *end;
            long capacity = strtol(value, &end, 10);
            if (end == value || *end || capacity < 0 || capacity > 100)
                capacity = gauge_capacity(path);
            if (capacity < battery.capacity) battery.capacity = (int)capacity;
            int critical = !supply_value(path, "capacity_level", value, sizeof(value)) &&
                           !strcmp(value, "Critical");
            int little_time = 0;
            if (!supply_value(path, "time_to_empty_now", value, sizeof(value))) {
                long seconds = strtol(value, &end, 10);
                little_time = !*end && seconds > 0 && seconds <= LID_RESERVE_SECONDS;
            }
            if (!critical && (capacity < 0 || capacity > CRITICAL_PERCENT)) all_low = 0;
            if (!critical && !little_time && (capacity < 0 || capacity > LID_RESERVE_PERCENT))
                all_reserve = 0;
        }
        battery.critical = battery.discharging && !battery.external_power && all_low;
        battery.lid_reserve = battery.discharging && !battery.external_power && all_reserve;
        if (energy && battery.external_power) energy->source[0] = '\0';
    }
    globfree(&supplies);
    return battery;
}

struct battery power_battery(void)
{
    return read_battery(NULL);
}

void power_lid_wake_info(char *value, size_t size)
{
    struct lid_wake_guard inventory = {0};
    char enabled[40], disabled[40], unavailable[40];
    scan_lid_sources(&inventory, 0);
    wake_names(inventory.enabled, enabled);
    wake_names(inventory.disabled, disabled);
    wake_names(inventory.unavailable, unavailable);
    snprintf(value, size, "enabled [%s], disabled [%s], unavailable [%s]",
             enabled, disabled, unavailable);
}

const char *power_lid_filter_status(void)
{
    const char *reason = lid_wake_skip_reason(power_battery());
    return reason ? reason : "eligible on lid close";
}

static time_t battery_alarm(struct battery battery, time_t now, time_t deadline)
{
    // Each alarm exits suspend and may require a fresh hybrid snapshot. Keep
    // the short safety interval near empty or when a gauge is unreadable.
    if (!battery.present) return deadline;
    int minutes = battery.capacity > 75 ? 120 : battery.capacity > 50 ? 60 :
                  battery.capacity > 30 ? 30 :
                  battery.capacity > 15 ? 15 : 5;
    time_t check = now + minutes * 60;
    return check < deadline ? check : deadline;
}

time_t power_uptime(void)
{
    struct timespec now;
    clock_gettime(CLOCK_BOOTTIME, &now);
    return now.tv_sec;
}

static unsigned int sleep_setting(const char *key, unsigned int min, unsigned int max,
                                  unsigned int fallback)
{
    char cmdline[4096], *save;
    size_t len = strlen(key);
    if (power_read("/proc/cmdline", cmdline, sizeof(cmdline)) == 0) {
        for (char *arg = strtok_r(cmdline, " ", &save); arg;
             arg = strtok_r(NULL, " ", &save)) {
            if (!strcmp(arg, "--")) break;
            if (strncmp(arg, key, len)) continue;
            uint64_t value;
            if (power_parse_u64(arg + len, &value) && value >= min && value <= max)
                return (unsigned int)value;
        }
    }
    return fallback;
}

unsigned int power_delay(void)
{
    return sleep_setting("planux.hibernate_after=", 5, 86400, 7200);
}

unsigned int power_lid_budget_mwh(void)
{
    return sleep_setting("planux.lid_budget_mwh=", 500, 20000, 0);
}

static int lock_transition(void)
{
    int fd = open("/run/planux-sleep.lock", O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0) return -1;
    if (flock(fd, LOCK_EX | LOCK_NB) == 0) return fd;
    int error = errno;
    close(fd);
    errno = error;
    return -1;
}

static int close_with_result(int fd, int result)
{
    int error = errno;
    close(fd);
    errno = error;
    return result;
}

// Both clocks count work saving a snapshot and resuming devices. Only
// CLOCK_BOOTTIME includes time suspended. This is not hardware residency.
static int64_t suspended_ms(void)
{
    struct timespec boot, awake;
    clock_gettime(CLOCK_BOOTTIME, &boot);
    clock_gettime(CLOCK_MONOTONIC, &awake);
    return ((int64_t)(boot.tv_sec - awake.tv_sec) * 1000000000 +
            boot.tv_nsec - awake.tv_nsec) / 1000000;
}

static void record_status(const char *path, const char *tmp, const char *line)
{
    int error = errno;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
    if (fd >= 0) {
        size_t len = strlen(line);
        ssize_t n = write(fd, line, len);
        if (close(fd) || n != (ssize_t)len || rename(tmp, path)) unlink(tmp);
    }
    errno = error;
}

static void publish_lid(const char *stage, int error, char line[512])
{
    int saved = errno;
    snprintf(line, 512, "uptime %llds: %s%s%s\n", (long long)power_uptime(),
             stage, error ? ": " : "", error ? strerror(error) : "");
    record_status(LAST_LID, LAST_LID ".new", line);
    errno = saved;
}

void power_lid_status(const char *stage, int error)
{
    char line[512];
    publish_lid(stage, error, line);
}

enum sleep_target { MEMORY, HYBRID, DISK };

struct wake_report {
    const char *kind;
    char modes[64];
    time_t uptime;
    int64_t duration;
    int64_t returned_us, active_us;
    uint64_t hw_before, hw_max;
    uint64_t cpu_before, system_before;
    int cpu_valid, system_valid;
    struct power_idle_sample idle;
};

// Read the cumulative counter around a single memory suspend. A previous
// successful transition can leave a stale value in last_hw_sleep.
static int hardware_counter(const char *path, uint64_t *out)
{
    char value[32];
    uint64_t parsed;
    if (power_read(path, value, sizeof(value)) || !power_parse_u64(value, &parsed))
        return 0;
    *out = parsed;
    return 1;
}

// Compare one CPU, not the sum of concurrent intervals on all CPUs.
void power_sample_cpu0(const char *root, struct power_idle_sample *sample)
{
    char path[PATH_MAX];
    *sample = (struct power_idle_sample){0};
    for (unsigned i = 0; i < sizeof(sample->time_us) / sizeof(sample->time_us[0]); i++) {
        int n = snprintf(path, sizeof(path), "%s/sys/devices/system/cpu/cpu0/cpuidle/state%u/s2idle/time", root, i);
        if (n < 0 || (size_t)n >= sizeof(path)) return;
        if (hardware_counter(path, &sample->time_us[i])) sample->mask |= 1u << i;
    }
}

static void cpu0_delta(const struct wake_report *wake, char *dst, size_t size)
{
    if (!wake->idle.mask || wake->duration <= 0) return;
    struct power_idle_sample after;
    power_sample_cpu0("", &after);
    if (wake->idle.mask != after.mask) return;
    uint64_t total = 0;
    for (unsigned i = 0; i < sizeof(after.time_us) / sizeof(after.time_us[0]); ++i) {
        if (after.time_us[i] < wake->idle.time_us[i]) return;
        uint64_t delta = after.time_us[i] - wake->idle.time_us[i];
        if (delta > UINT64_MAX - total) return;
        total += delta;
    }
    if (total / 1000 <= (uint64_t)wake->duration + 1)
        snprintf(dst, size, ", CPU0 s2idle software %llu us", (unsigned long long)total);
}

static int64_t awake_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (int64_t)ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

/* LPIT can wrap or reset. Do not manufacture a delta in those cases, and
 * never equate the scheduler's suspended duration with silicon residency.
 * Read after releasing the lock peer so diagnostics cannot gate wakeup. */
static void idle_delta(char *dst, size_t size, const char *kind, const char *path,
                       int valid, uint64_t before)
{
    uint64_t after;
    if (valid && hardware_counter(path, &after) && after >= before)
        snprintf(dst, size, ", LPIT %s %llu us", kind, (unsigned long long)(after - before));
}

static void record_wake(const struct wake_report *wake, int64_t notified_us, char *capture)
{
    if (!wake->kind) return;
    char irq[32] = "", line[512], dispatch[64] = "", hardware[80] = "";
    char cpu[56] = "", system[56] = "";
    char idle[56] = "";
    cpu0_delta(wake, idle, sizeof(idle));
    idle_delta(cpu, sizeof(cpu), "CPU", POWER_LPIT_CPU, wake->cpu_valid, wake->cpu_before);
    idle_delta(system, sizeof(system), "system", POWER_LPIT_SYSTEM, wake->system_valid, wake->system_before);
    uint64_t after;
    if (wake->hw_max && hardware_counter("/sys/power/suspend_stats/total_hw_sleep", &after) &&
        after >= wake->hw_before && after - wake->hw_before <= wake->hw_max)
        snprintf(hardware, sizeof(hardware), ", hardware sleep reported %llu us",
                 (unsigned long long)(after - wake->hw_before));
    power_read("/sys/power/pm_wakeup_irq", irq, sizeof(irq));
    // This measures the handoff to the compositor, not panel readiness.
    if (notified_us >= wake->returned_us)
        snprintf(dispatch, sizeof(dispatch), ", lock notified +%lld us",
                 (long long)(notified_us - wake->returned_us));
    snprintf(line, sizeof(line), "uptime %llds: %s%s%s, suspended %lld ms, IRQ %s, entry+resume %lld ms%s%s%s%s%s\n",
             (long long)wake->uptime, wake->kind, wake->modes[0] ? " " : "", wake->modes,
             (long long)(wake->duration > 0 ? wake->duration : 0), irq[0] ? irq : "unavailable",
             (long long)(wake->active_us / 1000), dispatch, hardware, cpu, system, idle);
    if (capture) strcpy(capture, line);
    record_status(LAST_WAKE, LAST_WAKE ".new", line);
}

static int lease_valid(void)
{
    if (sleep_lease_fd < 0) return 1;
    struct pollfd lease = {.fd = sleep_lease_fd, .events = POLLIN};
    // Any data or disconnect after the acknowledgment invalidates the lease.
    int ready;
    do ready = poll(&lease, 1, 0); while (ready < 0 && errno == EINTR);
    if (ready != 0) errno = ECANCELED;
    return ready == 0;
}

static int enter_sleep(enum sleep_target target, struct wake_report *report,
                       power_lid_check lid_closed, void *lid)
{
    if (target != MEMORY) {
        if (!power_can_hibernate()) {
            errno = ENODEV;
            return -1;
        }
        // A module can be rebound during a closed-lid wake or while waiting
        // for wakeup_count. Revalidate before selecting disk/suspend.
        if (target == HYBRID && power_fx507vv_nvidia() &&
            (!lid_closed || power_nvidia_hybrid_blocker())) {
            errno = EOPNOTSUPP;
            return -1;
        }
        if (power_write(POWER_DISK, target == HYBRID ? "suspend\n" : "shutdown\n") < 0)
            return -1;
    }
    struct wake_report wake = {0};
    if (target != DISK) power_read("/sys/power/mem_sleep", wake.modes, sizeof(wake.modes));
    // Hybrid uses mem_sleep_current too. Only sample it when suspend_once
    // will check restore evidence before publishing the counters.
    if ((target == MEMORY || (target == HYBRID && report)) && strstr(wake.modes, "[s2idle]")) {
        if (hardware_counter("/sys/power/suspend_stats/total_hw_sleep", &wake.hw_before))
            hardware_counter("/sys/power/suspend_stats/max_hw_sleep", &wake.hw_max);
        power_sample_cpu0("", &wake.idle);
        wake.cpu_valid = hardware_counter(POWER_LPIT_CPU, &wake.cpu_before);
        wake.system_valid = hardware_counter(POWER_LPIT_SYSTEM, &wake.system_before);
    }
    // Checking swap and selecting the disk mode may have taken time. Some
    // firmwares update SW_LID without incrementing the global wakeup count.
    if (lid_closed && !lid_closed(lid, 0)) {
        errno = ECANCELED;
        return -1;
    }
    if (!lease_valid()) return -1;
    // Do not associate a failed attempt's IRQ with a prior successful wake.
    if (report) *report = (struct wake_report){0};
    int64_t started = suspended_ms();
    int64_t entered_us = awake_us();
    int result = power_write(POWER_STATE, target == MEMORY ? "mem\n" : "disk\n");
    if (result == 0) {
        wake.returned_us = awake_us();
        wake.active_us = wake.returned_us - entered_us;
        wake.duration = suspended_ms() - started;
        wake.uptime = power_uptime();
        wake.kind = target == MEMORY ? "memory" : target == HYBRID ? "hybrid" : "disk";
        if (report) *report = wake;
        else record_wake(&wake, -1, NULL);
    }
    return result;
}

int power_suspend(void)
{
    // The new snapshot policy applies only to a guarded lid transition.
    if (power_fx507vv_nvidia()) return power_suspend_later(NULL, NULL);
    int fd = lock_transition();
    if (fd < 0) return -1;
    return close_with_result(fd, enter_sleep(power_can_hibernate() ? HYBRID : MEMORY,
                                             NULL, NULL, NULL));
}

static int suspend_once(enum sleep_target target, power_lid_check lid_closed, void *lid,
                        struct wake_report *report)
{
    if (!lease_valid()) return SUSPEND_FAILED;
    uint64_t restores_before = 0, restores_after;
    if (target != MEMORY && !hardware_counter(POWER_RESTORES, &restores_before)) {
        errno = EIO;
        return SUSPEND_FAILED;
    }
    char count[32];
    // Guard the final disk transition too. A failed read on a kernel with
    // wakeup_count must never silently disable the open-lid race check.
    int have_count = power_read("/sys/power/wakeup_count", count, sizeof(count)) == 0;
    if (!have_count && errno != ENOENT)
        return errno == EINTR || errno == EAGAIN ? SUSPEND_INTERRUPTED : SUSPEND_FAILED;
    if (lid_closed && !lid_closed(lid, 0)) return SUSPEND_CANCELED;
    if (have_count && power_write("/sys/power/wakeup_count", count) < 0) {
        if (errno == EINVAL || errno == EBUSY || errno == EAGAIN || errno == EINTR)
            return SUSPEND_INTERRUPTED;
        return SUSPEND_FAILED;
    }
    if (lid_closed && !lid_closed(lid, 0)) return SUSPEND_CANCELED;
    if (enter_sleep(target, report, lid_closed, lid) < 0) {
        if (errno == EBUSY || errno == EAGAIN || errno == EINTR)
            return SUSPEND_INTERRUPTED;
        return SUSPEND_FAILED;
    }
    if (target != MEMORY) {
        // A successful sysfs write can also mean the kernel rolled back.
        // Only one restore can belong to this serialized transition.
        int valid = hardware_counter(POWER_RESTORES, &restores_after);
        if (valid && restores_after == restores_before + 1) {
            // Firmware counters across a boot are not comparable, even if
            // the new reading happens to be larger than the old one.
            report->hw_max = 0;
            report->idle.mask = 0;
            report->cpu_valid = report->system_valid = 0;
            return RESTORED_FROM_DISK;
        }
        if (target == DISK || !valid || restores_after != restores_before) {
            *report = (struct wake_report){0};
            errno = EIO;
            return SUSPEND_FAILED;
        }
    }
    return WOKE_EARLY;
}

int power_hibernate(void)
{
    int fd = lock_transition();
    if (fd < 0) return -1;
    // Manual, idle and critical-battery requests need the same wakeup_count
    // guard and restore evidence as the final disk save on lid close.
    struct wake_report report = {0};
    int result = suspend_once(DISK, NULL, NULL, &report);
    if (result == RESTORED_FROM_DISK) record_wake(&report, -1, NULL);
    return close_with_result(fd, result == RESTORED_FROM_DISK ? 0 : -1);
}

static int suspend_until(enum sleep_target target, time_t deadline, power_lid_check lid_closed, void *lid,
                         struct wake_report *report)
{
    int timer = timerfd_create(CLOCK_BOOTTIME_ALARM, TFD_NONBLOCK | TFD_CLOEXEC);
    if (timer < 0) return ALARM_UNAVAILABLE;
    // Some RTC drivers round down to a whole second when programming an alarm.
    const struct itimerspec alarm = {
        .it_value = {.tv_sec = deadline, .tv_nsec = 999999999},
    };
    if (timerfd_settime(timer, TFD_TIMER_ABSTIME, &alarm, NULL) < 0) {
        close(timer);
        return ALARM_UNAVAILABLE;
    }
    int result = suspend_once(target, lid_closed, lid, report);
    if (result == WOKE_EARLY && power_uptime() >= deadline)
        result = WOKE_AT_DEADLINE;
    return close_with_result(timer, result);
}

struct lid_report {
    time_t start;
    int64_t initial_sleep;
    struct energy_sample initial;
    unsigned wakes;
    unsigned ac_rechecks;
    unsigned early_wakes;
    unsigned requests[DISK + 1];
    unsigned budget_mwh;
    const char *budget_state;
    char last_transition[512];
    char boot[40], pm_failure[160];
    uint64_t failures_before;
    int have_failures;
    char first_early[224];
    const char *disk_reason;
    int save_error;
    struct lid_wake_guard guard;
};

// A normal lid open replaces pm_wakeup_irq. Save the first earlier IRQ while
// it is still available, after allowing the switch and firmware to settle.
// IRQs can be shared. Handler names are evidence, not device attribution.
static void note_closed_wake(struct lid_report *lid, const struct wake_report *wake)
{
    if (lid->early_wakes++) return;
    char irq[32], path[80], actions[96] = "";
    if (power_read("/sys/power/pm_wakeup_irq", irq, sizeof(irq)) ||
        !*irq || !strcmp(irq, "0") || irq[strspn(irq, "0123456789")]) {
        strcpy(irq, "unavailable");
    } else {
        snprintf(path, sizeof(path), "/sys/kernel/irq/%s/actions", irq);
        power_read(path, actions, sizeof(actions));
    }
    snprintf(lid->first_early, sizeof(lid->first_early),
             "uptime %llds, suspended %lld ms, IRQ %s%s%s", (long long)wake->uptime,
             (long long)(wake->duration > 0 ? wake->duration : 0), irq,
             *actions ? ", handlers: " : "", actions);
}

// The transition lock serializes writers. Keep paired reports in RAM only,
// newest first. Never reopen LAST_* to reconstruct a cycle after publication.
#define LID_HISTORY "/run/planux-lid-history.tsv"
enum { HISTORY_ROWS = 32, HISTORY_ROW_SIZE = 1536 };

static void history_field(char *s)
{
    s[strcspn(s, "\n\r")] = 0;
    for (; *s; ++s) if ((unsigned char)*s < 32 || (unsigned char)*s > 126) *s = '?';
}

static void publish_devices(struct device_log *log, struct lid_report *lid, const char *phase)
{
    char header[DEVICE_HEADER];
    history_field(lid->first_early);
    history_field(lid->last_transition);
    int len = snprintf(header, sizeof(header),
        "v1 start=%lld end=%lld %s wakes=%u baseline=%u skipped=%u\nfirst-early: %s\nlast: %s\n",
        (long long)lid->start, (long long)power_uptime(), phase, lid->wakes,
        log->count, log->skipped, *lid->first_early ? lid->first_early : "none",
        *lid->last_transition ? lid->last_transition : "none");
    if (len <= 0 || len >= (int)sizeof(header)) return;
    char *start = log->text + DEVICE_HEADER - len;
    memcpy(start, header, len);
    record_status(POWER_LID_DEVICES, POWER_LID_DEVICES ".new", start);
}

// Sample twice per cycle, not on every timer wake. Linux retains last_failed_*
// across successes; even when fail advances these are independent hints.
#define PM_STATS "/sys/power/suspend_stats/"
static void lid_pm_failure(struct lid_report *lid)
{
    uint64_t after;
    if (!lid->have_failures || !hardware_counter(PM_STATS "fail", &after) ||
        after <= lid->failures_before) return;
    char step[32] = "", dev[48] = "", code[16] = "";
    power_read(PM_STATS "last_failed_step", step, sizeof(step));
    power_read(PM_STATS "last_failed_dev", dev, sizeof(dev));
    power_read(PM_STATS "last_failed_errno", code, sizeof(code));
    snprintf(lid->pm_failure, sizeof(lid->pm_failure),
             ", PM fail +%llu (last step=%s dev=%s errno=%s)",
             (unsigned long long)(after - lid->failures_before),
             *step ? step : "?", *dev ? dev : "?", *code ? code : "?");
    history_field(lid->pm_failure);
}

unsigned power_lid_zero_mw(void)
{
    return sleep_setting("planux.lid_zero_mw=", 0, 10000, 0);
}

unsigned power_lid_usb_mode(void)
{
    return sleep_setting("planux.lid_usb=", 0, 2, 0);
}

static void publish_lid_usb(const struct lid_report *lid, unsigned mode, const char *phase)
{
    const struct lid_wake_guard *g = &lid->guard;
    char rows[2048];
    size_t used = snprintf(rows, sizeof(rows), "v1 start=%lld mode=%s phase=%s mice=%u reason=%s\n",
                           (long long)lid->start, mode == 1 ? "audit" : "apply", phase, g->usb_count,
                           g->usb_skip ? g->usb_skip : g->usb_count ? "checked" : "no-held-mouse");
    for (size_t i = 0; i < sizeof(g->usb) / sizeof(g->usb[0]); ++i) {
        if (!g->usb[i].action) continue;
        int n = snprintf(rows + used, sizeof(rows) - used, "%s before=%s action=%s restore=%s\n",
                         g->usb[i].port, g->usb[i].before, g->usb[i].action,
                         g->usb[i].restore ? g->usb[i].restore : "none");
        if (n < 0 || (size_t)n >= sizeof(rows) - used) return;
        used += n;
    }
    record_status(POWER_LID_USB, POWER_LID_USB ".new", rows);
}

int power_lid_devices_enabled(void)
{
    return sleep_setting("planux.lid_devices=", 0, 1, 0);
}

int power_lid_trace_enabled(void)
{
    return sleep_setting("planux.lid_trace=", 0, 1, 0);
}

const char *power_trace_phase(const char *row)
{
    if (strncmp(row, "v1 ", 3)) return NULL;
    const char *id = row + 3;
    if (strspn(id, "0123456789abcdef-") != 36 || id[36] != ' ') return NULL;
    return id + 37;
}

// Opt-in: one durable intent before the cycle and one final disposition.
// No storage writes between closed-lid retries. A missing end is not proof
// of a kernel crash (daemon exit, full disk and power loss look alike).
static int lid_checkpoint(const struct lid_report *lid, const char *phase, int error)
{
    char row[384], previous[384];
    int len = snprintf(row, sizeof(row),
                       "v1 %s %s start=%lld errno=%d fallback=%d requests=%u/%u/%u%s\n",
                       lid->boot, phase, (long long)lid->start, error, lid->save_error,
                       lid->requests[MEMORY], lid->requests[HYBRID], lid->requests[DISK],
                       lid->pm_failure);
    if (len <= 0 || len >= (int)sizeof(row)) return -1;
    int dir = open("/var/log", O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
    if (dir < 0) return -1;
    struct stat st;
    int rc = -1, archive = 0;
    if (fstat(dir, &st) || st.st_uid != geteuid() || (st.st_mode & 0022)) goto out;
    if (!strcmp(phase, "pending")) {
        if (!power_read(POWER_LID_TRACE, previous, sizeof(previous))) {
            const char *old = power_trace_phase(previous);
            archive = old && !strncmp(old, "pending ", 8);
        } else if (errno != ENOENT) goto out;
    }
    const char *tmp = POWER_LID_TRACE ".new";
    if (unlink(tmp) && errno != ENOENT) goto out;
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0) goto out;
    int ok = write(fd, row, len) == len && !fsync(fd);
    if (close(fd) || !ok || (archive && rename(POWER_LID_TRACE, POWER_LID_INCOMPLETE)) ||
        rename(tmp, POWER_LID_TRACE)) {
        unlink(tmp);
        goto out;
    }
    rc = fsync(dir);
out:
    close(dir);
    return rc;
}

static void begin_lid_trace(struct lid_report *lid)
{
    if (!power_lid_trace_enabled()) return;
    if (power_read(POWER_BOOT_ID, lid->boot, sizeof(lid->boot)) || strlen(lid->boot) != 36 ||
        strspn(lid->boot, "0123456789abcdef-") != 36 || lid_checkpoint(lid, "pending", 0)) {
        lid->boot[0] = 0;
        fputs("Planux: lid trace start not confirmed\n", stderr);
    }
}

static void record_history(const struct lid_report *lid, char *status, int error)
{
    char wake[512], early[224];
    strcpy(wake, lid->last_transition);
    strcpy(early, lid->first_early);
    history_field(status);
    history_field(wake);
    history_field(early);
    char *rows = malloc(HISTORY_ROWS * HISTORY_ROW_SIZE + 1);
    if (!rows) return;
    int n = snprintf(rows, HISTORY_ROW_SIZE,
                     "v1\t%lld\t%d\t%d\t%u\t%s\t%u\t%u\t%u\t%u\t%s\t%s\t%s\n",
                     (long long)lid->start, error, lid->save_error, lid->budget_mwh,
                     lid->budget_state, lid->early_wakes, lid->requests[MEMORY],
                     lid->requests[HYBRID], lid->requests[DISK], status, wake, early);
    if (n > 0 && n < HISTORY_ROW_SIZE) {
        int fd = open(LID_HISTORY, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
        if (fd >= 0) {
            ssize_t bytes = read(fd, rows + n, (HISTORY_ROWS - 1) * HISTORY_ROW_SIZE);
            close(fd);
            if (bytes < 0) { free(rows); return; }
            int count = 1, end = n + (int)bytes;
            for (int i = n; i < end && count < HISTORY_ROWS; ++i) {
                if (rows[i] == '\n') { n = i + 1; count++; }
            }
        } else if (errno != ENOENT) { free(rows); return; }
        rows[n] = 0;
        record_status(LID_HISTORY, LID_HISTORY ".new", rows);
    }
    free(rows);
}

static void finish_lid(const struct lid_report *lid, const char *stage, int error)
{
    char line[512], filtered[40], failed[40], restore[40];
    // Keep the last incident across clean re-suspends and daemon retries.
    // Publish only after the compositor has been released.
    if (lid->early_wakes) {
        snprintf(line, sizeof(line), "early wakes %u, first at %s\n",
                 lid->early_wakes, lid->first_early);
        record_status(LAST_CLOSED_WAKE, LAST_CLOSED_WAKE ".new", line);
    }
    const struct lid_wake_guard *guard = &lid->guard;
    wake_names(guard->filtered, filtered);
    wake_names(guard->failed, failed);
    wake_names(guard->restore_failed, restore);
    snprintf(line, sizeof(line), "%s%s%s%s%s%s%s%s%s%s%s%s", stage, lid->pm_failure,
             lid->disk_reason ? ", disk trigger: " : "", lid->disk_reason ? lid->disk_reason : "",
             lid->save_error ? ", RAM fallback after: " : "", lid->save_error ? strerror(lid->save_error) : "",
             guard->filtered ? ", wake filtered: " : "", guard->filtered ? filtered : "",
             guard->failed ? ", filter failed: " : "", guard->failed ? failed : "",
             guard->restore_failed ? ", restore failed: " : "", guard->restore_failed ? restore : "");
    char status[512];
    publish_lid(line, error, status);
    int saved = errno;
    record_history(lid, status, error);
    errno = saved;
}

static void lid_resumed(int restored, const struct lid_report *lid)
{
    char message[224], drain[96] = "", checks[40] = "";
    time_t elapsed = power_uptime() - lid->start;
    int64_t duration = suspended_ms() - lid->initial_sleep;
    const struct energy_sample *initial = &lid->initial;
    if (initial->source[0]) {
        struct energy_sample final = {0};
        read_battery(&final);
        const int same_pack = !strcmp(final.source, initial->source);
        if (same_pack && final.uwh > 0 && final.uwh < initial->uwh) {
            long drop = initial->uwh - final.uwh;
            // Two readings cover entry and resume too. Avoid extrapolating
            // short samples, disk restores, multiple wake cycles or a delta
            // too small to report even one milliwatt.
            if (!restored && lid->wakes == 1 && duration >= 600000 && elapsed >= 600 &&
                drop * 3.6 >= elapsed)
                snprintf(drain, sizeof(drain), ", battery drop %ld uWh (~%.0f mW over lid interval)",
                         drop, drop * 3.6 / elapsed);
            else
                snprintf(drain, sizeof(drain), ", battery drop %ld uWh", drop);
        } else if (same_pack && initial->uwh > 0 && final.uwh == initial->uwh) {
            // Some firmware holds energy_now at full even after unplugging.
            // An unchanged gauge does not measure zero power.
            snprintf(drain, sizeof(drain), ", battery gauge unchanged at %ld uWh, no estimate",
                     initial->uwh);
        } else if (same_pack) {
            snprintf(drain, sizeof(drain), ", inconsistent battery readings, no estimate");
        }
    }
    if (lid->ac_rechecks)
        snprintf(checks, sizeof(checks), ", AC rechecks %u", lid->ac_rechecks);
    snprintf(message, sizeof(message), "%s, wakes %u, elapsed %lld s, suspended %lld ms%s%s",
             restored ? "restored from disk" : "resumed", lid->wakes, (long long)elapsed,
             (long long)(duration > 0 ? duration : 0), checks, drain);
    finish_lid(lid, message, 0);
}

// The gauge baseline belongs to the whole lid interval. Use it only for
// a single clean attempt, never across retries or a disk restore.
static double zero_residency_drain(const struct wake_report *wake, const struct lid_report *cycle,
                                const struct energy_sample *sample, unsigned limit)
{
    time_t elapsed = power_uptime() - cycle->start;
    uint64_t hw, system;
    if (elapsed < 600 || !sample->source[0] || strcmp(sample->source, cycle->initial.source) ||
        sample->uwh >= cycle->initial.uwh || !wake->system_valid || !wake->hw_max ||
        (uint64_t)wake->duration > wake->hw_max / 1000) return 0;
    double mw = (cycle->initial.uwh - sample->uwh) * 3.6 / elapsed;
    if (mw <= limit || !hardware_counter("/sys/power/suspend_stats/total_hw_sleep", &hw) ||
        hw != wake->hw_before || !hardware_counter(POWER_LPIT_SYSTEM, &system) ||
        system != wake->system_before) return 0;
    return mw;
}

int power_suspend_later(power_lid_check lid_closed, void *lid)
{
    return power_suspend_by(lid_closed, lid, 0, 0);
}

// On this machine the final power-off has stalled after a timed save.
// Firmware S4 also rolled back and wedged the NVIDIA desktop. Only defer
// automatic lid saves while a system pack is actually supported by AC.
static int powered_lid(int eligible, struct battery battery)
{
    return eligible && battery.present && battery.external_power && !battery.discharging;
}

int power_suspend_by(power_lid_check lid_closed, void *lid, time_t deadline, time_t ac_check)
{
    struct lid_progress progress = {0};
    return power_suspend_tracked(lid_closed, lid, deadline, ac_check, &progress);
}

int power_suspend_tracked(power_lid_check lid_closed, void *lid, time_t deadline,
                          time_t ac_check, struct lid_progress *progress)
{
    progress->long_sleep = 0;
    int fd = lock_transition();
    if (fd < 0) {
        if (lid_closed) power_lid_status("sleep transition unavailable", errno);
        return -1;
    }
    if (lid_closed) power_lid_status("closed, preparing to sleep", 0);
    int result = 0;
    struct device_log *devices = NULL;
    struct lid_report cycle = {.start = power_uptime(), .initial_sleep = suspended_ms()};
    unsigned usb_mode = lid_closed ? power_lid_usb_mode() : 0;
    cycle.guard.usb_mode = usb_mode;
    if (!deadline) deadline = cycle.start + power_delay();
    if (!ac_check || ac_check > deadline) ac_check = deadline;
    int can_save = power_can_hibernate(), rapid_wakes = 0;
    int nvidia = can_save && power_fx507vv_nvidia();
    int nvidia_lid = lid_closed && nvidia;
    int deferred = nvidia && (!lid_closed || power_nvidia_hybrid_blocker());
    enum sleep_target initial = can_save && !deferred ? HYBRID : MEMORY;
    struct battery battery = read_battery(lid_closed ? &cycle.initial : NULL);
    cycle.budget_mwh = lid_closed ? power_lid_budget_mwh() : 0;
    cycle.budget_state = !cycle.budget_mwh ? "off" : !can_save ? "no_disk" :
                         !cycle.initial.source[0] ? "no_baseline" : "armed";
    unsigned int budget = can_save && cycle.initial.source[0] ? cycle.budget_mwh : 0;
    long previous_uwh = cycle.initial.uwh;
    unsigned zero_limit = can_save && cycle.initial.source[0] ? power_lid_zero_mw() : 0;
    char zero_reason[80];
    int spent = 0;
    struct wake_report report = {0};
    if (lid_closed) {
        begin_lid_trace(&cycle);
        cycle.have_failures = hardware_counter(PM_STATS "fail", &cycle.failures_before);
    }
    while (!lid_closed || lid_closed(lid, 0)) {
        time_t now = power_uptime();
        int reserve = lid_closed ? battery.lid_reserve : battery.critical;
        int keep_memory = powered_lid(nvidia_lid, battery);
        if (keep_memory) progress->saw_ac = 1;
        // A closed laptop being unplugged may be going into a bag. The
        // powered state survives a stale lock receipt, not a physical open.
        if (nvidia_lid && progress->saw_ac && battery.present && battery.discharging &&
            !battery.external_power && !reserve && now < deadline) {
            deadline = now;
            cycle.disk_reason = "AC removed while closed";
        }
        if (keep_memory && now >= ac_check) {
            // Do not move the battery deadline. An unplug after that deadline
            // must save on the very next wake, including an early one.
            ac_check = now + AC_RECHECK_SECONDS;
            cycle.ac_rechecks++;
        }
        int disk = can_save && !keep_memory && (now >= deadline || reserve || spent);
        if (disk && spent && !reserve && now < deadline && !cycle.disk_reason)
            cycle.disk_reason = "lid energy budget";
        if (disk && !cycle.disk_reason) cycle.disk_reason = reserve ? "battery reserve" : "deadline";
        // Suppress the first accidental wake too. Re-evaluate before each
        // retry because power, displays and attached devices may have changed.
        if (disk) {
            if (cycle.guard.usb_mode) cycle.guard.usb_skip = "disk";
            release_lid_wake(&cycle.guard);
        }
        else if (lid_closed && lease_valid()) prepare_lid_wake(&cycle.guard, battery);
        // No new runtime PM writes on retries or newly attached devices.
        cycle.guard.usb_mode = 0;
        if (lid_closed && !cycle.requests[MEMORY] && !cycle.requests[HYBRID] &&
            !cycle.requests[DISK] && power_lid_devices_enabled())
            devices = device_begin();
        time_t wake = battery_alarm(battery, now, keep_memory ? ac_check : deadline);
        // Logical requests include cancellations before the kernel write.
        cycle.requests[disk ? DISK : initial]++;
        int slept = disk ? suspend_once(DISK, lid_closed, lid, &report) :
                    can_save ? suspend_until(initial, wake, lid_closed, lid, &report) :
                               suspend_once(MEMORY, lid_closed, lid, &report);
        if (slept == ALARM_UNAVAILABLE) {
            // Without a timer we cannot notice a later loss of AC reliably.
            // Only a hybrid snapshot protects RAM in that case.
            if (keep_memory && initial == MEMORY) {
                result = -1;
                break;
            }
            // A deferred snapshot without a timer would have no protection
            // if the charger were disconnected. Never retry via hybrid here.
            if (initial == MEMORY ||
                (lid_closed && battery.discharging && !battery.external_power)) {
                deadline = now;
                cycle.disk_reason = "wake timer unavailable";
                continue;
            }
            slept = suspend_once(initial, lid_closed, lid, &report);
        }
        int ram_fallback = 0;
        if (slept == SUSPEND_FAILED && lid_closed && errno != ECANCELED &&
            (disk || (nvidia_lid && initial == HYBRID))) {
            cycle.save_error = errno ? errno : EIO;
            if (!lid_closed(lid, LID_SETTLE_MS)) break;
            if (!lease_valid()) {
                result = -1;
                break;
            }
            battery = power_battery();
            if (!battery.discharging || battery.external_power) {
                cycle.initial.source[0] = 0;
                if (budget) cycle.budget_state = "power_changed";
                spent = budget = 0;
            }
            if (!disk) {
                // Do not keep writing a failed snapshot on every wake. Retain
                // the battery deadline and re-arm wakeup_count for RAM sleep.
                initial = MEMORY;
                continue;
            }
            // A failed final save gets a short retry interval asleep.
            prepare_lid_wake(&cycle.guard, battery);
            deadline = power_uptime();
            disk = 0;
            ram_fallback = 1;
            cycle.requests[MEMORY]++;
            slept = suspend_until(MEMORY, deadline + DISK_RETRY_SECONDS, lid_closed, lid, &report);
            if (slept == ALARM_UNAVAILABLE)
                slept = suspend_once(MEMORY, lid_closed, lid, &report);
        }
        if (slept == RESTORED_FROM_DISK) {
            result = 1;
            cycle.wakes++;
            break;
        }
        if (slept == SUSPEND_CANCELED) break;
        int error = errno;
        if (slept == WOKE_AT_DEADLINE || slept == WOKE_EARLY) cycle.wakes++;
        // Include timed wakes and the last rapid wake before disk sleep.
        // The callback returns immediately for an already open lid.
        int fallback = slept == SUSPEND_FAILED && !disk && !ram_fallback && !keep_memory &&
                       can_save && lid_closed &&
                       error != ECANCELED;
        int settle = slept == SUSPEND_FAILED && !fallback ? 0 : LID_SETTLE_MS;
        // A long suspend may resume the input device after the alarm or
        // power controller. An open event ends this wait immediately.
        if ((slept == WOKE_EARLY || slept == WOKE_AT_DEADLINE) && report.duration >= 30000) {
            progress->long_sleep = 1;
            settle = LID_LONG_WAKE_MS;
        }
        if (lid_closed && !lid_closed(lid, settle)) break;
        if (lid_closed && slept == WOKE_EARLY) {
            note_closed_wake(&cycle, &report);
            if (devices && cycle.early_wakes == 1) device_delta(devices, "early");
        }
        if (slept == WOKE_AT_DEADLINE || (lid_closed && !disk &&
            (slept == WOKE_EARLY || slept == SUSPEND_INTERRUPTED))) {
            // Reuse existing wakes. Never wake just to poll the gauge, or
            // carry a budget across a charger change or missing reading.
            struct energy_sample sample;
            int check_zero = zero_limit && !disk && slept == WOKE_EARLY &&
                             report.duration >= 600000 && cycle.wakes == 1 &&
                             cycle.requests[MEMORY] + cycle.requests[HYBRID] == 1 &&
                             !cycle.requests[DISK] && !cycle.save_error && !cycle.disk_reason;
            battery = read_battery(budget || check_zero ? &sample : NULL);
            if (!battery.discharging || battery.external_power) cycle.initial.source[0] = 0;
            if (budget) {
                if (!sample.source[0] || strcmp(sample.source, cycle.initial.source) ||
                    sample.uwh > previous_uwh) {
                    cycle.budget_state = !battery.discharging || battery.external_power ?
                                         "power_changed" : "invalid_gauge";
                    cycle.initial.source[0] = 0;
                    spent = budget = 0;
                } else {
                    previous_uwh = sample.uwh;
                    if (cycle.wakes && cycle.initial.uwh - sample.uwh >= budget * 1000L) {
                        cycle.budget_state = "reached";
                        spent = 1;
                    }
                }
            }
            if (check_zero && !spent && !battery.lid_reserve && power_uptime() < deadline) {
                double mw = zero_residency_drain(&report, &cycle, &sample, zero_limit);
                if (mw) {
                    snprintf(zero_reason, sizeof(zero_reason),
                             "zero HW/LPIT system, ~%.1f mW (limit %u)", mw, zero_limit);
                    cycle.disk_reason = zero_reason;
                    deadline = power_uptime();
                }
            }
        }
        if (slept == WOKE_AT_DEADLINE) {
            rapid_wakes = 0;
            continue;
        }
        if (lid_closed && !disk && (slept == WOKE_EARLY || slept == SUSPEND_INTERRUPTED)) {
            if (slept == WOKE_EARLY && report.duration >= 3000)
                rapid_wakes = 0;
            else ++rapid_wakes;
            if (rapid_wakes >= 3) {
                if (!can_save || ram_fallback || powered_lid(nvidia_lid, battery)) {
                    // Release the lease and let powerd wait on the actual lid
                    // instead of holding the lock through a long blind sleep.
                    errno = EAGAIN;
                    result = -1;
                    break;
                }
                fprintf(stderr, "Planux: repeated wake events; saving session to disk\n");
                cycle.disk_reason = "repeated wakes";
                deadline = power_uptime();
            }
            continue;
        }
        if (fallback) {
            fprintf(stderr, "Planux: suspend failed; saving session to disk\n");
            cycle.disk_reason = initial == MEMORY ? "memory suspend failed" : "hybrid sleep failed";
            deadline = power_uptime();
            continue;
        }
        if (slept == SUSPEND_FAILED || slept == SUSPEND_INTERRUPTED) {
            errno = error;
            result = -1;
        }
        break;
    }
    int error = errno;
    // Only the final wake/cancel may release the lease. Let the compositor
    // re-verify its lock frame while we query the EC and write diagnostics.
    // The owner in powerd still closes the descriptor on return.
    int64_t notified_us = -1;
    if (lid_closed && sleep_lease_fd >= 0 && !shutdown(sleep_lease_fd, SHUT_RDWR) && result >= 0)
        notified_us = awake_us();
    release_lid_wake(&cycle.guard);
    if (cycle.guard.restore_failed)
        fprintf(stderr, "Planux: unable to restore one or more lid wake settings\n");
    record_wake(&report, notified_us, cycle.last_transition);
    if (lid_closed) {
        lid_pm_failure(&cycle);
        if (result < 0) {
            const char *reason = rapid_wakes >= 3 ? "repeated rapid wakes or interruptions" :
                                 error == ECANCELED ? "lock confirmation lost" : "sleep failed";
            finish_lid(&cycle, reason, error);
        } else if (cycle.wakes) {
            lid_resumed(result > 0, &cycle);
        } else {
            finish_lid(&cycle, "sleep canceled", 0);
        }
        const char *phase = result < 0 ? "failed" : result > 0 ? "disk-restored" :
                            cycle.wakes ? "resumed" : "canceled";
        if (usb_mode) publish_lid_usb(&cycle, usb_mode, phase);
        if (devices) {
            if (cycle.wakes && !result) device_delta(devices, "cycle");
            publish_devices(devices, &cycle, phase);
            free(devices);
        }
        if (*cycle.boot && lid_checkpoint(&cycle, phase, result < 0 ? error : 0))
            fputs("Planux: lid trace completion not confirmed\n", stderr);
    }
    errno = error;
    return close_with_result(fd, result);
}
