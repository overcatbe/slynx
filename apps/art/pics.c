/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The picture, big; and the strip of earlier ones: squares in a row, newest first, the wheel or ← → go
 * along it. A square's picture is read when it's first seen, one at a time between the events, and let
 * go when it's far away. */
#define _GNU_SOURCE
#include "pics.h"
#include <X11/keysym.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>

/* ---- the big one ---- */
typedef struct {
    SxWidget base;
    char path[1400];
    SxImage *im;
    int box, tried;                 /* the size it was read for; a file that can't be read: once */
} View;

static void view_paint(SxWidget *w, SxCanvas *c)
{
    View *v = (View *) w;
    SxTheme *t = &w->win->app->theme;
    sx_rrect(c, &t->surface, w->x, w->y, w->w, w->h, sx_pt(w->win->app, 4.5));
    int box = w->w > w->h ? w->w : w->h;
    if (*v->path && box > 0 && (!v->tried || (v->im && box > v->box && v->im->w < w->w && v->im->h < w->h))) {
        if (v->im)
            sx_image_free(v->im);
        v->im = sx_pic_load(w->win->app, v->path, box);
        v->box = box;
        v->tried = 1;
    }
    if (v->im)
        sx_image_draw(c, v->im, w->x, w->y, w->w, w->h);
}

static void view_size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_pt(w->win->app, 225);
}

static void view_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y;
    if (inside && *((View *) w)->path)
        sx_widget_changed(w);
}

static void view_press(SxWidget *w, int x, int y, int button)
{
    (void) w; (void) x; (void) y; (void) button;
}

static void view_destroy(SxWidget *w)
{
    if (((View *) w)->im)
        sx_image_free(((View *) w)->im);
}

static const SxClass VIEW = { .name = "pic-view", .paint = view_paint, .size = view_size, .press = view_press,
                              .release = view_release, .destroy = view_destroy };

SxWidget *pic_view_new(SxWindow *win)
{
    View *v = calloc(1, sizeof *v);
    if (!v)
        return NULL;
    v->base.cls = &VIEW;
    v->base.visible = 1;
    sx_window_add(win, &v->base);
    return &v->base;
}

void pic_view_set(SxWidget *w, const char *path)
{
    View *v = (View *) w;
    if (!strcmp(v->path, path))
        return;
    snprintf(v->path, sizeof v->path, "%s", path);
    if (v->im)
        sx_image_free(v->im);
    v->im = NULL;
    v->tried = 0;
    sx_widget_redraw(w);
}

/* ---- the strip ---- */
typedef struct {
    char *path;
    SxImage *im;
    int tried;
} Pic;

typedef struct {
    SxWidget base;
    Pic *p;
    int n, sel, offset, timer;
    SxCallback menu;
    void *menu_data;
} Strip;

static int gap(Strip *s) { return sx_pt(s->base.win->app, 4.5); }
static int step(Strip *s) { return s->base.h + gap(s); }    /* a square and the gap after it */

static void clamp(Strip *s)
{
    int most = s->n * step(s) - gap(s) - s->base.w;
    s->offset = s->offset > most ? most : s->offset;
    s->offset = s->offset < 0 ? 0 : s->offset;
}

static void read_one(SxApp *app, void *data)
{
    Strip *s = data;
    s->timer = 0;
    if (s->base.h <= 0)
        return;
    int first = s->offset / step(s), last = (s->offset + s->base.w) / step(s), more = 0;
    for (int i = 0; i < s->n; i++) {
        Pic *p = &s->p[i];
        if (i < first - 40 || i > last + 40) {
            if (p->im)
                sx_image_free(p->im);
            p->im = NULL;
            p->tried = 0;
        } else if (i >= first && i <= last && !p->tried) {
            if (more++)
                continue;           /* the next one after the events */
            p->im = sx_pic_load(app, p->path, s->base.h);
            p->tried = 1;
        }
    }
    if (more > 1)
        s->timer = sx_after(app, 1, read_one, s);
    sx_widget_redraw(&s->base);
}

static void strip_paint(SxWidget *w, SxCanvas *c)
{
    Strip *s = (Strip *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int r = sx_pt(a, 3.75), missing = 0;
    clamp(s);
    sx_canvas_clip(c, w->x, w->y, w->w, w->h);
    if (!s->n) {
        const char *e = _("Empty");
        sx_text(c, a->font, &t->dim, w->x + (w->w - sx_text_width(a, a->font, e)) / 2,
                w->y + (w->h - sx_font_height(a->font)) / 2, e);
    }
    for (int i = s->offset / step(s); i < s->n; i++) {
        int x = w->x + i * step(s) - s->offset, line = sx_pt(a, 1.5), in = line + sx_pt(a, 0.75);
        if (x > w->x + w->w)
            break;
        sx_rrect(c, i == s->sel ? &t->accent : &t->surface, x, w->y, w->h, w->h, r);
        if (i == s->sel)
            sx_rrect(c, &t->surface, x + line, w->y + line, w->h - 2 * line, w->h - 2 * line, r - line);
        if (s->p[i].im)
            sx_image_draw(c, s->p[i].im, x + in, w->y + in, w->h - 2 * in, w->h - 2 * in);
        missing |= !s->p[i].tried;
    }
    sx_canvas_unclip(c);
    if (w->focus)
        sx_focus_ring(w, c, w->x, w->y, w->w, w->h);
    if (missing && !s->timer)
        s->timer = sx_after(a, 1, read_one, s);
}

static void strip_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 225);
    *height = sx_pt(w->win->app, 66);
}

