/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A text field of several lines (an editor for a little text: options, a list, a note).
 *
 * The text is one buffer with "\n" between the lines; the cursor is a byte offset, always at the
 * start of a character (UTF-8). It's shown in rows: without wrapping a row is a line, and a long one
 * runs on to the right (the view follows the cursor sideways); with sx_textbox_wrap a long line
 * goes on in the next row, broken after a space (a word longer than the row: between characters).
 * Up and Down go by rows and keep the column the cursor was in (in pixels, as a proportional font
 * has no columns). It tells (on_change) after every edit.
 * The selection: dragged with the mouse, or Ctrl+A for everything; typing, Backspace, Delete or
 * Ctrl+V replace it, Ctrl+C copies it, Ctrl+X cuts it, a key that moves ends it. Other programs
 * get it for a middle click (PRIMARY), and a middle click here puts theirs in where you clicked.
 * sx_textbox_readonly: a text to read and copy from, not to change: no frame, no cursor, only
 * dragging, Ctrl+A and Ctrl+C (with nothing selected Ctrl+C is the program's, as other keys are).
 *
 * The field everything people write goes into (a mail, a persona, a chapter; code goes into
 * sx_code): Ctrl+Z undoes (typing a word at a time, a paste or a cut at once), Ctrl+Shift+Z or
 * Ctrl+Y does it again; Ctrl+F finds (F3: the next); web addresses can show as links while writing
 * (sx_textbox_links), lines starting with # as headings (sx_textbox_markdown); marks (old, new, a
 * note: AIcoveSX's suggestions) move along with every edit. Every change goes through edit(): the
 * undo step, the marks, the addresses, and the rows of only the paragraphs it touched laid out anew
 * (a long chapter stays quick). */
#include "slynx.h"
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>

typedef struct {
    SxWidget base;
    char *text;
    int len, cap;
    int cursor;             /* byte offset */
    int anchor;             /* the selection's other end (= cursor: nothing selected) */
    int selecting;          /* button 1 is down in the text: dragging moves the cursor, the anchor stays */
    int paste_at;           /* a middle click: where what comes goes */
    int readonly;           /* sx_textbox_readonly: read, selected, copied; never changed */
    int dim_from;           /* sx_textbox_dim_from: rows from this byte on in the quiet colour (-1 none) */
    XftFont *font;          /* sx_textbox_font (the caller's), else the app's */
    int top;                /* the first line shown */
    int bar_drag, bar_from, bar_top, bar_hot;   /* its bar held (where the press was, top then); the mouse by it */
    int left;               /* pixels the lines are moved left, for a long line */
    int want_x;             /* Up/Down: the x the cursor came from (-1: take it from the cursor) */
    int rows;               /* how many lines high it likes to be */
    int chars;              /* how wide, in characters (0: the usual) */
    int wrap;               /* long lines go on in the next row */
    /* the rows: where each starts and ends (bytes); made again after an edit or a new width */
    int *rs, *re, n_rows, rows_cap, rows_w, rows_dirty;
    /* sx_textbox_on_link: web addresses in the text, in the accent and underlined, a click opens */
    void (*on_link)(SxWidget *w, const char *url, void *data);
    void *link_data;
    void (*on_menu)(SxWidget *w, const char *url, void *data);     /* sx_textbox_on_menu: a right click */
    void *menu_data;
    int *lk;                /* from, to of each address (bytes), n_lk pairs */
    int n_lk, press_at;
    Cursor hand;
    int hand_on;
    int show_links;         /* sx_textbox_links: addresses as links while writing too */
    int markdown;           /* sx_textbox_markdown: lines starting with # in the accent */
    /* undo / redo: each step what was there (del) and what came (ins) at pos, the cursor before and after */
    struct Step {
        int pos, dn, in, cb, ca;
        char *del, *ins;
        long long at;               /* when (ms): typing in a row goes into one step */
        struct Kept { int id, from, to; } *kept;    /* numbered marks it swallowed or cut, as they were before it */
        int n_kept;
    } *undo, *redo;
    int n_undo, cap_undo, n_redo, cap_redo;
    int replaying, group_open, modified;
    SxCodeMark *marks;      /* sx_textbox_marks: n_marks, the one you're on cur_mark (-1 none) */
    int n_marks, cap_marks, cur_mark;
    char *(*on_copy)(SxWidget *w, size_t from, size_t to, void *data);
    int (*on_mark)(SxWidget *w, int mark, int click, void *data);
    void *copy_data, *mark_data;
    char find_last[256];
} Text;

/* the web addresses in the text: http:// or https:// up to a space, < > or a quote; the dot or
 * bracket a sentence puts after one isn't part of it */
static void find_links(Text *t)
{
    free(t->lk);
    t->lk = NULL;
    t->n_lk = 0;
    if (!(t->on_link || t->show_links) || !t->text)
        return;
    int cap = 0;
    for (const char *p = t->text; (p = strstr(p, "http")); ) {
        if (strncasecmp(p, "http://", 7) && strncasecmp(p, "https://", 8)) {
            p += 4;
            continue;
        }
        if (p > t->text && (p[-1] == '/' || ((unsigned char) p[-1] > 32 && strchr("<\"'( [", p[-1]) == NULL &&
                                              ((unsigned char) p[-1] & 0x80) == 0 && p[-1] != '\n'))) {
            p += 4;                         /* inside a word ("xhttp…"): not one */
            continue;
        }
        const char *e = p;
        int open = 0, close = 0;
        while (*e && (unsigned char) *e > 32 && !strchr("<>\"", *e)) {
            open += *e == '(', close += *e == ')';
            e++;
        }
        while (e > p && (strchr(".,;:!?'", e[-1]) || (e[-1] == ')' && close > open))) {
            close -= e[-1] == ')';
            e--;
        }
        if (e - p > 10) {
            if (t->n_lk == cap) {
                int *n = realloc(t->lk, sizeof *n * 2 * (size_t) (cap = cap ? cap * 2 : 16));
                if (!n)
                    return;
                t->lk = n;
            }
            t->lk[2 * t->n_lk] = (int) (p - t->text);
            t->lk[2 * t->n_lk + 1] = (int) (e - t->text);
            t->n_lk++;
        }
        p = e > p ? e : p + 4;
    }
    for (const char *p = t->text; (p = strchr(p, '@')); p++) {  /* mail addresses: name@example.org */
        const char *l = p, *r = p + 1;
        while (l > t->text && (isalnum((unsigned char) l[-1]) || strchr("._%+-", l[-1])))
            l--;
        while (*r && (isalnum((unsigned char) *r) || *r == '.' || *r == '-'))
            r++;
        while (r > p + 1 && (r[-1] == '.' || r[-1] == '-'))
            r--;
        while (l < p && *l == '.')
            l++;
        const char *dot = memchr(p + 1, '.', (size_t) (r - p - 1));
        if (l == p || !dot || dot == p + 1 || r - dot < 3)
            continue;
        int from = (int) (l - t->text), to = (int) (r - t->text), inside = 0;
        for (int k = 0; k < t->n_lk && !inside; k++)       /* part of a web address: that one stays */
            inside = from < t->lk[2 * k + 1] && to > t->lk[2 * k];
        if (inside)
            continue;
        if (t->n_lk == cap) {
            int *n = realloc(t->lk, sizeof *n * 2 * (size_t) (cap = cap ? cap * 2 : 16));
            if (!n)
                return;
            t->lk = n;
        }
        t->lk[2 * t->n_lk] = from;
        t->lk[2 * t->n_lk + 1] = to;
        t->n_lk++;
        p = r - 1;
    }
}

static int link_at(Text *t, int pos)        /* the address there: its index, -1 none */
{
    for (int i = 0; i < t->n_lk; i++)
        if (pos >= t->lk[2 * i] && pos < t->lk[2 * i + 1])
            return i;
    return -1;
}

static XftFont *font_of(Text *t)
{
    return t->font ? t->font : t->base.win->app->font;
}

/* the room between the frame and the text; read-only has no frame: the text at its edge */
static int pad(Text *t)
{
    SxApp *a = t->base.win->app;
    return t->readonly ? 0 : sx_space(a, SX_ROW);
}

static int line_h(Text *t)
{
    return sx_font_height(font_of(t)) + sx_pt(t->base.win->app, 1.5);
}

static int visible_rows(Text *t)
{
    int n = (t->base.h - 2 * pad(t)) / line_h(t);
    return n > 1 ? n : 1;
}

static void sel_range(Text *t, int *from, int *to)
{
    *from = t->anchor < t->cursor ? t->anchor : t->cursor;
    *to = t->anchor < t->cursor ? t->cursor : t->anchor;
}

static int has_sel(Text *t)
{
    return t->anchor != t->cursor;
}

static int line_start(Text *t, int i)
{
    while (i > 0 && t->text[i - 1] != '\n')
        i--;
    return i;
}

static int line_end(Text *t, int i)
{
    while (i < t->len && t->text[i] != '\n')
        i++;
    return i;
}

static int prev_char(Text *t, int i)
{
    if (i <= 0)
        return 0;
    i--;
    while (i > 0 && ((unsigned char) t->text[i] & 0xC0) == 0x80)
        i--;
    return i;
}

static int next_char(Text *t, int i)
{
    if (i >= t->len)
        return t->len;
    i++;
    while (i < t->len && ((unsigned char) t->text[i] & 0xC0) == 0x80)
        i++;
    return i;
}

/* the room a row has, in pixels */
static int room(Text *t)
{
    SxApp *a = t->base.win->app;
    return t->base.w - 2 * pad(t) - sx_pt(a, 6);
}

typedef struct {
    int *s, *e, n, cap;
} Rows;

static void rows_add(Rows *r, int s, int e)
{
    if (r->n == r->cap) {
        int cap = r->cap ? r->cap * 2 : 64;
        int *ns = realloc(r->s, sizeof *ns * (size_t) cap);
        if (!ns)
            return;
        r->s = ns;
        int *ne = realloc(r->e, sizeof *ne * (size_t) cap);
        if (!ne)
            return;
        r->e = ne;
        r->cap = cap;
    }
    r->s[r->n] = s;
    r->e[r->n++] = e;
}

/* one piece of a line [i, e) in rows of w pixels: as much as fits, broken after the last space in it */
static void lay_piece(Text *t, int i, int e, int w, Rows *out)
{
    if (!t->wrap || w <= 0) {
        rows_add(out, i, e);
        return;
    }
    SxApp *a = t->base.win->app;
    XftFont *f = font_of(t);
    for (int s = i;;) {
        int x = 0, k = s, space = -1;
        while (k < e) {
            int nk = next_char(t, k), cw = sx_text_width_n(a, f, t->text + k, nk - k);
            if (x + cw > w && k > s)
                break;
            x += cw;
            if (t->text[k] == ' ')
                space = nk;
            k = nk;
        }
        if (k >= e) {
            rows_add(out, s, e);
            return;
        }
        int brk = space > s ? space : k;
        rows_add(out, s, brk);
        s = brk;
    }
}

/* one line [i, e): marks with rows of their own (SX_MARK_ROWS) begin and end a row */
static void lay_line(Text *t, int i, int e, int w, Rows *out)
{
    int s = i;
    while (t->wrap) {
        int next = e;
        for (int k = 0; k < t->n_marks; k++)
            if (t->marks[k].kind & SX_MARK_ROWS && t->marks[k].to > t->marks[k].from)
                for (int q = 0; q < 2; q++) {
                    int edge = (int) (q ? t->marks[k].to : t->marks[k].from);
                    if (edge > s && edge < next)
                        next = edge;
                }
        if (next >= e)
            break;
        lay_piece(t, s, next, w, out);
        s = next;
    }
    lay_piece(t, s, e, w, out);
}

static void rows_take(Text *t, Rows *r)     /* r becomes the rows */
{
    free(t->rs);
    free(t->re);
    t->rs = r->s, t->re = r->e, t->n_rows = r->n, t->rows_cap = r->cap;
}

/* the rows, all made again when the text or the width changed (an edit: relayout, below) */
static void make_rows(Text *t)
{
    int w = room(t);
    if (!t->rows_dirty && t->rows_w == w && t->n_rows)
        return;
    Rows r = { 0 };
    for (int i = 0;;) {
        int e = line_end(t, i);
        lay_line(t, i, e, w, &r);
        if (e >= t->len)
            break;
        i = e + 1;
    }
    rows_take(t, &r);
    t->rows_w = w;
    t->rows_dirty = 0;
}

static int first_row_from(Text *t, int pos)     /* the first row starting at pos or later */
{
    int lo = 0, hi = t->n_rows;
    while (lo < hi) {
        int m = (lo + hi) / 2;
        if (t->rs[m] < pos)
            lo = m + 1;
        else
            hi = m;
    }
    return lo;
}

/* an edit changed the lines [ls, le_old] into [ls, le_new]: their rows anew, the rows after it moved */
static void relayout(Text *t, int ls, int le_old, int le_new, int delta)
{
    int r0 = first_row_from(t, ls), r1 = first_row_from(t, le_old + 1);
    Rows nr = { 0 };
    for (int i = ls;;) {
        int e = line_end(t, i);
        lay_line(t, i, e, t->rows_w, &nr);
        if (e >= le_new)
            break;
        i = e + 1;
    }
    Rows all = { 0 };
    int total = r0 + nr.n + (t->n_rows - r1);
    all.s = malloc(sizeof *all.s * (size_t) (total + 1));
    all.e = malloc(sizeof *all.e * (size_t) (total + 1));
    if (!all.s || !all.e) {
        free(all.s), free(all.e), free(nr.s), free(nr.e);
        t->rows_dirty = 1;
        return;
    }
    all.cap = total + 1;
    memcpy(all.s, t->rs, sizeof *all.s * (size_t) r0);
    memcpy(all.e, t->re, sizeof *all.e * (size_t) r0);
    memcpy(all.s + r0, nr.s, sizeof *all.s * (size_t) nr.n);
    memcpy(all.e + r0, nr.e, sizeof *all.e * (size_t) nr.n);
    for (int k = r1; k < t->n_rows; k++) {
        all.s[r0 + nr.n + k - r1] = t->rs[k] + delta;
        all.e[r0 + nr.n + k - r1] = t->re[k] + delta;
    }
    all.n = total;
    free(nr.s), free(nr.e);
    rows_take(t, &all);
}

static int n_rows(Text *t)
{
    make_rows(t);
    return t->n_rows > 0 ? t->n_rows : 1;
}

/* the row the byte offset i is in (at a break between rows: the next one) */
static int row_of(Text *t, int i)
{
    make_rows(t);
    int lo = 0, hi = t->n_rows - 1, r = 0;  /* the last row starting at i or before */
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (t->rs[m] <= i)
            r = m, lo = m + 1;
        else
            hi = m - 1;
    }
    return r;
}

