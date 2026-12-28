/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Fold: sections that open and close, one at a time, each holding items with tick boxes.
 * The open section lists its items one per row, the whole name readable. When it doesn't all fit, headers
 * and items scroll as one list (the wheel, a bar on the right as a page's); the open section's header stays
 * at the top while its items go by. A section's own box ticks or clears all of it; it shows a dash when only
 * some are ticked. With a filter, every section with a match opens and shows only the matches.
 *
 * A click on an item's box ticks it (on_change); a click on its name selects it (on_select).
 * An item can carry a ★ (something new), shown on its section's header too; a page that wants
 * hears when a section is opened (sx_fold_on_open) and when a name is dragged out (sx_fold_on_drag). */
#include "slynx.h"
#include <X11/keysym.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    char *label;
    int section;
    int checked;
    int mark;                   /* ★ */
    void *data;
} Item;

typedef struct {
    char *label;
    int y;                      /* its header, on the widget (from the last paint) */
} Section;

enum { R_HEADER, R_BOX, R_NAME };
typedef struct {
    int kind, index;
    int x, y, w, h;
} Rect;

typedef struct {
    SxWidget base;
    Section *sec;
    int n_sec;
    Item *it;
    int n_it;
    int open;                   /* the open section, -1 none */
    int sel;                    /* the selected item, -1 none */
    int sel_shown;              /* the selection we last scrolled into view */
    int top, content;           /* px scrolled; how tall all of it is (from the last paint) */
    int bring;                  /* 1 + the section just opened or closed: to be brought into view */
    int bar[4], bar_from, bar_top;      /* the bar's thumb (x, y, w, h; w 0: none); dragged: the mouse and top then (-1: not) */
    char filter[128];
    Rect *rects;                /* where things were drawn, for clicks */
    int n_rects;
    int last_changed;           /* the item (or -1 - section) whose tick changed last */
    SxCallback on_select;
    void *select_data;
    SxCallback on_open;
    void *open_data;
    SxFoldDrag on_drag;
    void *drag_data;
    int drag_item, drag_y, drag_x, dragging;    /* a name pressed (-1 none), and moved far enough */
} Fold;

/* ---- building ---- */
int sx_fold_section(SxWidget *w, const char *label)
{
    Fold *f = (Fold *) w;
    f->sec = realloc(f->sec, (f->n_sec + 1) * sizeof *f->sec);
    f->sec[f->n_sec] = (Section) { .label = strdup(label) };
    sx_widget_redraw(w);
    return f->n_sec++;
}

int sx_fold_item(SxWidget *w, int section, const char *label, int checked, void *data)
{
    Fold *f = (Fold *) w;
    f->it = realloc(f->it, (f->n_it + 1) * sizeof *f->it);
    f->it[f->n_it] = (Item) { strdup(label), section, !!checked, 0, data };
    sx_widget_redraw(w);
    return f->n_it++;
}

void sx_fold_clear(SxWidget *w)
{
    Fold *f = (Fold *) w;
    for (int i = 0; i < f->n_it; i++)
        free(f->it[i].label);
    for (int i = 0; i < f->n_sec; i++)
        free(f->sec[i].label);
    free(f->it), free(f->sec);
    f->it = NULL, f->sec = NULL;
    f->n_it = f->n_sec = 0;
    f->sel = f->sel_shown = -1;
    f->bring = 0;
    sx_widget_redraw(w);
}

int sx_fold_checked(SxWidget *w, int item)
{
    return ((Fold *) w)->it[item].checked;
}

void sx_fold_set_checked(SxWidget *w, int item, int on)
{
    ((Fold *) w)->it[item].checked = !!on;
    sx_widget_redraw(w);
}

int sx_fold_count(SxWidget *w)
{
    return ((Fold *) w)->n_it;
}

void *sx_fold_data(SxWidget *w, int item)
{
    return ((Fold *) w)->it[item].data;
}

int sx_fold_selected(SxWidget *w)
{
    return ((Fold *) w)->sel;
}

void sx_fold_select(SxWidget *w, int item)
{
    Fold *f = (Fold *) w;
    f->sel = item;
    if (item >= 0)
        f->open = f->it[item].section;
    sx_widget_redraw(w);
}

int sx_fold_item_section(SxWidget *w, int item)
{
    return ((Fold *) w)->it[item].section;
}

void sx_fold_move(SxWidget *w, int item, int section)
{
    ((Fold *) w)->it[item].section = section;
    sx_widget_redraw(w);
}