static void choose(Strip *s, int i)
{
    if (i < 0 || i >= s->n)
        return;
    s->sel = i;
    int x = i * step(s);
    if (x < s->offset)
        s->offset = x;
    else if (x + s->base.h > s->offset + s->base.w)
        s->offset = x + s->base.h - s->base.w;
    sx_widget_redraw(&s->base);
    sx_widget_changed(&s->base);
}

static void strip_press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    Strip *s = (Strip *) w;
    int i = (x + s->offset) / step(s);
    if (i >= s->n || (x + s->offset) % step(s) >= w->h || (button != 1 && button != 3))
        return;
    if (i != s->sel || button == 1)
        choose(s, i);
    if (button == 3 && s->menu)
        s->menu(w, s->menu_data);
}

static int strip_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Strip *s = (Strip *) w;
    int was = s->offset;
    s->offset += dir * step(s);
    clamp(s);
    sx_widget_redraw(w);
    return s->offset != was;
}

static int strip_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    Strip *s = (Strip *) w;
    if (ks != XK_Left && ks != XK_Right && ks != XK_Home && ks != XK_End)
        return 0;
    choose(s, ks == XK_Home ? 0 : ks == XK_End ? s->n - 1 : ks == XK_Left ? s->sel - 1 : s->sel + 1);
    return 1;
}

static void forget(Strip *s)
{
    for (int i = 0; i < s->n; i++) {
        free(s->p[i].path);
        if (s->p[i].im)
            sx_image_free(s->p[i].im);
    }
    free(s->p);
    s->p = NULL;
    s->n = 0;
    s->sel = -1;
}

static void strip_destroy(SxWidget *w)
{
    Strip *s = (Strip *) w;
    if (s->timer)
        sx_after_cancel(w->win->app, s->timer);
    forget(s);
}

static const SxClass STRIP = { .name = "pic-strip", .paint = strip_paint, .size = strip_size, .press = strip_press,
                               .key = strip_key, .destroy = strip_destroy, .scroll = strip_scroll };

SxWidget *pic_strip_new(SxWindow *win)
{
    Strip *s = calloc(1, sizeof *s);
    if (!s)
        return NULL;
    s->base.cls = &STRIP;
    s->base.visible = s->base.focusable = 1;
    s->sel = -1;
    sx_window_add(win, &s->base);
    return &s->base;
}

static int newest(const void *a, const void *b)     /* their names are dates */
{
    return strcmp(*(char *const *) b, *(char *const *) a);
}

void pic_strip_load(SxWidget *w, const char *dir, const char *pick)
{
    Strip *s = (Strip *) w;
    char **v = NULL, path[1400];
    int n = 0, cap = 0;
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        const char *dot = strrchr(e->d_name, '.');
        if (*e->d_name == '.' || !dot || (strcmp(dot, ".png") && strcmp(dot, ".jpg")) ||
            !sx_fits(path, "%s/%s", dir, e->d_name))
            continue;
        if (n == cap) {
            char **more = realloc(v, sizeof *v * (size_t) (cap = cap ? cap * 2 : 64));
            if (!more)
                break;
            v = more;
        }
        v[n++] = strdup(path);
    }
    if (d)
        closedir(d);
    if (n)
        qsort(v, (size_t) n, sizeof *v, newest);
    Pic *p = calloc((size_t) n + 1, sizeof *p);
    int sel = -1;
    for (int i = 0; p && i < n; i++) {
        p[i].path = v[i];
        if (!strcmp(v[i], pick))
            sel = i;
        for (int k = 0; k < s->n; k++)      /* read already: kept */
            if (s->p[k].im && !strcmp(s->p[k].path, v[i])) {
                p[i].im = s->p[k].im;
                p[i].tried = 1;
                s->p[k].im = NULL;
                break;
            }
    }
    free(v);
    forget(s);
    s->p = p;
    s->n = p ? n : 0;
    s->sel = sel;
    if (sel == 0)
        s->offset = 0;
    sx_widget_redraw(w);
}

const char *pic_strip_path(SxWidget *w)
{
    Strip *s = (Strip *) w;
    return s->sel >= 0 && s->sel < s->n ? s->p[s->sel].path : "";
}

void pic_strip_on_menu(SxWidget *w, SxCallback cb, void *data)
{
    Strip *s = (Strip *) w;
    s->menu = cb;
    s->menu_data = data;
}
