/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Compare: two files (or two folders) marked, right click → Compare (as millerX does it).
 *
 * With what: ~/.config/slynx/miller "compare", set in slynxsys → Programs → millerSX. "auto"
 * (or nothing): meld, kdiff3, kompare or diffuse, whichever is installed; your own command: the
 * two are added at its end. None of them there: the differences as diff -u writes them, in a
 * window of ours (the code widget, coloured as a diff). */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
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
 * struct lives until both are gone. */
typedef struct {
    SxWindow *win;
    SxWidget *code;
    pid_t pid;                          /* diff's group while it runs, else 0 */
} Diff;

static void diff_layout(SxWindow *w, void *data)
{
    Diff *d = data;
    if (!d->code)                       /* sx_window_new lays out once before it's there */
        return;
    sx_widget_place(d->code, 0, 0, w->w, w->h);
}

static void diff_gone(SxWindow *w, void *data)
{
    (void) w;
    Diff *d = data;
    d->win = NULL;
    if (d->pid > 0)
        kill(-d->pid, SIGTERM);         /* closed while comparing: stopped; done() frees */
    else
        free(d);
}

static void diff_done(SxApp *a, int status, const char *out, void *data)
{
    (void) a;
    Diff *d = data;
    d->pid = 0;
    if (!d->win) {                      /* closed meanwhile */
        free(d);
        return;
    }
    if (status == 127 || status < 0)
        sx_code_set(d->code, _("Couldn't compare: diff isn't installed."));
    else if (status == 0 || !out || !*out)
        sx_code_set(d->code, status == 0 ? _("The two are the same.") : _("diff found nothing to show."));
    else
        sx_code_set(d->code, out);
    sx_window_redraw(d->win);
}

static void show_diff(SxApp *a, const char *x, const char *y)
{
    const char *bx = strrchr(x, '/'), *by = strrchr(y, '/');
    char title[2 * NAME_MAX + 16];
    snprintf(title, sizeof title, _("%s and %s"), bx ? bx + 1 : x, by ? by + 1 : y);
    Diff *d = calloc(1, sizeof *d);
    d->win = sx_window_new(a, title, 900, 620, 400, 300, NULL, diff_layout, d);
    d->win->on_destroy = diff_gone;
    d->code = sx_code_new(d->win);
    sx_code_lang(d->code, "differences.diff");
    sx_code_set(d->code, _("Comparing … (closing this window stops it)"));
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

void compare_open(SxApp *a, const char *x, const char *y)
{
    const char *want = sx_setting_get("miller", "compare");
    if (want && *want && strcmp(want, "auto")) {    /* your own: the two at its end */
        char qx[2 * PATH_MAX + 8], qy[2 * PATH_MAX + 8], cmd[8192];
        sx_sh_quote(x, qx, sizeof qx);
        sx_sh_quote(y, qy, sizeof qy);
        if (!*qx || !*qy)
            return;
        if (sx_fits(cmd, "%s %s %s", want, qx, qy))  /* a cut command would run something else */
            sx_spawn_sh(cmd, NULL);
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
