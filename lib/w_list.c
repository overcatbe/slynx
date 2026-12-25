/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Choosing one of several: the list (a sidebar, for example) and the dropdown, whose open part is
 * a list in a popup window. */
#define _GNU_SOURCE                     /* program_invocation_short_name: whose widths */
#include "slynx.h"
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/time.h>


/* ---- list ------------------------------------------------------------------------------- */
#define LIST_MAX_ACTS 6
#define LIST_ACT 16.5           /* a row icon, pt (12 was hard to read) */
typedef struct {
    SxWidget base;
    char **items;
    int n, selected;
    int hot;                /* the row under the mouse, -1 for none */
    int choose_only;        /* in a dropdown: arrows only move, Enter or a click chooses */
    int floating;           /* lies over other widgets (search hits): paints its own background */
    SxWidget *owner;        /* the field it belongs to */
    int top;                /* the first row shown: more rows than fit, it scrolls */
    int bar_drag, bar_from, bar_top;    /* its bar held: where the press was, top then */
    int bar_hot;            /* the mouse by the bar: drawn wider, to grab */
    int follow_later;       /* the chosen row to be brought into view once it has a size */
    int keep_place;         /* sx_list_keep_place: new items keep where it's scrolled to (a list refreshed
                             * every few seconds: it never jumps while you aim at a row) */
    int col_w[12], n_cols;  /* rows with tabs: columns, each as wide as its widest entry (measured on paint) */
    int last_w;             /* the last column (after the last tab): its widest entry */
    int cols_measured;
    void (*on_menu)(SxWidget *w, int row, void *data);  /* a right click: on which row (-1: under them) */
    void *menu_data;
    /* row icons (sx_list_row_actions): per row, at its right end */
    struct RowActs {
        char *icon[LIST_MAX_ACTS], *tip[LIST_MAX_ACTS];
        int n;
    } *acts;                /* l->n of them, or NULL */
    SxListAction on_action;
    void *action_data;
    int hot_act;            /* the icon under the mouse in the hot row, -1 none */
    unsigned char *marks;   /* sx_list_row_mark: l->n of them, or NULL */
    XRenderColor (*tints)[4];   /* sx_list_row_tint: up to 4 colours a row (l->n of them), or NULL */
    unsigned char *n_tints;
    int multi;              /* sx_list_multi: Ctrl / Shift + click pick several rows */
    unsigned char *picked;  /* l->n of them (multi), or NULL */
    int anchor;             /* where a Shift range starts */
    int press_row;          /* multi: the row a plain press was on; dragged over others, they're picked */
    void (*on_activate)(SxWidget *w, int row, void *data);  /* a double click or Enter on a row */
    void *activate_data;
    struct timeval last_click;          /* the click before: a double click? */
    int last_row;
    int acts_hover;         /* sx_list_actions_on_hover: row icons only on the row under the mouse (and
                             * the chosen one), over the row's end, no room kept for them */
    /* the columns' widths, dragged at the edges between their names: 1 = SX_STORED pt, 0 = as wide as
     * their widest entry; kept per program and columns in ~/.local/state/slynx/columns */
    int user_w[12];
    int widths_read;        /* read from the file for these names */
    int edge_hot;           /* the edge (after column k) under the pointer, -1 none */
    int col_drag;           /* the column whose edge is held, -1 none */
    int drag_from_x, drag_from_w;
    struct timeval edge_click;          /* the press before on an edge: a double click? */
    int edge_click_k;
    Cursor arrows;
    int cursor_on;          /* we set the window's cursor (and take it back) */
    char *head;             /* sx_list_headers: the columns' names, tab between, a row above them */
    int sort_col, sort_desc;            /* the column sorted by (-1 none), and which way */
    void (*on_sort)(SxWidget *w, int col, int desc, void *data);
    void *sort_data;
    struct {
        char name[64];
        int size;
        SxImage *im;
    } icons[16];            /* loaded once */
    int n_icons;
} List;

/* a row's text with tabs between its columns: each part drawn at its column's left edge, cut to
 * its width if the list is too narrow; the last column gets the rest */
/* the columns' widths as drawn (all but the last); too wide for the list: the widest give way (cut
 * with …) until the last one has what it needs, up to a third of the width (Updates: a long version
 * doesn't push the words away) */
static void widths_read(List *l);

static void col_widths(List *l, int width, int cw_of[12])
{
    SxApp *a = l->base.win->app;
    if (!l->widths_read)
        widths_read(l);
    int gap = sx_pt(a, 18), used = 0;
    for (int i = 0; i < l->n_cols && i < 12; i++)
        used += (cw_of[i] = l->user_w[i] > 0 ? sx_pt(a, l->user_w[i] * SX_STORED) : l->col_w[i]) + gap;
    int want = l->last_w < width / 3 ? l->last_w : width / 3, least = sx_pt(a, 30);
    for (int over = used + want - width; over > 0;) {
        int widest = -1;                /* only the ones nobody sized give way */
        for (int i = 0; i < l->n_cols && i < 12; i++)
            if (!l->user_w[i] && cw_of[i] > least && (widest < 0 || cw_of[i] > cw_of[widest]))
                widest = i;
        if (widest < 0)
            break;
        int take = cw_of[widest] - least < over ? cw_of[widest] - least : over;
        if (take > cw_of[widest] / 4 + 1)
            take = cw_of[widest] / 4 + 1;   /* a bit at a time: the widest stay the widest */
        cw_of[widest] -= take;
        over -= take;
    }
}

/* ---- the widths kept: a line per program and its columns' names ----
 *   slynxmail|\tDate\tFrom\tSubject  0,90,240          (tabs in the names written as |) */
static void widths_file(char *out, size_t n)
{
    const char *x = getenv("XDG_STATE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/columns", x);
    else
        snprintf(out, n, "%s/.local/state/slynx/columns", h ? h : "/tmp");
}

static void widths_key(List *l, char *out, size_t n)
{
    snprintf(out, n, "%s|%s", program_invocation_short_name, l->head ? l->head : "");
    for (char *p = out; *p; p++)
        if (*p == '\t' || *p == '\n')
            *p = '|';
}

static void widths_read(List *l)
{
    l->widths_read = 1;
    memset(l->user_w, 0, sizeof l->user_w);
    if (!l->head)
        return;
    char path[1024], key[1200], line[1600];
    widths_file(path, sizeof path);
    widths_key(l, key, sizeof key);
    FILE *f = fopen(path, "r");
    size_t kl = strlen(key);
    while (f && fgets(line, sizeof line, f)) {
        if (strncmp(line, key, kl) || line[kl] != ' ')
            continue;
        char *p = line + kl + 1;
        for (int k = 0; k < 12 && *p && *p != '\n'; k++) {
            l->user_w[k] = (int) strtol(p, &p, 10);
            if (l->user_w[k] < 0 || l->user_w[k] > 4000)
                l->user_w[k] = 0;
            if (*p == ',')
                p++;
        }
        break;
    }
    if (f)
        fclose(f);
}

static void widths_write(List *l)
{
    char path[1024], tmp[1100], key[1200], line[1600];
    widths_file(path, sizeof path);
    widths_key(l, key, sizeof key);
    if (sx_mkdirs_for(path, 0700))
        return;
    snprintf(tmp, sizeof tmp, "%s.new", path);
    FILE *in = fopen(path, "r"), *out = fopen(tmp, "w");
    if (!out) {
        if (in)
            fclose(in);
        return;
    }
    size_t kl = strlen(key);
    while (in && fgets(line, sizeof line, in))         /* the others' lines stay */
        if (strncmp(line, key, kl) || line[kl] != ' ')
            fputs(line, out);
    int any = 0;
    for (int k = 0; k < 12; k++)
        any |= l->user_w[k] > 0;
    if (any) {                          /* all automatic again: no line at all */
        fprintf(out, "%s ", key);
        for (int k = 0; k < l->n_cols && k < 12; k++)
            fprintf(out, "%s%d", k ? "," : "", l->user_w[k]);
        fputc('\n', out);
    }
    if (in)
        fclose(in);
    if (fclose(out) == 0)
        rename(tmp, path);
    else
        remove(tmp);
}

