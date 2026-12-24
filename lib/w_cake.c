/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A cake: shares of a whole as a ring (what's on a disk, in a folder), and the whole's size in the
 * middle. A slice with others in it (inner) sticks out, and they lie around it as an arc, quieter.
 *
 * The slices go clockwise from the top, in the order given, in the theme's harmony: its three colours,
 * then the same darker (color: which one, -1: the next). What isn't a thing (free, kept back, all the
 * small ones) is grey. The slice under the mouse is lit and the middle tells its name; a click calls on_change, and
 * sx_cake_clicked says which slice, or -1: the middle (back out).
 *
 * Drawn by hand into a picture (every pixel's share of a slice worked out from its distance to the
 * slice's edges), because XRender has no arcs; drawn anew only when something changed. */
#include "slynx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TURN (2 * M_PI)

typedef struct {
    char name[128], note[48];
    int kind, inner, out;           /* out: it sticks out */
    int color_no;                   /* which of the theme's (harmony_at), -1: the next one */
    double from, to;                /* angles, 0 at the top, clockwise; from == to: nothing to see */
    XftColor color;
} Slice;

typedef struct {
    SxWidget base;
    Slice *s;
    int n;
    char big[48], small[96];
    int warn;                       /* the middle in red */
    int lit, clicked, down;
    SxImage *img;                   /* as last drawn, img_w px wide; NULL: anew */
    int img_w;
    void (*on_hover)(SxWidget *w, int slice, void *data);
    void *hover_data;
} Cake;

static double clamp01(double v)
{
    return v < 0 ? 0 : v > 1 ? 1 : v;
}

static void again(Cake *k)
{
    if (k->img)
        sx_image_free(k->img);
    k->img = NULL;
    sx_widget_redraw(&k->base);
}

/* the rings, in parts of the radius: the hole, the slices, the arc around one; how far one sticks out */
#define STICKS_OUT 0.07
static void radii(int d, double out[4])
{
    double r = d / 2.0 - 1;
    out[0] = r * 0.42;
    out[1] = r * 0.74;
    out[2] = r * 0.765;
    out[3] = r * (1 - STICKS_OUT);
}

/* which slice is at dx, dy from the middle of a cake d px wide, how much of that pixel it covers, and
 * its distance from the middle; -1 none. What sticks out is moved along its own middle */
static int slice_at(const Slice *s, int n, int d, double gap, double dx, double dy, double *cover, double *dist)
{
    double r[4];
    radii(d, r);
    for (int out = 1; out >= 0; out--) {
        double x = dx, y = dy;
        if (out) {
            int i = 0;
            while (i < n && !s[i].out)
                i++;
            if (i == n)
                continue;
            double m = (s[i].from + s[i].to) / 2, by = s[i].to - s[i].from < TURN - 1e-6 ? d / 2.0 * STICKS_OUT : 0;
            x -= sin(m) * by;
            y += cos(m) * by;
        }
        double far = sqrt(x * x + y * y), ang = atan2(x, -y);
        if (ang < 0)
            ang += TURN;
        int ring = far >= (r[1] + r[2]) / 2 ? 2 : 0;
        double c = clamp01(far - r[ring] + 0.5) * clamp01(r[ring + 1] - far + 0.5);
        if (c <= 0)
            continue;
        for (int i = 0; i < n; i++) {
            int mine = s[i].inner >= 0 ? 1 : s[i].out;
            if (mine != out || (s[i].inner >= 0) != (ring == 2) || ang < s[i].from || ang >= s[i].to)
                continue;
            if (s[i].to - s[i].from < TURN - 1e-6)      /* a thin gap to its neighbours; a whole ring has none */
                c *= clamp01((ang - s[i].from) * far - gap + 0.5) * clamp01((s[i].to - ang) * far - gap + 0.5);
            *cover = c;
            *dist = far;
            return i;
        }
    }
    return -1;
}

static int side(const SxWidget *w)
{
    return w->w < w->h ? w->w : w->h;
}

/* the i-th colour: the theme's harmony, its three in turn, then the same three darker, and again (mixed
 * into each other they'd go through grey: cyan and red) */
static void harmony_at(SxApp *a, int i, XftColor *out)
{
    static const int QUIETER[] = { 0, 38, 58, 72 };
    char h[3][8];
    XftColor c;
    sx_theme_harmony(h);
    if (!XftColorAllocName(a->dpy, a->visual, a->cmap, h[i % 3], &c))
        c = a->theme.accent;
    int q = i / 3 < 4 ? i / 3 : 1 + (i / 3 - 1) % 3;
    sx_color_mix(a, &c, &a->theme.bg, QUIETER[q], out);
}

static void colours(Cake *k)
{
    SxApp *a = k->base.win->app;
    SxTheme *t = &a->theme;
    int at = 0;
    for (int i = 0; i < k->n; i++) {
        Slice *s = &k->s[i];
        if (s->inner >= 0)
            continue;
        switch (s->kind) {
        case SX_SLICE_FREE: sx_color_mix(a, &t->bg, &t->fg, 9, &s->color); break;
        case SX_SLICE_KEPT: sx_color_mix(a, &t->bg, &t->fg, 20, &s->color); break;
        case SX_SLICE_SMALL: sx_color_mix(a, &t->bg, &t->fg, 34, &s->color); break;
        default: harmony_at(a, s->color_no >= 0 ? s->color_no : at++, &s->color);
        }
    }
    int turn = 0;
    for (int i = 0; i < k->n; i++)      /* what's in a slice: its colour, quieter, by turns */
        if (k->s[i].inner >= 0)
            sx_color_mix(a, &k->s[k->s[i].inner].color, &t->bg, k->s[i].kind == SX_SLICE_SMALL ? 72 : turn++ % 2 ? 52 : 36,
                         &k->s[i].color);
}

static void angles(Cake *k)
{
    double all = 0, at = 0;
    for (int i = 0; i < k->n; i++)
        if (k->s[i].inner < 0)
            all += k->s[i].to;          /* to: its size until here */
    for (int i = 0; i < k->n; i++)
        if (k->s[i].inner < 0) {
            double size = k->s[i].to, from = at;
            at += all > 0 ? size / all * TURN : 0;
            /* those in it follow their sizes inside its own angle; they may be less than it */
            double in = from;
            for (int j = 0; j < k->n; j++)
                if (k->s[j].inner == i) {
                    double js = all > 0 ? k->s[j].to / all * TURN : 0;
                    k->s[j].from = in < at ? in : at;
                    in += js;
                    k->s[j].to = in < at ? in : at;
                }
            k->s[i].from = from;
            k->s[i].to = at;
        }
}

static SxImage *draw(Cake *k, int d)
{
    SxApp *a = k->base.win->app;
    XRenderColor lit = { 0 };
    if (k->lit >= 0) {
        XftColor c;
        sx_color_mix(a, &k->s[k->lit].color, &a->theme.fg, 35, &c);
        lit = c.color;
    }
    uint32_t *px = calloc((size_t) d * (size_t) d, 4);
    if (!px)
        return NULL;
    double mid = d / 2.0, gap = sx_pt(a, 1.5) / 2.0;
    for (int y = 0; y < d; y++)
        for (int x = 0; x < d; x++) {
            double cover, dist;
            int i = slice_at(k->s, k->n, d, gap, x + 0.5 - mid, y + 0.5 - mid, &cover, &dist);
            if (i < 0)
                continue;
            XRenderColor c = i == k->lit ? lit : k->s[i].color.color;
            px[y * d + x] = (uint32_t) (cover * 255 + 0.5) << 24 | (uint32_t) (c.red >> 8) << 16 |
                            (uint32_t) (c.green >> 8) << 8 | (uint32_t) (c.blue >> 8);
        }
    SxImage *im = sx_image_new(a, px, d, d);
    free(px);
    return im;
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Cake *k = (Cake *) w;
    SxApp *a = w->win->app;
    int d = side(w);
    if (d < 20)
        return;
    if (!k->img || k->img_w != d) {
        if (k->img)
            sx_image_free(k->img);
        colours(k);                     /* here: the theme may have changed */
        k->img = draw(k, d);
        k->img_w = d;
    }
    int x = w->x + (w->w - d) / 2, y = w->y + (w->h - d) / 2;
    if (k->img)
        sx_image_draw(c, k->img, x, y, d, d);
    /* the middle: the slice under the mouse, else the whole */
    const char *big = k->big, *small = k->small;
    if (k->lit >= 0)
        big = k->s[k->lit].note, small = k->s[k->lit].name;
    double r[4];
    radii(d, r);
    int room = (int) (r[0] * 1.7), bh = sx_font_height(a->font_heading), sh = sx_font_height(a->font);
    int ty = y + (d - bh - sh) / 2;
    char fit[200];
    sx_text_fit(a, a->font_heading, big, room, fit, sizeof fit);
    sx_text(c, a->font_heading, k->warn && k->lit < 0 ? &a->theme.danger : &a->theme.fg,
            x + (d - sx_text_width(a, a->font_heading, fit)) / 2, ty, fit);
    XftFont *f = sx_text_width(a, a->font, small) > room ? a->font_small : a->font;
    sx_text_fit_middle(a, f, small, room, fit, sizeof fit);
    sx_text(c, f, &a->theme.dim, x + (d - sx_text_width(a, f, fit)) / 2, ty + bh, fit);
}

static void size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_pt(w->win->app, 240);
}

