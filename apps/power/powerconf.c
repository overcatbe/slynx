/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The power settings: ~/.config/slynx/power, "name = value" lines (minutes, 0 = never).
 *
 *   ac-saver = 0    bat-saver = 0    (the screensaver; 0 = off, as it comes)
 *   ac-saver-lock = yes   bat-saver-lock = yes   (locked by hand: at once, if it has a time)
 *   ac-dim = 0      ac-off = 60      ac-lock = 60      ac-sleep = 0       plugged in
 *   bat-dim = 3     bat-off = 5      bat-lock = 5      bat-sleep = 15     on battery
 *   dim-to = 30     (% of the brightness it had)
 *   login-light = 20                 (the brightness at each login, %; 0 = left as it is)
 *   ac-lid = sleep  bat-lid = sleep  (sleep, lock, nothing, off)
 *   power-button = ask               (ask, sleep, off)
 *   low-warn = 10   low-sleep = 5    (battery %)
 *   lock-sleep = yes                 (lock before every sleep)
 *   charge-limit = 80                (the battery charges up to this %; 0 = left as it is)
 *
 * slynx-power reads it again when it changes; slynxsys writes it. */
#include "slynx.h"
#include "power.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

const char *power_conf_path(void)
{
    static char path[1024];
    sx_config_path("slynx/power", path, sizeof path);
    return path;
}

void power_conf_defaults(PowerConf *c)
{
    *c = (PowerConf) { .dim = { 0, 3 }, .off = { 60, 5 }, .lock = { 60, 5 }, .sleep = { 0, 15 }, .dim_to = 30,
                       .lid = { LID_SLEEP, LID_SLEEP }, .button = BTN_ASK, .low_warn = 10, .low_sleep = 5,
                       .lock_sleep = 1, .saver_lock = { 1, 1 } };
}

static const char *const LID[] = { "sleep", "lock", "nothing", "off" };
static const char *const BTN[] = { "ask", "sleep", "off" };

static int word(const char *v, const char *const *words, int n, int fallback)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(v, words[i]))
            return i;
    return fallback;
}

void power_conf_load(PowerConf *c)
{
    power_conf_defaults(c);
    FILE *f = fopen(power_conf_path(), "r");
    if (!f)
        return;
    char line[256];
    while (fgets(line, sizeof line, f)) {
        char key[64], val[64];
        if (line[0] == '#' || sscanf(line, " %63[^= ] = %63s", key, val) != 2)
            continue;
        int n = atoi(val);
        struct { const char *name; int *at; } I[] = {
            { "ac-dim", &c->dim[PW_AC] }, { "bat-dim", &c->dim[PW_BAT] }, { "ac-off", &c->off[PW_AC] },
            { "bat-off", &c->off[PW_BAT] }, { "ac-lock", &c->lock[PW_AC] }, { "bat-lock", &c->lock[PW_BAT] },
            { "ac-sleep", &c->sleep[PW_AC] }, { "bat-sleep", &c->sleep[PW_BAT] }, { "dim-to", &c->dim_to },
            { "ac-saver", &c->saver[PW_AC] }, { "bat-saver", &c->saver[PW_BAT] },
            { "low-warn", &c->low_warn }, { "low-sleep", &c->low_sleep }, { "charge-limit", &c->charge_limit },
            { "login-light", &c->login_light },
        };
        for (size_t i = 0; i < sizeof I / sizeof I[0]; i++)
            if (!strcmp(key, I[i].name))
                *I[i].at = n < 0 ? 0 : n;
        if (!strcmp(key, "ac-lid"))
            c->lid[PW_AC] = word(val, LID, 4, LID_SLEEP);
        else if (!strcmp(key, "bat-lid"))
            c->lid[PW_BAT] = word(val, LID, 4, LID_SLEEP);
        else if (!strcmp(key, "power-button"))
            c->button = word(val, BTN, 3, BTN_ASK);
        else if (!strcmp(key, "ac-saver-lock"))
            c->saver_lock[PW_AC] = !strcmp(val, "yes");
        else if (!strcmp(key, "bat-saver-lock"))
            c->saver_lock[PW_BAT] = !strcmp(val, "yes");
        else if (!strcmp(key, "lock-sleep"))
            c->lock_sleep = !strcmp(val, "yes");
    }
    fclose(f);
    if (c->dim_to < 5 || c->dim_to > 100)
        c->dim_to = 30;
    if (c->login_light > 100)
        c->login_light = 100;
    if (c->charge_limit && (c->charge_limit < 50 || c->charge_limit > 100))
        c->charge_limit = 0;
}

int power_conf_save(const PowerConf *c)
{
    const char *path = power_conf_path();
    char dir[1024], tmp[1100];
    snprintf(dir, sizeof dir, "%s", path);
    char *slash = strrchr(dir, '/');
    if (slash) {
        *slash = 0;
        char *p = strrchr(dir, '/');    /* ~/.config, then ~/.config/slynx */
        if (p) {
            *p = 0;
            mkdir(dir, 0755);
            *p = '/';
        }
        mkdir(dir, 0755);
    }
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *f = fopen(tmp, "w");
    if (!f)
        return 0;
    fprintf(f, "# slynx power settings (slynxsys → system → power); minutes, 0 = never\n");
    fprintf(f, "ac-saver = %d\nbat-saver = %d\n", c->saver[PW_AC], c->saver[PW_BAT]);
    fprintf(f, "ac-saver-lock = %s\nbat-saver-lock = %s\n", c->saver_lock[PW_AC] ? "yes" : "no",
            c->saver_lock[PW_BAT] ? "yes" : "no");
    fprintf(f, "ac-dim = %d\nac-off = %d\nac-lock = %d\nac-sleep = %d\n", c->dim[PW_AC], c->off[PW_AC],
            c->lock[PW_AC], c->sleep[PW_AC]);
    fprintf(f, "bat-dim = %d\nbat-off = %d\nbat-lock = %d\nbat-sleep = %d\n", c->dim[PW_BAT], c->off[PW_BAT],
            c->lock[PW_BAT], c->sleep[PW_BAT]);
    fprintf(f, "dim-to = %d\nac-lid = %s\nbat-lid = %s\npower-button = %s\n", c->dim_to, LID[c->lid[PW_AC]],
            LID[c->lid[PW_BAT]], BTN[c->button]);
    fprintf(f, "low-warn = %d\nlow-sleep = %d\nlock-sleep = %s\ncharge-limit = %d\n", c->low_warn, c->low_sleep,
            c->lock_sleep ? "yes" : "no", c->charge_limit);
    fprintf(f, "login-light = %d\n", c->login_light);
    int ok = fclose(f) == 0;
    return ok && rename(tmp, path) == 0;
}
