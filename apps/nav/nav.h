/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav: the slynx menu. */
#ifndef NAV_H
#define NAV_H

/* the installed programs: libslynx's (lib/apps.c, SxProgram) */
#include "slynx.h"

/* ---- the settings: ~/.config/slynx/nav.conf, written by slynxsys (conf.c) ---- */
enum { ACT_LOCK, ACT_SUSPEND, ACT_HIBERNATE, ACT_LOGOUT, ACT_REBOOT, ACT_POWEROFF, N_ACTIONS };
/* the menu's bottom: Tools (Run … Create file), then Session (the actions above, BOTTOM_SESSION + act) */
enum { BOTTOM_RUN, BOTTOM_TERMINAL, BOTTOM_FOLDER, BOTTOM_FILE, BOTTOM_SESSION, N_BOTTOM = BOTTOM_SESSION + N_ACTIONS };
extern const char *const NAV_BOTTOM_KEY[N_BOTTOM];     /* run, terminal, folder, file, lock … poweroff */
extern const char *const NAV_BOTTOM_LABEL[N_BOTTOM];   /* N_(): Run…, Open terminal here … Shut down */
typedef struct {
    char *name;
    char **ids;             /* its programs, in your order */
    int n;
} NavCat;

/* a row of the menu's bottom, in the order shown: one of NAV_BOTTOM_KEY, or a category (key -1, its name); depth 0
 * on its own, 1 in the category above it, 2 in the one inside that */
typedef struct {
    int depth, key;
    char *name;
} NavRow;

typedef struct {
    char **shown;           /* desktop ids you use */
    char **pinned;          /* on top, in this order */
    int n_shown, n_pinned;
    char *cmd[N_ACTIONS];   /* "auto" or a command */
    int show[N_ACTIONS];
    /* the menu's bottom, under a line: its rows and categories (Tools, Session, yours, one inside another), each row
     * always somewhere (none taken out). [menu] bottom= (in order: keys of NAV_BOTTOM_KEY, "[a category]") and a
     * bottom-category= line for each (its name, then the same); older loose= / tools= / session= are read too */
    NavRow *bottom;
    int n_bottom;
    char **cat_id, **cat_name;  /* your own category for a program: [categories] firefox.desktop=Web */
    int n_cat;
    /* the menu as you sorted it (slynxsys): when there, it's the whole menu and
     * pinned / categories above are only kept for older slynxnavs */
    int has_layout;
    char **top;             /* programs on their own, on top, in order */
    int n_top;
    NavCat *cats;           /* the categories in order, each its programs (an empty one isn't shown) */
    int n_cats;
    char **icon_cat, **icon_name;   /* a category's own icon: [category-icons] Games=applications-games */
    int n_icon;
} Conf;

void conf_load(Conf *c);
int conf_is_shown(const Conf *c, const char *id);
const char *conf_category(const Conf *c, const SxProgram *a);    /* yours, or the one from its .desktop file */
int conf_save(const Conf *c);                               /* to ~/.config/slynx/nav.conf */
const char *conf_cat_icon(const Conf *c, const char *cat);  /* a category's own icon, NULL none */
void conf_set_cat_icon(Conf *c, const char *cat, const char *icon);    /* NULL or "": none (the usual) */
const char *conf_file(void);   /* the file that was read */

#endif
