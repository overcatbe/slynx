/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A text field of several lines (an editor for a little text: options, a list, a note).
 *
 * The text is one buffer with "\n" between the lines; the cursor is a byte offset, always at the
 * start of a character (UTF-8). Lines are not wrapped: a long one runs on to the right and the
 * view follows the cursor sideways. Up and Down keep the column the cursor was in (in pixels, as
 * a proportional font has no columns). It tells (on_change) after every edit. */
#include "slynx.h"
#include <stdlib.h>
#include <string.h>

typedef struct {
    SxWidget base;
    char *text;
    int len, cap;
    int cursor;             /* byte offset */
    int top;                /* the first line shown */
    int left;               /* pixels the lines are moved left, for a long line */
    int want_x;             /* Up/Down: the x the cursor came from (-1: take it from the cursor) */
    int rows;               /* how many lines high it likes to be */
    int chars;              /* how wide, in characters (0: the usual) */
} Text;

static int pad(SxApp *a)
{
    return sx_px(a, a->theme.spacing);
}

static int line_h(SxApp *a)
{
    return sx_font_height(a->font) + sx_px(a, 2);
}

static int visible_rows(Text *t)
{
    SxApp *a = t->base.win->app;
    int n = (t->base.h - 2 * pad(a)) / line_h(a);
    return n > 1 ? n : 1;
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

static int line_of(Text *t, int i)
{
    int n = 0;
    for (int k = 0; k < i && k < t->len; k++)
        n += t->text[k] == '\n';
    return n;
}

static int lines(Text *t)
{
    return line_of(t, t->len) + 1;
}

/* where line `n` starts (the last one if there are fewer) */
static int start_of_line(Text *t, int n)
{
    int i = 0;
    while (n > 0 && i < t->len) {
        if (t->text[i] == '\n')
            n--;
        i++;
    }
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

/* in the line starting at `s`: the character nearest to x pixels */
static int at_x(Text *t, int s, int x)
{
    SxApp *a = t->base.win->app;
    int e = line_end(t, s), best = s, best_d = 1 << 30;
    for (int i = s;; i = next_char(t, i)) {
        int d = abs(sx_text_width_n(a, a->font, t->text + s, i - s) - x);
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
    int s = line_start(t, t->cursor);
    return sx_text_width_n(a, a->font, t->text + s, t->cursor - s);
}

/* the cursor stays in view: up, down and sideways */
static void follow(Text *t)
{
    SxApp *a = t->base.win->app;
    int l = line_of(t, t->cursor), rows = visible_rows(t);
    if (l < t->top)
        t->top = l;
    if (l >= t->top + rows)
        t->top = l - rows + 1;
    int room = t->base.w - 2 * pad(a) - sx_px(a, 8), cx = cursor_x(t);
    if (cx - t->left > room)
        t->left = cx - room + sx_px(a, 40);
    if (cx - t->left < 0)
        t->left = cx > sx_px(a, 40) ? cx - sx_px(a, 40) : 0;
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Text *t = (Text *) w;
    SxApp *a = w->win->app;
    SxTheme *th = &a->theme;
    int r = sx_px(a, th->radius), bw = sx_px(a, th->border_width) > 0 ? sx_px(a, th->border_width) : 1;
    sx_rrect_border(c, &th->surface, w->focus ? &th->focus : &th->border, w->x, w->y, w->w, w->h, r, bw);
    int p = pad(a), lh = line_h(a), rows = visible_rows(t), n = lines(t);
    sx_canvas_clip(c, w->x + p, w->y + p, w->w - 2 * p, w->h - 2 * p);
    int i = start_of_line(t, t->top);
    const XftColor *ink = w->disabled ? &th->disabled : &th->fg;
    for (int row = 0; row < rows && i <= t->len; row++) {
        int e = line_end(t, i);
        int y = w->y + p + row * lh;
        sx_text_n(c, a->font, ink, w->x + p - t->left, y, t->text + i, e - i);
        if (w->focus && t->cursor >= i && t->cursor <= e)
            sx_fill(c, &th->focus, w->x + p - t->left + cursor_x(t), y, sx_px(a, 2) > 0 ? sx_px(a, 2) : 1,
                    sx_font_height(a->font));
        if (e >= t->len)
            break;
        i = e + 1;
    }
    sx_canvas_unclip(c);
    if (n > rows) {                     /* more lines than fit: a thin bar on the right */
        int track = w->h - 2 * p, bh = track * rows / n, by = track * t->top / n;
        if (bh < sx_px(a, 12))
            bh = sx_px(a, 12);
        if (by + bh > track)
            by = track - bh;
        sx_fill(c, &th->dim, w->x + w->w - sx_px(a, 4) - bw, w->y + p + by, sx_px(a, 3), bh);
    }
}

static void size(SxWidget *w, int *width, int *height)
{
    Text *t = (Text *) w;
    SxApp *a = w->win->app;
    *width = t->chars ? t->chars * sx_text_width(a, a->font, "0") + 2 * pad(a) : sx_px(a, 480);
    *height = t->rows * line_h(a) + 2 * pad(a);
}

static void middle_pasted(const char *text, void *data);

static void press(SxWidget *w, int x, int y, int button)
{
    if (button != Button1 && button != Button2)
        return;
    Text *t = (Text *) w;
    SxApp *a = w->win->app;
    int row = (y - pad(a)) / line_h(a);
    if (row < 0)
        row = 0;
    int s = start_of_line(t, t->top + row);
    t->cursor = at_x(t, s, x - pad(a) + t->left);
    t->want_x = -1;
    if (button == Button2)              /* middle click: the selection (PRIMARY) goes in here */
        sx_primary_get(a, middle_pasted, t);
    sx_widget_redraw(w);
}

static int scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Text *t = (Text *) w;
    int max = lines(t) - visible_rows(t);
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

static void insert(Text *t, const char *s, int n)
{
    grow(t, n);
    memmove(t->text + t->cursor + n, t->text + t->cursor, (size_t) (t->len - t->cursor + 1));
    memcpy(t->text + t->cursor, s, (size_t) n);
    t->len += n;
    t->cursor += n;
}

static void erase(Text *t, int from, int to)
{
    memmove(t->text + from, t->text + to, (size_t) (t->len - to + 1));
    t->len -= to - from;
    t->cursor = from;
}

/* Up/Down by `n` lines, keeping the column (pixels) */
static void vertical(Text *t, int n)
{
    if (t->want_x < 0)
        t->want_x = cursor_x(t);
    int l = line_of(t, t->cursor) + n, last = lines(t) - 1;
    if (l < 0)
        l = 0;
    if (l > last)
        l = last;
    t->cursor = at_x(t, start_of_line(t, l), t->want_x);
}

static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    Text *t = (Text *) w;
    int ctrl = state & ControlMask, edited = 0, keep_x = 0;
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
    if (!keep_x)
        t->want_x = -1;
    follow(t);
    sx_widget_redraw(w);
    if (edited)
        sx_widget_changed(w);
    return 1;
}

/* the selection another program (or field) offers, in at the cursor; \r left out */
static void middle_pasted(const char *text, void *data)
{
    Text *t = data;
    if (!text || !*text)
        return;
    char *c = strdup(text), *o = c;
    if (!c)
        return;
    for (const char *p = text; *p; p++)
        if (*p != '\r')
            *o++ = *p;
    *o = 0;
    insert(t, c, (int) strlen(c));
    free(c);
    follow(t);
    sx_widget_redraw(&t->base);
    sx_widget_changed(&t->base);
}

static void destroy(SxWidget *w)
{
    sx_primary_release(w);              /* a middle-click paste on its way here goes nowhere */
    free(((Text *) w)->text);
}

static const SxClass TEXT = { .name = "text", .paint = paint, .size = size, .press = press, .key = key,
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
    t->cursor = 0;
    t->top = t->left = 0;
    t->want_x = -1;
    sx_widget_redraw(w);
}

void sx_textbox_chars(SxWidget *w, int chars)
{
    ((Text *) w)->chars = chars;
}
