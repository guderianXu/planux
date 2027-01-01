// Run the production policy with synthetic clocks, power files and an evdev pipe.
#include "../src/power.c"
#define main powerd_main
#include "../src/powerd.c"
#undef main
#include <assert.h>
#include <stdarg.h>

#define TEST_SOURCE "/sys/class/wakeup/wakeup7/"
#define TEST_OTHER "/sys/class/wakeup/wakeup8/"
#define TEST_GPU "/sys/bus/pci/devices/0000:01:00.0/power/runtime_status"
static int sample_devices, fail_devices;
static int closed, cancel_on_arm, fail_count, interrupt_count, fail_state;
static int cancel_on_mode, interrupt_switch, interrupt_lease, first_alarm_only;
static int no_alarm, restore, open_after, arms, attempts, alarms;
static int skip_restore, ram_alarm;
static int lose_driver_on_arm, fail_mode, revoke_on_mode = -1;
static const char *next_charge, *hw_after, *cpu_after, *system_after;
#define CPU0_TIME "/sys/devices/system/cpu/cpu0/cpuidle/state3/s2idle/time"
static const char *idle_after;
#define HW_TOTAL "/sys/power/suspend_stats/total_hw_sleep"
#define HW_MAX "/sys/power/suspend_stats/max_hw_sleep"
static time_t awake, asleep, duration, alarm_at, first_alarm;
static long awake_nsec;
static int state_fd = -1, mode_fd = -1, count_fd = -1, armed;
static char mode, transitions[16];
static int input[2], input_polls;
static struct lid_watch switch_watch;
static int delayed_open, event_writer, settle_polls, notify_peer = -1, notified;
static int revoke_on_wake = -1;
static int delay_ms, reopen_and_close;
static int check_filter, stop_after, ac_after, unplug_after, reenable_after;
static const char *first_irq;
static int fail_history, trace_test, trace_opens, trace_fail_at;
static const char *pm_fail_after;
static int wake_writes, fail_wake_at, fail_wake_until, fail_readback_at;
static unsigned expected_wake[16];
#define ALL_WAKE (LID_MOUSE | LID_BLUETOOTH | LID_WIFI | LID_ETHERNET)
#define RECEIVER "/sys/bus/usb/devices/3-2"
#define RECEIVER_WAKE RECEIVER "/power/wakeup"
#define MOUSE_WAKE "/sys/bus/usb/devices/3-4/power/wakeup"
#define BT_WAKE "/sys/bus/usb/devices/3-10/power/wakeup"
#define WIFI_WAKE "/sys/class/net/wifi/device/power/wakeup"
#define LAN_WAKE "/sys/class/net/lan/device/power/wakeup"
#define AC_ONLINE "/sys/class/power_supply/ADP0/online"
#define BAT_STATUS "/sys/class/power_supply/BAT0/status"
#define EPP "/sys/devices/system/cpu/cpufreq/policy0/energy_performance_preference"
#define POWER_BUTTON "/sys/bus/acpi/devices/PNP0C0C:00/physical_node/power/wakeup"
#define LID_WAKE "/sys/bus/acpi/devices/PNP0C0D:00/physical_node/power/wakeup"
#define EXTERNAL "/sys/class/drm/card1-DP-2/status"
#define FIRMWARE "/proc/acpi/button/lid/LID0/state"
#define LID_MODE "/sys/module/button/parameters/lid_init_state"
#define NV_BALANCE "/sys/module/nvidia/parameters/pm_hibernate_balanced"
#define NV_PRESERVE "/sys/module/nvidia/parameters/NVreg_PreserveVideoMemoryAllocations"

static const char *local(const char *path)
{
    assert(!strstr(path, "..") && path[1] != '/');
    return path + (*path == '/');
}

#define USB_MOUSE "/sys/bus/usb/devices/3-4"
#define USB_CONTROL USB_MOUSE "/power/control"
static int control_writes, control_fail, control_readback;
int __real_openat(int, const char *, int, ...);
int __wrap_openat(int dir, const char *path, int flags, ...)
{
    assert(*path != '/' && !strstr(path, ".."));
    if (dir != AT_FDCWD && !strcmp(path, "power/control")) {
        if (flags & O_WRONLY) {
            if (++control_writes == control_fail) { errno = EACCES; return -1; }
        } else if (control_readback && control_writes == 1) {
            control_readback = 0;
            errno = EIO;
            return -1;
        }
    } else if (dir != AT_FDCWD && (flags & O_WRONLY)) {
        assert(!strcmp(path, "power/wakeup"));
        ++wake_writes;
        if (wake_writes == fail_wake_at ||
            (wake_writes > fail_wake_at && wake_writes <= fail_wake_until)) {
            errno = EACCES;
            return -1;
        }
    } else if (dir != AT_FDCWD && fail_readback_at && wake_writes == fail_readback_at &&
               !strcmp(path, "power/wakeup")) {
        fail_readback_at = 0;
        errno = EIO;
        return -1;
    }
    return __real_openat(dir, path, flags, 0600);
}

int __wrap_open(const char *path, int flags, ...)
{
    if (notify_peer >= 0 && attempts && (!closed || stopping) &&
        (!strcmp(path, "/sys/power/pm_wakeup_irq") || strstr(path, "/energy_now") ||
         !strcmp(path, LAST_WAKE ".new") || !strcmp(path, LAST_CLOSED_WAKE ".new"))) {
        char byte;
        // The compositor must already be free to verify its lock frame.
        assert(recv(notify_peer, &byte, 1, MSG_DONTWAIT) == 0);
        notified++;
    }
    if (!strcmp(path, POWER_LID_TRACE ".new") && ++trace_opens == trace_fail_at) {
        errno = ENOSPC;
        return -1;
    }
    if (fail_devices && !strcmp(path, POWER_LID_DEVICES ".new")) { errno = ENOSPC; return -1; }
    if (fail_history && !strcmp(path, LID_HISTORY ".new")) { errno = ENOSPC; return -1; }
    if (!strcmp(local(path), "dev/input/event0")) return dup(input[0]);
    if (fail_count && !strcmp(path, "/sys/power/wakeup_count") && !(flags & O_WRONLY)) {
        errno = EIO;
        return -1;
    }
    int fd = openat(AT_FDCWD, local(path), flags, 0600);
    if (flags & O_WRONLY) {
        if (!strcmp(path, POWER_STATE)) state_fd = fd;
        if (!strcmp(path, POWER_DISK)) mode_fd = fd;
        if (!strcmp(path, "/sys/power/wakeup_count")) count_fd = fd;
    }
    return fd;
}

int __wrap_rename(const char *from, const char *to)
{
    return renameat(AT_FDCWD, local(from), AT_FDCWD, local(to));
}

int __wrap_unlink(const char *path) { return unlinkat(AT_FDCWD, local(path), 0); }
FILE *__real_fopen(const char *, const char *);
FILE *__wrap_fopen(const char *path, const char *flags) { return __real_fopen(local(path), flags); }
int __real_glob(const char *, int, int (*)(const char *, int), glob_t *);
int __wrap_glob(const char *pattern, int flags, int (*err)(const char *, int), glob_t *out)
{
    return __real_glob(local(pattern), flags, err, out);
}

int __wrap_stat(const char *path, struct stat *info)
{
    assert(!strcmp(path, "/dev/mock"));
    *info = (struct stat){.st_mode = S_IFBLK, .st_rdev = makedev(8, 9)};
    return 0;
}

static void fixture(const char *file, const char *value)
{
    FILE *f = fopen(file, "w");
    assert(f && fprintf(f, "%s\n", value) > 0 && !fclose(f));
}

static void contains(const char *file, const char *part)
{
    char line[512];
    assert(!power_read(file, line, sizeof(line)) && strstr(line, part));
}

static void assert_sources(unsigned disabled)
{
    contains(RECEIVER_WAKE, disabled & LID_MOUSE ? "disabled" : "enabled");
    contains(MOUSE_WAKE, disabled & LID_MOUSE ? "disabled" : "enabled");
    contains(BT_WAKE, disabled & LID_BLUETOOTH ? "disabled" : "enabled");
    contains(WIFI_WAKE, disabled & LID_WIFI ? "disabled" : "enabled");
    contains(LAN_WAKE, disabled & LID_ETHERNET ? "disabled" : "enabled");
    contains("/sys/bus/usb/devices/3-5/power/wakeup", "enabled"); // keyboard
    contains("/sys/bus/usb/devices/3-6/power/wakeup", "enabled"); // combo
    contains("/sys/bus/usb/devices/3-11/power/wakeup", "enabled"); // hub
    contains("/sys/class/net/other/device/power/wakeup", "enabled");
    contains("/sys/class/net/bridge/device/power/wakeup", "enabled");
}

static void advance_ms(int ms)
{
    awake_nsec += (long)ms * 1000000;
    awake += awake_nsec / 1000000000;
    awake_nsec %= 1000000000;
}

static void emit_lid(int fd, int value)
{
    struct input_event event = {.type = EV_SW, .code = SW_LID, .value = value};
    closed = value;
    assert(write(fd, &event, sizeof(event)) == sizeof(event));
}

int __wrap_clock_gettime(clockid_t clock, struct timespec *time)
{
    assert(clock == CLOCK_MONOTONIC || clock == CLOCK_BOOTTIME);
    *time = (struct timespec){.tv_sec = awake + (clock == CLOCK_BOOTTIME ? asleep : 0),
                              .tv_nsec = awake_nsec};
    return 0;
}

int __wrap_timerfd_create(int clock, int flags)
{
    assert(clock == CLOCK_BOOTTIME_ALARM && (flags & TFD_CLOEXEC));
    if (no_alarm) { errno = EPERM; return -1; }
    return dup(STDERR_FILENO);
}

int __wrap_timerfd_settime(int fd, int flags, const struct itimerspec *time,
                           struct itimerspec *old)
{
    assert(fd >= 0 && flags == TFD_TIMER_ABSTIME && !old);
    assert(time->it_value.tv_nsec == 999999999);
    alarm_at = time->it_value.tv_sec;
    assert(alarm_at > power_uptime());
    if (!alarms) first_alarm = alarm_at;
    alarms++;
    return 0;
}

