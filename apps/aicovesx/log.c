/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The strip at the bottom: what's happening, the newest lines, in the monospace font like a terminal.
 * AIcoveSX's own steps (starting a model, an answer and its speed, errors) with the time in front;
 * llama-server's own log lines (followed while its file grows) quieter, without their timestamps.
 * The last 400 lines are kept; the wheel scrolls back through them. Drag over lines to choose them,
 * Ctrl+C copies them; right-click: Copy (the chosen ones), Copy this line, Copy all.
 * Following the file costs one stat() a second; it's only read when it grew. */
#define _GNU_SOURCE
#include "log.h"
#include <X11/keysym.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>

#define KEEP 400

typedef struct {
    SxWidget base;
    int rows;
    char *line[KEEP];
    char server[KEEP];              /* the line came from llama-server's log (drawn quieter) */
    int n, first;                   /* a ring: n lines from first */
    int back;                       /* scrolled back this many lines (0: the newest) */
    XftFont *mono;
    int mono_own;                   /* opened here, not the theme's small one */
    char path[1100];                /* the file followed ("" none) */
    off_t at;                       /* read up to here */
    char partial[1024];             /* a line not ended yet */
    int timer;
    int sel_a, sel_b;               /* the lines chosen (from the oldest kept, 0 …), -1 none */
    int menu_line;                  /* the line a right-click was on */
} Log;

static XftFont *mono(Log *l)
{
    SxApp *a = l->base.win->app;
    static unsigned seen;               /* the fonts_serial it was opened at */
    if (l->mono && seen != a->fonts_serial) {
        if (l->mono_own)
            XftFontClose(a->dpy, l->mono);
        l->mono = NULL;
    }
    if (!l->mono) {
        seen = a->fonts_serial;
        const char *spec = sx_theme_get("font-mono");
        l->mono = sx_font_open(l->base.win->app, spec && *spec ? spec : "monospace");
        l->mono_own = l->mono != NULL;
        if (!l->mono)
            l->mono = l->base.win->app->font_small;
    }
    return l->mono;
}

static int pad(SxApp *a) { return sx_space(a, SX_TO_LABEL); }

int log_height(SxWidget *w)
{
    Log *l = (Log *) w;
    return l->rows * sx_font_height(mono(l)) + pad(w->win->app);
}

int log_row_height(SxWidget *w)
{
    return sx_font_height(mono((Log *) w));
}

void log_set_rows(SxWidget *w, int rows)
{
    Log *l = (Log *) w;
    l->rows = rows < 1 ? 1 : rows > 60 ? 60 : rows;
    sx_widget_redraw(w);
}

static void push(Log *l, const char *text, int server)
{
    int i = (l->first + l->n) % KEEP;
    if (l->n == KEEP) {             /* full: the oldest goes */
        free(l->line[l->first]);
        l->first = (l->first + 1) % KEEP;
        l->n--;
        i = (l->first + l->n) % KEEP;
        if (l->sel_a >= 0 && (--l->sel_a < 0 || --l->sel_b < 0))   /* the chosen ones move up with it */
            l->sel_a = l->sel_b = -1;
    }
    l->line[i] = strdup(text);
    l->server[i] = (char) server;
    l->n++;
    if (l->back)                    /* scrolled back: stay on the same lines */
        l->back++;
}

void log_add(SxWidget *w, const char *fmt, ...)
{
    Log *l = (Log *) w;
    char msg[900], line[1000];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(msg, sizeof msg, fmt, ap);
    va_end(ap);
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char when[16];
    strftime(when, sizeof when, "%H:%M:%S", &tm);
    snprintf(line, sizeof line, "%s  %s", when, msg);
    push(l, line, 0);
    sx_widget_redraw(w);
}