static int bar_w(List *l);
static int acts_reserved(List *l);
static void measure_columns(List *l);

/* the edge after column k under x (in the widget), within a few pixels; -1 none */
static int list_edge_at(List *l, int x)
{
    SxApp *a = l->base.win->app;
    if (!l->head)
        return -1;
    if (!l->cols_measured)
        measure_columns(l);
    if (l->n_cols <= 0)
        return -1;
    int pad = sx_space(a, SX_TO_LABEL), gap = sx_pt(a, 18), cw_of[12], cx = pad;
    col_widths(l, l->base.w - 2 * pad - bar_w(l) - acts_reserved(l), cw_of);
    for (int k = 0; k < l->n_cols && k < 12; k++) {
        cx += cw_of[k];
        int edge = cx + gap / 2;        /* the middle of the gap after it */
        if (x >= edge - sx_pt(a, 4.5) && x <= edge + sx_pt(a, 4.5))
            return k;
        cx += gap;
    }
    return -1;
}

static void edge_cursor(List *l, int on)
{
    SxApp *a = l->base.win->app;
    if (on && !l->cursor_on) {
        if (!l->arrows)
            l->arrows = XCreateFontCursor(a->dpy, XC_sb_h_double_arrow);
        XDefineCursor(a->dpy, l->base.win->win, l->arrows);
        l->cursor_on = 1;
    } else if (!on && l->cursor_on) {
        XUndefineCursor(a->dpy, l->base.win->win);
        l->cursor_on = 0;
    }
}

static void draw_columns(List *l, SxCanvas *c, const XftColor *col, int x, int ty, int width, const char *s)
{
    SxApp *a = l->base.win->app;
    int gap = sx_pt(a, 18), cx = x, k = 0, cw_of[12];
    col_widths(l, width, cw_of);
    while (*s) {
        const char *tab = strchr(s, '\t');
        int n = tab ? (int) (tab - s) : (int) strlen(s);
        int cw = tab && k < l->n_cols && k < 12 ? cw_of[k] : x + width - cx;
        if (cx < x + width) {
            int room = cw > x + width - cx ? x + width - cx : cw;
            sx_canvas_clip(c, cx, ty - sx_pt(a, 3), room, sx_font_height(a->font) + sx_pt(a, 6));
            if (sx_text_measure(a, a->font, s, n) > room) {     /* cut with … */
                char part[512], fit[512];
                snprintf(part, sizeof part, "%.*s", n < 511 ? n : 511, s);
                sx_text_fit(a, a->font, part, room, fit, sizeof fit);
                sx_text_draw(c, a->font, col, cx, ty, fit, (int) strlen(fit));
            } else {
                sx_text_draw(c, a->font, col, cx, ty, s, n);
            }
            sx_canvas_unclip(c);
        }
        if (!tab)
            break;
        cx += cw + gap;
        s = tab + 1;
        k++;
    }
}

/* the columns' widths: the widest entry of each, over every row */
static void measure_columns(List *l)
{
    SxApp *a = l->base.win->app;
    l->n_cols = 0;
    l->last_w = 0;
    memset(l->col_w, 0, sizeof l->col_w);
    for (int i = 0; i < l->n; i++) {
        const char *s = l->items[i];
        int k = 0;
        for (const char *tab; (tab = strchr(s, '\t')) && k < 12; s = tab + 1, k++) {
            int w = sx_text_measure(a, a->font, s, (int) (tab - s));
            if (w > l->col_w[k])
                l->col_w[k] = w;
            if (k + 1 > l->n_cols)
                l->n_cols = k + 1;
        }
        int w = sx_text_measure(a, a->font, s, (int) strlen(s));
        if (w > l->last_w)
            l->last_w = w;
    }
    for (int i = 0; l->marks && l->n_cols && i < l->n; i++)
        if (l->marks[i] == SX_MARK_STAR) {  /* room for the star at the first column's end */
            l->col_w[0] += sx_font_height(a->font) * 2 / 3 + sx_pt(a, 4.5);
            break;
        }
    if (l->head) {                      /* the names fit too, with room for the sort arrow */
        const char *s = l->head;
        int k = 0, arrow = sx_text_width(a, a->font, " ▼");
        for (const char *tab; (tab = strchr(s, '\t')) && k < 12; s = tab + 1, k++) {
            int w = sx_text_measure(a, a->font, s, (int) (tab - s)) + arrow;
            if (w > l->col_w[k])
                l->col_w[k] = w;
        }
    }
    l->cols_measured = 1;
}

static int row_height(SxApp *a)
{
    return sx_font_height(a->font) + 2 * sx_space(a, SX_ROW);
}

static int head_h(List *l)              /* the names' row on top, if it has one */
{
    return l->head ? row_height(l->base.win->app) : 0;
}

/* ---- row icons ---- */
static int act_slot(SxApp *a)           /* one icon with room around it */
{
    return sx_pt(a, LIST_ACT) + 2 * sx_space(a, SX_ROW);
}

static int acts_reserved(List *l)       /* the same width on every row, so the columns line up */
{
    if (l->acts_hover)                  /* they lie over the row's end when shown */
        return 0;
    int most = 0;
    for (int i = 0; l->acts && i < l->n; i++)
        if (l->acts[i].n > most)
            most = l->acts[i].n;
    return most ? most * act_slot(l->base.win->app) + sx_pt(l->base.win->app, 3) : 0;
}

static int bar_w(List *l)
{
    SxWidget *w = &l->base;
    return l->n * row_height(w->win->app) > w->h - head_h(l) ? sx_pt(w->win->app, 4.5) : 0;
}

/* the box of row i's icon k, in the window */
static void act_box(List *l, int i, int k, int *x, int *y, int *bw, int *bh)
{
    SxWidget *w = &l->base;
    SxApp *a = w->win->app;
    int slot = act_slot(a), n = l->acts[i].n, rh = row_height(a);
    *x = w->x + w->w - sx_pt(a, 3) - bar_w(l) - (n - k) * slot;
    *y = w->y + head_h(l) + (i - l->top) * rh;
    *bw = slot;
    *bh = rh;
}

static int act_at(List *l, int row, int x, int y)  /* x, y in the window; the icon there, -1 none */
{
    if (!l->acts || row < 0 || row >= l->n)
        return -1;
    if (l->acts_hover && !((row == l->hot && l->base.hover) || row == l->selected))
        return -1;                      /* not shown: not there */
    for (int k = 0; k < l->acts[row].n; k++) {
        int bx, by, bw, bh;
        act_box(l, row, k, &bx, &by, &bw, &bh);
        if (x >= bx && x < bx + bw && y >= by && y < by + bh)
            return k;
    }
    return -1;
}

static SxImage *act_icon(List *l, const char *name, int size)
{
    for (int i = 0; i < l->n_icons; i++)
        if (l->icons[i].size == size && !strcmp(l->icons[i].name, name))
            return l->icons[i].im;
    SxApp *a = l->base.win->app;
    SxImage *im = sx_icon_load_ours(a, name, size);
    if (!im)
        im = sx_icon_load(a, name, size);
    if (l->n_icons < 16) {
        snprintf(l->icons[l->n_icons].name, sizeof l->icons[0].name, "%s", name);
        l->icons[l->n_icons].size = size;
        l->icons[l->n_icons++].im = im;
    }
    return im;
}

/* a row washed in up to four colours, left to right (slynxmail's tags); n 0: none */
void sx_list_row_tint(SxWidget *w, int row, const XRenderColor *c, int n)
{
    List *l = (List *) w;
    if (row < 0 || row >= l->n)
        return;
    if (!l->tints) {
        l->tints = calloc((size_t) l->n, sizeof *l->tints);
        l->n_tints = calloc((size_t) l->n, 1);
        if (!l->tints || !l->n_tints) {
            free(l->tints), free(l->n_tints);
            l->tints = NULL, l->n_tints = NULL;
            return;
        }
    }
    n = n < 0 ? 0 : n > 4 ? 4 : n;
    for (int i = 0; i < n; i++)
        l->tints[row][i] = c[i];
    l->n_tints[row] = (unsigned char) n;
    sx_widget_redraw(w);
}

