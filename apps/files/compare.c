/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Compare: two files (or two folders) marked, right click → Compare (as millerX does it).
 *
 * With what: ~/.config/slynx/miller "compare", set in slynxsys → Programs → Defaults → Compare files.
 * Another program (or a command of your own): the two are added at its end, the older first (and X
 * before X.new, whatever their dates). Nothing, "auto" or slynxedit: two text files in slynxedit, side by
 * side, to take changes over (slynxedit --compare). Folders, files that aren't text, or no slynxedit: meld,
 * kdiff3, kompare or diffuse, whichever is installed, else the differences as diff -u writes them, in
 * a window of ours (the code widget, coloured as a diff), with Swap and Save as .diff…. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* the window and its job: the window opens at once, diff runs in the background (a big folder
 * takes a while, the file manager stays usable); closing the window stops it (millerX 0.8.6). The
 * struct lives until the window, diff and a Save as… are all gone. Swap: the two the other way
 * round; Save as .diff…: what diff wrote, as a file to patch with (brobr, millerX 0.9.8). */
typedef struct {
    SxWindow *win;
    SxWidget *code, *swap, *save, *close;
    pid_t pid;                          /* diff's group while it runs, else 0 */
    int picking;                        /* millerSX --choose save is open */
    char *x, *y;                        /* old, new */
    char *out;                          /* diff's text, for Save as */
} Diff;

static void show_diff(SxApp *a, const char *x, const char *y);

static void diff_free(Diff *d)
{
    if (d->win || d->pid > 0 || d->picking)
        return;                         /* still needed */
    free(d->x);
    free(d->y);
    free(d->out);
    free(d);
}

static void diff_layout(SxWindow *w, void *data)
{
    Diff *d = data;
    if (!d->close)                      /* sx_window_new lays out once before they're there */
        return;
    SxApp *a = w->app;
    int pad = sx_px(a, 8), ch = sx_control_height(a), bh = ch + 2 * pad, x = w->w - pad;
    sx_widget_place(d->code, 0, 0, w->w, w->h - bh);
    SxWidget *b[3] = { d->close, d->save, d->swap };
    for (int i = 0; i < 3; i++) {
        int bw, h;
        sx_widget_size(b[i], &bw, &h);
        x -= bw;
        sx_widget_place(b[i], x, w->h - pad - ch, bw, ch);
        x -= pad;
    }
}

static void diff_gone(SxWindow *w, void *data)
{
    (void) w;
    Diff *d = data;
    d->win = NULL;
    if (d->pid > 0)
        kill(-d->pid, SIGTERM);         /* closed while comparing: stopped; done() frees */
    diff_free(d);
}

static void diff_done(SxApp *a, int status, const char *out, void *data)
{
    (void) a;
    Diff *d = data;
    d->pid = 0;
    if (!d->win) {                      /* closed meanwhile */
        diff_free(d);
        return;
    }
    if (status == 127 || status < 0)
        sx_code_set(d->code, _("Couldn't compare: diff isn't installed."));
    else if (status == 0 || !out || !*out)
        sx_code_set(d->code, status == 0 ? _("The two are the same.") : _("diff found nothing to show."));
    else {
        sx_code_set(d->code, out);
        d->out = strdup(out);
        sx_widget_disable(d->save, 0);
    }
    sx_window_redraw(d->win);
}

/* ---- Save as .diff…: millerSX chooses where (its --choose save), there already: asked ---- */
typedef struct {
    char path[PATH_MAX];
    char *text;
} Saving;

static void write_diff(Saving *v)
{
    FILE *f = fopen(v->path, "w");
    int ok = f && fputs(v->text, f) >= 0;
    if (f && fclose(f) != 0)
        ok = 0;
    char m[PATH_MAX + 64];
    const char *b = strrchr(v->path, '/');
    snprintf(m, sizeof m, ok ? _("%s saved.") : _("Couldn't save %s."), b ? b + 1 : v->path);
    files_message(m);
    free(v->text);
    free(v);
}

static void replace_answer(int button, void *data)
{
    Saving *v = data;
    if (button == 1) {
        write_diff(v);
        return;
    }
    free(v->text);
    free(v);
}

static void picked(SxApp *a, int code, const char *out, void *data)
{
    (void) code;
    Diff *d = data;
    d->picking = 0;
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*path || !d->win || !d->out) {  /* cancelled, or the window closed meanwhile */
        diff_free(d);
        return;
    }
    Saving *v = calloc(1, sizeof *v);
    snprintf(v->path, sizeof v->path, "%s", path);
    v->text = strdup(d->out);
    if (ops_taken(path)) {             /* a dead link of that name too: never written through */
        const char *b = strrchr(path, '/');
        char q[PATH_MAX + 80];
        snprintf(q, sizeof q, _("“%s” is there already. Replace it?"), b ? b + 1 : path);
        const char *const B[] = { _("Cancel"), _("Replace") };
        sx_ask(a, d->win, _("Save as .diff"), q, B, 2, replace_answer, v);
        return;
    }
    write_diff(v);
}

static void on_save(SxWidget *w, void *data)
{
    (void) w;
    Diff *d = data;
    if (d->picking || !d->out)
        return;
    const char *b = strrchr(d->y, '/');
    char name[NAME_MAX + 1], dir[PATH_MAX], self[PATH_MAX];
    snprintf(name, sizeof name, "%.250s.diff", b ? b + 1 : d->y);   /* next to the new one */
    snprintf(dir, sizeof dir, "%.*s", b && b > d->y ? (int) (b - d->y) : 1, b ? d->y : "/");
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);    /* this millerSX, not another */
    if (n > 0)
        self[n] = 0;
    else
        snprintf(self, sizeof self, "millersx");
    char *argv[] = { self, "--choose", "save", name, dir, NULL };
    if (sx_run_async(d->win->app, argv, NULL, NULL, 0, picked, d) >= 0)
        d->picking = 1;
}

