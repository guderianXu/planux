#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <openssl/evp.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define WIFI_RUN "/run/planux-wifi"
#define DHCP_HOOK "/sbin/planux-dhcp-hook"

struct control {
    int fd;
    char dir[sizeof(WIFI_RUN) + sizeof("/client.XXXXXX")];
    struct sockaddr_un local;
};

static int command_failed(const char *message)
{
    fprintf(stderr, "wifi: %s\n", message);
    return 1;
}

static int valid_device(const char *name)
{
    size_t len = strlen(name);
    if (!len || len >= IFNAMSIZ || name[0] == '-') return 0;
    for (const unsigned char *p = (const unsigned char *)name; *p; p++)
        if (!isalnum(*p) && *p != '-' && *p != '_' && *p != '.') return 0;
    char path[80];
    snprintf(path, sizeof(path), "/sys/class/net/%s/phy80211", name);
    return access(path, F_OK) == 0;
}

static int list_devices(char selected[IFNAMSIZ], int print)
{
    DIR *net = opendir("/sys/class/net");
    if (!net) return -1;
    int count = 0;
    struct dirent *entry;
    while ((entry = readdir(net))) {
        if (!valid_device(entry->d_name)) continue;
        if (!count && selected) strcpy(selected, entry->d_name);
        if (print) puts(entry->d_name);
        count++;
    }
    closedir(net);
    return count;
}

static int run(char *const argv[], int quiet)
{
    pid_t child = fork();
    if (child < 0) return -1;
    if (!child) {
        if (quiet) {
            int fd = open("/dev/null", O_WRONLY);
            if (fd >= 0) {
                dup2(fd, STDOUT_FILENO);
                dup2(fd, STDERR_FILENO);
                if (fd > STDERR_FILENO) close(fd);
            }
        }
        execvp(argv[0], argv);
        _exit(127);
    }
    int status;
    while (waitpid(child, &status, 0) < 0)
        if (errno != EINTR) return -1;
    return WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 0 : -1;
}

static void control_close(struct control *control)
{
    if (control->fd >= 0) close(control->fd);
    unlink(control->local.sun_path);
    rmdir(control->dir);
    control->fd = -1;
}

static int control_open(struct control *control, const char *device)
{
    memset(control, 0, sizeof(*control));
    control->fd = -1;
    strcpy(control->dir, WIFI_RUN "/client.XXXXXX");
    if (!mkdtemp(control->dir)) return -1;
    struct sockaddr_un peer = {.sun_family = AF_UNIX};
    snprintf(peer.sun_path, sizeof(peer.sun_path), WIFI_RUN "/%s", device);
    control->local.sun_family = AF_UNIX;
    snprintf(control->local.sun_path, sizeof(control->local.sun_path),
             "%s/socket", control->dir);
    control->fd = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (control->fd >= 0 &&
        bind(control->fd, (struct sockaddr *)&control->local,
             sizeof(control->local)) == 0 &&
        connect(control->fd, (struct sockaddr *)&peer, sizeof(peer)) == 0)
        return 0;
    control_close(control);
    return -1;
}

static int receive(struct control *control, char *buffer, size_t size, int timeout)
{
    struct pollfd fd = {.fd = control->fd, .events = POLLIN};
    if (poll(&fd, 1, timeout) <= 0) return -1;
    ssize_t length = recv(control->fd, buffer, size - 1, 0);
    if (length < 0) return -1;
    buffer[length] = '\0';
    return 0;
}

static int request(struct control *control, const char *message,
                   char *reply, size_t size)
{
    const size_t length = strlen(message);
    if (send(control->fd, message, length, 0) != (ssize_t)length ||
        receive(control, reply, size, 3000) < 0)
        return -1;
    return 0;
}

static int send_command(struct control *control, const char *format, ...)
{
    char cmd[256], reply[64];
    va_list args;
    va_start(args, format);
    int size = vsnprintf(cmd, sizeof(cmd), format, args);
    va_end(args);
    int result = size > 0 && size < (int)sizeof(cmd) &&
                 request(control, cmd, reply, sizeof(reply)) == 0 &&
                 strcmp(reply, "OK\n") == 0 ? 0 : -1;
    OPENSSL_cleanse(cmd, sizeof(cmd));
    return result;
}