/* the wash: each colour mixed lightly into the ground, flat for one, a gradient between more */
static void paint_tint(SxCanvas *c, SxApp *a, const XftColor *ground, const XRenderColor *t, int n, int x, int y,
                       int w, int h)
{
    const int pct = 18;                 /* light: the text keeps its colour and contrast */
    XRenderColor stop[4];
    for (int i = 0; i < n; i++) {
        stop[i].red = (unsigned short) ((ground->color.red * (100 - pct) + t[i].red * pct) / 100);
        stop[i].green = (unsigned short) ((ground->color.green * (100 - pct) + t[i].green * pct) / 100);
        stop[i].blue = (unsigned short) ((ground->color.blue * (100 - pct) + t[i].blue * pct) / 100);
        stop[i].alpha = 0xffff;
    }
    int step = sx_pt(a, 3) > 2 ? sx_pt(a, 3) : 2;
    for (int px = 0; px < w; px += step) {
        double f = n > 1 ? (double) px / (w > 1 ? w - 1 : 1) * (n - 1) : 0;
        int k = (int) f;
        if (k >= n - 1)
            k = n - 1, f = k;
        double u = f - k;
        const XRenderColor *p = &stop[k], *q = &stop[k + 1 < n ? k + 1 : k];
        XRenderColor m = { (unsigned short) (p->red + (q->red - p->red) * u),
                           (unsigned short) (p->green + (q->green - p->green) * u),
                           (unsigned short) (p->blue + (q->blue - p->blue) * u), 0xffff };
        XftColor xc;
        xc.pixel = 0;
        xc.color = m;
        sx_fill(c, &xc, x + px, y, px + step > w ? w - px : step, h);
    }
}

void sx_list_row_mark(SxWidget *w, int row, int mark)
{
    List *l = (List *) w;
    if (row < 0 || row >= l->n)
        return;
    if (!l->marks)
        l->marks = calloc((size_t) l->n, 1);
    if (l->marks)
        l->marks[row] = (unsigned char) mark;
    if (mark == SX_MARK_STAR)
        l->cols_measured = 0;           /* the first column makes room for it */
    sx_widget_redraw(w);
}

/* the warning sign: a yellow triangle, "!" in it, as tall as the text */
static void draw_mark(SxCanvas *c, SxApp *a, int x, int y, int h)
{
    SxTheme *t = &a->theme;
    XftColor yellow;
    sx_color_mix(a, &t->ok, &t->danger, 50, &yellow);
    double s = h * 0.95;
    sx_triangle(c, &yellow, x, y + s * 0.92, x + s, y + s * 0.92, x + s / 2, y + s * 0.05);
    double lw = s / 9 > 1 ? s / 9 : 1, cx = x + s / 2;
    sx_line(c, &t->bg, cx, y + s * 0.36, cx, y + s * 0.62, lw);
    sx_line(c, &t->bg, cx, y + s * 0.72, cx, y + s * 0.78, lw);
}

static void acts_free(List *l)
{
    for (int i = 0; l->acts && i < l->n; i++)
        for (int k = 0; k < l->acts[i].n; k++)
            free(l->acts[i].icon[k]), free(l->acts[i].tip[k]);
    free(l->acts);
    l->acts = NULL;
}

void sx_list_on_action(SxWidget *w, SxListAction cb, void *data)
{
    List *l = (List *) w;
    l->on_action = cb;
    l->action_data = data;
}

void sx_list_row_actions(SxWidget *w, int row, const char *const *icons, const char *const *tips, int n)
{
    List *l = (List *) w;
    if (row < 0 || row >= l->n)
        return;
    if (!l->acts)
        l->acts = calloc((size_t) l->n, sizeof *l->acts);
    struct RowActs *r = &l->acts[row];
    for (int k = 0; k < r->n; k++)
        free(r->icon[k]), free(r->tip[k]);
    r->n = n < LIST_MAX_ACTS ? n : LIST_MAX_ACTS;
    for (int k = 0; k < r->n; k++) {
        r->icon[k] = strdup(icons[k]);
        r->tip[k] = strdup(tips && tips[k] ? sx_tr(tips[k]) : "");
    }
    sx_widget_redraw(w);
}

static int rows_shown(List *l)
{
    int rh = row_height(l->base.win->app), n = (l->base.h - head_h(l)) / rh;
    return n > 0 ? n : 1;
}

static void keep_top(List *l)       /* top inside what can be shown */
{
    int max = l->n - rows_shown(l);
    if (l->top > max)
        l->top = max;
    if (l->top < 0)
        l->top = 0;
}

static void follow(List *l)         /* the chosen row in view */
{
    if (l->selected >= 0) {
        if (l->selected < l->top)
            l->top = l->selected;
        if (l->selected >= l->top + rows_shown(l))
            l->top = l->selected - rows_shown(l) + 1;
    }
    keep_top(l);
}

/* its bar: where it is along the list and how long (rows shown of all of them); 0 when all fit */
static int bar_box(List *l, int *by, int *bh)
{
    SxWidget *w = &l->base;
    SxApp *a = w->win->app;
    int track = w->h - head_h(l);       /* along the rows, under the names */
    if (l->n * row_height(a) <= track || l->n <= 0)
        return 0;
    *bh = track * rows_shown(l) / l->n;
    if (*bh < sx_pt(a, 12))
        *bh = sx_pt(a, 12);
    *by = track * l->top / l->n;
    if (*by + *bh > track)
        *by = track - *bh;
    return 1;
}

static int on_bar(List *l, int x)       /* x inside the list: by its right edge, where the bar is */
{
    int by, bh;
    return bar_box(l, &by, &bh) && x >= l->base.w - sx_pt(l->base.win->app, 6);
}