/* how far into row r the cursor can go: its end, or before it when the row goes on in the next */
static int row_last(Text *t, int r)
{
    if (r + 1 < t->n_rows && t->rs[r + 1] == t->re[r])
        return prev_char(t, t->re[r]);
    return t->re[r];
}

/* in row r: the character nearest to x pixels */
static int at_x(Text *t, int r, int x)
{
    SxApp *a = t->base.win->app;
    make_rows(t);
    if (r < 0)
        r = 0;
    if (r >= t->n_rows)
        r = t->n_rows - 1;
    int s = t->rs[r], e = row_last(t, r), best = s, best_d = 1 << 30;
    for (int i = s;; i = next_char(t, i)) {
        int d = abs(sx_text_width_n(a, font_of(t), t->text + s, i - s) - x);
        if (d < best_d)
            best_d = d, best = i;
        if (i >= e)
            break;
    }
    return best;
}

static int cursor_x(Text *t)
{
    SxApp *a = t->base.win->app;
    int s = t->rs[row_of(t, t->cursor)];
    return sx_text_width_n(a, font_of(t), t->text + s, t->cursor - s);
}

/* the cursor stays in view: up, down and (without wrapping) sideways */
static void follow(Text *t)
{
    SxApp *a = t->base.win->app;
    int l = row_of(t, t->cursor), rows = visible_rows(t);
    if (l < t->top)
        t->top = l;
    if (l >= t->top + rows)
        t->top = l - rows + 1;
    if (t->wrap) {
        t->left = 0;
        return;
    }
    int room_ = room(t), cx = cursor_x(t);
    if (cx - t->left > room_)
        t->left = cx - room_ + sx_pt(a, 30);
    if (cx - t->left < 0)
        t->left = cx > sx_pt(a, 30) ? cx - sx_pt(a, 30) : 0;
}