/* a llama-server line: its own timestamp ("0.05.020.538 I ") left out */
static void server_line(Log *l, const char *s)
{
    const char *p = s;
    while (*p && (*p == '.' || (*p >= '0' && *p <= '9')))
        p++;
    if (p > s && *p == ' ' && p[1] && p[2] == ' ')
        p += 3;
    else
        p = s;
    if (!*p)
        return;
    char line[1100];
    snprintf(line, sizeof line, "          %s", p);
    push(l, line, 1);
}

static void read_more(Log *l)
{
    struct stat st;
    if (!*l->path || stat(l->path, &st) != 0)
        return;
    if (st.st_size < l->at) {       /* started anew (the file was emptied): from its start */
        l->at = 0;
        *l->partial = 0;
    }
    if (st.st_size == l->at)
        return;
    FILE *f = fopen(l->path, "re");
    if (!f)
        return;
    if (fseeko(f, l->at, SEEK_SET) == 0) {
        char buf[8192];
        size_t got;
        while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
            l->at += (off_t) got;
            for (size_t i = 0; i < got; i++) {
                size_t k = strlen(l->partial);
                if (buf[i] == '\n') {
                    server_line(l, l->partial);
                    *l->partial = 0;
                } else if (buf[i] != '\r' && k < sizeof l->partial - 1) {
                    l->partial[k] = buf[i];
                    l->partial[k + 1] = 0;
                }
            }
        }
    }
    fclose(f);
    sx_widget_redraw(&l->base);
}

static void tick(SxApp *app, void *data)
{
    Log *l = data;
    read_more(l);
    l->timer = sx_after(app, 1000, tick, l);
}

void log_follow(SxWidget *w, const char *path)
{
    Log *l = (Log *) w;
    snprintf(l->path, sizeof l->path, "%s", path);
    struct stat st;                 /* only what comes from now on */
    l->at = stat(path, &st) == 0 ? st.st_size : 0;
    if (!l->timer)
        l->timer = sx_after(w->win->app, 1000, tick, l);
}

void log_restart(SxWidget *w)
{
    Log *l = (Log *) w;
    l->at = 0;
    *l->partial = 0;
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Log *l = (Log *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->sidebar, w->x, w->y, w->w, w->h);
    XftFont *f = mono(l);
    int lh = sx_font_height(f), p = pad(a), y = w->y + p / 2;
    int show = l->n < l->rows ? l->n : l->rows;
    int from = l->n - show - l->back;
    if (from < 0)
        from = 0;
    int lo = l->sel_a < l->sel_b ? l->sel_a : l->sel_b, hi = l->sel_a < l->sel_b ? l->sel_b : l->sel_a;
    for (int k = 0; k < show; k++) {
        int i = (l->first + from + k) % KEEP;
        char fit[1100];
        if (lo >= 0 && from + k >= lo && from + k <= hi) {   /* chosen: marked */
            XftColor mark;
            sx_color_mix(a, &t->sidebar, &t->accent, 30, &mark);
            sx_fill(c, &mark, w->x, y + k * lh, w->w, lh);
            XftColorFree(a->dpy, a->visual, a->cmap, &mark);
        }
        sx_text_fit(a, f, l->line[i], w->w - 2 * p, fit, sizeof fit);
        sx_text(c, f, l->server[i] ? &t->dim : &t->fg, w->x + p, y + k * lh, fit);
    }
}

static void size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 150);
    *height = log_height(w);
}

static int scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x;
    (void) y;
    Log *l = (Log *) w;
    int most = l->n > l->rows ? l->n - l->rows : 0, was = l->back;
    l->back -= dir;                 /* the wheel up: further back */
    if (l->back < 0)
        l->back = 0;
    if (l->back > most)
        l->back = most;
    sx_widget_redraw(w);
    return l->back != was;
}