ssize_t __real_write(int, const void *, size_t);
ssize_t __wrap_write(int fd, const void *data, size_t n)
{
    if (fd == count_fd) {
        count_fd = -1;
        assert(n == 2 && !memcmp(data, "42", 2));
        arms++;
        if (interrupt_count) { errno = EBUSY; return -1; }
        if (arms == cancel_on_arm) closed = 0;
        if (arms == lose_driver_on_arm) assert(!unlink(NV_BALANCE));
        armed = 1;
    } else if (fd == mode_fd) {
        mode_fd = -1;
        assert(!strcmp(data, "suspend\n") || !strcmp(data, "shutdown\n"));
        if (fail_mode) { errno = EOPNOTSUPP; return -1; }
        mode = !strcmp(data, "suspend\n") ? 'H' : 'D';
        if (cancel_on_mode) closed = 0;
        if (revoke_on_mode >= 0) assert(!shutdown(revoke_on_mode, SHUT_RDWR));
    } else if (fd == state_fd) {
        state_fd = -1;
        assert(armed && closed && attempts < (int)sizeof(transitions) - 1);
        if (notify_peer >= 0) {
            char byte;
            assert(recv(notify_peer, &byte, 1, MSG_DONTWAIT) < 0 && errno == EAGAIN);
        }
        armed = 0;
        assert(!strcmp(data, mode ? "disk\n" : "mem\n"));
        if (trace_test) contains(POWER_LID_TRACE, " pending start=100 ");
        if (pm_fail_after) fixture(PM_STATS "fail", pm_fail_after);
        transitions[attempts++] = mode ? mode : 'M';
        if (check_filter) assert_sources(expected_wake[attempts - 1]);
        if (attempts == ac_after) fixture(AC_ONLINE, "1");
        if (attempts == unplug_after) {
            fixture(AC_ONLINE, "0");
            fixture(BAT_STATUS, "Discharging");
        }
        if (attempts == reenable_after) fixture(WIFI_WAKE, "enabled");
        mode = 0;
        if (attempts == fail_state) { errno = EIO; return -1; }
        if (idle_after) fixture(CPU0_TIME, idle_after);
        if (hw_after) fixture(HW_TOTAL, hw_after);
        if (cpu_after) fixture(POWER_LPIT_CPU, cpu_after);
        if (system_after) fixture(POWER_LPIT_SYSTEM, system_after);
        if (attempts == 1 && next_charge)
            fixture("/sys/class/power_supply/BAT0/capacity", next_charge);
        if (sample_devices == 2) {
            assert(!unlink(TEST_GPU));
        } else if (sample_devices) {
            fixture(TEST_SOURCE "event_count", attempts == 1 ? "9" : "12");
            fixture(TEST_SOURCE "wakeup_count", attempts == 1 ? "4" : "5");
            fixture(TEST_OTHER "wakeup_count", "0"); // reset, not a wrap
            fixture(TEST_GPU, "active");
        }
        if (first_irq) fixture("/sys/power/pm_wakeup_irq", attempts == 1 ? first_irq : "9");
        // Slow entry/resume must not count as actual time asleep.
        if (ram_alarm && transitions[attempts - 1] == 'M') asleep += alarm_at - power_uptime();
        else if (first_alarm_only && attempts == 1) asleep += alarm_at - power_uptime();
        else if (duration >= 0) asleep += duration;
        else if (transitions[attempts - 1] == 'H') asleep += alarm_at - power_uptime();
        awake += 6;
        fixture("/sys/class/power_supply/BAT0/energy_now", "64980000");
        if (restore || (!skip_restore && transitions[attempts - 1] == 'D'))
            fixture(POWER_RESTORES, "1");
        if (attempts == open_after) closed = 0;
        if (revoke_on_wake >= 0) {
            assert(!shutdown(revoke_on_wake, SHUT_RDWR));
            revoke_on_wake = -1;
        }
        if (attempts == reopen_and_close) {
            emit_lid(event_writer, 0);
            emit_lid(event_writer, 1);
        }
        if (attempts == stop_after) placement_signal(SIGTERM);
    } else return __real_write(fd, data, n);
    return (ssize_t)n;
}

int __real_poll(struct pollfd *, nfds_t, int);
int __wrap_poll(struct pollfd *fds, nfds_t count, int timeout)
{
    assert(count);
    if (count == 1 && !timeout && interrupt_lease) {
        interrupt_lease = 0;
        errno = EINTR;
        return -1;
    }
    if (count == 1 && timeout > 0) {
        assert(timeout <= LID_LONG_WAKE_MS);
        if (++settle_polls == delayed_open) {
            assert(timeout >= delay_ms);
            advance_ms(delay_ms);
            emit_lid(event_writer, 0);
        }
    }
    if (count == MAX_INPUTS) {
        // Run the daemon through chatter, failure, retry, a false close
        // immediately after resume and a genuine subsequent close.
        assert(fds[0].fd >= 0);
        switch (++input_polls) {
        case 1:
        case 3:
            assert(!closed && !attempts);
            emit_lid(input[1], 1);
            break;
        case 2:
            assert(closed && !attempts && timeout == LID_CLOSE_MS);
            advance_ms(40);
            emit_lid(input[1], 0);
            break;
        case 4:
            assert(closed && !attempts && timeout == LID_CLOSE_MS);
            advance_ms(timeout);
            return 0;
        case 5:
            assert(closed && attempts == 1 && timeout == 2000);
            contains(EPP, "balance_power");
            advance_ms(timeout);
            return 0;
        case 6:
        case 8:
            assert(!closed && attempts == 2);
            contains(EPP, "balance_performance");
            emit_lid(input[1], 1);
            break;
        case 7:
            assert(closed && attempts == 2 && timeout == LID_REOPEN_MS);
            advance_ms(120);
            emit_lid(input[1], 0);
            break;
        case 9:
            assert(closed && attempts == 2 && timeout == LID_REOPEN_MS - 120);
            advance_ms(timeout);
            open_after = 3;
            return 0;
        case 10:
            assert(!closed && attempts == 3);
            stopping = 1;
            return 0;
        default: assert(0);
        }
    }
    return __real_poll(fds, count, 0);
}

int __wrap_ioctl(int fd, unsigned long request, ...)
{
    assert(fd >= 0);
    if (interrupt_switch && request == EVIOCGSW(sizeof(unsigned long))) {
        interrupt_switch = 0;
        errno = EINTR;
        return -1;
    }
    if (request == EVIOCGBIT(EV_KEY, sizeof(unsigned long) * BIT_ARRAY(KEY_MAX))) return 0;
    assert(request == EVIOCGSW(sizeof(unsigned long)) || request == EVIOCGBIT(EV_SW, sizeof(unsigned long)));
    va_list args;
    va_start(args, request);
    *va_arg(args, unsigned long *) = (unsigned long)(request == EVIOCGSW(sizeof(unsigned long)) ?
                                                  closed : 1) << SW_LID;
    va_end(args);
    return sizeof(unsigned long);
}

int __wrap_connect(int fd, const struct sockaddr *addr, socklen_t size)
{
    (void)fd;
    (void)addr;
    (void)size;
    errno = ECONNREFUSED;
    return -1;
}

static void reset(int swap, const char *charge)
{
    fixture("/sys/power/resume", swap ? "8:9" : "0:0");
    fixture(POWER_RESTORES, "0");
    fixture("/sys/class/power_supply/BAT0/capacity", charge);
    fixture("/sys/class/power_supply/BAT0/energy_now", "65000000");
    power_set_sleep_lease(-1);
    switch_watch = (struct lid_watch){.fd = switch_watch.fd};
    delay_ms = 17;
    reopen_and_close = 0;
    closed = open_after = 1;
    fail_count = interrupt_count = fail_state = no_alarm = restore = cancel_on_arm = 0;
    arms = alarms = attempts = armed = mode = 0;
    delayed_open = settle_polls = notified = 0;
    check_filter = stop_after = stopping = ac_after = unplug_after = reenable_after = 0;
    wake_writes = fail_wake_at = fail_wake_until = fail_readback_at = 0;
    first_irq = NULL;
    next_charge = NULL;
    skip_restore = ram_alarm = 0;
    lose_driver_on_arm = fail_mode = 0;
    revoke_on_mode = -1;
    memset(expected_wake, 0, sizeof(expected_wake));
    notify_peer = revoke_on_wake = -1;
    awake = 100;
    awake_nsec = cancel_on_mode = interrupt_switch = 0;
    interrupt_lease = first_alarm_only = 0;
    asleep = duration = alarm_at = first_alarm = 0;
    memset(transitions, 0, sizeof(transitions));
}

