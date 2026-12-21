/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Who is in a chapter: a tick for each of the cast page's people. The persona gets only the ticked
 * ones' entries with the chapter (and of anyone named in a question). Nobody ticked, or By names:
 * the people whose name comes up in the chapter, worked out each time.
 * Beside the Writing window, always for the chapter open there; a tick is saved at once. */
#define _GNU_SOURCE
#include "castwin.h"
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static struct {
    SxWindow *win;
    SxWidget *about[2], *list, *names;  /* about: picked, by names; the list starts below the taller one */
    char **people, *named;
    unsigned char *on;
    int n, shown;
    void (*answer)(const char *labels, void *data);
    void *data;
} C;

static void fill(int row)
{
    char **items = calloc((size_t) C.n + 1, sizeof *items);
    int ok = items != NULL;
    for (int i = 0; ok && i < C.n; i++)
        if (asprintf(&items[i], "%s  %s", C.on[i] ? "☑" : "☐", C.people[i]) < 0)
            items[i] = NULL, ok = 0;
    if (ok)
        sx_list_set_items(C.list, (const char *const *) items, C.n, row);
    for (int i = 0; items && i < C.n; i++)
        free(items[i]);
    free(items);
}

static void about(int by_names)        /* nothing moves: a click on the next row hits that row */
{
    sx_widget_show(C.about[0], !by_names);
    sx_widget_show(C.about[1], by_names);
}

static void save(void)
{
    size_t need = 1;
    for (int i = 0; i < C.n; i++)
        need += strlen(C.people[i]) + 1;
    char *o = calloc(1, need);
    for (int i = 0; o && i < C.n; i++)
        if (C.on[i]) {
            strcat(o, C.people[i]);
            strcat(o, "\n");
        }
    if (o)
        C.answer(o, C.data);
    free(o);
}

static void clicked(SxWidget *w, void *d)       /* ticked or not */
{
    (void) d;
    int row = sx_list_get(w);
    if (row < 0 || row >= C.n)
        return;
    C.on[row] = !C.on[row];
    fill(row);
    about(0);
    save();
}

static int line_in(const char *lines, const char *what)
{
    size_t k = strlen(what);
    for (const char *l = lines; l && *l;) {
        size_t n = strcspn(l, "\n");
        if (n == k && !strncmp(l, what, k))
            return 1;
        l += n + (l[n] == '\n');
    }
    return 0;
}

static void by_names(SxWidget *w, void *d)
{
    (void) w, (void) d;
    C.answer("", C.data);
    for (int i = 0; i < C.n; i++)
        C.on[i] = (unsigned char) line_in(C.named, C.people[i]);
    fill(sx_list_get(C.list));
    about(1);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    if (!C.names)
        return;
    SxApp *a = w->app;
    int p = sx_px(a, a->theme.padding > 0 ? a->theme.padding : 8), ch = sx_control_height(a), bw, bh;
    int ah = 0;
    for (int i = 0; i < 2; i++) {
        int h = sx_para_height(C.about[i], w->w - 2 * p);
        ah = h > ah ? h : ah;
    }
    for (int i = 0; i < 2; i++)
        sx_widget_place(C.about[i], p, p, w->w - 2 * p, ah);
    sx_widget_place(C.list, p, 2 * p + ah, w->w - 2 * p, w->h - 4 * p - ah - ch);
    sx_widget_size(C.names, &bw, &bh);
    sx_widget_place(C.names, p, w->h - p - ch, bw, ch);
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) state, (void) d;
    if (ks != XK_Escape)
        return 0;
    sx_window_close(w);
    return 1;
}

static void forget_people(void)
{
    for (int i = 0; i < C.n; i++)
        free(C.people[i]);
    free(C.people);
    free(C.on);
    free(C.named);
    C.people = NULL, C.on = NULL, C.named = NULL;
    C.n = 0;
}

static void gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    forget_people();
    memset(&C, 0, sizeof C);
}

/* the frame the window manager puts around win: left, right, top, bottom (0 without one) */
static void frame_of(SxWindow *win, long e[4])
{
    Atom type;
    int format;
    unsigned long n = 0, after;
    unsigned char *v = NULL;
    e[0] = e[1] = e[2] = e[3] = 0;
    if (XGetWindowProperty(win->app->dpy, win->win, XInternAtom(win->app->dpy, "_NET_FRAME_EXTENTS", False), 0, 4,
                           False, XA_CARDINAL, &type, &format, &n, &after, &v) == Success && v && n == 4 && format == 32)
        memcpy(e, v, sizeof(long) * 4);
    if (v)
        XFree(v);
}

