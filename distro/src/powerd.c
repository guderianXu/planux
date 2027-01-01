#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "power.h"
#include "idle-epp.h"
#include "idle-placement.h"
#include "desktop-account.h"
#include "sleep-peer.h"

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
#include <stdlib.h>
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
#define LID_CLOSE_MS 180
#define LID_REOPEN_MS 1000
#define DESKTOP_LOCK_SOCKET "/run/planux-session/sleep-lock.sock"
#define BIT_WIDTH (sizeof(unsigned long) * CHAR_BIT)
#define BIT_ARRAY(max) ((max) / BIT_WIDTH + 1)

struct input_device {
    char path[64];
    char lid_state[64];
    int lid;
    int activity;
    int closed;
    int firmware_open;
    long long due_ms;
    time_t save_deadline;
    unsigned failures;
    struct lid_progress progress;
};

// One physical close owns a request from lock acquisition through resume.
// A later close must never reuse its lock receipt or hibernation deadline.
struct lid_watch {
    int fd;
    const char *state;
    time_t save_deadline;
    time_t ac_check;
    struct lid_progress *progress;
    int canceled;
    int firmware_open;
};

enum sleep_request { SUSPEND_SESSION, SUSPEND_LID, HIBERNATE_SESSION, HIBERNATE_IDLE, HIBERNATE_LOW };

static int on_battery(struct battery b)
{
    return b.present && b.discharging && !b.external_power;
}

// Keep the CPU idle clock independent of the battery-only sleep timer.
static time_t idle_deadline(struct battery b, time_t unplugged, time_t activity, unsigned delay)
{
    if (!on_battery(b)) return 0;
    return (unplugged > activity ? unplugged : activity) + delay;
}

static int automatic_hibernate(enum sleep_request request)
{
    // The adapter may have been connected while the desktop was locking.
    struct battery b = power_battery();
    int allowed = request == HIBERNATE_LOW ? b.critical : on_battery(b);
    int fd = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd >= 0) {
        dprintf(fd, "<5>planux-powerd: hibernate %s reason=%s ac=%d discharging=%d capacity=%d\n",
                allowed ? "request" : "canceled", request == HIBERNATE_LOW ? "critical" : "idle",
                b.external_power, b.discharging, b.capacity);
        close(fd);
    }
    return allowed ? power_hibernate() : 0;
}
static volatile sig_atomic_t stopping, wake_requested;

static int trusted_compositor(int fd)
{
    const struct passwd *account = desktop_account();
    return account && account->pw_uid &&
        sleep_peer_is(fd, account->pw_uid, "/usr/bin/plaos-desktop-compositor");
}

static int has_bit(const unsigned long *bits, unsigned int bit)
{
    return (bits[bit / BIT_WIDTH] >> (bit % BIT_WIDTH)) & 1UL;
}

static int read_lid(int fd)
{
    unsigned long switches[BIT_ARRAY(SW_MAX)] = {0};
    while (ioctl(fd, EVIOCGSW(sizeof(switches)), switches) < 0)
        if (stopping || errno != EINTR) return -1;
    return has_bit(switches, SW_LID);
}

