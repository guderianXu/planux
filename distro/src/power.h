#ifndef PLANUX_POWER_H
#define PLANUX_POWER_H

#include <stddef.h>
#include <time.h>

struct battery {
    int present;
    int discharging;
    int critical;
};

int power_read(const char *path, char *value, size_t size);
void power_enable_swap(void);
int power_can_hibernate(void);
void power_set_sleep_lease(int fd);
struct battery power_battery(void);
time_t power_uptime(void);
unsigned int power_delay(void);
int power_suspend(void);
int power_hibernate(void);
int power_suspend_later(int (*lid_closed)(void *), void *lid);

#endif