/* its bar: where along the box and how long (rows shown of all); 0 when all fit */
static int bar_box(Text *t, int *by, int *bh)
{
    SxWidget *w = &t->base;
    SxApp *a = w->win->app;
    int rows = visible_rows(t), n = n_rows(t), track = w->h - 2 * pad(t);
    if (n <= rows || n <= 0 || track <= 0)
        return 0;
    *bh = track * rows / n;
    if (*bh < sx_pt(a, 9))
        *bh = sx_pt(a, 9);
    *by = track * t->top / n;
    if (*by + *bh > track)
        *by = track - *bh;
    return 1;
}

static int on_bar(Text *t, int x)
{
    int by, bh;
    return bar_box(t, &by, &bh) && x >= t->base.w - sx_pt(t->base.win->app, 7.5);
}

static void hand_cursor(Text *t, int on);
static int mark_at(Text *t, int x, int y);

static int by_int(const void *x, const void *y)
{
    return *(const int *) x - *(const int *) y;
}

/* one row [s, e): its pieces as they look: links (accent, underlined), marks (new: in the accent,
 * old: in the quiet colour; a note: dotted under it) */
static void draw_row(Text *t, SxCanvas *c, int s, int e, int x, int y, const XftColor *ink)
{
    SxApp *a = t->base.win->app;
    SxTheme *th = &a->theme;
    XftFont *f = font_of(t);
    int cut[130], nc = 0, lh = line_h(t), one = sx_pt(a, 0.75) > 0 ? sx_pt(a, 0.75) : 1;
    cut[nc++] = s, cut[nc++] = e;
    for (int k = 0; k < t->n_lk && nc < 126; k++)
        for (int q = 0; q < 2; q++)
            if (t->lk[2 * k + q] > s && t->lk[2 * k + q] < e)
                cut[nc++] = t->lk[2 * k + q];
    for (int k = 0; k < t->n_marks && nc < 126; k++) {
        int mf = (int) t->marks[k].from, mt = (int) t->marks[k].to;
        if (mf > s && mf < e)
            cut[nc++] = mf;
        if (mt > s && mt < e)
            cut[nc++] = mt;
    }
    qsort(cut, (size_t) nc, sizeof *cut, by_int);
    for (int i = 0; i + 1 < nc; i++) {
        int pa = cut[i], pb = cut[i + 1];
        if (pb <= pa)
            continue;
        int link = link_at(t, pa) >= 0, kind = 0, now = 0;
        for (int k = 0; k < t->n_marks; k++)
            if ((int) t->marks[k].from <= pa && (int) t->marks[k].to > pa && t->marks[k].to > t->marks[k].from)
                kind = SX_MARK_KIND(t->marks[k].kind), now |= k == t->cur_mark;
        int px = x + sx_text_width_n(a, f, t->text + s, pa - s), pw = sx_text_width_n(a, f, t->text + pa, pb - pa);
        const XftColor *col = kind == SX_MARK_OLD ? &th->dim : kind == SX_MARK_NEW ? &th->accent : kind ? &th->fg : link ? &th->accent : ink;
        sx_text_n(c, f, col, px, y, t->text + pa, pb - pa);
        if (link && !kind)
            sx_fill(c, &th->accent, px, y + f->ascent + sx_pt(a, 1.5), pw, one);
        if (kind == SX_MARK_NOTE)
            for (int dx = 0; dx < pw; dx += 3 * 2 * one)
                sx_fill(c, now ? &th->accent : &th->focus, px + dx, y + lh - 2 * one - 1, 2 * 2 * one, 2 * one);
    }
}

/* the places in row [s, e) where words are gone: a small wedge in the accent, pointing up into the gap. last: the line ends
 * with this row */
static void draw_gaps(Text *t, SxCanvas *c, int s, int e, int last, int x, int y)
{
    SxApp *a = t->base.win->app;
    int lh = line_h(t), h = sx_pt(a, 3) > 3 ? sx_pt(a, 3) : 3;
    for (int k = 0; k < t->n_marks; k++) {
        int at = (int) t->marks[k].from;
        if (SX_MARK_KIND(t->marks[k].kind) != SX_MARK_GAP || at < s || at > e || (at == e && !last))
            continue;
        int px = x + sx_text_width_n(a, font_of(t), t->text + s, at - s);
        for (int i = 0; i < h; i++)
            sx_fill(c, &a->theme.accent, px - i, y + lh - h + i, 2 * i + 1, 1);
    }
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Text *t = (Text *) w;
    SxApp *a = w->win->app;
    SxTheme *th = &a->theme;
    XftFont *f = font_of(t);
    int r = sx_line_px(a, th->radius), bw = sx_line_px(a, th->border_width) > 0 ? sx_line_px(a, th->border_width) : 1;
    if (!t->readonly)               /* a field to write in; read-only text lies on the page */
        sx_rrect_border(c, &th->surface, w->focus ? &th->focus : &th->border, w->x, w->y, w->w, w->h, r, bw);
    else
        bw = 0;
    if (!w->hover && t->hand_on)        /* the pointer left: the hand goes */
        hand_cursor(t, 0);
    int p = pad(t), lh = line_h(t), rows = visible_rows(t), n = n_rows(t);
    if (t->top > n - rows)          /* room for more (it grew): no rows left hidden above */
        t->top = n - rows > 0 ? n - rows : 0;
    sx_canvas_clip(c, w->x + p, w->y + p, w->w - 2 * p, w->h - 2 * p);
    const XftColor *ink = w->disabled ? &th->disabled : &th->fg;
    int cur = row_of(t, t->cursor), from, to;
    sel_range(t, &from, &to);
    XftColor sel;
    if (from != to)
        sx_color_mix(a, t->readonly ? &th->bg : &th->surface, &th->accent, 40, &sel);
    for (int row = 0; row < rows && t->top + row < t->n_rows; row++) {
        int r = t->top + row, s = t->rs[r], e = t->re[r];
        int y = w->y + p + row * lh, x = w->x + p - t->left;
        int sa = from > s ? from : s, sb = to < e ? to : e;
        if (from != to && sa <= sb && from <= e && to >= s) {    /* selected: the text on the accent */
            int x0 = sx_text_width_n(a, f, t->text + s, sa - s), x1 = sx_text_width_n(a, f, t->text + s, sb - s);
            if (to > e && e < t->len && t->text[e] == '\n')     /* the line's end with it: a space more */
                x1 += sx_text_width(a, f, " ");
            if (x1 > x0)
                sx_fill(c, &sel, x + x0, y, x1 - x0, lh);
        }
        const XftColor *row_ink = t->dim_from >= 0 && s >= t->dim_from && !w->disabled ? &th->dim : ink;
        if (t->markdown && !w->disabled && t->text[line_start(t, s)] == '#')
            row_ink = &th->accent;          /* a heading (# …): in the accent */
        draw_row(t, c, s, e, x, y, row_ink);
        draw_gaps(t, c, s, e, r + 1 >= t->n_rows || t->rs[r + 1] != e, x, y);
        if (w->focus && !t->readonly && r == cur)
            sx_fill(c, &th->focus, x + cursor_x(t), y, sx_pt(a, 1.5) > 0 ? sx_pt(a, 1.5) : 1, sx_font_height(f));
    }
    if (from != to)
        XftColorFree(a->dpy, a->visual, a->cmap, &sel);
    sx_canvas_unclip(c);
    int by, bh;
    if (bar_box(t, &by, &bh)) {         /* more lines than fit: a bar on the right, to drag */
        int wide = t->bar_hot || t->bar_drag ? sx_pt(a, 4.5) : sx_pt(a, 2.25);
        sx_fill(c, t->bar_drag ? &th->fg : &th->dim, w->x + w->w - wide - sx_pt(a, 0.75) - bw, w->y + p + by, wide, bh);
    }
}