static void list_paint(SxWidget *w, SxCanvas *c)
{
    List *l = (List *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int rh = row_height(a), pad = sx_space(a, SX_TO_LABEL);
    if (l->floating && w->win->focus != w && w->win->focus != l->owner) {
        w->visible = 0;     /* the keyboard went elsewhere: so do we (we're being painted, no redraw needed) */
        return;
    }
    if (l->floating && l->owner) {
        /* right under the field, wherever the field is now (the page may have moved or scrolled) */
        SxWidget *o = l->owner;
        w->x = o->x, w->y = o->y + o->h, w->w = o->w;
        w->h = (l->n < 10 ? l->n : 10) * rh;   /* ten rows at most; the rest scrolls */
        int below = w->win->h - (o->y + o->h), above = o->y;
        if (w->h > below && above > below) {   /* a field at the bottom (slynxedit's bar): above it */
            if (w->h > above)
                w->h = above / rh * rh;
            w->y = o->y - w->h;
        } else if (w->h > below && below >= rh) {
            w->h = below / rh * rh;             /* what fits; the rest scrolls */
        }
    }
    if (l->floating)
        sx_rrect_border(c, &t->sidebar, &t->border, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius), 1);
    if (l->follow_later && w->h > 0) {  /* now it has a size: the chosen row in view */
        l->follow_later = 0;
        follow(l);
    }
    keep_top(l);
    int hh = head_h(l), more = l->n * rh > w->h - hh, bar = more ? sx_pt(a, 4.5) : 0, acts = acts_reserved(l);
    sx_canvas_clip(c, w->x, w->y + hh, w->w, w->h - hh);
    for (int i = l->top; i < l->n; i++) {
        int y = w->y + hh + (i - l->top) * rh;
        if (y >= w->y + w->h)
            break;
        const XftColor *text = &t->fg;
        if (l->picked && l->picked[i] && i != l->selected) {    /* picked with the chosen one: the same tint */
            XftColor tint;
            sx_color_mix(a, &t->sidebar, &t->accent, 14, &tint);
            sx_fill(c, &tint, w->x, y, w->w, rh);
        } else if (i == l->selected) {
            /* the chosen row: a quiet accent tint and a bar on the left */
            XftColor tint;
            sx_color_mix(a, &t->sidebar, &t->accent, 14, &tint);
            sx_fill(c, &tint, w->x, y, w->w, rh);
            sx_fill(c, &t->accent, w->x, y, sx_pt(a, 2.25), rh);
        } else if (i == l->hot && w->hover) {
            XftColor h;
            sx_color_mix(a, &t->sidebar, &t->fg, t->hover, &h);
            sx_fill(c, &h, w->x, y, w->w, rh);
        } else if (l->n_tints && l->n_tints[i]) {      /* its colours (slynxmail's tags) */
            paint_tint(c, a, &t->sidebar, l->tints[i], l->n_tints[i], w->x, y, w->w, rh);
        } else if (l->marks && l->marks[i] == SX_MARK_STAR) {   /* starred: a faint accent over the row */
            XftColor tint;
            sx_color_mix(a, &t->sidebar, &t->accent, 7, &tint);
            sx_fill(c, &tint, w->x, y, w->w, rh);
        }
        if (l->marks && l->marks[i] == SX_MARK_WARN)
            draw_mark(c, a, w->x + pad, y + (rh - sx_font_height(a->font)) / 2, sx_font_height(a->font));
        if (l->marks && l->marks[i] == SX_MARK_STAR) {  /* slynx's star, at the first column's end */
            int isz = sx_font_height(a->font) * 2 / 3, sx0 = w->x + pad;    /* small, in the accent */
            if (!l->cols_measured)      /* before n_cols is asked: a list just filled doesn't know its columns yet */
                measure_columns(l);
            if (l->n_cols && strchr(l->items[i], '\t')) {
                int cw_of[12];
                col_widths(l, w->w - 2 * pad - bar - acts, cw_of);
                sx0 = w->x + pad + cw_of[0] - isz;
            }
            double cx = sx0 + isz / 2.0, cy = y + rh / 2.0 + isz * 0.04, ro = isz * 0.55, ri = ro * 0.42;
            double px[10], py[10];          /* filled, in the accent: five points, ten triangles from the middle */
            for (int k = 0; k < 10; k++) {
                double r = k % 2 ? ri : ro, ang = -M_PI / 2 + k * M_PI / 5;
                px[k] = cx + r * cos(ang), py[k] = cy + r * sin(ang);
            }
            for (int k = 0; k < 10; k++)
                sx_triangle(c, &t->accent, cx, cy, px[k], py[k], px[(k + 1) % 10], py[(k + 1) % 10]);
        }
        if (strchr(l->items[i], '\t')) {
            if (!l->cols_measured)
                measure_columns(l);
            draw_columns(l, c, w->disabled ? &t->disabled : text, w->x + pad, y + (rh - sx_font_height(a->font)) / 2,
                         w->w - 2 * pad - bar - acts, l->items[i]);
        } else {
            sx_text(c, a->font, w->disabled ? &t->disabled : text, w->x + pad, y + (rh - sx_font_height(a->font)) / 2,
                    l->items[i]);
        }
        if (l->acts && l->acts[i].n) {  /* its icons: quiet, clear on the row under the mouse */
            int on_row = (i == l->hot && w->hover) || i == l->selected, isz = sx_pt(a, LIST_ACT);
            if (l->acts_hover && !on_row)
                continue;
            if (l->acts_hover && l->acts[i].n) {    /* over the row's end: its own background under them */
                int bx, by, bw, bh, x0;
                act_box(l, i, 0, &x0, &by, &bw, &bh);
                act_box(l, i, l->acts[i].n - 1, &bx, &by, &bw, &bh);
                XftColor under;
                if (i == l->selected || (l->picked && l->picked[i]))
                    sx_color_mix(a, &t->sidebar, &t->accent, 14, &under);
                else
                    sx_color_mix(a, &t->sidebar, &t->fg, t->hover, &under);
                sx_fill(c, &under, x0 - sx_pt(a, 6), by, bx + bw - x0 + sx_pt(a, 6), bh - 1);
            }
            for (int k = 0; k < l->acts[i].n; k++) {
                int bx, by, bw, bh;
                act_box(l, i, k, &bx, &by, &bw, &bh);
                if (i == l->hot && k == l->hot_act && w->hover) {
                    XftColor h;
                    sx_color_mix(a, &t->sidebar, &t->fg, 2 * t->hover, &h);
                    sx_rrect(c, &h, bx + sx_pt(a, 1.5), by + sx_pt(a, 1.5), bw - sx_pt(a, 3), bh - sx_pt(a, 3),
                             sx_line_px(a, t->radius));
                }
                SxImage *im = act_icon(l, l->acts[i].icon[k], isz);
                sx_image_draw_faded(c, im, bx + (bw - isz) / 2, by + (bh - isz) / 2, isz, isz,
                                    w->disabled ? 25 : on_row ? 100 : 40);
            }
        }
        if (!l->floating && i != l->selected) {     /* a line under each row: where one ends */
            XftColor line;
            sx_rule_color(a, &line);
            sx_fill(c, &line, w->x + pad / 2, y + rh - 1, w->w - pad - bar, 1);
        }
    }
    if (w->focus && l->selected >= l->top && l->selected < l->top + rows_shown(l))
        sx_focus_ring(w, c, w->x + sx_pt(a, 1.5), w->y + hh + (l->selected - l->top) * rh + sx_pt(a, 1.5),
                      w->w - sx_pt(a, 3) - bar, rh - sx_pt(a, 3));
    sx_canvas_unclip(c);
    if (!w->hover && l->col_drag < 0)   /* the pointer went away from an edge */
        edge_cursor(l, 0);
    if (l->head) {                      /* the names, the sorted one with ▲ or ▼ */
        if (!l->cols_measured)
            measure_columns(l);
        char shown[600] = "";
        const char *s = l->head;
        for (int k = 0; *s; k++) {
            const char *tab = strchr(s, '\t');
            int n = tab ? (int) (tab - s) : (int) strlen(s);
            size_t at = strlen(shown);
            snprintf(shown + at, sizeof shown - at, "%s%.*s%s", k ? "\t" : "", n, s,
                     k == l->sort_col ? (l->sort_desc ? " ▼" : " ▲") : "");
            if (!tab)
                break;
            s = tab + 1;
        }
        draw_columns(l, c, &t->dim, w->x + pad, w->y + (rh - sx_font_height(a->font)) / 2, w->w - 2 * pad - bar - acts,
                     shown);
        XftColor line;
        sx_rule_color(a, &line);
        sx_fill(c, &line, w->x + pad / 2, w->y + rh - 1, w->w - pad, 1);
    }
    if (more) {                     /* where we are in it: a bar on the right, to drag */
        int by, bh;
        bar_box(l, &by, &bh);
        int bw = l->bar_hot || l->bar_drag ? sx_pt(a, 4.5) : sx_pt(a, 2.25);
        sx_fill(c, l->bar_drag ? &t->fg : &t->dim, w->x + w->w - bw - sx_pt(a, 0.75), w->y + hh + by, bw, bh);
    }
}

static int list_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    List *l = (List *) w;
    int was = l->top;
    l->top += 3 * dir;
    keep_top(l);
    if (l->top == was)
        return 0;
    sx_widget_redraw(w);
    return 1;
}

static void list_size(SxWidget *w, int *width, int *height)
{
    List *l = (List *) w;
    SxApp *a = w->win->app;
    int widest = 0;
    for (int i = 0; i < l->n; i++) {
        int tw = sx_text_width(a, a->font, l->items[i]);
        if (tw > widest)
            widest = tw;
    }
    *width = widest + 2 * sx_space(a, SX_TO_LABEL) + acts_reserved(l);
    *height = l->n * row_height(a) + head_h(l);
}