static int start_control(struct control *control, char *device)
{
    if (control_open(control, device) == 0) return 0;
    char *argv[] = {"wpa_supplicant", "-B", "-Dnl80211", "-i", device,
                    "-C", WIFI_RUN, NULL};
    if (run(argv, 0) < 0) return -1;
    for (int i = 0; i < 20; i++) {
        if (control_open(control, device) == 0) return 0;
        usleep(100000);
    }
    return -1;
}

static int scan(struct control *control, const char *device)
{
    struct control events;
    if (control_open(&events, device) < 0) return -1;
    int result = -1;
    char buffer[8192];
    if (send_command(&events, "ATTACH") == 0 &&
        send_command(control, "SCAN") == 0) {
        time_t deadline = time(NULL) + 15;
        time_t remaining;
        while ((remaining = deadline - time(NULL)) > 0 &&
               receive(&events, buffer, sizeof(buffer), (int)remaining * 1000) == 0) {
            if (!strstr(buffer, "CTRL-EVENT-SCAN-RESULTS")) continue;
            if (request(control, "SCAN_RESULTS", buffer, sizeof(buffer)) == 0 &&
                strncmp(buffer, "FAIL", 4) != 0) {
                fputs(buffer, stdout);
                result = 0;
            }
            break;
        }
    }
    send_command(&events, "DETACH");
    control_close(&events);
    return result;
}

static volatile sig_atomic_t password_interrupted;

static void interrupt_password(int signal_number)
{
    (void)signal_number;
    password_interrupted = 1;
}

static int read_password(char password[65])
{
    int fd = open("/dev/tty", O_RDWR | O_CLOEXEC);
    if (fd < 0) return -1;
    struct termios original;
    if (tcgetattr(fd, &original) < 0) { close(fd); return -1; }
    struct termios hidden = original;
    hidden.c_lflag &= ~(ECHO | ECHONL);
    const int signals[] = {SIGINT, SIGTERM, SIGHUP, SIGQUIT, SIGTSTP};
    struct sigaction prior[sizeof(signals) / sizeof(signals[0])], action = {0};
    action.sa_handler = interrupt_password;
    sigemptyset(&action.sa_mask);
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
        sigaction(signals[i], &action, &prior[i]);
    int result = -1;
    if (tcsetattr(fd, TCSAFLUSH, &hidden) == 0) {
        static const char prompt[] = "Wi-Fi password: ";
        ssize_t prompt_written = write(fd, prompt, sizeof(prompt) - 1);
        size_t count = 0;
        char byte;
        while (prompt_written >= 0 && !password_interrupted && read(fd, &byte, 1) == 1) {
            if (byte == '\n') {
                if (count < 65 && !password_interrupted) {
                    password[count] = '\0';
                    result = (int)count;
                }
                break;
            }
            if (count < 65) password[count++] = byte;
        }
        tcsetattr(fd, TCSAFLUSH, &original);
        if (write(fd, "\n", 1) < 0) result = -1;
    }
    for (size_t i = 0; i < sizeof(signals) / sizeof(signals[0]); i++)
        sigaction(signals[i], &prior[i], NULL);
    close(fd);
    return result;
}

static int read_password_stdin(char password[65])
{
    size_t count = 0;
    unsigned char byte;
    ssize_t length;
    do {
        length = read(STDIN_FILENO, &byte, 1);
        if (length < 0 && errno == EINTR) continue;
        if (length != 1 || byte == '\0') return -1;
        if (byte == '\n') {
            password[count] = '\0';
            return (int)count;
        }
        if (count == 63) return -1;
        password[count++] = (char)byte;
    } while (1);
}

static void hex(char *out, const void *value, size_t len)
{
    static const char digits[] = "0123456789abcdef";
    const unsigned char *bytes = value;
    for (size_t i = 0; i < len; i++) {
        *out++ = digits[bytes[i] >> 4];
        *out++ = digits[bytes[i] & 15];
    }
    *out = '\0';
}

