/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The tray, as slynxcontrol sees it (tray.c): the icons programs gave slynx's watcher. */
#ifndef SLYNX_CONTROL_TRAY_H
#define SLYNX_CONTROL_TRAY_H
#include "slynx.h"

#define MAX_TRAY 16

typedef struct {
    char service[256], path[256];       /* where the program offers it on the bus */
    char id[128], title[256], status[32];
    char wm_class[128];                 /* an old-style icon's window class (xembed.c) */
    char icon_name[128];                /* an icon theme's name, when it gave no pixels */
    char theme_path[512];               /* IconThemePath: the program's own icon folder */
    char menu[256];                     /* its menu's object path (dbusmenu), "" if none */
    int is_menu;                        /* a click should show the menu, not open the program */
    SxImage *img;                       /* its picture, or NULL */
    char owner[64];                     /* the unique name (":1.42") its signals come from */
} TrayItem;

int tray_read(SxApp *app, TrayItem *out, int max, int icon_px); /* how many; icon_px: the size we draw */
void tray_activate(const TrayItem *it, int x, int y);          /* left click: the program's window */
void tray_secondary(const TrayItem *it, int x, int y);         /* middle click */
void tray_context(const TrayItem *it, int x, int y);           /* right click: the program's menu */
/* its own menu (dbusmenu), or NULL; after: called once something was chosen in it */
SxMenu *tray_menu(SxApp *app, const TrayItem *it, void (*after)(void));
/* where its copy is drawn (the middle, on the screen): an old-style icon's window goes there too, so
 * the program opens its own beside it (xembed.c). Nothing for the others: they have no window */
void tray_place(const TrayItem *it, int x, int y);
void tray_free(TrayItem *items, int n);
/* the same item asked again (it said its icon, title or status changed); 0: it's gone */
int tray_read_one(SxApp *app, TrayItem *it, int icon_px);
/* told instead of asking (slynxbar): list() when an item came or went (the watcher's signals, or
 * the watcher itself came back), item(owner, path) when one says it has something new (NewIcon,
 * NewStatus, NewTitle, NewToolTip …). The session bus goes into the main loop for it. 0: no bus */
int tray_watch(SxApp *app, void (*list)(void), void (*item)(const char *owner, const char *path));
/* what came on the bus while we waited for an answer: handed out now (after a tray_read …) */
void tray_drain(void);
const char *tray_label(const TrayItem *it);                    /* its name for people */

#endif
