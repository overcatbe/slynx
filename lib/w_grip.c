/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A grip: a strip you drag to give something more or less room (a side's width, a field's
 * height). Standing: dragged left and right (↔); lying: up and down (↕). A short bar in the
 * middle, the accent under the mouse. It only tells how far the mouse went since the press:
 * on_drag with SX_GRIP_START at the press (take what you'll change from), SX_GRIP_MOVE while it
 * moves, SX_GRIP_DONE when it's let go (also after a press that didn't move); what that means is
 * the program's. A double click: on_double instead (hide, show, as it was). */
#include "slynx.h"

#include <X11/cursorfont.h>
#include <stdlib.h>
#include <sys/time.h>

typedef struct {
    SxWidget base;
    int standing;
    int from;                           /* where the press was, in the window */
    int dragging;                       /* a press that's a drag (not the second of a double click) */
    struct timeval last;                /* the press before: a double click? */
    Cursor arrows;
    int shown;                          /* its arrows are the window's pointer now */
    void (*on_drag)(SxWidget *w, int moved, int phase, void *data);
    void *drag_data;
    SxCallback on_double;
    void *double_data;
} Grip;

static const SxClass GRIP;

static void paint(SxWidget *w, SxCanvas *c)
{
    Grip *g = (Grip *) w;
    SxApp *a = w->win->app;
    if (!g->arrows)
        g->arrows = XCreateFontCursor(a->dpy, g->standing ? XC_sb_h_double_arrow : XC_sb_v_double_arrow);
    int show = w->hover || w->pressed;
    if (show)                           /* the pointer shows which way it goes */
        XDefineCursor(a->dpy, w->win->win, g->arrows);
    else if (g->shown && !(w->win->hover && w->win->hover->cls == &GRIP))
        XUndefineCursor(a->dpy, w->win->win);   /* only its own, and not another grip's */
    g->shown = show;
    const XftColor *ink = w->hover || w->pressed ? &a->theme.accent : &a->theme.border;
    int len = sx_pt(a, 27), thick = sx_pt(a, 2.25);
    if (g->standing)
        sx_rrect(c, ink, w->x + (w->w - thick) / 2, w->y + (w->h - len) / 2, thick, len, thick / 2);
    else
        sx_rrect(c, ink, w->x + (w->w - len) / 2, w->y + (w->h - thick) / 2, len, thick, thick / 2);
}

static void size(SxWidget *w, int *width, int *height)
{
    Grip *g = (Grip *) w;
    int thin = sx_pt(w->win->app, 6), len = sx_pt(w->win->app, 75);
    *width = g->standing ? thin : len;
    *height = g->standing ? len : thin;
}

static void press(SxWidget *w, int x, int y, int button)
{
    Grip *g = (Grip *) w;
    g->dragging = 0;
    if (button != 1)
        return;
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (now.tv_sec - g->last.tv_sec) * 1000 + (now.tv_usec - g->last.tv_usec) / 1000;
    g->last = now;
    if (ms < 400 && g->on_double) {
        g->last.tv_sec = 0;             /* a third click starts anew */
        g->on_double(w, g->double_data);
        return;
    }
    g->from = g->standing ? w->x + x : w->y + y;
    g->dragging = 1;
    if (g->on_drag)
        g->on_drag(w, 0, SX_GRIP_START, g->drag_data);
}

static void drag(SxWidget *w, int x, int y)
{
    Grip *g = (Grip *) w;
    if (g->dragging && g->on_drag)
        g->on_drag(w, (g->standing ? w->x + x : w->y + y) - g->from, SX_GRIP_MOVE, g->drag_data);
}

static void release(SxWidget *w, int x, int y, int inside)
{
    (void) inside;
    Grip *g = (Grip *) w;
    if (g->dragging && g->on_drag)
        g->on_drag(w, (g->standing ? w->x + x : w->y + y) - g->from, SX_GRIP_DONE, g->drag_data);
    g->dragging = 0;
    sx_widget_redraw(w);
}

static void destroy(SxWidget *w)
{
    Grip *g = (Grip *) w;
    if (g->arrows) {                    /* gone under the mouse: its arrows not left behind */
        XUndefineCursor(w->win->app->dpy, w->win->win);
        XFreeCursor(w->win->app->dpy, g->arrows);
    }
}

static const SxClass GRIP = { .name = "grip", .paint = paint, .size = size, .press = press, .drag = drag,
                              .release = release, .destroy = destroy };

SxWidget *sx_grip_new(SxWindow *win, int standing)
{
    Grip *g = calloc(1, sizeof *g);
    g->base.cls = &GRIP;
    g->base.visible = 1;
    g->standing = standing;
    sx_window_add(win, &g->base);
    return &g->base;
}

void sx_grip_on_drag(SxWidget *w, void (*fn)(SxWidget *w, int moved, int phase, void *data), void *data)
{
    Grip *g = (Grip *) w;
    g->on_drag = fn;
    g->drag_data = data;
}

void sx_grip_on_double(SxWidget *w, SxCallback fn, void *data)
{
    Grip *g = (Grip *) w;
    g->on_double = fn;
    g->double_data = data;
}
