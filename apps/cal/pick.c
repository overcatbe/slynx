/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A small month under a date field: a click takes the day. ‹ › or the wheel: other months, a click on the
 * month's name: today's. Keys: the arrows the day, Page Up and Page Down the month, Home today, Enter takes
 * the day, Escape or a click outside closes it. */
#define _GNU_SOURCE
#include "cal.h"
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    SxWidget base;
    int year, month;                /* shown; month 1 … 12 */
    long day, least;                /* the day the keys are on; the days before least can't be taken */
    int hot;                        /* the mouse is on: 1 ‹, 2 the name, 3 ›, 0 none of them */
    long hot_day;                   /* on this day, LONG_MIN none */
    void (*taken)(long day, void *data);
    void *data;
} Pick;

static int cell(SxApp *a) { return sx_font_height(a->font) + sx_pt(a, 9); }
static int head(SxApp *a) { return sx_font_height(a->font_bold ? a->font_bold : a->font) + sx_pt(a, 9); }
static int names(SxApp *a) { return sx_font_height(a->font_small ? a->font_small : a->font) + sx_pt(a, 3); }

static int lead_of(int y, int m)        /* the empty places before the 1st */
{
    int wd = cal_weekday(cal_day(y, m, 1));
    return cal_sunday_first() ? wd : (wd + 6) % 7;
}

static void show(Pick *p, long day)     /* the keys on it, its month shown */
{
    int d;
    long lo = cal_day(1, 1, 1), hi = cal_day(9999, 12, 31);
    if (day < p->least)
        day = p->least;
    p->day = day < lo ? lo : day > hi ? hi : day;
    cal_ymd(p->day, &p->year, &p->month, &d);
    sx_widget_redraw(&p->base);
}

static void months(Pick *p, int by)     /* the same day of another month, its last when it's shorter */
{
    int y, m, d;
    cal_ymd(p->day, &y, &m, &d);
    int at = p->year * 12 + p->month - 1 + by;
    if (at < 12 || at >= 10000 * 12)
        return;
    y = at / 12, m = at % 12 + 1;
    show(p, cal_day(y, m, d <= cal_days_in(y, m) ? d : cal_days_in(y, m)));
}

static void take(Pick *p, long day)
{
    void (*taken)(long, void *) = p->taken;
    void *data = p->data;
    if (day < p->least)
        return;
    sx_window_close(p->base.win);
    taken(day, data);
}

static void pick_paint(SxWidget *w, SxCanvas *c)
{
    Pick *p = (Pick *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    XftFont *bold = a->font_bold ? a->font_bold : a->font, *small = a->font_small ? a->font_small : a->font;
    int cs = cell(a), hh = head(a), rad = sx_line_px(a, t->radius) < cs / 4 ? sx_line_px(a, t->radius) : cs / 4;
    int sun = cal_sunday_first();
    XftColor over;
    sx_color_mix(a, &t->bg, &t->fg, t->hover, &over);
    if (p->hot)
        sx_rrect(c, &over, w->x + (p->hot == 1 ? 0 : p->hot == 2 ? hh : w->w - hh), w->y, p->hot == 2 ? w->w - 2 * hh : hh, hh, rad);
    struct tm tm = { .tm_year = p->year - 1900, .tm_mon = p->month - 1, .tm_mday = 1 };
    char s[64];
    strftime(s, sizeof s, "%OB %Y", &tm);         /* the name alone: Απρίλιος, not Απριλίου */
    sx_text(c, bold, &t->fg, w->x + (w->w - sx_text_width(a, bold, s)) / 2, w->y + (hh - sx_font_height(bold)) / 2, s);
    double cy = w->y + hh / 2.0, r = sx_pt(a, 3), lw = sx_pt(a, 1.5) > 0 ? sx_pt(a, 1.5) : 1;
    for (int side = -1; side <= 1; side += 2) {     /* ‹ and › */
        double x = side < 0 ? w->x + hh / 2.0 : w->x + w->w - hh / 2.0;
        sx_line(c, &t->fg, x - side * r / 2, cy - r, x + side * r / 2, cy, lw);
        sx_line(c, &t->fg, x + side * r / 2, cy, x - side * r / 2, cy + r, lw);
    }
    int gx = w->x + (w->w - 7 * cs) / 2, gy = w->y + hh + names(a);
    for (int col = 0; col < 7; col++) {
        int wd = (col + (sun ? 0 : 1)) % 7;
        cal_weekday_name(wd, s, sizeof s);
        sx_text(c, small, wd == 0 || wd == 6 ? &t->accent : &t->dim, gx + col * cs + (cs - sx_text_width(a, small, s)) / 2,
                w->y + hh, s);
    }
    int lead = lead_of(p->year, p->month), n = cal_days_in(p->year, p->month);
    long first = cal_day(p->year, p->month, 1), today = cal_today();
    for (int i = 0; i < n; i++) {
        long day = first + i;
        int x = gx + (lead + i) % 7 * cs, y = gy + (lead + i) / 7 * cs, wd = cal_weekday(day);
        const XftColor *ink = day < p->least ? &t->disabled : day == p->day ? &t->accent_text :
                              wd == 0 || wd == 6 ? &t->accent : &t->fg;
        if (day == p->day)
            sx_rrect(c, &t->accent, x + 1, y + 1, cs - 2, cs - 2, rad);
        else if (day == p->hot_day && day >= p->least)
            sx_rrect(c, &over, x + 1, y + 1, cs - 2, cs - 2, rad);
        snprintf(s, sizeof s, "%d", i + 1);
        int tw = sx_text_width(a, a->font, s), ty = y + (cs - sx_font_height(a->font)) / 2;
        sx_text(c, a->font, ink, x + (cs - tw) / 2, ty, s);
        if (day == today)               /* today: a line under its number */
            sx_rrect(c, ink, x + (cs - tw) / 2, ty + sx_font_height(a->font), tw, sx_pt(a, 0.75) > 1 ? sx_pt(a, 0.75) : 1, 0);
    }
}

static void pick_size(SxWidget *w, int *width, int *height)
{
    SxApp *a = w->win->app;
    *width = 7 * cell(a);
    *height = head(a) + names(a) + 6 * cell(a);
}

static int part_at(SxWidget *w, int x, int y)
{
    int hh = head(w->win->app);
    if (x < 0 || y < 0 || x >= w->w || y >= hh)
        return 0;
    return x < hh ? 1 : x >= w->w - hh ? 3 : 2;
}

static long day_at(SxWidget *w, int x, int y)
{
    Pick *p = (Pick *) w;
    SxApp *a = w->win->app;
    int cs = cell(a);
    x -= (w->w - 7 * cs) / 2, y -= head(a) + names(a);
    if (x < 0 || y < 0 || x >= 7 * cs || y >= 6 * cs)
        return LONG_MIN;
    int d = y / cs * 7 + x / cs - lead_of(p->year, p->month);
    return d >= 0 && d < cal_days_in(p->year, p->month) ? cal_day(p->year, p->month, 1) + d : LONG_MIN;
}

static void pick_press(SxWidget *w, int x, int y, int button)
{
    Pick *p = (Pick *) w;
    if (button != Button1)
        return;
    int part = part_at(w, x, y);
    if (part == 2)
        show(p, cal_today());
    else if (part)
        months(p, part - 2);
}

static void pick_release(SxWidget *w, int x, int y, int inside)     /* let go: the window closes only now */
{
    long day = inside ? day_at(w, x, y) : LONG_MIN;
    if (day != LONG_MIN)
        take((Pick *) w, day);
}

static void pick_motion(SxWidget *w, int x, int y)
{
    Pick *p = (Pick *) w;
    int part = part_at(w, x, y);
    long day = day_at(w, x, y);
    if (part != p->hot || day != p->hot_day) {
        p->hot = part, p->hot_day = day;
        sx_widget_redraw(w);
    }
}

static int pick_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x, (void) y;
    months((Pick *) w, dir);
    return 1;
}

