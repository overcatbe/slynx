/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A window and its widgets: who is under the mouse, who was pressed, who has the keyboard.
 * Everything is drawn into the window's canvas and shown in one go (no flicker). */
#define _GNU_SOURCE                    /* program_invocation_short_name */
#include "slynx.h"
#include <math.h>
#include <ctype.h>
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#include <limits.h>
#include <errno.h>
#include <X11/keysym.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

void sx_app_apply_theme(SxApp *app);

static long event_mask(SxWindow *w)
{
    long m = ExposureMask | StructureNotifyMask | KeyPressMask | ButtonPressMask | ButtonReleaseMask |
             PointerMotionMask | LeaveWindowMask | FocusChangeMask;
    if (w->ic) {
        long im_mask = 0;               /* what the input method wants to see as well */
        XGetICValues(w->ic, XNFilterEvents, &im_mask, NULL);
        m |= im_mask;
    }
    return m;
}

static SxWindow *create(SxApp *app, int x, int y, int width, int height, int popup, SxPaint paint,
                        SxLayout layout, void *data)
{
    if (app->n_windows == SX_MAX_WINDOWS)
        return NULL;
    SxWindow *w = calloc(1, sizeof *w);
    w->app = app;
    w->w = width;
    w->h = height;
    w->popup = popup;
    w->paint = paint;
    w->layout = layout;
    w->data = data;
    /* no background of our own (None): we always cover every pixel from the canvas, and the
     * server painting a background first is exactly what makes windows flicker.
     * A popup (a dropdown's list, a menu) is override-redirect: the window manager leaves it alone. */
    XSetWindowAttributes at = { .background_pixmap = None, .bit_gravity = NorthWestGravity,
                                .override_redirect = popup != 0, .save_under = popup != 0 };
    if (app->argb_windows && app->argb_visual && popup != SX_POPUP_MENU && popup != SX_POPUP_SUBMENU) {
        /* see-through-able: 32 bits with alpha; the compositor blends it over what's below */
        at.colormap = app->argb_cmap;
        at.border_pixel = 0;
        w->win = XCreateWindow(app->dpy, popup || !app->embed || app->n_windows ? app->root : app->embed, x, y, width, height, 0, 32,
                               InputOutput, app->argb_visual,
                               CWBackPixmap | CWBitGravity | CWOverrideRedirect | CWSaveUnder | CWColormap |
                                   CWBorderPixel, &at);
        w->canvas.argb = 1;
    } else {
        w->win = XCreateWindow(app->dpy, popup || !app->embed || app->n_windows ? app->root : app->embed, x, y, width, height, 0,
                               CopyFromParent, InputOutput,
                               CopyFromParent, CWBackPixmap | CWBitGravity | CWOverrideRedirect | CWSaveUnder,
                               &at);
    }
    /* WM_CLASS: the program's name (slynxedit, millerSX …), so a window manager, the tray and
     * slynxcontrol find its icon and .desktop by it */
    {
        char name[64];
        snprintf(name, sizeof name, "%s", program_invocation_short_name);
        XClassHint ch = { name, name };
        XSetClassHint(app->dpy, w->win, &ch);
    }
    /* _NET_WM_PID with WM_CLIENT_MACHINE (EWMH wants both): which process a window is; slynx-wm
     * reads its SLYNX_ZONE mark through it (a tiling zone's program at login) */
    {
        long pid = (long) getpid();
        XChangeProperty(app->dpy, w->win, XInternAtom(app->dpy, "_NET_WM_PID", False), XA_CARDINAL, 32,
                        PropModeReplace, (unsigned char *) &pid, 1);
        char host[256];
        if (gethostname(host, sizeof host) == 0) {
            host[sizeof host - 1] = 0;
            XChangeProperty(app->dpy, w->win, XA_WM_CLIENT_MACHINE, XA_STRING, 8, PropModeReplace,
                            (unsigned char *) host, (int) strlen(host));
        }
    }
    if (popup) {                /* a menu, a list, a note: round corners like the windows (slynx-wm) */
        long ring = 1;          /* they draw a 1 px border, which then runs round the corners too */
        XChangeProperty(app->dpy, w->win, XInternAtom(app->dpy, "_SLYNX_ROUND", False), XA_CARDINAL, 32,
                        PropModeReplace, (unsigned char *) &ring, 1);
    }
    if (app->im)
        w->ic = XCreateIC(app->im, XNInputStyle, XIMPreeditNothing | XIMStatusNothing, XNClientWindow, w->win,
                          XNFocusWindow, w->win, NULL);
    XSelectInput(app->dpy, w->win, event_mask(w));
    app->windows[app->n_windows++] = w;
    return w;
}

void sx_set_title(SxApp *app, Window win, const char *utf8)
{
    Xutf8SetWMProperties(app->dpy, win, utf8, utf8, NULL, 0, NULL, NULL, NULL);
    Atom u8 = XInternAtom(app->dpy, "UTF8_STRING", False);
    int len = (int) strlen(utf8);
    XChangeProperty(app->dpy, win, XInternAtom(app->dpy, "_NET_WM_NAME", False), u8, 8, PropModeReplace,
                    (const unsigned char *) utf8, len);
    XChangeProperty(app->dpy, win, XInternAtom(app->dpy, "_NET_WM_ICON_NAME", False), u8, 8, PropModeReplace,
                    (const unsigned char *) utf8, len);
}

void sx_title_of(Display *dpy, Window win, char *out, size_t n)
{
    out[0] = 0;
    XTextProperty tp = { 0 };
    if (!(XGetTextProperty(dpy, win, &tp, XInternAtom(dpy, "_NET_WM_NAME", False)) && tp.nitems)) {
        if (tp.value)
            XFree(tp.value);
        tp.value = NULL;
        if (!XGetWMName(dpy, win, &tp) || !tp.nitems) {
            if (tp.value)
                XFree(tp.value);
            return;
        }
    }
    /* STRING, COMPOUND_TEXT or UTF8_STRING: all come out as UTF-8 */
    char **list = NULL;
    int count = 0;
    if (Xutf8TextPropertyToTextList(dpy, &tp, &list, &count) >= Success && count > 0 && list) {
        snprintf(out, n, "%s", list[0]);
        XFreeStringList(list);
    } else {
        snprintf(out, n, "%.*s", (int) tp.nitems, (char *) tp.value);
    }
    XFree(tp.value);
}