enum { NOWHERE = -2, MIDDLE = -1 };
static int at(Cake *k, int x, int y)
{
    SxWidget *w = &k->base;
    int d = side(w);
    double r[4], dx = x + 0.5 - w->w / 2.0, dy = y + 0.5 - w->h / 2.0, cover, dist;
    radii(d, r);
    if (sqrt(dx * dx + dy * dy) < r[0])
        return MIDDLE;
    int i = slice_at(k->s, k->n, d, 0, dx, dy, &cover, &dist);
    return i >= 0 ? i : NOWHERE;
}

static void light(Cake *k, int i)
{
    if (k->lit == i)
        return;
    k->lit = i;
    again(k);
}

static void motion(SxWidget *w, int x, int y)
{
    Cake *k = (Cake *) w;
    int i = at(k, x, y), was = k->lit;
    light(k, i < 0 ? -1 : i);
    if (k->lit != was && k->on_hover)
        k->on_hover(w, k->lit, k->hover_data);
}

static void press(SxWidget *w, int x, int y, int button)
{
    Cake *k = (Cake *) w;
    k->down = button == 1 ? at(k, x, y) : NOWHERE;
}

static void release(SxWidget *w, int x, int y, int inside)
{
    Cake *k = (Cake *) w;
    int i = inside ? at(k, x, y) : NOWHERE;
    if (i == NOWHERE || i != k->down)
        return;
    k->clicked = i;
    sx_widget_changed(w);
}

