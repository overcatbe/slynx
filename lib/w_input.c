/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Input: the slider and the text field. */
#include "slynx.h"
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>


/* ---- slider ----------------------------------------------------------------------------- */
typedef struct {
    SxWidget base;
    int min, max, value;
    char unit[16];
    int quiet;                      /* no value of its own beside it (a number box shows it) */
    int step;                       /* it moves by this */
} Slider;

/* the track runs from here to there, leaving room for the value on the right */
static void track(SxWidget *w, int *x0, int *x1)
{
    SxApp *a = w->win->app;
    /* the same room for the value on every slider, so sliders under each other line up */
    int knob = sx_pt(a, 6);
    *x0 = w->x + knob;
    *x1 = w->x + w->w - knob;
    if (!((Slider *) w)->quiet)
        *x1 -= sx_text_width(a, a->font, "-8888 ms") + sx_space(a, SX_TO_LABEL);
    if (*x1 <= *x0)
        *x1 = *x0 + 1;
}

static void slider_paint(SxWidget *w, SxCanvas *c)
{
    Slider *s = (Slider *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int x0, x1;
    track(w, &x0, &x1);
    int cy = w->y + w->h / 2, th = sx_pt(a, 3) > 2 ? sx_pt(a, 3) : 2;
    double f = s->max > s->min ? (double) (s->value - s->min) / (s->max - s->min) : 0;
    int kx = x0 + (int) ((x1 - x0) * f);
    sx_rrect(c, &t->border, x0, cy - th / 2, x1 - x0, th, th / 2);
    XftColor acc, knob;
    sx_state_color(w, &t->accent, &acc);
    sx_rrect(c, w->disabled ? &t->disabled : &acc, x0, cy - th / 2, kx - x0, th, th / 2);
    sx_state_color(w, &t->fg, &knob);
    double kr = sx_pt(a, 6);
    sx_circle(c, w->disabled ? &t->disabled : &knob, kx, cy, kr);
    char val[48];
    snprintf(val, sizeof val, "%d %s", s->value, s->unit);
    if (!s->quiet)
        sx_text(c, a->font, &t->dim, x1 + (int) kr + sx_space(a, SX_TO_LABEL), w->y + (w->h - sx_font_height(a->font)) / 2,
                val);
    sx_focus_ring(w, c, x0 - (int) kr, cy - (int) kr, x1 - x0 + 2 * (int) kr, 2 * (int) kr);
}

static void slider_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = sx_pt(a, 180);
    *height = sx_control_height(a);
}

static void slider_to(SxWidget *w, int v)
{
    Slider *s = (Slider *) w;
    if (v < s->min)
        v = s->min;
    if (v > s->max)
        v = s->max;
    if (v != s->value) {
        s->value = v;
        sx_widget_redraw(w);
        sx_widget_changed(w);
    }
}

static void slider_drag(SxWidget *w, int x, int y)
{
    (void) y;
    Slider *s = (Slider *) w;
    int x0, x1;
    track(w, &x0, &x1);
    double f = (double) (x + w->x - x0) / (x1 - x0);
    slider_to(w, s->min + (int) floor(f * (s->max - s->min) / s->step + 0.5) * s->step);
}

static void slider_press(SxWidget *w, int x, int y, int button)
{
    Slider *s = (Slider *) w;
    if (button == Button4)              /* the wheel */
        slider_to(w, s->value + s->step);
    else if (button == Button5)
        slider_to(w, s->value - s->step);
    else
        slider_drag(w, x, y);
}

static int slider_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    Slider *s = (Slider *) w;
    switch (ks) {
    case XK_Left: case XK_Down: slider_to(w, s->value - s->step); return 1;
    case XK_Right: case XK_Up: slider_to(w, s->value + s->step); return 1;
    case XK_Home: slider_to(w, s->min); return 1;
    case XK_End: slider_to(w, s->max); return 1;
    }
    return 0;
}

static const SxClass SLIDER = { .name = "slider", .paint = slider_paint, .size = slider_size,
                                .press = slider_press, .drag = slider_drag, .key = slider_key, .wheel = 1 };

