/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav: the slynx menu. slynx-wm starts it on a right-click on the empty desktop; it opens at
 * the mouse and ends when the menu (and any window it opened) closes.
 *
 * slynx-wm's keys (slynxsys → Keys) start it too, for what it already knows: --run (Alt+F2: a
 * command), --session (Ctrl+Alt+Delete: lock, log out, restart, shut down), --lock, --files (your
 * file manager) and --window ID X Y [BAR EDGE] (that window's menu: Alt+Space, a right click on its
 * title bar, or on its button on a bar: then which bar and its edge, so it opens beside it).
 *
 * In it: your pinned programs, then the categories with the programs you use
 * (all of them with "Show all"); sorted in slynxsys ([layout] in nav.conf), exactly in that order, the desktop's own items (a terminal here, create a folder, a file),
 * lock / log out / restart / shut down (the last three ask first), and the settings. */
#include "slynx.h"
#include "nav.h"
#include <dbus/dbus.h>
#include "../wm/tiling.h"
#include "../bar/layout.h"
#include <dirent.h>
#include <X11/Xatom.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static SxApp *A;
static Conf CONF;
static SxProgram **APPS;
static int N_APPS;
static int SHOW_ALL;            /* only while the menu is open: it always opens with your programs */
static int MENU_X, MENU_Y;

/* ---- starting things ---- */



static void launch(SxProgram *a)
{
    sx_program_run(a, NULL);            /* its Path, its terminal if it asks (lib/apps.c) */
}


/* is prog a program in $PATH? Looked up here, no shell: we ignore SIGCHLD (started programs
 * mustn't become zombies), and then system() can't collect its own child and always "fails" */

/* ---- the desktop folder (xdg-user-dirs), for the terminal and the create items ---- */
static void desktop_dir(char *out, size_t n)
{
    const char *home = getenv("HOME");
    snprintf(out, n, "%s/Desktop", home ? home : "");
    char path[1024];
    sx_config_path("user-dirs.dirs", path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[1024];
    while (fgets(line, sizeof line, f)) {
        char *v = strstr(line, "XDG_DESKTOP_DIR=\"");
        if (v != line)
            continue;
        v += strlen("XDG_DESKTOP_DIR=\"");
        v[strcspn(v, "\"")] = 0;
        if (!strncmp(v, "$HOME", 5))
            snprintf(out, n, "%s%s", home ? home : "", v + 5);
        else
            snprintf(out, n, "%s", v);
    }
    fclose(f);
}

/* ---- session: lock, log out, restart, shut down ---- */
static const char *ACTION_LABEL[N_ACTIONS] = { N_("Lock screen"), N_("Suspend"), N_("Hibernate"), N_("Log out"),
                                                N_("Restart"), N_("Shut down") };
static const char *ACTION_ASK[N_ACTIONS] = {
    NULL, NULL, NULL, N_("Log out now? Unsaved work in open programs is lost."), N_("Restart the computer now?"),
    N_("Shut the computer down now?"),
};

/* can this machine sleep that way? logind's CanSuspend / CanHibernate ("yes", or "challenge":
 * it will ask for a password). Hibernate needs swap and resume set up: without them it says "no"
 * and the entry isn't shown, so nobody clicks into nothing. No logind: no. */
static int logind_can(const char *method)
{
    DBusError e;
    dbus_error_init(&e);
    DBusConnection *sys = dbus_bus_get(DBUS_BUS_SYSTEM, &e);
    if (!sys) {
        dbus_error_free(&e);
        return 0;
    }
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.login1", "/org/freedesktop/login1",
                                                  "org.freedesktop.login1.Manager", method);
    DBusMessage *r = m ? dbus_connection_send_with_reply_and_block(sys, m, 1000, &e) : NULL;
    if (m)
        dbus_message_unref(m);
    const char *v = NULL;
    int yes = r && dbus_message_get_args(r, &e, DBUS_TYPE_STRING, &v, DBUS_TYPE_INVALID) && v &&
              (!strcmp(v, "yes") || !strcmp(v, "challenge"));
    if (r)
        dbus_message_unref(r);
    dbus_error_free(&e);
    dbus_connection_unref(sys);
    return yes;
}

/* the command for an action: your own, or what this system has; NULL if nothing fits */
static char *session_command(int act)
{
    if (strcmp(CONF.cmd[act], "auto"))
        return strdup(CONF.cmd[act]);
    char buf[256];
    switch (act) {
    case ACT_LOCK: {
        static const char *LOCKERS[] = { "slynxlock", "slock", "xsecurelock", "i3lock -c 000000", "xlock" };
        for (size_t i = 0; i < sizeof LOCKERS / sizeof LOCKERS[0]; i++) {
            char prog[64];
            snprintf(prog, sizeof prog, "%s", LOCKERS[i]);
            prog[strcspn(prog, " ")] = 0;
            if (sx_in_path(prog))
                return strdup(LOCKERS[i]);
        }
        if (sx_proc_running("xscreensaver"))
            return strdup("xscreensaver-command -lock");
        if (sx_proc_running("xfce4-session") && sx_in_path("xflock4"))
            return strdup("xflock4");
        return NULL;
    }
    case ACT_LOGOUT:
        if (sx_proc_running("slynx-wm"))
            return strdup("pkill -x slynx-wm");      /* the slynx session ends with its WM */
        if (sx_proc_running("xfce4-session"))
            return strdup("xfce4-session-logout --logout");
        if (getenv("XDG_SESSION_ID") && sx_in_path("loginctl")) {
            snprintf(buf, sizeof buf, "loginctl terminate-session %s", getenv("XDG_SESSION_ID"));
            return strdup(buf);
        }
        return NULL;
    case ACT_SUSPEND:       /* slynx-power locks the screen first (PrepareForSleep) */
        return sx_in_path("loginctl") && logind_can("CanSuspend") ? strdup("loginctl suspend") : NULL;
    case ACT_HIBERNATE:
        return sx_in_path("loginctl") && logind_can("CanHibernate") ? strdup("loginctl hibernate") : NULL;
    case ACT_REBOOT:
        return sx_in_path("loginctl") ? strdup("loginctl reboot") : NULL;
    case ACT_POWEROFF:
        return sx_in_path("loginctl") ? strdup("loginctl poweroff") : NULL;
    }
    return NULL;
}