static void find_lid_state(struct input_device *input)
{
    // Use only the ACPI method associated with this evdev device. Some
    // firmware needs the kernel's 'ignore' or 'open' quirks instead.
    char path[128], value[128];
    if (power_read("/sys/module/button/parameters/lid_init_state", value, sizeof(value)) ||
        !strstr(value, "[method]")) return;
    const char *event = strrchr(input->path, '/');
    if (!event) return;
    snprintf(path, sizeof(path), "/sys/class/input/%s/device/device/firmware_node/path", event + 1);
    if (power_read(path, value, sizeof(value))) return;
    const char *name = strrchr(value, '.');
    if (!name) return;
    ++name;
    if (!*name || strlen(name) > 4 ||
        name[strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")]) return;
    snprintf(input->lid_state, sizeof(input->lid_state), "/proc/acpi/button/lid/%s/state", name);
}

// Like EVIOCGSW, return 1 for closed, 0 for open and -1 for unknown.
static int firmware_lid(const char *state)
{
    char value[64];
    if (!state || !*state || power_read(state, value, sizeof(value)) ||
        strncmp(value, "state:", 6)) return -1;
    const char *position = value + 6 + strspn(value + 6, " \t");
    if (!strcmp(position, "open")) return 0;
    return !strcmp(position, "closed") ? 1 : -1;
}

static long long awake_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (long long)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static int still_closed(void *device, int timeout_ms)
{
    struct lid_watch *watch = device;
    struct pollfd lid = {.fd = watch->fd, .events = POLLIN};
    long long deadline = timeout_ms ? awake_ms() + timeout_ms : 0;
    while (!watch->canceled && !stopping && read_lid(lid.fd) == 1) {
        // A stale closed switch must not send an open laptop back to sleep.
        // The secondary source can only veto a retry, never initiate sleep.
        if (timeout_ms && firmware_lid(watch->state) == 0) {
            watch->firmware_open = 1;
            break;
        }
        int left = timeout_ms ? (int)(deadline - awake_ms()) : 0;
        int ready = poll(&lid, 1, left > 0 ? left : 0);
        if (ready < 0 && errno == EINTR) continue;
        if (!ready) {
            if (timeout_ms && left > 0 && firmware_lid(watch->state) == 0)
                watch->firmware_open = 1;
            if (!stopping && !watch->firmware_open && read_lid(lid.fd) == 1) return 1;
            break;
        }
        if (ready < 0 || lid.revents != POLLIN) break;
        struct input_event events[16];
        ssize_t bytes = read(lid.fd, events, sizeof(events));
        if (bytes < 0 && (errno == EINTR || errno == EAGAIN)) continue;
        if (bytes <= 0 || (size_t)bytes % sizeof(events[0])) break;
        // Even immediate checks must consume queued transitions. The final
        // ioctl cannot distinguish a quick open/close from a continuous close.
        for (size_t i = 0; i < (size_t)bytes / sizeof(events[0]); ++i) {
            const struct input_event *ev = &events[i];
            if ((ev->type == EV_SW && ev->code == SW_LID && !ev->value) ||
                (ev->type == EV_SYN && ev->code == SYN_DROPPED))
                watch->canceled = 1;
        }
    }
    watch->canceled = 1;
    return 0;
}

static int wait_lock(int fd, struct lid_watch *lid)
{
    struct pollfd pending[] = {
        {.fd = fd, .events = POLLIN},
        {.fd = lid ? lid->fd : -1, .events = POLLIN},
    };
    long long deadline = awake_ms() + LOCK_TIMEOUT_MS;
    while (!stopping) {
        int remaining = (int)(deadline - awake_ms());
        int count = remaining > 0 ? poll(pending, 2, remaining) : 0;
        if (count < 0 && errno == EINTR) continue;
        if (count < 0) return -1;
        if (!count) {
            errno = ETIMEDOUT;
            return -1;
        }
        // The lid can reopen while the compositor is presenting the lock.
        if (lid && pending[1].revents && !still_closed(lid, 0)) break;
        if (pending[0].revents) {
            char ack[2];
            if (pending[0].revents != POLLIN) break;
            ssize_t bytes = recv(fd, ack, sizeof(ack), 0);
            if (bytes < 0 && (errno == EINTR || errno == EAGAIN)) continue;
            if (bytes == 1 && ack[0] == 'L') return fd;
            break;
        }
    }
    errno = ECANCELED;
    return -1;
}

static int connect_lock(struct lid_watch *lid, int *greeter)
{
    struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = DESKTOP_LOCK_SOCKET};
    *greeter = 0;
    int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) return -1;
    int error;
    int connected = connect(fd, (struct sockaddr *)&address, sizeof(address));
    /* The installed login broker can vouch for a closed lid before the
     * desktop exists. Never bypass a connected, slow or untrusted desktop. */
    if (connected < 0 && lid && (errno == ENOENT || errno == ECONNREFUSED)) {
        close(fd);
        fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd < 0) return -1;
        address = (struct sockaddr_un){.sun_family = AF_UNIX, .sun_path = GREETER_SLEEP_SOCKET};
        connected = connect(fd, (struct sockaddr *)&address, sizeof(address));
        *greeter = 1;
    }
    if (connected < 0) {
        error = errno;
    } else if (!(*greeter ? sleep_peer_is(fd, 0, GREETER_BROKER) : trusted_compositor(fd))) {
        error = EACCES;
    } else {
        return fd;
    }
    close(fd);
    errno = error;
    return -1;
}

