/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The battery and the screen's brightness, from the kernel's files:
 *
 *   /sys/class/power_supply/<BAT> (Battery)     status, capacity, energy_now/full/full_design
 *                                                 (or charge_* in µAh with voltage), power_now,
 *                                                 charge_control_end_threshold, cycle_count
 *   /sys/class/power_supply/<AC> (Mains)        online: plugged in
 *   /sys/class/backlight/<name>                 brightness, max_brightness
 *
 * The brightness file belongs to root; elogind sets it for the session that asks
 * (org.freedesktop.login1.Session.SetBrightness), so no root and no udev rule. */
#include "fits.h"
#include "power.h"
#include <dbus/dbus.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int read_line(const char *dir, const char *name, char *out, size_t n)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", dir, name);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    int ok = fgets(out, (int) n, f) != NULL;
    fclose(f);
    if (ok)
        out[strcspn(out, "\n")] = 0;
    return ok;
}

static long read_num(const char *dir, const char *name, long fallback)
{
    char s[64];
    return read_line(dir, name, s, sizeof s) ? atol(s) : fallback;
}

static long long clock_ms(clockid_t which)
{
    struct timespec t;
    clock_gettime(which, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* "Not plugged in, discharging", but nothing flows out: a running laptop can't do that on battery. The
 * charger is in, only the firmware missed it (seen on an HP OMEN 16). Not believed at once: just
 * unplugged, some batteries say 0 for a moment too. And not from a battery that always says 0: if its
 * energy falls meanwhile, its 0 counts no more.
 * 1 the charger is in, -1 not known yet, 0 on battery. power in µW, -1 unknown */
#define STILL_MS (10 * 1000)
#define STILL_READS 3
#define STILL_GAP_MS (120 * 1000)           /* no reading for so long: from the start again */
#define STILL_BASE_MS (30 * 60 * 1000)      /* 1 % in half an hour: less than any laptop needs, more than an idle battery loses */
static int nothing_flows(long power, long energy, long full)
{
    static struct { int reads, wrong; long long since, last, slept, base_at; long base; } S;
    long long now = clock_ms(CLOCK_MONOTONIC), slept = clock_ms(CLOCK_BOOTTIME) - now;
    if (S.wrong || power < 0 || power >= 100000) {
        S.reads = 0;
        return 0;
    }
    if (S.reads && (slept - S.slept > 1000 || now - S.last > STILL_GAP_MS))
        S.reads = 0;                    /* asleep in between: the charger may have gone */
    if (!S.reads) {
        S.since = S.base_at = now;
        S.base = energy;
    }
    S.last = now;
    S.slept = slept;
    if (S.reads < STILL_READS)
        S.reads++;
    if (energy >= 0 && full > 0 && S.base - energy >= full / 100) {
        S.wrong = 1;
        return 0;
    }
    if (energy > S.base || now - S.base_at > STILL_BASE_MS) {
        S.base = energy;
        S.base_at = now;
    }
    return S.reads >= STILL_READS && now - S.since >= STILL_MS ? 1 : -1;
}

int battery_read(Battery *b)
{
    memset(b, 0, sizeof *b);
    b->minutes = b->cycles = -1;
    /* SLYNX_POWER_SUPPLY: another folder of the same shape, for tests (a battery charging, low …) */
    const char *root = getenv("SLYNX_POWER_SUPPLY");
    if (!root || !*root)
        root = "/sys/class/power_supply";
    DIR *d = opendir(root);
    if (!d)
        return 0;
    struct dirent *e;
    char bat[512] = "";
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char dir[512], type[32];
        snprintf(dir, sizeof dir, "%.250s/%.250s", root, e->d_name);
        if (!read_line(dir, "type", type, sizeof type))
            continue;
        if (!strcmp(type, "Mains") && read_num(dir, "online", 0))
            b->plugged = 1;
        else if (!strcmp(type, "Battery") && !*bat && read_num(dir, "present", 1)) {
            /* a wireless mouse's, keyboard's or gamepad's battery is a Battery too, with scope
             * "Device" (the kernel's HID driver): not the computer's. A desktop with one isn't a
             * laptop, and its low battery must never put the computer to sleep */
            char scope[32] = "";
            read_line(dir, "scope", scope, sizeof scope);
            if (strcmp(scope, "Device"))
                snprintf(bat, sizeof bat, "%s", dir);
        }
    }
    closedir(d);
    if (!*bat)
        return 0;
    b->present = 1;
    char status[32] = "";
    read_line(bat, "status", status, sizeof status);
    b->charging = !strcmp(status, "Charging");
    b->full = !strcmp(status, "Full");
    b->percent = (int) read_num(bat, "capacity", -1);
    /* energy in µWh, or charge in µAh times the voltage */
    double scale = 1e-6;
    long now = read_num(bat, "energy_now", -1), full = read_num(bat, "energy_full", -1),
         design = read_num(bat, "energy_full_design", -1), power = read_num(bat, "power_now", -1);
    if (now < 0) {
        double volts = read_num(bat, "voltage_min_design", read_num(bat, "voltage_now", 0)) * 1e-6;
        now = read_num(bat, "charge_now", -1);
        full = read_num(bat, "charge_full", -1);
        design = read_num(bat, "charge_full_design", -1);
        long cur = read_num(bat, "current_now", -1);
        scale = volts * 1e-6;
        power = cur >= 0 ? (long) (cur * volts) : -1;    /* µA × V = µW */
    }
    b->now_wh = now >= 0 ? now * scale : 0;
    b->full_wh = full >= 0 ? full * scale : 0;
    b->design_wh = design >= 0 ? design * scale : 0;
    b->watts = power > 0 ? power * 1e-6 : 0;
    /* full on a charger the firmware misses: "Full" or "Not charging" then, still "not plugged in" */
    int idle = !strcmp(status, "Discharging") || b->full || !strcmp(status, "Not charging");
    int still = nothing_flows(!b->plugged && idle ? power : -1, now, full);
    if (b->charging || still > 0)       /* whatever the mains says */
        b->plugged = 1;
    b->unsure = still < 0;
    if (b->percent < 0)
        b->percent = b->full_wh > 0 ? (int) (100 * b->now_wh / b->full_wh + 0.5) : 0;
    b->limit = (int) read_num(bat, "charge_control_end_threshold", 0);
    if (b->watts > 0.1) {
        /* charging: to where it stops, the charge limit when there is one (not to 100 %) */
        double top = b->limit > 0 && b->limit < 100 ? b->full_wh * b->limit / 100 : b->full_wh;
        double hours = b->charging ? (top - b->now_wh) / b->watts : b->now_wh / b->watts;
        if (!b->full && (b->charging || !b->plugged) && hours > 0)
            b->minutes = (int) (hours * 60 + 0.5);
    }
    b->cycles = (int) read_num(bat, "cycle_count", -1);
    char maker[32] = "", model[32] = "";
    read_line(bat, "manufacturer", maker, sizeof maker);
    read_line(bat, "model_name", model, sizeof model);
    snprintf(b->model, sizeof b->model, "%s%s%s", maker, *maker && *model ? " " : "", model);
    return 1;
}

/* ---- brightness ---- */
static int backlight_dir(char *dir, size_t n, char *name, size_t nn)
{
    DIR *d = opendir("/sys/class/backlight");
    if (!d)
        return 0;
    struct dirent *e;
    int found = 0;
    while (!found && (e = readdir(d)))
        if (e->d_name[0] != '.') {
            if (sx_fitsn(dir, n, "/sys/class/backlight/%s", e->d_name) && sx_fitsn(name, nn, "%s", e->d_name))
                found = 1;                      /* a cut name is another device */
        }
    closedir(d);
    return found;
}

int backlight_get(int *now, int *max)
{
    char dir[512], name[128];
    if (!backlight_dir(dir, sizeof dir, name, sizeof name))
        return 0;
    *max = (int) read_num(dir, "max_brightness", 0);
    *now = (int) read_num(dir, "brightness", 0);
    return *max > 0;
}

/* our login session's object at elogind */
static int session_path(DBusConnection *c, char *out, size_t n)
{
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.login1", "/org/freedesktop/login1",
                                                  "org.freedesktop.login1.Manager", "GetSessionByPID");
    dbus_uint32_t pid = (dbus_uint32_t) getpid();
    dbus_message_append_args(m, DBUS_TYPE_UINT32, &pid, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 2000, NULL);
    dbus_message_unref(m);
    const char *p = NULL;
    int ok = r && dbus_message_get_args(r, NULL, DBUS_TYPE_OBJECT_PATH, &p, DBUS_TYPE_INVALID) && p;
    if (ok)
        snprintf(out, n, "%s", p);
    if (r)
        dbus_message_unref(r);
    return ok;
}

int backlight_set(int value)
{
    char dir[512], name[128], session[256];
    if (!backlight_dir(dir, sizeof dir, name, sizeof name))
        return 0;
    DBusConnection *c = dbus_bus_get(DBUS_BUS_SYSTEM, NULL);
    if (!c)
        return 0;
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    static char cached[256];
    if (!*cached && !session_path(c, cached, sizeof cached))
        return 0;
    snprintf(session, sizeof session, "%s", cached);
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.login1", session,
                                                  "org.freedesktop.login1.Session", "SetBrightness");
    const char *sub = "backlight", *dev = name;
    dbus_uint32_t v = value < 0 ? 0 : (dbus_uint32_t) value;
    dbus_message_append_args(m, DBUS_TYPE_STRING, &sub, DBUS_TYPE_STRING, &dev, DBUS_TYPE_UINT32, &v,
                             DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 2000, NULL);
    dbus_message_unref(m);
    if (r)
        dbus_message_unref(r);
    return r != NULL;
}