static void list_motion(SxWidget *w, int x, int y)
{
    List *l = (List *) w;
    if (on_bar(l, x) != l->bar_hot) {
        l->bar_hot = !l->bar_hot;
        sx_widget_redraw(w);
    }
    int edge = y < head_h(l) ? list_edge_at(l, x) : -1;
    if (edge != l->edge_hot || (edge >= 0) != l->cursor_on) {
        l->edge_hot = edge;
        edge_cursor(l, edge >= 0 || l->col_drag >= 0);
    }
    if (y < head_h(l)) {                /* on the names: no row */
        if (l->hot != -1) {
            l->hot = l->hot_act = -1;
            sx_tip_forget(w);
            sx_widget_redraw(w);
        }
        return;
    }
    int row = l->top + (y - head_h(l)) / row_height(w->win->app);
    int act = act_at(l, row < l->n ? row : -1, x + w->x, y + w->y);
    if (row != l->hot || act != l->hot_act) {
        l->hot = row < l->n ? row : -1;
        l->hot_act = act;
        if (act >= 0) {                 /* what the icon does, once the mouse rests on it */
            int bx, by, bw, bh;
            act_box(l, row, act, &bx, &by, &bw, &bh);
            sx_tip(w, bx, by, bw, bh, l->acts[row].tip[act]);
        } else {
            sx_tip_forget(w);
        }
        sx_widget_redraw(w);
    }
}

static int n_picked(List *l)
{
    int k = 0;
    for (int i = 0; l->picked && i < l->n; i++)
        k += l->picked[i];
    return k;
}

static void unpick_all(List *l)
{
    if (l->picked)
        memset(l->picked, 0, (size_t) l->n);
}

static int picks_ready(List *l)         /* the array there (multi on, rows there) */
{
    if (!l->multi || l->n <= 0)
        return 0;
    if (!l->picked)
        l->picked = calloc((size_t) l->n, 1);
    return l->picked != NULL;
}

/* Shift: anchor … row picked; Ctrl: row in or out (the one chosen before counts too) */
static void pick_click(List *l, int row, unsigned st)
{
    if (!picks_ready(l))
        return;
    if (st & ShiftMask) {
        int a = l->anchor >= 0 && l->anchor < l->n ? l->anchor : (l->selected >= 0 ? l->selected : row), b = row;
        if (a > b) {
            int x = a;
            a = b, b = x;
        }
        if (!(st & ControlMask))
            unpick_all(l);
        for (int i = a; i <= b; i++)
            l->picked[i] = 1;
    } else {
        if (!n_picked(l) && l->selected >= 0 && l->selected < l->n && l->selected != row)
            l->picked[l->selected] = 1;
        l->picked[row] = !l->picked[row];
        l->anchor = row;
    }
    l->selected = row;
    follow(l);
    sx_widget_redraw(&l->base);
}

static void list_choose(SxWidget *w, int row, int tell)
{
    List *l = (List *) w;
    if (row < 0 || row >= l->n)
        return;
    int changed = row != l->selected;
    l->selected = row;
    follow(l);
    sx_widget_redraw(w);
    if (tell && (changed || l->choose_only))
        sx_widget_changed(w);
}

static void list_press(SxWidget *w, int x, int y, int button)
{
    List *l = (List *) w;
    int hh = head_h(l);
    if (y < hh && button == Button1) {  /* an edge between names: its column's width, dragged */
        int k = list_edge_at(l, x);
        if (k >= 0) {
            struct timeval now;
            gettimeofday(&now, NULL);
            long ms = (now.tv_sec - l->edge_click.tv_sec) * 1000 + (now.tv_usec - l->edge_click.tv_usec) / 1000;
            l->edge_click = now;
            if (ms < 400 && l->edge_click_k == k) {     /* a double click: as wide as it needs again */
                l->user_w[k] = 0;
                widths_write(l);
                sx_widget_redraw(w);
                return;
            }
            l->edge_click_k = k;
            SxApp *a = w->win->app;
            int cw_of[12], pad = sx_space(a, SX_TO_LABEL);
            col_widths(l, w->w - 2 * pad - bar_w(l) - acts_reserved(l), cw_of);
            l->col_drag = k;
            l->drag_from_x = x;
            l->drag_from_w = cw_of[k];
            edge_cursor(l, 1);
            return;
        }
    }
    if (y < hh) {                       /* a column's name: sorted by it, again the other way */
        if (button != Button1 || !l->on_sort)
            return;
        SxApp *a = w->win->app;
        int pad = sx_space(a, SX_TO_LABEL), gap = sx_pt(a, 18), cw_of[12], cx = pad, col = 0;
        if (!l->cols_measured)
            measure_columns(l);
        col_widths(l, w->w - 2 * pad - bar_w(l) - acts_reserved(l), cw_of);
        for (int k = 0; k < l->n_cols && k < 12 && x >= cx + cw_of[k] + gap / 2; k++) {
            cx += cw_of[k] + gap;
            col = k + 1;
        }
        l->sort_desc = col == l->sort_col ? !l->sort_desc : 0;
        l->sort_col = col;
        sx_widget_redraw(w);
        l->on_sort(w, col, l->sort_desc, l->sort_data);
        return;
    }
    if (button == Button1 && on_bar(l, x)) {    /* the bar: held, the list follows the mouse */
        int by, bh, body = w->h - hh;
        bar_box(l, &by, &bh);
        if (y - hh < by || y - hh >= by + bh) {     /* beside it: the bar's middle jumps there first */
            l->top = (y - hh - bh / 2) * l->n / (body > 0 ? body : 1);
            keep_top(l);
        }
        l->bar_drag = 1;
        l->bar_from = y;
        l->bar_top = l->top;
        sx_tip_forget(w);
        sx_widget_redraw(w);
        return;
    }
    int row = l->top + (y - hh) / row_height(w->win->app);
    int act = button == Button1 ? act_at(l, row, x + w->x, y + w->y) : -1;
    sx_tip_forget(w);
    if (act >= 0) {                     /* a row's icon: the row chosen quietly, then its action */
        l->selected = row;
        sx_widget_redraw(w);
        if (l->on_action)
            l->on_action(w, row, act, l->action_data);
        return;
    }
    unsigned st = button == Button1 && l->multi && row >= 0 && row < l->n ? (sx_pointer_mods(w->win) & (ControlMask | ShiftMask)) : 0;
    if (st) {                           /* several: picked, nothing opened */
        pick_click(l, row, st);
        return;
    }
    if (button == Button1 && l->on_activate && row >= 0 && row < l->n) {     /* the second click: open it */
        struct timeval now;
        gettimeofday(&now, NULL);
        long ms = (now.tv_sec - l->last_click.tv_sec) * 1000 + (now.tv_usec - l->last_click.tv_usec) / 1000;
        int again = ms >= 0 && ms < 400 && row == l->last_row;
        l->last_click = now;
        l->last_row = row;
        if (again) {
            l->last_row = -1;
            list_choose(w, row, 1);
            l->on_activate(w, row, l->activate_data);
            return;
        }
    }
    if (button == Button1) {
        if (n_picked(l)) {
            unpick_all(l);
            sx_widget_redraw(w);
        }
        l->anchor = row;
        l->press_row = l->multi && row >= 0 && row < l->n ? row : -1;
        if (l->press_row >= 0)
            sx_drag_repeat(w, hh, w->h);
        list_choose(w, row, 1);
    } else if (button == Button3 && l->on_menu) {   /* picked quietly (no on_change), then asked */
        if (row >= 0 && row < l->n) {
            if (!(l->picked && l->picked[row]))     /* outside what is picked: just this one */
                unpick_all(l);
            l->selected = row;
            sx_widget_redraw(w);
        } else {
            row = -1;
        }
        l->on_menu(w, row, l->menu_data);
    }
}

