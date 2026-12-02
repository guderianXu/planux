#include "power.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <linux/input.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define MAX_INPUTS 64
#define CHECK_SECONDS 10
#define RETRY_SECONDS 60
#define BIT_WIDTH (sizeof(unsigned long) * CHAR_BIT)
#define BIT_ARRAY(max) ((max) / BIT_WIDTH + 1)

struct input_device {
    char path[64];
    int lid;
    int activity;
    int closed;
    time_t retry_at;
};

static int has_bit(const unsigned long *bits, unsigned int bit)
{
    return (bits[bit / BIT_WIDTH] >> (bit % BIT_WIDTH)) & 1UL;
}

static int read_lid(void *device)
{
    int fd = *(int *)device;
    unsigned long switches[BIT_ARRAY(SW_MAX)] = {0};
    if (ioctl(fd, EVIOCGSW(sizeof(switches)), switches) < 0) return -1;
    return has_bit(switches, SW_LID);
}

static int still_closed(void *device)
{
    return read_lid(device) == 1;
}

static int is_lid(int fd)
{
    unsigned long switches[BIT_ARRAY(SW_MAX)] = {0};
    return ioctl(fd, EVIOCGBIT(EV_SW, sizeof(switches)), switches) >= 0 &&
           has_bit(switches, SW_LID);
}

static int is_activity_device(int fd)
{
    unsigned long keys[BIT_ARRAY(KEY_MAX)] = {0};
    if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys) < 0) return 0;
    return has_bit(keys, KEY_A) || has_bit(keys, BTN_LEFT) ||
           has_bit(keys, BTN_TOUCH) || has_bit(keys, BTN_TOOL_FINGER);
}

static void scan_inputs(struct pollfd *polls, struct input_device *inputs)
{
    glob_t paths = {0};
    if (glob("/dev/input/event*", 0, NULL, &paths) != 0) {
        globfree(&paths);
        return;
    }
    for (size_t i = 0; i < paths.gl_pathc; i++) {
        const char *path = paths.gl_pathv[i];
        if (strlen(path) >= sizeof(inputs[0].path)) continue;
        int slot = -1, existing = 0;
        for (int n = 0; n < MAX_INPUTS; n++) {
            if (polls[n].fd < 0 && slot < 0) slot = n;
            if (polls[n].fd >= 0 && strcmp(inputs[n].path, path) == 0)
                existing = 1;
        }
        if (slot < 0 || existing) continue;
        int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (fd < 0) continue;
        int lid = is_lid(fd), activity = is_activity_device(fd);
        if (!lid && !activity) {
            close(fd);
            continue;
        }
        strcpy(inputs[slot].path, path);
        inputs[slot].lid = lid;
        inputs[slot].activity = activity;
        inputs[slot].closed = 0;
        inputs[slot].retry_at = 0;
        polls[slot] = (struct pollfd){.fd = fd, .events = POLLIN};
    }
    globfree(&paths);
}

static time_t awake_time(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return now.tv_sec;
}

static void collect_input(struct pollfd *polls, struct input_device *inputs,
                          time_t *last_activity)
{
    for (int i = 0; i < MAX_INPUTS; i++) {
        if (polls[i].fd < 0) continue;
        if (polls[i].revents & (POLLERR | POLLHUP | POLLNVAL)) {
            close(polls[i].fd);
            polls[i].fd = -1;
            continue;
        }
        if (!(polls[i].revents & POLLIN)) continue;
        struct input_event event;
        while (read(polls[i].fd, &event, sizeof(event)) == sizeof(event)) {
            if ((inputs[i].activity &&
                 (event.type == EV_KEY || event.type == EV_REL || event.type == EV_ABS)) ||
                (inputs[i].lid && event.type == EV_SW && event.code == SW_LID)) {
                *last_activity = awake_time();
            }
        }
    }
}

int main(void)
{
    struct pollfd polls[MAX_INPUTS];
    struct input_device inputs[MAX_INPUTS] = {0};
    for (int i = 0; i < MAX_INPUTS; i++) polls[i].fd = -1;
    const unsigned int delay = power_delay();
    time_t next_check = 0, retry_at = 0, last_activity = awake_time();
    int critical_handled = 0, activity_present = 0;
    struct battery battery = {0};

    for (;;) {
        time_t now = awake_time();
        if (now >= next_check) {
            scan_inputs(polls, inputs);
            battery = power_battery();
            if (!battery.critical) critical_handled = 0;
            next_check = now + CHECK_SECONDS;
        }

        int lid = -1, any_activity = 0, any_lid = 0;
        for (int i = 0; i < MAX_INPUTS; i++) {
            if (polls[i].fd < 0) continue;
            if (inputs[i].activity) any_activity = 1;
            if (!inputs[i].lid) continue;
            any_lid = 1;
            int closed = read_lid(&polls[i].fd) == 1;
            if (!closed) inputs[i].retry_at = 0;
            int retry = inputs[i].retry_at && now >= inputs[i].retry_at;
            if (closed && (!inputs[i].closed || retry) && lid < 0) lid = i;
            inputs[i].closed = closed;
        }
        if (any_activity && any_lid && !activity_present) last_activity = now;
        activity_present = any_activity && any_lid;

        int critical = battery.critical && !critical_handled && now >= retry_at;
        int inactive = activity_present && now - last_activity >= delay && now >= retry_at;
        if ((critical || inactive) && power_can_hibernate()) {
            fprintf(stderr, "Planux: hibernating (%s)\n",
                    critical ? "critical battery" : "inactivity");
            if (power_hibernate() < 0) {
                perror("Planux: hibernate");
                retry_at = awake_time() + RETRY_SECONDS;
            } else if (battery.critical) {
                critical_handled = 1;
            }
            last_activity = awake_time();
            next_check = 0;
            continue;
        }
        if (lid >= 0) {
            fprintf(stderr, "Planux: lid closed, suspending\n");
            int result = power_suspend_later(still_closed, &polls[lid].fd);
            if (result < 0)
                perror("Planux: lid suspend");
            if (result > 0 && power_battery().critical) critical_handled = 1;
            // An open lid after wake also prevents a queued close from sleeping again.
            inputs[lid].closed = still_closed(&polls[lid].fd);
            last_activity = awake_time();
            inputs[lid].retry_at = result < 0 && inputs[lid].closed ?
                                   last_activity + RETRY_SECONDS : 0;
            next_check = 0;
            continue;
        }

        int timeout = (int)(next_check > now ? next_check - now : 0) * 1000;
        if (activity_present && power_can_hibernate()) {
            time_t idle_in = last_activity + delay - now;
            if (idle_in >= 0 && idle_in * 1000 < timeout)
                timeout = (int)(idle_in * 1000);
        }
        int ready = poll(polls, MAX_INPUTS, timeout);
        if (ready > 0) collect_input(polls, inputs, &last_activity);
        if (ready < 0 && errno != EINTR) {
            perror("Planux: poll input");
            sleep(1);
        }
    }
}