/* "Log out now?" with Cancel and the action (sx_ask_full): Enter is the action ("enter needs
 * to be log out"), Escape and × Cancel */
static void ask_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    char *cmd = data;
    if (button == 1) {
        fprintf(stderr, "slynx-nav: confirmed, running: %s\n", cmd);
        sx_spawn_sh(cmd, getenv("HOME"));
    } else {
        fprintf(stderr, "slynx-nav: cancelled\n");
    }
    free(cmd);
}

static void on_action(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int act = (int) (long) data;
    char *cmd = session_command(act);
    /* each step in the session log: a log-out that needs a second try shows where the first went */
    fprintf(stderr, "slynx-nav: %s chosen: %s\n", ACTION_LABEL[act], cmd ? cmd : "no command found, nothing done");
    if (!cmd)
        return;
    if (!ACTION_ASK[act]) {
        sx_spawn_sh(cmd, getenv("HOME"));
        free(cmd);
        return;
    }
    const char *B[] = { _("Cancel"), _(ACTION_LABEL[act]) };
    SxAskOpts o = { .red = act != ACT_LOGOUT };
    sx_ask_full(A, NULL, _(ACTION_LABEL[act]), _(ACTION_ASK[act]), B, 2, &o, ask_answer, cmd);
}

/* ---- the desktop's items ---- */
static void on_terminal(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    char dir[1024];
    desktop_dir(dir, sizeof dir);
    sx_spawn_terminal(NULL, dir);
}

enum { MAKE_FOLDER, MAKE_FILE };
typedef struct {
    int kind;
    SxWindow *win;
    SxWidget *where, *l_name, *name, *status, *cancel, *create;
} Make;

static void make_layout(SxWindow *w, void *data)
{
    Make *k = data;
    int pad = sx_px(A, 16), ch = sx_control_height(A), gap = sx_px(A, 8), lw = sx_px(A, 90), bw, bh;
    int y = pad;
    sx_widget_place(k->where, pad, y, w->w - 2 * pad, ch);
    y += ch + gap;
    sx_widget_place(k->l_name, pad, y, lw, ch);
    sx_widget_place(k->name, pad + lw, y, w->w - 2 * pad - lw, ch);
    sx_widget_size(k->create, &bw, &bh);
    sx_widget_place(k->create, w->w - pad - bw, w->h - pad - ch, bw, ch);
    int cx = w->w - pad - bw - gap;
    sx_widget_size(k->cancel, &bw, &bh);
    sx_widget_place(k->cancel, cx - bw, w->h - pad - ch, bw, ch);
    sx_widget_place(k->status, pad, w->h - pad - ch, cx - bw - 2 * pad, ch);
}

static void make_it(SxWidget *w, void *data)
{
    (void) w;
    Make *k = data;
    const char *name = sx_entry_get(k->name);
    if (!*name || strchr(name, '/') || !strcmp(name, ".") || !strcmp(name, "..")) {
        sx_label_set(k->status, _("Please give it a name (without \"/\")."));
        return;
    }
    char dir[1024], path[2048];
    desktop_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    struct stat st;
    if (!lstat(path, &st)) {                    /* never overwrite anything */
        sx_label_set(k->status, _("Something with that name is already there."));
        return;
    }
    int ok = 0;
    if (k->kind == MAKE_FOLDER) {
        ok = mkdir(path, 0755) == 0;
    } else {
        FILE *f = fopen(path, "wx");            /* x: fails if it appeared meanwhile */
        if (f)
            ok = fclose(f) == 0;
    }
    if (ok)
        sx_window_close(k->win);
    else
        sx_label_set(k->status, _("Couldn't create it there."));
}

static void make_cancel(SxWidget *w, void *data)
{
    (void) data;
    sx_window_close(w->win);
}

static void make_gone(SxWindow *w, void *data)
{
    (void) w;
    free(data);
}

static void on_make(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    static const char *TITLES[] = { N_("Create folder"), N_("Create file") };
    Make *k = calloc(1, sizeof *k);
    k->kind = (int) (long) data;
    k->win = sx_window_new(A, _(TITLES[k->kind]), 480, 160, 400, 150, NULL, NULL, k);
    char dir[1024], where[1100];
    desktop_dir(dir, sizeof dir);
    snprintf(where, sizeof where, _("On the desktop (%s):"), dir);
    k->where = sx_label_new(k->win, where, SX_LABEL_DIM);
    k->l_name = sx_label_new(k->win, _("Name"), SX_LABEL_NORMAL);
    k->name = sx_entry_new(k->win, "", NULL);
    k->status = sx_label_new(k->win, "", SX_LABEL_DIM);
    k->cancel = sx_button_new(k->win, _("Cancel"), SX_BUTTON_NORMAL);
    k->create = sx_button_new(k->win, _("Create"), SX_BUTTON_ACCENT);
    sx_widget_on_change(k->name, make_it, k);           /* Enter in the field */
    sx_widget_on_change(k->create, make_it, k);
    sx_widget_on_change(k->cancel, make_cancel, k);
    k->win->on_destroy = make_gone;
    k->win->layout = make_layout;
    sx_window_relayout(k->win);
    sx_window_focus(k->win, k->name);
    k->win->keyboard = 1;               /* the cursor shows at once: you're about to type */
}