static void list_drag(SxWidget *w, int x, int y)
{
    List *l = (List *) w;
    if (l->col_drag >= 0) {             /* an edge held: the column as wide as the pointer says */
        SxApp *a = w->win->app;
        int px = l->drag_from_w + x - l->drag_from_x, least = sx_pt(a, 18);
        if (px < least)
            px = least;
        int stored = (int) (sx_to_pt(a, px) / SX_STORED + 0.5);
        if (stored != l->user_w[l->col_drag]) {
            l->user_w[l->col_drag] = stored > 0 ? stored : 1;
            sx_widget_redraw(w);
        }
        return;
    }
    if (l->press_row >= 0 && !l->bar_drag && l->n) {    /* dragged over rows: from the first to here picked */
        int hh = head_h(l), rh = row_height(w->win->app), rs = rows_shown(l);
        if (y < hh && l->top > 0) {         /* past an edge: the list goes along, faster further out */
            int step = 1 + (hh - y) / (rh * 2 > 0 ? rh * 2 : 1);
            l->top = l->top > step ? l->top - step : 0;
        } else if (y >= w->h && l->top + rs < l->n) {
            int step = 1 + (y - w->h) / (rh * 2 > 0 ? rh * 2 : 1);
            int max = l->n - rs;
            l->top = l->top + step < max ? l->top + step : max;
        }
        int row = l->top + (y - hh < 0 ? -1 : (y - hh) / rh);
        if (row < 0)
            row = 0;
        if (row >= l->n)
            row = l->n - 1;
        if (row != l->press_row || (l->picked && n_picked(l))) {
            l->anchor = l->press_row;
            pick_click(l, row, ShiftMask);
        }
        return;
    }
    int body = w->h - head_h(l);
    if (!l->bar_drag || body <= 0)
        return;
    int was = l->top;
    l->top = l->bar_top + (int) ((long) (y - l->bar_from) * l->n / body);
    keep_top(l);
    if (l->top != was)
        sx_widget_redraw(w);
}

static void list_release(SxWidget *w, int x, int y, int inside)
{
    (void) y; (void) inside;
    List *l = (List *) w;
    sx_drag_repeat_stop(w);
    l->press_row = -1;
    if (l->col_drag >= 0) {             /* let go: kept for the next time */
        l->col_drag = -1;
        widths_write(l);
        edge_cursor(l, inside && list_edge_at(l, x) >= 0);
        sx_widget_redraw(w);
        return;
    }
    if (l->bar_drag) {
        l->bar_drag = 0;
        l->bar_hot = inside && on_bar(l, x);
        sx_widget_redraw(w);
    }
}

static int list_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text;
    List *l = (List *) w;
    int tell = !l->choose_only;
    if (l->multi && (state & ControlMask) && (ks == XK_a || ks == XK_A) && picks_ready(l)) {
        memset(l->picked, 1, (size_t) l->n);    /* Ctrl+A: every row */
        sx_widget_redraw(w);
        return 1;
    }
    if (l->multi && (state & ShiftMask) && (ks == XK_Up || ks == XK_Down || ks == XK_Home || ks == XK_End) && l->n) {
        int row = ks == XK_Home ? 0 : ks == XK_End ? l->n - 1 : l->selected < 0 ? 0
                : ks == XK_Up ? (l->selected > 0 ? l->selected - 1 : 0)
                              : (l->selected + 1 < l->n ? l->selected + 1 : l->n - 1);
        if (l->anchor < 0 || l->anchor >= l->n)
            l->anchor = l->selected >= 0 ? l->selected : row;
        pick_click(l, row, ShiftMask);
        return 1;
    }
    if (n_picked(l) && (ks == XK_Up || ks == XK_Down || ks == XK_Home || ks == XK_End || ks == XK_Page_Up ||
                        ks == XK_Page_Down)) {
        unpick_all(l);                  /* moving on: one row again */
        sx_widget_redraw(w);
    }
    if (ks == XK_Up || ks == XK_Down || ks == XK_Home || ks == XK_End || ks == XK_Page_Up || ks == XK_Page_Down)
        l->anchor = -1;
    switch (ks) {
    case XK_Up: list_choose(w, l->selected > 0 ? l->selected - 1 : 0, tell); return 1;
    case XK_Down: list_choose(w, l->selected + 1 < l->n ? l->selected + 1 : l->n - 1, tell); return 1;
    case XK_Home: list_choose(w, 0, tell); return 1;
    case XK_End: list_choose(w, l->n - 1, tell); return 1;
    case XK_Page_Up: list_choose(w, l->selected - rows_shown(l) > 0 ? l->selected - rows_shown(l) : 0, tell); return 1;
    case XK_Page_Down:
        list_choose(w, l->selected + rows_shown(l) < l->n ? l->selected + rows_shown(l) : l->n - 1, tell);
        return 1;
    case XK_Return: case XK_KP_Enter: case XK_space:
        if (l->on_activate && !l->choose_only && ks != XK_space && l->selected >= 0 && l->selected < l->n) {
            l->on_activate(w, l->selected, l->activate_data);
            return 1;
        }
        if (l->choose_only) {
            sx_widget_changed(w);
            return 1;
        }
        return 0;
    }
    return 0;
}

static void list_destroy(SxWidget *w)
{
    List *l = (List *) w;
    acts_free(l);
    free(l->marks);
    free(l->tints);
    free(l->n_tints);
    free(l->picked);
    free(l->head);
    if (l->arrows) {
        edge_cursor(l, 0);
        XFreeCursor(w->win->app->dpy, l->arrows);
    }
    for (int i = 0; i < l->n_icons; i++)
        sx_image_free(l->icons[i].im);
    for (int i = 0; i < l->n; i++)
        free(l->items[i]);
    free(l->items);
}

static const SxClass LIST = { .name = "list", .paint = list_paint, .size = list_size, .press = list_press,
                              .motion = list_motion, .drag = list_drag, .release = list_release,
                              .key = list_key, .destroy = list_destroy,
                              .scroll = list_scroll, .swipe = 1 };

SxWidget *sx_list_new(SxWindow *win, const char *const *items, int n, int selected)
{
    List *l = calloc(1, sizeof *l);
    l->base.cls = &LIST;
    l->sort_col = -1;
    l->base.visible = l->base.focusable = 1;
    l->items = calloc(n > 0 ? n : 1, sizeof *l->items);
    for (int i = 0; i < n; i++)
        l->items[i] = strdup(items[i]);
    l->n = n;
    l->selected = selected;
    l->hot = l->hot_act = -1;
    l->anchor = l->press_row = -1;
    l->edge_hot = l->col_drag = l->edge_click_k = -1;
    l->follow_later = selected >= 0;    /* the chosen one in view, once it has a size */
    sx_window_add(win, &l->base);
    return &l->base;
}

/* new rows (search hits, for example); selected -1: none, so a click on any row is a change */
void sx_list_set_items(SxWidget *w, const char *const *items, int n, int selected)
{
    List *l = (List *) w;
    acts_free(l);                       /* new rows: their icons are set anew */
    free(l->marks);
    l->marks = NULL;
    free(l->tints);                     /* and their colours */
    free(l->n_tints);
    l->tints = NULL;
    l->n_tints = NULL;
    free(l->picked);                    /* and what's picked: the program picks again (sx_list_pick) */
    l->picked = NULL;
    l->anchor = l->press_row = -1;
    for (int i = 0; i < l->n; i++)
        free(l->items[i]);
    free(l->items);
    l->items = calloc(n > 0 ? n : 1, sizeof *l->items);
    for (int i = 0; i < n; i++)
        l->items[i] = strdup(items[i]);
    l->n = n;
    l->selected = selected;
    if (l->hot >= n)                    /* a list refreshed every few seconds keeps the mouse's row */
        l->hot = l->hot_act = -1;
    l->cols_measured = 0;           /* the columns' widths: measured anew on the next paint */
    if (l->keep_place)
        keep_top(l);                    /* where it was scrolled to, never back to the start or the chosen one */
    else if (selected < 0)
        l->top = 0;                     /* a new list: from its start */
    else if (l->base.h > 0)
        follow(l);
    else
        l->follow_later = 1;
    sx_widget_redraw(w);
}

void sx_list_keep_place(SxWidget *w, int on)
{
    ((List *) w)->keep_place = on;
}

void sx_list_choose_only(SxWidget *w, int on)
{
    ((List *) w)->choose_only = on != 0;
}

int sx_list_top(SxWidget *w)
{
    return ((List *) w)->top;
}

void sx_list_set_top(SxWidget *w, int top)
{
    List *l = (List *) w;
    l->top = top;
    keep_top(l);
    sx_widget_redraw(w);
}

void sx_list_floating(SxWidget *w, SxWidget *owner)
{
    ((List *) w)->floating = 1;
    ((List *) w)->owner = owner;
    w->above = 1;                   /* over the page, scrolled or not */
    sx_widget_redraw(w);
}

int sx_list_get(SxWidget *w)
{
    return ((List *) w)->selected;
}

