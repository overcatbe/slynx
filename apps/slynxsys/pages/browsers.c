/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Browsers: every extension in Chromium, Google Chrome and Brave (../browsers.c), who put
 * it there (you, or a package: then the browser installed it by itself), and what it may do, in
 * words, the risky things first (ⓘ: in a window by its row). Block (⊘, asked first): the browser
 * switches it off and never installs it again
 * (its managed policies, through slynx-roothelper and pkexec); Unblock undoes it. A block made in
 * another policy file is shown with that file's name and left alone: no Unblock for it. */
#include "../sys.h"
#include "../browsers.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { G_PICKED = 1, G_NONE, G_WHAT };     /* G_WHAT … G_WHAT + EXT_WHAT - 1: the lines of what it does */

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Ext *all;
    int n, picked;
    const char *rows[EXT_MAX];
    char text[EXT_MAX][300];
    int idx[EXT_MAX], n_shown;
    int busy;
    long long stamp;            /* ext_stamp when read: back in the window, read again if it moved */
    SxWidget *search, *list, *name, *by, *state, *block, *what[EXT_WHAT];
} P;

/* the job, kept while slynxsys runs (it may end after the page changed) */
static struct {
    pid_t pid;
} J;

/* blocked by slynx, not by a policy file someone else wrote: only ours is lifted here, a block made
 * elsewhere is theirs to undo (we don't know how it was made) */
static int blocked_by_us(const Ext *e)
{
    return ext_blocked_by_slynx(e);
}

static const char *file_name(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

static void filter(void)
{
    const char *q = sx_entry_get(P.search);
    P.n_shown = 0;
    int sel = -1;
    for (int i = 0; i < P.n; i++) {
        Ext *e = &P.all[i];
        if (*q && !sx_fold_contains(e->name, q) && !sx_fold_contains(e->b->name, q) && !sx_fold_contains(e->by, q) && !strstr(e->id, q))
            continue;
        char prof[80] = "";
        if (strcmp(e->profile, "Default"))
            snprintf(prof, sizeof prof, " (%.*s)", (int) sizeof prof - 4, e->profile);   /* shown */
        /* columns (tabs): name, browser, who put it there, on/off */
        snprintf(P.text[P.n_shown], sizeof P.text[0], "%.120s\t%s%s\t%s\t%s", e->name, e->b->name, prof,
                 *e->by ? "put there by the system" : "yours", e->blocked ? "blocked" : e->off ? "off" : "on");
        P.rows[P.n_shown] = P.text[P.n_shown];
        P.idx[P.n_shown] = i;
        if (i == P.picked)
            sel = P.n_shown;
        P.n_shown++;
    }
    sx_list_set_items(P.list, P.rows, P.n_shown, sel);
    static char tip[EXT_MAX][160];
    for (int k = 0; k < P.n_shown; k++) {   /* each extension's icons */
        Ext *e = &P.all[P.idx[k]];
        if (!e->b->policy)
            snprintf(tip[k], sizeof tip[k], "Blocking: not known for %.100s", e->b->name);
        else if (e->blocked && !blocked_by_us(e))
            snprintf(tip[k], sizeof tip[k], "Blocked in %.140s", file_name(e->blocked_in));
        else
            snprintf(tip[k], sizeof tip[k], "%s", e->blocked ? "Unblock" : "Block");
        const char *icons[2] = { "dialog-information", "action-unavailable" };
        const char *tips[2] = { "What it may do", tip[k] };
        sx_list_row_actions(P.list, k, icons, tips, 2);
    }
}

/* the chosen one: who put it there, whether it's on, what it may do; in a window by its row */
static void show_picked(void)
{
    if (P.picked < 0 || P.picked >= P.n)
        return;
    Ext *e = &P.all[P.picked];
    static char t[6000];
    char s[1000], title[300];
    snprintf(title, sizeof title, "%s %s", e->name, e->version);
    if (*e->by)
        snprintf(t, sizeof t, "Not installed by you: %s installed it by itself, because %s told it to.\n\n",
                 e->b->name, e->by);
    else
        snprintf(t, sizeof t, "Installed by you.\n\n");
    int by_us = blocked_by_us(e);
    if (!e->blocked && e->off == 1)
        snprintf(s, sizeof s, "Switched off: you switched it off in %s.", e->b->name);
    else if (!e->blocked && e->off)
        snprintf(s, sizeof s, "Switched off by %s itself.", e->b->name);
    else if (!e->blocked)
        snprintf(s, sizeof s, "On.");
    else if (by_us)
        snprintf(s, sizeof s, "Blocked: %s keeps it switched off and won't install it again.", e->b->name);
    else
        snprintf(s, sizeof s, "Blocked in %s, not by slynx.", e->blocked_in);
    snprintf(t + strlen(t), sizeof t - strlen(t), "%s\n\nWhat it may do:\n", s);
    for (int k = 0; k < e->n_what && k < EXT_WHAT; k++) {
        int risky = e->what[k][0] == '!';
        snprintf(t + strlen(t), sizeof t - strlen(t), "%s  %s\n", risky ? "(!)" : "  •", e->what[k] + risky);
    }
    sys_info_window(title, t);
}

static void reload(void)
{
    if (!P.all)
        P.all = calloc(EXT_MAX, sizeof *P.all);
    char keep[128] = "";
    if (P.picked >= 0 && P.picked < P.n)
        snprintf(keep, sizeof keep, "%s", P.all[P.picked].id);
    P.stamp = ext_stamp();
    P.n = ext_list(P.all, EXT_MAX);
    P.picked = -1;
    for (int i = 0; i < P.n; i++)
        if (*keep && !strcmp(P.all[i].id, keep))
            P.picked = i;
    form_show_group(P.form, G_NONE, P.n == 0);
    filter();
}

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app; (void) data;
    J.pid = 0;
    P.busy = 0;
    char msg[400];
    sys_root_said(code, out, "Done", "Not done", msg, sizeof msg);
    if (code == 0)
        snprintf(msg + strlen(msg), sizeof msg - strlen(msg), " The browser takes it in within moments, no restart needed.");
    sys_status(msg);
    if (sys_form_is(P.form, P.token))
        reload();
}