static int ipv4(const char *device, char address[INET_ADDRSTRLEN])
{
    struct ifaddrs *all;
    if (getifaddrs(&all) < 0) return 0;
    int found = 0;
    for (struct ifaddrs *it = all; it; it = it->ifa_next) {
        if (!it->ifa_addr || it->ifa_addr->sa_family != AF_INET ||
            strcmp(it->ifa_name, device) != 0)
            continue;
        const struct sockaddr_in *value = (const struct sockaddr_in *)it->ifa_addr;
        found = inet_ntop(AF_INET, &value->sin_addr, address, INET_ADDRSTRLEN) != NULL;
        break;
    }
    freeifaddrs(all);
    return found;
}

static int connected(struct control *control, int network)
{
    char reply[2048], id[32];
    snprintf(id, sizeof(id), "\nid=%d\n", network);
    return request(control, "STATUS", reply, sizeof(reply)) == 0 &&
           strstr(reply, id) && strstr(reply, "\nwpa_state=COMPLETED\n");
}

static int connect_wifi(struct control *control, char *device,
                        const char *ssid, const char *security, int password_stdin)
{
    size_t ssid_size = strlen(ssid);
    if (!ssid_size || ssid_size > 32) return command_failed("SSID must be 1 to 32 bytes");
    int open_network = strcmp(security, "--open") == 0;
    int sae = strcmp(security, "--wpa3") == 0;
    char credential[129] = {0};
    if (!open_network) {
        char password[65] = {0};
        int count = password_stdin ? read_password_stdin(password) : read_password(password);
        unsigned char psk[32];
        int ok = count >= (sae ? 1 : 8) && count <= 63;
        if (ok && sae) hex(credential, password, (size_t)count);
        if (ok && !sae) {
            ok = PKCS5_PBKDF2_HMAC_SHA1(password, count,
                     (const unsigned char *)ssid, (int)ssid_size, 4096,
                     sizeof(psk), psk);
            if (ok) hex(credential, psk, sizeof(psk));
        }
        OPENSSL_cleanse(password, sizeof(password));
        OPENSSL_cleanse(psk, sizeof(psk));
        if (!ok) return command_failed("password canceled or invalid length");
    }
    char ssid_hex[65], reply[128], *end;
    hex(ssid_hex, ssid, ssid_size);
    int network = -1, result = 1;
    if (request(control, "ADD_NETWORK", reply, sizeof(reply)) < 0) goto done;
    long id = strtol(reply, &end, 10);
    if (end == reply || strcmp(end, "\n") != 0 || id < 0 || id > 1000000) goto done;
    network = (int)id;
    if (send_command(control, "SET_NETWORK %d ssid %s", network, ssid_hex) < 0 ||
        send_command(control, "SET_NETWORK %d key_mgmt %s", network,
                     open_network ? "NONE" : sae ? "SAE" : "WPA-PSK") < 0)
        goto done;
    if (!open_network && send_command(control, "SET_NETWORK %d proto RSN", network) < 0)
        goto done;
    if (!open_network &&
        send_command(control, "SET_NETWORK %d %s %s", network,
                     sae ? "sae_password" : "psk", credential) < 0)
        goto done;
    OPENSSL_cleanse(credential, sizeof(credential));
    if (sae && send_command(control, "SET_NETWORK %d ieee80211w 2", network) < 0)
        goto done;
    char *stop_dhcp[] = {"dhcpcd", "-4", "-k", device, NULL};
    run(stop_dhcp, 1);
    if (send_command(control, "SELECT_NETWORK %d", network) < 0) goto done;
    for (int i = 0; i < 25; i++) {
        if (connected(control, network)) {
            puts("Wi-Fi associated. Requesting IPv4 address...");
            char *dhcp[] = {"dhcpcd", "-4", "-w", "-L", "-t", "25",
                            "-c", DHCP_HOOK, device, NULL};
            char address[INET_ADDRSTRLEN];
            if (run(dhcp, 0) < 0 || !ipv4(device, address)) {
                command_failed("associated, but DHCP did not assign an IPv4 address");
                result = 2;
            } else {
                printf("Connected on %s (%s)\n", device, address);
                result = 0;
            }
            break;
        }
        sleep(1);
    }
done:
    OPENSSL_cleanse(credential, sizeof(credential));
    if (result == 1) {
        if (network >= 0) send_command(control, "REMOVE_NETWORK %d", network);
        command_failed("could not associate; check the SSID, security mode, and password");
    }
    return result;
}