/* at beside's right as high as it, on its monitor; no room there: at its left; nor there: at the monitor's right edge */
static void place_beside(SxWindow *beside, int w)
{
    SxApp *a = beside->app;
    Window child;
    int x, y, mx, my, mw, mh, gap = sx_px(a, 8);
    long e[4];
    if (!XTranslateCoordinates(a->dpy, beside->win, a->root, 0, 0, &x, &y, &child))
        return;
    frame_of(beside, e);
    sx_screen_area(a, x + beside->w / 2, y + beside->h / 2, &mx, &my, &mw, &mh);
    int outer = w + (int) (e[0] + e[1]), h = beside->h, fx = x + beside->w + (int) e[1] + gap, fy = y - (int) e[2];
    if (fx + outer > mx + mw)
        fx = x - (int) e[0] - gap - outer >= mx ? x - (int) e[0] - gap - outer : mx + mw - outer;
    if (h + (int) (e[2] + e[3]) > mh)
        h = mh - (int) (e[2] + e[3]);
    if (fy < my)
        fy = my;
    XSizeHints *hints = XAllocSizeHints();      /* where it asked to be: the window manager puts it there */
    long supplied;
    if (hints && XGetWMNormalHints(a->dpy, C.win->win, hints, &supplied)) {
        hints->flags |= PPosition;
        hints->x = fx, hints->y = fy;
        XSetWMNormalHints(a->dpy, C.win->win, hints);
    }
    if (hints)
        XFree(hints);
    XMoveResizeWindow(a->dpy, C.win->win, fx, fy, (unsigned) w, (unsigned) (h > 1 ? h : 1));
}

void cast_window(SxWindow *beside, void (*answer)(const char *labels, void *data), void *data)
{
    C.answer = answer;
    C.data = data;
    if (C.win) {
        sx_window_present(C.win);
        return;
    }
    SxApp *app = beside->app;
    C.win = sx_window_new_hidden(app, _("Cast…"), 300, 480, 240, 260, paint, layout, NULL);
    if (!C.win)
        return;
    C.win->on_destroy = gone;
    C.win->on_key = on_key;
    C.about[0] = sx_para_new(C.win, _("Who is in this chapter."), SX_LABEL_DIM);
    C.about[1] = sx_para_new(C.win, _("Who is in this chapter. Ticked now: whose name comes up in it."), SX_LABEL_DIM);
    static const char *const NONE[] = { "" };
    C.list = sx_list_new(C.win, NONE, 0, -1);
    sx_list_keep_place(C.list, 1);
    sx_list_choose_only(C.list, 1);     /* the arrows only move: a click, Space or Enter ticks */
    sx_widget_on_change(C.list, clicked, NULL);
    C.names = sx_button_new(C.win, _("By names"), SX_BUTTON_NORMAL);
    sx_widget_tip(C.names, _("No pick: whoever is named in the chapter"));
    sx_widget_on_change(C.names, by_names, NULL);
    place_beside(beside, sx_px(app, 300));
}

int cast_is_open(void)
{
    return C.win != NULL;
}

void cast_show(const char *title, const char *people, const char *picked, const char *named, int names)
{
    if (!C.win)
        return;
    forget_people();
    int n = 0;
    for (const char *s = people; *s; s++)
        n += *s == '\n';
    C.people = calloc((size_t) n + 1, sizeof *C.people);
    C.on = calloc((size_t) n + 1, 1);
    C.named = strdup(named ? named : "");
    for (const char *s = people; C.people && C.on && C.n < n;) {
        size_t k = strcspn(s, "\n");
        if (!(C.people[C.n] = strndup(s, k)))
            break;
        C.on[C.n] = (unsigned char) line_in(picked, C.people[C.n]);
        C.n++;
        s += k + 1;
    }
    char t[400];
    snprintf(t, sizeof t, _("Cast · %s"), title);
    sx_set_title(C.win->app, C.win->win, t);
    fill(C.n ? 0 : -1);
    about(names);
    if (!C.shown) {                     /* the first chapter: now it is ready to be seen */
        C.shown = 1;
        XMapRaised(C.win->app->dpy, C.win->win);
        sx_window_focus(C.win, C.list);
    }
}

void cast_close(void)
{
    if (C.win)
        sx_window_close(C.win);
}
