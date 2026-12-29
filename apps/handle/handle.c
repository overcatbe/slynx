/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxhandle: on a touch screen, the one thing always there.
 *
 * In touch mode (slynxsys → Appearance → Touch) a round, fingertip-sized handle sits in a bottom
 * corner, over every window (a dock, which slynx-wm keeps on top):
 *   tap         slynxcontrol, everything at once: the Super key a tablet hasn't got
 *               (asked of slynx-wm, which already opens it on Super and knows when it's open)
 *   long-press  slynxbar shows (a finger can't come to the screen's edge the way the mouse
 *               does); it goes again when you tap elsewhere. Libslynx turns the long-press into
 *               a right-click, so a mouse's right-click does the same.
 *   swipe up    the on-screen keyboard (slynxkbd), shown or hidden, when it's switched on
 * While the bar shows, the handle steps aside (the bar says so on the root window); while the
 * on-screen keyboard shows, it sits above it (_SLYNX_OSK_TOP, the keyboard's top edge).
 * slynx-wm starts it when touch mode is on; switched off, it leaves by itself. One at a time. */
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/extensions/shape.h>
#include <stdlib.h>
#include <string.h>

static struct {
    SxApp *a;
    SxWindow *win;
    SxImage *icon;
    int pressed_button;
    int bar_up;
} H;

static Atom atom(const char *name)
{
    return XInternAtom(H.a->dpy, name, False);
}

static int size(void)
{
    return sx_pt_fixed(H.a, 39);              /* a fingertip, with room around it */
}

/* the on-screen keyboard's top edge while it shows (slynxkbd says so), else the screen's bottom */
static int bottom(void)
{
    int sh = DisplayHeight(H.a->dpy, H.a->screen);
    if (XGetSelectionOwner(H.a->dpy, atom("_SLYNX_OSK")) == None)
        return sh;                      /* none runs (a stale note isn't believed) */
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *d = NULL;
    if (XGetWindowProperty(H.a->dpy, H.a->root, atom("_SLYNX_OSK_TOP"), 0, 1, False, XA_CARDINAL, &type, &format,
                           &n, &after, &d) == Success && d) {
        if (n && ((long *) d)[0] > 0 && ((long *) d)[0] < sh)
            sh = (int) ((long *) d)[0];
        XFree(d);
    }
    return sh;
}

static void place(void)
{
    int sw = DisplayWidth(H.a->dpy, H.a->screen), sh = bottom(), s = size();
    int gap = sx_pt_fixed(H.a, 9);
    const char *corner = sx_setting_get("touch", "handle");
    int left = corner && !strcmp(corner, "bottom-left");
    sx_window_move(H.win, left ? gap : sw - s - gap, sh - s - gap, s, s);
    /* round: X shows only the circle (the shape extension), nothing of the square around it */
    Pixmap m = XCreatePixmap(H.a->dpy, H.win->win, (unsigned) s, (unsigned) s, 1);
    GC gc = XCreateGC(H.a->dpy, m, 0, NULL);
    XSetForeground(H.a->dpy, gc, 0);
    XFillRectangle(H.a->dpy, m, gc, 0, 0, (unsigned) s, (unsigned) s);
    XSetForeground(H.a->dpy, gc, 1);
    XFillArc(H.a->dpy, m, gc, 0, 0, (unsigned) s, (unsigned) s, 0, 360 * 64);
    XShapeCombineMask(H.a->dpy, H.win->win, ShapeBounding, 0, 0, m, ShapeSet);
    XFreeGC(H.a->dpy, gc);
    XFreePixmap(H.a->dpy, m);
}

static void show(void)
{
    /* hidden in the middle of a press (the long-press that brought the bar): it comes back unpressed */
    if (H.win->n_widgets) {
        H.win->widgets[0]->pressed = 0;
        H.win->grab = NULL;
        sx_window_redraw(H.win);
    }
    if (H.bar_up)
        XUnmapWindow(H.a->dpy, H.win->win);
    else
        XMapRaised(H.a->dpy, H.win->win);
    XFlush(H.a->dpy);
}

/* ---- the one widget: the round handle ---- */
static void paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    double r = w->w / 2.0;
    sx_circle(c, &a->theme.border, w->x + r, w->y + r, r);
    sx_circle(c, w->pressed ? &a->theme.accent : &a->theme.surface, w->x + r, w->y + r, r - sx_pt(a, 1.5));
    if (H.icon) {
        int is = w->w * 5 / 8;
        sx_image_draw(c, H.icon, w->x + (w->w - is) / 2, w->y + (w->h - is) / 2, is, is);
    }
}

static void press(SxWidget *w, int x, int y, int button)
{
    (void) w;
    (void) x;
    (void) y;
    H.pressed_button = button;
    if (button == Button3) {            /* a long-press (or the mouse's right button): the bar */
        long now = (long) CurrentTime;
        XChangeProperty(H.a->dpy, H.a->root, atom("_SLYNX_BAR_SHOW"), XA_CARDINAL, 32, PropModeReplace,
                        (unsigned char *) &now, 1);
        XFlush(H.a->dpy);
    }
}

static void release(SxWidget *w, int x, int y, int inside)
{
    (void) x;
    if (H.pressed_button == Button1 && !inside && y < -w->h / 2) {
        /* pulled up off the handle: the keyboard (it toggles itself; switched off, nothing) */
        if (sx_setting_bool("osk", "enabled", 0)) {
            char *argv[] = { "slynxkbd", NULL };
            sx_spawn(argv, NULL);
        }
        return;
    }
    if (!inside || H.pressed_button != Button1)
        return;
    /* a tap: slynx-wm opens slynxcontrol, as on Super */
    XEvent ev = { .xclient = { .type = ClientMessage, .window = H.a->root, .message_type = atom("_SLYNX_CONTROL"),
                               .format = 32 } };
    XSendEvent(H.a->dpy, H.a->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(H.a->dpy);
}

static const SxClass HANDLE = { .name = "handle", .paint = paint, .press = press, .release = release };

static void layout(SxWindow *win, void *data)
{
    (void) data;
    if (win->n_widgets)                 /* the window lays itself out once before the handle is in it */
        sx_widget_place(win->widgets[0], 0, 0, win->w, win->h);
}

static void win_paint(SxWindow *win, SxCanvas *c, void *data)
{
    (void) data;
    (void) win;
    (void) c;                           /* the window stays clear: only the round handle shows */
}

/* the bar came or went (it says so on the root window) */
static int bar_up_now(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *d = NULL;
    int up = 0;
    if (XGetWindowProperty(H.a->dpy, H.a->root, atom("_SLYNX_BAR_UP"), 0, 1, False, XA_CARDINAL, &type, &format,
                           &n, &after, &d) == Success && d) {
        up = n && ((long *) d)[0] == 1;
        XFree(d);
    }
    return up;
}

static void on_other(SxApp *a, XEvent *ev, void *data)
{
    (void) a;
    (void) data;
    if (ev->type == PropertyNotify && ev->xproperty.window == H.a->root && ev->xproperty.atom == atom("_SLYNX_BAR_UP")) {
        H.bar_up = bar_up_now();
        show();
    }
    if (ev->type == PropertyNotify && ev->xproperty.window == H.a->root && ev->xproperty.atom == atom("_SLYNX_OSK_TOP")) {
        place();                        /* the keyboard came or went: above it, or back down */
        show();
    }
}

static void on_settings(SxApp *a, const char *prog, void *data)
{
    (void) data;
    if (strcmp(prog, "touch"))
        return;
    if (!sx_setting_bool("touch", "mode", 0)) {     /* touch mode off: no handle */
        a->quit = 1;
        return;
    }
    place();                            /* the corner, or the size, may have changed */
}

static void on_theme(SxApp *a, void *data)
{
    (void) data;
    if (H.icon)
        sx_image_free(H.icon);
    H.icon = sx_icon_load(a, "slynx", size());
    place();
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxhandle"))
        return 0;
    H.a = sx_open();
    if (!H.a)
        return 1;
    if (!sx_setting_bool("touch", "mode", 0))
        return 0;                       /* no touch mode: nothing to do */
    Atom me = atom("_SLYNX_HANDLE");
    if (XGetSelectionOwner(H.a->dpy, me) != None)
        return 0;                       /* one is there already */
    double s = sx_to_pt(H.a, size());
    H.win = sx_window_new(H.a, "slynxhandle", s, s, s, s, win_paint, layout, NULL);
    XSetSelectionOwner(H.a->dpy, me, H.win->win, CurrentTime);
    Atom dock = atom("_NET_WM_WINDOW_TYPE_DOCK");
    XChangeProperty(H.a->dpy, H.win->win, atom("_NET_WM_WINDOW_TYPE"), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *) &dock, 1);
    XUnmapWindow(H.a->dpy, H.win->win);         /* shown again by show(): then slynx-wm sees a dock */
    XSync(H.a->dpy, False);
    SxWidget *w = calloc(1, sizeof *w);
    w->cls = &HANDLE;
    w->visible = 1;
    sx_window_add(H.win, w);
    sx_window_relayout(H.win);
    H.icon = sx_icon_load(H.a, "slynx", s);
    H.a->on_other = on_other;
    H.a->on_settings = on_settings;
    H.a->on_theme = on_theme;
    H.bar_up = bar_up_now();
    place();
    show();
    sx_main(H.a);
    sx_close(H.a);
    return 0;
}