void sx_list_set(SxWidget *w, int selected)
{
    list_choose(w, selected, 0);
}

void sx_list_on_activate(SxWidget *w, void (*cb)(SxWidget *w, int row, void *data), void *data)
{
    List *l = (List *) w;
    l->on_activate = cb;
    l->activate_data = data;
    l->last_row = -1;
}

void sx_list_actions_on_hover(SxWidget *w, int on)
{
    ((List *) w)->acts_hover = on;
    ((List *) w)->cols_measured = 0;
    sx_widget_redraw(w);
}

void sx_list_multi(SxWidget *w, int on)
{
    List *l = (List *) w;
    l->multi = on;
    if (!on) {
        free(l->picked);
        l->picked = NULL;
    }
}

int sx_list_picked(SxWidget *w, int *rows, int max)
{
    List *l = (List *) w;
    int k = 0;
    for (int i = 0; l->picked && i < l->n; i++)
        if (l->picked[i] && k < max)
            rows[k++] = i;
    if (!k && l->selected >= 0 && l->selected < l->n && max > 0)
        rows[k++] = l->selected;        /* nothing picked: the chosen one */
    return k;
}

void sx_list_pick(SxWidget *w, int row, int on)
{
    List *l = (List *) w;
    if (row < 0 || row >= l->n || !picks_ready(l))
        return;
    l->picked[row] = (unsigned char) (on != 0);
    sx_widget_redraw(w);
}

/* ---- dropdown --------------------------------------------------------------------------- */
typedef struct {
    SxWidget base;
    char **items;
    int n, selected;
    SxWindow *popup;
    SxMenu *(*make)(SxWidget *w, void *data);   /* sx_dropdown_use_menu: a menu instead of the list */
    void *make_data;
    SxMenu *menu;                   /* the last one made (closed by the time the next opens) */
    char *label;                    /* sx_dropdown_label: on the closed box while the first is chosen */
    double cap;                     /* sx_dropdown_cap: the closed box no wider, pt (0: any) */
    int dot;                        /* sx_dropdown_dot: this one has the green dot, -1 none */
    SxWidget *find, *list;          /* the open one's: its search field (a long one only), its list */
    int *shown, n_shown;            /* the items in the list now, by their number (what was searched for) */
} Dropdown;

#define FIND_FROM 20                /* as many items: a search field over them */

static void dropdown_paint(SxWidget *w, SxCanvas *c)
{
    Dropdown *d = (Dropdown *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    XftColor fill;
    sx_state_color(w, &t->surface, &fill);
    sx_rrect_border(c, &fill, &t->border, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius), sx_line_px(a, t->border_width));
    int pad = sx_space(a, SX_TO_LABEL);
    double s = sx_pt(a, 3), cx = w->x + w->w - pad - s, cy = w->y + w->h / 2.0;
    if (d->selected >= 0 && d->selected < d->n) {   /* cut short with … before the chevron */
        char shown[512];
        int left = w->x + pad;
        if (d->dot == d->selected) {
            double r = sx_pt(a, 3);
            sx_circle(c, &t->ok, left + r, w->y + w->h / 2.0, r);
            left += (int) (2 * r) + sx_pt(a, 5.25);
        }
        sx_text_fit(a, a->font, d->label && !d->selected ? d->label : d->items[d->selected], (int) (cx - s) - sx_pt(a, 4.5) - left, shown,
                    sizeof shown);
        sx_text(c, a->font, w->disabled ? &t->disabled : &t->fg, left,
                w->y + (w->h - sx_font_height(a->font)) / 2, shown);
    }
    /* the chevron ▾ as two strokes */
    double lw = sx_stroke(s, 0.375);
    sx_line(c, &t->dim, cx - s, cy - s / 2, cx, cy + s / 2, lw);
    sx_line(c, &t->dim, cx, cy + s / 2, cx + s, cy - s / 2, lw);
    sx_focus_ring(w, c, w->x, w->y, w->w, w->h);
}

static int dropdown_full(const Dropdown *d, SxApp *a)      /* as wide as its longest item */
{
    int widest = d->label ? sx_text_width(a, a->font, d->label) : 0;
    for (int i = 0; i < d->n; i++) {
        int tw = sx_text_width(a, a->font, d->items[i]);
        if (tw > widest)
            widest = tw;
    }
    return widest + 3 * sx_space(a, SX_TO_LABEL) + sx_pt(a, 12);     /* the arrow: a room of its own */
}

static void dropdown_size(SxWidget *w, int *width, int *height)
{
    Dropdown *d = (Dropdown *) w;
    SxApp *a = w->win->app;
    int full = dropdown_full(d, a), cap = sx_pt(a, d->cap);
    *width = cap && full > cap ? cap : full;
    *height = sx_control_height(a);
}

/* the popup: a list with a thin border around it */
static void popup_paint(SxWindow *pw, SxCanvas *c, void *data)
{
    (void) data;
    SxTheme *t = &pw->app->theme;
    sx_fill(c, &t->border, 0, 0, pw->w, pw->h);
    sx_fill(c, &t->sidebar, 1, 1, pw->w - 2, pw->h - 2);
}

static int find_h(SxApp *a)
{
    return sx_control_height(a) + 2 * sx_pt(a, 3);
}

static void popup_layout(SxWindow *pw, void *data)
{
    Dropdown *d = data;
    int top = 1, in = sx_pt(pw->app, 3);
    if (d->find) {
        sx_widget_place(d->find, 1 + in, 1 + in, pw->w - 2 - 2 * in, sx_control_height(pw->app));
        top += find_h(pw->app);
    }
    if (d->list)
        sx_widget_place(d->list, 1, top, pw->w - 2, pw->h - 1 - top);
}

/* how well an item answers what's typed: 0 it begins with it, 1 a word of it does ("vie": Europe / Vienna), 2 it has it
 * somewhere, 3 not at all */
static int find_rank(const char *item, const char *what)
{
    if (sx_fold_prefix(item, what))
        return 0;
    for (const char *p = item; *p; p++)
        if (strchr(" /-(", *p) && sx_fold_prefix(p + 1, what))
            return 1;
    return sx_fold_contains(item, what) ? 2 : 3;
}

/* the list shows what the search field asks for, the best first; nothing typed: everything, at the chosen one */
static void find_typed(SxWidget *w, void *data)
{
    (void) w;
    Dropdown *d = data;
    char what[256];
    snprintf(what, sizeof what, "%s", sx_entry_get(d->find));
    char *ask = sx_trim(what);
    const char **rows = calloc((size_t) d->n + 1, sizeof *rows);
    if (!rows)
        return;
    d->n_shown = 0;
    for (int rank = 0; rank < 3; rank++)
        for (int i = 0; i < d->n; i++)
            if (*ask ? find_rank(d->items[i], ask) == rank : !rank) {
                rows[d->n_shown] = d->items[i];
                d->shown[d->n_shown++] = i;
            }
    sx_list_set_items(d->list, rows, d->n_shown, *ask ? (d->n_shown ? 0 : -1) : d->selected);
    free(rows);
}

/* the search field has the keyboard; what moves in the list and takes a row goes to the list */
static int find_key(SxWindow *pw, KeySym ks, unsigned state, void *data)
{
    (void) pw;
    Dropdown *d = data;
    ks = ks == XK_KP_Up ? XK_Up : ks == XK_KP_Down ? XK_Down : ks;
    if (ks != XK_Up && ks != XK_Down && ks != XK_Page_Up && ks != XK_Page_Down && ks != XK_Return && ks != XK_KP_Enter)
        return 0;
    if (d->n_shown)
        list_key(d->list, ks, NULL, state);
    return 1;
}

static void popup_chosen(SxWidget *list, void *data)
{
    Dropdown *d = data;
    int row = sx_list_get(list);
    if (d->shown)
        row = row >= 0 && row < d->n_shown ? d->shown[row] : -1;
    if (row < 0 || row >= d->n)
        return;
    d->selected = row;
    sx_window_close(list->win);         /* gone after this event; popup_closed then forgets it */
    sx_widget_redraw(&d->base);
    sx_widget_changed(&d->base);
}