static int request_lock(struct lid_watch *lid, int *greeter)
{
    int fd = connect_lock(lid, greeter);
    if (fd < 0 || wait_lock(fd, lid) >= 0) return fd;
    int error = errno;
    close(fd);
    errno = error;
    return -1;
}

// The lock socket is already peer-checked in both directions. The optional
// post-lease receipt is diagnostic only: it can never authorize sleep/unlock.
static struct pollfd display_peer = {.fd = -1, .events = POLLIN};
static long long display_started;
static enum { WAIT_LOCK, WAIT_FRAME, WAIT_REBUILD } display_phase;

static void display_log(const char *stage, long long elapsed, int error)
{
    int fd = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    dprintf(fd, "<%d>planux-powerd: display stage=%s elapsed_ms=%lld errno=%d\n",
            error ? 3 : 5, stage, elapsed, error);
    close(fd);
}

static void panel_snapshot(const char *stage)
{
    int fd = open("/dev/kmsg", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return;
    char restores[24] = "?", level[16] = "?", actual[16] = "?", power[16] = "?";
    power_read("/sys/power/hibernate_restore_count", restores, sizeof(restores));
    power_read("/sys/class/backlight/nvidia_0/brightness", level, sizeof(level));
    power_read("/sys/class/backlight/nvidia_0/actual_brightness", actual, sizeof(actual));
    power_read("/sys/class/backlight/nvidia_0/bl_power", power, sizeof(power));
    glob_t panels = {0};
    char status[24] = "?", enabled[16] = "?", dpms[16] = "?";
    if (!glob("/sys/class/drm/card*-eDP-*", 0, NULL, &panels) && panels.gl_pathc == 1) {
        char path[PATH_MAX];
        snprintf(path, sizeof(path), "%s/status", panels.gl_pathv[0]);
        power_read(path, status, sizeof(status));
        snprintf(path, sizeof(path), "%s/enabled", panels.gl_pathv[0]);
        power_read(path, enabled, sizeof(enabled));
        snprintf(path, sizeof(path), "%s/dpms", panels.gl_pathv[0]);
        power_read(path, dpms, sizeof(dpms));
    }
    globfree(&panels);
    dprintf(fd, "<5>planux-powerd: panel stage=%s restores=%s edp=%s output=%s dpms=%s nvidia_0=%s actual=%s bl_power=%s\n",
            stage, restores, status, enabled, dpms, level, actual, power);
    close(fd);
}

static void finish_display(const char *stage, int error)
{
    display_log(stage, awake_ms() - display_started, error);
    close(display_peer.fd);
    display_peer.fd = -1;
}

static void watch_display(int fd, int emergency)
{
    if (display_peer.fd >= 0) finish_display("superseded", 0);
    display_peer.fd = fd;
    display_started = awake_ms();
    display_phase = emergency ? WAIT_LOCK : WAIT_FRAME;
    if (!emergency && send(fd, "W", 1, MSG_NOSIGNAL) != 1) finish_display("no-receipt", errno);
}

static int display_timeout(void)
{
    long long remaining = LOCK_TIMEOUT_MS - (awake_ms() - display_started);
    return remaining > 0 ? (int)remaining : 0;
}

static void check_display(short events)
{
    if (display_peer.fd < 0) return;
    if (!display_timeout()) {
        const char *stage = display_phase == WAIT_LOCK ? "lock-timeout" :
                            display_phase == WAIT_REBUILD ? "rebuild-timeout" : "readback-timeout";
        finish_display(stage, ETIMEDOUT);
        return;
    }
    if (!events) return;
    char packet[2];
    int fd = display_peer.fd;
    ssize_t n = recv(fd, packet, sizeof(packet), MSG_DONTWAIT);
    if (n < 0 && (errno == EINTR || errno == EAGAIN)) return;
    if (n != 1) {
        finish_display("no-receipt", n < 0 ? errno : n ? EPROTO : ECONNRESET);
    } else if (display_phase == WAIT_LOCK) {
        if (packet[0] != 'L') {
            finish_display("lock-rejected", EPROTO);
            return;
        }
        if (send(fd, "R", 1, MSG_NOSIGNAL) != 1) {
            finish_display("rebuild-send-failed", errno);
            return;
        }
        display_phase = WAIT_REBUILD;
        display_log("rebuild-requested", awake_ms() - display_started, 0);
    } else if (packet[0] == 'A' && display_phase == WAIT_FRAME) {
        // Keep the original deadline. Only B may complete a rebuild.
        display_phase = WAIT_REBUILD;
        display_log("retained-frame-failed", awake_ms() - display_started, EIO);
    } else if ((packet[0] == 'K' && display_phase == WAIT_FRAME) || packet[0] == 'B') {
        finish_display(packet[0] == 'B' ? "rebuilt-verified" : "lock-verified", 0);
        panel_snapshot("readback");
    } else finish_display("readback-failed", packet[0] == 'F' ? EIO : EPROTO);
}

static int sleep_with_lock(int required, enum sleep_request request, struct lid_watch *lid)
{
    if (lid && !still_closed(lid, 0)) return 0;
    if (lid && required) power_lid_status("closed, waiting for desktop lock", 0);
    int greeter = 0;
    int lease = required ? request_lock(lid, &greeter) : -1;
    if (required && lease < 0) {
        int error = errno;
        if (lid && !still_closed(lid, 0)) {
            power_lid_status("canceled while locking", 0);
            return 0;
        }
        if (lid) power_lid_status("lock not confirmed", error);
        errno = error;
        perror("Planux: desktop lock not confirmed");
        errno = error;
        return -1;
    }
    if (lease >= 0 && greeter) {
        power_lid_status("closed, login screen confirmed", 0);
        fprintf(stderr, "Planux: login broker holding desktop startup for lid sleep\n");
    } else if (lease >= 0)
        fprintf(stderr, "Planux: all active displays presented the lock screen\n");
    static const char *const stages[] = {"manual-sleep", "lid", "manual-hibernate", "idle", "critical"};
    display_log(stages[request], 0, 0);
    if (!lid) panel_snapshot("locked");
    power_set_sleep_lease(lease);
    int result;
    switch (request) {
        case SUSPEND_LID:
            result = power_suspend_tracked(still_closed, lid, lid->save_deadline,
                                           lid->ac_check, lid->progress);
            break;
        case HIBERNATE_IDLE:
        case HIBERNATE_LOW: result = automatic_hibernate(request); break;
        case HIBERNATE_SESSION: result = power_hibernate(); break;
        default: result = power_suspend(); break;
    }
    int error = errno;
    power_set_sleep_lease(-1);
    if (lease >= 0 && !lid && !greeter) watch_display(lease, 0);
    else if (lease >= 0) close(lease);
    display_log("sleep-return", 0, result < 0 ? error : 0);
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
        inputs[slot] = (struct input_device){.lid = lid, .activity = activity};
        strcpy(inputs[slot].path, path);
        if (lid) find_lid_state(&inputs[slot]);
        polls[slot] = (struct pollfd){.fd = fd, .events = POLLIN};
    }
    globfree(&paths);
}

