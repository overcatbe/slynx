/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The form a page is built in. A page only says what comes next (a heading, a text, a label with
 * its control); the form puts them under each other in the page's scroll region, labels in one
 * column, controls in the next. So no page ever does pixel arithmetic. */
#include "sys.h"
#include <stdlib.h>
#include <string.h>

enum { R_HEADING, R_TEXT, R_ROW, R_WIDE, R_GAP, R_LINE, R_ITEM, R_BESIDE };

#define MAX_LINE 24

typedef struct {
    int kind;
    SxWidget *label, *control;
    SxWidget *line[MAX_LINE];       /* R_LINE: several controls side by side */
    int n_line;
    int height;                     /* R_WIDE: this tall (pixels at scale 1); 0 = as it asks */
    int fill_room;                  /* R_WIDE from form_fill: shares what's left down to the window's bottom */
    int group;                      /* 0: always there; else shown with its group (form_show_group) */
    int tab;                        /* 0: on every tab; else only on that tab (form_show_tab) */
    int out;                        /* hidden right now */
    int colw[MAX_LINE];             /* R_ITEM: its list's column widths, from the right (form_layout) */
    SxWidget *rule;                 /* the line under it, when the next row is a row too (form_layout) */
    int flush;                      /* R_LINE from form_line_left: at the page's left edge, not under the labels */
    int col;                        /* 0 the left column, 1 the right (form_column) */
    int per;                        /* R_LINE: this many side by side, then the next line, in columns (form_per_line) */
} Row;

struct SysForm {
    SxWindow *win;
    SxScroll *scroll;
    const SysPage *page;
    Row rows[128];
    int n;
    void *state;
    int group;                      /* rows added now go into this group */
    int col;                        /* rows added now go into this column (form_column) */
    int tab, shown_tab;             /* rows added now go on this tab; the tab shown (0: all) */
    unsigned long long hidden;      /* the groups not shown, one bit each (1 … 63) */
    int dirty;
    int no_apply;                   /* this tab does its own saving: no Apply / Revert at the bottom */
    SxWidget *header;               /* stays above the scrolling content (a page's tabs) */
    int full_width;                 /* a page of lists: as wide as the window, not a reading width */
    int view_h;                     /* how tall the page's visible part is (form_fill rows use it) */
    void (*on_change)(void *data);
    void *data;
    unsigned token;                 /* this page's own number: a new page at the same address has another */
    struct FormTimer {              /* form_after: timers that end with the page */
        SysForm *f;
        void (*cb)(SysForm *f);
        int id;                     /* sx_after's, 0 = free */
    } timers[8];
};

SysForm *form_new(SxWindow *win, SxScroll *scroll, const SysPage *page)
{
    SysForm *f = calloc(1, sizeof *f);
    f->win = win;
    f->scroll = scroll;
    f->page = page;
    static unsigned made;
    f->token = ++made;
    return f;
}

unsigned form_token(SysForm *f)
{
    return f->token;
}

static void timer_fired(SxApp *app, void *data)
{
    (void) app;
    struct FormTimer *t = data;
    t->id = 0;
    t->cb(t->f);
}

int form_after(SysForm *f, int ms, void (*cb)(SysForm *f))
{
    for (int i = 0; i < 8; i++)
        if (!f->timers[i].id) {
            f->timers[i] = (struct FormTimer) { f, cb, 0 };
            f->timers[i].id = sx_after(f->win->app, ms, timer_fired, &f->timers[i]);
            return f->timers[i].id;
        }
    return 0;
}

void form_free(SysForm *f)
{
    for (int i = 0; i < 8; i++)         /* the page goes: its timers with it */
        if (f->timers[i].id)
            sx_after_cancel(f->win->app, f->timers[i].id);
    form_theme_free(f);
    for (int i = 0; i < f->n; i++) {
        if (f->rows[i].label)
            sx_widget_destroy(f->rows[i].label);
        if (f->rows[i].control)
            sx_widget_destroy(f->rows[i].control);
        for (int k = 0; k < f->rows[i].n_line; k++)
            sx_widget_destroy(f->rows[i].line[k]);
        if (f->rows[i].rule)
            sx_widget_destroy(f->rows[i].rule);
    }
    if (f->header)                      /* the tabs above it go with the page */
        sx_widget_destroy(f->header);
    free(f->state);
    free(f);
}

SxWindow *form_window(SysForm *f)
{
    return f->win;
}

const SysPage *form_page(SysForm *f)
{
    return f->page;
}