static void destroy(SxWidget *w)
{
    Cake *k = (Cake *) w;
    if (k->img)
        sx_image_free(k->img);
    free(k->s);
}

static const SxClass CAKE = { .name = "cake", .paint = paint, .size = size, .press = press, .release = release,
                              .motion = motion, .destroy = destroy };

SxWidget *sx_cake_new(SxWindow *win)
{
    Cake *k = calloc(1, sizeof *k);
    k->base.cls = &CAKE;
    k->base.visible = 1;
    k->lit = k->clicked = -1;
    k->down = NOWHERE;
    sx_window_add(win, &k->base);
    return &k->base;
}

void sx_cake_set(SxWidget *w, const SxSlice *s, int n, const char *big, const char *small, int warn)
{
    Cake *k = (Cake *) w;
    Slice *mine = calloc((size_t) (n > 0 ? n : 1), sizeof *mine);
    if (!mine)
        return;
    int lit = -1;
    for (int i = 0; i < n; i++) {
        snprintf(mine[i].name, sizeof mine[i].name, "%s", s[i].name ? s[i].name : "");
        snprintf(mine[i].note, sizeof mine[i].note, "%s", s[i].note ? s[i].note : "");
        mine[i].kind = s[i].kind;
        mine[i].inner = s[i].inner >= 0 && s[i].inner < n && s[i].inner != i ? s[i].inner : -1;
        if (mine[i].inner >= 0)
            mine[mine[i].inner].out = 1;
        mine[i].color_no = s[i].color;
        mine[i].to = s[i].size > 0 ? s[i].size : 0;
        /* still counting: what's under the mouse stays lit though its place changed */
        if (k->lit >= 0 && mine[i].kind == k->s[k->lit].kind && !strcmp(mine[i].name, k->s[k->lit].name) &&
            (mine[i].inner < 0) == (k->s[k->lit].inner < 0))
            lit = i;
    }
    free(k->s);
    k->s = mine;
    k->n = n;
    k->lit = lit;
    k->down = NOWHERE;
    snprintf(k->big, sizeof k->big, "%s", big ? big : "");
    snprintf(k->small, sizeof k->small, "%s", small ? small : "");
    k->warn = warn;
    angles(k);
    colours(k);
    again(k);
}

int sx_cake_clicked(SxWidget *w)
{
    return ((Cake *) w)->clicked;
}

void sx_cake_on_hover(SxWidget *w, void (*cb)(SxWidget *w, int slice, void *data), void *data)
{
    ((Cake *) w)->on_hover = cb;
    ((Cake *) w)->hover_data = data;
}

void sx_cake_light(SxWidget *w, int slice)
{
    Cake *k = (Cake *) w;
    light(k, slice >= 0 && slice < k->n ? slice : -1);
}

int sx_cake_color(SxWidget *w, int slice, XRenderColor *out)
{
    Cake *k = (Cake *) w;
    if (slice < 0 || slice >= k->n)
        return 0;
    *out = k->s[slice].color.color;
    out->alpha = 0xffff;
    return 1;
}
