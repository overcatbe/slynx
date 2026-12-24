/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The simple ones: label, button, check box, radio button. */
#include "slynx.h"
#include <X11/keysym.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* how tall a control is: one line of text plus room above and below */
int sx_control_height(SxApp *a)
{
    return sx_font_height(a->font) + 2 * sx_space(a, SX_ROW);
}

/* ---- label ------------------------------------------------------------------------------ */
typedef struct {
    SxWidget base;
    char *text;
    int style;
    int own;                /* its own colour (sx_label_color), not the theme's */
    int even;               /* every digit as wide as the widest (sx_label_even_digits) */
    XftColor ink;
} Label;

static XftFont *label_font(Label *l)
{
    SxApp *a = l->base.win->app;
    return l->style == SX_LABEL_HEADING ? a->font_heading : l->style == SX_LABEL_SMALL ? a->font_small
         : l->style == SX_LABEL_BOLD ? a->font_bold : a->font;
}

/* text with every digit in the room of the font's widest, centred in it: a clock stands still in a font whose 1 is
 * narrower than its 8. Its width; drawn too when there is a canvas */
static int even_text(SxApp *a, XftFont *f, const char *s, SxCanvas *c, const XftColor *col, int x, int y)
{
    int from = x, wide = 0;
    for (char d[2] = "0"; d[0] <= '9'; d[0]++) {
        int w = sx_text_width(a, f, d);
        if (w > wide)
            wide = w;
    }
    while (*s) {
        char part[256];
        int digit = *s >= '0' && *s <= '9';
        size_t n = digit ? 1 : strcspn(s, "0123456789");
        if (n >= sizeof part)
            n = sizeof part - 1;
        memcpy(part, s, n);
        part[n] = 0;
        int w = sx_text_width(a, f, part);
        if (c)
            sx_text(c, f, col, x + (digit ? (wide - w) / 2 : 0), y, part);
        x += digit ? wide : w;
        s += n;
    }
    return x - from;
}

int sx_text_even_width(SxApp *a, XftFont *f, const char *s)
{
    return even_text(a, f, s, NULL, NULL, 0, 0);
}

static void label_paint(SxWidget *w, SxCanvas *c)
{
    Label *l = (Label *) w;
    SxTheme *t = &w->win->app->theme;
    const XftColor *col = w->disabled ? &t->disabled : l->own ? &l->ink
                        : l->style == SX_LABEL_NORMAL || l->style == SX_LABEL_HEADING || l->style == SX_LABEL_BOLD ? &t->fg
                                                                                                         : &t->dim;
    XftFont *f = label_font(l);
    if (l->even && even_text(w->win->app, f, l->text, NULL, NULL, 0, 0) <= w->w) {
        even_text(w->win->app, f, l->text, c, col, w->x, w->y + (w->h - sx_font_height(f)) / 2);
        return;
    }
    char fit[1024];                     /* longer than its place: cut with "…", not over its neighbours */
    sx_text_fit(w->win->app, f, l->text, w->w > 0 ? w->w : 1 << 20, fit, sizeof fit);
    sx_text(c, f, col, w->x, w->y + (w->h - sx_font_height(f)) / 2, fit);
}

static void label_size(SxWidget *w, int *width, int *height)
{
    Label *l = (Label *) w;
    *width = l->even ? sx_text_even_width(w->win->app, label_font(l), l->text)
                     : sx_text_width(w->win->app, label_font(l), l->text);
    *height = sx_font_height(label_font(l));
}

static void label_destroy(SxWidget *w)
{
    free(((Label *) w)->text);
}

static const SxClass LABEL = { .name = "label", .paint = label_paint, .size = label_size, .destroy = label_destroy };

SxWidget *sx_label_new(SxWindow *win, const char *text, int style)
{
    Label *l = calloc(1, sizeof *l);
    l->base.cls = &LABEL;
    l->base.visible = 1;
    l->text = strdup(text);
    l->style = style;
    sx_window_add(win, &l->base);
    return &l->base;
}

void sx_label_set(SxWidget *w, const char *text)
{
    Label *l = (Label *) w;
    free(l->text);
    l->text = strdup(text);
    sx_widget_redraw(w);
}

void sx_label_even_digits(SxWidget *w, int on)
{
    ((Label *) w)->even = on;
    sx_widget_redraw(w);
}

void sx_label_color(SxWidget *w, const XftColor *ink)
{
    Label *l = (Label *) w;
    l->own = ink != NULL;
    if (ink)
        l->ink = *ink;
    sx_widget_redraw(w);
}