SxWidget *sx_slider_new(SxWindow *win, int min, int max, int value, const char *unit)
{
    Slider *s = calloc(1, sizeof *s);
    s->base.cls = &SLIDER;
    s->base.visible = s->base.focusable = 1;
    s->min = min;
    s->max = max;
    s->value = value;
    s->step = 1;
    snprintf(s->unit, sizeof s->unit, "%s", unit ? unit : "");
    sx_window_add(win, &s->base);
    return &s->base;
}

int sx_slider_get(SxWidget *w)
{
    return ((Slider *) w)->value;
}

void sx_slider_step(SxWidget *w, int step)
{
    ((Slider *) w)->step = step > 0 ? step : 1;
}

void sx_slider_quiet(SxWidget *w, int on)
{
    ((Slider *) w)->quiet = on;
    sx_widget_redraw(w);
}

void sx_slider_set(SxWidget *w, int value)
{
    Slider *s = (Slider *) w;
    s->value = value < s->min ? s->min : value > s->max ? s->max : value;
    sx_widget_redraw(w);
}

/* ---- text field ------------------------------------------------------------------------- */
#define ENTRY_MAX 1024              /* what a field holds, with its end */
#define ENTRY_ROOM 4096             /* the most one can be given (sx_entry_room) */
typedef struct {
    SxWidget base;
    char text[ENTRY_ROOM];
    int most;               /* ENTRY_MAX, or more */
    char placeholder[128];
    int cursor;             /* a byte offset, always at the start of a character */
    int anchor;             /* the selection's other end (= cursor: nothing selected) */
    int scroll;             /* pixels the text is moved left, so the cursor stays in view */
    int live;               /* on_change after every edit (a search field), not only on Enter */
    int chars;              /* how wide it likes to be, in characters (0: the usual width) */
    int digits;             /* takes only 0 … 9 (a number) */
    double step;            /* 0: by one; else by that, and it takes a point */
    int spin, smin, smax;   /* ▲▼ on the right side: one up / one down, kept between smin and smax */
    int hot;                /* the arrow under the mouse: 1 ▲, 2 ▼; 3 the × */
    int clearable;          /* sx_entry_clearable: a × at the right end while there's text */
    int search;             /* sx_entry_search: a lupe at the left end, the text after it */
    int secret;             /* a password: shown as dots, one per character */
    int password;           /* it was secret once: a password's field, also while the eye shows it */
    int no_caps;            /* no "Caps Lock" in it (slynxlock says it its own way) */
    int sealed;             /* sx_entry_sealed: nothing is pasted in, copied or marked out */
    int line;               /* no box: a line to write on (slynxlock), everything in ink */
    SxSuggest *suggest;     /* its suggestions (sx_suggest_attach): ↓ ↑ Enter Escape for their list */
    SxCallback edited;      /* sx_entry_on_edit: after every edit, live or not (on_change stays Enter's) */
    void *edited_data;
    XftColor ink;
} Entry;

/* an edit: a live field tells on_change, sx_entry_on_edit's hook hears it either way */
static void edit_told(Entry *e)
{
    if (e->live)
        sx_widget_changed(&e->base);
    if (e->edited)
        e->edited(&e->base, e->edited_data);
}

/* how wide the first `bytes` of the text are, as shown (dots for a secret) */
static int shown_w(Entry *e, SxApp *a, int bytes)
{
    if (!e->secret)
        return sx_text_width_n(a, a->font, e->text, bytes);
    int chars = 0;
    for (int i = 0; i < bytes && e->text[i]; i++)
        chars += ((unsigned char) e->text[i] & 0xC0) != 0x80;
    return chars * sx_text_width(a, a->font, "•");
}

/* the room the ▲▼ take on the right */
static int spin_w(SxApp *a)
{
    return sx_pt(a, 13.5);
}

/* what's kept free on the right: the ▲▼, or the × (only while there's text to empty) */
static int right_w(Entry *e, SxApp *a)
{
    if (e->spin)
        return spin_w(a);
    return e->clearable && e->text[0] ? sx_pt(a, 18) : 0;
}