void *form_state(SysForm *f)
{
    if (!f->state)
        f->state = calloc(1, 4096);         /* plenty for a page's handful of pointers */
    return f->state;
}

/* the new row, or NULL when the form is full (then the widgets are just not shown) */
static Row *add(SysForm *f, int kind, SxWidget *label, SxWidget *control)
{
    if (f->n == (int) (sizeof f->rows / sizeof f->rows[0]))
        return NULL;
    Row *r = &f->rows[f->n++];
    *r = (Row) { .kind = kind, .label = label, .control = control, .group = f->group, .tab = f->tab, .col = f->col };
    return r;
}

void form_heading(SysForm *f, const char *text)
{
    add(f, R_HEADING, sx_label_new(f->win, _(text), SX_LABEL_HEADING), NULL);   /* texts: translated here */
}

void form_text(SysForm *f, const char *text)
{
    add(f, R_TEXT, sx_para_new(f->win, _(text), SX_LABEL_DIM), NULL);
}

void form_row(SysForm *f, const char *label, SxWidget *control)
{
    add(f, R_ROW, label ? sx_label_new(f->win, _(label), SX_LABEL_NORMAL) : NULL, control);
}

void form_line(SysForm *f, const char *label, SxWidget *const *controls, int n)
{
    if (n > MAX_LINE)
        n = MAX_LINE;
    Row *r = add(f, R_LINE, label ? sx_label_new(f->win, _(label), SX_LABEL_NORMAL) : NULL, NULL);
    if (!r)
        return;
    for (int k = 0; k < n; k++)
        r->line[k] = controls[k];
    r->n_line = n;
}

/* controls side by side from the page's left edge (buttons under a picture), not indented to where
 * the controls of labelled rows begin */
/* one thing on the left (the colour wheel), a column of others beside it (the harmonies) */
void form_beside(SysForm *f, SxWidget *left, SxWidget *const *stack, int n)
{
    if (n > MAX_LINE)
        n = MAX_LINE;
    Row *r = add(f, R_BESIDE, NULL, left);
    if (!r)
        return;
    for (int k = 0; k < n; k++)
        r->line[k] = stack[k];
    r->n_line = n;
}

void form_line_left(SysForm *f, SxWidget *const *controls, int n)
{
    form_line(f, NULL, controls, n);
    if (f->n)
        f->rows[f->n - 1].flush = 1;
}

void form_item(SysForm *f, SxWidget *what, SxWidget *const *controls, int n)
{
    if (n > MAX_LINE - 1)
        n = MAX_LINE - 1;
    Row *r = add(f, R_ITEM, NULL, what);
    if (!r)
        return;
    for (int k = 0; k < n; k++)
        r->line[k] = controls[k];
    r->n_line = n;
}

void form_group(SysForm *f, int group)
{
    f->group = group > 0 && group < 64 ? group : 0;
}

void form_show_group(SysForm *f, int group, int visible)
{
    if (group <= 0 || group >= 64)
        return;
    if (visible)
        f->hidden &= ~(1ull << group);
    else
        f->hidden |= 1ull << group;
    sx_window_relayout(f->win);
}

/* a row going or coming back: its widgets with it */
static void show_row(Row *r, int on)
{
    if (!on) {
        /* a hidden row (its tab, its group) keeps everything in it hidden, even what the page
         * showed by itself meanwhile (a button it shows when something's connected) */
        r->out = 1;
        if (r->label)
            sx_widget_show(r->label, 0);
        if (r->control)
            sx_widget_show(r->control, 0);
        for (int k = 0; k < r->n_line; k++)
            sx_widget_show(r->line[k], 0);
        return;
    }
    if (r->out == !on)
        return;
    r->out = !on;
    if (r->label)
        sx_widget_show(r->label, on);
    if (r->control)
        sx_widget_show(r->control, on);
    for (int k = 0; k < r->n_line; k++)
        sx_widget_show(r->line[k], on);
}

/* Two columns (a tab as wide as the window, its content in two halves): rows
 * added after form_column(f, 1) go into the right one, form_column(f, 0) back to the left. A new
 * tab starts on the left. Too narrow a window for two: one under the other, left first. */
void form_column(SysForm *f, int col)
{
    f->col = col == FORM_TOP ? 2 : col ? 1 : 0;
}

static int row_on(SysForm *f, const Row *r)
{
    return (!r->group || !(f->hidden & 1ull << r->group)) && (!r->tab || !f->shown_tab || r->tab == f->shown_tab);
}

