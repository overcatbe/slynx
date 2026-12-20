/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: Open with. The kind of the file, the programs for it and your default, and starting
 * one: all libslynx's (lib/apps.c), the same the menu and slynxcontrol use. Here only the submenus:
 * Open with (your default first, then the others, then "Other program…"), and Set default (as
 * millerX: the program a double click uses for this kind of file from now on, written into
 * ~/.config/mimeapps.list, which Thunar, the file dialogs and the rest read too). On a folder Set default says what
 * opens folders. */
#define _GNU_SOURCE
#include "ops.h"
#include <X11/keysym.h>
#include <X11/Xutil.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

static SxProgram **ALL;                 /* kept while the menu may be open, read anew for the next */
static int NALL;
static char TARGET[PATH_MAX];

static void chosen(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    char **v;                           /* the marked ones, else the picked one (it's that one then) */
    int n = files_selected_paths(&v);
    if (n > 1)
        sx_program_run_many(d, v, n);
    else
        sx_program_run(d, TARGET);
    files_free_paths(v, n);
}

/* ---- Other application…: every installed program, a field to narrow them (millerX shows them
 * all too); nothing matches what you typed: Open runs it as a command (gimp, as before) ---- */
static struct {
    SxWindow *win;
    SxWidget *field, *list, *cancel, *open;
    SxProgram **all;
    int n_all;
    SxProgram *shown[512];
    const char *names[512];
    int n_shown;
    char target[PATH_MAX];
} OA;

static int by_name(const void *a, const void *b)
{
    return strcasecmp((*(SxProgram *const *) a)->name, (*(SxProgram *const *) b)->name);
}

static void oa_fill(void)
{
    const char *q = sx_entry_get(OA.field);
    OA.n_shown = 0;
    for (int i = 0; i < OA.n_all && OA.n_shown < 512; i++)
        if (!*q || strcasestr(OA.all[i]->name, q) || (OA.all[i]->exec && strcasestr(OA.all[i]->exec, q))) {
            OA.shown[OA.n_shown] = OA.all[i];
            OA.names[OA.n_shown++] = OA.all[i]->name;
        }
    sx_list_set_items(OA.list, OA.names, OA.n_shown, OA.n_shown ? 0 : -1);
    sx_button_set_text(OA.open, OA.n_shown || !*q ? _("Open") : _("Run as command"));
    sx_window_relayout(OA.win);
}

static void oa_go(void)
{
    const char *q = sx_entry_get(OA.field);
    int i = sx_list_get(OA.list);
    if (i >= 0 && i < OA.n_shown) {
        sx_program_run(OA.shown[i], OA.target);
    } else if (*q) {                    /* a command of your own: the file at its end */
        char exec[1100];
        snprintf(exec, sizeof exec, "%s %%f", q);
        SxProgram p = { .exec = exec, .name = (char *) q, .file = (char *) "" };
        sx_program_run(&p, OA.target);
    } else {
        return;
    }
    sx_window_close(OA.win);
}

static void oa_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!OA.open)
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 12), ch = sx_control_height(a), bw, bh;
    sx_widget_place(OA.field, pad, pad, w->w - 2 * pad, ch);
    int ly = pad + ch + pad / 2, lh = w->h - ly - 2 * pad - ch;
    sx_widget_place(OA.list, pad, ly, w->w - 2 * pad, lh);
    int x = w->w - pad;
    sx_widget_size(OA.open, &bw, &bh);
    x -= bw;
    sx_widget_place(OA.open, x, w->h - pad - ch, bw, ch);
    sx_widget_size(OA.cancel, &bw, &bh);
    x -= bw + sx_px(a, 8);
    sx_widget_place(OA.cancel, x, w->h - pad - ch, bw, ch);
}

static void oa_typed(SxWidget *w, void *d) { (void) w; (void) d; oa_fill(); }
static void oa_open(SxWidget *w, void *d) { (void) w; (void) d; oa_go(); }
static void oa_cancel(SxWidget *w, void *d) { (void) w; (void) d; sx_window_close(OA.win); }

static int oa_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w; (void) state; (void) d;
    if (ks == XK_Return || ks == XK_KP_Enter) {
        oa_go();
        return 1;
    }
    if (ks == XK_Escape) {
        sx_window_close(OA.win);
        return 1;
    }
    if ((ks == XK_Down || ks == XK_Up) && OA.n_shown) {     /* the field keeps the keyboard */
        int i = sx_list_get(OA.list) + (ks == XK_Down ? 1 : -1);
        sx_list_set(OA.list, i < 0 ? 0 : i >= OA.n_shown ? OA.n_shown - 1 : i);
        return 1;
    }
    return 0;
}

static void oa_gone(SxWindow *w, void *d)
{
    (void) w; (void) d;
    sx_programs_free(OA.all, OA.n_all);
    OA.all = NULL, OA.n_all = 0, OA.win = NULL, OA.open = NULL;
}