/* ---- the menu ---- */
static void on_app(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    launch(data);
}

/* a program in a menu; with its icon when slynxsys → slynxnav says so (off unless switched on) */
/* a category in a menu; with its icon when the icons are on: the one you chose for it, else slynx's
 * own (a category of your own named as one of the usual ones gets that one's) */
static void add_cat(SxMenu *m, const char *name, SxMenu *sub)
{
    static const char *const ICON[] = { "slynx", "applications-ai", "applications-accessories", "applications-development",
                                        "applications-education", "applications-games", "applications-graphics",
                                        "applications-internet", "applications-multimedia", "applications-office",
                                        "applications-science", "preferences-system", "applications-system",
                                        "applications-other" };
    sx_menu_add_sub(m, name, sub);
    if (!sx_setting_bool("nav", "icons", 0))
        return;
    const char *own = conf_cat_icon(&CONF, name);  /* chosen in slynxsys (Your menu → Icon…) */
    if (own) {
        sx_menu_icon(m, own);
        return;
    }
    for (int c = 0; c < SX_N_CATEGORIES && c < (int) (sizeof ICON / sizeof ICON[0]); c++)
        if (!strcasecmp(name, SX_CATEGORIES[c]) || !strcasecmp(name, _(SX_CATEGORIES[c]))) {
            sx_menu_icon(m, ICON[c]);
            return;
        }
}

static void add_app(SxMenu *m, SxProgram *a)
{
    sx_menu_add(m, a->name, on_app, a);
    const char *icon = sx_program_icon(a);
    if (icon && sx_setting_bool("nav", "icons", 0))   /* read anew when the file changed: a switch counts at once */
        sx_menu_icon(m, icon);
}

/* a slynx program from the same folder as this one (the build folder while developing),
 * else from PATH */
static void spawn_slynx(const char *prog, const char *args)
{
    char self[3900], cmd[4096];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n > 0) {
        self[n] = 0;
        char *slash = strrchr(self, '/');
        if (slash) {
            *slash = 0;
            char full[4000], q[4100];
            snprintf(full, sizeof full, "%s/%s", self, prog);
            snprintf(cmd, sizeof cmd, "%s %s", sx_sh_quote(full, q, sizeof q), args);
            sx_spawn_sh(cmd, getenv("HOME"));
            return;
        }
    }
    snprintf(cmd, sizeof cmd, "%s %s", prog, args);
    sx_spawn_sh(cmd, getenv("HOME"));
}

/* Run…: the same box as Alt+F2, its own slynxnav (this one ends with the menu) */
static void on_run(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    spawn_slynx("slynxnav", "--run");
}

static void on_settings(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    spawn_slynx("slynxsys", "--page desktop/programs/slynxnav");
}

/* slynxsys: the one place for the whole machine, at the top of the menu */
static void on_slynxsys(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    spawn_slynx("slynxsys", "");
}

static SxMenu *build(void);

/* one of the menu's bottom rows (nav.h: Tools, then Session); a session action this machine can't
 * do, or switched off in nav.conf, isn't added */
static void add_bottom(SxMenu *m, int b)
{
    switch (b) {
    case BOTTOM_RUN: sx_menu_add(m, _("Run…"), on_run, NULL); return;
    case BOTTOM_TERMINAL: sx_menu_add(m, _("Open terminal here"), on_terminal, NULL); return;
    case BOTTOM_FOLDER: sx_menu_add(m, _("Create folder…"), on_make, (void *) MAKE_FOLDER); return;
    case BOTTOM_FILE: sx_menu_add(m, _("Create file…"), on_make, (void *) MAKE_FILE); return;
    }
    int act = b - BOTTOM_SESSION;
    char *cmd = act >= 0 && act < N_ACTIONS && CONF.show[act] ? session_command(act) : NULL;
    if (cmd)
        sx_menu_add(m, _(ACTION_LABEL[act]), on_action, (void *) (long) act);
    free(cmd);
}

/* the bottom's rows at this depth from *at on, into m: a category is a flyout with its own */
static void bottom_rows(SxMenu *m, int *at, int depth)
{
    while (*at < CONF.n_bottom && CONF.bottom[*at].depth == depth) {
        const NavRow *r = &CONF.bottom[(*at)++];
        if (r->key >= 0) {
            add_bottom(m, r->key);
            continue;
        }
        SxMenu *sub = sx_menu_new(A);
        bottom_rows(sub, at, depth + 1);
        if (sx_menu_count(sub))
            add_cat(m, r->name, sub);
        else
            sx_menu_free(sub);
    }
}

static void on_show_all(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    SHOW_ALL = !SHOW_ALL;
    sx_menu_popup(build(), MENU_X, MENU_Y, 0);      /* again, the same place */
}

static SxProgram *app_by_id(const char *id)
{
    for (int i = 0; i < N_APPS; i++)
        if (!strcmp(APPS[i]->id, id))
            return APPS[i];
    return NULL;
}

static int in_layout(const char *id)
{
    for (int i = 0; i < CONF.n_top; i++)
        if (!strcmp(CONF.top[i], id))
            return 1;
    for (int k = 0; k < CONF.n_cats; k++)
        for (int i = 0; i < CONF.cats[k].n; i++)
            if (!strcmp(CONF.cats[k].ids[i], id))
                return 1;
    return 0;
}