static void test_wake_sources(struct lid_watch *lid)
{
    char info[160];
    reset(0, "60");
    power_lid_wake_info(info, sizeof(info));
    assert(!strcmp(info, "enabled [mouse Bluetooth Wi-Fi Ethernet], disabled [none], unavailable [none]"));
    assert(!strcmp(power_lid_filter_status(), "eligible on lid close"));
    fixture(WIFI_WAKE, "unknown");
    power_lid_wake_info(info, sizeof(info));
    assert(strstr(info, "disabled [none], unavailable [Wi-Fi]"));
    fixture(WIFI_WAKE, "enabled");
    assert(!wake_writes);

    // Match the laptop's original configuration. Do not wait for the mouse
    // to wake it once, and never enable the other devices on the way out.
    fixture(BT_WAKE, "disabled");
    fixture(WIFI_WAKE, "disabled");
    fixture(LAN_WAKE, "disabled");
    power_lid_wake_info(info, sizeof(info));
    assert(!strcmp(info, "enabled [mouse], disabled [Bluetooth Wi-Fi Ethernet], unavailable [none]"));
    check_filter = 1;
    expected_wake[0] = ALL_WAKE;
    assert(!power_suspend_later(still_closed, lid) && attempts == 1 && wake_writes == 4);
    assert_sources(ALL_WAKE & ~LID_MOUSE);
    contains(LAST_LID, "wake filtered: mouse");

    // If the driver turns on WoWLAN after a spurious wake, the next
    // attempt must still use the original disabled baseline on release.
    reset(0, "60");
    check_filter = reenable_after = 1;
    expected_wake[0] = expected_wake[1] = ALL_WAKE;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && attempts == 2 && wake_writes == 5);
    assert_sources(ALL_WAKE & ~LID_MOUSE);
    fixture(BT_WAKE, "enabled");
    fixture(WIFI_WAKE, "enabled");
    fixture(LAN_WAKE, "enabled");

    // A resume resets one driver's switch. Cover both timed and early
    // wakes without acquiring duplicate descriptors or restoring twice.
    reset(1, "60");
    first_alarm_only = check_filter = reenable_after = 1;
    duration = 10;
    open_after = 3;
    expected_wake[0] = expected_wake[1] = expected_wake[2] = ALL_WAKE;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HHH"));
    assert(wake_writes == 11);
    assert_sources(0);
    contains(LAST_LID, "wake filtered: mouse Bluetooth Wi-Fi Ethernet");

    reset(0, "60");
    open_after = 0;
    stop_after = 2;
    assert(!power_suspend_later(still_closed, lid) && stopping && attempts == 2);
    assert_sources(0);

    reset(0, "60");
    open_after = 0;
    fail_state = 2;
    fixture(LAST_WAKE, "earlier transition");
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EIO);
    assert_sources(0);
    contains(LAST_WAKE, "earlier transition");

    reset(0, "60");
    cancel_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts && wake_writes == 10);
    assert_sources(0);
    reset(0, "60");
    interrupt_count = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EAGAIN && arms == 3);
    assert(wake_writes == 10);
    assert_sources(0);

    // Re-evaluate docking even on machines without resume swap.
    reset(0, "60");
    check_filter = ac_after = 1;
    expected_wake[0] = ALL_WAKE;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && attempts == 2 && wake_writes == 10);
    assert_sources(0);
    reset(0, "60");
    assert(power_battery().external_power && power_battery().discharging);
    assert(!strcmp(power_lid_filter_status(), "external power online"));
    assert(!power_suspend_later(still_closed, lid) && !wake_writes);
    assert(!power_read(LAST_LID, info, sizeof(info)) && !strstr(info, "battery drop"));
    fixture(AC_ONLINE, "0");

    reset(1, "90");
    duration = -1;
    open_after = 0;
    check_filter = 1;
    expected_wake[0] = ALL_WAKE;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HD"));
    assert(wake_writes == 10);
    assert_sources(0);
    reset(1, "7");
    assert(power_suspend_later(still_closed, lid) == 1 && !wake_writes);
    reset(1, "90");
    assert(!power_suspend_later(NULL, NULL) && !wake_writes);

    struct lid_wake_guard guard = {0};
    fixture(LID_WAKE, "disabled");
    assert(!strcmp(power_lid_filter_status(), "lid wake not confirmed"));
    prepare_lid_wake(&guard, power_battery());
    fixture(LID_WAKE, "enabled");
    fixture(POWER_BUTTON, "disabled");
    assert(!strcmp(power_lid_filter_status(), "power button wake not confirmed"));
    prepare_lid_wake(&guard, power_battery());
    fixture(POWER_BUTTON, "enabled");
    fixture(EXTERNAL, "unknown");
    assert(!strcmp(power_lid_filter_status(), "internal-only display not confirmed"));
    prepare_lid_wake(&guard, power_battery());
    fixture(EXTERNAL, "disconnected");
    fixture(BAT_STATUS, "Full");
    assert(!strcmp(power_lid_filter_status(), "battery discharge not confirmed"));
    prepare_lid_wake(&guard, power_battery());
    assert(!guard.count && !wake_writes);
    fixture(BAT_STATUS, "Discharging");
    prepare_lid_wake(&guard, power_battery());
    assert(guard.count == 5);
    assert_sources(ALL_WAKE);
    fixture(EXTERNAL, "connected");
    prepare_lid_wake(&guard, power_battery());
    assert(!guard.count);
    assert_sources(0);
    fixture(EXTERNAL, "disconnected");

    // A replacement on the same port must not receive the restore write.
    prepare_lid_wake(&guard, power_battery());
    assert(!rename(RECEIVER, "parked") && !rename("spare", RECEIVER));
    release_lid_wake(&guard);
    contains(RECEIVER_WAKE, "disabled");
    contains("parked/power/wakeup", "enabled");
    assert(!rename(RECEIVER, "spare") && !rename("parked", RECEIVER));

    fixture(RECEIVER "/product", "Keyboard");
    fixture("/sys/bus/usb/devices/3-10/removable", "removable");
    prepare_lid_wake(&guard, power_battery());
    assert(guard.count == 3);
    contains(RECEIVER_WAKE, "enabled");
    contains(BT_WAKE, "enabled");
    release_lid_wake(&guard);
    fixture(RECEIVER "/product", "VXE Mouse 1K Dongle");
    fixture("/sys/bus/usb/devices/3-10/removable", "fixed");
    assert_sources(0);

    // A denied change must not block sleep, nor authorize an unowned
    // restore. A transient failure to restore must be retried.
    reset(0, "60");
    fail_wake_at = check_filter = 1;
    expected_wake[0] = ALL_WAKE & ~LID_ETHERNET;
    assert(!power_suspend_later(still_closed, lid) && wake_writes == 9);
    contains(LAST_LID, "filter failed: Ethernet");
    assert_sources(0);
    reset(0, "60");
    fail_readback_at = check_filter = 1;
    expected_wake[0] = ALL_WAKE;
    assert(!power_suspend_later(still_closed, lid) && wake_writes == 10);
    contains(LAST_LID, "filter failed: Ethernet");
    assert_sources(0);
    reset(0, "60");
    fail_wake_at = 6;
    assert(!power_suspend_later(still_closed, lid) && wake_writes == 11);
    assert_sources(0);
    reset(0, "60");
    fail_wake_at = 6;
    fail_wake_until = 7;
    assert(!power_suspend_later(still_closed, lid) && wake_writes == 11);
    contains(LAST_LID, "restore failed: mouse");
    contains(MOUSE_WAKE, "disabled");
    fixture(MOUSE_WAKE, "enabled");
    assert_sources(0);
}

static void test_mouse_pm(struct lid_watch *lid)
{
    reset(0, "60");
    fixture(USB_CONTROL, "on");
    fixture(USB_MOUSE "/removable", "removable");
    fixture(USB_MOUSE "/power/autosuspend_delay_ms", "2000");
    fixture(USB_MOUSE "/3-4:1.0/supports_autosuspend", "1");
    fixture("/proc/cmdline", "planux.lid_usb=1");
    assert(!power_suspend_later(still_closed, lid) && !control_writes);
    contains(POWER_LID_USB, "3-4 before=on action=eligible");
    contains(POWER_LID_USB, "action=composite");
    fixture("/proc/cmdline", "planux.lid_usb=2");
    reset(0, "60");
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && control_writes == 2);
    contains(USB_CONTROL, "on");
    contains(POWER_LID_USB, "action=verified-auto restore=verified-on");
    control_writes = 0;
    reset(0, "60");
    fixture(USB_CONTROL, "auto");
    assert(!power_suspend_later(still_closed, lid) && !control_writes);
    contains(USB_CONTROL, "auto");
    fixture(USB_CONTROL, "on");
    fixture(USB_MOUSE "/power/autosuspend_delay_ms", "-1");
    reset(0, "60");
    assert(!power_suspend_later(still_closed, lid) && !control_writes);
    contains(POWER_LID_USB, "action=delay-disabled");
    fixture(USB_MOUSE "/power/autosuspend_delay_ms", "2000");
    reset(0, "60");
    control_fail = 1;
    assert(!power_suspend_later(still_closed, lid) && control_writes == 1);
    contains(POWER_LID_USB, "action=write-failed");
    reset(0, "60");
    control_writes = control_fail = 0;
    control_readback = 1;
    assert(!power_suspend_later(still_closed, lid) && control_writes == 2);
    contains(POWER_LID_USB, "action=verify-failed restore=verified-on");
    reset(0, "60");
    control_writes = 0;
    control_fail = 2;
    cancel_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid) && control_writes == 3 && !attempts);
    contains(USB_CONTROL, "on");
    control_fail = control_writes = 0;
    reset(0, "60");
    fixture(AC_ONLINE, "1");
    assert(!power_suspend_later(still_closed, lid) && !control_writes);
    contains(POWER_LID_USB, "external power online");
    fixture(AC_ONLINE, "0");
    fixture("/proc/cmdline", "quiet planux.hibernate_after=7200");
    reset(0, "60");
    struct lid_wake_guard guard = {.usb_mode = 2};
    prepare_lid_wake(&guard, power_battery());
    contains(USB_CONTROL, "auto");
    fixture("spare/power/control", "auto");
    assert(!rename(USB_MOUSE, "parked") && !rename("spare", USB_MOUSE));
    release_lid_wake(&guard);
    contains(USB_CONTROL, "auto");
    contains("parked/power/control", "on");
    assert(!rename(USB_MOUSE, "spare") && !rename("parked", USB_MOUSE));
    assert(control_writes == 2);
    control_writes = 0;
    assert(!power_suspend_later(still_closed, lid) && !control_writes);
    puts("Mouse PM audit, exclusions, retries, cancellation and rollback passed");
}

static void test_wake_combinations(void)
{
    const char *devices[] = {RECEIVER_WAKE, MOUSE_WAKE, BT_WAKE, WIFI_WAKE, LAN_WAKE};
    const unsigned count = sizeof(devices) / sizeof(devices[0]);
    struct battery battery = power_battery();
    // Two distinct mice share a category, two Wi-Fi interfaces share one
    // physical device. Restore by device regardless of category or alias.
    for (unsigned mask = 0; mask < (1u << count); ++mask) {
        reset(0, "60");
        struct lid_wake_guard guard = {0};
        int enabled = 0;
        for (unsigned i = 0; i < count; ++i) {
            int on = !!(mask & (1u << i));
            fixture(devices[i], on ? "enabled" : "disabled");
            enabled += on;
        }
        prepare_lid_wake(&guard, battery);
        assert_sources(ALL_WAKE);
        assert(guard.count == count && wake_writes == enabled);
        // Every device is reset by its driver on the same early resume.
        for (unsigned i = 0; i < count; ++i) fixture(devices[i], "enabled");
        prepare_lid_wake(&guard, battery);
        prepare_lid_wake(&guard, battery);
        assert_sources(ALL_WAKE);
        assert(guard.count == count && wake_writes == enabled + (int)count);
        release_lid_wake(&guard);
        release_lid_wake(&guard);
        assert(!guard.count && !guard.failed && !guard.restore_failed);
        assert(wake_writes == 2 * enabled + (int)count);
        for (unsigned i = 0; i < count; ++i)
            contains(devices[i], mask & (1u << i) ? "enabled" : "disabled");
    }
}

static void test_closed_wakes(struct lid_watch *lid)
{
    // Preserve the first IRQ across another early wake and a normal open.
    reset(0, "60");
    open_after = 3;
    duration = 12;
    first_irq = "143";
    assert(!power_suspend_later(still_closed, lid) && attempts == 3);
    contains(LAST_CLOSED_WAKE, "early wakes 2, first at uptime 118s, suspended 12000 ms, IRQ 143, handlers: xhci_hcd");
    contains(LAST_WAKE, "IRQ 9");

    // A battery alarm, entry interrupted before sleep, or a delayed open
    // must never replace a real incident with an unrelated IRQ.
    reset(1, "60");
    first_alarm_only = 1;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && attempts == 2);
    reset(0, "60");
    interrupt_count = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && !attempts);
    reset(0, "60");
    duration = 86400;
    open_after = 0;
    delayed_open = 1;
    delay_ms = 900;
    assert(!power_suspend_later(still_closed, lid) && !closed && attempts == 1);
    contains(LAST_CLOSED_WAKE, "early wakes 2, first at uptime 118s, suspended 12000 ms, IRQ 143");

    reset(0, "60");
    first_irq = "0";
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) < 0 && attempts == 3);
    contains(LAST_CLOSED_WAKE, "early wakes 3");
    contains(LAST_CLOSED_WAKE, "IRQ unavailable");
}