void sx_fold_filter(SxWidget *w, const char *text)
{
    Fold *f = (Fold *) w;
    snprintf(f->filter, sizeof f->filter, "%s", text ? text : "");
    f->top = 0;
    sx_widget_redraw(w);
}

void sx_fold_on_select(SxWidget *w, SxCallback cb, void *data)
{
    Fold *f = (Fold *) w;
    f->on_select = cb;
    f->select_data = data;
}

void sx_fold_set_mark(SxWidget *w, int item, int on)
{
    ((Fold *) w)->it[item].mark = !!on;
    sx_widget_redraw(w);
}

int sx_fold_marked(SxWidget *w, int item)
{
    return ((Fold *) w)->it[item].mark;
}

void sx_fold_on_open(SxWidget *w, SxCallback cb, void *data)
{
    Fold *f = (Fold *) w;
    f->on_open = cb;
    f->open_data = data;
}

int sx_fold_open_section(SxWidget *w)
{
    return ((Fold *) w)->open;
}

void sx_fold_on_drag(SxWidget *w, SxFoldDrag cb, void *data)
{
    Fold *f = (Fold *) w;
    f->on_drag = cb;
    f->drag_data = data;
}

/* ---- what shows ---- */
static int matches(Fold *f, int i)
{
    return sx_fold_contains(f->it[i].label, f->filter);
}

static int section_shows(Fold *f, int s)
{
    for (int i = 0; i < f->n_it; i++)
        if (f->it[i].section == s && matches(f, i))
            return 1;
    return !f->filter[0];
}

static int is_open(Fold *f, int s)
{
    return f->filter[0] ? section_shows(f, s) : s == f->open;
}

/* ticked: 0 none, 1 some, 2 all (of what shows) */
static int section_state(Fold *f, int s)
{
    int on = 0, n = 0;
    for (int i = 0; i < f->n_it; i++)
        if (f->it[i].section == s && matches(f, i)) {
            n++;
            on += f->it[i].checked;
        }
    return !n || !on ? 0 : on == n ? 2 : 1;
}

/* as tall as all it shows now: its headers and the open section's items (a window that shares its room) */
int sx_fold_height(SxWidget *w)
{
    Fold *f = (Fold *) w;
    SxApp *a = w->win->app;
    int gap = sx_space(a, SX_ROW), hh = sx_font_height(a->font) + gap + sx_pt(a, 4.5), ih = sx_font_height(a->font) + gap;
    int h = 0;
    for (int s = 0; s < f->n_sec; s++) {
        if (!section_shows(f, s))
            continue;
        h += hh;
        for (int i = 0; i < f->n_it && is_open(f, s); i++)
            h += f->it[i].section == s && matches(f, i) ? ih : 0;
        h += is_open(f, s) ? 2 * gap : 0;
    }
    return h;
}

/* ---- drawing ---- */
static void add_rect(Fold *f, int kind, int index, int x, int y, int w, int h)
{
    f->rects = realloc(f->rects, (f->n_rects + 1) * sizeof *f->rects);
    f->rects[f->n_rects++] = (Rect) { kind, index, x, y, w, h };
}

static void tick_box(SxWidget *w, SxCanvas *c, int x, int y, int s, int state)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int r = sx_line_px(a, t->radius);
    if (state) {
        sx_rrect(c, &t->accent, x, y, s, s, r);
        double lw = s * 0.14;
        if (state == 2) {
            sx_line(c, &t->accent_text, x + s * 0.22, y + s * 0.52, x + s * 0.42, y + s * 0.72, lw);
            sx_line(c, &t->accent_text, x + s * 0.40, y + s * 0.72, x + s * 0.78, y + s * 0.30, lw);
        } else {
            sx_line(c, &t->accent_text, x + s * 0.25, y + s * 0.5, x + s * 0.75, y + s * 0.5, lw);
        }
    } else {
        sx_rrect_border(c, &t->surface, &t->border, x, y, s, s, r, sx_line_px(a, t->border_width));
    }
}

typedef struct { int pad, gap, box, words, hh, ih; } Sizes;

static Sizes sizes(SxApp *a)
{
    Sizes z = { .pad = sx_space(a, SX_TO_LABEL), .gap = sx_space(a, SX_ROW), .box = sx_pt(a, 12), .words = sx_space(a, SX_TO_LABEL) };
    z.hh = sx_font_height(a->font) + z.gap + sx_pt(a, 4.5);     /* a header */
    z.ih = sx_font_height(a->font) + z.gap;                     /* an item */
    return z;
}

/* how many items section s shows, when it's open */
static int section_rows(Fold *f, int s)
{
    int n = 0;
    for (int i = 0; i < f->n_it && is_open(f, s); i++)
        n += f->it[i].section == s && matches(f, i);
    return n;
}

