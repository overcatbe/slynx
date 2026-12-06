/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Keyboard layouts (xkb.c): the ones X comes with (rules/evdev.lst) and your own
 * (~/.config/xkb/symbols, and files X has that its list doesn't name). */
#ifndef SYS_XKB_H
#define SYS_XKB_H

#define XKB_MAX_LAYOUTS 400
#define XKB_MAX_VARIANTS 64

typedef struct {
    char name[32];                  /* "us", "de", "my_keyboard" */
    char variant[48];               /* yours: each part of the file its own entry ("game"); "" the main one */
    char desc[96];                  /* "English (US)" */
    int own;                        /* yours, not one X comes with */
} XkbLayout;

typedef struct {
    char name[48], desc[96];        /* "" = the layout's own (basic) */
} XkbVariant;

int xkb_layouts(XkbLayout *out, int max);                    /* own ones first, then by description */
int xkb_variants(const char *layout, XkbVariant *out, int max);   /* the first is always "" (basic) */
const char *xkb_user_dir(void);                              /* ~/.config/xkb */
int xkb_exists(const char *name);       /* a layout X can find: yours or X's own ("my_keyboard_game", "de") */

/* your own layouts: the files in ~/.config/xkb/symbols */
int xkb_own(char names[][32], int max);
int xkb_valid_name(const char *name);                        /* a-z, 0-9, _ - (a file name XKB takes) */
/* a new one: name, starting from the layout base (its keys, then yours); 0 with why in msg */
int xkb_create(const char *name, const char *base, char *msg, int len);
char *xkb_read(const char *name);                            /* its file, malloc'd; NULL none */
/* text as the layout name, compiled by X's xkbcomp: 1 fine; else 0 and what it said */
int xkb_check(const char *name, const char *text, char *msg, int len);
int xkb_write(const char *name, const char *text);
int xkb_remove(const char *name);

/* the switch keys between layouts (XKB's grp: options), "" = none */
extern const char *const XKB_SWITCH[], *const XKB_SWITCH_NAMES[];
extern const int XKB_N_SWITCH;

#endif