static void size(SxWidget *w, int *width, int *height)
{
    Text *t = (Text *) w;
    SxApp *a = w->win->app;
    *width = t->chars ? t->chars * sx_text_width(a, font_of(t), "0") + 2 * pad(t) : sx_pt(a, 360);
    *height = t->rows * line_h(t) + 2 * pad(t);
}

/* the selection, for another program's middle click */
static char *selected_text(SxWidget *w)
{
    Text *t = (Text *) w;
    int from, to;
    sel_range(t, &from, &to);
    if (from != to && t->on_copy)
        return t->on_copy(w, (size_t) from, (size_t) to, t->copy_data);
    return from == to ? NULL : strndup(t->text + from, (size_t) (to - from));
}

static void claim(Text *t)
{
    if (has_sel(t))
        sx_primary_claim(&t->base, selected_text);
}

/* the character under a point in the widget (rows above or below: the first or last shown, one
 * further: dragging past the edge scrolls) */
static int at_point(Text *t, int x, int y)
{
    int lh = line_h(t), p = pad(t), dy = y - p, vr = visible_rows(t);
    int row;
    if (dy < 0) {
        int step = 1 + (-dy) / (lh * 3 > 0 ? lh * 3 : 1);
        if (vr > 0 && step > vr)
            step = vr;
        row = -step;
    } else if (y >= t->base.h - p) {
        int over = y - (t->base.h - p);
        int step = 1 + over / (lh * 3 > 0 ? lh * 3 : 1);
        if (vr > 0 && step > vr)
            step = vr;
        row = vr - 1 + step;
    } else {
        row = dy / (lh > 0 ? lh : 1);
        if (row >= vr)
            row = vr - 1;
    }
    return at_x(t, t->top + row, x - p + t->left);
}

static void middle_pasted(const char *text, void *data);

/* link k as the program gets it: a web address as it is, a mail address as mailto:… (malloc'd) */
static char *link_url(Text *t, int k)
{
    int a = t->lk[2 * k], b = t->lk[2 * k + 1], web = !strncasecmp(t->text + a, "http", 4);
    size_t n = (size_t) (b - a) + 8;
    char *u = malloc(n);
    if (u)
        snprintf(u, n, "%s%.*s", web ? "" : "mailto:", b - a, t->text + a);
    return u;
}

static void press(SxWidget *w, int x, int y, int button)
{
    Text *t = (Text *) w;
    if (button == Button3 && t->on_menu) {  /* a right click: the program's menu, about the link there */
        int at = at_point(t, x, y), k = link_at(t, at);
        char *url = k >= 0 ? link_url(t, k) : NULL;
        t->on_menu(w, url, t->menu_data);
        free(url);
        return;
    }
    if (button != Button1 && button != Button2)
        return;
    SxApp *a = w->win->app;
    if (button == Button2 && t->readonly)   /* nothing goes in */
        return;
    if (button == Button1 && on_bar(t, x)) {    /* the bar: held, the text follows the mouse */
        int by, bh;
        bar_box(t, &by, &bh);
        int track = w->h - 2 * pad(t), n = n_rows(t), max = n - visible_rows(t);
        if (y - pad(t) < by || y - pad(t) >= by + bh) {     /* beside it: its middle jumps there */
            t->top = (y - pad(t) - bh / 2) * n / (track > 0 ? track : 1);
            t->top = t->top < 0 ? 0 : t->top > max ? max : t->top;
        }
        t->bar_drag = 1;
        t->bar_from = y;
        t->bar_top = t->top;
        sx_widget_redraw(w);
        return;
    }
    int at = at_point(t, x, y);
    if (button == Button2) {            /* middle click: the selection (PRIMARY) goes in here */
        t->paste_at = at;
        sx_primary_get(a, middle_pasted, t);
        return;
    }
    t->press_at = at;                   /* an address clicked (not dragged over): opened on release */
    t->cursor = t->anchor = at;         /* a click: the cursor here, nothing selected; dragging selects */
    t->selecting = 1;
    t->want_x = -1;
    sx_drag_repeat(w, pad(t), w->h - pad(t));
    sx_widget_redraw(w);
}

static void drag(SxWidget *w, int x, int y)
{
    Text *t = (Text *) w;
    if (t->selecting) {
        int at = at_point(t, x, y);
        if (at != t->cursor) {
            t->cursor = at;
            follow(t);
            sx_widget_redraw(w);
        }
        return;
    }
    if (!t->bar_drag)
        return;
    int track = w->h - 2 * pad(t), n = n_rows(t), max = n - visible_rows(t);
    if (track <= 0)
        return;
    int to = t->bar_top + (int) ((long) (y - t->bar_from) * n / track);
    to = to < 0 ? 0 : to > max ? max : to;
    if (to != t->top) {
        t->top = to;
        sx_widget_redraw(w);
    }
}

static void release(SxWidget *w, int x, int y, int inside)
{
    Text *t = (Text *) w;
    sx_drag_repeat_stop(w);
    if (t->selecting) {
        t->selecting = 0;
        claim(t);
        int k = t->on_link && inside && t->cursor == t->anchor ? link_at(t, t->press_at) : -1;
        if (k >= 0) {                       /* clicked, not selected: the address goes to the program */
            char *url = link_url(t, k);
            if (url)
                t->on_link(w, url, t->link_data);
            free(url);
            return;
        }
        int m = t->on_mark && inside && t->cursor == t->anchor ? mark_at(t, x, y) : -1;
        if (m >= 0 && t->on_mark(w, m, 0, t->mark_data)) {
            t->on_mark(w, m, 1, t->mark_data);
            return;
        }
    }
    if (t->bar_drag) {
        t->bar_drag = 0;
        t->bar_hot = inside && on_bar(t, x);
        sx_widget_redraw(w);
    }
}

/* the mark at x, y (in the widget), the last one there that isn't a note; -1: none */
static int mark_at(Text *t, int x, int y)
{
    int lh = line_h(t), p = pad(t), row = lh > 0 && y >= p ? (y - p) / lh : -1, r = t->top + row, found = -1;
    if (row < 0 || row >= visible_rows(t) || r >= n_rows(t) || !t->n_rows)
        return -1;
    SxApp *a = t->base.win->app;
    int s = t->rs[r], e = t->re[r];
    for (int k = 0; k < t->n_marks; k++) {
        int mf = (int) t->marks[k].from, mt = (int) t->marks[k].to, kind = SX_MARK_KIND(t->marks[k].kind);
        mf = mf < s ? s : mf, mt = mt > e ? e : mt;
        if (!kind || kind == SX_MARK_NOTE || mf >= mt)
            continue;
        int x0 = p - t->left + sx_text_width_n(a, font_of(t), t->text + s, mf - s),
            x1 = p - t->left + sx_text_width_n(a, font_of(t), t->text + s, mt - s);
        if (x >= x0 && x < x1)
            found = k;
    }
    return found;
}

int sx_textbox_mark_at_pointer(SxWidget *w)
{
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask;
    if (!XQueryPointer(w->win->app->dpy, w->win->win, &r, &ch, &rx, &ry, &wx, &wy, &mask))
        return -1;
    return mark_at((Text *) w, wx - w->x, wy - w->y);
}

void sx_textbox_on_copy(SxWidget *w, char *(*cb)(SxWidget *w, size_t from, size_t to, void *data), void *data)
{
    ((Text *) w)->on_copy = cb, ((Text *) w)->copy_data = data;
}