static void other(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    if (OA.win)
        return;
    snprintf(OA.target, sizeof OA.target, "%s", TARGET);
    OA.all = sx_programs_load(&OA.n_all);
    qsort(OA.all, (size_t) OA.n_all, sizeof *OA.all, by_name);
    const char *b = strrchr(TARGET, '/');
    char title[PATH_MAX + 32];
    snprintf(title, sizeof title, _("Open %s with"), b ? b + 1 : TARGET);
    OA.win = sx_window_new(files_window()->app, title, 440, 520, 320, 300, NULL, oa_layout, NULL);
    XSetTransientForHint(OA.win->app->dpy, OA.win->win, files_window()->win);
    OA.win->on_destroy = oa_gone;
    OA.win->on_key = oa_key;
    OA.field = sx_entry_new(OA.win, "", _("Type to narrow, or a command"));
    sx_entry_live(OA.field, 1);
    sx_widget_on_change(OA.field, oa_typed, NULL);
    OA.list = sx_list_new(OA.win, NULL, 0, -1);
    OA.cancel = sx_button_new(OA.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(OA.cancel, oa_cancel, NULL);
    OA.open = sx_button_new(OA.win, _("Open"), SX_BUTTON_ACCENT);
    sx_widget_on_change(OA.open, oa_open, NULL);
    oa_fill();
    sx_window_focus(OA.win, OA.field);
}

/* Check file type: what `file` says it really is, in your terminal (millerX 0.8.6) */
static void file_type(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", TARGET);
    char *sl = strrchr(dir, '/');
    const char *name = sl ? sl + 1 : TARGET;
    char base[PATH_MAX];
    snprintf(base, sizeof base, "%s", name);
    if (sl)
        *(sl == dir ? sl + 1 : sl) = 0;
    char *argv[] = { "/bin/sh", "-c", "file -- \"$0\"; echo; printf '[finished: press Enter]'; read x", base, NULL };
    sx_spawn_terminal(argv, dir);
}

SxMenu *openwith_menu(SxApp *app, const char *path)
{
    snprintf(TARGET, sizeof TARGET, "%s", path);
    sx_programs_free(ALL, NALL);
    ALL = sx_programs_load(&NALL);
    char mime[256], def[256];
    sx_mime_type(path, mime, sizeof mime);
    sx_default_program(mime, def, sizeof def);
    SxProgram **for_it;
    int n = sx_programs_for(ALL, NALL, mime, &for_it);
    SxMenu *sub = sx_menu_new(app);
    int any = 0;
    for (int i = 0; i < n; i++)
        if (!strcmp(for_it[i]->id, def)) {
            char l[300];
            /* TRANSLATORS: after a program's name in the Open with menu; keep the tab at the start */
            snprintf(l, sizeof l, "%s%s", for_it[i]->name, _("\tdefault"));
            sx_menu_add(sub, l, chosen, for_it[i]);
            any = 1;
        }
    if (any && n > 1)
        sx_menu_add_separator(sub);
    for (int i = 0; i < n; i++)
        if (strcmp(for_it[i]->id, def)) {
            sx_menu_add(sub, for_it[i]->name, chosen, for_it[i]);
            any = 1;
        }
    free(for_it);
    if (any)
        sx_menu_add_separator(sub);
    sx_menu_add(sub, _("Other application…"), other, NULL);
    sx_menu_add(sub, _("Check file type"), file_type, NULL);
    return sub;
}

/* ---- Set default ---- */
static SxProgram **DALL;
static int NDALL;
static char DMIME[256], DNAME[256];

static void set_default(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    SxProgram *p = d;
    char msg[600];
    int ok = sx_set_default_program(DMIME, p->id);
    if (ok && !strcmp(DMIME, "inode/directory"))        /* browsers' "Show in folder" goes with it (lib/apps.c) */
        /* TRANSLATORS: "Show in folder" is what browsers call it */
        snprintf(msg, sizeof msg, !strcmp(p->id, "millersx.desktop") || !strcmp(p->id, "millerx.desktop")
                 ? _("Folders open with %s now, and \"Show in folder\" too.") : _("Folders open with %s now."), p->name);
    else if (ok)
        snprintf(msg, sizeof msg, _("Files like %s open with %s now (a double click)."), DNAME, p->name);
    else
        snprintf(msg, sizeof msg, "%s", _("Couldn't write ~/.config/mimeapps.list."));
    files_message(msg);
}

SxMenu *setdefault_menu(SxApp *app, const char *path)
{
    sx_programs_free(DALL, NDALL);
    DALL = sx_programs_load(&NDALL);
    char def[256];
    struct stat st;
    if (stat(path, &st) == 0 && S_ISDIR(st.st_mode))
        snprintf(DMIME, sizeof DMIME, "inode/directory");       /* a disk's own folder too */
    else
        sx_mime_type(path, DMIME, sizeof DMIME);
    const char *b = strrchr(path, '/');
    snprintf(DNAME, sizeof DNAME, "%s", b ? b + 1 : path);
    sx_default_program(DMIME, def, sizeof def);
    SxProgram **for_it;
    int n = sx_programs_for(DALL, NDALL, DMIME, &for_it);
    SxMenu *sub = sx_menu_new(app);
    for (int i = 0; i < n; i++) {
        char l[300];
        /* TRANSLATORS: after a program's name in the Open with menu; keep the tab at the start */
        snprintf(l, sizeof l, "%s%s", for_it[i]->name, !strcmp(for_it[i]->id, def) ? _("\tdefault") : "");
        sx_menu_add(sub, l, set_default, for_it[i]);
    }
    if (!n)
        sx_menu_add(sub, _("No matching program"), NULL, NULL);
    free(for_it);
    return sub;
}
