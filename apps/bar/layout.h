/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A bar's layout (layout.c): what it shows, in which order, on which side. slynxbar reads it,
 * slynxsys → Programs → slynxbar writes it. One line in the bar's settings (bar, bar2 … bar4):
 *
 *   layout = menu, app:chromium.desktop, drawer:Editors[slynxedit.desktop;geany.desktop], windows | tray, clock
 *
 * The left side (top, standing) before "|", the right side (bottom) after it. Two places are fixed: the menu
 * is first and the windows are last on the left side (they take the room left over: what comes after them
 * is on the far end). An older line with another order is read in this one. "windows" is on one bar
 * only (slynxsys sees to it). No layout line yet: one made from the older switches (menu, launchers,
 * windows … = yes/no) and slynxcontrol's launchers, so a bar looks as it did. */
#ifndef SLYNX_BAR_LAYOUT_H
#define SLYNX_BAR_LAYOUT_H
#include <stddef.h>

enum { L_MENU, L_APP, L_DRAWER, L_WINDOWS, L_TRAY, L_DESKS, L_NET, L_SND, L_CLIP, L_CLOCK, L_BAT, L_KBD, L_MUSIC, L_OSK,
       L_BT, L_LOCKS, L_TEMP, L_QUIET, L_SEP, L_KINDS };   /* L_KBD: the layout in use; L_OSK: slynxkbd, the on-screen keyboard;
                                  * L_LOCKS: Caps Lock and Num Lock, for keyboards without lights;
                                  * L_TEMP: the screens' colour temperature; L_QUIET: do not disturb; L_SEP: a line between two, as many as you like */

#define LAYOUT_MAX 64           /* entries on one bar */
#define DRAWER_MAX 12           /* programs in one drawer */

typedef struct {
    int kind;                   /* L_* */
    int side;                   /* 0 left (top), 1 right (bottom) */
    char id[128];               /* L_APP: its desktop file id; L_DRAWER: its name */
    char apps[DRAWER_MAX][128]; /* L_DRAWER: its programs, the first on its face */
    int n_apps;
} LayoutEnt;

/* bar n's layout (prog: "bar", "bar2" …) into out; how many */
int layout_read(const char *prog, int n, LayoutEnt *out, int max);
/* the menu first, the windows last on the left side; 1: something moved */
int layout_order(LayoutEnt *e, int count);
/* into the bar's settings (not saved: sx_settings_save does that) */
void layout_put(const char *prog, const LayoutEnt *e, int count);
const char *layout_word(int kind);          /* "menu", "windows" … ("app", "drawer" for those) */

/* "Add to a bar…" on a window's button: the bar leaves a note (~/.cache/slynx/bar-add: the bar,
 * the program's desktop file id) and opens slynxsys → slynxbar, which takes it (and removes it):
 * the program ticked on that bar, at the end of its left side, for you to place and Apply */
int layout_add_note_put(int bar, const char *id);
int layout_add_note_take(int *bar, char *id, size_t n);    /* 1: there was one */

#endif