/* a category inside another: written there as [its name] ('[' can't be in a name), with a line of its own */
static const char *sub_name(const char *id, char *out, size_t n)
{
    size_t l = strlen(id);
    if (l < 3 || id[0] != '[' || id[l - 1] != ']' || l - 2 >= n)
        return NULL;
    memcpy(out, id + 1, l - 2);
    out[l - 2] = 0;
    return out;
}

static int cat_index(const char *name)
{
    for (int k = 0; k < CONF.n_cats; k++)
        if (!strcmp(CONF.cats[k].name, name))
            return k;
    return -1;
}

static int is_inside(int k)                     /* listed in another category: a flyout in its flyout */
{
    char nm[256];
    for (int j = 0; j < CONF.n_cats; j++)
        for (int i = 0; j != k && i < CONF.cats[j].n; i++)
            if (sub_name(CONF.cats[j].ids[i], nm, sizeof nm) && !strcmp(nm, CONF.cats[k].name))
                return 1;
    return 0;
}

/* a subcategory's own categories, however deep: none is shown, their programs go into it (into) */
static void flatten(int j, int into, int *home)
{
    char nm[256];
    for (int i = 0; i < CONF.cats[j].n; i++)
        if (sub_name(CONF.cats[j].ids[i], nm, sizeof nm)) {
            int m = cat_index(nm);
            if (m >= 0 && home[m] == -2) {
                home[m] = into;
                flatten(m, into, home);
            }
        }
}

/* where each category goes: -1 the top level, else the one it's in. Two levels, never more: a
 * category at the top, a subcategory in it; one deeper (written by hand) isn't shown, its programs
 * go into the subcategory above. One in a circle comes to the top, nothing is lost */
static void cat_homes(int *home)
{
    char nm[256];
    for (int k = 0; k < CONF.n_cats; k++)
        home[k] = is_inside(k) ? -2 : -1;
    for (int k = 0; k < CONF.n_cats; k++)
        for (int i = 0; home[k] == -1 && !is_inside(k) && i < CONF.cats[k].n; i++)
            if (sub_name(CONF.cats[k].ids[i], nm, sizeof nm)) {
                int j = cat_index(nm);
                if (j >= 0 && home[j] == -2) {
                    home[j] = k;
                    flatten(j, j, home);
                }
            }
    for (int k = 0; k < CONF.n_cats; k++)
        if (home[k] == -2)
            home[k] = -1;
}

/* a category's programs, in your order (Show all: the rest of its name too) */
static void cat_programs(SxMenu *sub, int k)
{
    for (int i = 0; i < CONF.cats[k].n; i++) {
        SxProgram *a = app_by_id(CONF.cats[k].ids[i]);
        if (a)
            add_app(sub, a);
    }
    if (SHOW_ALL)
        for (int i = 0; i < N_APPS; i++)
            if (!in_layout(APPS[i]->id) && !strcmp(SX_CATEGORIES[APPS[i]->cat], CONF.cats[k].name))
                add_app(sub, APPS[i]);
}

/* a category's flyout: at the top level its programs and subcategories in your order; a subcategory's
 * its programs, then those of the ones deeper than it */
static SxMenu *cat_menu(int k, const int *home, int top)
{
    SxMenu *sub = sx_menu_new(A);
    char nm[256];
    if (!top) {
        cat_programs(sub, k);
        for (int m = 0; m < CONF.n_cats; m++)
            if (home[m] == k)
                cat_programs(sub, m);
        return sub;
    }
    for (int i = 0; i < CONF.cats[k].n; i++) {
        if (sub_name(CONF.cats[k].ids[i], nm, sizeof nm)) {
            int j = cat_index(nm);
            if (j < 0 || home[j] != k)
                continue;
            SxMenu *inner = cat_menu(j, home, 0);
            if (sx_menu_count(inner))
                add_cat(sub, nm, inner);
            else
                sx_menu_free(inner);
            continue;
        }
        SxProgram *a = app_by_id(CONF.cats[k].ids[i]);
        if (a)
            add_app(sub, a);
    }
    if (SHOW_ALL)
        for (int i = 0; i < N_APPS; i++)
            if (!in_layout(APPS[i]->id) && !strcmp(SX_CATEGORIES[APPS[i]->cat], CONF.cats[k].name))
                add_app(sub, APPS[i]);
    return sub;
}

/* the menu as you sorted it in slynxsys ([layout]): your programs on top, then your categories in
 * your order, each with its programs (and its own categories, one level) in your order. Show all
 * adds the rest, each in the category its .desktop file names (one of yours with that name, else a
 * new one at the end). */