/* ---- button ----------------------------------------------------------------------------- */
typedef struct {
    SxWidget base;
    char *text;
    int kind;
    char *icon, *tip;               /* sx_button_set_icon */
    SxImage *im;                    /* the icon at im_size, drawn for theme im_serial */
    int im_size;
    unsigned im_serial;
    int fill;                       /* sx_button_icon_fill: the icon as big as the button lets it */
    int pressed_with;               /* the mouse button that pressed it */
    SxCallback on_menu;             /* sx_button_on_menu: a right click */
    void *menu_data;
} Button;

static int icon_px(SxApp *a, const Button *b)
{
    if (b->fill)                    /* a wide one (a cat): the button's height, less a little */
        return sx_control_height(a) - 2 * sx_pt(a, 2.25);
    return sx_font_height(a->font) + sx_pt(a, 1.5);
}

/* the icon, loaded again when the size or the theme (its colours) changed; NULL: none */
static SxImage *button_icon(Button *b)
{
    SxApp *a = b->base.win->app;
    int size = icon_px(a, b);
    if (b->im && (b->im_size != size || b->im_serial != a->theme_serial)) {
        sx_image_free(b->im);
        b->im = NULL;
    }
    if (!b->im && b->icon && b->im_serial != a->theme_serial + 1u) {
        b->im = sx_icon_load_ours(a, b->icon, size);
        if (!b->im)
            b->im = sx_icon_load(a, b->icon, size);
        b->im_size = size;
        b->im_serial = b->im ? a->theme_serial : a->theme_serial + 1u;   /* none: don't look again */
    }
    return b->im;
}

static void button_paint(SxWidget *w, SxCanvas *c)
{
    Button *b = (Button *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    const XftColor *base = b->kind == SX_BUTTON_ACCENT ? &t->accent : b->kind == SX_BUTTON_DANGER ? &t->danger
                                                                                              : &t->surface;
    const XftColor *text = w->disabled ? &t->disabled : b->kind == SX_BUTTON_ACCENT ? &t->accent_text
                                                       : b->kind == SX_BUTTON_DANGER ? &t->fg : &t->fg;
    XftColor fill;
    sx_state_color(w, base, &fill);
    int r = sx_line_px(a, t->radius), bw = b->kind == SX_BUTTON_NORMAL ? sx_line_px(a, t->border_width) : 0;
    sx_rrect_border(c, &fill, &t->border, w->x, w->y, w->w, w->h, r, bw);
    sx_bevel(c, a, &fill, w->x + bw, w->y + bw, w->w - 2 * bw, w->h - 2 * bw, r > bw ? r - bw : 0,
             w->pressed);               /* 3D (theme "bevel"): raised; pressed: sunk */
    SxImage *im = button_icon(b);
    if (im) {
        int s = b->im_size;
        if (w->disabled)
            sx_image_draw_faded(c, im, w->x + (w->w - s) / 2, w->y + (w->h - s) / 2, s, s, 40);
        else
            sx_image_draw(c, im, w->x + (w->w - s) / 2, w->y + (w->h - s) / 2, s, s);
    } else {
        int tw = sx_text_width(a, a->font, b->text);
        sx_text(c, a->font, text, w->x + (w->w - tw) / 2, w->y + (w->h - sx_font_height(a->font)) / 2, b->text);
    }
    sx_focus_ring(w, c, w->x, w->y, w->w, w->h);
}

static void button_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    Button *b = (Button *) w;
    *height = sx_control_height(a);
    if (button_icon(b))
        *width = *height + sx_pt(a, 4.5);        /* a little wider than tall, like the icons */
    else
        *width = sx_text_width(a, a->font, b->text) + 2 * sx_space(a, SX_INSIDE);
}

static void button_motion(SxWidget *w, int x, int y)
{
    (void) x; (void) y;
    Button *b = (Button *) w;
    if (b->tip)
        sx_tip(w, w->x, w->y, w->w, w->h, b->tip);
}

static void button_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    ((Button *) w)->pressed_with = button;
    sx_tip_forget(w);
}

static void button_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y;
    Button *b = (Button *) w;
    if (inside && b->pressed_with == Button3 && b->on_menu)
        b->on_menu(w, b->menu_data);    /* its own right click (sx_button_on_menu) */
    else if (inside)
        sx_widget_changed(w);
}

static int button_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    if (ks == XK_space || ks == XK_Return || ks == XK_KP_Enter) {
        sx_widget_changed(w);
        return 1;
    }
    return 0;
}