static void do_block(void)
{
    if (P.picked < 0 || P.picked >= P.n || J.pid)
        return;
    Ext *e = &P.all[P.picked];
    const char *act = e->blocked ? "unblock" : "block";
    const char *args[] = { "browser", act, e->b->key, e->id, NULL };
    J.pid = sys_root(args, NULL, job_done, NULL);
    if (J.pid < 0) {
        J.pid = 0;
        return;
    }
    P.busy = 1;
    char msg[300];
    snprintf(msg, sizeof msg, "%s %.150s … (root password needed)",
             e->blocked ? "Unblocking" : "Blocking", e->name);
    sys_status(msg);
}

static void block_answer(int button, void *data)
{
    char *id = data;
    if (button == 1 && sys_form_is(P.form, P.token) && P.picked >= 0 && P.picked < P.n &&
        !strcmp(P.all[P.picked].id, id))
        do_block();
    free(id);
}

static void on_action(SxWidget *w, int row, int act, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= P.n_shown)
        return;
    P.picked = P.idx[row];
    Ext *e = &P.all[P.picked];
    if (act == 0) {
        show_picked();
    } else if (J.pid) {
        sys_status(_("Still busy with the last one: a moment."));
    } else if (!e->b->policy) {        /* where it reads its policies isn't known: no Block */
        char msg[200];
        snprintf(msg, sizeof msg, "Blocking: not known for %.100s.", e->b->name);
        sys_status(msg);
    } else if (e->blocked && !blocked_by_us(e)) {     /* not ours: said where, left alone */
        char msg[400];
        snprintf(msg, sizeof msg, "%.150s is blocked in %.200s, not by slynx.", e->name, e->blocked_in);
        sys_status(msg);
    } else if (e->blocked) {
        do_block();                     /* unblocking needs no question */
    } else {
        static const char *const B[] = { "Cancel", "Block" };
        char q[400];
        snprintf(q, sizeof q, "Block %.150s in %s? It's switched off and never installed again, until you "
                 "unblock it here.", e->name, e->b->name);
        sx_ask(sys_app(), form_window(P.form), _("Block extension"), q, B, 2, block_answer, strdup(e->id));
    }
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i >= 0 && i < P.n_shown)
        P.picked = P.idx[i];
}

static void on_search(SxWidget *w, void *data)
{
    (void) w; (void) data;
    filter();
}

static void load(SysForm *f)
{
    (void) f;
    reload();
}

/* back in the window: switched on or off in the browser, blocked elsewhere, one added: shown now
 * (the browser writes its Preferences some seconds after a change) */
static void focus(SysForm *f)
{
    (void) f;
    if (ext_stamp() != P.stamp)
        reload();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    free(P.all);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    P.picked = -1;
    P.busy = J.pid != 0;
    form_full_width(f);
    form_group(f, G_NONE);
    form_text(f, N_("No extensions found (Chromium, Google Chrome, Brave, Vivaldi, Firefox, LibreWolf, Waterfox and "
                    "Thunderbird are looked at)."));
    form_group(f, 0);
    P.search = sx_entry_new(win, "", _("Find… (a name, a browser, \"system\")"));
    sx_entry_search(P.search, 1);
    sx_entry_live(P.search, 1);
    sx_widget_on_change(P.search, on_search, NULL);
    form_wide(f, P.search);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 200, 20);
}

const SysPage page_browsers = {
    .area = N_("Security"), .name = N_("Browsers"), .id = "security/browsers",
    .words = "browser browsers chromium chrome brave extensions add-ons plugins block privacy permissions",
    .about = "Your browsers' extensions: who put them there, what they may do, block them.",
    .build = build, .load = load, .focus = focus,
    .wide = 1,                          /* the whole width */
};