/* a big program's first size: what its pages need, 1050 x 675 pt, at most 90 % of the monitor */
void sx_big_window(SxApp *app, double *w, double *h)
{
    int x, y, mw, mh;
    sx_pointer_monitor(app, &x, &y, &mw, &mh);
    *w = fmin(1050, sx_to_pt(app, mw * 0.9));
    *h = fmin(675, sx_to_pt(app, mh * 0.9));
}

static SxWindow *window_new(SxApp *app, const char *title, double width, double height, double min_w, double min_h,
                            SxPaint paint, SxLayout layout, void *data, int map)
{
    int pw = sx_pt(app, width), ph = sx_pt(app, height), least_w = sx_pt(app, min_w), least_h = sx_pt(app, min_h);
    int x, y, mw, mh;                   /* never larger than the monitor it opens on, its smallest size neither */
    sx_pointer_monitor(app, &x, &y, &mw, &mh);
    mw = mw * 95 / 100, mh = mh * 90 / 100;
    least_w = least_w > mw ? mw : least_w;
    least_h = least_h > mh ? mh : least_h;
    if (map) {
        pw = pw > mw ? mw : pw < least_w ? least_w : pw;
        ph = ph > mh ? mh : ph < least_h ? least_h : ph;
    }
    SxWindow *w = create(app, 0, 0, pw, ph, 0, paint, layout, data);
    if (!w)
        return NULL;
    sx_set_title(app, w->win, title);
    XSizeHints *hints = XAllocSizeHints();        /* the smallest size the window manager may give us */
    hints->flags = PMinSize;
    hints->min_width = least_w;
    hints->min_height = least_h;
    XSetWMNormalHints(app->dpy, w->win, hints);
    XFree(hints);
    XSetWMProtocols(app->dpy, w->win, &app->wm_delete, 1);
    if (layout)
        layout(w, data);
    if (map)
        XMapWindow(app->dpy, w->win);
    w->dirty = 1;
    return w;
}

/* a window of ours to the front, also when it was minimized: the window manager is asked
 * (_NET_ACTIVE_WINDOW, as the program: restored, focused, raised); without one it's mapped and raised */