static void test_lid(struct lid_watch *lid)
{
    reset(0, "90");
    interrupt_switch = 1;
    assert(still_closed(lid, 0) && !interrupt_switch);
    struct input_event stale = {.type = EV_SYN, .code = SYN_REPORT};
    assert(write(event_writer, &stale, sizeof(stale)) == sizeof(stale));
    assert(still_closed(lid, LID_SETTLE_MS) && settle_polls == 2);
    // The final ioctl can be closed even though a full open/close happened
    // during a single suspend transaction. The old request must be retired.
    struct input_event cycle[] = {{.type = EV_SW, .code = SW_LID, .value = 0},
                                  {.type = EV_SYN, .code = SYN_REPORT},
                                  {.type = EV_SW, .code = SW_LID, .value = 1}};
    assert(write(event_writer, cycle, sizeof(cycle)) == sizeof(cycle));
    assert(!still_closed(lid, LID_SETTLE_MS));
    assert(!still_closed(lid, 0));
    reset(0, "90");
    stale.code = SYN_DROPPED;
    assert(write(event_writer, &stale, sizeof(stale)) == sizeof(stale));
    assert(!still_closed(lid, 0));
    reset(0, "90");
    assert(sleep_with_lock(1, SUSPEND_LID, lid) < 0 && !attempts);
    contains(LAST_LID, "lock not confirmed");
    int peer[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, peer));
    assert(wait_lock(peer[0], lid) < 0 && errno == ETIMEDOUT);
    assert(send(peer[1], "X", 1, 0) == 1 && wait_lock(peer[0], lid) < 0);
    assert(send(peer[1], "L", 1, 0) == 1 && wait_lock(peer[0], lid) == peer[0]);
    power_set_sleep_lease(peer[0]);
    interrupt_lease = 1;
    assert(lease_valid() && !interrupt_lease);
    close(peer[1]);
    assert(power_suspend_later(still_closed, lid) < 0 && errno == ECANCELED && !attempts && !arms);
    contains(LAST_LID, "lock confirmation lost");
    close(peer[0]);

    struct input_device input = {.lid = 1, .closed = 1};
    int delays[] = {2, 5, 15, 60, 60};
    for (unsigned i = 0; i < sizeof(delays) / sizeof(delays[0]); i++) {
        retry_lid(&input, 100);
        assert(input.due_ms == 100 + delays[i] * 1000);
    }
    struct input_event event = {.type = EV_SW, .code = SW_LID, .value = 0};
    assert(write(event_writer, &event, sizeof(event)) == sizeof(event));
    closed = 0;
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, peer));
    assert(send(peer[1], "L", 1, 0) == 1);
    assert(wait_lock(peer[0], lid) < 0 && errno == ECANCELED);
    close(peer[0]);
    close(peer[1]);
    assert(write(event_writer, &event, sizeof(event)) == sizeof(event));
    struct pollfd polls[MAX_INPUTS] = {{.fd = lid->fd, .revents = POLLIN}};
    struct input_device inputs[MAX_INPUTS] = {input};
    time_t last = 0;
    collect_input(polls, inputs, &last);
    assert(last == awake && !inputs[0].closed && !inputs[0].due_ms && !inputs[0].failures);

    reset(0, "90");
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, peer));
    assert(send(peer[1], "L", 1, 0) == 1);
    assert(write(event_writer, cycle, sizeof(cycle)) == sizeof(cycle));
    assert(wait_lock(peer[0], lid) < 0 && errno == ECANCELED && lid->canceled);
    close(peer[0]);
    close(peer[1]);
}

static void test_resume(struct lid_watch *lid)
{
    struct input_device device = {.lid = 1, .path = "/dev/input/event0"};
    fixture(LID_MODE, "[ignore] open method disabled");
    find_lid_state(&device);
    assert(!device.lid_state[0]);
    fixture(LID_MODE, "ignore open [method] disabled");
    find_lid_state(&device);
    assert(!strcmp(device.lid_state, FIRMWARE));

    // The firmware has seen the open, but the old evdev state is still
    // closed when the kernel returns from eight hours of s2idle.
    reset(0, "90");
    lid->state = device.lid_state;
    fixture(FIRMWARE, "state:      open");
    duration = 8 * 3600;
    open_after = 0;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    assert(lid->firmware_open && closed && !settle_polls);
    contains(LAST_LID, "suspended 28800000 ms");
    // Even a false close longer than the guard must not reacquire a lease.
    assert(observe_close(&device, 100, 1100, 0) == 1100);
    assert(!observe_close(&device, 1100, 1100, 0) && device.firmware_open);
    assert(!observe_close(&device, 10100, 1100, 1));
    fixture(FIRMWARE, "state:      unknown");
    assert(firmware_lid(FIRMWARE) < 0 && !observe_close(&device, 20100, 1100, 1));
    fixture(FIRMWARE, "state:      closed");
    assert(firmware_lid(FIRMWARE) == 1);
    assert(!observe_close(&device, 20101, 1100, 0));
    assert(observe_close(&device, 30100, 1100, 1) == 30100 + LID_CLOSE_MS);
    assert(!device.firmware_open && firmware_lid("/proc/acpi/button/lid/missing") < 0);

    // A late switch after a long sleep must beat both a memory retry and
    // a pending two-hour alarm. Do not wait if the switch is already open.
    for (int swap = 0; swap <= 1; ++swap) {
        reset(swap, "90");
        lid->state = device.lid_state;
        open_after = 0;
        duration = swap ? -1 : 12 * 3600;
        delayed_open = 1;
        delay_ms = 950;
        assert(!power_suspend_later(still_closed, lid) && !closed && attempts == 1);
        assert(awake_nsec == 950000000 && settle_polls == 1);

        reset(swap, "90");
        duration = swap ? -1 : 12 * 3600;
        assert(!power_suspend_later(still_closed, lid) && !closed && attempts == 1);
        assert(!settle_polls);
    }

    // A genuine new close may start a fresh request, never the expired one.
    reset(1, "90");
    open_after = 0;
    duration = -1;
    reopen_and_close = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H"));
    assert(lid->canceled && closed && arms == 1);
    *lid = (struct lid_watch){.fd = lid->fd};
    open_after = 2;
    duration = 10;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HH"));
    assert(!closed && alarm_at == 14506);
}

static void test_cycles(struct lid_watch *lid)
{
    // Reuse the same evdev stream and real socket descriptors across cycles.
    // Each new lock lease must stay live until that cycle's final wake.
    int baseline = dup(lid->fd);
    assert(baseline >= 0);
    close(baseline);
    for (int i = 0; i < 256; ++i) {
        int lease[2], swap = i % 2;
        reset(swap, "90");
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, lease));
        power_set_sleep_lease(lease[0]);
        notify_peer = lease[1];
        duration = swap ? -1 : 86400 + i;
        switch (i % 5) {
        case 0: // open before the timer or memory request can be committed
            cancel_on_arm = 1;
            break;
        case 1:
            open_after = 0;
            delayed_open = 1;
            delay_ms = 1 + i * 37 % 1100;
            break;
        case 2:
            open_after = 0;
            reopen_and_close = 1;
            break;
        case 3:
            duration = 1;
            break;
        default:
            break;
        }
        assert(!power_suspend_later(still_closed, lid));
        assert(lid->canceled && attempts == (i % 5 != 0) && arms == 1);
        assert(alarms == swap && !strchr(transitions, 'D'));
        char byte;
        assert(recv(lease[1], &byte, 1, MSG_DONTWAIT) == 0);
        close(lease[0]);
        close(lease[1]);
        power_set_sleep_lease(-1);
        notify_peer = -1;
        int next = dup(lid->fd);
        assert(next == baseline);
        close(next);
    }
}

static void test_storage_protection(struct lid_watch *lid)
{
    reset(1, "90");
    fixture("/proc/cmdline", "resume=/dev/mock noresume");
    assert(!power_can_hibernate() && !power_suspend_later(still_closed, lid));
    assert(!strcmp(transitions, "M") && !alarms);
    fixture("/proc/cmdline", "quiet planux.hibernate_after=7200");
    fixture("/proc/swaps", "/dev/mock partition 1000 1000 -1");
    assert(!power_can_hibernate());
    fixture("/proc/swaps", "/dev/mock partition 1000 0 -1");
    fixture(POWER_STATE, "freeze mem");
    assert(!power_can_hibernate());
    fixture(POWER_STATE, "freeze mem disk");
    assert(power_can_hibernate());

    // Low at close, low at a routine check, or low after an early wake.
    reset(1, "12");
    assert(!power_battery().critical && power_battery().lid_reserve);
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    contains(LAST_LID, "disk trigger: battery reserve");
    for (int timed = 0; timed <= 1; ++timed) {
        reset(1, "13");
        next_charge = "10";
        first_alarm_only = timed;
        duration = 20;
        open_after = 0;
        assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HD"));
        assert(alarms == 1 && alarm_at == 400);
        contains(LAST_LID, "disk trigger: battery reserve");
    }
    reset(1, "unknown");
    fixture("/sys/class/power_supply/BAT0/capacity_level", "Critical");
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    fixture("/sys/class/power_supply/BAT0/capacity_level", "Normal");
    reset(1, "unknown");
    fixture("/sys/class/power_supply/BAT0/energy_full", "65000000");
    fixture("/sys/class/power_supply/BAT0/energy_now", "6500000");
    assert(power_battery().capacity == 10);
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    assert(!unlink("/sys/class/power_supply/BAT0/energy_full"));
    reset(1, "22");
    fixture("/sys/class/power_supply/BAT0/time_to_empty_now", "590");
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    fixture("/sys/class/power_supply/BAT0/time_to_empty_now", "0");
    reset(1, "5");
    fixture(AC_ONLINE, "1");
    assert(!power_battery().critical && !power_battery().lid_reserve);
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H"));
    fixture(AC_ONLINE, "0");

    reset(1, "80");
    assert(power_suspend_by(still_closed, lid, awake - 1, 0) == 1 && !strcmp(transitions, "D"));
    contains(LAST_LID, "disk trigger: deadline");
    reset(1, "80");
    duration = 25;
    open_after = 0;
    assert(power_suspend_by(still_closed, lid, awake + 50, 0) == 1 && !strcmp(transitions, "HHD"));
    assert(alarm_at == 150);

    // A failed disk write must not be reported as a saved session. Retry
    // after two minutes of memory sleep. An open always cancels the retry.
    reset(1, "10");
    fail_state = 1;
    open_after = 0;
    ram_alarm = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "DMD"));
    assert(alarms == 1 && alarm_at == 220);
    contains(LAST_LID, "RAM fallback after:");
    reset(1, "10");
    fail_state = 1;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "DM"));
    contains(LAST_LID, "RAM fallback after:");
    reset(1, "10");
    skip_restore = 1;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "DM"));
    reset(1, "10");
    fail_state = 1;
    delayed_open = 1;
    open_after = 0;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "D") && !closed);
}

