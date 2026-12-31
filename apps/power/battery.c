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
    static struct { int reads, wrong; long long since, last, slept, base_at; long base, full; } S;
    long long now = clock_ms(CLOCK_MONOTONIC), slept = clock_ms(CLOCK_BOOTTIME) - now;
    /* a second battery taken out or put in: less energy, but nothing was used. Not a little drift: some count with the
     * voltage of the moment */
    if (full != S.full && (S.full <= 0 || labs(full - S.full) > S.full / 10))
        S.reads = S.wrong = 0, S.full = full;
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

/* one battery's own numbers; Wh, W; -1 unknown */
typedef struct {
    int charging, idle, full, percent, limit, cycles;
    double now, whole, design, watts;
    long raw_now, raw_full;             /* as the kernel has them, µWh or µAh */
    char model[70];
} One;

static void read_one(const char *bat, One *o)
{
    char status[32] = "", maker[32] = "", model[32] = "";
    read_line(bat, "status", status, sizeof status);
    o->charging = !strcmp(status, "Charging");
    o->full = !strcmp(status, "Full");
    o->idle = !strcmp(status, "Discharging") || o->full || !strcmp(status, "Not charging");
    o->percent = (int) read_num(bat, "capacity", -1);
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
    o->raw_now = now, o->raw_full = full;
    o->now = now >= 0 ? now * scale : 0;
    o->whole = full >= 0 ? full * scale : 0;
    o->design = design >= 0 ? design * scale : 0;
    o->watts = power >= 0 ? power * 1e-6 : -1;
    if (o->percent < 0)
        o->percent = o->whole > 0 ? (int) (100 * o->now / o->whole + 0.5) : 0;
    o->limit = (int) read_num(bat, "charge_control_end_threshold", 0);
    o->cycles = (int) read_num(bat, "cycle_count", -1);
    read_line(bat, "manufacturer", maker, sizeof maker);
    read_line(bat, "model_name", model, sizeof model);
    snprintf(o->model, sizeof o->model, "%s%s%s", maker, *maker && *model ? " " : "", model);
}

/* Two batteries (many a ThinkPad: one inside, one to take out) are one here: their energy together. The computer empties
 * one after the other, so one of them at 5 % says nothing yet */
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
    One o[4];
    int n = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char dir[512], type[32];
        snprintf(dir, sizeof dir, "%.250s/%.250s", root, e->d_name);
        if (!read_line(dir, "type", type, sizeof type))
            continue;
        if (!strcmp(type, "Mains") && read_num(dir, "online", 0))
            b->plugged = 1;
        else if (!strcmp(type, "Battery") && n < 4 && read_num(dir, "present", 1)) {
            /* a wireless mouse's, keyboard's or gamepad's battery is a Battery too, with scope
             * "Device" (the kernel's HID driver): not the computer's. A desktop with one isn't a
             * laptop, and its low battery must never put the computer to sleep */
            char scope[32] = "";
            read_line(dir, "scope", scope, sizeof scope);
            if (strcmp(scope, "Device"))
                read_one(dir, &o[n++]);
        }
    }
    closedir(d);
    if (!n)
        return 0;
    /* a dead one, one without numbers, or one that can't be read right now: the others are what there is. Its 0 % would
     * pull them down & put the computer to sleep */
    int good = 0;
    for (int i = 0; i < n; i++)
        good += o[i].whole > 0 && o[i].raw_now >= 0;
    for (int i = 0, k = 0; good && good < n && i < n; i++)
        if (o[i].whole > 0 && o[i].raw_now >= 0)
            o[k++] = o[i];
    n = good ? good : n;
    b->present = b->full = 1;
    int idle = 1, sum = 0, known = 1;
    double power = 0, top = 0;
    for (int i = 0; i < n; i++) {
        b->charging |= o[i].charging;
        b->full &= o[i].full;
        idle &= o[i].idle;
        sum += o[i].percent;
        known &= o[i].whole > 0;
        b->now_wh += o[i].now, b->full_wh += o[i].whole, b->design_wh += o[i].design;
        power = power < 0 || o[i].watts < 0 ? -1 : power + o[i].watts;
        b->watts += o[i].watts > 0 ? o[i].watts : 0;
        /* charging: to where it stops, the charge limit when there is one (not to 100 %) */
        top += o[i].limit > 0 && o[i].limit < 100 ? o[i].whole * o[i].limit / 100 : o[i].whole;
        b->limit = b->limit ? b->limit : o[i].limit;
        b->cycles = o[i].cycles > b->cycles ? o[i].cycles : b->cycles;
        size_t l = strlen(b->model);
        if (*o[i].model)
            snprintf(b->model + l, sizeof b->model - l, "%s%s", l ? " + " : "", o[i].model);
    }
    b->percent = n == 1 ? o[0].percent : known ? (int) (100 * b->now_wh / b->full_wh + 0.5) : sum / n;
    /* full on a charger the firmware misses: "Full" or "Not charging" then, still "not plugged in" */
    long now = n == 1 ? o[0].raw_now : known ? (long) (b->now_wh * 1e6) : -1,
         full = n == 1 ? o[0].raw_full : (long) (b->full_wh * 1e6);
    int still = nothing_flows(!b->plugged && idle && power >= 0 ? (long) (power * 1e6) : -1, now, full);
    if (b->charging || still > 0)       /* whatever the mains says */
        b->plugged = 1;
    b->unsure = still < 0;
    if (b->watts > 0.1) {
        double hours = b->charging ? (top - b->now_wh) / b->watts : b->now_wh / b->watts;
        if (!b->full && (b->charging || !b->plugged) && hours > 0)
            b->minutes = (int) (hours * 60 + 0.5);
    }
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
