/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Power: the settings (~/.config/slynx/power), the battery, the screen's brightness. Shared by
 * slynxsys (System → power) and slynx-power, which acts on them (powerconf.c, battery.c). */
#ifndef SLYNX_POWER_H
#define SLYNX_POWER_H

/* ---- the settings: minutes, 0 = never; one set plugged in, one on battery ---- */
enum { PW_AC, PW_BAT };
enum { LID_SLEEP, LID_LOCK, LID_NOTHING, LID_OFF };
enum { BTN_ASK, BTN_SLEEP, BTN_OFF };

typedef struct {
    int dim[2], off[2], lock[2], sleep[2];  /* [PW_AC] plugged in, [PW_BAT] on battery */
    int saver[2];                           /* the screensaver (slynxsys → slynxsaver: what it shows); 0 = off */
    int saver_lock[2];                      /* locked by hand: the screensaver at once (slynxlock; only with a time in saver) */
    int dim_to;                             /* dimmed: this % of the brightness it had */
    int lid[2];                             /* LID_* */
    int button;                             /* BTN_* */
    int low_warn, low_sleep;                /* battery %: a warning; sleep (0 = never) */
    int lock_sleep;                         /* lock before every sleep */
    int login_light;                        /* the brightness at each login, %; 0: left as it is */
    int charge_limit;                       /* the battery charges up to this % (50 … 100); 0: left alone */
} PowerConf;

void power_conf_defaults(PowerConf *c);
void power_conf_load(PowerConf *c);         /* the defaults, then what the file says */
int power_conf_save(const PowerConf *c);
const char *power_conf_path(void);

/* ---- the battery (/sys/class/power_supply) ---- */
typedef struct {
    int present;                            /* there is a battery */
    int plugged;                            /* on mains power */
    int unsure;                             /* plugged isn't known yet: ask again in some seconds */
    int percent;                            /* charge */
    int charging, full;
    double now_wh, full_wh, design_wh;      /* energy: now, when full, when new */
    double watts;                           /* what goes in or out now, 0 unknown */
    int minutes;                            /* to empty (or to full), -1 unknown */
    int limit;                              /* charges only to this % (charge_control_end_threshold), 0 unknown */
    int cycles;                             /* charge cycles, -1 unknown */
    char model[64];
} Battery;

int battery_read(Battery *b);               /* 0: no battery (a desktop) */

/* a disk getting full: told once each, through notify (diskfull.c) */
void disk_full_check(void (*notify)(const char *summary, const char *body));

/* ---- the screen's brightness (/sys/class/backlight; set through elogind: no root) ---- */
int backlight_get(int *now, int *max);      /* 0: no backlight */
int backlight_set(int value);               /* 1 done */

#endif