void sx_textbox_on_mark(SxWidget *w, int (*cb)(SxWidget *w, int mark, int click, void *data), void *data)
{
    ((Text *) w)->on_mark = cb, ((Text *) w)->mark_data = data;
}

int sx_textbox_top(SxWidget *w)
{
    return ((Text *) w)->top;
}

void sx_textbox_set_top(SxWidget *w, int row)
{
    Text *t = (Text *) w;
    int most = n_rows(t) - visible_rows(t);
    t->top = row > most ? most : row;
    t->top = t->top < 0 ? 0 : t->top;
    sx_widget_redraw(w);
}

static void hand_cursor(Text *t, int on)
{
    SxApp *a = t->base.win->app;
    if (on && !t->hand_on) {
        if (!t->hand)
            t->hand = XCreateFontCursor(a->dpy, XC_hand2);
        XDefineCursor(a->dpy, t->base.win->win, t->hand);
        t->hand_on = 1;
    } else if (!on && t->hand_on) {
        XUndefineCursor(a->dpy, t->base.win->win);
        t->hand_on = 0;
    }
}

static void motion(SxWidget *w, int x, int y)
{
    Text *t = (Text *) w;
    if (on_bar(t, x) != t->bar_hot) {
        t->bar_hot = !t->bar_hot;
        sx_widget_redraw(w);
    }
    int k = t->on_mark ? mark_at(t, x, y) : -1, hand = k >= 0 && t->on_mark(w, k, 0, t->mark_data);
    if (t->n_lk || t->on_mark)          /* over an address, a mark to click: the hand */
        hand_cursor(t, !t->bar_hot && (hand || (t->n_lk && link_at(t, at_point(t, x, y)) >= 0)));
}

static int scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Text *t = (Text *) w;
    int max = n_rows(t) - visible_rows(t);
    int to = t->top + 3 * dir;
    if (to > max)
        to = max;
    if (to < 0)
        to = 0;
    if (to == t->top)
        return 0;
    t->top = to;
    sx_widget_redraw(w);
    return 1;
}

static void grow(Text *t, int more)
{
    if (t->len + more + 1 <= t->cap)
        return;
    while (t->len + more + 1 > t->cap)
        t->cap = t->cap ? t->cap * 2 : 256;
    t->text = realloc(t->text, (size_t) t->cap);
}

static long long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return (long long) tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

static void step_free(struct Step *st)
{
    free(st->del);
    free(st->ins);
    free(st->kept);
}

static void redo_clear(Text *t)
{
    for (int i = 0; i < t->n_redo; i++)
        step_free(&t->redo[i]);
    t->n_redo = 0;
}

static int push_step(struct Step **v, int *n, int *cap, const struct Step *st)
{
    if (*n == *cap) {
        int nc = *cap ? *cap * 2 : 64;
        struct Step *nv = realloc(*v, sizeof *nv * (size_t) nc);
        if (!nv)
            return 0;
        *v = nv;
        *cap = nc;
    }
    (*v)[(*n)++] = *st;
    return 1;
}

static int spacey(const char *s, int n)     /* ends a word: a space, a line end */
{
    return n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\n' || s[n - 1] == '\t');
}

/* what an edit did, for Ctrl+Z: typing goes on in the step before (a word at a time: a space ends
 * it, so does a pause), Backspace and Delete in a row too; anything else is a step of its own */
static int record(Text *t, int pos, const char *del, int dn, const char *ins, int in, int cb, int ca)     /* 1: into the step before */
{
    if (t->replaying)
        return 0;
    redo_clear(t);
    long long now = now_ms();
    struct Step *last = t->n_undo ? &t->undo[t->n_undo - 1] : NULL;
    int typing = dn == 0 && in > 0 && in <= 4, backing = in == 0 && dn > 0 && dn <= 4;
    if (last && t->group_open && now - last->at < 1500) {
        if (typing && last->dn == 0 && pos == last->pos + last->in &&
            !(spacey(last->ins, last->in) && !spacey(ins, in))) {   /* the word goes on */
            char *n = realloc(last->ins, (size_t) (last->in + in + 1));
            if (n) {
                memcpy(n + last->in, ins, (size_t) in);
                last->in += in;
                n[last->in] = 0;
                last->ins = n;
                last->ca = ca;
                last->at = now;
                return 1;
            }
        }
        if (backing && last->in == 0 && (pos + dn == last->pos || pos == last->pos)) {   /* Backspace, Delete */
            char *n = malloc((size_t) (last->dn + dn + 1));
            if (n) {
                if (pos + dn == last->pos) {        /* backwards: before what went */
                    memcpy(n, del, (size_t) dn);
                    memcpy(n + dn, last->del, (size_t) last->dn);
                    last->pos = pos;
                } else {
                    memcpy(n, last->del, (size_t) last->dn);
                    memcpy(n + last->dn, del, (size_t) dn);
                }
                last->dn += dn;
                n[last->dn] = 0;
                free(last->del);
                last->del = n;
                last->ca = ca;
                last->at = now;
                return 1;
            }
        }
    }
    struct Step st = { pos, dn, in, cb, ca, strndup(del, (size_t) dn), strndup(ins, (size_t) in), now, NULL, 0 };
    if (!st.del || !st.ins || !push_step(&t->undo, &t->n_undo, &t->cap_undo, &st)) {
        step_free(&st);
        return 0;
    }
    if (t->n_undo > 1000) {                 /* the oldest go: memory stays in bounds */
        step_free(&t->undo[0]);
        memmove(t->undo, t->undo + 1, sizeof *t->undo * (size_t) (t->n_undo - 1));
        t->n_undo--;
    }
    t->group_open = typing || backing;
    return 0;
}

/* the numbered marks an edit of [from, to) is about to swallow or cut, for the step it goes into. pos, dn: what that step
 * had taken out before (dn 0: a new one), so the places are those from before all of it */
static void keep_marks(struct Step *st, const SxCodeMark *marks, int n, int from, int to, int pos, int dn)
{
    for (int i = 0; i < n; i++) {
        int id = marks[i].kind >> 8, a = (int) marks[i].from, b = (int) marks[i].to, had = 0;
        if (!id || ((a < from || a > to) && (b < from || b > to)))
            continue;
        for (int k = 0; k < st->n_kept; k++)
            had |= st->kept[k].id == id;
        struct Kept *kv = had ? NULL : realloc(st->kept, sizeof *kv * (size_t) (st->n_kept + 1));
        if (!kv)
            continue;
        st->kept = kv;
        kv[st->n_kept++] = (struct Kept) { id, a > pos ? a + dn : a, b > pos ? b + dn : b };
    }
}

static void marks_back(Text *t, const struct Step *st)      /* undone: they are where they were */
{
    for (int k = 0; k < st->n_kept; k++)
        for (int i = 0; i < t->n_marks; i++)
            if (t->marks[i].kind >> 8 == st->kept[k].id) {
                t->marks[i].from = (size_t) st->kept[k].from;
                t->marks[i].to = (size_t) st->kept[k].to;
                t->rows_dirty = 1;
            }
}

static size_t moved(size_t p, int from, int to, int delta)    /* a mark's edge after an edit */
{
    if ((int) p <= from)
        return p;
    if ((int) p >= to)
        return (size_t) ((int) p + delta);
    return (size_t) from;
}