static void button_destroy(SxWidget *w)
{
    Button *b = (Button *) w;
    free(b->text);
    free(b->icon);
    free(b->tip);
    if (b->im)
        sx_image_free(b->im);
}

static const SxClass BUTTON = { .name = "button", .paint = button_paint, .size = button_size,
                                .press = button_press, .release = button_release, .motion = button_motion,
                                .key = button_key, .destroy = button_destroy };

SxWidget *sx_button_new(SxWindow *win, const char *text, int kind)
{
    Button *b = calloc(1, sizeof *b);
    b->base.cls = &BUTTON;
    b->base.visible = b->base.focusable = 1;
    b->text = strdup(text);
    b->kind = kind;
    sx_window_add(win, &b->base);
    return &b->base;
}

/* the words on it change (Delete → Really delete?); the window lays out again, it may be wider */
void sx_button_set_text(SxWidget *w, const char *text)
{
    Button *b = (Button *) w;
    free(b->text);
    b->text = strdup(text);
    sx_window_relayout(w->win);
    sx_widget_redraw(w);
}

void sx_button_set_kind(SxWidget *w, int kind)
{
    Button *b = (Button *) w;
    if (b->kind == kind)
        return;
    b->kind = kind;
    sx_widget_redraw(w);
}

void sx_button_set_icon(SxWidget *w, const char *icon, const char *tip)
{
    Button *b = (Button *) w;
    free(b->icon);
    free(b->tip);
    b->icon = icon ? strdup(icon) : NULL;
    b->tip = tip ? strdup(sx_tr(tip)) : NULL;
    if (b->im)
        sx_image_free(b->im);
    b->im = NULL;
    b->im_serial = 0;
    sx_widget_redraw(w);            /* no layout here: the window may not have all its widgets yet */
}

/* the icon as big as the button lets it, not text-sized: for a wide one (millerSX's trash cats) */
void sx_button_icon_fill(SxWidget *w, int on)
{
    Button *b = (Button *) w;
    if (b->fill == !!on)
        return;
    b->fill = !!on;
    if (b->im)
        sx_image_free(b->im);
    b->im = NULL;
    b->im_serial = 0;
    sx_widget_redraw(w);
}

/* a right click on the button calls cb (a menu of its own); without one it clicks as the left does */
void sx_button_on_menu(SxWidget *w, SxCallback cb, void *data)
{
    Button *b = (Button *) w;
    b->on_menu = cb;
    b->menu_data = data;
}

/* ---- check box, radio button and toggle switch: one widget, three looks ------------------- */
typedef struct {
    SxWidget base;
    char *text;
    int on;
    int radio, group;               /* radio: 1 a radio button, 2 a toggle switch (a pill and its knob),
                                     * 3 an accordion's header (▸ closed, ▾ open), 4 the same as a
                                     * section's heading: the heading font, a line under it */
    int pressed_with;
    SxCallback on_menu;             /* sx_check_on_menu: a right click */
    void *menu_data;
} Check;

static int box_w(SxApp *a, const Check *k)
{
    return k->radio == 2 ? sx_pt(a, 24) : k->radio == 3 ? sx_pt(a, 7.5) : k->radio == 4 ? sx_pt(a, 9) : sx_pt(a, 12);
}

static int box_size(SxApp *a)
{
    return sx_pt(a, 12);
}