static void on_swap(SxWidget *w, void *data)
{
    (void) w;
    Diff *d = data;
    show_diff(d->win->app, d->y, d->x);
    sx_window_close(d->win);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sx_window_close(((Diff *) data)->win);
}

static void show_diff(SxApp *a, const char *x, const char *y)
{
    const char *bx = strrchr(x, '/'), *by = strrchr(y, '/');
    char title[2 * NAME_MAX + 16];
    snprintf(title, sizeof title, _("%s and %s"), bx ? bx + 1 : x, by ? by + 1 : y);
    Diff *d = calloc(1, sizeof *d);
    d->x = strdup(x);
    d->y = strdup(y);
    d->win = sx_window_new(a, title, 900, 620, 400, 300, NULL, diff_layout, d);
    d->win->on_destroy = diff_gone;
    d->code = sx_code_new(d->win);
    sx_code_lang(d->code, "differences.diff");
    sx_code_set(d->code, _("Comparing … (closing this window stops it)"));
    d->swap = sx_button_new(d->win, _("Swap sides"), SX_BUTTON_NORMAL);
    sx_widget_on_change(d->swap, on_swap, d);
    d->save = sx_button_new(d->win, _("Save as .diff…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(d->save, on_save, d);
    sx_widget_disable(d->save, 1);      /* until diff found something */
    d->close = sx_button_new(d->win, _("Close"), SX_BUTTON_ACCENT);
    sx_widget_on_change(d->close, on_close, d);
    sx_window_relayout(d->win);
    struct stat sa, sb;
    int dirs = stat(x, &sa) == 0 && stat(y, &sb) == 0 && S_ISDIR(sa.st_mode) && S_ISDIR(sb.st_mode);
    char *argv[] = { "diff", dirs ? "-ru" : "-u", "--", (char *) x, (char *) y, NULL };
    d->pid = sx_run_async(a, argv, NULL, NULL, SX_RUN_QUIET, diff_done, d);
    if (d->pid < 0) {
        d->pid = 0;
        sx_code_set(d->code, _("Couldn't start diff."));
    }
}

/* y is x.new: what a package brings beside your own (Slackware) */
static int is_new_of(const char *x, const char *y)
{
    size_t l = strlen(x);
    return !strncmp(x, y, l) && !strcmp(y + l, ".new");
}

static int is_text(const char *path)
{
    struct stat st;
    char b[8192];
    FILE *f = stat(path, &st) == 0 && S_ISREG(st.st_mode) ? fopen(path, "re") : NULL;
    if (!f)
        return 0;
    size_t n = fread(b, 1, sizeof b, f);
    fclose(f);
    return !memchr(b, 0, n);
}

void compare_open(SxApp *a, const char *x, const char *y)
{
    for (int i = 0; i < 2; i++) {       /* not allowed: said, rather than nothing to see */
        const char *p = i ? y : x, *b = strrchr(p, '/');
        if (access(p, R_OK) != 0) {
            char m[NAME_MAX + 200];
            snprintf(m, sizeof m, errno == EACCES ? _("You may not read %s. Open its folder as root (right click), then Compare there.")
                                                  : _("%s can't be read."), b && b[1] ? b + 1 : p);
            files_message(m);
            return;
        }
    }
    struct stat sx, sy;                 /* the older one is the old one, whatever their order (brobr) */
    int swap = is_new_of(y, x);
    if (!swap && !is_new_of(x, y) && stat(x, &sx) == 0 && stat(y, &sy) == 0 &&
        (sx.st_mtim.tv_sec > sy.st_mtim.tv_sec ||
         (sx.st_mtim.tv_sec == sy.st_mtim.tv_sec && sx.st_mtim.tv_nsec > sy.st_mtim.tv_nsec)))
        swap = 1;
    if (swap) {
        const char *t = x;
        x = y;
        y = t;
    }
    const char *want = sx_setting_get("miller", "compare");
    if (want && *want && strcmp(want, "auto") && strcmp(want, "slynxedit")) {    /* your own: the two at its end */
        char qx[2 * PATH_MAX + 8], qy[2 * PATH_MAX + 8], cmd[8192];
        sx_sh_quote(x, qx, sizeof qx);
        sx_sh_quote(y, qy, sizeof qy);
        if (!*qx || !*qy)
            return;
        if (sx_fits(cmd, "%s %s %s", want, qx, qy))  /* a cut command would run something else */
            sx_spawn_sh(cmd, NULL);
        return;
    }
    if (is_text(x) && is_text(y) && sx_in_path("slynxedit")) {
        char *argv[] = { "slynxedit", "--compare", (char *) x, (char *) y, NULL };
        sx_spawn(argv, NULL);
        return;
    }
    static const char *const TOOLS[] = { "meld", "kdiff3", "kompare", "diffuse" };
    for (int i = 0; i < 4; i++)
        if (sx_in_path(TOOLS[i])) {
            char *argv[] = { (char *) TOOLS[i], (char *) x, (char *) y, NULL };
            sx_spawn(argv, NULL);
            return;
        }
    show_diff(a, x, y);
}