static int section_tall(const Sizes *z, int rows)
{
    return z->hh + (rows ? rows * z->ih + z->gap : 0);
}

static void clamp_top(Fold *f)
{
    if (f->top > f->content - f->base.h)
        f->top = f->content - f->base.h;
    if (f->top < 0)
        f->top = 0;
}

/* where the scrolling stands now: the section just opened or closed stays under the mouse, as long as all
 * its items are in view then; else its header goes up, at most to the top. A new selection: into view, once */
static void settle(Fold *f, const Sizes *z)
{
    int y = 0, h = f->base.h;
    for (int s = 0; s < f->n_sec; s++) {
        if (!section_shows(f, s))
            continue;
        int rows = section_rows(f, s), tall = section_tall(z, rows), at = 0;
        if (f->bring == s + 1) {
            f->top = y - f->sec[s].y;
            if (y + tall > f->top + h)
                f->top = y + tall - h;
            if (f->top > y)
                f->top = y;
        }
        if (rows && f->sel >= 0 && f->sel != f->sel_shown && f->it[f->sel].section == s && matches(f, f->sel)) {
            for (int i = 0; i < f->sel; i++)
                at += f->it[i].section == s && matches(f, i);
            int iy = y + z->hh + at * z->ih;
            if (iy - z->hh < f->top || iy + z->ih > f->top + h)
                f->top = iy - (h - z->ih) / 2;
            f->sel_shown = f->sel;
        }
        y += tall;
    }
    f->bring = 0;
    f->content = y;
    clamp_top(f);
}

static void header_paint(Fold *f, SxCanvas *c, const Sizes *z, int s, int y, int wide)
{
    SxWidget *w = &f->base;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int open = is_open(f, s), bh = z->hh - sx_pt(a, 1.5);
    XftColor bar;
    if (open)                           /* its items go by under it */
        sx_fill(c, &t->bg, w->x, y, wide, z->hh);
    sx_color_mix(a, &t->bg, &t->fg, open ? 6 : 3, &bar);
    sx_rrect(c, &bar, w->x, y, wide, bh, sx_line_px(a, t->radius));
    int bx = w->x + z->gap;
    tick_box(w, c, bx, y + (bh - z->box) / 2, z->box, section_state(f, s));
    int on = 0, n = 0, marked = 0;
    for (int i = 0; i < f->n_it; i++)
        if (f->it[i].section == s)
            n++, on += f->it[i].checked, marked |= f->it[i].mark;
    char head[192], count[32];
    snprintf(head, sizeof head, "%s%s", marked ? "★ " : "", f->sec[s].label);
    sx_text(c, a->font, &t->fg, bx + z->box + z->words, y + (bh - sx_font_height(a->font)) / 2, head);
    snprintf(count, sizeof count, "%d / %d", on, n);
    double cx = w->x + wide - z->pad, cy = y + bh / 2.0, k = sx_pt(a, 3), lw = sx_stroke(k, 0.375);
    sx_text(c, a->font_small, &t->dim, (int) cx - sx_text_width(a, a->font_small, count) - 3 * (int) k,
            (int) cy - sx_font_height(a->font_small) / 2, count);
    if (open) {
        sx_line(c, &t->dim, cx - k, cy - k / 2, cx, cy + k / 2, lw);
        sx_line(c, &t->dim, cx, cy + k / 2, cx + k, cy - k / 2, lw);
    } else {
        sx_line(c, &t->dim, cx - k / 2, cy - k, cx + k / 2, cy, lw);
        sx_line(c, &t->dim, cx + k / 2, cy, cx - k / 2, cy + k, lw);
    }
}

static void item_paint(Fold *f, SxCanvas *c, const Sizes *z, int i, int y, int wide, int last)
{
    SxWidget *w = &f->base;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int ix = w->x + z->pad, colw = wide - 2 * z->pad;
    if (i == f->sel) {
        XftColor tint;
        sx_color_mix(a, &t->bg, &t->accent, 18, &tint);
        sx_rrect(c, &tint, ix - z->gap / 2, y, colw - z->gap, z->ih, sx_line_px(a, t->radius));
    }
    tick_box(w, c, ix, y + (z->ih - z->box) / 2, z->box, f->it[i].checked ? 2 : 0);
    sx_canvas_clip(c, ix + z->box + z->words, y, colw - z->box - z->words - z->gap, z->ih);
    char name[300];
    snprintf(name, sizeof name, "%s%s", f->it[i].mark ? "★ " : "", f->it[i].label);
    sx_text(c, a->font, &t->fg, ix + z->box + z->words, y + (z->ih - sx_font_height(a->font)) / 2, name);
    sx_canvas_unclip(c);
    if (i != f->sel && !last) {         /* a line between the items */
        XftColor line;
        sx_rule_color(a, &line);
        sx_fill(c, &line, ix, y + z->ih - 1, colw - z->gap, 1);
    }
}