static void check_paint(SxWidget *w, SxCanvas *c)
{
    Check *k = (Check *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int s = box_size(a), x = w->x, y = w->y + (w->h - s) / 2;
    XftColor fill;
    XftFont *font = k->radio == 4 ? a->font_heading : a->font;
    int line = k->radio == 4 ? sx_pt(a, 0.75) : 0;    /* a section's: its line at the bottom, the rest above it */
    if (k->radio == 4) {                /* its line: the accent, softened (a row's line is the border's) */
        XftColor lc;
        sx_color_mix(a, &t->bg, &t->accent, 45, &lc);
        sx_fill(c, &lc, w->x, w->y + w->h - line, w->w, line);
        y = w->y + (w->h - line - s) / 2;
    }
    if (k->radio == 3 || k->radio == 4) {   /* the accordion: a small triangle, right when closed, down when open */
        double z = box_w(a, k), ty = w->y + (w->h - line - z) / 2.0;
        const XftColor *col = w->hover ? &t->fg : &t->dim;
        if (k->on)
            sx_triangle(c, col, x, ty + z * 0.2, x + z, ty + z * 0.2, x + z / 2, ty + z * 0.85);
        else
            sx_triangle(c, col, x + z * 0.15, ty, x + z * 0.85, ty + z / 2, x + z * 0.15, ty + z);
        s = (int) z;
    } else if (k->radio == 2) {         /* the switch: a pill, the knob right when on */
        int pw = box_w(a, k), r = s / 2;
        double knob = s / 2.0 - sx_pt(a, 2.25), kx = k->on ? x + pw - s / 2.0 : x + s / 2.0;
        if (k->on) {
            sx_state_color(w, &t->accent, &fill);
            sx_rrect(c, &fill, x, y, pw, s, r);
            sx_circle(c, &t->accent_text, kx, y + s / 2.0, knob);
        } else {
            sx_state_color(w, &t->surface, &fill);
            sx_rrect_border(c, &fill, &t->border, x, y, pw, s, r, sx_line_px(a, t->border_width));
            sx_circle(c, &t->dim, kx, y + s / 2.0, knob);
        }
        s = pw;                         /* the text after the whole pill */
    } else if (k->radio) {
        double cx = x + s / 2.0, cy = y + s / 2.0;
        if (k->on) {
            sx_state_color(w, &t->accent, &fill);
            sx_circle(c, &fill, cx, cy, s / 2.0);
            sx_circle(c, &t->accent_text, cx, cy, s * 0.18);
        } else {
            sx_state_color(w, &t->surface, &fill);
            sx_circle(c, &t->border, cx, cy, s / 2.0);
            sx_circle(c, &fill, cx, cy, s / 2.0 - sx_line_px(a, t->border_width));
        }
    } else {
        int r = sx_line_px(a, t->radius);
        if (k->on) {
            sx_state_color(w, &t->accent, &fill);
            sx_rrect(c, &fill, x, y, s, s, r);
            /* the tick: two strokes */
            double lw = s * 0.14;
            sx_line(c, &t->accent_text, x + s * 0.22, y + s * 0.52, x + s * 0.42, y + s * 0.72, lw);
            sx_line(c, &t->accent_text, x + s * 0.40, y + s * 0.72, x + s * 0.78, y + s * 0.30, lw);
        } else {
            sx_state_color(w, &t->surface, &fill);
            sx_rrect_border(c, &fill, &t->border, x, y, s, s, r, sx_line_px(a, t->border_width));
            int cb = sx_line_px(a, t->border_width);
            sx_bevel(c, a, &fill, x + cb, y + cb, s - 2 * cb, s - 2 * cb, r > cb ? r - cb : 0, 1);   /* sunk */
        }
    }
    /* one line, never wrapped: what doesn't fit the room it was given ends in "…" (a narrow column must not have it drawn over its neighbour) */
    int tx = x + s + sx_space(a, SX_TO_LABEL);
    char fit[512];
    sx_text_fit(a, font, k->text, w->x + w->w - tx, fit, sizeof fit);
    sx_text(c, font, w->disabled ? &t->disabled : &t->fg, tx,
            w->y + (w->h - line - sx_font_height(font)) / 2, fit);
    sx_focus_ring(w, c, x, y, s, box_size(a));
}

static void check_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    const Check *k = (Check *) w;
    XftFont *font = k->radio == 4 ? a->font_heading : a->font;
    *width = box_w(a, k) + sx_space(a, SX_TO_LABEL) + sx_text_width(a, font, k->text);
    *height = k->radio == 4 ? sx_font_height(font) + 2 * sx_space(a, SX_TO_LABEL) + sx_pt(a, 0.75)
                            : sx_control_height(a);
}

static void check_toggle(SxWidget *w)
{
    Check *k = (Check *) w;
    if (k->radio == 1 && k->on)
        return;                 /* a radio is switched off by choosing another one */
    sx_check_set(w, !k->on);
    sx_widget_changed(w);
}

static void check_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    ((Check *) w)->pressed_with = button;
}

static void check_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y;
    Check *k = (Check *) w;
    if (inside && k->pressed_with == Button3 && k->on_menu)
        k->on_menu(w, k->menu_data);
    else if (inside && k->pressed_with != Button3)
        check_toggle(w);
}

static int check_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    if (ks == XK_space || ks == XK_Return || ks == XK_KP_Enter) {
        check_toggle(w);
        return 1;
    }
    return 0;
}

static void check_destroy(SxWidget *w)
{
    free(((Check *) w)->text);
}

