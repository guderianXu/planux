#include "power.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/swap.h>
#include <sys/sysmacros.h>
#include <sys/timerfd.h>
#include <unistd.h>

#define POWER_STATE "/sys/power/state"
#define POWER_DISK "/sys/power/disk"
#define POWER_RESTORES "/sys/power/hibernate_restore_count"
#define BATTERY_CHECK_SECONDS 300
#define CRITICAL_PERCENT 8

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

static dev_t resume_device(void)
{
    unsigned int major_id, minor_id;
    char value[40];
    if (power_read("/sys/power/resume", value, sizeof(value)) < 0 ||
        sscanf(value, "%u:%u", &major_id, &minor_id) != 2)
        return 0;
    if (power_read("/sys/power/resume_offset", value, sizeof(value)) < 0 ||
        strcmp(value, "0") != 0)
        return 0;
    return makedev(major_id, minor_id);
}

int power_can_hibernate(void)
{
    dev_t device = resume_device();
    if (!device) return 0;
    FILE *swaps = fopen("/proc/swaps", "r");
    if (!swaps) return 0;
    char line[512], path[256], type[16];
    int found = 0;
    while (fgets(line, sizeof(line), swaps)) {
        struct stat st;
        if (sscanf(line, "%255s %15s", path, type) == 2 &&
            strcmp(type, "partition") == 0 && stat(path, &st) == 0 &&
            S_ISBLK(st.st_mode) && st.st_rdev == device) {
            found = 1;
            break;
        }
    }
    fclose(swaps);
    return found;
}