static void build_layout(SxMenu *root)
{
    for (int i = 0; i < CONF.n_top; i++) {
        SxProgram *a = app_by_id(CONF.top[i]);
        if (a)
            add_app(root, a);
    }
    sx_menu_add_separator(root);
    int any = 0, *home = calloc((size_t) CONF.n_cats + 1, sizeof *home);
    if (home)
        cat_homes(home);
    for (int k = 0; home && k < CONF.n_cats; k++) {
        if (home[k] >= 0)
            continue;
        SxMenu *sub = cat_menu(k, home, 1);
        if (sx_menu_count(sub)) {
            add_cat(root, CONF.cats[k].name, sub);
            any = 1;
        } else {
            sx_menu_free(sub);
        }
    }
    free(home);
    if (SHOW_ALL)                       /* the rest whose category isn't one of yours */
        for (int c = 0; c < SX_N_CATEGORIES; c++) {
            int yours = 0;
            for (int k = 0; k < CONF.n_cats; k++)
                yours |= !strcmp(CONF.cats[k].name, SX_CATEGORIES[c]);
            if (yours)
                continue;
            SxMenu *sub = sx_menu_new(A);
            for (int i = 0; i < N_APPS; i++)
                if (APPS[i]->cat == c && !in_layout(APPS[i]->id))
                    add_app(sub, APPS[i]);
            if (sx_menu_count(sub)) {
                add_cat(root, SX_CATEGORIES[c], sub);
                any = 1;
            } else {
                sx_menu_free(sub);
            }
        }
    if (!any && !CONF.n_top)
        sx_menu_add(root, _("Empty: Nav settings…"), on_settings, NULL);
}

static SxMenu *build(void)
{
    SxMenu *root = sx_menu_new(A);
    sx_menu_add(root, _("slynxsys"), on_slynxsys, NULL);
    sx_menu_add_separator(root);
    if (CONF.has_layout) {
        build_layout(root);
        goto rest;
    }
    /* pinned, in your order */
    for (int p = 0; p < CONF.n_pinned; p++)
        for (int i = 0; i < N_APPS; i++)
            if (!strcmp(APPS[i]->id, CONF.pinned[p]) && conf_is_shown(&CONF, APPS[i]->id))
                add_app(root, APPS[i]);
    sx_menu_add_separator(root);
    /* the categories that have something in them: the usual ones, then yours, Other last */
    const char *names[256];
    int n_names = 0;
    for (int c = 0; c < SX_N_CATEGORIES - 1; c++)
        names[n_names++] = SX_CATEGORIES[c];
    for (int i = 0; i < CONF.n_cat && n_names < 255; i++) {
        int known = 0;
        for (int k = 0; k < n_names; k++)
            known |= !strcmp(names[k], CONF.cat_name[i]);
        if (!known && strcmp(CONF.cat_name[i], SX_CATEGORIES[SX_N_CATEGORIES - 1]))
            names[n_names++] = CONF.cat_name[i];
    }
    names[n_names++] = SX_CATEGORIES[SX_N_CATEGORIES - 1];
    int any = 0;
    for (int c = 0; c < n_names; c++) {
        SxMenu *sub = sx_menu_new(A);
        for (int i = 0; i < N_APPS; i++)
            if (!strcmp(conf_category(&CONF, APPS[i]), names[c]) &&
                (SHOW_ALL || conf_is_shown(&CONF, APPS[i]->id)))
                add_app(sub, APPS[i]);
        if (sx_menu_count(sub)) {
            add_cat(root, names[c], sub);
            any = 1;
        } else {
            sx_menu_free(sub);
        }
    }
    if (!any)
        sx_menu_add(root, _("Empty: Nav settings…"), on_settings, NULL);
rest:
    /* the bottom, as sorted in slynxsys → slynxnav: rows and categories (a category whose rows are
     * all out, or can't be done here, isn't shown) */
    sx_menu_add_separator(root);
    int at = 0;
    bottom_rows(root, &at, 0);
    sx_menu_add_separator(root);
    sx_menu_add_check(root, _("Show all"), SHOW_ALL, on_show_all, NULL);
    sx_menu_add(root, _("Nav settings…"), on_settings, NULL);
    return root;
}


/* ---- Alt+F2: a command, run as from a terminal (through sh); what you ran last is offered
 * first, then the programs in $PATH. Tick "In a terminal" for one that needs it (top, mc). ---- */
#define RUN_HISTORY 20
static char HIST[RUN_HISTORY][512];
static int N_HIST;

static void history_path(char *out, size_t n)
{
    const char *st = getenv("XDG_STATE_HOME");
    if (st && *st == '/')
        snprintf(out, n, "%s/slynx/run-history", st);
    else
        snprintf(out, n, "%s/.local/state/slynx/run-history", getenv("HOME") ? getenv("HOME") : "");
}

static void history_load(void)
{
    char path[1024], line[512];
    history_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (N_HIST < RUN_HISTORY && fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        if (*line)
            snprintf(HIST[N_HIST++], sizeof HIST[0], "%s", line);
    }
    fclose(f);
}

/* the newest first, each once */
static void history_add(const char *cmd)
{
    char path[1024];
    history_path(path, sizeof path);
    if (sx_mkdirs_for(path, 0700))
        return;
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "%s\n", cmd);
    for (int i = 0, n = 1; i < N_HIST && n < RUN_HISTORY; i++)
        if (strcmp(HIST[i], cmd))
            fprintf(f, "%s\n", HIST[i]), n++;
    fclose(f);
}