static const SxClass CHECK = { .name = "check", .paint = check_paint, .size = check_size,
                               .press = check_press, .release = check_release, .key = check_key, .destroy = check_destroy };

static SxWidget *check_new(SxWindow *win, const char *text, int on, int radio, int group)
{
    Check *k = calloc(1, sizeof *k);
    k->base.cls = &CHECK;
    k->base.visible = k->base.focusable = 1;
    k->text = strdup(text);
    k->radio = radio;
    k->group = group;
    sx_window_add(win, &k->base);
    sx_check_set(&k->base, on);
    return &k->base;
}

SxWidget *sx_check_new(SxWindow *win, const char *text, int on)
{
    return check_new(win, text, on, 0, 0);
}

/* the group a radio button is in; -1: not one */
int sx_radio_group(SxWidget *w)
{
    return w->cls == &CHECK && ((Check *) w)->radio == 1 ? ((Check *) w)->group : -1;
}

SxWidget *sx_radio_new(SxWindow *win, const char *text, int group, int on)
{
    return check_new(win, text, on, 1, group);
}

/* a section's heading that folds: ▾ text in the heading font, a line under it the whole width; a click
 * folds it (▸) and opens it again; on_change, sx_check_get open */
SxWidget *sx_fold_heading_new(SxWindow *win, const char *text, int open)
{
    return check_new(win, text, open, 4, 0);
}

/* an accordion's header: ▸ text, a click opens (▾) and closes it; on_change, sx_check_get open */
SxWidget *sx_fold_header_new(SxWindow *win, const char *text, int open)
{
    return check_new(win, text, open, 3, 0);
}

/* on or off as a switch (sx_check_get / sx_check_set as a check box) */
SxWidget *sx_toggle_new(SxWindow *win, const char *text, int on)
{
    return check_new(win, text, on, 2, 0);
}

void sx_check_set_text(SxWidget *w, const char *text)
{
    Check *k = (Check *) w;
    free(k->text);
    k->text = strdup(text);
    sx_widget_redraw(w);
}

int sx_check_get(SxWidget *w)
{
    return ((Check *) w)->on;
}

void sx_check_set(SxWidget *w, int on)
{
    Check *k = (Check *) w;
    k->on = !!on;
    if (k->radio == 1 && k->on)          /* the others in the group go off */
        for (int i = 0; i < w->win->n_widgets; i++) {
            SxWidget *o = w->win->widgets[i];
            if (o != w && o->cls == &CHECK && ((Check *) o)->radio == 1 && ((Check *) o)->group == k->group)
                ((Check *) o)->on = 0;
        }
    sx_widget_redraw(w);
}

void sx_check_on_menu(SxWidget *w, SxCallback cb, void *data)
{
    Check *k = (Check *) w;
    k->on_menu = cb;
    k->menu_data = data;
}

/* ---- paragraph: text over several lines, wrapped at the widget's width -------------------- */
typedef struct {
    SxWidget base;
    char *text;
    int style;
    int own;                        /* its own ink (sx_para_color) */
    XftColor ink;
} Para;

static XftFont *para_font(Para *p)
{
    SxApp *a = p->base.win->app;
    return p->style == SX_LABEL_HEADING ? a->font_heading : p->style == SX_LABEL_SMALL ? a->font_small : a->font;
}

/* Walks the text line by line as it wraps at width: a line ends at a newline, or before the word
 * that would not fit (a word longer than the whole width gets a line of its own). For each line,
 * draw() is called if it's given; returns the number of lines. A line that starts with "•  " (a
 * bullet) goes on under its text, not under the dot. */
static int para_lines_at(Para *p, int x0, int y0, int width, SxCanvas *c, const XftColor *col)
{
    SxApp *a = p->base.win->app;
    XftFont *f = para_font(p);
    int lh = sx_font_height(f), n = 0, hang = 0, bullet_w = sx_text_width(a, f, "•  ");
    const char *s = p->text;
    while (*s) {
        if (s == p->text || s[-1] == '\n')    /* a new line of the text: a bullet hangs what follows */
            hang = !strncmp(s, "•  ", strlen("•  ")) ? bullet_w : 0;
        int indent = s == p->text || s[-1] == '\n' ? 0 : hang, room = width - indent;
        const char *end = s, *fit = NULL;
        while (*end && *end != '\n') {
            const char *word_end = end;
            while (*word_end == ' ')
                word_end++;
            while (*word_end && *word_end != ' ' && *word_end != '\n')
                word_end++;
            if (sx_text_width_n(a, f, s, (int) (word_end - s)) > room && fit)
                break;
            fit = end = word_end;
        }
        if (c)
            sx_text_n(c, f, col, x0 + indent, y0 + n * lh, s, (int) (end - s));
        n++;
        s = end;
        while (*s == ' ')
            s++;
        if (*s == '\n')
            s++;
    }
    return n;
}

