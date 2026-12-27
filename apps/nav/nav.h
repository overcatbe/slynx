/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav: the slynx menu. */
#ifndef NAV_H
#define NAV_H

/* the installed programs: libslynx's (lib/apps.c, SxProgram) */
#include "slynx.h"

/* ---- the settings: ~/.config/slynx/nav.conf, written by slynxsys (conf.c) ---- */
enum { ACT_LOCK, ACT_SUSPEND, ACT_HIBERNATE, ACT_LOGOUT, ACT_REBOOT, ACT_POWEROFF, N_ACTIONS };
/* the menu's own rows: moved anywhere, never taken out. The tools, the actions above (NAV_SESSION + act), slynxsys,
 * Show all, Nav settings… */
enum { NAV_RUN, NAV_TERMINAL, NAV_FOLDER, NAV_FILE, NAV_SESSION, NAV_SLYNXSYS = NAV_SESSION + N_ACTIONS,
       NAV_SHOW_ALL, NAV_SETTINGS, N_NAV_KEYS };
extern const char *const NAV_KEY[N_NAV_KEYS];       /* run, terminal, folder, file, lock … poweroff, slynxsys, showall, settings */
extern const char *const NAV_LABEL[N_NAV_KEYS];     /* N_(): Run…, Open terminal here … Shut down, slynxsys, Show all … */
typedef struct {
    char *name;
    char **ids;             /* what is in it, in order, as nav.conf says it (conf.c) */
    int n;
} NavCat;

/* a row of the menu, in the order shown; depth 0 on its own, 1 in the category above it, 2 in the one inside that */
enum { ROW_APP, ROW_KEY, ROW_SEP, ROW_CAT };
typedef struct {
    int depth, kind;
    int key;                /* ROW_KEY: NAV_RUN … */
    char *id;               /* ROW_APP: its desktop id; ROW_CAT: its name */
} NavRow;

typedef struct {
    char **shown;           /* desktop ids you use */
    char **pinned;          /* on top, in this order */
    int n_shown, n_pinned;
    char *cmd[N_ACTIONS];   /* "auto" or a command */
    int show[N_ACTIONS];
    /* the whole menu, made by conf_rows: every one of NAV_KEY is in it once */
    NavRow *rows;
    int n_rows;
    char **cat_id, **cat_name;  /* your own category for a program: [categories] firefox.desktop=Web */
    int n_cat;
    /* as read, for conf_rows: the menu's list and its categories */
    char **menu;
    int n_menu;
    NavCat *cats;
    int n_cats;
    char **known;           /* slynx's own programs the menu has offered once: one of them not in it was taken out */
    int n_known, has_known; /* has_known: the file says so (none before 0.5.4 did) */
    int fresh;              /* no file yet */
    int unsorted;           /* a file from before [layout]: shown / pinned / categories say what is in it */
    char **icon_cat, **icon_name;   /* a category's own icon: [category-icons] Games=applications-games */
    int n_icon;
    char **name_id, **name_own;     /* your own name for a program: [program-names] firefox.desktop=Web */
    int n_name;
} Conf;

void conf_load(Conf *c);
void conf_rows(Conf *c, SxProgram **apps, int n);           /* after conf_load: c->rows, the menu */
void conf_rows_free(Conf *c);
void conf_row_add(Conf *c, int depth, int kind, int key, const char *id);
int conf_is_shown(const Conf *c, const char *id);
const char *conf_category(const Conf *c, const SxProgram *a);    /* yours, or the one from its .desktop file */
int conf_save(const Conf *c);                               /* to ~/.config/slynx/nav.conf */
const char *conf_cat_icon(const Conf *c, const char *cat);  /* a category's own icon, NULL none */
void conf_set_cat_icon(Conf *c, const char *cat, const char *icon);    /* NULL or "": none (the usual) */
const char *conf_program_name(const Conf *c, const char *id);   /* your own name for a program, NULL none */
void conf_set_program_name(Conf *c, const char *id, const char *name);  /* NULL or "": none (the program's own) */
const char *conf_file(void);   /* the file that was read */

#endif