static int cmp_str(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

/* every program in $PATH, sorted, each name once */
static char **path_programs(int *n)
{
    int cap = 1024, k = 0;
    char **v = malloc(sizeof *v * (size_t) cap);
    char path[4096];
    snprintf(path, sizeof path, "%s", getenv("PATH") ? getenv("PATH") : "/usr/bin:/bin");
    for (char *dir = strtok(path, ":"); dir && v; dir = strtok(NULL, ":")) {
        DIR *d = opendir(dir);
        if (!d)
            continue;
        struct dirent *e;
        while ((e = readdir(d))) {
            if (e->d_name[0] == '.')
                continue;
            char full[4400];
            snprintf(full, sizeof full, "%s/%s", dir, e->d_name);
            struct stat st;
            if (stat(full, &st) || !S_ISREG(st.st_mode) || access(full, X_OK))
                continue;
            if (k == cap) {
                char **nv = realloc(v, sizeof *v * (size_t) (cap *= 2));
                if (!nv)
                    break;
                v = nv;
            }
            v[k++] = strdup(e->d_name);
        }
        closedir(d);
    }
    if (!v) {
        *n = 0;
        return NULL;
    }
    qsort(v, (size_t) k, sizeof *v, cmp_str);
    int u = 0;
    for (int i = 0; i < k; i++) {
        if (u && !strcmp(v[u - 1], v[i]))
            free(v[i]);
        else
            v[u++] = v[i];
    }
    *n = u;
    return v;
}

static void run_answer(int button, const char *text, int ticked, void *data)
{
    (void) data;
    while (text && *text == ' ')
        text++;
    if (button != 1 || !text || !*text)
        return;
    fprintf(stderr, "slynxnav: run%s: %s\n", ticked ? " (in a terminal)" : "", text);
    if (ticked)
        sx_spawn_terminal((char *const[]) { "sh", "-c", (char *) text, NULL }, getenv("HOME"));
    else
        sx_spawn_sh(text, getenv("HOME"));
    history_add(text);
}

static void run_box(void)
{
    history_load();
    int np = 0;
    char **progs = path_programs(&np);
    const char **words = malloc(sizeof *words * (size_t) (N_HIST + np + 1));
    int nw = 0;
    for (int i = 0; words && i < N_HIST; i++)
        words[nw++] = HIST[i];
    for (int i = 0; words && i < np; i++) {
        int in_hist = 0;                /* run once already: it's there from the history, not twice */
        for (int h = 0; h < N_HIST && !in_hist; h++)
            in_hist = !strcmp(HIST[h], progs[i]);
        if (!in_hist)
            words[nw++] = progs[i];
    }
    const char *B[] = { _("Cancel"), _("Run") };
    SxAskOpts o = { .value = "", .select_to = -1, .tick = _("In a terminal"), .suggest = words, .n_suggest = nw };
    sx_ask_full(A, NULL, _("Run a command"), _("A program or a command, as you'd type it in a terminal."), B, 2, &o,
                run_answer, NULL);
    sx_main(A);
    free(words);
    for (int i = 0; i < np; i++)
        free(progs[i]);
    free(progs);
}

/* ---- Super+E: your file manager (the default for folders), in your home ---- */
static void open_files(void)
{
    char id[256] = "";
    sx_default_program("inode/directory", id, sizeof id);
    const char *home = getenv("HOME") ? getenv("HOME") : "/";
    if (*id) {
        int n = 0;
        SxProgram **all = sx_programs_load(&n);
        for (int i = 0; i < n; i++)
            if (!strcmp(all[i]->id, id)) {
                sx_program_run(all[i], home);
                sx_programs_free(all, n);
                return;
            }
        sx_programs_free(all, n);
    }
    char q[2048];
    spawn_slynx("millersx", sx_sh_quote(home, q, sizeof q));
}

/* ---- Ctrl+Alt+Delete: what now? The keyboard starts on Cancel ---- */
static int SESSION_ACT[N_ACTIONS];

static void session_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    if (button < 1 || button > N_ACTIONS)
        return;
    int act = SESSION_ACT[button - 1];
    char *cmd = session_command(act);
    fprintf(stderr, "slynxnav: %s chosen (Ctrl+Alt+Delete): %s\n", ACTION_LABEL[act], cmd ? cmd : "no command");
    if (cmd)
        sx_spawn_sh(cmd, getenv("HOME"));
    free(cmd);
}

static void session_box(void)
{
    const char *B[N_ACTIONS + 1] = { _("Cancel") };
    int n = 1;
    for (int act = 0; act < N_ACTIONS; act++) {
        char *cmd = session_command(act);
        if (cmd) {
            SESSION_ACT[n - 1] = act;
            B[n++] = _(ACTION_LABEL[act]);
        }
        free(cmd);
    }
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(A, NULL, _("Session"), _("Lock the screen, suspend, log out, restart or shut down?"), B, n, &o,
                session_answer, NULL);
    sx_main(A);
}

/* ---- Alt+Space: a window's menu; each item is a request to slynx-wm (EWMH), as a pager's ---- */
static Window WIN;

