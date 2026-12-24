/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The colour wheel (show where Mono, Analogous … come from). A disc of every colour: red at the
 * top, the hues going round clockwise, white in the middle and full colour at the edge; beside it
 * a bar from full colour down to black. On the disc a dot for each of the three colours, in its own
 * colour, with thin lines between them: complementary is a line across, triadic a triangle,
 * analogous three neighbours. The bar is for the dot last touched (it has a ring): how bright.
 *
 *   sx_wheel_new(win)                 the widget (150 pt, and the bar)
 *   sx_wheel_set(w, colors)           the three colours ("#rrggbb"), dots where they are
 *   sx_wheel_moved(w, &which, out)    after its on_change: which dot was moved (0 yours, 1, 2)
 *                                     and its colour now
 *
 * Press on a dot and drag it: round for the hue, in or out for how strong (the middle is white);
 * a press on the disc elsewhere takes dot 1 (yours) there; the bar, pressed or dragged, makes the
 * dot last touched brighter or darker. Worked out in HSV (hue, saturation, value): the disc is
 * hue and saturation at full value, the bar the value. */
#include "slynx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define GAP 10.5                          /* between the disc and the bar */
#define BAR 12                          /* the bar's width */

typedef struct {
    SxWidget base;
    SxImage *disc;
    int disc_px;                    /* the size it was made for */
    SxImage *bar;
    int bar_w, bar_h;               /* the bar as made: its size, and the dot's hue and saturation */
    double bar_hue, bar_sat;
    char col[3][8];
    double hue[3], sat[3], val[3];
    int has;
    int which;                      /* the dot being moved, -1 none */
    int on_bar;                     /* … by the bar */
    int sel;                        /* the dot the bar is for: the one last touched */
} Wheel;

static void hsv_rgb(double h, double s, double v, double *r, double *g, double *b)
{
    double hh = fmod(fmod(h, 360) + 360, 360) / 60, x = 1 - fabs(fmod(hh, 2) - 1);
    double rr = 0, gg = 0, bb = 0;
    switch ((int) hh) {
    case 0: rr = 1, gg = x; break;
    case 1: rr = x, gg = 1; break;
    case 2: gg = 1, bb = x; break;
    case 3: gg = x, bb = 1; break;
    case 4: rr = x, bb = 1; break;
    default: rr = 1, bb = x; break;
    }
    *r = v * (1 - s * (1 - rr));            /* white → the pure hue by s, → black by v */
    *g = v * (1 - s * (1 - gg));
    *b = v * (1 - s * (1 - bb));
}

static int hex_hsv(const char *hex, double *h, double *s, double *v)
{
    unsigned r, g, b;
    if (!hex || sscanf(hex, "#%02x%02x%02x", &r, &g, &b) != 3)
        return 0;
    double R = r / 255.0, G = g / 255.0, B = b / 255.0;
    double mx = fmax(R, fmax(G, B)), mn = fmin(R, fmin(G, B)), d = mx - mn;
    *v = mx;
    *s = mx > 0 ? d / mx : 0;
    if (d <= 0)
        *h = 0;
    else if (mx == R)
        *h = 60 * fmod((G - B) / d, 6);
    else if (mx == G)
        *h = 60 * ((B - R) / d + 2);
    else
        *h = 60 * ((R - G) / d + 4);
    if (*h < 0)
        *h += 360;
    return 1;
}

static void hsv_hex(double h, double s, double v, char out[8])
{
    double r, g, b;
    hsv_rgb(h, s, v, &r, &g, &b);
    snprintf(out, 8, "#%02x%02x%02x", (int) lround(r * 255), (int) lround(g * 255), (int) lround(b * 255));
}

static uint32_t argb(double r, double g, double b, double alpha)    /* premultiplied, as XRender takes it */
{
    return (unsigned) lround(alpha * 255) << 24 | (unsigned) lround(r * alpha * 255) << 16 |
           (unsigned) lround(g * alpha * 255) << 8 | (unsigned) lround(b * alpha * 255);
}

/* the disc's size and middle, the bar's place */
static void geometry(SxWidget *w, int *d, double *cx, double *cy, double *ro, int *bx, int *by, int *bw)
{
    SxApp *a = w->win->app;
    int gap = sx_pt(a, GAP);
    *bw = sx_pt(a, BAR);
    *d = w->h < w->w - gap - *bw ? w->h : w->w - gap - *bw;
    *cx = w->x + *d / 2.0;          /* at the left, like every control */
    *cy = w->y + w->h / 2.0;
    *ro = *d / 2.0 - 1;
    *bx = w->x + *d + gap;
    *by = w->y + (w->h - *d) / 2;
}

