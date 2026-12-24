#define _GNU_SOURCE
#include "power-profile.h"
#include "desktop-account.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <linux/rfkill.h>
#include <net/if.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>

#define CONTROL_DIR "/run/planux-desktop"
#define CONTROL_PATH CONTROL_DIR "/control.sock"
#define WIFI_COMMAND "/sbin/wifi"
#define WORKER_LIMIT 8
#define OUTPUT_LIMIT 16384

enum operation {
    OP_CAPABILITIES = 1, OP_WIFI_RADIO, OP_WIFI_ON, OP_WIFI_OFF, OP_WIFI_DEVICES,
    OP_WIFI_SCAN, OP_WIFI_STATUS, OP_WIFI_CONNECT, OP_WIFI_DISCONNECT,
    OP_PROFILE_LIST, OP_PROFILE_GET, OP_PROFILE_SET, OP_SUSPEND, OP_REBOOT, OP_POWEROFF,
    OP_BRIGHTNESS_CHECK, OP_BRIGHTNESS_SET
};

struct request {
    uint8_t operation;
    char device[IFNAMSIZ];
    union { char ssid[33]; char backlight[33]; };
    char mode[16];
    char secret[64];
};

struct response {
    uint8_t result;
    char message[OUTPUT_LIMIT];
};

static const struct sockaddr_un address = {.sun_family = AF_UNIX, .sun_path = CONTROL_PATH};
static volatile sig_atomic_t stopping;

static void stop(int signal_number)
{
    (void)signal_number;
    stopping = 1;
}

static int fail(const char *message)
{
    fprintf(stderr, "Planux desktop: %s\n", message);
    return 1;
}

static int read_line(int fd, char *data, size_t size)
{
    ssize_t count = read(fd, data, size - 1);
    if (count < 0 || (size_t)count == size - 1) return -1;
    data[count] = '\0';
    return 0;
}

static int read_value(const char *path, char *data, size_t size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return -1;
    int result = read_line(fd, data, size);
    close(fd);
    if (result == 0) data[strcspn(data, "\n")] = '\0';
    return result;
}

static int radio_enabled(void)
{
    glob_t nodes = {0};
    int found = 0, enabled = 0;
    if (glob("/sys/class/rfkill/rfkill*", 0, NULL, &nodes) == 0) {
        for (size_t i = 0; i < nodes.gl_pathc; ++i) {
            char path[256], value[16];
            const char *node = nodes.gl_pathv[i];
            snprintf(path, sizeof(path), "%s/type", node);
            if (read_value(path, value, sizeof(value)) < 0 || strcmp(value, "wlan") != 0)
                continue;
            found = 1;
            snprintf(path, sizeof(path), "%s/soft", node);
            if (read_value(path, value, sizeof(value)) < 0 || strcmp(value, "0") != 0)
                continue;
            snprintf(path, sizeof(path), "%s/hard", node);
            enabled |= read_value(path, value, sizeof(value)) == 0 && strcmp(value, "0") == 0;
        }
    }
    globfree(&nodes);
    return !found || enabled;
}

