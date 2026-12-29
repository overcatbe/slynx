/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The persona's portrait at the top right of the chat: its picture cut round (or the first letter of
 * its name), and a ring around it while the model works, pulsing slowly:
 *
 *   thinking   the theme's theme-color2, else orange
 *   writing    the theme's accent colour
 *   loading    its dim colour, slower (a model is starting)
 *   painting   its theme-color3, else purple (a picture is being made)
 *   speaking   its ok colour, else green (its voice is being made, or plays)
 *
 * The colours follow the theme: read again when it changes.
 *
 * Quiet: no ring and no timer at all. Only while the ring shows, the portrait alone is drawn again
 * about 25 times a second. A ↓ in its corner says an answer is ready further down the chat (you had
 * scrolled up); a click on it is the widget's change. */
#define _GNU_SOURCE
#include "face.h"
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define TICK_MS 40

typedef struct {
    SxWidget base;
    double size;                    /* pt */
    SxImage *im;                    /* the picture, round; NULL: the letter */
    char letter[8], *path;
    unsigned long long tint;        /* the theme's colours it was made in */
    int state, badge;
    double phase;
    int timer;                      /* sx_after id while the ring pulses, 0 none */
    int have_colours;
    char spec[4][16];               /* what they were made from: made again when the theme changes */
    XftColor col[4];                /* RING_* */
} Face;

enum { RING_THINKING, RING_LOADING, RING_PAINTING, RING_SPEAKING };

static int ring(SxWidget *w) { return sx_pt(w->win->app, 3.75); }

/* a colour of the theme ("#rrggbb"), else the default */
static void ring_spec(const char *name, const char *dflt, char *out, size_t n)
{
    const char *v = name ? sx_theme_get(name) : NULL;
    snprintf(out, n, "%s", v && *v == '#' && strlen(v) == 7 ? v : dflt);
}

static void colours(Face *f)
{
    static const struct { const char *name, *dflt; } FROM[4] = {
        [RING_THINKING] = { "theme-color2", "#e08a1e" }, [RING_LOADING] = { "dim", "#8a8a8a" },
        [RING_PAINTING] = { "theme-color3", "#b05cff" }, [RING_SPEAKING] = { "ok", "#2fbf71" },
    };
    SxApp *a = f->base.win->app;
    for (int i = 0; i < 4; i++) {
        char spec[16];
        ring_spec(FROM[i].name, FROM[i].dflt, spec, sizeof spec);
        if (f->have_colours && !strcmp(spec, f->spec[i]))
            continue;
        if (f->have_colours)
            XftColorFree(a->dpy, a->visual, a->cmap, &f->col[i]);
        snprintf(f->spec[i], sizeof f->spec[i], "%s", spec);
        if (!XftColorAllocName(a->dpy, a->visual, a->cmap, spec, &f->col[i]))
            XftColorAllocName(a->dpy, a->visual, a->cmap, FROM[i].dflt, &f->col[i]);
    }
    f->have_colours = 1;
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Face *f = (Face *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    double cx = w->x + w->w / 2.0, cy = w->y + w->h / 2.0, outer = w->w / 2.0;
    int r = ring(w), inner = w->w - 2 * (r + 1);
    if (f->state != FACE_QUIET) {
        colours(f);
        const XftColor *col = f->state == FACE_THINKING ? &f->col[RING_THINKING]
                              : f->state == FACE_LOADING ? &f->col[RING_LOADING]
                              : f->state == FACE_PAINTING ? &f->col[RING_PAINTING]
                              : f->state == FACE_SPEAKING ? &f->col[RING_SPEAKING] : &t->accent;
        double glow = 0.5 + 0.5 * sin(f->phase);
        XftColor mixed, bg = t->bg;
        sx_color_mix(a, &bg, col, (int) (25 + 75 * glow), &mixed);     /* fades in and out */
        double width = 1.5 + (r - 1.5) * glow;                         /* and breathes */
        sx_circle(c, &mixed, cx, cy, outer);
        sx_circle(c, &t->bg, cx, cy, outer - width);
        XftColorFree(a->dpy, a->visual, a->cmap, &mixed);
    }
    int ix = w->x + r + 1, iy = w->y + r + 1;
    if (f->im && f->tint != sx_theme_tint(a)) {     /* another theme: ours are in its colours */
        sx_image_free(f->im);
        f->im = face_round_image(a, f->path, inner);
        f->tint = sx_theme_tint(a);
    }
    if (f->im) {
        sx_image_draw(c, f->im, ix, iy, inner, inner);
    } else {
        sx_circle(c, &t->sidebar, cx, cy, inner / 2.0);
        XftFont *font = a->font_heading;
        int tw = sx_text_width(a, font, f->letter);
        sx_text(c, font, &t->dim, (int) (cx - tw / 2.0), (int) (cy - sx_font_height(font) / 2.0), f->letter);
    }
    if (f->badge) {                 /* ↓ in the corner */
        int side = w->w * 38 / 100;
        double bx = w->x + w->w - side / 2.0 - 1, by = w->y + w->h - side / 2.0 - 1;
        sx_circle(c, &t->accent, bx, by, side / 2.0);
        const char *arrow = "↓";
        int tw = sx_text_width(a, a->font_bold, arrow);
        sx_text(c, a->font_bold, &t->accent_text, (int) (bx - tw / 2.0), (int) (by - sx_font_height(a->font_bold) / 2.0),
                arrow);
    }
}

static void size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_pt(w->win->app, ((Face *) w)->size);
}