static void test_ac_relock(struct lid_watch *lid, int probe, int hybrid)
{
    // On the FX507VV the original lock receipt expired at the RTC wake.
    // The daemon must obtain a new one for the same close.
    fixture(AC_ONLINE, "1");
    fixture(BAT_STATUS, "Full");
    reset(1, "100");
    struct input_device device = {.lid = 1, .closed = 1, .save_deadline = awake + 7200};
    int lease[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, lease));
    power_set_sleep_lease(lease[0]);
    revoke_on_wake = lease[1];
    first_alarm_only = 1;
    open_after = 0;
    device.failures = 3; // several overnight re-locks already happened
    assert(power_suspend_tracked(still_closed, lid, device.save_deadline,
                                 probe ? awake + 90 : 0, &device.progress) < 0);
    assert(errno == ECANCELED && !strcmp(transitions, hybrid ? "H" : "M") && closed && !mode);
    contains(LAST_LID, "lock confirmation lost");
    power_set_sleep_lease(-1);
    close(lease[0]);
    close(lease[1]);
    retry_lid(&device, awake_ms());
    assert(device.save_deadline == 7300 && device.due_ms == awake_ms() + 2000);
    assert(device.progress.saw_ac && !device.progress.long_sleep && device.failures == 1);
    advance_ms(2000);

    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, lease));
    power_set_sleep_lease(lease[0]);
    if (probe == 2) {
        // Adapter removed between the expired receipt and its replacement.
        fixture(AC_ONLINE, "0");
        fixture(BAT_STATUS, "Discharging");
        assert(power_suspend_tracked(still_closed, lid, device.save_deadline, 0,
                                     &device.progress) == 1);
        assert(!strcmp(transitions, hybrid ? "HD" : "MD") && alarms == 2);
        contains(LAST_LID, "disk trigger: AC removed while closed");
        lid_opened(&device);
        assert(!device.progress.saw_ac && !device.failures);
    } else if (probe) {
        // 90-second supervised check followed by an ordinary lid open.
        open_after = 2;
        duration = 397;
        assert(!power_suspend_by(still_closed, lid, device.save_deadline, 0));
        assert(!strcmp(transitions, hybrid ? "HH" : "MM") && first_alarm == 190 && alarm_at == 7300);
    } else {
        // The real deadline has elapsed while on AC. Stay asleep until
        // the next wake reveals a disconnected charger.
        unplug_after = 2;
        duration = 20;
        assert(power_suspend_by(still_closed, lid, device.save_deadline, 0) == 1);
        assert(!strcmp(transitions, hybrid ? "HHD" : "MMD") && first_alarm == 7300 && alarm_at >= 14500);
        contains(LAST_LID, "AC rechecks 1");
        contains(LAST_LID, "disk trigger: deadline");
    }
    power_set_sleep_lease(-1);
    close(lease[0]);
    close(lease[1]);
}

static void test_powered_lid(struct lid_watch *lid)
{
    test_ac_relock(lid, 2, 0);
    test_ac_relock(lid, 1, 0);
    test_ac_relock(lid, 0, 0);
    fixture(AC_ONLINE, "1");
    fixture(BAT_STATUS, "Full");
    struct ac_probe probe = {0};
    reset(1, "100");
    assert(!parse_ac_probe(&probe, "--next-ac-check=-1"));
    assert(!parse_ac_probe(&probe, "--next-ac-check=0"));
    assert(!parse_ac_probe(&probe, "--next-ac-check=7201"));
    assert(!parse_ac_probe(&probe, "--next-ac-check=90garbage"));
    assert(!parse_ac_probe(&probe, "--next-lid-after=90"));
    assert(parse_ac_probe(&probe, "--next-ac-check=90"));
    awake += 600;
    assert(!consume_ac_probe(&probe));

    // Unplugging during an early check now protects the closed machine.
    reset(1, "100");
    assert(parse_ac_probe(&probe, "--next-ac-check=90"));
    ram_alarm = 1;
    open_after = 2;
    unplug_after = 1;
    assert(power_suspend_by(still_closed, lid, awake + 7200, consume_ac_probe(&probe)) == 1);
    assert(!consume_ac_probe(&probe));
    assert(!strcmp(transitions, "MD") && first_alarm == 190 && alarms == 1);
    contains(LAST_LID, "disk trigger: AC removed while closed");
    reset(1, "90");
    assert(!power_suspend_by(still_closed, lid, awake + 7200, awake + 90));
    assert(first_alarm == 7300);

    fixture(AC_ONLINE, "1");
    fixture(BAT_STATUS, "Full");
    reset(1, "100");
    first_alarm_only = 1;
    duration = 30;
    open_after = 2;
    assert(!power_suspend_by(still_closed, lid, awake + 7200, awake + 90));
    assert(!strcmp(transitions, "MM") && first_alarm == 190 && alarm_at >= 7390);
    contains(LAST_LID, "AC rechecks 1");

    // A night on the charger. The original two-hour deadline must not
    // start a disk write, spin on an expired timer or release the lock.
    reset(1, "100");
    ram_alarm = 1;
    open_after = 5;
    assert(!power_suspend_later(still_closed, lid));
    assert(!strcmp(transitions, "MMMMM") && alarms == 5 && asleep >= 36000);
    assert(!mode && !wake_writes);
    contains(LAST_WAKE, "memory [s2idle] deep");
    contains(LAST_LID, "AC rechecks 4");

    // A delayed open on an RTC wake cancels the next entry.
    reset(1, "100");
    ram_alarm = 1;
    open_after = 0;
    delayed_open = 1;
    delay_ms = 900;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    assert(!closed && alarms == 1);

    // Keep emergency disk saves for battery operation. A mouse wake storm
    // or a transient device failure on AC must not force the broken path.
    reset(1, "100");
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EAGAIN);
    assert(!strcmp(transitions, "MMM"));
    reset(1, "100");
    fail_state = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && !strcmp(transitions, "M"));
    reset(1, "100");
    no_alarm = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && !attempts && !mode);
    reset(1, "100");
    cancel_on_arm = 2;
    ram_alarm = 1;
    open_after = 0;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M") && !closed);

    // A non-lid suspend-then-hibernate retains its deadline on mains.
    reset(1, "100");
    assert(power_suspend_by(NULL, NULL, awake - 1, 0) == 1 && !strcmp(transitions, "D"));

    // Keep the original deadline even when the next power check is later.
    // Loss of AC on an early wake after that deadline must trigger a save.
    reset(1, "100");
    first_alarm_only = 1;
    open_after = 0;
    duration = 20;
    unplug_after = 2;
    assert(power_suspend_later(still_closed, lid) == 1);
    // Both the second memory sleep and the disk restore take 20 fake seconds.
    assert(!strcmp(transitions, "MMD") && alarms == 2 && asleep == 7240);
    contains(LAST_LID, "disk trigger: deadline");

    // Recheck a nearly empty pack even when it was charging at the close.
    fixture(AC_ONLINE, "1");
    fixture(BAT_STATUS, "Charging");
    reset(1, "13");
    ram_alarm = 1;
    open_after = 0;
    unplug_after = 1;
    next_charge = "12";
    assert(power_suspend_later(still_closed, lid) == 1);
    assert(!strcmp(transitions, "MD") && alarm_at == 400);
    contains(LAST_LID, "disk trigger: battery reserve");
    puts("FX507VV overnight AC rechecks, lock renewal, late open, unplug and reserve passed");
}