/* the tab shown has a right column (or a top row across both) */
static int has_right(SysForm *f)
{
    for (int i = 0; i < f->n; i++)
        if (f->rows[i].col && row_on(f, &f->rows[i]))
            return 1;
    return 0;
}

/* two columns side by side only when each gets at least this (px at scale 1) */
#define COL_MIN 340

static int has_col(SysForm *f, int col)
{
    for (int i = 0; i < f->n; i++)
        if (f->rows[i].col == col && row_on(f, &f->rows[i]))
            return 1;
    return 0;
}

/* the line just added: n side by side, then on in the next line, lined up in columns (six
 * harmonies as 3 + 3; "Corners [3] px  Borders [1] px" over "Padding … Spacing …") */
void form_per_line(SysForm *f, int n)
{
    if (f->n && f->rows[f->n - 1].kind == R_LINE)
        f->rows[f->n - 1].per = n > 0 && n < MAX_LINE ? n : 0;
}

void form_tab(SysForm *f, int tab)
{
    f->col = 0;
    f->tab = tab > 0 ? tab : 0;
}

void form_show_tab(SysForm *f, int tab)
{
    f->shown_tab = tab;
    sx_window_relayout(f->win);
}

void form_tall(SysForm *f, SxWidget *control, int height)
{
    Row *r = add(f, R_WIDE, NULL, control);
    if (r)
        r->height = height;
}

/* as tall as the window lets it be, leaving `room` (px at scale 1) under it in view; never lower
 * than `least` */
/* a list as tall as the window lets it be: at least `least`, then what the rows under it leave
 * (measured, not guessed: form_layout lays out twice), never taller than its own rows need.
 * `room` is no longer used (it was a guess of what comes under it) */
void form_fill(SysForm *f, SxWidget *control, int least, int room)
{
    (void) room;
    Row *r = add(f, R_WIDE, NULL, control);
    if (r) {
        r->height = least;
        r->fill_room = 1;
    }
}

void form_view_height(SysForm *f, int h)
{
    f->view_h = h;
}

void form_wide(SysForm *f, SxWidget *control)
{
    add(f, R_WIDE, NULL, control);
}

void form_gap(SysForm *f)
{
    add(f, R_GAP, NULL, NULL);
}

void form_changed(SysForm *f)
{
    f->dirty = 1;
    if (f->on_change)
        f->on_change(f->data);
}

void form_full_width(SysForm *f)
{
    f->full_width = 1;
}

int form_is_full_width(SysForm *f)
{
    if (has_right(f))                   /* two columns: the whole window */
        return 1;
    return f->full_width;
}

void form_header(SysForm *f, SxWidget *w)
{
    f->header = w;
}

SxWidget *form_get_header(SysForm *f)
{
    return f->header;
}

void form_show_apply(SysForm *f, int on)
{
    f->no_apply = !on;
    if (f->on_change)
        f->on_change(f->data);
}

int form_apply_shown(SysForm *f)
{
    return !f->no_apply;
}

int form_dirty(SysForm *f)
{
    return f->dirty;
}

void form_clean(SysForm *f)
{
    f->dirty = 0;
    if (f->on_change)
        f->on_change(f->data);
}

void form_on_change(SysForm *f, void (*cb)(void *data), void *data)
{
    f->on_change = cb;
    f->data = data;
}

/* Top to bottom. The label column is as wide as the widest label; a control keeps the width it
 * asks for, up to what is left. Returns nothing: it tells the scroll region how tall it all is. */
/* a settings row (a label and its control, controls side by side, a list's row): lines between */
static int is_row(int kind)
{
    return kind == R_ROW || kind == R_LINE || kind == R_ITEM;
}

/* one layout of the rows; every growing list gets extra pixels over its least height, by its
 * column (extra[col]: the top row 2, the left 0, the right 1; -1 that column scrolls anyway); the
 * growing lists in each column counted, and where each column ended; *two: side by side. The
 * height it all took */
