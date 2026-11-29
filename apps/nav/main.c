/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnav: the slynx menu. slynx-wm starts it on a right-click on the empty desktop; it opens at
 * the mouse and ends when the menu (and any window it opened) closes.
 *
 * In it: your pinned programs and own entries, then the categories with the programs you use
 * (all of them with "Show all"); sorted in slynxsys ([layout] in nav.conf), exactly in that order, the desktop's own items (a terminal here, create a folder, a file,
 * a launcher), lock / log out / restart / shut down (the last three ask first), and the settings. */
#include "slynx.h"
#include "nav.h"
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
static const char *ACTION_LABEL[N_ACTIONS] = { N_("Lock screen"), N_("Log out"), N_("Restart"), N_("Shut down") };
static const char *ACTION_ASK[N_ACTIONS] = {
    NULL, N_("Log out now? Unsaved work in open programs is lost."), N_("Restart the computer now?"),
    N_("Shut the computer down now?"),
};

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

enum { MAKE_FOLDER, MAKE_FILE, MAKE_LAUNCHER };
typedef struct {
    int kind;
    SxWindow *win;
    SxWidget *where, *l_name, *name, *l_cmd, *cmd, *term, *status, *cancel, *create;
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
    if (k->cmd) {
        y += ch + gap;
        sx_widget_place(k->l_cmd, pad, y, lw, ch);
        sx_widget_place(k->cmd, pad + lw, y, w->w - 2 * pad - lw, ch);
        y += ch + gap;
        sx_widget_size(k->term, &bw, &bh);
        sx_widget_place(k->term, pad + lw, y, bw, ch);
    }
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
    int launcher = k->kind == MAKE_LAUNCHER;
    size_t nl = strlen(name);
    snprintf(path, sizeof path, "%s/%s%s", dir, name,
             launcher && (nl < 8 || strcmp(name + nl - 8, ".desktop")) ? ".desktop" : "");
    struct stat st;
    if (!lstat(path, &st)) {                    /* never overwrite anything */
        sx_label_set(k->status, _("Something with that name is already there."));
        return;
    }
    int ok = 0;
    if (k->kind == MAKE_FOLDER) {
        ok = mkdir(path, 0755) == 0;
    } else {
        const char *cmd = launcher ? sx_entry_get(k->cmd) : "";
        if (launcher && !*cmd) {
            sx_label_set(k->status, _("A launcher needs a command."));
            return;
        }
        FILE *f = fopen(path, "wx");            /* x: fails if it appeared meanwhile */
        if (f) {
            if (launcher)
                fprintf(f, "[Desktop Entry]\nType=Application\nName=%s\nExec=%s\nTerminal=%s\n", name, cmd,
                        sx_check_get(k->term) ? "true" : "false");
            ok = fclose(f) == 0;
            if (ok && launcher)
                chmod(path, 0755);              /* file managers only start launchers that may run */
        }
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
    static const char *TITLES[] = { N_("Create folder"), N_("Create file"), N_("Create launcher") };
    Make *k = calloc(1, sizeof *k);
    k->kind = (int) (long) data;
    int launcher = k->kind == MAKE_LAUNCHER;
    k->win = sx_window_new(A, _(TITLES[k->kind]), 480, launcher ? 250 : 160, 400, launcher ? 230 : 150, NULL, NULL, k);
    char dir[1024], where[1100];
    desktop_dir(dir, sizeof dir);
    snprintf(where, sizeof where, _("On the desktop (%s):"), dir);
    k->where = sx_label_new(k->win, where, SX_LABEL_DIM);
    k->l_name = sx_label_new(k->win, _("Name"), SX_LABEL_NORMAL);
    k->name = sx_entry_new(k->win, "", NULL);
    if (launcher) {
        k->l_cmd = sx_label_new(k->win, _("Command"), SX_LABEL_NORMAL);
        k->cmd = sx_entry_new(k->win, "", _("e.g. firefox --private-window"));
        k->term = sx_check_new(k->win, _("Run in a terminal"), 0);
        sx_widget_on_change(k->cmd, make_it, k);
    }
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

static void on_custom(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    sx_spawn_sh(data, getenv("HOME"));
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

/* the menu as you sorted it in slynxsys ([layout]): your programs on top, then your categories in
 * your order, each with its programs in your order. Show all adds the rest, each in the category
 * its .desktop file names (one of yours with that name, else a new one at the end). */
static void build_layout(SxMenu *root)
{
    for (int i = 0; i < CONF.n_top; i++) {
        SxProgram *a = app_by_id(CONF.top[i]);
        if (a)
            sx_menu_add(root, a->name, on_app, a);
    }
    for (int i = 0; i < CONF.n_custom; i++)
        sx_menu_add(root, CONF.custom_name[i], on_custom, CONF.custom_cmd[i]);
    sx_menu_add_separator(root);
    int any = 0;
    for (int k = 0; k < CONF.n_cats; k++) {
        SxMenu *sub = sx_menu_new(A);
        for (int i = 0; i < CONF.cats[k].n; i++) {
            SxProgram *a = app_by_id(CONF.cats[k].ids[i]);
            if (a)
                sx_menu_add(sub, a->name, on_app, a);
        }
        if (SHOW_ALL)
            for (int i = 0; i < N_APPS; i++)
                if (!in_layout(APPS[i]->id) && !strcmp(SX_CATEGORIES[APPS[i]->cat], CONF.cats[k].name))
                    sx_menu_add(sub, APPS[i]->name, on_app, APPS[i]);
        if (sx_menu_count(sub)) {
            sx_menu_add_sub(root, CONF.cats[k].name, sub);
            any = 1;
        } else {
            sx_menu_free(sub);
        }
    }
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
                    sx_menu_add(sub, APPS[i]->name, on_app, APPS[i]);
            if (sx_menu_count(sub)) {
                sx_menu_add_sub(root, SX_CATEGORIES[c], sub);
                any = 1;
            } else {
                sx_menu_free(sub);
            }
        }
    if (!any && !CONF.n_top)
        sx_menu_add(root, _("Nothing picked yet: Menu settings…"), on_settings, NULL);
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
    /* pinned, in your order, then your own entries */
    for (int p = 0; p < CONF.n_pinned; p++)
        for (int i = 0; i < N_APPS; i++)
            if (!strcmp(APPS[i]->id, CONF.pinned[p]) && conf_is_shown(&CONF, APPS[i]->id))
                sx_menu_add(root, APPS[i]->name, on_app, APPS[i]);
    for (int i = 0; i < CONF.n_custom; i++)
        sx_menu_add(root, CONF.custom_name[i], on_custom, CONF.custom_cmd[i]);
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
                sx_menu_add(sub, APPS[i]->name, on_app, APPS[i]);
        if (sx_menu_count(sub)) {
            sx_menu_add_sub(root, names[c], sub);
            any = 1;
        } else {
            sx_menu_free(sub);
        }
    }
    if (!any)
        sx_menu_add(root, _("Nothing picked yet: Menu settings…"), on_settings, NULL);
rest:
    sx_menu_add_separator(root);
    sx_menu_add(root, _("Open terminal here"), on_terminal, NULL);
    sx_menu_add(root, _("Create folder…"), on_make, (void *) MAKE_FOLDER);
    sx_menu_add(root, _("Create file…"), on_make, (void *) MAKE_FILE);
    sx_menu_add(root, _("Create launcher…"), on_make, (void *) MAKE_LAUNCHER);
    sx_menu_add_separator(root);
    sx_menu_add_check(root, _("Show all"), SHOW_ALL, on_show_all, NULL);
    sx_menu_add_separator(root);
    for (int act = 0; act < N_ACTIONS; act++) {
        char *cmd = CONF.show[act] ? session_command(act) : NULL;
        if (cmd)
            sx_menu_add(root, _(ACTION_LABEL[act]), on_action, (void *) (long) act);
        free(cmd);
    }
    sx_menu_add_separator(root);
    sx_menu_add(root, _("Menu settings…"), on_settings, NULL);
    return root;
}

int main(int argc, char **argv)
{
    (void) argv;
    if (argc > 1) {
        printf("usage: slynxnav\n  opens the slynx menu at the mouse (slynx-wm: right-click on the desktop)\n");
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
    /* opened by a right-click that may still be held: its release doesn't choose */
    sx_menu_popup(m, MENU_X, MENU_Y, mask & (Button1Mask | Button3Mask) ? 1 : 0);
    sx_main(A);                         /* until the menu and its windows are closed */
    sx_programs_free(APPS, N_APPS);
    sx_close(A);
    return 0;
}