static time_t awake_time(void)
{
    return (time_t)(awake_ms() / 1000);
}

static void lid_opened(struct input_device *input)
{
    input->closed = 0;
    input->firmware_open = 0;
    input->due_ms = 0;
    input->save_deadline = 0;
    input->progress = (struct lid_progress){0};
    input->failures = 0;
}

// Supervised diagnostics may advance one AC check; a detected unplug still applies.
// An unused request expires and cannot affect an unattended later close.
struct ac_probe {
    unsigned seconds;
    time_t expires;
};

static int parse_ac_probe(struct ac_probe *probe, const char *arg)
{
    const char key[] = "--next-ac-check=";
    if (strncmp(arg, key, sizeof(key) - 1)) return 0;
    const char *value = arg + sizeof(key) - 1;
    if (!*value || strlen(value) > 4 || value[strspn(value, "0123456789")]) return 0;
    unsigned long seconds = strtoul(value, NULL, 10);
    if (seconds < 5 || seconds > 7200) return 0;
    *probe = (struct ac_probe){.seconds = (unsigned)seconds, .expires = power_uptime() + 600};
    return 1;
}

static time_t consume_ac_probe(struct ac_probe *probe)
{
    if (!probe->seconds) return 0;
    time_t now = power_uptime();
    time_t check = now < probe->expires ? now + probe->seconds : 0;
    *probe = (struct ac_probe){0};
    return check;
}