static int para_lines(Para *p, int width, SxCanvas *c, const XftColor *col)
{
    return para_lines_at(p, p->base.x, p->base.y, width, c, col);
}

/* SX_LABEL_NOTE: the text inside a box (as the keyring's alert line), the room round it */
static void note_room(Para *p, int *side, int *top)
{
    SxApp *a = p->base.win->app;
    int pad = sx_space(a, SX_TO_LABEL), lh = sx_font_height(a->font);
    *side = 2 * pad;
    *top = (sx_control_height(a) - lh) / 2;
}

static void para_paint(SxWidget *w, SxCanvas *c)
{
    Para *p = (Para *) w;
    SxTheme *t = &w->win->app->theme;
    if (p->style == SX_LABEL_NOTE) {
        SxApp *a = w->win->app;
        XftColor yellow, tint;
        sx_color_mix(a, &t->ok, &t->danger, 50, &yellow);
        sx_color_mix(a, &t->bg, &yellow, 22, &tint);
        int r = sx_pt(a, 3), side, top;
        note_room(p, &side, &top);
        sx_rrect(c, &tint, w->x, w->y, w->w, w->h, r);
        sx_fill(c, &yellow, w->x, w->y + r, sx_pt(a, 2.25), w->h - 2 * r);
        para_lines_at(p, w->x + side, w->y + top, w->w - side - side / 2, c, &t->fg);
        return;
    }
    const XftColor *col = w->disabled ? &t->disabled : p->own ? &p->ink
                          : p->style == SX_LABEL_NORMAL || p->style == SX_LABEL_HEADING ? &t->fg : &t->dim;
    para_lines(p, w->w, c, col);
}

static void para_size(SxWidget *w, int *width, int *height)
{
    Para *p = (Para *) w;
    *width = sx_text_width(w->win->app, para_font(p), p->text);
    *height = sx_font_height(para_font(p));
    if (p->style == SX_LABEL_NOTE) {
        int side, top;
        note_room(p, &side, &top);
        *width += side + side / 2;
        *height += 2 * top;
    }
}

int sx_para_height(SxWidget *w, int width)
{
    Para *p = (Para *) w;
    if (p->style == SX_LABEL_NOTE) {
        int side, top;
        note_room(p, &side, &top);
        return para_lines(p, width - side - side / 2, NULL, NULL) * sx_font_height(para_font(p)) + 2 * top;
    }
    return para_lines(p, width, NULL, NULL) * sx_font_height(para_font(p));
}

static void para_destroy(SxWidget *w)
{
    free(((Para *) w)->text);
}

static const SxClass PARA = { .name = "paragraph", .paint = para_paint, .size = para_size, .destroy = para_destroy,
                              .height_for = sx_para_height };

void sx_para_color(SxWidget *w, const XftColor *ink)
{
    Para *p = (Para *) w;
    p->own = ink != NULL;
    if (ink)
        p->ink = *ink;
    sx_widget_redraw(w);
}

SxWidget *sx_para_new(SxWindow *win, const char *text, int style)
{
    Para *p = calloc(1, sizeof *p);
    p->base.cls = &PARA;
    p->base.visible = 1;
    p->text = strdup(text);
    p->style = style;
    sx_window_add(win, &p->base);
    return &p->base;
}

void sx_para_set(SxWidget *w, const char *text)
{
    Para *p = (Para *) w;
    free(p->text);
    p->text = strdup(text);
    sx_widget_redraw(w);
}

/* ---- sample: a text in a font of its own (a font chooser's preview) ------------------------ */
typedef struct {
    SxWidget base;
    char *text;
    XftFont *font;          /* NULL: the normal font */
} Sample;

static XftFont *sample_font(Sample *s)
{
    return s->font ? s->font : s->base.win->app->font;
}

static int sample_pad(SxApp *a)
{
    return sx_space(a, SX_TO_LABEL);
}