static int usage(void)
{
    return command_failed("usage: wifi [-i interface] devices|scan|status|disconnect|connect SSID [--wpa3|--open] [--password-stdin]");
}

int main(int argc, char **argv)
{
    char device[IFNAMSIZ];
    int first = 1;
    if (argc > 2 && strcmp(argv[1], "-i") == 0) {
        if (!valid_device(argv[2])) return command_failed("wireless interface not found");
        strcpy(device, argv[2]);
        first = 3;
    }
    if (argc <= first) return usage();
    const char *cmd = argv[first];
    int connecting = strcmp(cmd, "connect") == 0;
    int password_stdin = connecting && argc >= first + 3 &&
                         strcmp(argv[argc - 1], "--password-stdin") == 0;
    const int argument_end = argc - password_stdin;
    if (connecting ? (argument_end < first + 2 || argument_end > first + 3) : argc != first + 1)
        return usage();
    if (strcmp(cmd, "devices") == 0) {
        if (list_devices(NULL, 1) <= 0) return command_failed("no wireless interfaces found");
        return 0;
    }
    if (!connecting && strcmp(cmd, "scan") && strcmp(cmd, "status") &&
        strcmp(cmd, "disconnect"))
        return usage();
    const char *security = connecting && argument_end == first + 3 ? argv[first + 2] : "";
    if ((*security && strcmp(security, "--wpa3") && strcmp(security, "--open")) ||
        (password_stdin && strcmp(security, "--open") == 0))
        return usage();
    if (first == 1) {
        int count = list_devices(device, 0);
        if (count <= 0) return command_failed("no wireless interface; check the driver and firmware");
        if (count > 1) return command_failed("multiple wireless interfaces; select one with -i");
    }
    if (mkdir(WIFI_RUN, 0700) < 0 && errno != EEXIST) {
        perror(WIFI_RUN);
        return 1;
    }
    char lock[80];
    snprintf(lock, sizeof(lock), WIFI_RUN "/%s.lock", device);
    int fd = open(lock, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        perror(lock);
        return 1;
    }
    if (flock(fd, LOCK_EX | LOCK_NB) < 0) {
        close(fd);
        return command_failed("interface is busy");
    }
    struct control control;
    int result = 0;
    if (!strcmp(cmd, "status") || !strcmp(cmd, "disconnect")) {
        if (control_open(&control, device) < 0) {
            printf("%s: disconnected\n", device);
            close(fd);
            return 0;
        }
    } else if (start_control(&control, device) < 0) {
        close(fd);
        return command_failed("cannot start WPA supplicant");
    }
    if (connecting) {
        result = connect_wifi(&control, device, argv[first + 1], security, password_stdin);
    } else if (!strcmp(cmd, "scan")) {
        if (scan(&control, device) < 0) result = command_failed("scan failed or timed out");
    } else if (!strcmp(cmd, "status")) {
        char reply[4096];
        if (request(&control, "STATUS", reply, sizeof(reply)) == 0) fputs(reply, stdout);
        else result = command_failed("cannot read connection status");
    } else {
        char *dhcp[] = {"dhcpcd", "-4", "-k", device, NULL};
        run(dhcp, 1);
        if (send_command(&control, "DISCONNECT") < 0 ||
            send_command(&control, "REMOVE_NETWORK all") < 0)
            result = command_failed("disconnect failed");
    }
    control_close(&control);
    close(fd);
    return result;
}