static long long observe_close(struct input_device *input, long long now_ms,
                               long long hold_until, int rescan)
{
    // After a missed open, evdev may suppress the next close as a duplicate.
    // Reconcile at the normal device rescan, never on every input packet.
    if (input->firmware_open) {
        if (!rescan || firmware_lid(input->lid_state) != 1) return 0;
        lid_opened(input);
    }
    if (!input->closed) {
        input->closed = 1;
        input->due_ms = now_ms + LID_CLOSE_MS;
        if (input->due_ms < hold_until) input->due_ms = hold_until;
    }
    if (input->due_ms && now_ms >= input->due_ms && firmware_lid(input->lid_state) == 0) {
        input->firmware_open = 1;
        input->due_ms = 0;
    }
    return input->due_ms;
}

static void retry_lid(struct input_device *input, long long now_ms)
{
    static const int delays[] = {2, 5, 15, RETRY_SECONDS};
    // A real suspend broke the failure streak. Don't leave a closed
    // machine awake for a minute to renew an expired lock receipt.
    if (input->progress.long_sleep) {
        input->failures = 0;
        input->progress.long_sleep = 0;
    }
    input->due_ms = now_ms + delays[input->failures] * 1000;
    if (input->failures + 1 < sizeof(delays) / sizeof(delays[0])) input->failures++;
}

static int recovery_chord(const unsigned long *keys)
{
    return has_bit(keys, KEY_B) && (has_bit(keys, KEY_LEFTCTRL) || has_bit(keys, KEY_RIGHTCTRL)) &&
           (has_bit(keys, KEY_LEFTSHIFT) || has_bit(keys, KEY_RIGHTSHIFT)) &&
           has_bit(keys, KEY_LEFTALT) && !has_bit(keys, KEY_RIGHTALT) &&
           !has_bit(keys, KEY_LEFTMETA) && !has_bit(keys, KEY_RIGHTMETA);
}