/* the bar, as a page's (scroll.c): as tall as the part you see, as far down as you are; the width left beside it */
static int bar_place(Fold *f)
{
    SxWidget *w = &f->base;
    SxApp *a = w->win->app;
    f->bar[2] = 0;
    if (f->content <= w->h || w->h <= 0)
        return w->w;
    int bw = sx_pt(a, 4.5), th = (int) ((long) w->h * w->h / f->content), least = sx_pt(a, 18);
    th = th < least ? least : th;
    f->bar[0] = w->x + w->w - bw;
    f->bar[1] = w->y + (int) ((long) (w->h - th) * f->top / (f->content - w->h));
    f->bar[2] = bw;
    f->bar[3] = th;
    return w->w - bw - sx_pt(a, 4.5);
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Fold *f = (Fold *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    Sizes z = sizes(a);
    settle(f, &z);
    f->n_rects = 0;
    int wide = bar_place(f), y = w->y - f->top, bottom = w->y + w->h;
    sx_canvas_clip(c, w->x, w->y, w->w, w->h);
    for (int s = 0; s < f->n_sec; s++) {
        if (!section_shows(f, s))
            continue;
        int rows = section_rows(f, s), end = y + section_tall(&z, rows), hy = y;
        if (rows && hy < w->y)          /* open and scrolled: its header stays at the top, until its items end */
            hy = end - z.gap - z.hh < w->y ? end - z.gap - z.hh : w->y;
        f->sec[s].y = hy - w->y;
        if (end <= w->y || y >= bottom) {
            y = end;
            continue;
        }
        add_rect(f, R_BOX, -1 - s, w->x, hy, z.box + z.gap + z.words, z.hh);   /* (before the items: over them) */
        add_rect(f, R_HEADER, s, w->x + z.gap + z.box, hy, wide - z.box - z.gap, z.hh);
        int iy = y + z.hh, row = 0;
        for (int i = 0; i < f->n_it && row < rows && iy < bottom; i++) {
            if (f->it[i].section != s || !matches(f, i))
                continue;
            row++;
            if (iy + z.ih > w->y) {
                int ix = w->x + z.pad;
                item_paint(f, c, &z, i, iy, wide, row == rows);
                add_rect(f, R_BOX, i, ix - z.gap / 2, iy, z.box + z.gap, z.ih);
                add_rect(f, R_NAME, i, ix + z.box + z.gap / 2, iy, wide - 2 * z.pad - z.box - z.gap, z.ih);
            }
            iy += z.ih;
        }
        header_paint(f, c, &z, s, hy, wide);
        y = end;
    }
    if (f->bar[2]) {
        XftColor thumb;
        sx_color_mix(a, &t->bg, &t->fg, f->bar_from >= 0 ? 45 : 25, &thumb);
        sx_rrect(c, &thumb, f->bar[0], f->bar[1], f->bar[2], f->bar[3], f->bar[2] / 2);
    }
    sx_canvas_unclip(c);
}

/* ---- the mouse and the keys ---- */
static void toggle_section(Fold *f, int s)
{
    int to = section_state(f, s) != 2;
    for (int i = 0; i < f->n_it; i++)
        if (f->it[i].section == s && matches(f, i))
            f->it[i].checked = to;
    f->last_changed = -1 - s;
    sx_widget_changed(&f->base);
}

static int scroll_to(Fold *f, int top)
{
    int was = f->top;
    f->top = top;
    clamp_top(f);
    sx_widget_redraw(&f->base);
    return f->top != was;
}

/* the wheel: three rows a notch; at an end the page goes on */
static int fold_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Fold *f = (Fold *) w;
    return scroll_to(f, f->top + 3 * dir * sizes(w->win->app).ih);
}

