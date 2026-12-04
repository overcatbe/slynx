/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Security → Traffic: the traffic guard: slynxtraffic itself, as it is (Live, By program, Never,
 * and Start / Stop, the guard's one switch: on or off now and at every boot), running inside this
 * tab (slynxtraffic --into, as slynxedit holds slynxterm). It ends when the tab goes. */
#include "../sys.h"
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

typedef struct {
    SxWidget base;
    Window holder;                      /* slynxtraffic's window goes inside this */
    pid_t pid;
} Host;

static struct {
    SysForm *form;
    unsigned token;
} G;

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
    Host *h = calloc(1, sizeof *h);
    h->base.cls = &HOST;
    h->base.visible = 1;
    sx_window_add(win, &h->base);
    form_fill(f, &h->base, 360, 0);
}

const SysPage page_traffic = {
    .area = N_("Security"), .name = N_("Traffic"), .id = "security/traffic",
    .words = "traffic guard connections outgoing slynxtraffic network who connects never block",
    .about = "Who connects where: the traffic guard, on or off.",
    .build = build,
    .wide = 1,
};