/* the one place the text changes: [from, to) becomes s (n bytes); the cursor after it */
static void edit(Text *t, int from, int to, const char *s, int n)
{
    int dn = to - from, delta = n - dn, cb = t->cursor;
    char *del = dn > 0 ? strndup(t->text + from, (size_t) dn) : NULL;
    int quick = !t->rows_dirty && t->n_rows && t->rows_w == room(t);
    int ls = quick ? line_start(t, from) : 0, le_old = quick ? line_end(t, to) : 0;
    grow(t, delta > 0 ? delta : 0);
    memmove(t->text + from + n, t->text + to, (size_t) (t->len - to + 1));
    memcpy(t->text + from, s, (size_t) n);
    t->len += delta;
    t->cursor = from + n;
    struct Step *last = t->n_undo ? &t->undo[t->n_undo - 1] : NULL;
    int pos0 = last ? last->pos : 0, dn0 = last ? last->dn : 0;
    int joined = record(t, from, del ? del : "", dn, s, n, cb, t->cursor);
    if (dn > 0 && !t->replaying && t->n_undo)
        keep_marks(&t->undo[t->n_undo - 1], t->marks, t->n_marks, from, to, joined ? pos0 : 0, joined ? dn0 : 0);
    free(del);
    for (int i = 0; i < t->n_marks; i++) {   /* marks move with the text */
        t->marks[i].from = moved(t->marks[i].from, from, to, delta);
        t->marks[i].to = moved(t->marks[i].to, from, to, delta);
    }
    if (quick)
        relayout(t, ls, le_old, le_old + delta, delta);
    else
        t->rows_dirty = 1;
    if (t->show_links || t->on_link)
        find_links(t);
    t->modified = 1;
}

static void insert(Text *t, const char *s, int n)
{
    edit(t, t->cursor, t->cursor, s, n);
}

static void erase(Text *t, int from, int to)
{
    edit(t, from, to, "", 0);
}

/* Ctrl+Z (back 1) and Ctrl+Shift+Z (on: 0): a step back or again, its cursor with it */
static int undo_redo(Text *t, int back)
{
    struct Step st;
    if (back ? !t->n_undo : !t->n_redo)
        return 0;
    st = back ? t->undo[--t->n_undo] : t->redo[--t->n_redo];
    t->replaying = 1;
    if (back)
        edit(t, st.pos, st.pos + st.in, st.del, st.dn);
    else
        edit(t, st.pos, st.pos + st.dn, st.ins, st.in);
    t->replaying = 0;
    if (back)
        marks_back(t, &st);
    t->cursor = t->anchor = back ? st.cb : st.ca;
    if (t->cursor > t->len)
        t->cursor = t->anchor = t->len;
    if (!push_step(back ? &t->redo : &t->undo, back ? &t->n_redo : &t->n_undo, back ? &t->cap_redo : &t->cap_undo, &st))
        step_free(&st);
    t->group_open = 0;
    return 1;
}

/* Up/Down by `n` rows, keeping the column (pixels) */
static void vertical(Text *t, int n)
{
    if (t->want_x < 0)
        t->want_x = cursor_x(t);
    int l = row_of(t, t->cursor) + n, last = n_rows(t) - 1;
    if (l < 0)
        l = 0;
    if (l > last)
        l = last;
    t->cursor = at_x(t, l, t->want_x);
}

static void clip_pasted(const char *text, void *data);

/* what's selected away (typing, Ctrl+X): 1 if there was something */
static int sel_delete(Text *t)
{
    int from, to;
    sel_range(t, &from, &to);
    if (from == to)
        return 0;
    erase(t, from, to);
    t->anchor = t->cursor;
    return 1;
}

static void find_answer(int button, const char *text, void *data)
{
    Text *t = data;
    if (button != 1 || !text || !*text)
        return;
    snprintf(t->find_last, sizeof t->find_last, "%s", text);
    sx_textbox_find(&t->base, t->find_last, 0);
}

static void find_ask(Text *t)
{
    const char *b[] = { _("Cancel"), _("Find") };
    sx_ask_text(t->base.win->app, t->base.win, _("Find"), _("Find in the text (F3: the next one)"), t->find_last, -1,
                b, 2, find_answer, t);
}

static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    Text *t = (Text *) w;
    int ctrl = state & ControlMask, edited = 0, keep_x = 0;
    if (ctrl && (ks == XK_a || ks == XK_A)) {
        t->anchor = 0;
        t->cursor = t->len;
        claim(t);
        sx_widget_redraw(w);
        return 1;
    }
    if (ctrl && (ks == XK_c || ks == XK_C || ks == XK_Insert)) {
        char *s = selected_text(w);
        if (s) {
            sx_clip_set(w->win->app, s, 0);
            free(s);
            return 1;
        }
        return !t->readonly;            /* read-only, nothing selected: the program's Ctrl+C */
    }
    if (t->readonly)                    /* nothing else: no edits, no cursor to move */
        return 0;
    if (ctrl && (ks == XK_z || ks == XK_Z || ks == XK_y || ks == XK_Y)) {     /* undo, and again */
        if (undo_redo(t, (ks == XK_z || ks == XK_Z) && !(state & ShiftMask))) {
            t->want_x = -1;
            follow(t);
            sx_widget_redraw(w);
            sx_widget_changed(w);
        }
        return 1;
    }
    if (ctrl && (ks == XK_f || ks == XK_F)) {   /* find: asked in a small window */
        find_ask(t);
        return 1;
    }
    if (ks == XK_F3 || (ctrl && (ks == XK_g || ks == XK_G))) {
        if (*t->find_last)
            sx_textbox_find(w, t->find_last, (state & ShiftMask) != 0);
        else
            find_ask(t);
        return 1;
    }
    if (ctrl && (ks == XK_x || ks == XK_X)) {
        char *s = selected_text(w);
        if (s) {
            sx_clip_set(w->win->app, s, 0);
            free(s);
            sel_delete(t);
            follow(t);
            sx_widget_redraw(w);
            sx_widget_changed(w);
        }
        return 1;
    }
    if (ctrl && (ks == XK_v || ks == XK_V)) {
        sx_clip_get(w->win->app, clip_pasted, t);
        return 1;
    }
    if (ks == XK_Shift_L || ks == XK_Shift_R || ks == XK_Control_L || ks == XK_Control_R)
        return 0;
    if (has_sel(t)) {               /* selected: an edit replaces it, a move just ends the selection */
        int replaces = ks == XK_BackSpace || ks == XK_Delete || ks == XK_KP_Delete || ks == XK_Return ||
                       ks == XK_KP_Enter || (text && (unsigned char) text[0] >= 0x20 && text[0] != 0x7f && !ctrl &&
                                             !(state & Mod1Mask));
        if (replaces) {
            sel_delete(t);
            if (ks == XK_BackSpace || ks == XK_Delete || ks == XK_KP_Delete) {
                t->want_x = -1;
                follow(t);
                sx_widget_redraw(w);
                sx_widget_changed(w);
                return 1;
            }
        } else if (ks != XK_Tab && ks != XK_ISO_Left_Tab) {
            t->anchor = t->cursor;
            sx_widget_redraw(w);
        }
    }
    switch (ks) {
    case XK_Left: case XK_KP_Left: t->cursor = prev_char(t, t->cursor); break;
    case XK_Right: case XK_KP_Right: t->cursor = next_char(t, t->cursor); break;
    case XK_Up: case XK_KP_Up: vertical(t, -1); keep_x = 1; break;
    case XK_Down: case XK_KP_Down: vertical(t, 1); keep_x = 1; break;
    case XK_Page_Up: case XK_KP_Page_Up: vertical(t, -visible_rows(t)); keep_x = 1; break;
    case XK_Page_Down: case XK_KP_Page_Down: vertical(t, visible_rows(t)); keep_x = 1; break;
    case XK_Home: case XK_KP_Home: t->cursor = ctrl ? 0 : line_start(t, t->cursor); break;
    case XK_End: case XK_KP_End: t->cursor = ctrl ? t->len : line_end(t, t->cursor); break;
    case XK_BackSpace:
        if (t->cursor > 0)
            erase(t, prev_char(t, t->cursor), t->cursor), edited = 1;
        break;
    case XK_Delete: case XK_KP_Delete:
        if (t->cursor < t->len)
            erase(t, t->cursor, next_char(t, t->cursor)), edited = 1;
        break;
    case XK_Return: case XK_KP_Enter:
        insert(t, "\n", 1), edited = 1;
        break;
    case XK_Tab: case XK_ISO_Left_Tab:
        return 0;                       /* Tab goes on to the next field, as everywhere */
    default: {
        int n = (int) strlen(text);
        if (!n || (unsigned char) text[0] < 0x20 || text[0] == 0x7f || (state & (ControlMask | Mod1Mask)))
            return 0;
        insert(t, text, n), edited = 1;
    }
    }
    t->anchor = t->cursor;
    if (!keep_x)
        t->want_x = -1;
    follow(t);
    sx_widget_redraw(w);
    if (edited)
        sx_widget_changed(w);
    return 1;
}