static void test_nvidia_hybrid(struct lid_watch *lid)
{
    fixture(AC_ONLINE, "1");
    fixture(BAT_STATUS, "Full");
    fixture(NV_PRESERVE, "2");
    // A driver version alone is not evidence of balanced callbacks.
    const char *invalid[] = {"0", "10", "1 extra", ""};
    for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
        reset(1, "100");
        fixture(NV_BALANCE, invalid[i]);
        assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    }
    fixture(NV_BALANCE, "1");
    fixture(NV_PRESERVE, "0");
    reset(1, "100");
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    fixture(NV_PRESERVE, "2");
    fixture(POWER_DISK, "[platform] shutdown reboot nosuspend suspend_later");
    reset(1, "100");
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));

    fixture(POWER_DISK, "[platform] shutdown reboot suspend test_resume");
    reset(1, "100");
    duration = 90;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H"));
    assert(alarms == 1 && first_alarm == 7300 && !wake_writes);
    contains(LAST_WAKE, "hybrid [s2idle] deep");
    contains(LAST_LID, "resumed, wakes 1");
    contains(POWER_RESTORES, "0");
    reset(1, "100");
    no_alarm = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H") && !alarms);
    reset(1, "100");
    duration = -1;
    open_after = 0;
    delayed_open = 1;
    delay_ms = 900;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H") && !closed);
    reset(1, "100");
    fail_count = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && !attempts && !mode);
    // Only the lid path changes, and an invalid resume target never writes a snapshot.
    reset(1, "100");
    assert(!power_suspend() && !strcmp(transitions, "M"));
    reset(0, "100");
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M") && !alarms);

    // The kernel unmarks the old image on a RAM wake. A closed-lid retry
    // needs a new snapshot. Never take the broken AC shutdown path.
    fixture(POWER_DISK, "platform shutdown reboot [suspend] test_resume");
    fixture(NV_PRESERVE, "1");
    reset(1, "100");
    duration = -1;
    open_after = 5;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HHHHH"));
    assert(alarms == 5 && asleep >= 36000);
    contains(LAST_LID, "AC rechecks 4");
    reset(1, "100");
    open_after = 0;
    first_alarm_only = 1;
    unplug_after = 2;
    duration = 20;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HHD"));
    contains(LAST_LID, "disk trigger: deadline");
    test_ac_relock(lid, 2, 1);
    test_ac_relock(lid, 1, 1);
    test_ac_relock(lid, 0, 1);

    // On battery the same snapshot protects against loss of RAM. Disk
    // recovery must end this cycle even if the lid is still closed.
    reset(1, "75");
    open_after = 0;
    restore = 1;
    check_filter = 1;
    expected_wake[0] = ALL_WAKE;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "H"));
    contains(LAST_LID, "restored from disk");
    assert_sources(0);
    reset(1, "12");
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    reset(1, "75");
    no_alarm = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    contains(LAST_LID, "disk trigger: wake timer unavailable");
    reset(1, "13");
    next_charge = "12";
    open_after = 0;
    duration = -1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HD"));
    assert(first_alarm == 400);
    contains(LAST_LID, "disk trigger: battery reserve");

    // No extra alarms: at 75% the first scheduled check is one hour in.
    fixture("/proc/cmdline", "planux.lid_budget_mwh=499 planux.lid_budget_mwh=20001 -- planux.lid_budget_mwh=500");
    assert(!power_lid_budget_mwh());
    fixture("/proc/cmdline", "planux.lid_budget_mwh=500");
    for (int reached = 0; reached < 2; ++reached) {
        reset(1, "75");
        fixture("/sys/class/power_supply/BAT0/energy_now", reached ? "65480000" : "65479999");
        open_after = 2;
        duration = -1;
        assert(power_suspend_later(still_closed, lid) == reached);
        assert(!strcmp(transitions, reached ? "HD" : "HH"));
        assert(first_alarm == 3700 && alarms == 2 - reached);
        if (reached) contains(LAST_LID, "disk trigger: lid energy budget");
        contains(LID_HISTORY, reached ? "\t500\treached\t" : "\t500\tarmed\t");
    }
    reset(1, "75");
    fixture("/sys/class/power_supply/BAT0/energy_now", "65480000");
    ac_after = 1;
    open_after = 2;
    duration = -1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HH"));
    fixture(AC_ONLINE, "0");
    contains(LID_HISTORY, "\t500\tpower_changed\t");
    // An impossible initial gauge must not trigger an early disk save.
    reset(1, "75");
    fixture("/sys/class/power_supply/BAT0/energy_full", "65000000");
    fixture("/sys/class/power_supply/BAT0/energy_now", "65480000");
    open_after = 2;
    duration = -1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HH"));
    contains(LID_HISTORY, "\t500\tno_baseline\t");
    assert(!unlink("/sys/class/power_supply/BAT0/energy_full"));
    fixture("/proc/cmdline", "quiet planux.hibernate_after=7200");
    puts("Lid energy budget, threshold, charger and alarm reuse passed");

    // Neither changing the disk mode nor a failed write bypasses the lock,
    // the wakeup count, a late lid open, or driver revalidation.
    reset(1, "75");
    cancel_on_mode = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts && mode == 'H');
    char canceled[512];
    assert(!power_read(LID_HISTORY, canceled, sizeof(canceled)));
    char *end = strchr(canceled, '\n');
    assert(end && end >= canceled + 2 && !strncmp(end - 2, "\t\t", 2));
    *end = 0;
    assert(strstr(canceled, "sleep canceled"));
    int lease[2];
    reset(1, "75");
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, lease));
    power_set_sleep_lease(lease[0]);
    revoke_on_mode = lease[1];
    assert(power_suspend_later(still_closed, lid) < 0 && errno == ECANCELED && !attempts);
    power_set_sleep_lease(-1);
    close(lease[0]);
    close(lease[1]);
    reset(1, "75");
    lose_driver_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    assert(!mode && !closed);
    fixture(NV_BALANCE, "1");
    reset(1, "75");
    fail_mode = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    assert(arms == 2 && first_alarm == alarm_at);
    contains(LAST_LID, "RAM fallback after:");
    reset(1, "75");
    fail_state = 1;
    delayed_open = 1;
    open_after = 0;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H") && !closed);
    reset(1, "75");
    fail_state = 1;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HM"));
    assert(arms == 2 && alarms == 2 && first_alarm == alarm_at);
    contains(LAST_LID, "RAM fallback after:");
    fixture(AC_ONLINE, "1");
    fixture(BAT_STATUS, "Full");
    reset(1, "100");
    fail_state = 1;
    open_after = 3;
    duration = 60;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HMM"));
    reset(1, "100");
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EAGAIN);
    assert(!strcmp(transitions, "HHH"));

    assert(!unlink(NV_BALANCE) && !unlink(NV_PRESERVE));
    fixture(POWER_DISK, "[platform] shutdown reboot suspend test_resume");
    fixture(BAT_STATUS, "Discharging");
    fixture(AC_ONLINE, "0");
    puts("FX507VV gated hybrid, RAM wake, disk restore, AC recheck, power loss and safe fallback passed");
}

static void test_deferred_snapshot(struct lid_watch *lid)
{
    const char *board = "/sys/class/dmi/id/board_name";
    const char *vendor = "/sys/class/dmi/id/sys_vendor";
    const char *gpu = "/sys/bus/pci/drivers/nvidia/0000:02:00.0/device";

    assert(!power_fx507vv_nvidia());
    fixture(board, "FX507VV");
    fixture(vendor, "ASUSTeK COMPUTER INC.");
    assert(!power_fx507vv_nvidia());
    fixture("/sys/bus/pci/drivers/nvidia/0000:01:00.0/device", "0x1234");
    assert(!power_fx507vv_nvidia());
    fixture(gpu, "0x28e0");
    fixture(vendor, "Another vendor");
    assert(!power_fx507vv_nvidia());
    fixture(vendor, "ASUSTeK COMPUTER INC.");
    fixture(board, "FX507VVX");
    assert(!power_fx507vv_nvidia());
    fixture(board, "FX507VV");
    assert(power_fx507vv_nvidia());
    test_powered_lid(lid);
    test_nvidia_hybrid(lid);

    // The failing sequence was a hybrid sleep with a live desktop on AC.
    // Avoid even selecting disk/suspend. Preserve the final open-lid veto.
    fixture(AC_ONLINE, "1");
    reset(1, "100");
    duration = 121;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    assert(alarms == 1 && alarm_at == 7300 && !wake_writes && !mode);
    contains(LAST_WAKE, "memory [s2idle] deep");
    reset(1, "100");
    assert(!power_suspend() && !strcmp(transitions, "M") && alarms == 1);
    reset(1, "100");
    no_alarm = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    contains(LAST_LID, "disk trigger: wake timer unavailable");
    reset(1, "100");
    cancel_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts);
    reset(1, "100");
    open_after = 0;
    ram_alarm = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "MD"));
    contains(LAST_LID, "disk trigger: deadline");
    reset(1, "100");
    ram_alarm = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
    fixture(AC_ONLINE, "0");

    reset(1, "90");
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "MMMD"));
    contains(LAST_LID, "disk trigger: repeated wakes");
    reset(1, "90");
    fail_state = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "MD"));
    contains(LAST_LID, "disk trigger: memory suspend failed");
    reset(1, "13");
    next_charge = "12";
    open_after = 0;
    ram_alarm = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "MD"));
    assert(alarms == 1 && alarm_at == 400);
    contains(LAST_LID, "disk trigger: battery reserve");
    reset(1, "12");
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    reset(1, "12");
    cancel_on_mode = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts && mode == 'D');
    reset(0, "90");
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M") && !alarms);

    // Removal or rebinding of the device must immediately lift the quirk.
    assert(!unlink(gpu) && !power_fx507vv_nvidia());
    reset(1, "90");
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H"));
    puts("FX507VV timed memory sleep, open veto, alarm, low battery and disk rescue passed");
}

static void test_device_log(struct lid_watch *lid)
{
    char line[2048];
    assert(power_read(POWER_LID_DEVICES, line, sizeof(line)) < 0);
    fixture("/proc/cmdline", "quiet -- planux.lid_devices=1");
    assert(!power_lid_devices_enabled());
    fixture("/proc/cmdline", "planux.lid_devices=1");
    fixture(TEST_SOURCE "name", "3-2");
    fixture(TEST_SOURCE "event_count", "7");
    fixture(TEST_SOURCE "wakeup_count", "3");
    fixture(TEST_OTHER "name", "rtc_cmos");
    fixture(TEST_OTHER "event_count", "6");
    fixture(TEST_OTHER "wakeup_count", "3");
    fixture(TEST_GPU, "suspended");
    reset(0, "60");
    sample_devices = 1;
    open_after = 2;
    duration = 12;
    first_irq = "143";
    assert(!power_suspend_later(still_closed, lid) && attempts == 2);
    assert(!power_read(POWER_LID_DEVICES, line, sizeof(line)));
    assert(strstr(line, "IRQ 143, handlers: xhci_hcd") && strstr(line, "IRQ 9"));
    assert(strstr(line, "early wakeup7 3-2 events=+2 wakeups=+1"));
    assert(strstr(line, "cycle wakeup7 3-2 events=+5 wakeups=+2"));
    assert(strstr(line, "cycle 0000:01:00.0 runtime=suspended->active"));
    assert(!strstr(line, "rtc_cmos") && strstr(line, "early rows=1 unavailable=1"));
    reset(0, "60");
    sample_devices = 2;
    assert(!power_suspend_later(still_closed, lid));
    assert(!power_read(POWER_LID_DEVICES, line, sizeof(line)));
    assert(strstr(line, "unavailable=1") && !strstr(line, "runtime="));
    sample_devices = 0;
    fixture(TEST_GPU, "active");
    reset(1, "60");
    restore = 1;
    assert(power_suspend_later(still_closed, lid) == 1);
    assert(!power_read(POWER_LID_DEVICES, line, sizeof(line)));
    assert(strstr(line, "disk-restored") && !strstr(line, "cycle rows="));
    fail_devices = 1;
    reset(0, "60");
    assert(!power_suspend_later(still_closed, lid));
    contains(POWER_LID_DEVICES, "disk-restored");
    fail_devices = 0;
    reset(0, "60");
    cancel_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid));
    assert(!power_read(POWER_LID_DEVICES, line, sizeof(line)));
    assert(strstr(line, "canceled") && !strstr(line, "events=") && !strstr(line, "IRQ"));
    fixture("/proc/cmdline", "quiet planux.hibernate_after=7200");
    puts("Optional lid device snapshots, early vs final wake and counter resets passed");
}

