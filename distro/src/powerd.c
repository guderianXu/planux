#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "power.h"
#include "idle-epp.h"
#include "idle-placement.h"
#include "desktop-account.h"

#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <limits.h>
#include <linux/input.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <sys/file.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#define MAX_INPUTS 64
#define CHECK_SECONDS 10
#define RETRY_SECONDS 60
#define LOCK_TIMEOUT_MS 8000
#define DESKTOP_LOCK_SOCKET "/run/planux-session/sleep-lock.sock"
#define BIT_WIDTH (sizeof(unsigned long) * CHAR_BIT)
#define BIT_ARRAY(max) ((max) / BIT_WIDTH + 1)

struct input_device {
    char path[64];
    int lid;
    int activity;
    int closed;
    time_t retry_at;
};

enum sleep_request { SUSPEND_SESSION, SUSPEND_LID, HIBERNATE_SESSION };

static int trusted_compositor(int fd)
{
    const struct passwd *account = desktop_account();
    struct ucred peer;
    socklen_t size = sizeof(peer);
    if (!account || account->pw_uid == 0 ||
        getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) < 0 ||
        size != sizeof(peer) || peer.uid != account->pw_uid || peer.pid <= 0)
        return 0;
    char path[64];
    snprintf(path, sizeof(path), "/proc/%ld/exe", (long)peer.pid);
    struct stat running, installed;
    if (stat(path, &running) < 0) return 0;
    return stat("/usr/bin/plaos-desktop-compositor", &installed) == 0 &&
        S_ISREG(installed.st_mode) && installed.st_uid == 0 && !(installed.st_mode & 022) &&
        running.st_dev == installed.st_dev && running.st_ino == installed.st_ino;
}

static int request_lock(void)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = DESKTOP_LOCK_SOCKET};
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    int error;
    if (connect(fd, (struct sockaddr *)&address, sizeof(address)) < 0) {
        error = errno;
    } else if (!trusted_compositor(fd)) {
        error = EACCES;
    } else {
        struct pollfd pending = {.fd = fd, .events = POLLIN};
        int count = poll(&pending, 1, LOCK_TIMEOUT_MS);
        char ack[2];
        if (count > 0 && pending.revents == POLLIN && recv(fd, ack, sizeof(ack), 0) == 1 &&
            ack[0] == 'L')
            return fd;
        error = count == 0 ? ETIMEDOUT : ECANCELED;
    }
    close(fd);
    errno = error;
    return -1;
}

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