void power_enable_swap(void)
{
    dev_t device = resume_device();
    if (!device || power_can_hibernate()) return;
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

struct battery power_battery(void)
{
    struct battery battery = {0};
    glob_t supplies = {0};
    if (glob("/sys/class/power_supply/*", 0, NULL, &supplies) == 0) {
        int all_low = 1;
        for (size_t i = 0; i < supplies.gl_pathc; i++) {
            const char *path = supplies.gl_pathv[i];
            char value[64];
            if (supply_value(path, "type", value, sizeof(value)) < 0 ||
                strcmp(value, "Battery") != 0)
                continue;
            if (supply_value(path, "scope", value, sizeof(value)) == 0 &&
                strcmp(value, "Device") == 0)
                continue;
            if (supply_value(path, "present", value, sizeof(value)) == 0 &&
                strcmp(value, "0") == 0)
                continue;
            battery.present = 1;
            if (supply_value(path, "status", value, sizeof(value)) == 0 &&
                strcmp(value, "Discharging") == 0)
                battery.discharging = 1;
            if (supply_value(path, "capacity", value, sizeof(value)) < 0) {
                all_low = 0;
                continue;
            }
            char *end;
            long capacity = strtol(value, &end, 10);
            if (end == value || *end || capacity < 0 || capacity > CRITICAL_PERCENT)
                all_low = 0;
        }
        battery.critical = battery.discharging && all_low;
    }
    globfree(&supplies);
    return battery;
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

static int write_sleep_state(const char *state)
{
    if (sleep_lease_fd >= 0) {
        struct pollfd lease = {.fd = sleep_lease_fd, .events = POLLIN};
        // Any data or disconnect after the acknowledgment invalidates the lease.
        int ready = poll(&lease, 1, 0);
        if (ready != 0) {
            if (ready > 0) errno = ECANCELED;
            return -1;
        }
    }
    time_t started = power_uptime();
    int result = power_write(POWER_STATE, state);
    if (result == 0) {
        char irq[32] = "unavailable";
        power_read("/sys/power/pm_wakeup_irq", irq, sizeof(irq));
        int fd = open("/run/planux-last-wake.new",
                      O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
        if (fd >= 0) {
            int written = dprintf(fd, "%s after %lld seconds, IRQ %s\n",
                                  state[0] == 'm' ? "memory sleep" : "disk sleep",
                                  (long long)(power_uptime() - started), irq);
            if (close(fd) == 0 && written >= 0)
                rename("/run/planux-last-wake.new", "/run/planux-last-wake");
        }
    }
    return result;
}

static int hibernate(const char *mode)
{
    if (!power_can_hibernate()) {
        errno = ENODEV;
        return -1;
    }
    if (power_write(POWER_DISK, mode) < 0) return -1;
    return write_sleep_state("disk\n");
}

int power_suspend(void)
{
    int fd = lock_transition();
    if (fd < 0) return -1;
    int result = power_can_hibernate() ? hibernate("suspend\n") :
                                         write_sleep_state("mem\n");
    return close_with_result(fd, result);
}

int power_hibernate(void)
{
    int fd = lock_transition();
    if (fd < 0) return -1;
    return close_with_result(fd, hibernate("shutdown\n"));
}

static int suspend_once(int save_first, int (*lid_closed)(void *), void *lid)
{
    char restores_before[32], restores_after[32];
    if (save_first && power_read(POWER_RESTORES, restores_before,
                                 sizeof(restores_before)) < 0)
        return SUSPEND_FAILED;
    char count[32];
    // Abort this attempt if a new wake event arrives after checking the lid.
    int have_count = power_read("/sys/power/wakeup_count", count, sizeof(count)) == 0;
    if (lid_closed && !lid_closed(lid)) return SUSPEND_CANCELED;
    if (have_count && power_write("/sys/power/wakeup_count", count) < 0) {
        if (errno == EINVAL || errno == EBUSY || errno == EAGAIN || errno == EINTR)
            return SUSPEND_INTERRUPTED;
        return SUSPEND_FAILED;
    }
    int result = save_first ? hibernate("suspend\n") :
                              write_sleep_state("mem\n");
    if (result < 0) {
        if (errno == EBUSY || errno == EAGAIN || errno == EINTR)
            return SUSPEND_INTERRUPTED;
        return SUSPEND_FAILED;
    }
    if (save_first && power_read(POWER_RESTORES, restores_after,
                                 sizeof(restores_after)) == 0 &&
        strcmp(restores_before, restores_after) != 0)
        return RESTORED_FROM_DISK;
    return WOKE_EARLY;
}

static int suspend_until(time_t deadline, int (*lid_closed)(void *), void *lid)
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
    int result = suspend_once(1, lid_closed, lid);
    if (result == WOKE_EARLY && power_uptime() >= deadline)
        result = WOKE_AT_DEADLINE;
    return close_with_result(timer, result);
}

int power_suspend_later(int (*lid_closed)(void *), void *lid)
{
    int fd = lock_transition();
    if (fd < 0) return -1;
    int result = 0;
    time_t deadline = power_uptime() + power_delay();
    int can_save = power_can_hibernate(), rapid_wakes = 0;

    while (!lid_closed || lid_closed(lid)) {
        struct battery battery = power_battery();
        time_t now = power_uptime();
        if (can_save && (now >= deadline || battery.critical)) {
            if (!lid_closed || lid_closed(lid))
                result = hibernate("shutdown\n") < 0 ? -1 : 1;
            break;
        }
        time_t wake = deadline;
        if (battery.present && now + BATTERY_CHECK_SECONDS < wake)
            wake = now + BATTERY_CHECK_SECONDS;
        int slept = can_save ? suspend_until(wake, lid_closed, lid) :
                              suspend_once(0, lid_closed, lid);
        if (slept == ALARM_UNAVAILABLE) {
            // Keep the disk snapshot even if the system cannot wake on a timer.
            slept = suspend_once(1, lid_closed, lid);
        }
        if (slept == RESTORED_FROM_DISK) {
            result = 1;
            break;
        }
        if (slept == WOKE_AT_DEADLINE) {
            rapid_wakes = 0;
            continue;
        }
        if (lid_closed && lid_closed(lid) &&
            (slept == WOKE_EARLY || slept == SUSPEND_INTERRUPTED)) {
            // Avoid repeatedly sleeping and immediately waking with the lid closed.
            if (slept == WOKE_EARLY && power_uptime() - now >= 3)
                rapid_wakes = 0;
            else if (rapid_wakes < 3)
                rapid_wakes++;
            if (rapid_wakes >= 3 && can_save) {
                fprintf(stderr, "Planux: repeated wake events; saving session to disk\n");
                deadline = power_uptime();
            } else {
                sleep(rapid_wakes >= 3 ? 10 : 1);
            }
            continue;
        }
        if (slept == SUSPEND_FAILED && can_save && lid_closed && lid_closed(lid)) {
            fprintf(stderr, "Planux: suspend failed; saving session to disk\n");
            result = hibernate("shutdown\n") < 0 ? -1 : 1;
        } else if (slept == SUSPEND_FAILED || slept == SUSPEND_INTERRUPTED) {
            result = -1;
        }
        break;
    }
    return close_with_result(fd, result);
}