/* lines lo … hi (from the oldest kept) to the clipboard, one a line */
static void copy_lines(Log *l, int lo, int hi)
{
    if (lo < 0 || hi >= l->n || lo > hi)
        return;
    size_t total = 1;
    for (int k = lo; k <= hi; k++)
        total += strlen(l->line[(l->first + k) % KEEP]) + 1;
    char *all = malloc(total), *o = all;
    if (!all)
        return;
    for (int k = lo; k <= hi; k++) {
        const char *s = l->line[(l->first + k) % KEEP];
        size_t n = strlen(s);
        memcpy(o, s, n);
        o += n;
        *o++ = '\n';
    }
    if (o > all)                        /* no newline after the last */
        o--;
    *o = 0;
    sx_clip_set(l->base.win->app, all, 0);
    free(all);
}

static void copy_chosen(Log *l)
{
    if (l->sel_a >= 0)
        copy_lines(l, l->sel_a < l->sel_b ? l->sel_a : l->sel_b, l->sel_a < l->sel_b ? l->sel_b : l->sel_a);
}

static void copy_sel(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    copy_chosen(data);
}

static void copy_line(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    Log *l = data;
    copy_lines(l, l->menu_line, l->menu_line);
}

static void copy_all(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    Log *l = data;
    copy_lines(l, 0, l->n - 1);
}

/* the line at y in the widget (from the oldest kept), -1 none */
static int line_at(Log *l, int y)
{
    SxApp *a = l->base.win->app;
    int lh = sx_font_height(mono(l)), p = pad(a);
    int show = l->n < l->rows ? l->n : l->rows;
    int from = l->n - show - l->back;
    if (from < 0)
        from = 0;
    int row = (y - p / 2) / (lh > 0 ? lh : 1);
    if (row < 0)
        row = 0;
    if (row >= show)
        row = show - 1;
    return show > 0 ? from + row : -1;
}

static void menu_done(SxMenu *m, void *data)
{
    (void) data;
    sx_menu_free(m);
}

static void press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    Log *l = (Log *) w;
    if (button == 1) {                  /* a line chosen, dragging chooses more */
        l->sel_a = l->sel_b = line_at(l, y);
        sx_widget_redraw(w);
        return;
    }
    if (button != 3)
        return;
    l->menu_line = line_at(l, y);
    SxMenu *m = sx_menu_new(w->win->app);
    if (l->sel_a >= 0)
        sx_menu_add(m, _("Copy"), copy_sel, w);
    if (l->menu_line >= 0)
        sx_menu_add(m, _("Copy this line"), copy_line, w);
    sx_menu_add(m, _("Copy all"), copy_all, w);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void drag(SxWidget *w, int x, int y)
{
    (void) x;
    Log *l = (Log *) w;
    if (l->sel_a < 0)
        return;
    int was = l->sel_b;
    l->sel_b = line_at(l, y);
    if (l->sel_b != was)
        sx_widget_redraw(w);
}

static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text;
    Log *l = (Log *) w;
    if ((ks == XK_c || ks == XK_C || ks == XK_Insert) && (state & ControlMask) && l->sel_a >= 0) {
        copy_chosen(l);
        return 1;
    }
    if (ks == XK_Escape && l->sel_a >= 0) {
        l->sel_a = l->sel_b = -1;
        sx_widget_redraw(w);
        return 1;
    }
    return 0;
}

static void destroy(SxWidget *w)
{
    Log *l = (Log *) w;
    if (l->timer)
        sx_after_cancel(w->win->app, l->timer);
    for (int k = 0; k < l->n; k++)
        free(l->line[(l->first + k) % KEEP]);
}

static const SxClass LOG = { .name = "log", .paint = paint, .size = size, .press = press, .drag = drag,
                             .key = key, .scroll = scroll, .destroy = destroy };

SxWidget *log_new(SxWindow *win, int rows)
{
    Log *l = calloc(1, sizeof *l);
    if (!l)
        return NULL;
    l->base.cls = &LOG;
    l->base.focusable = 1;              /* a click gives it the keyboard: Ctrl+C copies the chosen lines */
    l->sel_a = l->sel_b = l->menu_line = -1;
    l->base.visible = 1;
    l->rows = rows;
    sx_window_add(win, &l->base);
    return &l->base;
}