/* text from outside in at the cursor, \r left out (never into a read-only one) */
static void put_in(Text *t, const char *text)
{
    if (!text || !*text || t->readonly)
        return;
    char *c = strdup(text), *o = c;
    if (!c)
        return;
    for (const char *p = text; *p; p++)
        if (*p != '\r')
            *o++ = *p;
    *o = 0;
    insert(t, c, (int) strlen(c));
    t->anchor = t->cursor;
    free(c);
    t->want_x = -1;
    follow(t);
    sx_widget_redraw(&t->base);
    sx_widget_changed(&t->base);
}

/* a middle click: the selection another program (or this box) offers, in where it was clicked; what
 * was selected here stays as it is (it may be the very text that came) */
static void middle_pasted(const char *text, void *data)
{
    Text *t = data;
    if (!text || !*text || t->readonly)
        return;
    int at = t->paste_at > t->len ? t->len : t->paste_at < 0 ? 0 : t->paste_at;
    while (at > 0 && ((unsigned char) t->text[at] & 0xC0) == 0x80)
        at--;                           /* the text changed meanwhile: never into half a character */
    t->cursor = at;
    put_in(t, text);
}

/* Ctrl+V: in place of what's selected */
static void clip_pasted(const char *text, void *data)
{
    Text *t = data;
    if (!text || !*text || t->readonly)
        return;
    sel_delete(t);
    put_in(t, text);
}

static void destroy(SxWidget *w)
{
    sx_primary_release(w);              /* a middle-click paste on its way here goes nowhere */
    free(((Text *) w)->text);
    free(((Text *) w)->rs);
    free(((Text *) w)->re);
    Text *t = (Text *) w;
    free(t->lk);
    for (int i = 0; i < t->n_undo; i++)
        step_free(&t->undo[i]);
    redo_clear(t);
    free(t->undo);
    free(t->redo);
    free(t->marks);
    if (t->hand) {
        hand_cursor(t, 0);
        XFreeCursor(w->win->app->dpy, t->hand);
    }
}

static int types(SxWidget *w)
{
    (void) w;
    return 1;
}

static const SxClass TEXT = { .name = "text", .types = types, .paint = paint, .size = size, .press = press, .key = key,
                              .drag = drag, .release = release, .motion = motion,
                              .destroy = destroy, .scroll = scroll, .swipe = 1 };

SxWidget *sx_textbox_new(SxWindow *win, const char *text, int rows)
{
    Text *t = calloc(1, sizeof *t);
    t->base.cls = &TEXT;
    t->base.visible = t->base.focusable = 1;
    t->rows = rows > 0 ? rows : 6;
    t->want_x = -1;
    sx_window_add(win, &t->base);
    sx_textbox_set(&t->base, text);
    return &t->base;
}

const char *sx_textbox_get(SxWidget *w)
{
    Text *t = (Text *) w;
    return t->text ? t->text : "";
}

void sx_textbox_set(SxWidget *w, const char *text)
{
    Text *t = (Text *) w;
    int n = text ? (int) strlen(text) : 0;
    t->len = 0;
    grow(t, n);
    memcpy(t->text, text ? text : "", (size_t) n);
    t->text[n] = 0;
    t->len = n;
    t->dim_from = -1;
    find_links(t);
    for (int i = 0; i < t->n_undo; i++)       /* a new text: nothing to undo, not changed, unmarked */
        step_free(&t->undo[i]);
    t->n_undo = 0;
    redo_clear(t);
    t->modified = t->group_open = 0;
    t->n_marks = 0;
    t->cur_mark = -1;
    t->cursor = t->anchor = 0;
    t->top = t->left = 0;
    t->want_x = -1;
    t->rows_dirty = 1;
    sx_widget_redraw(w);
}

/* the cursor after the last character, scrolled there (text put back to go on typing) */
void sx_textbox_cursor_end(SxWidget *w)
{
    Text *t = (Text *) w;
    t->cursor = t->anchor = t->len;
    t->want_x = -1;
    follow(t);
    sx_widget_redraw(w);
}

void sx_textbox_chars(SxWidget *w, int chars)
{
    ((Text *) w)->chars = chars;
}

void sx_textbox_wrap(SxWidget *w, int on)
{
    Text *t = (Text *) w;
    t->wrap = !!on;
    t->left = 0;
    t->rows_dirty = 1;
    sx_widget_redraw(w);
}

int sx_textbox_rows_for(SxWidget *w, int width)
{
    Text *t = (Text *) w;
    int was = t->base.w;
    t->base.w = width;              /* measured at that width, then as it was */
    t->rows_dirty = 1;
    int n = n_rows(t);
    t->base.w = was;
    t->rows_dirty = 1;
    return n;
}

int sx_textbox_row_height(SxWidget *w)
{
    return line_h((Text *) w);
}

void sx_textbox_readonly(SxWidget *w, int on)
{
    Text *t = (Text *) w;
    t->readonly = !!on;
    t->rows_dirty = 1;              /* no frame: more room */
    sx_widget_redraw(w);
}

void sx_textbox_font(SxWidget *w, XftFont *font)
{
    Text *t = (Text *) w;
    t->font = font;
    t->rows_dirty = 1;
    sx_widget_redraw(w);
}

void sx_textbox_dim_from(SxWidget *w, int byte)
{
    Text *t = (Text *) w;
    t->dim_from = byte;
    sx_window_redraw(w->win);
}

void sx_textbox_on_menu(SxWidget *w, void (*cb)(SxWidget *w, const char *url, void *data), void *data)
{
    Text *t = (Text *) w;
    t->on_menu = cb;
    t->menu_data = data;
}

char *sx_textbox_selected(SxWidget *w)
{
    Text *t = (Text *) w;
    int a, b;
    sel_range(t, &a, &b);
    return a < b ? strndup(t->text + a, (size_t) (b - a)) : NULL;
}

void sx_textbox_on_link(SxWidget *w, void (*cb)(SxWidget *w, const char *url, void *data), void *data)
{
    Text *t = (Text *) w;
    t->on_link = cb;
    t->link_data = data;
    find_links(t);
    sx_window_redraw(w->win);
}

/* ---- for programs: the text as AIcoveSX's writing and slynxmail's mails need it ---- */
static int ci_at(const char *h, const char *n, size_t nl)    /* ASCII letters alike, the rest byte for byte */
{
    return strncasecmp(h, n, nl) == 0;
}

int sx_textbox_find(SxWidget *w, const char *needle, int back)
{
    Text *t = (Text *) w;
    size_t nl = strlen(needle);
    if (!nl || (int) nl > t->len)
        return 0;
    int from, to, hit = -1;
    sel_range(t, &from, &to);
    if (!back) {                            /* after what's selected, then from the top */
        for (int i = to; i + (int) nl <= t->len && hit < 0; i++)
            if (ci_at(t->text + i, needle, nl))
                hit = i;
        for (int i = 0; i < from && hit < 0; i++)
            if (ci_at(t->text + i, needle, nl))
                hit = i;
    } else {
        for (int i = from - 1; i >= 0 && hit < 0; i--)
            if (i + (int) nl <= t->len && ci_at(t->text + i, needle, nl))
                hit = i;
        for (int i = t->len - (int) nl; i >= to && hit < 0; i--)
            if (ci_at(t->text + i, needle, nl))
                hit = i;
    }
    if (hit < 0)
        return 0;
    t->anchor = hit;
    t->cursor = hit + (int) nl;
    t->want_x = -1;
    follow(t);
    claim(t);
    sx_widget_redraw(w);
    return 1;
}