static void to_wm(const char *type, long a, long b, long c, long d)
{
    XEvent ev = { 0 };
    ev.xclient.type = ClientMessage;
    ev.xclient.window = WIN;
    ev.xclient.message_type = XInternAtom(A->dpy, type, False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = a, ev.xclient.data.l[1] = b, ev.xclient.data.l[2] = c, ev.xclient.data.l[3] = d;
    XSendEvent(A->dpy, A->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(A->dpy);
}

static Atom at(const char *n)
{
    return XInternAtom(A->dpy, n, False);
}

static long root_card(const char *name, long dflt);
static long win_desk(void);
static void add_to_bar(void);
static void change_icon(void);

static void win_item(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    long what = (long) data;
    switch (what) {
    case 0: to_wm("WM_CHANGE_STATE", IconicState, 0, 0, 0); break;
    case 1: to_wm("_NET_WM_STATE", 2, (long) at("_NET_WM_STATE_MAXIMIZED_VERT"), (long) at("_NET_WM_STATE_MAXIMIZED_HORZ"), 1); break;
    case 2: to_wm("_NET_WM_STATE", 2, (long) at("_NET_WM_STATE_FULLSCREEN"), 0, 1); break;
    case 3: to_wm("_NET_WM_MOVERESIZE", 0, 0, 10, 0); break;      /* 10: move, from the keyboard */
    case 4: to_wm("_NET_WM_MOVERESIZE", 0, 0, 9, 0); break;       /* 9: size, from the keyboard */
    case 5: to_wm("_NET_CLOSE_WINDOW", 0, 2, 0, 0); break;
    case 6: to_wm("_NET_WM_STATE", 2, (long) at("_NET_WM_STATE_ABOVE"), 0, 1); break;     /* the pin */
    case 7:                             /* on every workspace, or back to this one only */
        to_wm("_NET_WM_DESKTOP", win_desk() == -1 ? root_card("_NET_CURRENT_DESKTOP", 0) : 0xFFFFFFFFL, 2, 0, 0);
        break;
    case 8: add_to_bar(); break;
    case 9: change_icon(); break;
    default:
        if (what >= 200)                /* 200 + 8 n + z: into zone z of workspace n (slynx-wm) */
            to_wm("_SLYNX_ZONE", (what - 200) / 8, (what - 200) % 8, 0, 0);
        else                            /* 100 + n: to workspace n */
            to_wm("_NET_WM_DESKTOP", what - 100, 2, 0, 0);
        break;
    }
}

/* does the window say it is in that state? */
static int has_state(const char *name)
{
    Atom type;
    int format, yes = 0;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(A->dpy, WIN, at("_NET_WM_STATE"), 0, 32, False, XA_ATOM, &type, &format, &n, &after,
                           &data) == Success && data) {
        for (unsigned long i = 0; i < n; i++)
            if (((Atom *) data)[i] == at(name))
                yes = 1;
    }
    if (data)
        XFree(data);
    return yes;
}

static long root_card(const char *name, long dflt)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long v = dflt;
    if (XGetWindowProperty(A->dpy, A->root, at(name), 0, 1, False, XA_CARDINAL, &type, &format, &n, &after,
                           &data) == Success && data && n == 1)
        v = ((long *) data)[0];
    if (data)
        XFree(data);
    return v;
}

/* the window's workspace (_NET_WM_DESKTOP), -1: on every one */
static long win_desk(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long v = 0;
    if (XGetWindowProperty(A->dpy, WIN, at("_NET_WM_DESKTOP"), 0, 1, False, XA_CARDINAL, &type, &format, &n, &after,
                           &data) == Success && data && n == 1)
        v = ((long *) data)[0];
    if (data)
        XFree(data);
    return (unsigned long) v == 0xFFFFFFFFUL || v == -1 ? -1 : v;
}

/* the window's program, from its class (as the bar finds it); NULL: none known */
static int BAR = 1;                     /* "Add to a bar…": which bar (the one it was opened from) */
static SxProgram *win_program(void)
{
    XClassHint ch = { 0 };
    if (!XGetClassHint(A->dpy, WIN, &ch))
        return NULL;
    if (!APPS)
        APPS = sx_programs_load(&N_APPS);
    SxProgram *found = NULL;
    for (int i = 0; i < N_APPS && !found; i++)
        if (sx_program_is_class(APPS[i], ch.res_class, ch.res_name))
            found = APPS[i];
    if (ch.res_name)
        XFree(ch.res_name);
    if (ch.res_class)
        XFree(ch.res_class);
    return found;
}

/* "Add to a bar…": a note for slynxsys, and its bar page (there you place it and Apply) */
static void add_to_bar(void)
{
    SxProgram *p = win_program();
    if (!p || !layout_add_note_put(BAR, p->id))
        return;
    char *argv[] = { "slynxsys", "--page", "desktop/programs/slynxbar", NULL };
    sx_spawn(argv, NULL);
}

/* the window's class, "" none: what an icon is chosen for */
static void win_class(char *out, size_t n)
{
    XClassHint ch = { 0 };
    *out = 0;
    if (!XGetClassHint(A->dpy, WIN, &ch))
        return;
    snprintf(out, n, "%s", ch.res_class && *ch.res_class ? ch.res_class : ch.res_name ? ch.res_name : "");
    if (ch.res_name)
        XFree(ch.res_name);
    if (ch.res_class)
        XFree(ch.res_class);
}

/* "Change icon…": slynxsys's icon window for this program; you choose there, it saves */
static void change_icon(void)
{
    char cls[256];
    win_class(cls, sizeof cls);
    SxProgram *p = win_program();
    if (!*cls)
        return;
    char *argv[] = { "slynxsys", "--icon", cls, p ? p->name : cls, p ? p->id : NULL, NULL };
    sx_spawn(argv, NULL);
}

/* A window's menu: Alt+Space (at its top left), a right click on its title bar (at the mouse) or on
 * its button on a bar (beside the bar: edge says which side the bar is on, x y is the bar's inner
 * edge by the button; bar is that bar's number) */