/* what's kept free on the left: the lupe of a search field */
static int left_w(Entry *e, SxApp *a)
{
    int least = 17;         /* the lupe is never smaller than 4 px round (paint): a scale under 1 */
    return !e->search ? 0 : sx_pt(a, 15) > least ? sx_pt(a, 15) : least;
}

/* UTF-8: the bytes 10xxxxxx continue a character, so step over them */
static int prev_char(const char *s, int i)
{
    if (i <= 0)
        return 0;
    i--;
    while (i > 0 && ((unsigned char) s[i] & 0xC0) == 0x80)
        i--;
    return i;
}

static int next_char(const char *s, int i)
{
    int n = (int) strlen(s);
    if (i >= n)
        return n;
    i++;
    while (i < n && ((unsigned char) s[i] & 0xC0) == 0x80)
        i++;
    return i;
}

static int inner_pad(SxApp *a)
{
    return sx_space(a, SX_TO_LABEL);
}

/* keep the cursor inside the visible part, and no empty room after the text's end (text that got
 * shorter, or was replaced, comes back into view) */
static void entry_scroll(Entry *e)
{
    SxApp *a = e->base.win->app;
    int room = e->base.w - 2 * inner_pad(a) - right_w(e, a) - left_w(e, a);
    int cx = shown_w(e, a, e->cursor), all = shown_w(e, a, (int) strlen(e->text));
    if (e->scroll > all - room)
        e->scroll = all - room;
    if (cx - e->scroll > room)
        e->scroll = cx - room;
    if (cx - e->scroll < 0)
        e->scroll = cx;
    if (e->scroll < 0)
        e->scroll = 0;
}

/* ---- the selection ---- */
static void sel_range(Entry *e, int *from, int *to)
{
    *from = e->anchor < e->cursor ? e->anchor : e->cursor;
    *to = e->anchor < e->cursor ? e->cursor : e->anchor;
}

static int sel_delete(Entry *e)             /* 1: something was selected (and is gone now) */
{
    int a, b;
    sel_range(e, &a, &b);
    if (a == b)
        return 0;
    memmove(e->text + a, e->text + b, strlen(e->text + b) + 1);
    e->cursor = e->anchor = a;
    return 1;
}

static void insert_text(Entry *e, const char *t)
{
    int n = (int) strlen(e->text), len = (int) strlen(t);
    if (n + len >= e->most)
        len = e->most - 1 - n;
    while (len > 0 && ((unsigned char) t[len] & 0xC0) == 0x80)
        len--;                      /* never half a character */
    if (len <= 0)
        return;
    memmove(e->text + e->cursor + len, e->text + e->cursor, (size_t) (n - e->cursor + 1));
    memcpy(e->text + e->cursor, t, (size_t) len);
    e->cursor += len;
    e->anchor = e->cursor;
}

