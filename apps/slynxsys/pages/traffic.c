/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Traffic: the traffic guard. On top whether it starts at boot (off unless switched on:
 * slynx-guardd --boot on|off through pkexec); under it slynxtraffic itself, as it is (Live, By
 * program, Never, Start, Stop), running inside this tab (slynxtraffic --into, as slynxedit holds
 * slynxterm). It ends when the tab goes. */
#include "../sys.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#define GUARD_RC "/etc/rc.d/rc.slynx-guard"
#define GUARD_WANTS "/etc/systemd/system/multi-user.target.wants/slynx-guard.service"

typedef struct {
    SxWidget base;
    Window holder;                      /* slynxtraffic's window goes inside this */
    pid_t pid;
} Host;

static struct {
    SysForm *form;
    unsigned token;
    SxWidget *boot;
    int busy;
} G;

/* on at boot now? systemd: the unit enabled; Slackware: rc.slynx-guard executable */
static int boot_on(void)
{
    if (access("/run/systemd/system", F_OK) == 0)
        return access(GUARD_WANTS, F_OK) == 0;
    struct stat st;
    return stat(GUARD_RC, &st) == 0 && (st.st_mode & 0111);
}

static int boot_possible(void)
{
    return access("/run/systemd/system", F_OK) == 0 ? access("/etc/systemd/system/slynx-guard.service", F_OK) == 0
                                                     : access(GUARD_RC, F_OK) == 0;
}

static void boot_done(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) out; (void) data;
    G.busy = 0;
    if (!sys_form_is(G.form, G.token))
        return;
    int on = boot_on();
    sx_check_set(G.boot, on);
    sys_status(code ? _("Not changed (no password, or it was refused).")
                    : on ? _("On at boot: the guard starts with the machine.")
                         : _("Off at boot: start it in slynxtraffic when you want it."));
}

static void on_boot(SxWidget *w, void *data)
{
    (void) data;
    if (G.busy)
        return;
    char *argv[] = { "pkexec", LIBEXECDIR "/slynx-guardd", "--boot", sx_check_get(w) ? "on" : "off", NULL };
    if (sx_run_async(w->win->app, argv, NULL, NULL, 0, boot_done, NULL) > 0) {
        G.busy = 1;
        sys_status(_("Asking for the administrator's password …"));
    } else {
        sx_check_set(w, boot_on());
    }
}

/* ---- the host: slynxtraffic inside the tab ---- */
static void host_paint(SxWidget *w, SxCanvas *c)
{
    (void) c;
    Host *h = (Host *) w;
    SxApp *a = w->win->app;
    if (!h->holder) {
        h->holder = XCreateSimpleWindow(a->dpy, w->win->win, w->x, w->y, w->w > 0 ? (unsigned) w->w : 1,
                                        w->h > 0 ? (unsigned) w->h : 1, 0, 0, a->theme.bg.pixel);
        XMapWindow(a->dpy, h->holder);
        char id[32];
        snprintf(id, sizeof id, "0x%lx", (unsigned long) h->holder);
        pid_t p = fork();
        if (p == 0) {
            setsid();
            execlp("slynxtraffic", "slynxtraffic", "--into", id, (char *) NULL);
            _exit(127);
        }
        h->pid = p;
    }
    /* where the page put us; slynxtraffic's window as big as that */
    XMoveResizeWindow(a->dpy, h->holder, w->x, w->y, w->w > 0 ? (unsigned) w->w : 1, w->h > 0 ? (unsigned) w->h : 1);
    Window r, par, *kids = NULL;
    unsigned nk = 0;
    if (XQueryTree(a->dpy, h->holder, &r, &par, &kids, &nk)) {
        for (unsigned i = 0; i < nk; i++)
            XMoveResizeWindow(a->dpy, kids[i], 0, 0, w->w > 0 ? (unsigned) w->w : 1, w->h > 0 ? (unsigned) w->h : 1);
        if (kids)
            XFree(kids);
    }
}

static void host_size(SxWidget *w, int *width, int *height)
{
    *width = sx_px(w->win->app, 560);
    *height = sx_px(w->win->app, 420);
}

static void host_destroy(SxWidget *w)
{
    Host *h = (Host *) w;
    if (h->pid > 0)
        kill(h->pid, SIGTERM);
    if (h->holder)
        XDestroyWindow(w->win->app->dpy, h->holder);
}

static const SxClass HOST = { .name = "traffic", .paint = host_paint, .size = host_size, .destroy = host_destroy };

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    G.form = f;
    G.token = form_token(f);
    G.busy = 0;
    G.boot = sx_toggle_new(win, _("On at boot"), boot_on());
    sx_widget_on_change(G.boot, on_boot, NULL);
    sx_widget_disable(G.boot, !boot_possible());
    form_line_left(f, &G.boot, 1);
    Host *h = calloc(1, sizeof *h);
    h->base.cls = &HOST;
    h->base.visible = 1;
    sx_window_add(win, &h->base);
    form_fill(f, &h->base, 360, 0);
}

const SysPage page_traffic = {
    .area = N_("Security"), .name = N_("Traffic"), .id = "security/traffic",
    .words = "traffic guard connections outgoing slynxtraffic network who connects never block",
    .about = "Who connects where: the traffic guard, and whether it starts at boot.",
    .build = build,
    .wide = 1,
};