static void test_trace(struct lid_watch *lid)
{
    char line[512];
    assert(!trace_opens && !power_trace_phase("v1 broken"));
    fixture("/proc/cmdline", "quiet -- planux.lid_trace=1");
    assert(!power_lid_trace_enabled());
    fixture("/proc/cmdline", "planux.lid_trace=1");
    fixture(POWER_BOOT_ID, "11111111-1111-1111-1111-111111111111");
    fixture(PM_STATS "fail", "8");
    fixture(PM_STATS "last_failed_dev", "0000:01:00.0");
    fixture(PM_STATS "last_failed_step", "resume");
    fixture(PM_STATS "last_failed_errno", "-5");
    reset(0, "90");
    trace_test = 1;
    pm_fail_after = "9";
    fail_state = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EIO && trace_opens == 2);
    contains(POWER_LID_TRACE, " failed start=100 errno=5");
    contains(LID_HISTORY, "PM fail +1 (last step=resume dev=0000:01:00.0 errno=-5)");
    reset(0, "90");
    trace_fail_at = 4; // Lose completion, not the return value or the RAM history.
    assert(!power_suspend_later(still_closed, lid));
    contains(POWER_LID_TRACE, " pending ");
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, "PM fail"));
    fixture(POWER_BOOT_ID, "22222222-2222-2222-2222-222222222222");
    reset(0, "90");
    pm_fail_after = "0";
    open_after = 2;
    duration = 30;
    assert(!power_suspend_later(still_closed, lid) && attempts == 2 && trace_opens == 6);
    contains(POWER_LID_INCOMPLETE, "111111111111 pending ");
    contains(POWER_LID_TRACE, "222222222222 resumed ");
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, "PM fail"));
    pm_fail_after = NULL;
    reset(0, "90");
    closed = 0;
    assert(!power_suspend_later(still_closed, lid) && !attempts);
    contains(POWER_LID_TRACE, " canceled ");
    reset(0, "90");
    trace_test = 0;
    trace_fail_at = trace_opens + 1;
    assert(!power_suspend_later(still_closed, lid) && attempts == 1 && trace_opens == trace_fail_at);
    contains(POWER_LID_TRACE, " canceled ");
    fixture("/proc/cmdline", "quiet planux.hibernate_after=7200");
    puts("Lid checkpoints, simulated boot change, PM failure deltas and storage failure passed");
}

static void test_hardware_sleep(struct lid_watch *lid)
{
    const struct {
        const char *maximum, *before, *after, *expected;
    } cases[] = {
        {"90000000", "25000000000", "25017000000", "hardware sleep reported 17000000 us"},
        {"90000000", "4242", "4242", "hardware sleep reported 0 us"},
        {"0", "10", "10", NULL},          // Unsupported counter.
        {"bad", "10", "11", NULL},
        {"18446744073709551616", "10", "11", NULL},
        {"90000000", "bad", "11", NULL},
        {"90000000", "10", "-1", NULL},
        {"90000000", "10", "5", NULL},   // Counter reset.
        {"100", "10", "111", NULL},      // Out of range.
    };
    char line[384];
    fixture("/sys/power/suspend_stats/last_hw_sleep", "777777");
    for (size_t i = 0; i < sizeof(cases) / sizeof(cases[0]); ++i) {
        reset(0, "90");
        duration = 20;
        fixture(HW_MAX, cases[i].maximum);
        fixture(HW_TOTAL, cases[i].before);
        hw_after = cases[i].after;
        assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M"));
        assert(!power_read(LAST_WAKE, line, sizeof(line)) && strstr(line, "suspended 20000 ms"));
        if (cases[i].expected) assert(strstr(line, cases[i].expected));
        else assert(!strstr(line, "hardware sleep"));
    }
    // CPU software accounting is not a substitute for zero hardware residency.
    fixture(HW_MAX, "90000000");
    fixture(HW_TOTAL, "0");
    hw_after = "0";
    idle_after = "19000000";
    for (int reset_counter = 0; reset_counter < 2; ++reset_counter) {
        reset(0, "90");
        duration = 20;
        fixture(CPU0_TIME, reset_counter ? "20000000" : "1000000");
        assert(!power_suspend_later(still_closed, lid));
        assert(!power_read(LAST_WAKE, line, sizeof(line)) && strstr(line, "hardware sleep reported 0 us"));
        if (reset_counter) assert(!strstr(line, "CPU0"));
        else assert(strstr(line, "CPU0 s2idle software 18000000 us"));
    }
    // Report each firmware counter independently. A zero delta is valid,
    // whereas a reset, missing value or malformed number is not.
    hw_after = NULL;
    reset(0, "90");
    duration = 20;
    fixture(POWER_LPIT_CPU, "5000000000");
    fixture(POWER_LPIT_SYSTEM, "20");
    cpu_after = "5018000000";
    system_after = "20";
    assert(!power_suspend_later(still_closed, lid));
    assert(!power_read(LAST_WAKE, line, sizeof(line)));
    assert(strstr(line, "LPIT CPU 18000000 us") && strstr(line, "LPIT system 0 us"));
    reset(0, "90");
    duration = 20;
    cpu_after = "0";
    system_after = "19000020";
    assert(!power_suspend_later(still_closed, lid));
    assert(!power_read(LAST_WAKE, line, sizeof(line)));
    assert(!strstr(line, "LPIT CPU") && strstr(line, "LPIT system 19000000 us"));
    reset(0, "90");
    duration = 20;
    fixture(POWER_LPIT_CPU, "bad");
    cpu_after = "1";
    system_after = "-1";
    assert(!power_suspend_later(still_closed, lid));
    assert(!power_read(LAST_WAKE, line, sizeof(line)) && !strstr(line, "LPIT"));
    fixture(POWER_LPIT_SYSTEM, "0");
    cpu_after = system_after = "42";
    // Only the hybrid RAM path can compare s2idle counters across this call.
    fixture(HW_MAX, "90000000");
    for (int path = 0; path < 3; ++path) {
        int hybrid = path != 0;
        reset(hybrid, "90");
        restore = path == 2;
        fixture(POWER_LPIT_CPU, "10");
        fixture(POWER_LPIT_SYSTEM, "0");
        fixture("/sys/power/mem_sleep", hybrid ? "[s2idle] deep" : "s2idle [deep]");
        fixture(CPU0_TIME, "0");
        fixture(HW_TOTAL, "20");
        hw_after = "430";
        duration = 20;
        assert(power_suspend_later(still_closed, lid) == restore);
        assert(!strcmp(transitions, hybrid ? "H" : "M"));
        assert(!power_read(LAST_WAKE, line, sizeof(line)));
        if (hybrid && !restore) {
            assert(strstr(line, "CPU0 s2idle software 19000000 us"));
            assert(strstr(line, "hardware sleep reported 410 us"));
            assert(strstr(line, "LPIT CPU 32 us") && strstr(line, "LPIT system 42 us"));
        } else assert(!strstr(line, "hardware sleep") && !strstr(line, "LPIT") && !strstr(line, "CPU0"));
    }
    // A 0.3 Wh drop over 606 s is about 1.78 W. No extra alarm.
    for (int scenario = 0; scenario < 10; ++scenario) {
        reset(1, "90");
        fixture("/proc/cmdline", scenario == 1 ? "quiet" : "planux.lid_zero_mw=1000");
        fixture(HW_MAX, "3600000000");
        fixture(HW_TOTAL, "10");
        fixture(POWER_LPIT_SYSTEM, "10");
        hw_after = scenario == 2 ? "11" : "10";
        system_after = scenario == 3 ? "11" : scenario == 4 ? "bad" : scenario == 9 ? "0" : "10";
        fixture("/sys/class/power_supply/BAT0/energy_now", scenario == 5 ? "65000000" : "65280000");
        duration = scenario == 6 ? 599 : 600;
        open_after = scenario == 7 ? 1 : 2;
        ac_after = scenario == 8 ? 1 : 0;
        int rc = power_suspend_later(still_closed, lid);
        if (!scenario) {
            assert(rc == 1 && !strcmp(transitions, "HD") && alarms == 1);
            contains(LAST_LID, "disk trigger: zero HW/LPIT system");
        } else assert(!rc && !strcmp(transitions, scenario == 7 ? "H" : "HH"));
        fixture(AC_ONLINE, "0");
    }
    fixture("/proc/cmdline", "quiet planux.hibernate_after=7200");
    idle_after = NULL;
    assert(!unlink(CPU0_TIME));
    cpu_after = system_after = NULL;
    assert(!unlink(POWER_LPIT_CPU) && !unlink(POWER_LPIT_SYSTEM));
    hw_after = NULL;
    assert(!unlink(HW_TOTAL) && !unlink(HW_MAX));
    puts("Per-suspend hardware counter, reset, unsupported and stale readings passed");
}

static void test_display_recovery(void)
{
    unsigned long keys[BIT_ARRAY(KEY_MAX)] = {0};
    const int chord[] = {KEY_LEFTSHIFT, KEY_RIGHTCTRL, KEY_LEFTALT, KEY_B};
    for (size_t i = 0; i < sizeof(chord) / sizeof(*chord); i++) {
        assert(!recovery_chord(keys));
        keys[chord[i] / BIT_WIDTH] |= 1UL << (chord[i] % BIT_WIDTH);
    }
    assert(recovery_chord(keys));
    keys[KEY_LEFTMETA / BIT_WIDTH] |= 1UL << (KEY_LEFTMETA % BIT_WIDTH);
    assert(!recovery_chord(keys));
    for (int mode = 0; mode < 4; ++mode) {
        int peer[2];
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, peer));
        watch_display(peer[0], mode != 0);
        char packet;
        if (mode) {
            assert(recv(peer[1], &packet, 1, 0) < 0 && errno == EAGAIN);
            if (mode == 3) {
                display_started -= LOCK_TIMEOUT_MS;
                check_display(0);
                contains("/dev/kmsg", "stage=lock-timeout");
            } else {
                assert(send(peer[1], mode == 1 ? "L" : "X", 1, 0) == 1);
                check_display(POLLIN);
            }
        }
        if (mode < 2) {
            assert(recv(peer[1], &packet, 1, 0) == 1 && packet == (mode ? 'R' : 'W'));
            assert(send(peer[1], mode ? "B" : "K", 1, 0) == 1);
            check_display(POLLIN);
            contains("/dev/kmsg", "panel stage=readback");
        }
        assert(display_peer.fd < 0);
        close(peer[1]);
    }
    for (int mode = 0; mode < 6; ++mode) {
        int peer[2];
        assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0, peer));
        watch_display(peer[0], mode == 5);
        char packet;
        if (mode == 5) {
            assert(send(peer[1], "L", 1, 0) == 1);
            check_display(POLLIN);
            assert(recv(peer[1], &packet, 1, 0) == 1 && packet == 'R');
        } else {
            assert(recv(peer[1], &packet, 1, 0) == 1 && packet == 'W');
            display_started -= 100;
            long long start = display_started;
            assert(send(peer[1], "A", 1, 0) == 1);
            check_display(POLLIN);
            assert(display_peer.fd >= 0 && display_started == start);
            contains("/dev/kmsg", "<3>planux-powerd: display stage=retained-frame-failed");
        }
        if (mode == 1) {
            display_started -= LOCK_TIMEOUT_MS;
            check_display(0);
            contains("/dev/kmsg", "<3>planux-powerd: display stage=rebuild-timeout");
        } else {
            const char *reply = mode == 0 ? "B" : mode == 2 ? "A" : mode == 3 ? "F" : "K";
            assert(send(peer[1], reply, 1, 0) == 1);
            check_display(POLLIN);
            contains("/dev/kmsg", mode ? "<3>planux-powerd: display stage=readback-failed" : "panel stage=readback");
        }
        assert(display_peer.fd < 0);
        close(peer[1]);
    }
    puts("Emergency chord, lock receipt, rebuild progress, rejection and deadline passed");
}