static int radio_change(int enabled)
{
    const struct rfkill_event event = {
        .type = RFKILL_TYPE_WLAN, .op = RFKILL_OP_CHANGE_ALL, .soft = !enabled
    };
    int fd = open("/dev/rfkill", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;
    ssize_t result = write(fd, &event, sizeof(event));
    close(fd);
    return result == sizeof(event) ? 0 : -1;
}

static int valid_device(const char *device)
{
    if (!*device || *device == '-') return 0;
    for (const unsigned char *c = (const unsigned char *)device; *c; ++c)
        if (!isalnum(*c) && *c != '-' && *c != '_' && *c != '.')
            return 0;
    return 1;
}

static int valid_percent(const char *s)
{
    return (strlen(s) == 2 && s[0] >= '1' && s[0] <= '9' && isdigit((unsigned char)s[1])) ||
           strcmp(s, "100") == 0;
}

/* The caller supplies a class name and percentage, never a sysfs path or raw value. */
static int brightness(const struct request *request)
{
    char path[128], value[32];
    snprintf(path, sizeof(path), "/sys/class/backlight/%s/max_brightness", request->backlight);
    if (read_value(path, value, sizeof(value)) < 0) return -1;
    char *end;
    long maximum = strtol(value, &end, 10);
    if (*end || maximum <= 0 || maximum > INT32_MAX) return -1;
    snprintf(path, sizeof(path), "/sys/class/backlight/%s/brightness", request->backlight);
    int fd = open(path, O_WRONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return -1;
    int result = 0;
    if (request->operation == OP_BRIGHTNESS_SET) {
        int raw = (int)(((int64_t)maximum * atoi(request->mode) + 50) / 100);
        int n = snprintf(value, sizeof(value), "%d\n", raw > 0 ? raw : 1);
        if (write(fd, value, n) != n) result = -1;
    }
    close(fd);
    return result;
}

static int valid_request(const struct request *request)
{
    if (!memchr(request->device, '\0', sizeof(request->device)) ||
        !memchr(request->mode, '\0', sizeof(request->mode)) ||
        !memchr(request->ssid, '\0', sizeof(request->ssid)) ||
        !memchr(request->secret, '\0', sizeof(request->secret)))
        return 0;
    if (request->operation == OP_BRIGHTNESS_CHECK || request->operation == OP_BRIGHTNESS_SET)
        return isalnum((unsigned char)request->backlight[0]) && valid_device(request->backlight) &&
               (request->operation == OP_BRIGHTNESS_CHECK ? !request->mode[0] : valid_percent(request->mode));
    if (request->operation < OP_CAPABILITIES || request->operation > OP_POWEROFF)
        return 0;
    if (request->operation >= OP_WIFI_SCAN && request->operation <= OP_WIFI_DISCONNECT &&
        !valid_device(request->device))
        return 0;
    if (request->operation != OP_WIFI_CONNECT)
        return 1;
    if (!*request->ssid) return 0;
    const char *mode = request->mode;
    if (!strncmp(mode, "hidden-", 7)) mode += 7;
    const size_t secret_length = strlen(request->secret);
    if (strcmp(mode, "open") == 0) return secret_length == 0;
    if (strchr(request->secret, '\n') || strchr(request->secret, '\r')) return 0;
    /* An empty secret requests an existing profile of the same security type. */
    if (strcmp(mode, "wpa2") == 0) return !secret_length || secret_length >= 8;
    if (strcmp(mode, "wpa3") == 0) return 1;
    return 0;
}

/* Only fixed programs and validated data arguments reach execv. The broker's
 * environment is reset before any invocation. The password is used once as
 * standard input and never goes in the process argument vector. */
static int run_tool(char *const argv[], const char *secret, char *output)
{
    int input = memfd_create("planux-control-input", MFD_CLOEXEC);
    int standard = memfd_create("planux-control-output", MFD_CLOEXEC);
    int errors = memfd_create("planux-control-errors", MFD_CLOEXEC);
    int result = 1;
    if (input < 0 || standard < 0 || errors < 0) goto out;
    if (secret && (dprintf(input, "%s\n", secret) < 0 || lseek(input, 0, SEEK_SET) < 0))
        goto out;

    pid_t owner = getpid();
    pid_t child = fork();
    if (child < 0) goto out;
    if (child == 0) {
        if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() != owner ||
            dup2(input, STDIN_FILENO) < 0 || dup2(standard, STDOUT_FILENO) < 0 ||
            dup2(errors, STDERR_FILENO) < 0)
            _exit(1);
        execv(argv[0], argv);
        _exit(1);
    }
    int status;
    while (waitpid(child, &status, 0) < 0) {
        if (errno != EINTR) goto out;
    }
    const int success = WIFEXITED(status) && WEXITSTATUS(status) == 0;
    int stream = success ? standard : errors;
    if (lseek(stream, 0, SEEK_SET) == 0 && read_line(stream, output, OUTPUT_LIMIT) == 0)
        result = success ? 0 : 1;
out:
    if (input >= 0) close(input);
    if (standard >= 0) close(standard);
    if (errors >= 0) close(errors);
    return result;
}

static int dispatch(const struct request *request, char *output)
{
    switch (request->operation) {
    case OP_BRIGHTNESS_CHECK:
    case OP_BRIGHTNESS_SET:
        return brightness(request);
    case OP_CAPABILITIES:
        snprintf(output, OUTPUT_LIMIT, "reboot poweroff%s\n",
                 access("/sbin/planux-powerd", X_OK) == 0 ? " suspend" : "");
        return 0;
    case OP_WIFI_RADIO:
        snprintf(output, OUTPUT_LIMIT, "%s\n", radio_enabled() ? "enabled" : "disabled");
        return 0;
    case OP_WIFI_ON:
    case OP_WIFI_OFF:
        return radio_change(request->operation == OP_WIFI_ON);
    case OP_WIFI_DEVICES:
        return run_tool((char *const[]){WIFI_COMMAND, "devices", NULL}, NULL, output);
    case OP_WIFI_SCAN:
    case OP_WIFI_STATUS:
    case OP_WIFI_DISCONNECT: {
        char *action = request->operation == OP_WIFI_SCAN ? "scan-saved" :
                       request->operation == OP_WIFI_STATUS ? "status" : "disconnect";
        return run_tool((char *const[]){WIFI_COMMAND, "-i", (char *)request->device, action, NULL},
                        NULL, output);
    }
    case OP_WIFI_CONNECT: {
        const int hidden = !strncmp(request->mode, "hidden-", 7);
        const char *mode = request->mode + (hidden ? 7 : 0);
        const int open = !strcmp(mode, "open");
        char *args[9] = {WIFI_COMMAND, "-i", (char *)request->device, "connect", (char *)request->ssid};
        int n = 5;
        if (hidden) args[n++] = "--hidden";
        if (open) args[n++] = "--open";
        else {
            if (!strcmp(mode, "wpa3")) args[n++] = "--wpa3";
            args[n++] = "--password-stdin";
        }
        return run_tool(args,
                        open ? NULL : request->secret, output);
    }
    case OP_PROFILE_LIST:
    case OP_PROFILE_GET:
    case OP_PROFILE_SET: {
        int guard = open(CONTROL_DIR "/profile.lock", O_CREAT | O_CLOEXEC | O_RDWR | O_NOFOLLOW, 0600);
        if (guard < 0) return -1;
        const int set = request->operation == OP_PROFILE_SET;
        const char *action = set ? "set" : request->operation == OP_PROFILE_LIST ? "list" : "get";
        int result = flock(guard, LOCK_NB | (set ? LOCK_EX : LOCK_SH)) < 0 ? -1 :
                     desktop_power_profile(action, request->mode, output, OUTPUT_LIMIT);
        close(guard);
        return result;
    }
    case OP_SUSPEND:
        return run_tool((char *const[]){"/sbin/planux-powerd", "--suspend-session", NULL}, NULL, output);
    case OP_REBOOT:
    case OP_POWEROFF:
        return kill(1, request->operation == OP_REBOOT ? SIGUSR2 : SIGUSR1);
    default:
        return -1;
    }
}

static void handle_peer(int fd)
{
    const struct timeval timeout = { .tv_sec = 3 };
    struct request request = {0};
    struct response response = {.result = 1};
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout)) < 0)
        return;
    if (recv(fd, &request, sizeof(request), MSG_TRUNC) == sizeof(request) && valid_request(&request))
        response.result = dispatch(&request, response.message) == 0 ? 0 : 1;
    explicit_bzero(&request, sizeof(request));
    if (response.result && !response.message[0])
        snprintf(response.message, sizeof(response.message), "Planux desktop action unavailable or failed\n");
    send(fd, &response, sizeof(response), MSG_NOSIGNAL);
}