static void window_menu(Window w, int x, int y, int bar, const char *edge)
{
    WIN = w;
    BAR = bar >= 1 && bar <= 4 ? bar : 1;
    SxMenu *m = sx_menu_new(A);
    sx_menu_add(m, _("Minimise"), win_item, (void *) 0L);
    /* only tall or only wide (□ with the middle or right button): "Maximise" makes it both */
    int maxed = has_state("_NET_WM_STATE_MAXIMIZED_VERT") && has_state("_NET_WM_STATE_MAXIMIZED_HORZ");
    sx_menu_add(m, maxed ? _("Restore") : _("Maximise"), win_item, (void *) 1L);
    sx_menu_add_check(m, _("Fullscreen"), has_state("_NET_WM_STATE_FULLSCREEN"), win_item, (void *) 2L);
    sx_menu_add(m, _("Move"), win_item, (void *) 3L);
    sx_menu_add(m, _("Resize"), win_item, (void *) 4L);
    long desks = root_card("_NET_NUMBER_OF_DESKTOPS", 1), cur = root_card("_NET_CURRENT_DESKTOP", 0);
    tiling_load();                      /* a workspace with a template: its zones to pick */
    int any_tiles = 0;
    for (long d = 0; d < desks && d < TILE_MAX_DESKS; d++)
        any_tiles |= tiling_zones((int) d) > 0;
    if (desks > 1 || any_tiles) {
        SxMenu *sub = sx_menu_new(A);
        for (long d = 0; d < desks && d < 16; d++) {
            char label[32];
            snprintf(label, sizeof label, _("Workspace %ld"), d + 1);
            int nz = tiling_zones((int) d);
            if (nz) {                   /* Zone 1 (slynxterm) … */
                SxMenu *zs = sx_menu_new(A);
                for (int z = 0; z < nz; z++) {
                    char zl[160];
                    const SxProgram *p = TILES[d].prog[z];
                    if (p)
                        snprintf(zl, sizeof zl, _("Zone %d (%s)"), z + 1, p->name);
                    else
                        snprintf(zl, sizeof zl, _("Zone %d"), z + 1);
                    sx_menu_add(zs, zl, win_item, (void *) (200 + 8 * d + z));
                }
                sx_menu_add_sub(sub, label, zs);
            } else if (d != cur) {
                sx_menu_add(sub, label, win_item, (void *) (100 + d));
            }
        }
        sx_menu_add_sub(m, _("To workspace"), sub);
    }
    sx_menu_add_separator(m);
    sx_menu_add_check(m, _("Always on top"), has_state("_NET_WM_STATE_ABOVE"), win_item, (void *) 6L);
    if (desks > 1)
        sx_menu_add_check(m, _("On every workspace"), win_desk() == -1, win_item, (void *) 7L);
    int has_p = win_program() != NULL;
    sx_menu_add(m, has_p ? _("Add to a bar…") : _("Add to a bar… (no program found for it)"), win_item, (void *) 8L);
    if (!has_p)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    char cls[256];
    win_class(cls, sizeof cls);
    sx_menu_add(m, _("Change icon…"), win_item, (void *) 9L);
    if (!*cls)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Close"), win_item, (void *) 5L);
    if (edge) {                         /* beside the bar, not over it */
        int mw, mh;
        sx_menu_size(m, &mw, &mh);
        if (!strcmp(edge, "bottom"))
            y -= mh;
        else if (!strcmp(edge, "right"))
            x -= mw;
    }
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask;
    XQueryPointer(A->dpy, A->root, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    sx_menu_popup(m, x, y, mask & (Button1Mask | Button3Mask) ? 1 : 0);   /* a held click's release doesn't choose */
    sx_main(A);
}

int main(int argc, char **argv)
{
    /* --at X Y EDGE: the menu from a bar's S button, beside the bar (x y: the bar's inner edge by the
     * button; edge: which side the bar is on), not at the mouse over the bar */
    int at = argc == 5 && !strcmp(argv[1], "--at");
    if (argc > 1 && !at) {
        A = sx_open();
        signal(SIGCHLD, SIG_IGN);
        if (!A)
            return 1;
        conf_load(&CONF);
        if (!strcmp(argv[1], "--run"))
            run_box();
        else if (!strcmp(argv[1], "--files"))
            open_files();
        else if (!strcmp(argv[1], "--session"))
            session_box();
        else if (!strcmp(argv[1], "--lock")) {
            char *cmd = session_command(ACT_LOCK);
            if (cmd)
                sx_spawn_sh(cmd, getenv("HOME"));
            free(cmd);
        } else if (!strcmp(argv[1], "--window") && (argc == 5 || argc == 7))
            window_menu((Window) strtoul(argv[2], NULL, 0), atoi(argv[3]), atoi(argv[4]),
                        argc == 7 ? atoi(argv[5]) : 1, argc == 7 ? argv[6] : NULL);
        else
            printf("usage: slynxnav [--run | --session | --lock | --files | --window ID X Y [BAR EDGE] | --at X Y EDGE]\n"
                   "  without: the slynx menu at the mouse (slynx-wm: right-click on the desktop)\n");
        sx_close(A);
        return 0;
    }
    A = sx_open();                      /* first: it sets SIGCHLD back to normal */
    signal(SIGCHLD, SIG_IGN);           /* programs we start aren't ours to wait for */
    if (!A)
        return 1;
    conf_load(&CONF);
    APPS = sx_programs_load(&N_APPS);
    SxMenu *m = build();
    Window r, ch;
    int wx, wy;
    unsigned mask;
    XQueryPointer(A->dpy, A->root, &r, &ch, &MENU_X, &MENU_Y, &wx, &wy, &mask);
    if (at) {                           /* beside the bar, as the window menu (window_menu) */
        int mw, mh;
        sx_menu_size(m, &mw, &mh);
        MENU_X = atoi(argv[2]), MENU_Y = atoi(argv[3]);
        if (!strcmp(argv[4], "bottom"))
            MENU_Y -= mh;
        else if (!strcmp(argv[4], "right"))
            MENU_X -= mw;
    }
    /* opened by a right-click that may still be held: its release doesn't choose */
    sx_menu_popup(m, MENU_X, MENU_Y, mask & (Button1Mask | Button3Mask) ? 1 : 0);
    sx_main(A);                         /* until the menu and its windows are closed */
    sx_programs_free(APPS, N_APPS);
    sx_close(A);
    return 0;
}
