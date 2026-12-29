#ifndef PLANUX_LID_WAKE_H
#define PLANUX_LID_WAKE_H

#include "power.h"
#include <errno.h>
#include <fcntl.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum lid_source {
    LID_MOUSE = 1, LID_BLUETOOTH = 2, LID_WIFI = 4, LID_ETHERNET = 8
};

// Only devices changed by this sleep transaction are restored. The directory
// descriptors stay pinned across suspend, even if a USB port is reused.
struct lid_wake_guard {
    struct {
        int dir;
        int restore_enabled;
        unsigned kind;
        int restore_control;
    } held[16];
    size_t count;
    unsigned usb_mode, usb_count;
    const char *usb_skip;
    struct {
        char port[32];
        const char *before, *action, *restore;
    } usb[16];
    unsigned enabled, disabled, unavailable;
    unsigned filtered, failed, restore_failed;
};

static int wake_read(int dir, const char *name, char value[64])
{
    int fd = openat(dir, name, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return 0;
    ssize_t n;
    do n = read(fd, value, 63); while (n < 0 && errno == EINTR);
    int error = errno;
    close(fd);
    if (n <= 0 || n == 63) {
        errno = n < 0 ? error : EIO;
        return 0;
    }
    value[n] = 0;
    value[strcspn(value, "\r\n")] = 0;
    return 1;
}

static int wake_matches(int dir, const char *name, const char *expected)
{
    char value[64];
    return wake_read(dir, name, value) && !strcmp(value + strspn(value, " \t"), expected);
}

static unsigned usb_wake_kind(int dir, const char *port)
{
    // Match the fixed Bluetooth controller, never its hub or the host bus.
    if (wake_matches(dir, "bDeviceClass", "e0") &&
        wake_matches(dir, "bDeviceSubClass", "01") &&
        wake_matches(dir, "bDeviceProtocol", "01") &&
        wake_matches(dir, "removable", "fixed")) return LID_BLUETOOTH;
    if (!wake_matches(dir, "bDeviceClass", "00")) return 0;
    // The VXE receiver advertises an extra keyboard interface. Do not
    // generalize that exception to other multi-function HID receivers.
    if (wake_matches(dir, "bNumInterfaces", "3") &&
        wake_matches(dir, "idVendor", "3554") && wake_matches(dir, "idProduct", "f58e") &&
        wake_matches(dir, "product", "VXE Mouse 1K Dongle")) return LID_MOUSE;
    if (!wake_matches(dir, "bNumInterfaces", "1")) return 0;
    char config[64], interface[96];
    if (!wake_read(dir, "bConfigurationValue", config) || !*config ||
        config[strspn(config, "0123456789")]) return 0;
    int n = snprintf(interface, sizeof(interface), "%s:%s.0", port, config);
    if (n < 0 || n >= (int)sizeof(interface)) return 0;
    int hid = openat(dir, interface, O_DIRECTORY | O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (hid < 0) return 0;
    int mouse = wake_matches(hid, "bInterfaceClass", "03") &&
                wake_matches(hid, "bInterfaceSubClass", "01") &&
                wake_matches(hid, "bInterfaceProtocol", "02");
    close(hid);
    return mouse ? LID_MOUSE : 0;
}

static unsigned network_wake_kind(int dir)
{
    // Only physical PCI network endpoints reached from a netdev. Exclude
    // bridges, virtual links and non-WLAN network controllers.
    if (wake_matches(dir, "class", "0x020000")) return LID_ETHERNET;
    struct stat st;
    if (wake_matches(dir, "class", "0x028000") &&
        !fstatat(dir, "ieee80211", &st, AT_SYMLINK_NOFOLLOW) && S_ISDIR(st.st_mode))
        return LID_WIFI;
    return 0;
}

static int button_can_wake(const char *pattern)
{
    glob_t buttons = {0};
    char value[32];
    int enabled = !glob(pattern, 0, NULL, &buttons) && buttons.gl_pathc == 1 &&
                  !power_read(buttons.gl_pathv[0], value, sizeof(value)) && !strcmp(value, "enabled");
    globfree(&buttons);
    return enabled;
}

static int internal_panel_only(void)
{
    glob_t ports = {0};
    int internal = 0;
    if (!glob("/sys/class/drm/card*-*/status", 0, NULL, &ports)) {
        for (size_t i = 0; i < ports.gl_pathc; ++i) {
            const char *path = ports.gl_pathv[i];
            char state[32];
            if (!power_read(path, state, sizeof(state))) {
                if (!strcmp(state, "disconnected")) continue;
                if (strstr(path, "-eDP-") && !strcmp(state, "connected")) {
                    internal = 1;
                    continue;
                }
            }
            internal = 0;
            break;
        }
    }
    globfree(&ports);
    return internal;
}

static int wake_enabled(int dir)
{
    char value[64];
    if (!wake_read(dir, "power/wakeup", value)) return -1;
    if (!strcmp(value, "enabled")) return 1;
    if (!strcmp(value, "disabled")) return 0;
    errno = EINVAL;
    return -1;
}

static int write_switch(int dir, const char *name, const char *to)
{
    int fd = openat(dir, name, O_WRONLY | O_TRUNC | O_CLOEXEC);
    if (fd < 0) return 0;
    size_t size = strlen(to);
    ssize_t n;
    do n = write(fd, to, size); while (n < 0 && errno == EINTR);
    close(fd);
    return n == (ssize_t)size;
}

// A separate, opt-in runtime PM experiment. Never inherit the multifunction
// receiver exception from the system wake filter. Use the same pinned fd.
static const char *mouse_pm_blocker(int dir, const char *port)
{
    if (!wake_matches(dir, "bNumInterfaces", "1")) return "composite";
    if (!wake_matches(dir, "removable", "removable")) return "not-external";
    if (wake_enabled(dir) != 0) return "wake-not-disabled";
    char delay[64];
    if (!wake_read(dir, "power/autosuspend_delay_ms", delay) || !*delay ||
        delay[strspn(delay, "0123456789")]) return "delay-disabled-or-unknown";
    char config[64], path[144];
    if (!wake_read(dir, "bConfigurationValue", config) || !*config ||
        config[strspn(config, "0123456789")]) return "unknown-config";
    snprintf(path, sizeof(path), "%.31s:%s.0/supports_autosuspend", port, config);
    return wake_matches(dir, path, "1") ? NULL : "unsupported";
}

static const char *restore_mouse_pm(int dir)
{
    for (int attempt = 0; attempt < 2; ++attempt) {
        if (wake_matches(dir, "power/control", "on")) return "already-on";
        if (!wake_matches(dir, "power/control", "auto")) continue;
        if (write_switch(dir, "power/control", "on") &&
            wake_matches(dir, "power/control", "on")) return "verified-on";
    }
    return "unconfirmed";
}

static void prepare_mouse_pm(struct lid_wake_guard *guard, size_t i, const char *port)
{
    if (strlen(port) >= sizeof(guard->usb[i].port) || port[strspn(port, "0123456789-.")]) return;
    int dir = guard->held[i].dir;
    guard->usb_count++;
    strcpy(guard->usb[i].port, port);
    const char *before = wake_matches(dir, "power/control", "on") ? "on" :
                         wake_matches(dir, "power/control", "auto") ? "auto" : "unknown";
    guard->usb[i].before = before;
    const char *action = mouse_pm_blocker(dir, port);
    if (!action) {
        if (strcmp(before, "on")) action = !strcmp(before, "auto") ? "already-auto" : "unknown-control";
        else if (guard->usb_mode == 1) action = "eligible";
        else if (!wake_matches(dir, "power/control", "on")) action = "changed";
        else if (!write_switch(dir, "power/control", "auto")) action = "write-failed";
        else if (wake_matches(dir, "power/control", "auto")) {
            action = "verified-auto";
            guard->held[i].restore_control = 1;
        } else {
            action = "verify-failed";
            guard->usb[i].restore = restore_mouse_pm(dir);
            guard->held[i].restore_control = !strcmp(guard->usb[i].restore, "unconfirmed");
        }
    }
    guard->usb[i].action = action;
}

static void release_lid_wake(struct lid_wake_guard *guard)
{
    while (guard->count) {
        size_t i = --guard->count;
        int dir = guard->held[i].dir;
        if (guard->held[i].restore_control) {
            guard->usb[i].restore = restore_mouse_pm(dir);
            guard->held[i].restore_control = 0;
            if (!strcmp(guard->usb[i].restore, "unconfirmed"))
                fputs("Planux: USB mouse runtime PM restore unconfirmed\n", stderr);
        }
        if (!guard->held[i].restore_enabled) {
            close(dir);
            continue;
        }
        int enabled = wake_enabled(dir);
        for (int attempt = 0; enabled != 1 && attempt < 2; ++attempt) {
            if (!enabled) write_switch(dir, "power/wakeup", "enabled");
            enabled = wake_enabled(dir);
        }
        if (enabled != 1 && !(enabled < 0 && (errno == ENODEV || errno == ENOENT)))
            guard->restore_failed |= guard->held[i].kind;
        close(dir);
    }
}

// Return true only when the caller's directory fd has been retained.
static int filter_lid_source(struct lid_wake_guard *guard, int dir, unsigned kind, int enabled)
{
    struct stat current;
    if (fstat(dir, &current)) {
        guard->failed |= kind;
        return 0;
    }
    // A driver may re-enable wake on resume. Reapply without acquiring a
    // second restore obligation for the same device or a second netdev.
    size_t i;
    for (i = 0; i < guard->count; ++i) {
        struct stat saved;
        if (!fstat(guard->held[i].dir, &saved) && saved.st_dev == current.st_dev &&
            saved.st_ino == current.st_ino) break;
    }
    if (i == sizeof(guard->held) / sizeof(guard->held[0])) {
        if (enabled) guard->failed |= kind;
        return 0;
    }
    if (enabled) {
        if (wake_enabled(dir) != 1 || !write_switch(dir, "power/wakeup", "disabled")) {
            guard->failed |= kind;
            return 0;
        }
        // On inconclusive readback keep the restore obligation.
        if (wake_enabled(dir) == 0) guard->filtered |= kind;
        else guard->failed |= kind;
    }
    if (i < guard->count) return 0;
    // Keep the first observation even for disabled devices. A later
    // driver reset must never authorize us to turn wake on at lid open.
    guard->held[i].dir = dir;
    guard->held[i].restore_enabled = enabled;
    guard->held[i].kind = kind;
    ++guard->count;
    return 1;
}

static void scan_lid_sources(struct lid_wake_guard *guard, int filter)
{
    for (int usb = 0; usb <= 1; ++usb) {
        glob_t paths = {0};
        const char *pattern = usb ? "/sys/bus/usb/devices/*-*" : "/sys/class/net/*/device";
        if (!glob(pattern, 0, NULL, &paths)) {
            for (size_t i = 0; i < paths.gl_pathc; ++i) {
                const char *path = paths.gl_pathv[i];
                const char *leaf = strrchr(path, '/');
                if (!leaf || (usb && strchr(leaf, ':'))) continue;
                int dir = open(path, O_DIRECTORY | O_RDONLY | O_CLOEXEC);
                if (dir < 0) continue;
                unsigned kind = usb ? usb_wake_kind(dir, leaf + 1) : network_wake_kind(dir);
                int state = kind ? wake_enabled(dir) : -1;
                if (state == 1) guard->enabled |= kind;
                else if (!state) guard->disabled |= kind;
                else guard->unavailable |= kind;
                if (filter && state >= 0 && filter_lid_source(guard, dir, kind, state)) {
                    if (guard->usb_mode && kind == LID_MOUSE)
                        prepare_mouse_pm(guard, guard->count - 1, leaf + 1);
                    continue;
                }
                close(dir);
            }
        }
        globfree(&paths);
    }
}

static const char *lid_wake_skip_reason(struct battery battery)
{
    if (battery.external_power) return "external power online";
    if (!battery.discharging) return "battery discharge not confirmed";
    if (!internal_panel_only()) return "internal-only display not confirmed";
    if (!button_can_wake("/sys/bus/acpi/devices/PNP0C0D:*/physical_node/power/wakeup"))
        return "lid wake not confirmed";
    if (!button_can_wake("/sys/bus/acpi/devices/PNP0C0C:*/physical_node/power/wakeup"))
        return "power button wake not confirmed";
    return NULL;
}

static void prepare_lid_wake(struct lid_wake_guard *guard, struct battery battery)
{
    const char *reason = lid_wake_skip_reason(battery);
    if (reason) {
        if (guard->usb_mode) guard->usb_skip = reason;
        release_lid_wake(guard);
        return;
    }
    scan_lid_sources(guard, 1);
}

static void wake_names(unsigned kinds, char names[40])
{
    snprintf(names, 40, "%s%s%s%s", kinds & LID_MOUSE ? "mouse " : "",
             kinds & LID_BLUETOOTH ? "Bluetooth " : "", kinds & LID_WIFI ? "Wi-Fi " : "",
             kinds & LID_ETHERNET ? "Ethernet " : "");
    if (*names) names[strlen(names) - 1] = '\0';
    else strcpy(names, "none");
}

#endif
