/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Do not disturb: slynxnote shows no bubbles, only critical ones (battery, errors); its history keeps all.
 *
 * ~/.config/slynx/note:  quiet = off | on | 1798095600   (until then: seconds since 1970)
 *                        quiet-fullscreen = on           (also while the window in front is fullscreen)
 *
 * How many came meanwhile: the root window's _SLYNX_MISSED, counted by slynxnote. */
#include "slynx.h"
#include <X11/Xatom.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

long sx_quiet(void)
{
    const char *v = sx_setting_get("note", "quiet");
    if (!v || !*v || !strcmp(v, "off"))
        return 0;
    if (!strcmp(v, "on"))
        return 1;
    long until = atol(v);
    return until > (long) time(NULL) ? until : 0;
}

int sx_quiet_set(SxApp *app, long until)
{
    char v[32];
    snprintf(v, sizeof v, "%ld", until);
    sx_setting_put("note", "quiet", until <= 0 ? "off" : until == 1 ? "on" : v);
    XDeleteProperty(app->dpy, app->root, XInternAtom(app->dpy, "_SLYNX_MISSED", False));    /* counted anew */
    return sx_settings_save(app, "note");
}

long sx_quiet_missed(SxApp *app)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *d = NULL;
    long missed = 0;
    if (XGetWindowProperty(app->dpy, app->root, XInternAtom(app->dpy, "_SLYNX_MISSED", False), 0, 1, False, XA_CARDINAL,
                           &type, &format, &n, &after, &d) == Success && d && n == 1 && format == 32)
        missed = *(long *) d;
    if (d)
        XFree(d);
    return missed;
}

void sx_quiet_miss(SxApp *app)
{
    long n = sx_quiet_missed(app) + 1;
    XChangeProperty(app->dpy, app->root, XInternAtom(app->dpy, "_SLYNX_MISSED", False), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) &n, 1);
    XFlush(app->dpy);
}

static int ignore(Display *d, XErrorEvent *e)
{
    (void) d; (void) e;
    return 0;
}

int sx_front_fullscreen(SxApp *app)
{
    Display *d = app->dpy;
    Atom type;
    int format, full = 0;
    unsigned long n, after;
    unsigned char *data = NULL;
    Window w = None;
    if (XGetWindowProperty(d, app->root, XInternAtom(d, "_NET_ACTIVE_WINDOW", False), 0, 1, False, XA_WINDOW, &type,
                           &format, &n, &after, &data) == Success && data && n == 1)
        w = *(Window *) data;
    if (data)
        XFree(data);
    if (!w)
        return 0;
    XSync(d, False);
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(ignore);   /* it may be gone */
    data = NULL;
    Atom fs = XInternAtom(d, "_NET_WM_STATE_FULLSCREEN", False), hidden = XInternAtom(d, "_NET_WM_STATE_HIDDEN", False);
    if (XGetWindowProperty(d, w, XInternAtom(d, "_NET_WM_STATE", False), 0, 32, False, XA_ATOM, &type, &format, &n,
                           &after, &data) == Success && data) {
        Atom *st = (Atom *) data;
        int away = 0;
        for (unsigned long i = 0; i < n; i++)
            full |= st[i] == fs, away |= st[i] == hidden;
        full = full && !away;
        XFree(data);
    }
    XWindowAttributes wa;
    if (full && (!XGetWindowAttributes(d, w, &wa) || wa.map_state != IsViewable))
        full = 0;
    XSync(d, False);
    XSetErrorHandler(old);
    return full;
}
