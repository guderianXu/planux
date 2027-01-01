#ifndef PLANUX_POWER_H
#define PLANUX_POWER_H

#include <stddef.h>
#include <stdint.h>
#include <time.h>

/* Cumulative ACPI LPIT values. The firmware chooses the underlying counters. */
#define POWER_LPIT_CPU "/sys/devices/system/cpu/cpuidle/low_power_idle_cpu_residency_us"
#define POWER_LPIT_SYSTEM "/sys/devices/system/cpu/cpuidle/low_power_idle_system_residency_us"

#define POWER_LID_USB "/run/planux-lid-usb"
unsigned power_lid_usb_mode(void);
#define POWER_LID_DEVICES "/run/planux-lid-devices"
int power_lid_devices_enabled(void);
#define POWER_LID_TRACE "/var/log/planux-lid.state"
#define POWER_LID_INCOMPLETE POWER_LID_TRACE ".incomplete"
#define POWER_BOOT_ID "/proc/sys/kernel/random/boot_id"
int power_lid_trace_enabled(void);
const char *power_trace_phase(const char *row);

/* CPU0 software idle accounting, never a platform residency estimate. */
struct power_idle_sample {
    unsigned mask;
    uint64_t time_us[16];
};
void power_sample_cpu0(const char *root, struct power_idle_sample *sample);

struct battery {
    int present;
    int discharging;
    int external_power; /* A charger can be online while the battery drains. */
    int critical;
    int lid_reserve; /* Leave headroom for writing the image with the lid closed. */
    int capacity; /* Lowest system battery percentage, -1 if unknown. */
};

int power_read(const char *path, char *value, size_t size);
void power_enable_swap(void);
int power_can_hibernate(void);
int power_fx507vv_nvidia(void);
const char *power_nvidia_hybrid_blocker(void);
const char *power_hibernate_blocker(void);
void power_set_sleep_lease(int fd);
void power_lid_status(const char *stage, int error);
/* Read-only inventory of recognized per-device wake switches, not wake causes. */
void power_lid_wake_info(char *value, size_t size);
const char *power_lid_filter_status(void);
struct battery power_battery(void);
time_t power_uptime(void);
unsigned int power_delay(void);
unsigned int power_lid_budget_mwh(void);
unsigned power_lid_zero_mw(void);
int power_suspend(void);
int power_hibernate(void);
/* A positive timeout lets late firmware events cancel a retry immediately. */
typedef int (*power_lid_check)(void *lid, int timeout_ms);
int power_suspend_later(power_lid_check lid_closed, void *lid);
/* One physical close, including retries with a new lock receipt. */
struct lid_progress {
    int saw_ac;
    int long_sleep;
};
int power_suspend_tracked(power_lid_check lid_closed, void *lid, time_t deadline,
                          time_t ac_check, struct lid_progress *progress);
int power_suspend_by(power_lid_check lid_closed, void *lid, time_t deadline, time_t ac_check);

#endif