static void sample_paint(SxWidget *w, SxCanvas *c)
{
    Sample *s = (Sample *) w;
    SxTheme *t = &w->win->app->theme;
    SxApp *a = w->win->app;
    int pad = sample_pad(a), th = sample_font(s)->ascent + sample_font(s)->descent;
    sx_rrect_border(c, &t->sidebar, &t->border, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius),
                    sx_line_px(a, t->border_width));     /* a box as a field has, darker: nothing to type in */
    sx_canvas_clip(c, w->x + pad, w->y, w->w - 2 * pad, w->h);
    char fit[512];                      /* narrower than the sample: its end is "…" */
    sx_text_fit(a, sample_font(s), s->text, w->w - 2 * pad, fit, sizeof fit);
    sx_text(c, sample_font(s), w->disabled ? &t->disabled : &t->fg, w->x + pad, w->y + (w->h - th) / 2, fit);
    sx_canvas_unclip(c);
}

static void sample_size(SxWidget *w, int *width, int *height)
{
    Sample *s = (Sample *) w;
    XftFont *f = sample_font(s);
    *width = sx_text_width(w->win->app, f, s->text) + 2 * sample_pad(w->win->app);
    *height = f->ascent + f->descent + 2 * sx_space(w->win->app, SX_ROW);
}

static void sample_destroy(SxWidget *w)
{
    Sample *s = (Sample *) w;
    if (s->font)
        XftFontClose(w->win->app->dpy, s->font);
    free(s->text);
}

static const SxClass SAMPLE = { .name = "sample", .paint = sample_paint, .size = sample_size,
                                .destroy = sample_destroy };

SxWidget *sx_sample_new(SxWindow *win, const char *text)
{
    Sample *s = calloc(1, sizeof *s);
    s->base.cls = &SAMPLE;
    s->base.visible = 1;
    s->text = strdup(text);
    sx_window_add(win, &s->base);
    return &s->base;
}

/* spec: a fontconfig name; "size=" grows with the scale like the theme's fonts */
void sx_sample_set_font(SxWidget *w, const char *spec)
{
    Sample *s = (Sample *) w;
    SxApp *a = w->win->app;
    if (s->font)
        XftFontClose(a->dpy, s->font);
    s->font = sx_font_open(a, spec);
    sx_window_relayout(w->win);         /* a bigger font needs a taller line */
    sx_widget_redraw(w);
}

/* ---- swatch: a small box in one colour (a colour field's preview) -------------------------- */
typedef struct {
    SxWidget base;
    XftColor color;
    int has;
} Swatch;

static void swatch_paint(SxWidget *w, SxCanvas *c)
{
    Swatch *s = (Swatch *) w;
    SxTheme *t = &w->win->app->theme;
    int side = w->h < w->w ? w->h : w->w;
    sx_rrect_border(c, s->has ? &s->color : &t->bg, &t->border, w->x, w->y + (w->h - side) / 2, side, side,
                    sx_line_px(w->win->app, t->radius), 1);
}

static void swatch_size(SxWidget *w, int *width, int *height)
{
    *width = *height = sx_control_height(w->win->app);
}

static void swatch_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    if (button == Button1)
        sx_widget_changed(w);       /* clicked: whoever cares opens a chooser, picks it … */
}

static const SxClass SWATCH = { .name = "swatch", .paint = swatch_paint, .size = swatch_size, .press = swatch_press };

SxWidget *sx_swatch_new(SxWindow *win)
{
    Swatch *s = calloc(1, sizeof *s);
    s->base.cls = &SWATCH;
    s->base.visible = 1;
    sx_window_add(win, &s->base);
    return &s->base;
}

/* anything X knows as a colour ("#d4ff02", "steelblue"); 0 = not a colour (the box shows empty) */
int sx_swatch_set(SxWidget *w, const char *color)
{
    Swatch *s = (Swatch *) w;
    SxApp *a = w->win->app;
    s->has = color && *color && XftColorAllocName(a->dpy, a->visual, a->cmap, color, &s->color);
    sx_widget_redraw(w);
    return s->has;
}

/* ---- rule: a thin line between rows ---------------------------------------------------------- */
void sx_rule_color(SxApp *app, XftColor *out)
{
    sx_color_mix(app, &app->theme.bg, &app->theme.border, 70, out);
}

static void rule_paint(SxWidget *w, SxCanvas *c)
{
    XftColor col;
    sx_rule_color(w->win->app, &col);
    sx_fill(c, &col, w->x, w->y + (w->h - 1) / 2, w->w, 1);
}

static void rule_size(SxWidget *w, int *width, int *height)
{
    (void) w;
    *width = 1;
    *height = 1;
}

static const SxClass RULE = { .name = "rule", .paint = rule_paint, .size = rule_size };

