/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A menu bar: titles in a row ("File", "Text"); a click opens its menu under it, made fresh each
 * time by the program (so it shows what's true now: greyed items, checks). Entries show their key
 * on the right as usual ("Save\tCtrl+S"). The title the mouse is on, or whose menu is open, is
 * marked. */
#include "slynx.h"
#include <stdlib.h>
#include <string.h>

#define MAX_TITLES 8

typedef struct {
    SxWidget base;
    int n;
    char *title[MAX_TITLES];
    SxMenu *(*make[MAX_TITLES])(SxWidget *w, void *data);
    void *data[MAX_TITLES];
    SxMenu *menu;                   /* the one open (or last open: freed when the next one opens) */
    int open;                       /* its title, -1 none */
    int hot;                        /* the title under the mouse, -1 none */
} Menubar;

static int title_pad(SxApp *a)
{
    return sx_pt(a, 7.5);
}

/* title i's x and width inside the bar */
static void title_box(Menubar *m, int i, int *x, int *w)
{
    SxApp *a = m->base.win->app;
    int at = 0;
    *x = *w = 0;                        /* never left unset (i is always a title) */
    for (int k = 0; k <= i; k++) {
        int tw = sx_text_width(a, a->font, sx_tr(m->title[k])) + 2 * title_pad(a);
        if (k == i) {
            *x = at, *w = tw;
            return;
        }
        at += tw;
    }
}

static int title_at(Menubar *m, int x)
{
    for (int i = 0; i < m->n; i++) {
        int tx, tw;
        title_box(m, i, &tx, &tw);
        if (x >= tx && x < tx + tw)
            return i;
    }
    return -1;
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Menubar *m = (Menubar *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int hot = m->open >= 0 ? m->open : w->win->hover == w ? m->hot : -1;
    for (int i = 0; i < m->n; i++) {
        int tx, tw;
        title_box(m, i, &tx, &tw);
        if (i == hot) {
            XftColor hl;
            sx_color_mix(a, &t->bg, &t->fg, m->open == i ? t->pressed : t->hover, &hl);
            sx_rrect(c, &hl, w->x + tx, w->y, tw, w->h, sx_line_px(a, t->radius));
        }
        sx_text(c, a->font, &t->fg, w->x + tx + title_pad(a), w->y + (w->h - sx_font_height(a->font)) / 2,
                sx_tr(m->title[i]));
    }
}

static void size(SxWidget *w, int *width, int *height)
{
    Menubar *m = (Menubar *) w;
    int x = 0, tw = 0;
    if (m->n)
        title_box(m, m->n - 1, &x, &tw);
    *width = x + tw;
    *height = sx_control_height(w->win->app);
}

static void closed(SxMenu *menu, void *data)
{
    (void) menu;
    Menubar *m = data;
    m->open = -1;
    sx_widget_redraw(&m->base);
}

static void press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    Menubar *m = (Menubar *) w;
    int i = title_at(m, x);
    if (button != Button1 || i < 0 || !m->make[i])
        return;
    if (m->menu)
        sx_menu_free(m->menu);
    m->menu = m->make[i](w, m->data[i]);
    if (!m->menu)
        return;
    SxApp *a = w->win->app;
    int tx, tw, rx, ry;
    Window child;
    title_box(m, i, &tx, &tw);
    XTranslateCoordinates(a->dpy, w->win->win, a->root, w->x + tx, w->y + w->h, &rx, &ry, &child);
    m->open = i;
    sx_menu_on_done(m->menu, closed, m);
    sx_widget_redraw(w);
    sx_menu_popup(m->menu, rx, ry, 1);
}

static void motion(SxWidget *w, int x, int y)
{
    (void) y;
    Menubar *m = (Menubar *) w;
    int i = title_at(m, x);
    if (i != m->hot) {
        m->hot = i;
        sx_widget_redraw(w);
    }
}

static void destroy(SxWidget *w)
{
    Menubar *m = (Menubar *) w;
    for (int i = 0; i < m->n; i++)
        free(m->title[i]);
    if (m->menu && m->open < 0)
        sx_menu_free(m->menu);
}

static const SxClass MENUBAR = { .name = "menubar", .paint = paint, .size = size, .press = press,
                                 .motion = motion, .destroy = destroy };

SxWidget *sx_menubar_new(SxWindow *win)
{
    Menubar *m = calloc(1, sizeof *m);
    m->base.cls = &MENUBAR;
    m->base.visible = 1;
    m->open = m->hot = -1;
    sx_window_add(win, &m->base);
    return &m->base;
}

void sx_menubar_add(SxWidget *w, const char *title, SxMenu *(*make)(SxWidget *w, void *data), void *data)
{
    Menubar *m = (Menubar *) w;
    if (m->n >= MAX_TITLES)
        return;
    m->title[m->n] = strdup(title);
    m->make[m->n] = make;
    m->data[m->n++] = data;
}