void sx_window_present(SxWindow *w)
{
    if (!w)
        return;
    SxApp *a = w->app;
    XMapRaised(a->dpy, w->win);
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = w->win;
    e.xclient.message_type = XInternAtom(a->dpy, "_NET_ACTIVE_WINDOW", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = 1;            /* a program's own request */
    e.xclient.data.l[1] = CurrentTime;
    XSendEvent(a->dpy, a->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    XFlush(a->dpy);
}

SxWindow *sx_window_new(SxApp *app, const char *title, double width, double height, double min_w, double min_h,
                        SxPaint paint, SxLayout layout, void *data)
{
    return window_new(app, title, width, height, min_w, min_h, paint, layout, data, 1);
}

/* the same, not shown yet: for a window that must say what it is (a dock) before the window manager
 * first sees it; XMapWindow it after */
SxWindow *sx_window_new_hidden(SxApp *app, const char *title, double width, double height, double min_w, double min_h,
                               SxPaint paint, SxLayout layout, void *data)
{
    return window_new(app, title, width, height, min_w, min_h, paint, layout, data, 0);
}

/* ---- where a popup or a tooltip may be: the monitor it opens on, less a margin all round (the
 * theme's window border, at least 4 px), so nothing touches the screen's edge or runs past it, and
 * nothing lands across the seam of two monitors or in the dead corner of unequal ones ---- */
/* the monitor at (px, py), all of it (the nearest one when the point is on none; the whole screen
 * without RandR) */
static void uni_forget(SxWindow *w);
static void monitor_at(SxApp *app, int px, int py, int *x, int *y, int *w, int *h)
{
    *x = *y = 0;
    *w = DisplayWidth(app->dpy, app->screen);
    *h = DisplayHeight(app->dpy, app->screen);
    int ev, er, n = 0;
    if (XRRQueryExtension(app->dpy, &ev, &er)) {
        XRRMonitorInfo *m = XRRGetMonitors(app->dpy, app->root, True, &n);
        long best = LONG_MAX;               /* the one the point is on, else the nearest */
        for (int i = 0; m && i < n; i++) {
            long dx = px < m[i].x ? m[i].x - px : px >= m[i].x + m[i].width ? px - (m[i].x + m[i].width - 1) : 0;
            long dy = py < m[i].y ? m[i].y - py : py >= m[i].y + m[i].height ? py - (m[i].y + m[i].height - 1) : 0;
            if (dx * dx + dy * dy < best) {
                best = dx * dx + dy * dy;
                *x = m[i].x, *y = m[i].y, *w = m[i].width, *h = m[i].height;
            }
        }
        if (m)
            XRRFreeMonitors(m);
    }
}

/* the monitor under the pointer, all of it: where slynx-wm opens a new window, so what a program
 * opens is sized for that one monitor, not for all of them together */
void sx_pointer_monitor(SxApp *app, int *x, int *y, int *w, int *h)
{
    Window r, ch;
    int px = 0, py = 0, wx, wy;
    unsigned mask;
    if (!XQueryPointer(app->dpy, app->root, &r, &ch, &px, &py, &wx, &wy, &mask))
        px = py = 0;
    monitor_at(app, px, py, x, y, w, h);
}

void sx_screen_area(SxApp *app, int px, int py, int *x, int *y, int *w, int *h)
{
    monitor_at(app, px, py, x, y, w, h);
    int g = sx_line_px(app, app->theme.border_width), least = sx_pt(app, 3);
    if (g < least)
        g = least;
    *x += g, *y += g, *w -= 2 * g, *h -= 2 * g;
}

void sx_main_monitor(SxApp *app, int *x, int *y, int *w, int *h)
{
    *x = *y = 0;
    *w = DisplayWidth(app->dpy, app->screen);
    *h = DisplayHeight(app->dpy, app->screen);
    int ev, er, n = 0;
    if (!XRRQueryExtension(app->dpy, &ev, &er))
        return;
    XRRMonitorInfo *m = XRRGetMonitors(app->dpy, app->root, True, &n);
    for (int i = 0; m && i < n; i++)
        if (m[i].width > 0 && m[i].height > 0 && (m[i].primary || i == 0)) {
            *x = m[i].x, *y = m[i].y, *w = m[i].width, *h = m[i].height;
            if (m[i].primary)
                break;
        }
    if (m)
        XRRFreeMonitors(m);
}

/* x, y moved so that a width × height box at it lies in that area (at its left / top if too big) */
void sx_fit_on_screen(SxApp *app, int px, int py, int *x, int *y, int width, int height)
{
    int ax, ay, aw, ah;
    sx_screen_area(app, px, py, &ax, &ay, &aw, &ah);
    if (*x + width > ax + aw)
        *x = ax + aw - width;
    if (*y + height > ay + ah)
        *y = ay + ah - height;
    if (*x < ax)
        *x = ax;
    if (*y < ay)
        *y = ay;
}

SxWindow *sx_popup_new(SxApp *app, int x, int y, int width, int height, SxPaint paint, SxLayout layout,
                       void *data)
{
    if (width < DisplayWidth(app->dpy, app->screen) || height < DisplayHeight(app->dpy, app->screen))
        sx_fit_on_screen(app, x, y, &x, &y, width, height); /* on its monitor, off the edge; the lock covers all of it */
    SxWindow *w = create(app, x, y, width, height, SX_POPUP_LIST, paint, layout, data);
    if (!w)
        return NULL;
    if (layout)
        layout(w, data);
    XMapRaised(app->dpy, w->win);
    w->dirty = 1;
    return w;
}

SxWindow *sx_bubble_new(SxApp *app, int x, int y, int width, int height, SxPaint paint, SxLayout layout,
                        void *data)
{
    SxWindow *w = create(app, x, y, width, height, SX_POPUP_BUBBLE, paint, layout, data);
    if (!w)
        return NULL;
    if (layout)
        layout(w, data);
    XMapRaised(app->dpy, w->win);
    w->dirty = 1;
    return w;
}

void sx_window_move(SxWindow *w, int x, int y, int width, int height)
{
    XMoveResizeWindow(w->app->dpy, w->win, x, y, (unsigned) width, (unsigned) height);
}

/* Without it a program ran on while one of its other windows was open, with the main window's
 * widgets freed: millerSX's folder watcher crashed into them (Checksums open, main window closed). */
void sx_window_main(SxWindow *w)
{
    w->app->main_win = w;
}

void sx_window_destroy(SxWindow *w)
{
    SxApp *app = w->app;
    if (w == app->main_win) {
        app->main_win = NULL;
        app->quit = 1;                  /* nothing of ours runs after this: no timer, no watch */
    }
    for (int i = 0; i < app->n_windows; i++)
        if (app->windows[i]->asks_over == w)
            app->windows[i]->asks_over = NULL;
    sx_drop_forget(w);
    uni_forget(w);
    if (w->on_destroy)
        w->on_destroy(w, w->data);
    for (int i = 0; i < w->n_widgets; i++) {
        SxWidget *wd = w->widgets[i];
        sx_tip_forget(wd);              /* its tooltip goes with it (tip.c) */
        if (wd->cls->destroy)
            wd->cls->destroy(wd);
        free(wd);
    }
    if (w->popup == SX_POPUP_LIST || w->popup == SX_POPUP_MENU) {
        XUngrabPointer(app->dpy, CurrentTime);
        XUngrabKeyboard(app->dpy, CurrentTime);
    }
    for (int i = 0; i < w->n_scrolls; i++)
        free(w->scrolls[i]);
    sx_canvas_free(&w->canvas);
    if (w->ic)
        XDestroyIC(w->ic);
    XDestroyWindow(app->dpy, w->win);
    int was_grabbing = w->popup == SX_POPUP_LIST || w->popup == SX_POPUP_MENU;
    for (int i = 0; i < app->n_windows; i++)
        if (app->windows[i] == w) {
            memmove(&app->windows[i], &app->windows[i + 1], (app->n_windows - i - 1) * sizeof app->windows[0]);
            app->n_windows--;
            break;
        }
    /* grabs are the program's, not a window's: a menu closing after it opened something (Colour…
     * → the colour chooser) let go of that one's too, and its keys went to the window behind.
     * Another list or menu still open takes them back */
    for (int i = app->n_windows - 1; was_grabbing && i >= 0; i--) {
        SxWindow *o = app->windows[i];
        if (o->popup != SX_POPUP_LIST && o->popup != SX_POPUP_MENU)
            continue;
        XGrabPointer(app->dpy, o->win, o->popup == SX_POPUP_MENU, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                     GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
        XGrabKeyboard(app->dpy, o->win, False, GrabModeAsync, GrabModeAsync, CurrentTime);
        break;
    }
    free(w->widgets);
    free(w);
}

unsigned long long sx_window_typed(SxWindow *w)
{
    unsigned long long h = 1469598103934665603ull;  /* FNV-1a */
    for (int i = 0; i < w->n_widgets; i++) {
        SxWidget *wd = w->widgets[i];
        const char *k = wd->cls->name ? wd->cls->name : "", *t = "";
        char num[32];
        if (!strcmp(k, "entry")) {
            t = sx_entry_get(wd);
        } else if (!strcmp(k, "text")) {
            t = sx_textbox_get(wd);
        } else if (!strcmp(k, "dropdown") || !strcmp(k, "check")) {
            snprintf(num, sizeof num, "%d", *k == 'd' ? sx_dropdown_get(wd) : sx_check_get(wd));
            t = num;
        } else {
            continue;
        }
        for (const char *p = t ? t : ""; *p; p++)
            h = (h ^ (unsigned char) *p) * 1099511628211ull;
        h = (h ^ 0xff) * 1099511628211ull;      /* the next field */
    }
    return h;
}

/* the main window closes, and the program with it: each other window that minds being closed is asked, as if its
 * × had been clicked. 1: one stays (it asks, or it isn't done yet), now in front */
static int others_stay(SxWindow *w)
{
    SxApp *app = w->app;
    for (int i = app->n_windows - 1; i >= 0; i--) {
        if (i >= app->n_windows)
            continue;
        SxWindow *o = app->windows[i], *q = NULL;
        if (o == w || o->closing || !o->on_close)
            continue;
        for (int round = 0; round < 2 && !q; round++) {     /* its question is open already: not asked twice */
            for (int k = 0; k < app->n_windows; k++)
                if (app->windows[k]->asks_over == o && !app->windows[k]->closing)
                    q = app->windows[k];
            if (!q && !round)
                o->on_close(o, o->data);
            if (o->closing)
                break;
        }
        if (o->closing)
            continue;
        sx_window_present(q ? q : o);
        return 1;
    }
    return 0;
}

static struct {
    SxWidget *wd;
    int top, bottom;
    int x, y;
    int timer;
} DRAG_REP;

static void drag_rep_stop(SxWidget *wd)
{
    if (!DRAG_REP.wd || (wd && DRAG_REP.wd != wd))
        return;
    if (DRAG_REP.timer && DRAG_REP.wd->win && DRAG_REP.wd->win->app)
        sx_after_cancel(DRAG_REP.wd->win->app, DRAG_REP.timer);
    memset(&DRAG_REP, 0, sizeof DRAG_REP);
}

static void drag_rep_tick(SxApp *app, void *data)
{
    (void) data;
    DRAG_REP.timer = 0;
    SxWidget *wd = DRAG_REP.wd;
    if (!wd || !wd->win || wd->win->closing || wd->win->grab != wd || !wd->cls->drag) {
        drag_rep_stop(NULL);
        return;
    }
    SxWindow *w = wd->win;
    Window r, ch;
    int rx, ry, wx = 0, wy = 0;
    unsigned mask = 0;
    if (!XQueryPointer(app->dpy, w->win, &r, &ch, &rx, &ry, &wx, &wy, &mask) || !(mask & Button1Mask)) {
        drag_rep_stop(NULL);
        w->grab = NULL;
        wd->pressed = 0;
        if (wd->cls->release)
            wd->cls->release(wd, wx - wd->x, wy - wd->y, 0);
        w->dirty = 1;
        return;
    }
    DRAG_REP.x = wx - wd->x;
    DRAG_REP.y = wy - wd->y;
    if (DRAG_REP.y < DRAG_REP.top || DRAG_REP.y >= DRAG_REP.bottom) {
        wd->cls->drag(wd, DRAG_REP.x, DRAG_REP.y);
        if (DRAG_REP.wd == wd && wd->win == w && !w->closing && w->grab == wd && !DRAG_REP.timer)
            DRAG_REP.timer = sx_after(app, 50, drag_rep_tick, NULL);
    }
}

void sx_drag_repeat(SxWidget *wd, int top, int bottom)
{
    if (!wd || !wd->win || wd->win->closing || wd->win->grab != wd || !wd->cls->drag)
        return;
    if (DRAG_REP.wd && DRAG_REP.wd != wd)
        drag_rep_stop(NULL);
    DRAG_REP.wd = wd;
    DRAG_REP.top = top;
    DRAG_REP.bottom = bottom;
    SxWindow *w = wd->win;
    Window r, ch;
    int rx, ry, wx = 0, wy = 0;
    unsigned mask = 0;
    if (XQueryPointer(w->app->dpy, w->win, &r, &ch, &rx, &ry, &wx, &wy, &mask) && (mask & Button1Mask)) {
        DRAG_REP.x = wx - wd->x;
        DRAG_REP.y = wy - wd->y;
        if ((DRAG_REP.y < top || DRAG_REP.y >= bottom) && !DRAG_REP.timer)
            DRAG_REP.timer = sx_after(w->app, 50, drag_rep_tick, NULL);
    }
}

void sx_drag_repeat_stop(SxWidget *wd)
{
    drag_rep_stop(wd);
}

void sx_window_close(SxWindow *w)
{
    if (w == w->app->main_win && !w->closing && others_stay(w))
        return;
    if (DRAG_REP.wd && DRAG_REP.wd->win == w)
        drag_rep_stop(NULL);
    w->closing = 1;
}

void sx_window_redraw(SxWindow *w)
{
    w->dirty = 1;
}

void sx_window_relayout(SxWindow *w)
{
    if (w->layout)
        w->layout(w, w->data);
    w->dirty = 1;
}

void sx_window_add(SxWindow *w, SxWidget *wd)
{
    wd->win = w;
    if (w->n_widgets == w->cap_widgets) {   /* full: twice as many (it was 512 fixed) */
        int nc = w->cap_widgets ? 2 * w->cap_widgets : 256;
        SxWidget **nw = realloc(w->widgets, sizeof *nw * (size_t) nc);
        if (!nw) {                          /* no memory: not shown at all, rather than somewhere wrong */
            wd->visible = 0;
            return;
        }
        w->widgets = nw;
        w->cap_widgets = nc;
    }
    w->widgets[w->n_widgets++] = wd;
    w->dirty = 1;
}

/* f is a window inside one of ours that isn't ours (an embedded program's) */
static int has_embedded(SxApp *app, Window f)
{
    if (!f || f == PointerRoot)
        return 0;
    for (int i = 0; i < app->n_windows; i++)
        if (app->windows[i]->win == f)
            return 0;                   /* ours */
    Window r, parent = f, *kids;
    unsigned n;
    for (int depth = 0; depth < 8 && parent && parent != app->root; depth++) {
        if (!XQueryTree(app->dpy, parent, &r, &parent, &kids, &n))
            return 0;
        if (kids)
            XFree(kids);
        for (int i = 0; i < app->n_windows; i++)
            if (app->windows[i]->win == parent)
                return 1;
    }
    return 0;
}

static void focus_on(SxWindow *w, SxWidget *wd, int show)
{
    if (w->focus == wd)
        return;
    if (w->focus)
        w->focus->focus = 0;
    w->focus = wd;
    if (wd)
        wd->focus = 1;
    if (show && wd && wd->scroll)
        sx_scroll_show(wd->scroll, wd);     /* the keyboard went somewhere you can't see: go there */
    w->dirty = 1;
    if (w->on_focus)
        w->on_focus(w, wd, w->data);
}

void sx_window_focus(SxWindow *w, SxWidget *wd)
{
    focus_on(w, wd, 1);
}

/* A page that is replaced takes its widgets with it. */
void sx_widget_destroy(SxWidget *wd)
{
    SxWindow *w = wd->win;
    drag_rep_stop(wd);
    sx_tip_forget(wd);
    if (w) {
        for (int i = 0; i < w->n_widgets; i++)
            if (w->widgets[i] == wd) {
                memmove(&w->widgets[i], &w->widgets[i + 1], (w->n_widgets - i - 1) * sizeof w->widgets[0]);
                w->n_widgets--;
                break;
            }
        if (w->hover == wd)
            w->hover = NULL;
        if (w->grab == wd)
            w->grab = NULL;
        if (w->focus == wd)
            w->focus = NULL;
        w->dirty = 1;
    }
    if (wd->cls->destroy)
        wd->cls->destroy(wd);
    free(wd->tip);
    free(wd);
}

static int in_region(SxScroll *s, int x, int y)
{
    return x >= s->x && y >= s->y && x < s->x + s->w && y < s->y + s->h;
}

static SxScroll *region_at(SxWindow *w, int x, int y)
{
    for (int i = 0; i < w->n_scrolls; i++)
        if (in_region(w->scrolls[i], x, y))
            return w->scrolls[i];
    return NULL;
}

/* how far one wheel click scrolls: three rows */
static int wheel_step(SxWindow *w)
{
    return 3 * sx_control_height(w->app);
}

/* the next (or previous) widget that takes the keyboard */
static void focus_step(SxWindow *w, int dir)
{
    int n = w->n_widgets, start = -1;
    for (int i = 0; i < n; i++)
        if (w->widgets[i] == w->focus)
            start = i;
    for (int k = 1; k <= n; k++) {
        int i = ((start + dir * k) % n + n) % n;
        SxWidget *wd = w->widgets[i];
        if (wd->focusable && wd->visible && !wd->disabled) {
            sx_window_focus(w, wd);
            return;
        }
    }
}

static SxWidget *widget_at(SxWindow *w, int x, int y)
{
    for (int i = w->n_widgets - 1; i >= 0; i--) {
        SxWidget *wd = w->widgets[i];
        if (wd->visible && x >= wd->x && y >= wd->y && x < wd->x + wd->w && y < wd->y + wd->h &&
            (!wd->scroll || in_region(wd->scroll, x, y)))
            return wd;
    }
    return NULL;
}

static void set_hover(SxWindow *w, SxWidget *wd)
{
    if (w->hover == wd)
        return;
    if (w->hover)
        w->hover->hover = 0;
    w->hover = wd && !wd->disabled ? wd : NULL;
    if (w->hover)
        w->hover->hover = 1;
    w->dirty = 1;
}

/* ---- a character by its number: Ctrl+Shift+U, the number in hex, Space or Enter (b0: °), as GTK and IBus do
 * it. Some keyboards write their special characters that way by themselves (QMK). Escape ends it, so does
 * any other key, which then does what it always does. A bubble at the field shows what is typed so far. Not in
 * a password field ---- */
static struct {
    SxWindow *w, *bubble;               /* w: the window it goes on in; NULL: none */
    SxWidget *wd;
    char hex[9];
} UNI;

static void uni_end(void)
{
    if (UNI.bubble) {
        XUnmapWindow(UNI.bubble->app->dpy, UNI.bubble->win);    /* gone at once; freed after this event */
        sx_window_close(UNI.bubble);
    }
    memset(&UNI, 0, sizeof UNI);
}

static void uni_forget(SxWindow *w)     /* w goes */
{
    if (UNI.bubble == w)
        UNI.bubble = NULL;
    if (UNI.w == w)
        uni_end();
}

static void uni_paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxApp *a = w->app;
    char t[16];
    snprintf(t, sizeof t, "U+%s", UNI.hex);
    int line = sx_pt(a, 0.75);
    sx_rrect_border(c, &a->theme.sidebar, &a->theme.accent, 0, 0, w->w, w->h, sx_line_px(a, a->theme.radius), line > 0 ? line : 1);
    sx_text(c, a->font, &a->theme.fg, sx_pt(a, 4.5), (w->h - sx_font_height(a->font)) / 2, t);
}

static void uni_begin(SxWindow *w)
{
    SxApp *a = w->app;
    uni_end();
    UNI.w = w, UNI.wd = w->focus;
    int bh = sx_font_height(a->font) + 2 * sx_pt(a, 3), bw = sx_text_width(a, a->font, "U+00000000") + 2 * sx_pt(a, 4.5);
    int x = w->focus->x, y = w->focus->y + w->focus->h + sx_pt(a, 2), rx, ry;
    if (y + bh > w->h)                  /* a big one down to the window's edge: inside it */
        y = w->focus->y + w->focus->h - bh - sx_pt(a, 4), x += sx_pt(a, 4);
    Window ch;
    XTranslateCoordinates(a->dpy, w->win, a->root, x, y, &rx, &ry, &ch);
    UNI.bubble = sx_bubble_new(a, rx, ry, bw, bh, uni_paint, NULL, NULL);
}

/* 1: the key was part of it */
static int uni_key(SxWindow *w, XKeyEvent *ev, KeySym ks)
{
    int ctrl = (ev->state & ControlMask) != 0, shift = (ev->state & ShiftMask) != 0;
    if ((ks == XK_u || ks == XK_U) && ctrl && shift && !(ev->state & (Mod1Mask | Mod4Mask))) {
        if (!w->focus || w->focus->disabled || !w->focus->cls->types || !w->focus->cls->types(w->focus))
            return 0;
        uni_begin(w);
        return 1;
    }
    if (UNI.w != w)
        return 0;
    if (IsModifierKey(ks))
        return 1;
    if (w->focus != UNI.wd) {           /* the keyboard went elsewhere meanwhile */
        uni_end();
        return 0;
    }
    KeySym plain = XLookupKeysym(ev, 0);    /* Ctrl and Shift may still be held */
    int d = ks >= XK_KP_0 && ks <= XK_KP_9 ? (int) (ks - XK_KP_0) + '0' : ks < 0x80 && isxdigit((int) ks) ? (int) ks
          : plain < 0x80 && isxdigit((int) plain) ? (int) plain : 0;
    size_t n = strlen(UNI.hex);
    if (d) {
        if (n + 1 < sizeof UNI.hex)
            UNI.hex[n] = (char) tolower(d);
    } else if (ks == XK_BackSpace && n) {
        UNI.hex[n - 1] = 0;
    } else if (ks == XK_space || ks == XK_Return || ks == XK_KP_Enter) {
        unsigned long u = strtoul(UNI.hex, NULL, 16);
        SxWidget *wd = UNI.wd;
        char out[5] = "";
        uni_end();
        if (u >= 0x20 && u != 0x7f && !(u >= 0x80 && u < 0xa0) && !(u >= 0xd800 && u < 0xe000) && u < 0x110000) {
            if (u < 0x80)
                out[0] = (char) u;
            else if (u < 0x800)
                out[0] = (char) (0xc0 | u >> 6), out[1] = (char) (0x80 | (u & 63));
            else if (u < 0x10000)
                out[0] = (char) (0xe0 | u >> 12), out[1] = (char) (0x80 | (u >> 6 & 63)), out[2] = (char) (0x80 | (u & 63));
            else
                out[0] = (char) (0xf0 | u >> 18), out[1] = (char) (0x80 | (u >> 12 & 63)),
                out[2] = (char) (0x80 | (u >> 6 & 63)), out[3] = (char) (0x80 | (u & 63));
            wd->cls->key(wd, NoSymbol, out, 0);
        }
        return 1;                       /* (no such character: nothing) */
    } else {
        uni_end();
        return ks == XK_Escape;
    }
    if (UNI.bubble)
        sx_window_redraw(UNI.bubble);
    return 1;
}

/* an atom among a window's property's (_NET_WM_STATE's fullscreen); -1: it has no such property */
static int has_atom(SxWindow *w, const char *prop, const char *atom)
{
    Display *d = w->app->dpy;
    Atom type, want = XInternAtom(d, atom, False);
    int fmt, hit = 0;
    unsigned long n = 0, left;
    unsigned char *data = NULL;
    if (XGetWindowProperty(d, w->win, XInternAtom(d, prop, False), 0, 32, False, XA_ATOM, &type, &fmt, &n, &left,
                           &data) != Success || type != XA_ATOM) {
        if (data)
            XFree(data);
        return -1;
    }
    for (unsigned long i = 0; i < n; i++)
        hit |= ((Atom *) data)[i] == want;
    if (data)
        XFree(data);
    return hit;
}

int sx_window_is_full(SxWindow *w)
{
    return has_atom(w, "_NET_WM_STATE", "_NET_WM_STATE_FULLSCREEN") > 0;
}

/* asked of the window manager, whichever it is (EWMH) */
void sx_window_full(SxWindow *w, int on)
{
    Display *d = w->app->dpy;
    XEvent e = { 0 };
    e.xclient.type = ClientMessage;
    e.xclient.window = w->win;
    e.xclient.message_type = XInternAtom(d, "_NET_WM_STATE", False);
    e.xclient.format = 32;
    e.xclient.data.l[0] = on < 0 ? 2 : on;      /* remove, add, the other */
    e.xclient.data.l[1] = (long) XInternAtom(d, "_NET_WM_STATE_FULLSCREEN", False);
    e.xclient.data.l[3] = 1;
    XSendEvent(d, w->app->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &e);
    XFlush(d);
}

/* a program's window: no popup, bar or dialog, and its size may change */
static int may_be_full(SxWindow *w)
{
    Display *d = w->app->dpy;
    Window over = None;
    XSizeHints h = { 0 };
    long got;
    if (w->popup || w->asks_over || (XGetTransientForHint(d, w->win, &over) && over != None) ||
        !has_atom(w, "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_NORMAL"))
        return 0;
    return !(XGetWMNormalHints(d, w->win, &h, &got) && h.flags & PMaxSize && h.flags & PMinSize &&
             h.max_width == h.min_width && h.max_height == h.min_height);
}

static void key(SxWindow *w, XKeyEvent *ev)
{
    char text[64] = "";
    KeySym ks = NoSymbol;
    int len;
    if (w->ic) {
        /* the input method turns keys into text: a dead key + a gives ä, compose too */
        Status st;
        len = Xutf8LookupString(w->ic, ev, text, sizeof text - 1, &ks, &st);
        if (st == XLookupKeySym || st == XLookupNone)
            len = 0;
        if (st == XLookupChars || st == XLookupNone)
            ks = NoSymbol;
    } else {
        len = XLookupString(ev, text, sizeof text - 1, &ks, NULL);     /* no input method: Latin-1 */
        if (len > 0) {
            char *u = sx_latin1_to_utf8(text, (size_t) len);
            if (u) {
                snprintf(text, sizeof text, "%s", u);
                len = (int) strlen(text);
                free(u);
            }
        }
    }
    text[len > 0 ? len : 0] = 0;
    if (uni_key(w, ev, ks))
        return;
    if (w->on_key && w->on_key(w, ks, ev->state, w->data))
        return;
    if (ks == XK_Escape && w->popup == SX_POPUP_LIST) {
        sx_window_close(w);
        return;
    }
    if (w->focus && w->focus->cls->key && !w->focus->disabled &&
        w->focus->cls->key(w->focus, ks, text, ev->state))
        return;
    if (ks == XK_F11 && !(ev->state & (ControlMask | Mod1Mask | Mod4Mask | ShiftMask)) && may_be_full(w))
        sx_window_full(w, -1);
    else if (ks == XK_Escape && !w->popup && sx_window_is_full(w))
        sx_window_full(w, 0);
    else if (ks == XK_Tab || ks == XK_ISO_Left_Tab)
        focus_step(w, ks == XK_ISO_Left_Tab || (ev->state & ShiftMask) ? -1 : 1);
    else if ((ks == XK_Page_Up || ks == XK_Page_Down) && w->n_scrolls) {
        /* the region the keyboard is in, else the first one */
        SxScroll *s = w->focus && w->focus->scroll ? w->focus->scroll : w->scrolls[0];
        int page = s->h - sx_control_height(w->app);
        sx_scroll_to(s, s->offset + (ks == XK_Page_Down ? page : -page));
    } else if ((ks == XK_Up || ks == XK_Down) && w->n_scrolls && !(ev->state & (ControlMask | Mod1Mask | ShiftMask))) {
        SxScroll *s = w->focus && w->focus->scroll ? w->focus->scroll : w->scrolls[0];
        int line = sx_control_height(w->app);       /* what has the keyboard doesn't need them: a line on */
        sx_scroll_to(s, s->offset + (ks == XK_Down ? line : -line));
    }
}

void sx_window_event(SxWindow *w, XEvent *ev)
{
    SxApp *app = w->app;
    if (sx_drop_event(w, ev))           /* a file manager drops files on us */
        return;
    switch (ev->type) {
    case Expose:
        if (ev->xexpose.count == 0)
            w->dirty = 1;
        break;
    case MapNotify:
        if (w->popup == SX_POPUP_LIST || w->popup == SX_POPUP_MENU) {
            /* A list: everything comes to it, a click elsewhere closes it. A menu: its submenus
             * get their own events (owner_events), anything outside comes here. The mouse may
             * still be held by whoever started us (a right-click), so try for a moment. */
            Bool owner = w->popup == SX_POPUP_MENU;
            for (int i = 0; i < 50; i++) {
                if (XGrabPointer(app->dpy, w->win, owner, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                                 GrabModeAsync, GrabModeAsync, None, None, CurrentTime) == GrabSuccess)
                    break;
                usleep(10000);
            }
            for (int i = 0; i < 50; i++) {
                /* the keys all to us (owner_events False): with True, X would go on sending them to
                 * the window that has the focus (the program's), and Escape, the arrows, Enter
                 * would never reach the menu; the first menu passes them to its open submenu */
                if (XGrabKeyboard(app->dpy, w->win, False, GrabModeAsync, GrabModeAsync, CurrentTime) ==
                    GrabSuccess)
                    break;
                usleep(10000);
            }
        }
        break;
    case ConfigureNotify:
        if (ev->xconfigure.width != w->w || ev->xconfigure.height != w->h) {
            w->w = ev->xconfigure.width;
            w->h = ev->xconfigure.height;
            sx_window_relayout(w);
        }
        break;
    case MotionNotify: {
        int x = ev->xmotion.x, y = ev->xmotion.y;
        if (app->finger && sx_touch_motion(w, &ev->xmotion))   /* a swipe, or a held finger (touch.c) */
            break;
        /* a press whose release never came here (the window was minimized, switched away from or
         * covered before the button went up): no button is down any more, so it's over */
        if ((w->grab || w->bar_drag) && !(ev->xmotion.state & (Button1Mask | Button2Mask | Button3Mask))) {
            w->bar_drag = NULL;
            if (w->grab) {
                SxWidget *wd = w->grab;
                drag_rep_stop(wd);
                w->grab = NULL;
                wd->pressed = 0;
                if (wd->cls->release)
                    wd->cls->release(wd, x - wd->x, y - wd->y, 0);
                w->dirty = 1;
            }
        }
        if (w->bar_drag) {
            SxScroll *s = w->bar_drag;
            int bx, by, bw, bh;
            if (sx_scroll_bar(s, &bx, &by, &bw, &bh)) {
                int track = s->h - 2 * sx_pt(w->app, 1.5) - bh, range = s->content - s->h;
                if (track > 0)
                    sx_scroll_to(s, w->bar_offset + (int) ((long) (y - w->bar_from) * range / track));
            }
            break;
        }
        if (w->grab) {
            int wx = x - w->grab->x, wy = y - w->grab->y;
            if (w->grab->cls->drag)
                w->grab->cls->drag(w->grab, wx, wy);
            if (w->grab && DRAG_REP.wd == w->grab) {
                DRAG_REP.x = wx;
                DRAG_REP.y = wy;
                int out = wy < DRAG_REP.top || wy >= DRAG_REP.bottom;
                if (out && !DRAG_REP.timer)
                    DRAG_REP.timer = sx_after(app, 50, drag_rep_tick, NULL);
                else if (!out && DRAG_REP.timer) {
                    sx_after_cancel(app, DRAG_REP.timer);
                    DRAG_REP.timer = 0;
                }
            }
        } else {
            SxWidget *wd = widget_at(w, x, y);
            set_hover(w, wd);
            if (wd && wd->cls->motion && !wd->disabled)
                wd->cls->motion(wd, x - wd->x, y - wd->y);
            if (wd && wd->tip)              /* its tooltip (sx_widget_tip) */
                sx_tip(wd, wd->x, wd->y, wd->w, wd->h, wd->tip);
        }
        break;
    }
    case LeaveNotify:
        if (!w->grab)
            set_hover(w, NULL);
        break;
    case ButtonPress: {
        int x = ev->xbutton.x, y = ev->xbutton.y;
        if (UNI.w == w)
            uni_end();
        if (!w->popup) {
            /* one window inside another (slynxedit's terminal): the keys go where the click was. X gives
             * them to the focus window, which the window manager only sets for the outer one */
            Window f;
            int rev;
            XGetInputFocus(app->dpy, &f, &rev);
            if (f != w->win && (app->embed || has_embedded(app, f)))
                XSetInputFocus(app->dpy, w->win, RevertToParent, ev->xbutton.time);
        }
        if (!w->popup || w->popup == SX_POPUP_BUBBLE) {
            /* a menu is open: its grab lets the program's own windows have their clicks (so its
             * submenus get theirs), so it never hears this one. A click into one of our windows
             * closes it, and does nothing else (as everywhere) */
            int closed = 0;
            for (int i = app->n_windows - 1; i >= 0; i--) {
                SxWindow *m = app->windows[i];
                if (m != w && m->popup == SX_POPUP_MENU && m->on_outside) {
                    m->on_outside(m, m->data);
                    closed = 1;
                    break;
                }
            }
            if (closed)
                break;
        }
        if (w->popup && (x < 0 || y < 0 || x >= w->w || y >= w->h)) {
            if (w->on_outside)
                w->on_outside(w, w->data);
            else
                sx_window_close(w);
            break;
        }
        if (w->keyboard) {          /* the mouse is back: the focus ring goes quiet */
            w->keyboard = 0;
            w->dirty = 1;
        }
        SxWidget *wd = widget_at(w, x, y);
        SxScroll *region = w->popup ? NULL : region_at(w, x, y);
        unsigned b = ev->xbutton.button;
        if (app->finger && b == Button1 && !w->popup && !app->replay) {
            /* a finger on something a swipe scrolls (a list, text, a page) is held back until it is
             * clear whether it taps, swipes or holds (touch.c); not on a scroll bar or on something
             * the finger drags itself (a slider) */
            int bx0, by0, bw0, bh0;
            int on_bar = region && sx_scroll_bar(region, &bx0, &by0, &bw0, &bh0) && x >= bx0 - sx_pt(w->app, 3);
            int swipes = wd && !wd->disabled ? (wd->cls->swipe || (region && !wd->cls->drag)) : region != NULL;
            if (swipes && !on_bar) {
                sx_touch_hold(w, &ev->xbutton);
                break;
            }
        }
        if ((b == Button4 || b == Button5) && wd && wd->cls->scroll &&
            wd->cls->scroll(wd, x - wd->x, y - wd->y, b == Button4 ? -1 : 1)) {
            sx_widget_redraw(wd);           /* a list scrolling inside itself took it */
            break;
        }
        if (region && (b == Button4 || b == Button5) && !(wd && wd->focus && wd->cls->wheel)) {
            /* the wheel scrolls the page; a widget only gets it once it was clicked (a slider) */
            sx_scroll_to(region, region->offset + (b == Button5 ? wheel_step(w) : -wheel_step(w)));
            break;
        }
        int bx, by, bw, bh;
        if (region && b == Button1 && sx_scroll_bar(region, &bx, &by, &bw, &bh) && x >= bx - sx_pt(w->app, 3)) {
            if (y < by || y >= by + bh)     /* on the track: jump there, then drag from it */
                sx_scroll_to(region, region->offset + (y < by ? -region->h : region->h));
            w->bar_drag = region;
            w->bar_from = y;
            w->bar_offset = region->offset;
            break;
        }
        if (!wd || wd->disabled)
            break;
        if (ev->xbutton.button <= 3) {
            w->grab = wd;
            wd->pressed = 1;
            /* the page stays where it is: what you click you see, and scrolled under the mouse the
             * click would land on another row of a list that's only partly on it */
            if (wd->focusable)
                focus_on(w, wd, 0);
        }
        w->last_click = ev->xbutton.time;      /* before: a widget may compare it with the last one */
        if (wd->cls->press)
            wd->cls->press(wd, x - wd->x, y - wd->y, ev->xbutton.button);
        w->dirty = 1;
        if (app->finger && w->grab == wd)       /* held still a moment, it becomes a right-click */
            sx_touch_arm(w, &ev->xbutton);
        break;
    }
    case ButtonRelease:
        if (app->finger && sx_touch_released(w, &ev->xbutton))   /* a swipe, a long-press … (touch.c) */
            break;
        if (w->bar_drag && ev->xbutton.button == Button1) {
            w->bar_drag = NULL;
            break;
        }
        if (w->grab && ev->xbutton.button <= 3) {
            SxWidget *wd = w->grab;
            int x = ev->xbutton.x - wd->x, y = ev->xbutton.y - wd->y;
            int inside = x >= 0 && y >= 0 && x < wd->w && y < wd->h;
            drag_rep_stop(wd);
            w->grab = NULL;
            wd->pressed = 0;
            if (wd->cls->release)
                wd->cls->release(wd, x, y, inside);
            set_hover(w, widget_at(w, ev->xbutton.x, ev->xbutton.y));
            w->dirty = 1;
        } else if ((w->popup == SX_POPUP_MENU || w->popup == SX_POPUP_SUBMENU) && ev->xbutton.button <= 3) {
            /* pressed in one menu, let go in its submenu (or back): the one under the mouse has it */
            for (int i = 0; i < app->n_windows; i++) {
                SxWindow *m = app->windows[i];
                if (m == w || !m->grab || (m->popup != SX_POPUP_MENU && m->popup != SX_POPUP_SUBMENU))
                    continue;
                m->grab->pressed = 0;
                m->grab = NULL;
                SxWidget *wd = widget_at(w, ev->xbutton.x, ev->xbutton.y);
                if (wd && wd->cls->release)
                    wd->cls->release(wd, ev->xbutton.x - wd->x, ev->xbutton.y - wd->y, 1);
                break;
            }
        }
        break;
    case KeyPress:
        if (!w->keyboard) {
            w->keyboard = 1;
            w->dirty = 1;
        }
        key(w, &ev->xkey);
        break;
    case FocusIn:
        if (w->ic)
            XSetICFocus(w->ic);
        if (w->on_xevent)
            w->on_xevent(w, ev, w->data);
        break;
    case FocusOut:
        if (UNI.w == w && ev->xfocus.mode == NotifyNormal)
            uni_end();
        if (w->ic)
            XUnsetICFocus(w->ic);
        if (w->on_xevent)
            w->on_xevent(w, ev, w->data);
        break;
    case ClientMessage:
        if ((Atom) ev->xclient.data.l[0] == app->wm_delete) {
            if (w->on_close)
                w->on_close(w, w->data);
            else
                sx_window_close(w);
        } else if (w->on_xevent) {          /* the program's own messages (to itself, too) */
            w->on_xevent(w, ev, w->data);
        }
        break;
    default:
        if (w->on_xevent)               /* the clipboard and other things a program handles itself */
            w->on_xevent(w, ev, w->data);
        break;
    }
}

/* paint it if something changed: the background first, then every widget, then show it */
void sx_window_flush(SxWindow *w)
{
    if (!w->dirty || w->closing)
        return;
    w->dirty = 0;
    SxApp *app = w->app;
    sx_canvas_resize(&w->canvas, app, w->win, w->w, w->h);
    sx_fill(&w->canvas, &app->theme.bg, 0, 0, w->w, w->h);
    if (w->paint)
        w->paint(w, &w->canvas, w->data);
    for (int i = 0; i < w->n_widgets; i++) {
        SxWidget *wd = w->widgets[i];
        if (wd->visible && wd->cls->paint && !wd->scroll && !wd->above)
            wd->cls->paint(wd, &w->canvas);
    }
    /* each scroll region: only what shows, cut at its edges, then its bar */
    for (int r = 0; r < w->n_scrolls; r++) {
        SxScroll *s = w->scrolls[r];
        sx_canvas_clip(&w->canvas, s->x, s->y, s->w, s->h);
        for (int i = 0; i < w->n_widgets; i++) {
            SxWidget *wd = w->widgets[i];
            if (wd->scroll == s && wd->visible && wd->cls->paint && wd->y < s->y + s->h && wd->y + wd->h > s->y)
                wd->cls->paint(wd, &w->canvas);
        }
        sx_canvas_unclip(&w->canvas);
        int bx, by, bw, bh;
        if (sx_scroll_bar(s, &bx, &by, &bw, &bh)) {
            XftColor thumb;
            sx_color_mix(app, &app->theme.bg, &app->theme.fg, w->bar_drag == s ? 45 : 25, &thumb);
            sx_rrect(&w->canvas, &thumb, bx, by, bw, bh, bw / 2);
        }
    }
    /* last, over everything: what floats (search hits under a field) */
    for (int i = 0; i < w->n_widgets; i++) {
        SxWidget *wd = w->widgets[i];
        if (wd->visible && wd->cls->paint && wd->above)
            wd->cls->paint(wd, &w->canvas);
    }
    sx_canvas_show(&w->canvas, w->win);
}

unsigned sx_pointer_mods(SxWindow *w)
{
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    XQueryPointer(w->app->dpy, w->win, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    return mask;
}

int sx_esc_closes(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) state; (void) data;
    if (ks != XK_Escape)
        return 0;
    if (!w->popup && sx_window_is_full(w)) {    /* full screen first */
        sx_window_full(w, 0);
        return 1;
    }
    sx_window_close(w);
    return 1;
}