int sx_textbox_undo_steps(SxWidget *w)
{
    return ((Text *) w)->n_undo;
}

void sx_textbox_undo_forget(SxWidget *w)
{
    Text *t = (Text *) w;
    for (int i = 0; i < t->n_undo; i++)
        step_free(&t->undo[i]);
    t->n_undo = t->group_open = 0;
    redo_clear(t);
}

void sx_textbox_undo(SxWidget *w)
{
    Text *t = (Text *) w;
    if (undo_redo(t, 1)) {
        follow(t);
        sx_widget_redraw(w);
        sx_widget_changed(w);
    }
}

void sx_textbox_redo(SxWidget *w)
{
    Text *t = (Text *) w;
    if (undo_redo(t, 0)) {
        follow(t);
        sx_widget_redraw(w);
        sx_widget_changed(w);
    }
}

int sx_textbox_modified(SxWidget *w)
{
    return ((Text *) w)->modified;
}

void sx_textbox_saved(SxWidget *w)
{
    ((Text *) w)->modified = 0;
}

void sx_textbox_links(SxWidget *w, int on)
{
    Text *t = (Text *) w;
    t->show_links = on;
    find_links(t);
    sx_widget_redraw(w);
}

void sx_textbox_markdown(SxWidget *w, int on)
{
    ((Text *) w)->markdown = on;
    sx_widget_redraw(w);
}

int sx_textbox_selection(SxWidget *w, size_t *from, size_t *to)
{
    Text *t = (Text *) w;
    int a, b;
    sel_range(t, &a, &b);
    *from = (size_t) a, *to = (size_t) b;
    return a != b;
}

static int char_edge(Text *t, size_t p)     /* never inside a UTF-8 character, never past the end */
{
    int i = p > (size_t) t->len ? t->len : (int) p;
    while (i > 0 && i < t->len && ((unsigned char) t->text[i] & 0xC0) == 0x80)
        i--;
    return i;
}

void sx_textbox_select_bytes(SxWidget *w, size_t from, size_t to)
{
    Text *t = (Text *) w;
    t->anchor = char_edge(t, from);
    t->cursor = char_edge(t, to);
    t->want_x = -1;
    follow(t);
    sx_widget_redraw(w);
}

void sx_textbox_replace_bytes(SxWidget *w, size_t from, size_t to, const char *text)
{
    Text *t = (Text *) w;
    int a = char_edge(t, from), b = char_edge(t, to);
    if (b < a)
        b = a;
    t->group_open = 0;                      /* a step of its own */
    edit(t, a, b, text ? text : "", text ? (int) strlen(text) : 0);
    t->group_open = 0;
    t->anchor = t->cursor;
    t->want_x = -1;
    follow(t);
    sx_widget_redraw(w);
    sx_widget_changed(w);
}

/* the undo steps, when [from, to) becomes n bytes without one: from the last step back, with where that place was before
 * each. How many of the first ones don't fit any more */
static int steps_moved(Text *t, int from, int to, int n, const SxCodeMark *own, int n_own)
{
    int more = n - (to - from), i;
    for (i = t->n_undo - 1; i >= 0; i--) {
        struct Step *st = &t->undo[i];
        int cut = 0, beside = 0;                        /* it took a piece of the place itself, at its edge */
        for (int k = 0; k < st->n_kept; k++)
            for (int o = 0; o < n_own; o++)
                if (own[o].kind >> 8 == st->kept[k].id) {
                    beside++;
                    cut |= st->kept[k].to > st->kept[k].from && st->kept[k].to - st->kept[k].from != to - from;
                }
        if (cut)
            break;
        for (int o = 0; beside && o < n_own; o++) {     /* right beside it: all of its marks, the empty one is another now */
            int had = 0;
            for (int k = 0; k < st->n_kept; k++)
                had |= st->kept[k].id == own[o].kind >> 8;
            struct Kept *kv = had ? NULL : realloc(st->kept, sizeof *kv * (size_t) (st->n_kept + 1));
            if (kv) {
                st->kept = kv;
                kv[st->n_kept++] = (struct Kept) { own[o].kind >> 8, 0, 0 };    /* (set below) */
            }
        }
        if (st->pos + st->in <= from) {                 /* before it: it was elsewhere then */
            from += st->dn - st->in, to += st->dn - st->in;
        } else if (st->pos >= to) {                     /* behind it */
            st->pos += more;
        } else {
            break;
        }
        if (st->pos <= from && st->pos + st->dn > from)
            break;                                      /* (it took the place out) */
        st->cb += st->cb >= to ? more : 0;
        for (int k = 0; k < st->n_kept; k++) {
            const SxCodeMark *is = NULL;
            for (int o = 0; o < n_own; o++)
                is = own[o].kind >> 8 == st->kept[k].id ? &own[o] : is;
            if (is) {
                st->kept[k].from = from + (int) is->from, st->kept[k].to = from + (int) is->to;
                continue;
            }
            st->kept[k].from += st->kept[k].from >= to ? more : 0;
            st->kept[k].to += st->kept[k].to >= to ? more : 0;
        }
    }
    return i + 1;
}

void sx_textbox_swap_bytes(SxWidget *w, size_t from, size_t to, const char *text, const SxCodeMark *own, int n_own)
{
    Text *t = (Text *) w;
    int a = char_edge(t, from), b = char_edge(t, to), n = (int) strlen(text);
    if (b < a)
        return;
    redo_clear(t);
    int gone = steps_moved(t, a, b, n, own, n_own);
    for (int i = 0; i < gone; i++)
        step_free(&t->undo[i]);
    if (gone)
        memmove(t->undo, t->undo + gone, sizeof *t->undo * (size_t) (t->n_undo - gone));
    t->n_undo -= gone;
    t->group_open = 0;
    t->replaying = 1;
    edit(t, a, b, text, n);
    t->replaying = 0;
    for (int i = 0; i < t->n_marks; i++)
        for (int o = 0; o < n_own; o++)
            if (own[o].kind >> 8 && own[o].kind >> 8 == t->marks[i].kind >> 8)
                t->marks[i].from = (size_t) a + own[o].from, t->marks[i].to = (size_t) a + own[o].to;
    t->cursor = t->anchor = a;
    t->want_x = -1;
    sx_widget_redraw(w);
}

void sx_textbox_marks(SxWidget *w, const SxCodeMark *marks, int n)
{
    Text *t = (Text *) w;
    if (n > t->cap_marks) {
        SxCodeMark *m = realloc(t->marks, sizeof *m * (size_t) n);
        if (!m)
            return;
        t->marks = m;
        t->cap_marks = n;
    }
    int rows = 0, seen = !t->rows_dirty && t->n_rows && t->top < t->n_rows ? t->rs[t->top] : -1;
    for (int i = 0; i < t->n_marks; i++)
        rows |= t->marks[i].kind & SX_MARK_ROWS;
    if (n > 0)
        memcpy(t->marks, marks, sizeof *marks * (size_t) n);
    t->n_marks = n > 0 ? n : 0;
    for (int i = 0; i < t->n_marks; i++)
        rows |= t->marks[i].kind & SX_MARK_ROWS;
    if (rows) {                         /* rows begin elsewhere now; what's in view stays */
        t->rows_dirty = 1;
        if (seen >= 0)
            t->top = row_of(t, seen);
    }
    if (t->cur_mark >= t->n_marks)
        t->cur_mark = -1;
    sx_widget_redraw(w);
}

int sx_textbox_marks_get(SxWidget *w, SxCodeMark *out, int max)
{
    Text *t = (Text *) w;
    int n = t->n_marks < max ? t->n_marks : max;
    if (out && n > 0)
        memcpy(out, t->marks, sizeof *out * (size_t) n);
    return t->n_marks;
}

void sx_textbox_mark_current(SxWidget *w, int i)
{
    ((Text *) w)->cur_mark = i;
    sx_widget_redraw(w);
}