static int word_char(unsigned char c)
{
    return c >= 0x80 || (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int word_left(const char *s, int i)
{
    while (i > 0 && !word_char((unsigned char) s[i - 1]))
        i--;
    while (i > 0 && word_char((unsigned char) s[i - 1]))
        i--;
    while (i > 0 && ((unsigned char) s[i] & 0xC0) == 0x80)
        i--;
    return i;
}

static int word_right(const char *s, int i)
{
    int n = (int) strlen(s);
    while (i < n && !word_char((unsigned char) s[i]))
        i++;
    while (i < n && word_char((unsigned char) s[i]))
        i++;
    return i;
}

/* a paste arrives later: to the field that asked, if it's still there. Ctrl+V replaces what's
 * selected; a middle click (the selection, PRIMARY) goes in where you clicked and leaves it */
static Entry *PASTE_TO;
static int PASTE_KEEPS, PASTE_AT;          /* a middle click: where it goes (after the text is taken) */

static void pasted(const char *text, void *data)
{
    (void) data;
    Entry *e = PASTE_TO;
    PASTE_TO = NULL;
    if (!e || !text)
        return;
    char one[ENTRY_ROOM];               /* one line: a field has no line breaks */
    int k = 0;
    for (const char *p = text; *p && k < ENTRY_ROOM - 1; p++)
        one[k++] = *p == '\n' || *p == '\r' || *p == '\t' ? ' ' : *p;
    one[k] = 0;
    if (!PASTE_KEEPS)
        sel_delete(e);
    else if (PASTE_AT <= (int) strlen(e->text))
        e->cursor = e->anchor = PASTE_AT;   /* now: its own selection may be the text that came */
    insert_text(e, one);
    sx_widget_redraw(&e->base);
    edit_told(e);
}

/* the selection, for another program's middle click (never a password's) */
static char *selected_text(SxWidget *w)
{
    Entry *e = (Entry *) w;
    int from, to;
    sel_range(e, &from, &to);
    return from == to || e->secret || e->sealed ? NULL : strndup(e->text + from, (size_t) (to - from));
}

static void claim(Entry *e)
{
    int from, to;
    sel_range(e, &from, &to);
    if (from != to && !e->secret && !e->sealed)
        sx_primary_claim(&e->base, selected_text);
}

static void entry_destroy(SxWidget *w)
{
    sx_primary_release(w);
    if (PASTE_TO == (Entry *) w)
        PASTE_TO = NULL;
    if (((Entry *) w)->password)        /* a password doesn't stay behind in freed memory */
        explicit_bzero(((Entry *) w)->text, sizeof ((Entry *) w)->text);
}

static void entry_paint(SxWidget *w, SxCanvas *c)
{
    Entry *e = (Entry *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int r = sx_line_px(a, t->radius), bw = sx_line_px(a, t->border_width) > 0 ? sx_line_px(a, t->border_width) : 1;
    XftColor fill;
    sx_state_color(w, &t->surface, &fill);
    if (w->focus)
        fill = t->surface;          /* typing: calm, no hover tint */
    const XftColor *fg = e->line ? &e->ink : &t->fg, *caret = e->line ? &e->ink : &t->focus,
                   *dim = e->line ? &e->ink : &t->dim;
    if (e->line) {                  /* no box: the line it's written on */
        int lw = sx_pt(a, 1.5) > 0 ? sx_pt(a, 1.5) : 1;
        sx_fill(c, &e->ink, w->x, w->y + w->h - lw, w->w, lw);
    } else {
        sx_rrect_border(c, &fill, w->focus ? &t->focus : &t->border, w->x, w->y, w->w, w->h, r, bw);
        if (!w->focus)
            sx_bevel(c, a, &fill, w->x + bw, w->y + bw, w->w - 2 * bw, w->h - 2 * bw, r > bw ? r - bw : 0,
                     1);                /* a field to type in: sunk (theme "bevel") */
    }
    entry_scroll(e);
    int pad = inner_pad(a), lp = pad + left_w(e, a), ty = w->y + (w->h - sx_font_height(a->font)) / 2;
    /* draw only inside the field: clip the text to it */
    int sw = right_w(e, a);
    /* a password with the cursor in it and Caps Lock on: says so at its right end (a password typed
     * in capitals is the usual wrong one) */
    XkbStateRec ks;
    const char *caps = e->secret && !e->no_caps && w->focus && !w->disabled &&
                       XkbGetState(a->dpy, XkbUseCoreKbd, &ks) == Success && (ks.locked_mods & LockMask)
                       ? _("Caps Lock") : NULL;
    int cw = caps ? sx_text_width(a, a->font_small, caps) + pad : 0;
    sx_canvas_clip(c, w->x + lp, w->y, w->w - pad - lp - sw - cw, w->h);
    int s0, s1;
    sel_range(e, &s0, &s1);
    if (w->focus && s0 != s1) {
        XftColor sel;
        sx_color_mix(a, &t->surface, &t->accent, 40, &sel);
        int x0 = w->x + lp - e->scroll + shown_w(e, a, s0), x1 = w->x + lp - e->scroll + shown_w(e, a, s1);
        sx_fill(c, &sel, x0, ty, x1 - x0, sx_font_height(a->font));
    }
    if (!e->text[0] && (!w->focus || e->line))   /* on a line the placeholder stays till you type */
        sx_text(c, a->font, dim, w->x + lp, ty, e->placeholder);
    else if (e->secret) {
        char dots[ENTRY_ROOM * 3 + 1];
        int k = 0;
        for (int i = 0; e->text[i] && k + 3 < (int) sizeof dots; i++)
            if (((unsigned char) e->text[i] & 0xC0) != 0x80)
                memcpy(dots + k, "•", 3), k += 3;
        dots[k] = 0;
        sx_text(c, a->font, w->disabled ? &t->disabled : fg, w->x + lp - e->scroll, ty, dots);
    } else
        sx_text(c, a->font, w->disabled ? &t->disabled : fg, w->x + lp - e->scroll, ty, e->text);
    sx_canvas_unclip(c);
    if (caps)
        sx_text(c, a->font_small, &t->danger, w->x + w->w - pad - sw - cw + pad,
                w->y + (w->h - sx_font_height(a->font_small)) / 2, caps);
    if (w->focus) {
        int cx = w->x + lp - e->scroll + shown_w(e, a, e->cursor);
        sx_fill(c, caret, cx, ty, sx_pt(a, 1.5) > 0 ? sx_pt(a, 1.5) : 1, sx_font_height(a->font));
    }
    if (e->search) {                    /* the lupe: a ring and its handle, quiet */
        double r = sx_pt(a, 3) > 3 ? sx_pt(a, 3) : 4, lw = sx_stroke(r, 0.375);
        double cx = w->x + pad + r + lw, cy = w->y + w->h / 2.0 - r * 0.3;
        const XftColor *ink = w->disabled ? &t->disabled : dim;
        sx_circle(c, ink, cx, cy, r + lw / 2);
        sx_circle(c, &fill, cx, cy, r - lw / 2);
        sx_line(c, ink, cx + r * 0.7, cy + r * 0.7, cx + r * 1.7, cy + r * 1.7, lw * 1.3);
    }
    if (!e->spin && sw) {               /* ×: empty it; brighter under the mouse */
        double cx = w->x + w->w - sw / 2.0, cy = w->y + w->h / 2.0, s = sx_pt(a, 3) > 3 ? sx_pt(a, 3) : 4;
        double lw = sx_stroke(s, 0.35);
        const XftColor *ink = w->disabled ? &t->disabled : w->hover && e->hot == 3 ? fg : dim;
        sx_line(c, ink, cx - s, cy - s, cx + s, cy + s, lw);
        sx_line(c, ink, cx - s, cy + s, cx + s, cy - s, lw);
    }
    if (e->spin) {
        /* ▲ over ▼, behind a thin line; the one under the mouse a little brighter */
        int sx = w->x + w->w - sw;
        sx_fill(c, &t->border, sx, w->y + bw, 1, w->h - 2 * bw);
        double cx = sx + sw / 2.0, s = sx_pt(a, 2.25) > 2 ? sx_pt(a, 2.25) : 3, lw = sx_stroke(s, 1 / 3.0);
        double up = w->y + w->h / 4.0 + s / 3, down = w->y + 3 * w->h / 4.0 - s / 3;
        const XftColor *ink = w->disabled ? &t->disabled : &t->dim;
        sx_line(c, w->hover && e->hot == 1 ? &t->fg : ink, cx - s, up + s / 2, cx, up - s / 2, lw * 1.3);
        sx_line(c, w->hover && e->hot == 1 ? &t->fg : ink, cx, up - s / 2, cx + s, up + s / 2, lw * 1.3);
        sx_line(c, w->hover && e->hot == 2 ? &t->fg : ink, cx - s, down - s / 2, cx, down + s / 2, lw * 1.3);
        sx_line(c, w->hover && e->hot == 2 ? &t->fg : ink, cx, down + s / 2, cx + s, down - s / 2, lw * 1.3);
    }
}

/* one step up or down, kept inside the range; tells at once (live or not) */
static void spin_step(Entry *e, int d)
{
    double v = !e->text[0] ? e->smin : e->step > 0 ? atof(e->text) + d * e->step : atoi(e->text) + d;
    if (v < e->smin)
        v = e->smin;
    if (v > e->smax)
        v = e->smax;
    snprintf(e->text, sizeof e->text, "%g", v);
    e->cursor = e->anchor = (int) strlen(e->text);
    sx_widget_redraw(&e->base);
    sx_widget_changed(&e->base);
}

static void entry_motion(SxWidget *w, int x, int y)
{
    Entry *e = (Entry *) w;
    int rw = right_w(e, w->win->app);
    int hot = rw && x >= w->w - rw ? (e->spin ? (y < w->h / 2 ? 1 : 2) : 3) : 0;
    if (hot != e->hot) {
        e->hot = hot;
        sx_widget_redraw(w);
    }
}

static void entry_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    Entry *e = (Entry *) w;
    *width = e->chars ? e->chars * sx_text_width(a, a->font, "0") + 2 * inner_pad(a) + sx_pt(a, 1.5) : sx_pt(a, 180);
    if (e->spin)
        *width += spin_w(a);
    *height = sx_control_height(a);
}

/* a click puts the cursor between the characters nearest to it */
static void entry_press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    if (button != Button1 && button != Button2)
        return;
    Entry *e = (Entry *) w;
    SxApp *a = w->win->app;
    if (button == Button1 && e->spin && x >= w->w - spin_w(a)) {
        spin_step(e, y < w->h / 2 ? 1 : -1);
        return;
    }
    if (button == Button1 && !e->spin && right_w(e, a) && x >= w->w - right_w(e, a)) {    /* ×: emptied */
        e->text[0] = 0;
        e->cursor = e->anchor = e->scroll = 0;
        e->hot = 0;
        sx_widget_redraw(w);
        sx_widget_changed(w);
        return;
    }
    int target = x - inner_pad(a) - left_w(e, a) + e->scroll, best = 0, best_d = 1 << 30;
    for (int i = 0;; i = next_char(e->text, i)) {
        int d = abs(shown_w(e, a, i) - target);
        if (d < best_d) {
            best_d = d;
            best = i;
        }
        if (!e->text[i])
            break;
    }
    if (button == Button2 && e->sealed)
        return;
    if (button == Button2) {            /* the selection (PRIMARY) goes in here, where you clicked */
        PASTE_TO = e;
        PASTE_KEEPS = 1;
        PASTE_AT = best;
        sx_primary_get(a, pasted, NULL);
        sx_widget_redraw(w);
        return;
    }
    e->cursor = e->anchor = best;
    sx_widget_redraw(w);
}

/* dragging selects */
static void entry_drag(SxWidget *w, int x, int y)
{
    (void) y;
    Entry *e = (Entry *) w;
    SxApp *a = w->win->app;
    int target = x - inner_pad(a) - left_w(e, a) + e->scroll, best = 0, best_d = 1 << 30;
    for (int i = 0;; i = next_char(e->text, i)) {
        int d = abs(shown_w(e, a, i) - target);
        if (d < best_d)
            best_d = d, best = i;
        if (!e->text[i])
            break;
    }
    e->cursor = best;
    claim(e);
    sx_widget_redraw(w);
}

static const SxClass ENTRY;

/* Caps Lock went on or off (app.c, XKB): the password field being typed in says so or stops */
void sx_entries_locks_changed(SxApp *app)
{
    for (int i = 0; i < app->n_windows; i++) {
        SxWidget *f = app->windows[i]->focus;
        if (f && f->cls == &ENTRY && ((Entry *) f)->secret)
            sx_widget_redraw(f);
    }
}

static int entry_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    if (((Entry *) w)->suggest && sx_suggest_key(((Entry *) w)->suggest, ks))
        return 1;                       /* the list under it took the key */
    Entry *e = (Entry *) w;
    int n = (int) strlen(e->text);
    if (e->spin && (ks == XK_Up || ks == XK_KP_Up || ks == XK_Down || ks == XK_KP_Down)) {
        spin_step(e, ks == XK_Up || ks == XK_KP_Up ? 1 : -1);
        return 1;
    }
    int shift = state & ShiftMask, ctrl = state & ControlMask;
    if (ctrl && !(state & Mod1Mask)) {
        int from, to;
        sel_range(e, &from, &to);
        switch (ks) {
        case XK_a: case XK_A:
            e->anchor = 0;
            e->cursor = n;
            claim(e);
            sx_widget_redraw(w);
            return 1;
        case XK_c: case XK_C: case XK_x: case XK_X:
            if (from != to && !e->secret && !e->sealed) {         /* a password never goes to the clipboard */
                char t[ENTRY_ROOM];
                snprintf(t, sizeof t, "%.*s", to - from, e->text + from);
                sx_clip_set(w->win->app, t, 0);
                if ((ks == XK_x || ks == XK_X) && sel_delete(e)) {
                    sx_widget_redraw(w);
                    edit_told(e);
                }
            }
            return 1;
        case XK_v: case XK_V:
            if (e->sealed)
                return 1;
            PASTE_TO = e;
            PASTE_KEEPS = 0;
            sx_clip_get(w->win->app, pasted, NULL);
            return 1;
        case XK_Left:
            e->cursor = word_left(e->text, e->cursor);
            if (!shift)
                e->anchor = e->cursor;
            claim(e);
            sx_widget_redraw(w);
            return 1;
        case XK_Right:
            e->cursor = word_right(e->text, e->cursor);
            if (!shift)
                e->anchor = e->cursor;
            claim(e);
            sx_widget_redraw(w);
            return 1;
        }
    }
    int from, to;
    sel_range(e, &from, &to);
    switch (ks) {
    case XK_Left:
        e->cursor = !shift && from != to ? from : prev_char(e->text, e->cursor);
        if (!shift)
            e->anchor = e->cursor;
        break;
    case XK_Right:
        e->cursor = !shift && from != to ? to : next_char(e->text, e->cursor);
        if (!shift)
            e->anchor = e->cursor;
        break;
    case XK_Home: case XK_KP_Home:
        e->cursor = 0;
        if (!shift)
            e->anchor = e->cursor;
        break;
    case XK_End: case XK_KP_End:
        e->cursor = n;
        if (!shift)
            e->anchor = e->cursor;
        break;
    case XK_BackSpace:
        if (!sel_delete(e) && e->cursor > 0) {
            int p = prev_char(e->text, e->cursor);
            memmove(e->text + p, e->text + e->cursor, n - e->cursor + 1);
            e->cursor = e->anchor = p;
        }
        break;
    case XK_Delete: case XK_KP_Delete:
        if (!sel_delete(e) && e->cursor < n) {
            int q = next_char(e->text, e->cursor);
            memmove(e->text + e->cursor, e->text + q, n - q + 1);
        }
        break;
    case XK_Return: case XK_KP_Enter:
        sx_widget_changed(w);           /* Enter: "use this" */
        return 1;
    default: {
        /* typed text (already through the input method: ä, €, ñ …); not with Ctrl or Alt */
        int len = (int) strlen(text);
        if (!len || (unsigned char) text[0] < 0x20 || text[0] == 0x7f || (state & (ControlMask | Mod1Mask)))
            return 0;
        if (e->digits && (len != 1 || ((text[0] < '0' || text[0] > '9') && !(e->step > 0 && text[0] == '.' && !strchr(e->text, '.')))))
            return 1;                   /* a number field: other keys do nothing */
        sel_delete(e);                  /* typing replaces what's selected */
        insert_text(e, text);
        break;
    }
    }
    if (shift)
        claim(e);                       /* Shift+arrows, Home, End: a selection made by keys */
    sx_widget_redraw(w);
    if (ks == XK_BackSpace || ks == XK_Delete || ks == XK_KP_Delete || *text)
        edit_told(e);
    return 1;
}