static void make_disc(Wheel *wh, int d)
{
    if (wh->disc && wh->disc_px == d)
        return;
    if (wh->disc)
        sx_image_free(wh->disc);
    uint32_t *px = calloc((size_t) d * d, sizeof *px);
    if (!px)
        return;
    double c = d / 2.0, ro = d / 2.0 - 1;
    for (int y = 0; y < d; y++)
        for (int x = 0; x < d; x++) {
            double dx = x + 0.5 - c, dy = y + 0.5 - c, r = sqrt(dx * dx + dy * dy);
            double a = fmin(1, ro - r + 0.5);                       /* a soft edge */
            if (a <= 0)
                continue;
            double h = atan2(dx, -dy) * 180 / M_PI, R, G, B;          /* 0 at the top, clockwise */
            hsv_rgb(h, fmin(1, r / ro), 1, &R, &G, &B);
            px[y * d + x] = argb(R, G, B, a);
        }
    wh->disc = sx_image_new(wh->base.win->app, px, d, d);
    wh->disc_px = d;
    free(px);
}

static void make_bar(Wheel *wh, int bw, int bh, double hue, double sat)
{
    if (wh->bar && wh->bar_w == bw && wh->bar_h == bh && wh->bar_hue == hue && wh->bar_sat == sat)
        return;
    if (wh->bar)
        sx_image_free(wh->bar);
    wh->bar = NULL;
    uint32_t *px = calloc((size_t) bw * bh, sizeof *px);
    if (!px)
        return;
    for (int y = 0; y < bh; y++) {
        double r, g, b;
        hsv_rgb(hue, sat, 1 - (double) y / (bh > 1 ? bh - 1 : 1), &r, &g, &b);
        for (int x = 0; x < bw; x++)
            px[y * bw + x] = argb(r, g, b, 1);
    }
    wh->bar = sx_image_new(wh->base.win->app, px, bw, bh);
    wh->bar_w = bw, wh->bar_h = bh, wh->bar_hue = hue, wh->bar_sat = sat;
    free(px);
}

static void dot_at(SxWidget *w, int i, double *x, double *y)
{
    Wheel *wh = (Wheel *) w;
    int d, bx, by, bw;
    double cx, cy, ro;
    geometry(w, &d, &cx, &cy, &ro, &bx, &by, &bw);
    double r = wh->sat[i] * ro, t = wh->hue[i] * M_PI / 180;
    *x = cx + r * sin(t);
    *y = cy - r * cos(t);
}

static void wheel_paint(SxWidget *w, SxCanvas *c)
{
    Wheel *wh = (Wheel *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int d, bx, by, bw;
    double cx, cy, ro;
    geometry(w, &d, &cx, &cy, &ro, &bx, &by, &bw);
    if (d < 20)
        return;
    make_disc(wh, d);
    if (wh->disc)
        sx_image_draw(c, wh->disc, w->x, by, d, d);
    int k = wh->sel;                            /* the bar: the dot last touched, grey before any */
    make_bar(wh, bw, d, wh->has ? wh->hue[k] : 0, wh->has ? wh->sat[k] : 0);
    sx_fill(c, &t->border, bx - 1, by - 1, bw + 2, d + 2);
    if (wh->bar)
        sx_image_draw(c, wh->bar, bx, by, bw, d);
    if (!wh->has)
        return;
    int my = by + (int) lround((1 - wh->val[k]) * (d - 1)), mh = sx_pt(a, 1.5) > 1 ? sx_pt(a, 1.5) : 2;
    sx_fill(c, &t->bg, bx - sx_pt(a, 2.25), my - mh, bw + 2 * sx_pt(a, 2.25), 3 * mh);     /* how bright: across */
    sx_fill(c, &t->fg, bx - sx_pt(a, 2.25), my - mh / 2, bw + 2 * sx_pt(a, 2.25), mh);
    double x[3], y[3];
    for (int i = 0; i < 3; i++)
        dot_at(w, i, &x[i], &y[i]);
    for (int i = 0; i < 3; i++)                 /* the shape: a line, a triangle …, dark edged (the white middle) */
        sx_line(c, &t->bg, x[i], y[i], x[(i + 1) % 3], y[(i + 1) % 3], sx_pt(a, 2.25));
    for (int i = 0; i < 3; i++)
        sx_line(c, &t->fg, x[i], y[i], x[(i + 1) % 3], y[(i + 1) % 3], sx_pt(a, 0.75));
    double r = sx_pt(a, 6);
    for (int i = 2; i >= 0; i--) {              /* yours (the accent) on top, bigger, a thick ring */
        XftColor col;
        double ri = i ? r : r * 1.3, edge = ri + sx_pt(a, i ? 1.5 : 3);
        if (i == k) {                           /* the bar's: one more ring, apart */
            sx_circle(c, &t->fg, x[i], y[i], edge + sx_pt(a, 3.75));
            sx_circle(c, &t->bg, x[i], y[i], edge + sx_pt(a, 2.25));
        }
        sx_circle(c, &t->bg, x[i], y[i], edge + sx_pt(a, 0.75));
        sx_circle(c, &t->fg, x[i], y[i], edge);
        if (XftColorAllocName(a->dpy, a->visual, a->cmap, wh->col[i], &col)) {
            sx_circle(c, &col, x[i], y[i], ri);
            XftColorFree(a->dpy, a->visual, a->cmap, &col);
        }
    }
}

static void wheel_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = sx_pt(a, 150) + sx_pt(a, GAP) + sx_pt(a, BAR);
    *height = sx_pt(a, 150);
}

