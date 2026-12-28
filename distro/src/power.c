#include "power.h"
#include "hibernate.h"
#include "lid-wake.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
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
            // Read energy only at the boundaries of a lid sleep. Multiple
            // packs, AC operation and missing gauges give no useful delta.
            if (energy && battery.present) energy->source[0] = '\0';
            else if (energy && battery.discharging && strlen(path) < sizeof(energy->source) &&
                     !supply_value(path, "energy_now", value, sizeof(value))) {
                char *end;
                errno = 0;
                energy->uwh = strtol(value, &end, 10);
                if (!errno && *value && !*end && energy->uwh >= 0)
                    strcpy(energy->source, path);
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

unsigned int power_delay(void)
{
    const char key[] = "planux.hibernate_after=";
    char cmdline[4096], *save;
    if (power_read("/proc/cmdline", cmdline, sizeof(cmdline)) == 0) {
        for (char *arg = strtok_r(cmdline, " ", &save); arg;
             arg = strtok_r(NULL, " ", &save)) {
            if (strncmp(arg, key, sizeof(key) - 1) != 0) continue;
            const char *number = arg + sizeof(key) - 1;
            char *end;
            unsigned long seconds = strtoul(number, &end, 10);
            if (end != number && !*end && seconds >= 5 && seconds <= 86400)
                return (unsigned int)seconds;
        }
    }
    return 7200;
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

void power_lid_status(const char *stage, int error)
{
    int saved = errno;
    char line[512];
    snprintf(line, sizeof(line), "uptime %llds: %s%s%s\n", (long long)power_uptime(),
             stage, error ? ": " : "", error ? strerror(error) : "");
    record_status(LAST_LID, LAST_LID ".new", line);
    errno = saved;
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

static void record_wake(const struct wake_report *wake, int64_t notified_us)
{
    if (!wake->kind) return;
    char irq[32] = "", line[512], dispatch[64] = "", hardware[80] = "";
    char cpu[56] = "", system[56] = "";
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
    snprintf(line, sizeof(line), "uptime %llds: %s%s%s, suspended %lld ms, IRQ %s, entry+resume %lld ms%s%s%s%s\n",
             (long long)wake->uptime, wake->kind, wake->modes[0] ? " " : "", wake->modes,
             (long long)(wake->duration > 0 ? wake->duration : 0), irq[0] ? irq : "unavailable",
             (long long)(wake->active_us / 1000), dispatch, hardware, cpu, system);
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
    if (target == MEMORY && strstr(wake.modes, "[s2idle]")) {
        if (hardware_counter("/sys/power/suspend_stats/total_hw_sleep", &wake.hw_before))
            hardware_counter("/sys/power/suspend_stats/max_hw_sleep", &wake.hw_max);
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
        else record_wake(&wake, -1);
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
        if (valid && restores_after == restores_before + 1)
            return RESTORED_FROM_DISK;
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
    if (result == RESTORED_FROM_DISK) record_wake(&report, -1);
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

static void finish_lid(const struct lid_report *lid, const char *stage, int error)
{
    char line[384], filtered[40], failed[40], restore[40];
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
    snprintf(line, sizeof(line), "%s%s%s%s%s%s%s%s%s%s%s", stage,
             lid->disk_reason ? ", disk trigger: " : "", lid->disk_reason ? lid->disk_reason : "",
             lid->save_error ? ", RAM fallback after: " : "", lid->save_error ? strerror(lid->save_error) : "",
             guard->filtered ? ", wake filtered: " : "", guard->filtered ? filtered : "",
             guard->failed ? ", filter failed: " : "", guard->failed ? failed : "",
             guard->restore_failed ? ", restore failed: " : "", guard->restore_failed ? restore : "");
    power_lid_status(line, error);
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
    int fd = lock_transition();
    if (fd < 0) {
        if (lid_closed) power_lid_status("sleep transition unavailable", errno);
        return -1;
    }
    if (lid_closed) power_lid_status("closed, preparing to sleep", 0);
    int result = 0;
    struct lid_report cycle = {.start = power_uptime(), .initial_sleep = suspended_ms()};
    if (!deadline) deadline = cycle.start + power_delay();
    if (!ac_check || ac_check > deadline) ac_check = deadline;
    int can_save = power_can_hibernate(), rapid_wakes = 0;
    int nvidia = can_save && power_fx507vv_nvidia();
    int nvidia_lid = lid_closed && nvidia;
    int deferred = nvidia && (!lid_closed || power_nvidia_hybrid_blocker());
    enum sleep_target initial = can_save && !deferred ? HYBRID : MEMORY;
    struct battery battery = read_battery(lid_closed ? &cycle.initial : NULL);
    struct wake_report report = {0};
    while (!lid_closed || lid_closed(lid, 0)) {
        time_t now = power_uptime();
        int reserve = lid_closed ? battery.lid_reserve : battery.critical;
        int keep_memory = powered_lid(nvidia_lid, battery);
        if (keep_memory && now >= ac_check) {
            // Do not move the battery deadline. An unplug after that deadline
            // must save on the very next wake, including an early one.
            ac_check = now + AC_RECHECK_SECONDS;
            cycle.ac_rechecks++;
        }
        int disk = can_save && !keep_memory && (now >= deadline || reserve);
        if (disk && !cycle.disk_reason) cycle.disk_reason = reserve ? "battery reserve" : "deadline";
        // Suppress the first accidental wake too. Re-evaluate before each
        // retry because power, displays and attached devices may have changed.
        if (disk) release_lid_wake(&cycle.guard);
        else if (lid_closed && lease_valid()) prepare_lid_wake(&cycle.guard, battery);
        time_t wake = battery_alarm(battery, now, keep_memory ? ac_check : deadline);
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
        if ((slept == WOKE_EARLY || slept == WOKE_AT_DEADLINE) && report.duration >= 30000)
            settle = LID_LONG_WAKE_MS;
        if (lid_closed && !lid_closed(lid, settle)) break;
        if (lid_closed && slept == WOKE_EARLY) note_closed_wake(&cycle, &report);
        if (slept == WOKE_AT_DEADLINE || (lid_closed && !disk &&
            (slept == WOKE_EARLY || slept == SUSPEND_INTERRUPTED))) {
            battery = power_battery();
            if (!battery.discharging || battery.external_power) cycle.initial.source[0] = 0;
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
    record_wake(&report, notified_us);
    if (lid_closed) {
        if (result < 0) {
            const char *reason = rapid_wakes >= 3 ? "repeated rapid wakes or interruptions" :
                                 error == ECANCELED ? "lock confirmation lost" : "sleep failed";
            finish_lid(&cycle, reason, error);
        } else if (cycle.wakes) {
            lid_resumed(result > 0, &cycle);
        } else {
            finish_lid(&cycle, "sleep canceled", 0);
        }
    }
    errno = error;
    return close_with_result(fd, result);
}