static int serve(void)
{
    if (geteuid() != 0) return fail("control broker requires root");
    const struct passwd *account = desktop_account();
    if (!account || !account->pw_uid || !account->pw_gid) return fail("desktop account unavailable");
    const uid_t desktop_uid = account->pw_uid;
    const gid_t desktop_gid = account->pw_gid;
    if (clearenv() < 0 || setenv("PATH", "/usr/bin:/usr/sbin:/bin:/sbin", 1) < 0 ||
        setenv("LANG", "C.UTF-8", 1) < 0 || setenv("HOME", "/", 1) < 0 || chdir("/") < 0)
        return fail("cannot initialize control broker");
    umask(0077);
    if ((mkdir(CONTROL_DIR, 0750) < 0 && errno != EEXIST) ||
        chown(CONTROL_DIR, 0, desktop_gid) < 0 || chmod(CONTROL_DIR, 0750) < 0)
        return fail("cannot prepare control socket directory");
    int guard = open(CONTROL_DIR "/broker.lock", O_CREAT | O_CLOEXEC | O_RDWR | O_NOFOLLOW, 0600);
    if (guard < 0 || flock(guard, LOCK_EX | LOCK_NB) < 0)
        return fail("control broker already running");
    int server = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (server < 0) return fail("cannot create control socket");
    unlink(CONTROL_PATH);
    if (bind(server, (const struct sockaddr *)&address, sizeof(address)) < 0 ||
        chown(CONTROL_PATH, 0, desktop_gid) < 0 ||
        chmod(CONTROL_PATH, 0660) < 0 || listen(server, WORKER_LIMIT) < 0)
        return fail("cannot start control socket");
    struct sigaction action = {.sa_handler = stop};
    sigemptyset(&action.sa_mask);
    sigaction(SIGTERM, &action, NULL);
    sigaction(SIGINT, &action, NULL);
    pid_t owner = getpid();
    int children = 0;
    while (!stopping) {
        while (waitpid(-1, NULL, WNOHANG) > 0) children--;
        struct pollfd listen_fd = {.fd = server, .events = POLLIN};
        if (poll(&listen_fd, 1, 1000) <= 0) continue;
        int fd = accept4(server, NULL, NULL, SOCK_CLOEXEC);
        if (fd < 0) continue;
        struct ucred peer;
        socklen_t length = sizeof(peer);
        if (children < WORKER_LIMIT &&
            getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) == 0 &&
            length == sizeof(peer) && peer.uid == desktop_uid) {
            pid_t child = fork();
            if (child == 0) {
                signal(SIGTERM, SIG_DFL);
                signal(SIGINT, SIG_DFL);
                if (prctl(PR_SET_PDEATHSIG, SIGTERM) < 0 || getppid() != owner) _exit(1);
                close(server);
                close(guard);
                handle_peer(fd);
                _exit(0);
            }
            if (child > 0) children++;
        }
        close(fd);
    }
    unlink(CONTROL_PATH);
    close(server);
    close(guard);
    return 0;
}