static void wheel_drag(SxWidget *w, int x, int y)
{
    Wheel *wh = (Wheel *) w;
    if (wh->which < 0 || !wh->has)
        return;
    int i = wh->which, d, bx, by, bw;
    double cx, cy, ro;
    geometry(w, &d, &cx, &cy, &ro, &bx, &by, &bw);
    if (wh->on_bar) {
        wh->val[i] = fmin(1, fmax(0, 1 - (double) (y + w->y - by) / (d > 1 ? d - 1 : 1)));
    } else {
        double dx = x + w->x - cx, dy = y + w->y - cy, r = hypot(dx, dy);
        if (r > 0.5) {                          /* right in the middle: no hue to read, it stays */
            double h = atan2(dx, -dy) * 180 / M_PI;
            wh->hue[i] = h < 0 ? h + 360 : h;
        }
        wh->sat[i] = fmin(1, r / ro);
    }
    hsv_hex(wh->hue[i], wh->sat[i], wh->val[i], wh->col[i]);
    sx_widget_redraw(w);
    sx_widget_changed(w);
}

static void wheel_press(SxWidget *w, int x, int y, int button)
{
    Wheel *wh = (Wheel *) w;
    if (button != Button1 || !wh->has)
        return;
    SxApp *a = w->win->app;
    int d, bx, by, bw;
    double cx, cy, ro;
    geometry(w, &d, &cx, &cy, &ro, &bx, &by, &bw);
    int X = x + w->x, Y = y + w->y;
    wh->which = -1;
    wh->on_bar = 0;
    if (X >= bx - sx_pt(a, 3) && X <= bx + bw + sx_pt(a, 3) && Y >= by - sx_pt(a, 3) && Y <= by + d + sx_pt(a, 3)) {
        wh->which = wh->sel;                    /* the bar: the dot last touched */
        wh->on_bar = 1;
        wheel_drag(w, x, y);
        return;
    }
    double best = sx_pt(a, 10.5), px, py;
    for (int i = 0; i < 3; i++) {
        dot_at(w, i, &px, &py);
        double dist = hypot(X - px, Y - py);
        if (dist <= best)
            best = dist, wh->which = i;
    }
    if (wh->which < 0) {                        /* on the disc elsewhere: your colour goes there */
        if (hypot(X - cx, Y - cy) > ro + sx_pt(a, 3))
            return;
        wh->which = 0;
    }
    wh->sel = wh->which;
    wheel_drag(w, x, y);
}

static void wheel_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    ((Wheel *) w)->which = -1;
    ((Wheel *) w)->on_bar = 0;
}

static void wheel_destroy(SxWidget *w)
{
    Wheel *wh = (Wheel *) w;
    if (wh->disc)
        sx_image_free(wh->disc);
    if (wh->bar)
        sx_image_free(wh->bar);
}

static const SxClass WHEEL = { .name = "wheel", .paint = wheel_paint, .size = wheel_size, .press = wheel_press,
                               .drag = wheel_drag, .release = wheel_release, .destroy = wheel_destroy };

SxWidget *sx_wheel_new(SxWindow *win)
{
    Wheel *wh = calloc(1, sizeof *wh);
    wh->base.cls = &WHEEL;
    wh->base.visible = 1;
    wh->which = -1;
    sx_window_add(win, &wh->base);
    return &wh->base;
}

void sx_wheel_set(SxWidget *w, const char colors[3][8])
{
    Wheel *wh = (Wheel *) w;
    wh->has = 1;
    for (int i = 0; i < 3; i++) {
        if (i == wh->which)                     /* being moved: the hand leads, the others follow */
            continue;
        double h, s, v;
        if (!hex_hsv(colors[i], &h, &s, &v)) {
            wh->has = 0;
            continue;
        }
        memcpy(wh->col[i], colors[i], 8);
        if (v > 0.004) {                        /* black has no hue or strength: they stay where they were */
            if (s > 0.004)                      /* grey has no hue */
                wh->hue[i] = h;
            wh->sat[i] = s;
        }
        wh->val[i] = v;
    }
    sx_widget_redraw(w);
}

int sx_wheel_moved(SxWidget *w, int *which, char out[8])
{
    Wheel *wh = (Wheel *) w;
    if (wh->which < 0)
        return 0;
    *which = wh->which;
    memcpy(out, wh->col[wh->which], 8);
    return 1;
}