static int sleep_with_lock(int required, enum sleep_request request, int *lid)
{
    int lease = required ? request_lock() : -1;
    if (required && lease < 0) {
        perror("Planux: desktop lock not confirmed");
        return -1;
    }
    if (lease >= 0)
        fprintf(stderr, "Planux: all active displays presented the lock screen\n");
    power_set_sleep_lease(lease);
    int result;
    switch (request) {
        case SUSPEND_LID: result = power_suspend_later(still_closed, lid); break;
        case HIBERNATE_SESSION: result = power_hibernate(); break;
        default: result = power_suspend(); break;
    }
    int error = errno;
    power_set_sleep_lease(-1);
    if (lease >= 0) close(lease);
    errno = error;
    return result;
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

static volatile sig_atomic_t stopping, wake_requested;

static void placement_signal(int sig)
{
    if (sig == SIGUSR1) wake_requested = 1;
    else stopping = 1;
}

int main(int argc, char **argv)
{
    if (argc == 2 && (strcmp(argv[1], "--suspend-session") == 0 ||
                      strcmp(argv[1], "--hibernate-session") == 0)) {
        enum sleep_request request = strcmp(argv[1], "--hibernate-session") == 0 ?
                                     HIBERNATE_SESSION : SUSPEND_SESSION;
        if (sleep_with_lock(1, request, NULL) < 0) {
            perror("Planux: desktop sleep");
            return 1;
        }
        return 0;
    }
    int desktop_lock = argc == 2 && strcmp(argv[1], "--lock-desktop") == 0;
    /* A live upgrade can run placement alone until init starts the new
       power daemon. Never run a second lid, EPP or sleep controller. */
    int placement_only = argc == 2 && !strcmp(argv[1], "--placement-only");
    if (argc != 1 && !desktop_lock && !placement_only) return 2;
    int lock = open("/run/planux-placement.lock", O_CREAT | O_RDWR | O_NOFOLLOW | O_CLOEXEC, 0600);
    int placement = lock >= 0 && !flock(lock, LOCK_EX | LOCK_NB);
    if (placement_only && !placement) return 1;
    struct sigaction action = {.sa_handler = placement_signal};
    sigemptyset(&action.sa_mask);
    sigaction(SIGINT, &action, NULL);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGUSR1, &action, NULL);
    struct idle_group group = {0};
    struct pollfd polls[MAX_INPUTS];
    struct input_device inputs[MAX_INPUTS] = {0};
    for (int i = 0; i < MAX_INPUTS; i++) polls[i].fd = -1;
    const unsigned int delay = power_delay();
    time_t next_check = 0, next_load = 0, retry_at = 0, last_activity = awake_time();
    int critical_handled = 0, activity_present = 0;
    struct battery battery = {0};
    struct idle_epp epp = {0};
    int low_load = 0;

    while (!stopping) {
        time_t now = awake_time();
        if (wake_requested) { wake_requested = 0; last_activity = now; }
        if (now >= next_check) {
            scan_inputs(polls, inputs);
            if (!placement_only) battery = power_battery();
            if (!battery.critical) critical_handled = 0;
            next_check = now + CHECK_SECONDS;
        }
        if (now >= next_load) {
            low_load = idle_load_low();
            next_load = now + CHECK_SECONDS;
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

        int eligible = placement && any_activity && low_load && lid < 0 &&
                       now - last_activity >= 15 &&
                       idle_matches("/sys/firmware/acpi/platform_profile", "balanced");
        idle_placement(&group, eligible);
        if (group.active && next_load > now + 2) next_load = now + 2;
        time_t wake = next_check < next_load ? next_check : next_load;
        if (any_activity && low_load && now < last_activity + 15 && wake > last_activity + 15)
            wake = last_activity + 15;
        if (placement_only) {
            int ready = poll(polls, MAX_INPUTS, (int)(wake - now) * 1000);
            if (ready > 0) collect_input(polls, inputs, &last_activity);
            if (ready < 0 && errno != EINTR) break;
            continue;
        }
        int quiet = any_activity && low_load && now - last_activity >= (battery.discharging ? 20 : 60);
        idle_update(&epp, quiet && idle_matches("/sys/firmware/acpi/platform_profile", "balanced")
                    && idle_matches("/sys/devices/system/cpu/intel_pstate/status", "active"),
                    IDLE_POLICIES);
        int critical = battery.critical && !critical_handled && now >= retry_at;
        int inactive = activity_present && now - last_activity >= delay && now >= retry_at;
        if ((critical || inactive) && power_can_hibernate()) {
            idle_restore(&group);
            idle_update(&epp, 0, IDLE_POLICIES);
            fprintf(stderr, "Planux: hibernating (%s)\n",
                    critical ? "critical battery" : "inactivity");
            if (sleep_with_lock(desktop_lock, HIBERNATE_SESSION, NULL) < 0) {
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
            idle_restore(&group);
            idle_update(&epp, 0, IDLE_POLICIES);
            fprintf(stderr, "Planux: lid closed, suspending\n");
            int result = sleep_with_lock(desktop_lock, SUSPEND_LID, &polls[lid].fd);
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

        int timeout = (int)(wake > now ? wake - now : 0) * 1000;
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
    idle_restore(&group);
    idle_update(&epp, 0, IDLE_POLICIES);
    return 0;
}