static int layout_pass(SysForm *f, int x, int width, const int extra[3], int n_fill[3], int col_end[3], int *two_out)
{
    SxApp *a = f->win->app;
    int pad = sx_px(a, a->theme.padding), gap = sx_px(a, a->theme.spacing), ch = sx_control_height(a);
    int lw = 0, w, h;
    /* R_ITEM: one list = the item rows next to each other (hidden ones don't break it); its
     * columns are as wide as their widest entry, a text column at most a third of the room the
     * list really has: its column's, when the page shows two (not the whole page's: then the row
     * began left of its column, Network's address on top of "eth0") */
    int two_cols = has_col(f, 1) && width >= 2 * sx_px(a, COL_MIN) + 6 * pad;
    for (int i = 0; i < f->n;) {
        if (f->rows[i].kind != R_ITEM) {
            i++;
            continue;
        }
        int end = i, colw[MAX_LINE] = { 0 }, is_text[MAX_LINE] = { 0 };
        int room = two_cols && f->rows[i].col != 2 ? (width - 6 * pad) / 2 : width;
        for (; end < f->n && f->rows[end].kind == R_ITEM; end++) {
            Row *r = &f->rows[end];
            int on = (!r->group || !(f->hidden & 1ull << r->group)) && (!r->tab || !f->shown_tab || r->tab == f->shown_tab);
            if (!on)
                continue;
            for (int k = 0; k < r->n_line; k++) {
                int cw, chh, col = r->n_line - 1 - k;
                sx_widget_size(r->line[k], &cw, &chh);
                if (r->line[k]->cls == f->rows[end].control->cls) {
                    is_text[col] = 1;   /* a text column (a label, like the first) */
                    if (cw > room / 3)
                        cw = room / 3;
                }
                if (cw > colw[col])
                    colw[col] = cw;
            }
        }
        /* still too wide (several text columns): the text columns give way, widest first, so the
         * name keeps a quarter of the row; buttons stay whole */
        int used = 0;
        for (int c = 0; c < MAX_LINE; c++)
            used += colw[c] ? colw[c] + gap : 0;
        for (int over = used + gap - room * 3 / 4; over > 0;) {
            int widest = -1;
            for (int c = 0; c < MAX_LINE; c++)
                if (is_text[c] && colw[c] > 0 && (widest < 0 || colw[c] > colw[widest]))
                    widest = c;
            if (widest < 0)
                break;
            int take = over < colw[widest] / 2 ? over : colw[widest] / 2;
            if (take < 1)
                break;
            colw[widest] -= take;
            over -= take;
        }
        for (; i < end; i++)
            memcpy(f->rows[i].colw, colw, sizeof colw);
    }
    /* two columns side by side when the tab has a right one and each half gets at least 340 px (the window is 70 % of the screen, minus two sidebars);
     * else one: the right column's rows after the left's */
    int two = has_col(f, 1) && width >= 2 * sx_px(a, COL_MIN) + 6 * pad;
    int full_x = x, full_w = width, col_gap = 6 * pad, bottom = 0, top_y = 2 * pad;
    static const int ORDER[3] = { 2, 0, 1 };    /* the row across the top first, then the columns */
    for (int o = 0; o < 3; o++) {
        int pass = ORDER[o];
        int top_here = pass != 2 || has_col(f, 2);  /* no top row on this tab: its pass only hides the others' */
        lw = 0;
        for (int i = 0; i < f->n; i++)
            if ((f->rows[i].kind == R_ROW || f->rows[i].kind == R_LINE) && f->rows[i].label &&
                (!two || f->rows[i].col == pass)) {
                sx_widget_size(f->rows[i].label, &w, &h);
                if (w > lw)
                    lw = w;
            }
        lw += 2 * pad;
        if (pass == 2) {
            width = full_w;
            x = full_x;
        } else if (two) {
            width = (full_w - col_gap) / 2;
            x = pass ? full_x + width + col_gap : full_x;
        } else {
            width = full_w;
            x = full_x;
        }
        int y = pass == 2 ? 2 * pad : two || !pass ? top_y : bottom, first = pass == 2 || two || !pass;
        for (int i = 0; i < f->n; i++) {
            Row *r = &f->rows[i];
            if (r->col != pass)
                continue;
            int on = row_on(f, r);
            show_row(r, on);
            if (r->rule)
                sx_widget_show(r->rule, 0);         /* placed again below, if it belongs */
            if (!on)
                continue;
            int was_first = first;
            first = 0;
            switch (r->kind) {
            case R_HEADING:
                if (!was_first)
                    y += 2 * pad;               /* a section starts with some air */
                sx_widget_size(r->label, &w, &h);
                sx_scroll_place(f->scroll, r->label, x, y, width, h);
                y += h + pad;
                break;
            case R_TEXT:
                h = sx_para_height(r->label, width);
                sx_scroll_place(f->scroll, r->label, x, y, width, h);
                y += h + pad;
                break;
            case R_ROW: {
                int rh = ch;
                if (r->control) {
                    sx_widget_size(r->control, &w, &h);
                    if (h > rh)
                        rh = h;
                    int cw = w > width - lw ? width - lw : w;
                    sx_scroll_place(f->scroll, r->control, x + lw, y, cw, h > ch ? h : ch);
                }
                if (r->label)
                    sx_scroll_place(f->scroll, r->label, x, y, lw - pad, ch);
                y += rh + gap;
                break;
            }
            case R_WIDE:
                if (r->control->cls->height_for)
                    h = r->control->cls->height_for(r->control, width);   /* wrapping text: its lines */
                else
                    sx_widget_size(r->control, &w, &h);
                if (r->fill_room) {             /* a growing list */
                    int natural = h, least = sx_px(a, r->height);   /* natural: what its rows need (0: it doesn't say) */
                    int ex = extra[r->col];
                    if (ex < 0) {               /* the page scrolls anyway: all its rows, no box in a box */
                        int most = f->view_h * 2 / 3;
                        h = natural > ch ? (natural < most ? natural : most) : least;
                    } else {                    /* the page fits: least, plus its share of what's left */
                        h = least + ex;
                        if (natural > ch && natural < h)
                            h = natural > least ? natural : least;
                    }
                    n_fill[r->col]++;
                } else if (r->height) {
                    h = sx_px(a, r->height);
                }
                sx_scroll_place(f->scroll, r->control, x, y, width, h);
                y += h + gap;
                break;
            case R_LINE: {
                /* side by side, each at the width it asks for, a gap between. Too wide for the page:
                 * a text first (a description in front of its buttons) gives way, cut with "…", the
                 * controls stay whole; choices side by side (a row of radio buttons) go on in a new
                 * line under the first, never on top of each other */
                int indent = r->flush ? 0 : lw;
                if (r->per) {                   /* a grid: per in a line, each column as wide as its widest */
                    int cw[MAX_LINE] = { 0 }, rh = ch, row_y = y;
                    for (int k = 0; k < r->n_line; k++) {
                        sx_widget_size(r->line[k], &w, &h);
                        if (w > cw[k % r->per])
                            cw[k % r->per] = w;
                        if (h > rh)
                            rh = h;
                    }
                    if (r->flush && cw[0] < lw - 2 * gap)
                        cw[0] = lw - 2 * gap;   /* its own labels first: the controls under the page's */
                    int cx = x + indent;
                    for (int k = 0; k < r->n_line; k++) {
                        if (k && k % r->per == 0) {
                            cx = x + indent;
                            row_y += rh + gap;
                        }
                        sx_widget_size(r->line[k], &w, &h);
                        sx_scroll_place(f->scroll, r->line[k], cx, row_y, w, h > ch ? h : ch);
                        cx += cw[k % r->per] + 2 * gap;
                    }
                    if (r->label)
                        sx_scroll_place(f->scroll, r->label, x, y, lw - pad, ch);
                    y = row_y + rh + gap;
                    break;
                }
                int cx = x + indent, rh = ch, rest = 0, total = 0;
                int text_first = r->n_line > 1 && !strcmp(r->line[0]->cls->name, "label");
                for (int k = 0; k < r->n_line; k++) {
                    sx_widget_size(r->line[k], &w, &h);
                    if (h > rh)
                        rh = h;
                    if (!r->line[k]->visible)
                        continue;
                    total += w + (k ? 2 * gap : 0);
                    if (k > 0)
                        rest += w + 2 * gap;
                }
                int fits = x + indent + total <= x + width, row_y = y;
                for (int k = 0; k < r->n_line; k++) {
                    sx_widget_size(r->line[k], &w, &h);
                    if (!fits && text_first && k == 0 && cx + w + 2 * gap + rest > x + width)
                        w = x + width - cx - 2 * gap - rest;
                    if (!fits && !text_first && k > 0 && cx + w > x + width && r->line[k]->visible) {
                        cx = x + indent;        /* the next line */
                        row_y += rh + gap;
                    }
                    if (cx + w > x + width)
                        w = x + width - cx;
                    if (w < 0)
                        w = 0;
                    sx_scroll_place(f->scroll, r->line[k], cx, row_y, w, h > ch ? h : ch);
                    if (r->line[k]->visible)
                        cx += w + 2 * gap;
                }
                if (r->label)
                    sx_scroll_place(f->scroll, r->label, x, y, lw - pad, ch);
                y = row_y + rh + gap;
                break;
            }
            case R_ITEM: {
                /* a list's row: what it is on the left, its buttons on the right in columns as wide
                 * as the widest button in that column on the whole page, so the rows line up */
                int rh = ch, right = x + width;
                for (int k = r->n_line - 1; k >= 0; k--) {
                    int col = r->n_line - 1 - k;
                    sx_widget_size(r->line[k], &w, &h);
                    if (h > rh)
                        rh = h;
                    right -= r->colw[col];
                    sx_scroll_place(f->scroll, r->line[k], right, y, r->colw[col], h > ch ? h : ch);
                    right -= gap;
                }
                right -= gap;
                sx_scroll_place(f->scroll, r->control, x, y, right - x > 0 ? right - x : 0, rh);
                y += rh + gap;
                break;
            }
            case R_BESIDE: {                /* the left one at the page's edge, the column beside it */
                int lwid, lh, sx2, sy2 = y;
                sx_widget_size(r->control, &lwid, &lh);
                sx_scroll_place(f->scroll, r->control, x, y, lwid, lh);
                sx2 = x + lwid + 6 * pad;
                int total = 0, room = x + width - sx2;
                /* a paragraph in the column wraps to the room it has there (Documentation → Programs) */
#define BESIDE_SIZE(wd)                                                                           \
    do {                                                                                          \
        sx_widget_size(wd, &w, &h);                                                               \
        if ((wd)->cls->height_for) {                                                              \
            w = room;                                                                             \
            h = (wd)->cls->height_for(wd, room);                                                  \
        }                                                                                         \
    } while (0)
                for (int k = 0; k < r->n_line; k++) {
                    BESIDE_SIZE(r->line[k]);
                    total += (h > ch ? h : ch) + (k ? gap : 0);
                }
                if (total < lh)
                    sy2 = y + (lh - total) / 2;     /* the column in the middle beside it */
                for (int k = 0; k < r->n_line; k++) {
                    BESIDE_SIZE(r->line[k]);
                    int hh = h > ch ? h : ch;
                    sx_scroll_place(f->scroll, r->line[k], sx2, sy2, w < room ? w : room, hh);
                    sy2 += hh + gap;
                }
#undef BESIDE_SIZE
                y += (lh > total ? lh : total) + gap;
                break;
            }
            case R_GAP:
                y += 2 * pad;
                break;
            }
            /* settings rows one under the other: a thin line between them, in the gap */
            if (is_row(r->kind)) {
                int next = -1;
                for (int j = i + 1; j < f->n && next < 0; j++) {
                    Row *q = &f->rows[j];
                    if (q->col == r->col && row_on(f, q))
                        next = j;
                }
                if (next >= 0 && is_row(f->rows[next].kind)) {
                    if (!r->rule)
                        r->rule = sx_rule_new(f->win);
                    sx_widget_show(r->rule, 1);
                    sx_scroll_place(f->scroll, r->rule, x, y - gap / 2 - 1, width, 1);
                }
            }
        }
        col_end[pass] = y + 2 * pad;
        if (pass == 2)
            top_y = bottom = top_here ? y + pad : 2 * pad;   /* the columns start under it */
        else if (two)
            bottom = y > bottom ? y : bottom;   /* the taller column */
        else
            bottom = y;
    }
    sx_scroll_content(f->scroll, bottom + 2 * pad);
    *two_out = two;
    return bottom + 2 * pad;
}

/* the rows into the scroll region; growing lists (form_fill) take what's left down to the bottom,
 * shared, so a page fills the window instead of scrolling inside a small box */
void form_layout(SysForm *f, int x, int width)
{
    int none[3] = { 0, 0, 0 }, n_fill[3] = { 0, 0, 0 }, end[3] = { 0, 0, 0 }, two = 0, d1[3] = { 0, 0, 0 }, d2[3] = { 0, 0, 0 }, d3 = 0;
    int used = layout_pass(f, x, width, none, n_fill, end, &two);
    int all = n_fill[0] + n_fill[1] + n_fill[2];
    if (!all || !f->view_h)
        return;
    int extra[3];
    /* the page as one: the lists share what's left under all of it (the page scrolls: all rows) */
    int shared = f->view_h > used ? (f->view_h - used) / all : -1;
    extra[0] = extra[1] = extra[2] = shared;
    if (two && shared >= 0)             /* side by side: each column shares what's left under it */
        for (int c = 0; c < 2; c++)
            if (n_fill[c])
                extra[c] = f->view_h > end[c] ? (f->view_h - end[c]) / n_fill[c] : -1;
    layout_pass(f, x, width, extra, d1, d2, &d3);
}