void sx_entry_on_edit(SxWidget *w, SxCallback fn, void *data)
{
    ((Entry *) w)->edited = fn;
    ((Entry *) w)->edited_data = data;
}

void sx_entry_live(SxWidget *w, int on)
{
    ((Entry *) w)->live = on;
}

void sx_entry_chars(SxWidget *w, int chars)
{
    ((Entry *) w)->chars = chars;
}

void sx_entry_search(SxWidget *w, int on)
{
    ((Entry *) w)->search = on;
    sx_widget_redraw(w);
}

void sx_entry_clearable(SxWidget *w, int on)
{
    ((Entry *) w)->clearable = on;
    sx_widget_redraw(w);
}

void sx_entry_digits(SxWidget *w, int on)
{
    ((Entry *) w)->digits = on;
}

void sx_entry_spin(SxWidget *w, int min, int max)
{
    Entry *e = (Entry *) w;
    e->digits = 1;
    e->spin = 1;
    e->smin = min;
    e->smax = max;
    sx_window_relayout(w->win);
}

void sx_entry_step(SxWidget *w, double step)
{
    ((Entry *) w)->step = step;
}

static int entry_types(SxWidget *w)
{
    return !((Entry *) w)->digits && !((Entry *) w)->password;   /* never a password: the same keys, the same password */
}