static const SxClass PICK = { .name = "cal-pick", .paint = pick_paint, .size = pick_size, .press = pick_press,
                              .release = pick_release, .motion = pick_motion, .scroll = pick_scroll };

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w, (void) state;
    Pick *p = d;
    switch (ks) {
    case XK_Left:      show(p, p->day - 1); return 1;
    case XK_Right:     show(p, p->day + 1); return 1;
    case XK_Up:        show(p, p->day - 7); return 1;
    case XK_Down:      show(p, p->day + 7); return 1;
    case XK_Page_Up:   months(p, -1); return 1;
    case XK_Page_Down: months(p, 1); return 1;
    case XK_Home:      show(p, cal_today()); return 1;
    case XK_Return:
    case XK_KP_Enter:
    case XK_space:     take(p, p->day); return 1;
    }
    return 0;                           /* Escape: the window's own */
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    SxTheme *t = &w->app->theme;
    sx_fill(c, &t->border, 0, 0, w->w, w->h);
    sx_fill(c, &t->bg, 1, 1, w->w - 2, w->h - 2);
}

void pick_open(SxWidget *under, long day, long least, void (*taken)(long day, void *data), void *data)
{
    SxApp *a = under->win->app;
    int pad = sx_pt(a, 4.5), x, y, w = 7 * cell(a) + 2 * pad, h = head(a) + names(a) + 6 * cell(a) + 2 * pad;
    int sx, sy, sw, sh;
    Window child;
    XTranslateCoordinates(a->dpy, under->win->win, a->root, under->x, under->y, &x, &y, &child);
    sx_screen_area(a, x, y, &sx, &sy, &sw, &sh);
    int below = y + under->h + sx_pt(a, 1.5);
    y = below + h > sy + sh && y - h - sx_pt(a, 1.5) >= sy ? y - h - sx_pt(a, 1.5) : below;     /* no room: above it */
    SxWindow *win = sx_popup_new(a, x, y, w, h, paint, NULL, NULL);
    Pick *p = win ? calloc(1, sizeof *p) : NULL;
    if (!p) {
        if (win)
            sx_window_close(win);
        return;
    }
    p->base.cls = &PICK;
    p->base.win = win;
    p->base.visible = 1;
    p->hot_day = LONG_MIN;
    p->least = least;
    p->taken = taken, p->data = data;
    sx_window_add(win, &p->base);       /* the window frees it */
    win->data = p;
    win->on_key = on_key;
    sx_widget_place(&p->base, pad, pad, w - 2 * pad, h - 2 * pad);
    show(p, day);
}