static void press(SxWidget *w, int x, int y, int button)
{
    Fold *f = (Fold *) w;
    x += w->x, y += w->y;
    if (button != Button1)
        return;
    f->bar_from = -1;
    if (f->bar[2] && x >= f->bar[0] - sx_pt(w->win->app, 3)) {     /* the bar: held, or above or below it a view on */
        if (y < f->bar[1] || y >= f->bar[1] + f->bar[3])
            scroll_to(f, f->top + (y < f->bar[1] ? -w->h : w->h));
        else
            f->bar_from = y, f->bar_top = f->top;
        return;
    }
    for (int r = 0; r < f->n_rects; r++) {
        Rect *q = &f->rects[r];
        if (x < q->x || y < q->y || x >= q->x + q->w || y >= q->y + q->h)
            continue;
        if (q->kind == R_HEADER) {
            f->open = f->open == q->index ? -1 : q->index;    /* one open at a time */
            f->bring = q->index + 1;
            if (f->open >= 0 && f->on_open)
                f->on_open(w, f->open_data);
            sx_window_relayout(w->win);     /* taller or shorter now (sx_fold_height) */
        } else if (q->kind == R_BOX && q->index < 0) {
            toggle_section(f, -1 - q->index);
        } else if (q->kind == R_BOX) {
            f->it[q->index].checked = !f->it[q->index].checked;
            f->last_changed = q->index;
            sx_widget_changed(w);
        } else {
            f->sel = q->index;
            f->drag_item = q->index;    /* maybe the start of a drag (sx_fold_on_drag) */
            f->drag_x = x, f->drag_y = y;
            f->dragging = 0;
            if (f->on_select)
                f->on_select(w, f->select_data);
        }
        sx_widget_redraw(w);
        return;
    }
}

/* a name pressed and moved: dragged out, if the page wants that (sx_fold_on_drag) */
static void drag(SxWidget *w, int x, int y)
{
    Fold *f = (Fold *) w;
    if (f->bar_from >= 0) {
        int room = w->h - f->bar[3];
        if (room > 0)
            scroll_to(f, f->bar_top + (int) ((long) (y + w->y - f->bar_from) * (f->content - w->h) / room));
        return;
    }
    if (!f->on_drag || f->drag_item < 0)
        return;
    x += w->x, y += w->y;
    int far = sx_pt(w->win->app, 4.5);
    if (!f->dragging && abs(x - f->drag_x) < far && abs(y - f->drag_y) < far)
        return;
    f->dragging = 1;
    f->on_drag(w, f->drag_item, x, y, 0, f->drag_data);
}

static void release(SxWidget *w, int x, int y, int inside)
{
    (void) inside;
    Fold *f = (Fold *) w;
    int item = f->drag_item, was = f->dragging;
    if (f->bar_from >= 0) {
        f->bar_from = -1;
        sx_widget_redraw(w);
    }
    f->drag_item = -1;
    f->dragging = 0;
    if (was && f->on_drag)
        f->on_drag(w, item, x + w->x, y + w->y, 1, f->drag_data);
}

/* ↑ ↓ move through the shown items, Space ticks, Enter opens / closes the selected one's section */
static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    Fold *f = (Fold *) w;
    if (ks == XK_space && f->sel >= 0) {
        f->it[f->sel].checked = !f->it[f->sel].checked;
        f->last_changed = f->sel;
        sx_widget_changed(w);
        sx_widget_redraw(w);
        return 1;
    }
    if (ks != XK_Up && ks != XK_Down)
        return 0;
    int vis[2048], n = 0;
    for (int s = 0; s < f->n_sec; s++)
        if (is_open(f, s))
            for (int i = 0; i < f->n_it && n < 2048; i++)
                if (f->it[i].section == s && matches(f, i))
                    vis[n++] = i;
    if (!n)
        return 1;
    int at = -1;
    for (int k = 0; k < n; k++)
        if (vis[k] == f->sel)
            at = k;
    at = ks == XK_Down ? (at + 1 < n ? at + 1 : n - 1) : (at > 0 ? at - 1 : 0);
    f->sel = vis[at];
    if (f->on_select)
        f->on_select(w, f->select_data);
    sx_widget_redraw(w);
    return 1;
}

static void destroy(SxWidget *w)
{
    sx_fold_clear(w);
    free(((Fold *) w)->rects);
}

static const SxClass FOLD = { .name = "fold", .paint = paint, .press = press, .drag = drag, .release = release,
                              .key = key, .destroy = destroy, .scroll = fold_scroll, .swipe = 1 };

SxWidget *sx_fold_new(SxWindow *win)
{
    Fold *f = calloc(1, sizeof *f);
    f->base.cls = &FOLD;
    f->base.visible = f->base.focusable = 1;
    f->open = -1;
    f->sel = -1;
    f->sel_shown = -1;
    f->drag_item = f->bar_from = -1;
    sx_window_add(win, &f->base);
    return &f->base;
}

int sx_fold_last_changed(SxWidget *w)
{
    return ((Fold *) w)->last_changed;
}