SxWidget *sx_rule_new(SxWindow *win)
{
    SxWidget *w = calloc(1, sizeof *w);
    w->cls = &RULE;
    w->visible = 1;
    sx_window_add(win, w);
    return w;
}

/* ---- chips: a row of small coloured labels (slynxmail's tags over a mail); a click picks one ---- */
#define CHIPS_MAX 16
typedef struct {
    SxWidget base;
    int n, picked;
    char *name[CHIPS_MAX];
    XRenderColor col[CHIPS_MAX];
    int x0[CHIPS_MAX], x1[CHIPS_MAX];   /* where each was drawn (for the click) */
} Chips;

static int chip_w(SxApp *a, const char *s)
{
    int pad = sx_pt(a, 6), dot = sx_font_height(a->font) / 2;
    return pad + dot + sx_pt(a, 3.75) + sx_text_measure(a, a->font, s, (int) strlen(s)) + pad;
}

static void chips_size(SxWidget *w, int *width, int *height)
{
    Chips *c = (Chips *) w;
    SxApp *a = w->win->app;
    int x = 0;
    for (int i = 0; i < c->n; i++)
        x += chip_w(a, c->name[i]) + (i ? sx_pt(a, 4.5) : 0);
    *width = x;
    *height = c->n ? sx_font_height(a->font) + sx_pt(a, 4.5) : 0;
}

static void chips_paint(SxWidget *w, SxCanvas *cv)
{
    Chips *c = (Chips *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int x = w->x, fh = sx_font_height(a->font), h = fh + sx_pt(a, 4.5), pad = sx_pt(a, 6), dot = fh / 2;
    for (int i = 0; i < c->n; i++) {
        int cw = chip_w(a, c->name[i]);
        if (x + cw > w->x + w->w)
            break;                          /* no room: the rest left out */
        XftColor tag, ground;
        tag.pixel = 0;
        tag.color = c->col[i];
        sx_color_mix(a, &t->bg, &tag, 22, &ground);     /* as a tagged row: a light wash */
        sx_rrect(cv, &ground, x, w->y, cw, h, h / 2);
        sx_circle(cv, &tag, x + pad + dot / 2.0, w->y + h / 2.0, dot / 2.0);
        sx_text(cv, a->font, &t->fg, x + pad + dot + sx_pt(a, 3.75), w->y + (h - fh) / 2, c->name[i]);
        c->x0[i] = x - w->x, c->x1[i] = x - w->x + cw;
        x += cw + sx_pt(a, 4.5);
    }
}

static void chips_press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    Chips *c = (Chips *) w;
    if (button != 1)
        return;
    for (int i = 0; i < c->n; i++)
        if (x >= c->x0[i] && x < c->x1[i]) {
            c->picked = i;
            sx_widget_changed(w);
            return;
        }
}

static void chips_destroy(SxWidget *w)
{
    Chips *c = (Chips *) w;
    for (int i = 0; i < c->n; i++)
        free(c->name[i]);
}

static const SxClass CHIPS = { .name = "chips", .paint = chips_paint, .size = chips_size, .press = chips_press,
                               .destroy = chips_destroy };

SxWidget *sx_chips_new(SxWindow *win)
{
    Chips *c = calloc(1, sizeof *c);
    c->base.cls = &CHIPS;
    c->base.visible = 1;
    c->picked = -1;
    sx_window_add(win, &c->base);
    return &c->base;
}

/* the chips anew: names and their colours (#rrggbb); n 0: none (no height) */
void sx_chips_set(SxWidget *w, const char *const *names, const char *const *colours, int n)
{
    Chips *c = (Chips *) w;
    for (int i = 0; i < c->n; i++)
        free(c->name[i]);
    c->n = 0;
    c->picked = -1;
    for (int i = 0; i < n && c->n < CHIPS_MAX; i++) {
        unsigned rgb = colours[i] && colours[i][0] == '#' ? (unsigned) strtoul(colours[i] + 1, NULL, 16) : 0x808080;
        c->col[c->n] = (XRenderColor) { (unsigned short) (((rgb >> 16) & 0xff) * 257),
                                        (unsigned short) (((rgb >> 8) & 0xff) * 257),
                                        (unsigned short) ((rgb & 0xff) * 257), 0xffff };
        c->name[c->n] = strdup(names[i]);
        if (c->name[c->n])
            c->n++;
    }
    sx_widget_redraw(w);
}

int sx_chips_picked(SxWidget *w)
{
    return ((Chips *) w)->picked;
}