static const SxClass ENTRY = { .name = "entry", .types = entry_types, .paint = entry_paint, .size = entry_size, .press = entry_press,
                               .drag = entry_drag, .key = entry_key, .motion = entry_motion,
                               .destroy = entry_destroy };

void sx_entry_placeholder(SxWidget *w, const char *text)
{
    Entry *e = (Entry *) w;
    snprintf(e->placeholder, sizeof e->placeholder, "%s", text);
    sx_widget_redraw(w);
}

SxWidget *sx_entry_new(SxWindow *win, const char *text, const char *placeholder)
{
    Entry *e = calloc(1, sizeof *e);
    e->base.cls = &ENTRY;
    e->most = ENTRY_MAX;
    e->base.visible = e->base.focusable = 1;
    snprintf(e->placeholder, sizeof e->placeholder, "%s", placeholder ? placeholder : "");
    sx_window_add(win, &e->base);
    sx_entry_set(&e->base, text);
    return &e->base;
}

void sx_entry_room(SxWidget *w, int bytes)
{
    ((Entry *) w)->most = bytes < ENTRY_MAX ? ENTRY_MAX : bytes > ENTRY_ROOM ? ENTRY_ROOM : bytes;
}

const char *sx_entry_get(SxWidget *w)
{
    return ((Entry *) w)->text;
}