static int parse_command(int argc, char **argv, struct request *request)
{
    static const struct { const char *name; uint8_t operation; int arguments; } commands[] = {
        {"capabilities", OP_CAPABILITIES, 0}, {"wifi-radio", OP_WIFI_RADIO, 0},
        {"brightness-check", OP_BRIGHTNESS_CHECK, 1}, {"brightness-set", OP_BRIGHTNESS_SET, 2},
        {"wifi-on", OP_WIFI_ON, 0}, {"wifi-off", OP_WIFI_OFF, 0}, {"wifi-devices", OP_WIFI_DEVICES, 0},
        {"wifi-scan", OP_WIFI_SCAN, 1}, {"wifi-status", OP_WIFI_STATUS, 1},
        {"wifi-connect", OP_WIFI_CONNECT, 3}, {"wifi-disconnect", OP_WIFI_DISCONNECT, 1},
        {"list", OP_PROFILE_LIST, 0}, {"get", OP_PROFILE_GET, 0}, {"set", OP_PROFILE_SET, 1},
        {"suspend", OP_SUSPEND, 0}, {"reboot", OP_REBOOT, 0}, {"poweroff", OP_POWEROFF, 0}
    };
    for (size_t i = 0; argc >= 2 && i < sizeof(commands) / sizeof(commands[0]); ++i) {
        if (strcmp(argv[1], commands[i].name) != 0) continue;
        if (argc != commands[i].arguments + 2) return 0;
        request->operation = commands[i].operation;
        if (request->operation == OP_BRIGHTNESS_CHECK || request->operation == OP_BRIGHTNESS_SET) {
            if (strlen(argv[2]) >= sizeof(request->backlight)) return 0;
            strcpy(request->backlight, argv[2]);
            if (request->operation == OP_BRIGHTNESS_SET) {
                if (strlen(argv[3]) >= sizeof(request->mode)) return 0;
                strcpy(request->mode, argv[3]);
            }
        } else if (request->operation == OP_PROFILE_SET) {
            if (strlen(argv[2]) >= sizeof(request->mode)) return 0;
            strcpy(request->mode, argv[2]);
        } else if (commands[i].arguments > 0) {
            if (strlen(argv[2]) >= sizeof(request->device)) return 0;
            strcpy(request->device, argv[2]);
        }
        if (request->operation == OP_WIFI_CONNECT) {
            if (strlen(argv[3]) >= sizeof(request->ssid) || strlen(argv[4]) >= sizeof(request->mode))
                return 0;
            strcpy(request->ssid, argv[3]);
            strcpy(request->mode, argv[4]);
            if (strcmp(request->mode, "open") && strcmp(request->mode, "hidden-open")) {
                size_t count = fread(request->secret, 1, sizeof(request->secret), stdin);
                if (ferror(stdin) || count >= sizeof(request->secret) ||
                    memchr(request->secret, '\0', count))
                    return 0;
            }
        }
        return valid_request(request);
    }
    return 0;
}

int main(int argc, char **argv)
{
    const char *basename = strrchr(argv[0], '/');
    basename = basename ? basename + 1 : argv[0];
    if (strcmp(basename, "planux-desktopd") == 0)
        return argc == 1 ? serve() : fail("unexpected control broker argument");

    struct request request = {0};
    struct response response;
    int fd = -1, result = 1;
    if (!parse_command(argc, argv, &request)) {
        result = fail("invalid desktop request");
        goto out;
    }
    const struct timeval timeout = {.tv_sec = 90};
    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (fd < 0 || setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout)) < 0 ||
        connect(fd, (const struct sockaddr *)&address, sizeof(address)) < 0) {
        result = fail("control broker unavailable");
        goto out;
    }
    struct ucred peer;
    socklen_t length = sizeof(peer);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &length) < 0 ||
        length != sizeof(peer) || peer.uid != 0 ||
        send(fd, &request, sizeof(request), MSG_NOSIGNAL) != sizeof(request) ||
        recv(fd, &response, sizeof(response), MSG_TRUNC) != sizeof(response) ||
        !memchr(response.message, '\0', sizeof(response.message))) {
        result = fail("control broker exchange failed");
        goto out;
    }
    fputs(response.message, response.result == 0 ? stdout : stderr);
    result = response.result == 0 ? 0 : 1;
out:
    explicit_bzero(&request, sizeof(request));
    if (fd >= 0) close(fd);
    return result;
}