static void test_direct_hibernate(void)
{
    reset(1, "8");
    fixture(LAST_WAKE, "previous wake");
    skip_restore = 1;
    assert(power_hibernate() < 0 && errno == EIO && !strcmp(transitions, "D"));
    contains(LAST_WAKE, "previous wake");

    reset(1, "8");
    fixture(POWER_RESTORES, "4"); // mock resets the counter to 1
    assert(power_hibernate() < 0 && errno == EIO && attempts == 1);
    contains(LAST_WAKE, "previous wake");

    reset(1, "8");
    fixture(POWER_RESTORES, "invalid");
    assert(power_hibernate() < 0 && errno == EIO && !arms && !attempts);
    reset(1, "8");
    interrupt_count = 1;
    assert(power_hibernate() < 0 && errno == EBUSY && arms == 1 && !attempts);
    contains(LAST_WAKE, "previous wake");

    reset(1, "8");
    assert(!power_hibernate() && arms == 1 && !strcmp(transitions, "D"));
    contains(LAST_WAKE, ": disk,");
    puts("Direct hibernation: rollback, counter reset, invalid evidence, wake race and restore passed");
}

int main(void)
{
    int pipes[2];
    assert(!pipe2(pipes, O_NONBLOCK | O_CLOEXEC));
    struct lid_watch *lid = &switch_watch;
    lid->fd = pipes[0];
    event_writer = pipes[1];
    // Never inherit a night of AC inactivity on unplug. A charger also
    // vetoes an already queued automatic request, even during battery drain.
    reset(1, "90");
    fixture(BAT_STATUS, "Discharging");
    fixture(AC_ONLINE, "1");
    assert(!idle_deadline(power_battery(), 0, 100, 7200));
    fixture("/dev/kmsg", "");
    assert(!automatic_hibernate(HIBERNATE_IDLE) && !attempts);
    contains("/dev/kmsg", "hibernate canceled reason=idle ac=1");
    assert(!automatic_hibernate(HIBERNATE_LOW) && !attempts);
    fixture(AC_ONLINE, "0");
    assert(idle_deadline(power_battery(), 30000, 100, 7200) == 37200);
    assert(idle_deadline(power_battery(), 30000, 30100, 7200) == 37300);
    assert(!idle_deadline((struct battery){0}, 0, 100, 7200));
    assert(!automatic_hibernate(HIBERNATE_IDLE) && !strcmp(transitions, "D"));
    contains("/dev/kmsg", "hibernate request reason=idle ac=0");
    reset(1, "1");
    assert(!automatic_hibernate(HIBERNATE_LOW) && !strcmp(transitions, "D"));
    contains("/dev/kmsg", "hibernate request reason=critical ac=0");
    test_display_recovery();
    test_lid(lid);
    test_wake_sources(lid);
    test_mouse_pm(lid);
    test_wake_combinations();
    test_closed_wakes(lid);
    test_resume(lid);
    test_cycles(lid);
    test_storage_protection(lid);
    test_direct_hibernate();
    test_deferred_snapshot(lid);
    test_hardware_sleep(lid);
    test_device_log(lid);
    test_trace(lid);
    reset(0, "90");
    duration = 20;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "M") && !alarms);
    contains(LAST_WAKE, "memory [s2idle] deep, suspended 20000 ms, IRQ 9");
    contains(LAST_WAKE, "entry+resume 6000 ms");
    contains(LAST_LID, "resumed");
    contains(LAST_LID, "elapsed 26 s, suspended 20000 ms, battery drop 20000 uWh");
    assert(!settle_polls);
    char line[256];
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, " mW"));
    reset(0, "90");
    duration = 600;
    assert(!power_suspend_later(still_closed, lid));
    contains(LAST_LID, "battery drop 20000 uWh (~119 mW over lid interval)");
    char history[HISTORY_ROWS * HISTORY_ROW_SIZE + 1];
    assert(!power_read(LID_HISTORY, history, sizeof(history)));
    unsigned rows = 1;
    for (char *c = history; *c; ++c) if (*c == '\n') rows++;
    assert(rows == HISTORY_ROWS);
    *strchr(history, '\n') = 0;
    assert(strstr(history, "~119 mW") && strstr(history, "memory [s2idle] deep"));
    fail_history = 1;
    reset(0, "90");
    duration = 10;
    assert(!power_suspend_later(still_closed, lid));
    contains(LAST_LID, "suspended 10000 ms");
    contains(LID_HISTORY, "~119 mW");
    fail_history = 0;
    puts("Paired lid history, bounded retention and ENOSPC isolation passed");
    // The simulated gauge always wakes at 64980000 uWh. Full-scale
    // plateaus and counter corrections must never look like zero watts.
    const char *gauge[][2] = {
        {"64980000", "battery gauge unchanged at 64980000 uWh, no estimate"},
        {"64970000", "inconsistent battery readings, no estimate"},
        {"64980001", "battery drop 1 uWh"}
    };
    for (size_t i = 0; i < sizeof(gauge) / sizeof(gauge[0]); ++i) {
        reset(0, "100");
        duration = 900;
        fixture("/sys/class/power_supply/BAT0/energy_now", gauge[i][0]);
        assert(!power_suspend_later(still_closed, lid));
        contains(LAST_LID, gauge[i][1]);
        assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, " mW"));
    }
    reset(0, "90");
    duration = 600;
    open_after = 2;
    assert(!power_suspend_later(still_closed, lid) && attempts == 2);
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, " mW"));
    reset(0, "90");
    int lease[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, lease));
    power_set_sleep_lease(lease[0]);
    notify_peer = lease[1];
    open_after = 0;
    delayed_open = 2;
    duration = 15;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "MM"));
    assert(notified == 4 && settle_polls == 2 && !closed);
    contains(LAST_WAKE, "entry+resume 6000 ms, lock notified +17000 us");
    close(lease[0]);
    close(lease[1]);
    reset(0, "90");
    cancel_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts);
    contains(LAST_LID, "sleep canceled");
    reset(0, "90");
    fail_count = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EIO && !attempts);
    reset(0, "90");
    interrupt_count = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && arms == 3 && !attempts);
    reset(0, "90");
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) < 0 && !strcmp(transitions, "MMM"));
    contains(LAST_LID, "repeated rapid wakes");
    reset(0, "40");
    open_after = 2;
    duration = 5;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "MM"));
    reset(0, "5");
    fail_state = 1;
    assert(power_suspend_later(still_closed, lid) < 0 && errno == EIO && !strcmp(transitions, "M"));
    contains(LAST_LID, "sleep failed");

    reset(1, "90");
    duration = -1;
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HD"));
    assert(alarms == 1 && arms == 2 && alarm_at == 7300);
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, " mW"));
    reset(1, "75");
    duration = -1;
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HHD"));
    assert(alarms == 2 && arms == 3 && alarm_at == 7300);
    contains(LAST_LID, "restored from disk, wakes 3");
    reset(1, "90");
    open_after = 0;
    duration = -1;
    delayed_open = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H") && !closed);
    reset(1, "90");
    open_after = 0;
    delayed_open = 3;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "HHH") && !closed);
    reset(1, "90");
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HHHD"));
    reset(1, "8");
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D") && !alarms);
    reset(1, "7");
    cancel_on_arm = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts);
    reset(1, "7");
    cancel_on_mode = 1;
    assert(!power_suspend_later(still_closed, lid) && !attempts && mode == 'D');
    contains(LAST_LID, "sleep canceled");
    reset(1, "unknown");
    assert(!power_suspend_later(still_closed, lid) && alarm_at == 400);
    reset(1, "15");
    assert(!power_suspend_later(still_closed, lid) && alarm_at == 400);
    reset(1, "30");
    assert(!power_suspend_later(still_closed, lid) && alarm_at == 1000);
    reset(1, "50");
    assert(!power_suspend_later(still_closed, lid) && alarm_at == 1900);
    reset(1, "90");
    no_alarm = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "D"));
    contains(LAST_LID, "disk trigger: wake timer unavailable");
    reset(1, "90");
    fail_state = 1;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "HD"));
    reset(1, "90");
    fail_state = 1;
    delayed_open = 1;
    assert(!power_suspend_later(still_closed, lid) && !strcmp(transitions, "H") && !closed);
    reset(1, "90");
    restore = 1;
    open_after = 0;
    assert(power_suspend_later(still_closed, lid) == 1 && !strcmp(transitions, "H"));
    reset(1, "90");
    assert(!power_suspend_later(NULL, NULL) && !strcmp(transitions, "H"));
    reset(1, "90");
    int lock = lock_transition();
    assert(lock >= 0 && power_suspend_later(still_closed, lid) < 0 && !attempts);
    contains(LAST_LID, "sleep transition unavailable");
    close(lock);
    reset(1, "90");
    int peer[2];
    assert(!socketpair(AF_UNIX, SOCK_SEQPACKET, 0, peer));
    power_set_sleep_lease(peer[0]);
    assert(send(peer[1], "X", 1, 0) == 1);
    assert(power_suspend_later(still_closed, lid) < 0 && errno == ECANCELED && !attempts && !mode);
    close(peer[0]);
    close(peer[1]);
    reset(1, "90");
    fixture("/sys/class/power_supply/mouse/scope", "System");
    assert(!power_suspend_later(still_closed, lid) && alarm_at == 400);
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, "battery drop"));
    fixture("/sys/class/power_supply/mouse/scope", "Device");
    reset(0, "90");
    fixture("/sys/class/power_supply/BAT0/status", "Full");
    assert(!power_suspend_later(still_closed, lid));
    assert(!power_read(LAST_LID, line, sizeof(line)) && !strstr(line, "battery drop"));
    reset(0, "90");
    fixture(BAT_STATUS, "Discharging");
    closed = 0;
    fail_state = 1;
    open_after = 2;
    duration = 12;
    assert(!pipe2(input, O_NONBLOCK | O_CLOEXEC));
    char *argv[] = {"planux-powerd", NULL};
    assert(!powerd_main(1, argv) && input_polls == 10 && !strcmp(transitions, "MMM"));
    contains(LAST_LID, "suspended 12000 ms");
    assert(stopping);
    char *once[] = {"planux-powerd", "--lock-desktop", "--next-ac-check=90", NULL};
    assert(!powerd_main(3, once));
    once[1] = "--placement-only";
    assert(powerd_main(3, once) == 2);
    once[1] = "--lock-desktop";
    once[2] = "--next-ac-check=0";
    assert(powerd_main(3, once) == 2);
    close(lid->fd);
    close(event_writer);
    puts("256 lid cycles, 32 wake switch combinations, retry EPP, long sleeps, late opens, lock, wake accounting and disk fallback passed");
}