void sx_entry_no_caps(SxWidget *w)
{
    ((Entry *) w)->no_caps = 1;
}

void sx_entry_secret(SxWidget *w, int on)
{
    ((Entry *) w)->secret = on;
    ((Entry *) w)->password |= on;
    sx_widget_redraw(w);
}

void sx_entry_sealed(SxWidget *w, int on)
{
    ((Entry *) w)->sealed = on;
}

/* the suggestions under this field (w_suggest.c): their list gets ↓ ↑ Enter Escape first */
void sx_entry_suggest(SxWidget *w, SxSuggest *s)
{
    ((Entry *) w)->suggest = s;
}

void sx_entry_line(SxWidget *w, const XftColor *ink)
{
    Entry *e = (Entry *) w;
    int on = ink != NULL;
    if (on == e->line && (!on || !memcmp(&e->ink.color, &ink->color, sizeof ink->color)))
        return;
    e->line = on;
    if (on)
        e->ink = *ink;
    sx_widget_redraw(w);
}

void sx_entry_set(SxWidget *w, const char *text)
{
    Entry *e = (Entry *) w;
    if (e->password)                    /* a password goes for good, not just behind the new text */
        explicit_bzero(e->text, sizeof e->text);
    snprintf(e->text, (size_t) e->most, "%s", text ? text : "");
    e->cursor = e->anchor = (int) strlen(e->text);
    e->scroll = 0;
    sx_widget_redraw(w);
}

/* select bytes from … to (the cursor ends at `to`); -1 for to: the end */
void sx_entry_select(SxWidget *w, int from, int to)
{
    Entry *e = (Entry *) w;
    int n = (int) strlen(e->text);
    if (to < 0 || to > n)
        to = n;
    if (from < 0)
        from = 0;
    if (from > to)
        from = to;
    e->anchor = from;
    e->cursor = to;
    sx_widget_redraw(w);
}