static void popup_forget(Dropdown *d)
{
    d->popup = NULL;
    d->find = d->list = NULL;
    free(d->shown);
    d->shown = NULL;
    d->n_shown = 0;
}

static void popup_closed(SxWindow *pw, void *data)
{
    (void) pw;
    popup_forget(data);
}

static void dropdown_open(SxWidget *w, int clicked)
{
    Dropdown *d = (Dropdown *) w;
    SxApp *a = w->win->app;
    if (d->popup || !d->n)
        return;
    int rx, ry;
    Window child;
    if (d->make) {
        sx_menu_free(d->menu);
        d->menu = d->make(w, d->make_data);
        if (d->menu) {
            XTranslateCoordinates(a->dpy, w->win->win, a->root, w->x, w->y + w->h + sx_pt(a, 1.5), &rx, &ry, &child);
            sx_menu_popup(d->menu, rx, ry, clicked);
        }
        return;
    }
    XTranslateCoordinates(a->dpy, w->win->win, a->root, w->x, w->y + w->h + sx_pt(a, 1.5), &rx, &ry, &child);
    /* as tall as its items, but never past the screen: below the field if there's room, else
     * above it, else as much as fits (the list scrolls) */
    int find = d->n >= FIND_FROM ? find_h(a) : 0;
    int h = d->n * row_height(a) + 2 + find, sh = DisplayHeight(a->dpy, a->screen), gap = sx_pt(a, 6);
    int below = sh - ry - gap, above = ry - w->h - sx_pt(a, 1.5) - gap;
    if (h > below && above > below) {
        if (h > above)
            h = above;
        ry = ry - w->h - sx_pt(a, 3) - h;   /* over the field */
    } else if (h > below) {
        h = below;
    }
    if (h < row_height(a) * 3 + find)
        h = row_height(a) * 3 + find;
    int wide = find && w->w < sx_pt(a, 120) ? sx_pt(a, 120) : w->w;
    if (d->cap) {                       /* capped: open, the names are whole */
        int full = dropdown_full(d, a) + sx_pt(a, 9), sw = DisplayWidth(a->dpy, a->screen);
        if (wide < full)
            wide = full < sw ? full : sw;
        if (rx + wide > sw)
            rx = sw - wide;
    }
    d->popup = sx_popup_new(a, rx, ry, wide, h, popup_paint, NULL, d);
    if (!d->popup)
        return;
    SxWidget *list = sx_list_new(d->popup, (const char *const *) d->items, d->n, d->selected);
    sx_list_choose_only(list, 1);
    sx_widget_on_change(list, popup_chosen, d);
    d->list = list;
    if (find && (d->shown = malloc((size_t) d->n * sizeof *d->shown))) {
        for (int i = 0; i < d->n; i++)
            d->shown[i] = i;
        d->n_shown = d->n;
        d->find = sx_entry_new(d->popup, "", _("Find…"));
        sx_entry_search(d->find, 1);
        sx_entry_clearable(d->find, 1);
        sx_entry_live(d->find, 1);
        sx_widget_on_change(d->find, find_typed, d);
        d->popup->on_key = find_key;
    }
    d->popup->layout = popup_layout;
    d->popup->on_destroy = popup_closed;
    sx_window_relayout(d->popup);
    sx_window_focus(d->popup, d->find ? d->find : list);
}

static void dropdown_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    if (button != Button1)
        return;
    /* the popup takes the mouse from here on; this window won't see the release */
    w->win->grab = NULL;
    w->pressed = 0;
    dropdown_open(w, 1);
}

static int dropdown_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    if (ks == XK_space || ks == XK_Return || ks == XK_KP_Enter || ks == XK_Down) {
        dropdown_open(w, 0);
        return 1;
    }
    return 0;
}

static void dropdown_destroy(SxWidget *w)
{
    Dropdown *d = (Dropdown *) w;
    if (d->popup) {
        d->popup->on_destroy = NULL;    /* we're going first: it mustn't write back to us */
        sx_window_close(d->popup);
        popup_forget(d);
    }
    sx_menu_free(d->menu);
    for (int i = 0; i < d->n; i++)
        free(d->items[i]);
    free(d->items);
    free(d->label);
}

static const SxClass DROPDOWN = { .name = "dropdown", .paint = dropdown_paint, .size = dropdown_size,
                                  .press = dropdown_press, .key = dropdown_key, .destroy = dropdown_destroy };

void sx_dropdown_label(SxWidget *w, const char *text)
{
    Dropdown *d = (Dropdown *) w;
    free(d->label);
    d->label = strdup(text);
    sx_widget_redraw(w);
}

SxWidget *sx_dropdown_new(SxWindow *win, const char *const *items, int n, int selected)
{
    Dropdown *d = calloc(1, sizeof *d);
    d->base.cls = &DROPDOWN;
    d->base.visible = d->base.focusable = 1;
    d->items = calloc(n > 0 ? n : 1, sizeof *d->items);
    for (int i = 0; i < n; i++)
        d->items[i] = strdup(sx_tr(items[i]));   /* choices; a device's name has no translation: as it is */
    d->n = n;
    d->selected = selected;
    d->dot = -1;
    sx_window_add(win, &d->base);
    return &d->base;
}

void sx_dropdown_cap(SxWidget *w, double pt)
{
    ((Dropdown *) w)->cap = pt;
    sx_widget_redraw(w);
}

void sx_dropdown_dot(SxWidget *w, int item)
{
    Dropdown *d = (Dropdown *) w;
    if (d->dot != item) {
        d->dot = item;
        sx_widget_redraw(w);
    }
}

int sx_dropdown_get(SxWidget *w)
{
    return ((Dropdown *) w)->selected;
}

void sx_dropdown_set_items(SxWidget *w, const char *const *items, int n, int selected)
{
    Dropdown *d = (Dropdown *) w;
    if (d->popup && d->shown)           /* open and searched in: its rows are the old ones */
        sx_window_close(d->popup);
    for (int i = 0; i < d->n; i++)
        free(d->items[i]);
    free(d->items);
    d->items = calloc(n > 0 ? n : 1, sizeof *d->items);
    for (int i = 0; i < n; i++)
        d->items[i] = strdup(sx_tr(items[i]));
    d->n = n;
    d->selected = selected < n ? selected : 0;
    sx_widget_redraw(w);
}

void sx_dropdown_use_menu(SxWidget *w, SxMenu *(*make)(SxWidget *w, void *data), void *data)
{
    ((Dropdown *) w)->make = make;
    ((Dropdown *) w)->make_data = data;
}

void sx_dropdown_pick(SxWidget *w, int selected)
{
    Dropdown *d = (Dropdown *) w;
    if (selected < 0 || selected >= d->n)
        return;
    d->selected = selected;
    sx_widget_redraw(w);
    sx_widget_changed(w);
}

void sx_dropdown_set(SxWidget *w, int selected)
{
    Dropdown *d = (Dropdown *) w;
    if (selected >= 0 && selected < d->n)
        d->selected = selected;
    sx_widget_redraw(w);
}

void sx_list_on_menu(SxWidget *w, void (*cb)(SxWidget *w, int row, void *data), void *data)
{
    ((List *) w)->on_menu = cb;
    ((List *) w)->menu_data = data;
}

void sx_list_headers(SxWidget *w, const char *const *names, int n)
{
    List *l = (List *) w;
    free(l->head);
    l->head = NULL;
    if (n > 0) {
        size_t len = 1;
        for (int i = 0; i < n; i++)
            len += strlen(sx_tr(names[i])) + 1;
        l->head = calloc(1, len);
        for (int i = 0; i < n; i++) {
            if (i)
                strcat(l->head, "\t");
            strcat(l->head, sx_tr(names[i]));
        }
    }
    l->cols_measured = 0;
    l->widths_read = 0;                 /* other columns: their own widths */
    sx_widget_redraw(w);
}

void sx_list_on_sort(SxWidget *w, void (*cb)(SxWidget *w, int col, int desc, void *data), void *data)
{
    List *l = (List *) w;
    l->on_sort = cb;
    l->sort_data = data;
}