static int collect_input(struct pollfd *polls, struct input_device *inputs,
                          time_t *last_activity)
{
    int recover = 0;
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
            if (inputs[i].activity && event.type == EV_KEY && event.code == KEY_B && event.value == 1) {
                unsigned long keys[BIT_ARRAY(KEY_MAX)] = {0};
                if (ioctl(polls[i].fd, EVIOCGKEY(sizeof(keys)), keys) >= 0 && recovery_chord(keys))
                    recover = 1;
            }
            if (inputs[i].lid && ((event.type == EV_SW && event.code == SW_LID && !event.value) ||
                (event.type == EV_SYN && event.code == SYN_DROPPED))) lid_opened(&inputs[i]);
            if ((inputs[i].activity &&
                 (event.type == EV_KEY || event.type == EV_REL || event.type == EV_ABS)) ||
                (inputs[i].lid && event.type == EV_SW && event.code == SW_LID)) {
                *last_activity = awake_time();
            }
        }
    }
    return recover;
}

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
        int result = sleep_with_lock(1, request, NULL);
        int error = errno;
        while (display_peer.fd >= 0) {
            int ready = poll(&display_peer, 1, display_timeout());
            if (ready < 0 && errno != EINTR) break;
            check_display(ready > 0 ? display_peer.revents : 0);
        }
        if (result < 0) {
            errno = error;
            perror("Planux: desktop sleep");
            return 1;
        }
        return 0;
    }
    struct ac_probe probe = {0};
    int desktop_lock = (argc == 2 || argc == 3) && !strcmp(argv[1], "--lock-desktop");
    if (argc == 3 && (!desktop_lock || !parse_ac_probe(&probe, argv[2]))) return 2;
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
    long long next_recovery = 0;
    struct pollfd polls[MAX_INPUTS + 1];
    struct input_device inputs[MAX_INPUTS] = {0};
    for (int i = 0; i < MAX_INPUTS; i++) polls[i].fd = -1;
    const unsigned int delay = power_delay();
    time_t unplugged = 0;
    time_t next_check = 0, next_load = 0, retry_at = 0, last_activity = awake_time();
    long long hold_until = 0;
    int critical_handled = 0, activity_present = 0;
    struct battery battery = {0};
    struct idle_epp epp = {0};
    int low_load = 0, can_save = 0;

    while (!stopping) {
        long long now_ms = awake_ms();
        time_t now = (time_t)(now_ms / 1000);
        if (wake_requested) { wake_requested = 0; last_activity = now; }
        int rescan = now >= next_check;
        if (rescan) {
            scan_inputs(polls, inputs);
            if (!placement_only) {
                struct battery fresh = power_battery();
                if (on_battery(fresh) && !on_battery(battery)) unplugged = now;
                battery = fresh;
                // Avoid querying swap extents on every pointer/input event.
                // Actual disk transitions recheck under the sleep lock.
                can_save = power_can_hibernate();
            }
            if (!battery.critical) critical_handled = 0;
            next_check = now + CHECK_SECONDS;
        }
        if (now >= next_load) {
            low_load = idle_load_low();
            next_load = now + CHECK_SECONDS;
        }

        int lid = -1, any_activity = 0, any_lid = 0, retrying_closed = 0;
        time_t wake = next_check;
        long long lid_due = 0;
        for (int i = 0; i < MAX_INPUTS; i++) {
            if (polls[i].fd < 0) continue;
            if (inputs[i].activity) any_activity = 1;
            if (!inputs[i].lid) continue;
            any_lid = 1;
            int closed = read_lid(polls[i].fd);
            if (closed <= 0) {
                if (!closed) lid_opened(&inputs[i]);
                continue;
            }
            // Debounce only closing. Opening always cancels immediately.
            long long due = observe_close(&inputs[i], now_ms, hold_until, rescan);
            if (due > now_ms && inputs[i].failures) retrying_closed = 1;
            if (due && (!lid_due || due < lid_due)) lid_due = due;
            if (due && now_ms >= due && lid < 0) lid = i;
        }
        if (any_activity && any_lid && !activity_present) last_activity = now;
        activity_present = any_activity && any_lid;

        int eligible = placement && any_activity && low_load && lid < 0 &&
                       now - last_activity >= 15 &&
                       idle_matches("/sys/firmware/acpi/platform_profile", "balanced");
        idle_placement(&group, eligible);
        if (group.active && next_load > now + 2) next_load = now + 2;
        if (next_load < wake) wake = next_load;
        if (any_activity && low_load && now < last_activity + 15 && wake > last_activity + 15)
            wake = last_activity + 15;
        if (placement_only) {
            int ready = poll(polls, MAX_INPUTS, (int)(wake - now) * 1000);
            if (ready > 0) collect_input(polls, inputs, &last_activity);
            if (ready < 0 && errno != EINTR) break;
            continue;
        }
        // A failed suspend or repeated wake storm must not keep the CPU at
        // the interactive preference for the entire closed-lid retry delay.
        int quiet = (retrying_closed && battery.discharging && !battery.external_power) ||
                    (any_activity && low_load && now - last_activity >= (battery.discharging ? 20 : 60));
        idle_update(&epp, quiet && idle_matches("/sys/firmware/acpi/platform_profile", "balanced")
                    && idle_matches("/sys/devices/system/cpu/intel_pstate/status", "active"),
                    IDLE_POLICIES);
        int critical = battery.critical && !critical_handled && now >= retry_at;
        time_t deadline = idle_deadline(battery, unplugged, last_activity, delay);
        int inactive = activity_present && deadline && now >= deadline && now >= retry_at;
        // Do not bypass the guarded lid transition during a retry delay.
        if (lid < 0 && !lid_due && (critical || inactive) && can_save) {
            idle_restore(&group);
            idle_update(&epp, 0, IDLE_POLICIES);
            fprintf(stderr, "Planux: hibernating (%s)\n",
                    critical ? "critical battery" : "inactivity");
            if (sleep_with_lock(desktop_lock, critical ? HIBERNATE_LOW : HIBERNATE_IDLE, NULL) < 0) {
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
            if (!inputs[lid].save_deadline)
                inputs[lid].save_deadline = power_uptime() + delay;
            struct lid_watch watch = {.fd = polls[lid].fd, .state = inputs[lid].lid_state,
                                      .save_deadline = inputs[lid].save_deadline,
                                      .progress = &inputs[lid].progress,
                                      .ac_check = consume_ac_probe(&probe)};
            int result = sleep_with_lock(desktop_lock, SUSPEND_LID, &watch);
            if (result < 0)
                perror("Planux: lid suspend");
            if (result > 0 && power_battery().critical) critical_handled = 1;
            long long finished = awake_ms();
            last_activity = (time_t)(finished / 1000);
            if (result < 0 && still_closed(&watch, 0)) {
                retry_lid(&inputs[lid], finished);
                fprintf(stderr, "Planux: closed lid retry in %lld ms, prior AC=%d, capacity=%d%%\n",
                        inputs[lid].due_ms - finished, inputs[lid].progress.saw_ac,
                        power_battery().capacity);
            } else {
                hold_until = finished + LID_REOPEN_MS;
                lid_opened(&inputs[lid]);
                // A disk restore must wait for a new cycle. Reconcile a
                // missed switch update separately on the next device scan.
                inputs[lid].closed = (result > 0 || watch.firmware_open) && read_lid(watch.fd) == 1;
                inputs[lid].firmware_open = watch.firmware_open && inputs[lid].closed;
            }
            next_check = 0;
            continue;
        }

        int timeout = (int)(wake > now ? wake - now : 0) * 1000;
        if (lid_due) {
            long long left = lid_due - awake_ms();
            if (left < timeout) timeout = left > 0 ? (int)left : 0;
        } else if (activity_present && can_save && deadline > now) {
            time_t idle_in = deadline - now;
            if (idle_in * 1000 < timeout)
                timeout = (int)(idle_in * 1000);
        }
        // Never block lid or battery handling waiting on a stalled compositor.
        polls[MAX_INPUTS] = display_peer;
        if (display_peer.fd >= 0 && timeout > display_timeout()) timeout = display_timeout();
        int ready = poll(polls, MAX_INPUTS + (display_peer.fd >= 0), timeout);
        int recover = ready > 0 && collect_input(polls, inputs, &last_activity);
        if (ready >= 0) check_display(ready ? polls[MAX_INPUTS].revents : 0);
        if (desktop_lock && recover && !lid_due && display_peer.fd < 0 && awake_ms() >= next_recovery) {
            next_recovery = awake_ms() + 10000;
            int greeter;
            int fd = connect_lock(NULL, &greeter);
            display_log("recovery-key", 0, fd < 0 ? errno : 0);
            if (fd >= 0) watch_display(fd, 1);
        }
        if (ready < 0 && errno != EINTR) {
            perror("Planux: poll input");
            sleep(1);
        }
    }
    idle_restore(&group);
    idle_update(&epp, 0, IDLE_POLICIES);
    return 0;
}
