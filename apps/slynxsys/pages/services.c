/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Services → System: the system's own services, whatever starts them (../svc.c knows Slackware's
 * rc.d, SysV, OpenRC, runit, s6, the BSDs and systemd). Found as you type; choosing one shows what
 * it is, whether it runs and starts at boot, and Start / Stop / Restart / On at boot.
 *
 * Changes need root: slynx-roothelper through pkexec (polkit asks for the administrator's password
 * in slynx-keyring's window and remembers it a few minutes), in the background, so the page
 * doesn't stand still while the window asks. */
#include "../sys.h"
#include "../svc.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

enum { G_PICKED = 1, G_NONE };

static struct {
    SysForm *form;
    unsigned token;             /* form_token: still this page? (sys_form_is) */
    Svc *all;
    int n_all;
    int shown_idx[SVC_MAX];
    const char *shown[SVC_MAX];
    char shown_text[SVC_MAX][200];
    int n_shown;
    char picked[64];
    int busy;
    SxWidget *search, *list, *name, *desc, *state, *start, *stop, *restart, *boot;
} P;

static const char *run_word(int r)
{
    return r == RUN_YES ? _("running") : r == RUN_NO ? _("stopped") : _("can't tell");
}

static Svc *picked(void)
{
    for (int i = 0; i < P.n_all; i++)
        if (!strcmp(P.all[i].name, P.picked))
            return &P.all[i];
    return NULL;
}

static void filter(void)
{
    const char *q = sx_entry_get(P.search);
    P.n_shown = 0;
    int sel = -1;
    for (int i = 0; i < P.n_all; i++) {
        Svc *s = &P.all[i];
        if (*q && !sx_fold_contains(s->name, q) && !sx_fold_contains(s->desc, q))
            continue;
        snprintf(P.shown_text[P.n_shown], sizeof P.shown_text[0], "%s\t%s\t%s\t%.120s", s->name,
                 run_word(s->running), s->enabled ? _("on at boot") : "", s->desc);
        P.shown[P.n_shown] = P.shown_text[P.n_shown];
        P.shown_idx[P.n_shown] = i;
        if (!strcmp(s->name, P.picked))
            sel = P.n_shown;
        P.n_shown++;
    }
    sx_list_set_items(P.list, P.shown, P.n_shown, sel);
    for (int k = 0; k < P.n_shown; k++) {   /* each one's icons: ▶ or ■, restart, at boot */
        Svc *s = &P.all[P.shown_idx[k]];
        const char *icons[3] = { s->running == RUN_YES ? "media-playback-stop" : "media-playback-start", "view-refresh",
                                 "system-shutdown" };
        const char *tips[3] = { s->running == RUN_YES ? N_("Stop") : N_("Start"), N_("Restart"),
                                s->enabled ? N_("On at boot: switch it off") : N_("Not at boot: switch it on") };
        sx_list_row_actions(P.list, k, icons, tips, 3);
    }
}

static void show_picked(void)           /* everything shows in its row now */
{
}

static void reload(void)
{
    if (!P.all)
        P.all = calloc(SVC_MAX, sizeof *P.all);
    P.n_all = svc_list(P.all, SVC_MAX);
    form_show_group(P.form, G_NONE, P.n_all == 0);
    filter();
    show_picked();
}

/* ---- slynx-roothelper, in the background ---- */
static void after_job(SxApp *app, void *data)
{
    (void) app; (void) data;
    if (sys_form_is(P.form, P.token))           /* still on this page: it shows the change */
        reload();
}

static void job_done(SxApp *app, int code, const char *out, void *data)
{
    (void) data;
    P.busy = 0;
    char msg[400];
    sys_root_said(code, out, _("Done"), _("Not done"), msg, sizeof msg);
    sys_status(msg);
    sx_after(app, 300, after_job, NULL);    /* a moment for the service to be up, or gone */
}

static void act(const char *what)
{
    Svc *s = picked();
    if (!s || P.busy)
        return;
    const char *args[] = { "service", what, s->name, NULL };
    if (sys_root(args, NULL, job_done, NULL) < 0)
        return;
    P.busy = 1;
    char msg[160];
    /* TRANSLATORS: "stop sshd … (…)": the first %s is the service command (start, stop, restart, enable, disable) */
    snprintf(msg, sizeof msg, _("%s %s … (the administrator's password may be asked)"), what, s->name);
    sys_status(msg);
    show_picked();
}

static void on_action(SxWidget *w, int row, int a, void *data)
{
    (void) w; (void) data;
    if (row < 0 || row >= P.n_shown)
        return;
    Svc *s = &P.all[P.shown_idx[row]];
    snprintf(P.picked, sizeof P.picked, "%s", s->name);
    if (P.busy) {
        sys_status(_("Still busy with the last one: a moment."));
        return;
    }
    if (a == 0)
        act(s->running == RUN_YES ? "stop" : "start");
    else if (a == 1)
        act("restart");
    else if (a == 2)
        act(s->enabled ? "disable" : "enable");
}

static void on_pick(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i < 0 || i >= P.n_shown)
        return;
    snprintf(P.picked, sizeof P.picked, "%s", P.all[P.shown_idx[i]].name);
    show_picked();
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

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    free(P.all);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.token = form_token(f);
    form_full_width(f);
    char head[160];
    snprintf(head, sizeof head, _("Started by %s"), svc_system_name(svc_system()));
    form_heading(f, head);
    form_group(f, G_NONE);
    form_text(f, N_("slynx doesn't know this system's services (Slackware's rc.d, SysV, OpenRC, runit, s6, the "
                 "BSDs and systemd it knows)."));
    form_group(f, 0);
    P.search = sx_entry_new(win, "", _("Find… (a name, or what it does)"));
    sx_entry_chars(P.search, 34);
    sx_entry_live(P.search, 1);
    sx_widget_on_change(P.search, on_search, NULL);
    form_wide(f, P.search);
    P.list = sx_list_new(win, NULL, 0, -1);
    sx_widget_on_change(P.list, on_pick, NULL);
    sx_list_on_action(P.list, on_action, NULL);
    form_fill(f, P.list, 300, 70);
    form_text(f, N_("Changes need the administrator: the password is asked once and remembered a few minutes. "
                 "\"Can't tell\": slynx couldn't see whether it runs."));
}

const SysPage page_services = {
    .area = N_("System"), .name = N_("Services at boot"), .id = "system/services",
    .words = "services daemons rc.d init boot start stop systemd openrc runit sysv",
    .about = "The system's own services: what starts at boot, what runs, start and stop.",

    .build = build, .load = load,
};