static void press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    (void) y;
    if (button == 1 && ((Face *) w)->badge)
        sx_widget_changed(w);
}

static void stop_timer(Face *f)
{
    if (f->timer)
        sx_after_cancel(f->base.win->app, f->timer);
    f->timer = 0;
}

static void destroy(SxWidget *w)
{
    Face *f = (Face *) w;
    stop_timer(f);
    free(f->path);
    if (f->im)
        sx_image_free(f->im);
    if (f->have_colours) {
        SxApp *a = w->win->app;
        for (int i = 0; i < 4; i++)
            XftColorFree(a->dpy, a->visual, a->cmap, &f->col[i]);
    }
}

static const SxClass FACE = { .name = "portrait", .paint = paint, .size = size, .press = press, .destroy = destroy };

SxWidget *face_new(SxWindow *win, double size)
{
    Face *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    f->base.cls = &FACE;
    f->base.visible = 1;
    f->size = size;
    sx_window_add(win, &f->base);
    return &f->base;
}

/* the picture as a round one: the middle square, made small, the corners see-through (a soft edge) */
SxImage *face_round_image(SxApp *a, const char *path, int d)
{
    int w, h;
    uint32_t *px = sx_pic_pixels(path, 2 * d, &w, &h);
    if (!px)
        return NULL;
    sx_pic_stencil(a, px, w, h);
    int side = w < h ? w : h, x0 = (w - side) / 2, y0 = (h - side) / 2;
    uint32_t *sq = malloc((size_t) side * (size_t) side * 4);
    if (!sq) {
        free(px);
        return NULL;
    }
    for (int y = 0; y < side; y++)
        memcpy(sq + (size_t) y * (size_t) side, px + (size_t) (y0 + y) * (size_t) w + x0, (size_t) side * 4);
    free(px);
    int sw = side, sh = side;
    sq = sx_pic_fit(sq, &sw, &sh, d);
    double c = sw / 2.0, rad = sw / 2.0;
    for (int y = 0; y < sh; y++)
        for (int x = 0; x < sw; x++) {
            double dx = x + 0.5 - c, dy = y + 0.5 - c, dist = sqrt(dx * dx + dy * dy);
            double keep = rad - dist + 0.5;          /* 1 inside, 0 outside, a pixel of edge between */
            if (keep >= 1)
                continue;
            uint32_t p = sq[(size_t) y * (size_t) sw + x];
            uint32_t al = keep <= 0 ? 0 : (uint32_t) ((p >> 24) * keep);
            sq[(size_t) y * (size_t) sw + x] = al << 24 | (p & 0xffffff);
        }
    SxImage *im = sx_image_new(a, sq, sw, sh);
    free(sq);
    return im;
}

void face_set(SxWidget *w, const char *picture, const char *name)
{
    Face *f = (Face *) w;
    SxApp *a = w->win->app;
    if (f->im)
        sx_image_free(f->im);
    int inner = sx_pt(a, f->size) - 2 * (ring(w) + 1);
    f->im = picture && *picture ? face_round_image(a, picture, inner) : NULL;
    f->tint = sx_theme_tint(a);
    char *was = f->path;
    f->path = strdup(picture ? picture : "");
    free(was);
    *f->letter = 0;
    if (name && *name) {            /* the whole first character (UTF-8) */
        int n = 1;
        while (name[n] && ((unsigned char) name[n] & 0xc0) == 0x80 && n < 4)
            n++;
        memcpy(f->letter, name, (size_t) n);
        f->letter[n] = 0;
    }
    sx_widget_redraw(w);
}

static void tick(SxApp *app, void *data)
{
    (void) app;
    Face *f = data;
    f->timer = 0;
    if (f->state == FACE_QUIET)
        return;
    f->phase += f->state == FACE_LOADING ? 0.04 : 0.1;
    sx_widget_redraw(&f->base);
    f->timer = sx_after(f->base.win->app, TICK_MS, tick, f);
}

void face_state(SxWidget *w, int state)
{
    Face *f = (Face *) w;
    if (state == f->state)
        return;
    f->state = state;
    if (state == FACE_QUIET) {
        stop_timer(f);
    } else if (!f->timer) {
        f->timer = sx_after(w->win->app, TICK_MS, tick, f);
    }
    sx_widget_redraw(w);
}

void face_badge(SxWidget *w, int on)
{
    Face *f = (Face *) w;
    if (f->badge == !!on)
        return;
    f->badge = !!on;
    sx_widget_redraw(w);
}

int face_has_badge(SxWidget *w)
{
    return ((Face *) w)->badge;
}
