/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The year window: your lists on the left, the twelve months in the middle, the day you picked on
 * the right.
 *
 * Lists: a click shows or hides one (its colour square filled or hollow); a right click: Rename…,
 * Colour…, Export…, Delete…. Holidays on top, when slynxsys fetched them. New list…, Import .ics….
 * The months: today in the accent, holidays as beside the clock, days with dates tinted in their
 * list's colour (a dot for each further list), the picked day framed. ‹ › / the wheel / Page Up and
 * Down: a year; arrows: a day or a week; Home: today; Enter or a double click: Add…; Escape closes.
 * The mouse on a day: its holidays and dates.
 * The day: its holidays, its dates (a double click or Enter: Edit…), Add…, Edit…, Delete (a
 * repeating date: this day only, or all of it).
 *
 * Only one year window: a second slynxcal hands its wish over ($XDG_RUNTIME_DIR/slynxcal.sock:
 * "show", or "import PATH") and is gone. */
#define _GNU_SOURCE
#include "cal.h"
#include <errno.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define MAX_MARK 3                          /* colours a day shows: the first tints it, the rest dots */

typedef struct {
    SxWidget base;
    int hot;                                /* the row under the mouse, -1 none */
} ListsBox;

typedef struct {
    SxWidget base;
    long last_click;                        /* for a double click: when, and on which day */
    long last_day;
    long drag_from, drag_to;                /* pressed on one day, now over another: those days marked;
                                             * let go elsewhere than it began: a new date over them */
} Grid;

typedef struct {
    int list;
    int ev;
    long first;                             /* the day this time of it began */
} Hit;

static struct {
    SxApp *a;
    SxWindow *win;
    CalList *L;
    int n;
    XftColor *col;                          /* each list's colour, allocated */
    int year;
    long pick;
    ListsBox *lists;
    Grid *grid;
    SxWidget *b_prev, *b_next, *b_today, *title, *b_newlist, *b_import;
    SxWidget *day_title, *day_hol, *day_list, *b_add, *b_edit, *b_del, *status;
    signed char mark[366][MAX_MARK];        /* per day of the year shown: lists (-1 none) */
    Hit *hits;                              /* the picked day's dates, as its list shows them */
    int n_hits;
    int picking;                            /* the file chooser is open */
    int menu_list;                          /* the list a right click was on */
} Y;

static const int ROW_PAD = 6;

/* ---- the lists ---- */
CalList *cal_lists(int *n)
{
    *n = Y.n;
    return Y.L;
}

CalKey cal_key(int list, const CalEvent *e)
{
    CalKey k = { .from = e->start };
    snprintf(k.list, sizeof k.list, "%s", list >= 0 && list < Y.n ? Y.L[list].path : "");
    snprintf(k.uid, sizeof k.uid, "%s", e->uid ? e->uid : "");
    ics_recurrence(e, k.rid, sizeof k.rid);
    return k;
}

int cal_find(const CalKey *key, int *list)
{
    for (int i = 0; i < Y.n; i++) {
        if (strcmp(Y.L[i].path, key->list))
            continue;
        int found = -1;
        for (int k = 0; k < Y.L[i].n; k++) {
            CalKey o = cal_key(i, &Y.L[i].ev[k]);
            if (strcmp(o.uid, key->uid) || strcmp(o.rid, key->rid))
                continue;
            if (found < 0 || o.from == key->from)
                found = k;
            if (o.from == key->from)
                break;
        }
        if (found >= 0)
            *list = i;
        return found;
    }
    return -1;
}

void cal_say(const char *text)
{
    if (Y.status)
        sx_label_set(Y.status, text);
}

static void colour_of(const char *hex, XftColor *out)
{
    unsigned r = 0x35, g = 0x84, b = 0xe4;
    if (hex && *hex == '#')
        sscanf(hex + 1, "%2x%2x%2x", &r, &g, &b);
    XRenderColor rc = { (unsigned short) (r * 257), (unsigned short) (g * 257), (unsigned short) (b * 257), 0xffff };
    XftColorAllocValue(Y.a->dpy, Y.a->visual, Y.a->cmap, &rc, out);
}

static void colours_free(void)
{
    for (int i = 0; Y.col && i < Y.n; i++)
        XftColorFree(Y.a->dpy, Y.a->visual, Y.a->cmap, &Y.col[i]);
    free(Y.col);
    Y.col = NULL;
}

static void colours_make(void)
{
    Y.col = calloc((size_t) (Y.n ? Y.n : 1), sizeof *Y.col);
    for (int i = 0; Y.col && i < Y.n; i++)
        colour_of(Y.L[i].colour, &Y.col[i]);
}

static void day_show(void);

/* the marks of the year shown: which lists have dates on each day */
typedef struct {
    int list;
    long y0;
} MarkCtx;

static int mark_day(long day, long first, void *d)
{
    (void) first;
    MarkCtx *m = d;
    long i = day - m->y0;
    if (i < 0 || i >= 366)
        return 0;
    for (int k = 0; k < MAX_MARK; k++) {
        if (Y.mark[i][k] == m->list)
            return 0;
        if (Y.mark[i][k] < 0) {
            Y.mark[i][k] = (signed char) m->list;
            return 0;
        }
    }
    return 0;
}

static void marks_make(void)
{
    memset(Y.mark, -1, sizeof Y.mark);
    long y0 = cal_day(Y.year, 1, 1), y1 = cal_day(Y.year, 12, 31);
    for (int i = 0; i < Y.n && i < 127; i++) {
        if (Y.L[i].hidden)
            continue;
        MarkCtx m = { i, y0 };
        for (int k = 0; k < Y.L[i].n; k++)
            cal_event_days(&Y.L[i].ev[k], y0, y1, mark_day, &m);
    }
}

static void listwin_fill(void);

static void say_unread(void)                /* a list that's there and can't be read: never just missing */
{
    if (!*cal_unread())
        return;
    char t[400];
    snprintf(t, sizeof t, _("Couldn't read this list: %s"), cal_unread());
    cal_say(t);
}

static void reload(void)
{
    colours_free();
    cal_free(Y.L, Y.n);
    Y.n = cal_load(&Y.L);
    colours_make();
    marks_make();
    sx_widget_redraw(&Y.lists->base);
    sx_widget_redraw(&Y.grid->base);
    day_show();
    listwin_fill();
    say_unread();
    if (Y.win)
        sx_window_relayout(Y.win);
}

void cal_changed(void)
{
    reload();
}

/* ---- the left: lists ---- */
static int lrow_h(void)
{
    return sx_font_height(Y.a->font) + 2 * sx_pt(Y.a, ROW_PAD);
}

static int has_holidays_row(void)
{
    return 1;                               /* always there: a click switches them on or off */
}

static void lists_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = Y.a;
    SxTheme *t = &a->theme;
    int rh = lrow_h(), y = w->y, sq = sx_font_height(a->font) * 2 / 3, pad = sx_pt(a, 4.5);
    int rows = Y.n + has_holidays_row();
    for (int r = 0; r < rows; r++, y += rh) {
        if (y + rh > w->y + w->h)
            break;
        int li = r - has_holidays_row();
        if (r == Y.lists->hot && w->hover) {
            XftColor h;
            sx_color_mix(a, &t->bg, &t->fg, t->hover, &h);
            sx_rrect(c, &h, w->x, y, w->w, rh, sx_line_px(a, t->radius));
        }
        const XftColor *col = li < 0 ? &t->accent : &Y.col[li];
        int shown = li < 0 ? cal_holidays_on() : !Y.L[li].hidden;
        int sx = w->x + pad, sy = y + (rh - sq) / 2;
        if (shown)
            sx_rrect(c, col, sx, sy, sq, sq, sx_pt(a, 1.5));
        else {
            sx_rrect(c, col, sx, sy, sq, sq, sx_pt(a, 1.5));
            sx_rrect(c, &t->bg, sx + sx_pt(a, 1.5), sy + sx_pt(a, 1.5), sq - 2 * sx_pt(a, 1.5), sq - 2 * sx_pt(a, 1.5), 1);
        }
        char name[200], fit[200];
        if (li < 0)
            snprintf(name, sizeof name, "%s", _("Holidays"));
        else
            snprintf(name, sizeof name, "%s", Y.L[li].name);
        int tx = sx + sq + pad;
        sx_text_fit(a, a->font, name, w->x + w->w - tx - pad, fit, sizeof fit);
        sx_text(c, a->font, shown ? &t->fg : &t->dim, tx, y + (rh - sx_font_height(a->font)) / 2, fit);
    }
}

static void lists_size(SxWidget *w, int *width, int *height)
{
    (void) w;
    *width = sx_pt(Y.a, 150);
    *height = (Y.n + has_holidays_row()) * lrow_h();
}

static int lists_row_at(SxWidget *w, int y)
{
    (void) w;
    int r = y / lrow_h();
    return y >= 0 && r < Y.n + has_holidays_row() ? r : -1;
}

static void list_menu(int li);

static void lists_press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    int r = lists_row_at(w, y), li = r - has_holidays_row();
    if (r < 0)
        return;
    if (button == Button3) {
        if (li >= 0)
            list_menu(li);
        return;
    }
    if (button != Button1)
        return;
    if (li < 0) {                           /* holidays: the setting slynxsys has too */
        sx_setting_put("cal", "holidays", cal_holidays_on() ? "off" : "on");
        sx_settings_save(Y.a, "cal");
        cal_holidays_reread();
    } else {
        Y.L[li].hidden = !Y.L[li].hidden;
        cal_hidden_set(Y.L, Y.n);
        sx_settings_save(Y.a, "cal");
        marks_make();
    }
    sx_widget_redraw(w);
    sx_widget_redraw(&Y.grid->base);
    day_show();
    sx_window_relayout(Y.win);
}

static void lists_motion(SxWidget *w, int x, int y)
{
    (void) x;
    int r = lists_row_at(w, y);
    if (r != Y.lists->hot) {
        Y.lists->hot = r;
        sx_widget_redraw(w);
    }
}

static const SxClass LISTS = { .name = "cal-lists", .paint = lists_paint, .size = lists_size,
                               .press = lists_press, .motion = lists_motion };

/* ---- the middle: twelve months ---- */
typedef struct {
    int mw, mh;                             /* one month's box */
    int cell, gx0, gy0;                     /* a day's size; the days' start inside the box */
    int head, oy;                           /* the name's height; the rows' start (spread over the height) */
} Geo;

static void geo(SxWidget *w, Geo *g)
{
    SxApp *a = Y.a;
    XftFont *bold = a->font_bold ? a->font_bold : a->font, *small = a->font_small ? a->font_small : a->font;
    g->mw = w->w / 4, g->mh = w->h / 3;
    g->head = sx_font_height(bold) + sx_pt(a, 6);
    int wd = sx_font_height(small) + sx_pt(a, 3), gap = sx_pt(a, 7.5);
    int cw = (g->mw - gap) / 7, ch = (g->mh - g->head - wd - gap) / 6;
    g->cell = cw < ch ? cw : ch;
    if (g->cell < 8)
        g->cell = 8;
    g->gx0 = (g->mw - 7 * g->cell) / 2;
    g->gy0 = g->head + wd;
    int used = g->head + wd + 6 * g->cell, left = w->h - 3 * used - sx_font_height(small);
    g->mh = used + (left > 0 ? left / 3 : 0);   /* what's left: shared out between the rows */
    g->oy = 0;
}

/* the day at x, y in the widget: its number, or LONG_MIN */
static long day_at(SxWidget *w, int x, int y, int *cx, int *cy)
{
    Geo g;
    geo(w, &g);
    if (x < 0 || y < 0 || g.mw <= 0 || g.mh <= 0)
        return LONG_MIN;
    int col = x / g.mw, row = y / g.mh;
    if (col > 3 || row > 2)
        return LONG_MIN;
    int month = row * 4 + col + 1, lx = x - col * g.mw - g.gx0, ly = y - row * g.mh - g.gy0;
    if (lx < 0 || ly < 0 || lx >= 7 * g.cell || ly >= 6 * g.cell)
        return LONG_MIN;
    int sun = cal_sunday_first(), c = lx / g.cell, r = ly / g.cell;
    long first = cal_day(Y.year, month, 1);
    int lead = sun ? cal_weekday(first) : (cal_weekday(first) + 6) % 7, d = r * 7 + c - lead + 1;
    if (d < 1 || d > cal_days_in(Y.year, month))
        return LONG_MIN;
    if (cx)
        *cx = col * g.mw + g.gx0 + c * g.cell, *cy = row * g.mh + g.gy0 + r * g.cell;
    return first + d - 1;
}

static void grid_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = Y.a;
    SxTheme *t = &a->theme;
    XftFont *bold = a->font_bold ? a->font_bold : a->font, *small = a->font_small ? a->font_small : a->font;
    Geo g;
    geo(w, &g);
    int sun = cal_sunday_first(), rad = sx_line_px(a, t->radius) < g.cell / 4 ? sx_line_px(a, t->radius) : g.cell / 4;
    XftFont *num_font = g.cell >= sx_font_height(a->font) * 3 / 2 ? a->font : small;
    long today = cal_today(), y0 = cal_day(Y.year, 1, 1);
    XftColor wk, tinted[8];
    sx_color_mix(a, &t->bg, &t->accent, 7, &wk);
    for (int m = 1; m <= 12; m++) {
        int bx = w->x + ((m - 1) % 4) * g.mw, by = w->y + ((m - 1) / 4) * g.mh;
        struct tm tm = { .tm_year = Y.year - 1900, .tm_mon = m - 1, .tm_mday = 1 };
        char name[64];
        strftime(name, sizeof name, "%OB", &tm);        /* the name alone: Απρίλιος, not Απριλίου */
        sx_text(c, bold, &t->fg, bx + g.gx0, by + (g.head - sx_font_height(bold)) / 2, name);
        for (int col = 0; col < 7; col++) {    /* the weekdays: two letters, the weekend in the accent */
            int wd = (col + (sun ? 0 : 1)) % 7;
            char ab[32];
            cal_weekday_name(wd, ab, sizeof ab);
            int weekend = wd == 0 || wd == 6;
            if (weekend)
                sx_rrect(c, &wk, bx + g.gx0 + col * g.cell + 1, by + g.gy0, g.cell - 2, 6 * g.cell, rad);
            sx_text(c, small, weekend ? &t->accent : &t->dim,
                    bx + g.gx0 + col * g.cell + (g.cell - sx_text_width(a, small, ab)) / 2, by + g.head, ab);
        }
        long first = cal_day(Y.year, m, 1);
        int lead = sun ? cal_weekday(first) : (cal_weekday(first) + 6) % 7, n = cal_days_in(Y.year, m);
        for (int d = 1; d <= n; d++) {
            long day = first + d - 1;
            int i = lead + d - 1, x = bx + g.gx0 + (i % 7) * g.cell, y = by + g.gy0 + (i / 7) * g.cell;
            int wd = cal_weekday(day), weekend = wd == 0 || wd == 6;
            char hol[512];
            int holiday = cal_holiday(Y.year, m, d, hol, sizeof hol) != NULL;
            const signed char *mk = Y.mark[day - y0];
            int in = sx_pt(a, 1.5);
            if (day == today)
                sx_rrect(c, &t->accent, x + in, y + in, g.cell - 2 * in, g.cell - 2 * in, rad);
            else if (mk[0] >= 0 && mk[0] < Y.n) {      /* a date: its list's colour */
                XftColor *tc = &tinted[0];
                sx_color_mix(a, &t->bg, &Y.col[mk[0]], 40, tc);
                sx_rrect(c, tc, x + in, y + in, g.cell - 2 * in, g.cell - 2 * in, rad);
            } else if (holiday)
                sx_rrect(c, &wk, x + in, y + in, g.cell - 2 * in, g.cell - 2 * in, rad);
            long lo = Y.grid->drag_from < Y.grid->drag_to ? Y.grid->drag_from : Y.grid->drag_to,
                 hi = Y.grid->drag_from < Y.grid->drag_to ? Y.grid->drag_to : Y.grid->drag_from;
            if (Y.grid->drag_from != LONG_MIN && Y.grid->drag_to != Y.grid->drag_from && day >= lo && day <= hi) {
                XftColor sel;                            /* being dragged over: the days it will span */
                sx_color_mix(a, &t->bg, &t->focus, 45, &sel);
                sx_rrect(c, &sel, x + in, y + in, g.cell - 2 * in, g.cell - 2 * in, rad);
            }
            if (day == Y.pick) {                         /* the picked day: framed */
                int fw = sx_pt(a, 1.5) > 1 ? sx_pt(a, 1.5) : 1;
                sx_rrect(c, &t->focus, x, y, g.cell, fw, 0);
                sx_rrect(c, &t->focus, x, y + g.cell - fw, g.cell, fw, 0);
                sx_rrect(c, &t->focus, x, y, fw, g.cell, 0);
                sx_rrect(c, &t->focus, x + g.cell - fw, y, fw, g.cell, 0);
            }
            char numtxt[12];
            snprintf(numtxt, sizeof numtxt, "%d", d);
            const XftColor *ink = day == today ? &t->accent_text : weekend || holiday ? &t->accent : &t->fg;
            sx_text(c, num_font, ink, x + (g.cell - sx_text_width(a, num_font, numtxt)) / 2,
                    y + (g.cell - sx_font_height(num_font)) / 2 - (g.cell > sx_pt(a, 15) ? sx_pt(a, 1.5) : 0), numtxt);
            /* dots under the number: a holiday (accent), further lists (their colours) */
            int dots = 0;
            double dr = g.cell >= sx_pt(a, 18) ? sx_pt(a, 1.5) : sx_pt(a, 1.125), dy = y + g.cell - sx_pt(a, 3.75);
            const XftColor *dc[MAX_MARK + 1];
            if (holiday)
                dc[dots++] = day == today ? &t->accent_text : &t->accent;
            for (int k = 1; k < MAX_MARK; k++)
                if (mk[k] >= 0 && mk[k] < Y.n)
                    dc[dots++] = &Y.col[mk[k]];
            if (day == today && mk[0] >= 0 && mk[0] < Y.n)
                dc[dots++] = &Y.col[mk[0]];              /* today's own colour is the accent: its list a dot */
            for (int k = 0; k < dots; k++)
                sx_circle(c, dc[k], x + g.cell / 2.0 + (k - (dots - 1) / 2.0) * dr * 3, dy, dr);
        }
    }
    if (cal_holidays_on() && !cal_holidays_have(Y.year)) {
        char line[200];
        snprintf(line, sizeof line, _("No holidays for %d: slynxsys → slynxbar → Widgets → Clock → Fetch now"), Y.year);
        sx_text(c, small, &t->dim, w->x + g.gx0, w->y + w->h - sx_font_height(small), line);
    }
}

static void pick(long day);

static int tip_add(long day, long first, void *d);

typedef struct {
    char *s;
    size_t n, cap;
    int count;
} Tip;

static void tip_put(Tip *t, const char *line)
{
    size_t l = strlen(line);
    if (t->n + l + 2 > t->cap) {
        size_t c = t->cap ? t->cap * 2 : 512;
        while (c < t->n + l + 2)
            c *= 2;
        char *m = realloc(t->s, c);
        if (!m)
            return;
        t->s = m, t->cap = c;
    }
    if (t->n)
        t->s[t->n++] = '\n';
    memcpy(t->s + t->n, line, l + 1);
    t->n += l;
}

/* "14:00–15:00", "2:00–3:30 PM", "11:00 AM–1:00 PM" */
static void span_text(const CalEvent *e, char *out, size_t n)
{
    char from[16], to[16];
    cal_time_text(e->smin, from, sizeof from);
    cal_time_text(e->emin % 1440, to, sizeof to);
    if (sx_hours12() && e->smin / 720 == e->emin % 1440 / 720)
        from[strcspn(from, " ")] = 0;       /* PM once is enough */
    snprintf(out, n, "%s–%s", from, to);
}

/* one date as a line: "14:00–15:00 Dentist", "20:00 Cinema" (no end), "Anna (36)" */
static void date_line(const CalEvent *e, long day, long first, char *out, size_t n)
{
    char when[48] = "", title[300];
    if (e->count_years) {
        int y0, m0, d0, y, m, d;
        cal_ymd(e->start, &y0, &m0, &d0);
        cal_ymd(first, &y, &m, &d);
        snprintf(title, sizeof title, "%s (%d)", e->title, y - y0);
    } else
        snprintf(title, sizeof title, "%s", *e->title ? e->title : _("(no title)"));
    if (!e->allday) {
        long last = first + (e->end - e->start);
        char from[16], to[16];
        cal_time_text(e->smin, from, sizeof from);
        cal_time_text(e->emin % 1440, to, sizeof to);
        if (day == first && day == last && e->emin == e->smin)
            snprintf(when, sizeof when, "%s ", from);
        else if (day == first && day == last) {
            span_text(e, when, sizeof when - 1);
            strcat(when, " ");
        } else if (day == first)
            snprintf(when, sizeof when, "%s → ", from);
        else if (day == last)
            snprintf(when, sizeof when, "→ %s ", to);
    }
    snprintf(out, n, "%s%s", when, title);
}

typedef struct {
    Tip *t;
    int list, ev;
} TipCtx;

static int tip_add(long day, long first, void *d)
{
    TipCtx *x = d;
    char line[400];
    date_line(&Y.L[x->list].ev[x->ev], day, first, line, sizeof line);
    tip_put(x->t, line);
    x->t->count++;
    return 1;
}

/* the button held (the window gives a held press's moves here, not to motion): the days it spans */
static void grid_drag(SxWidget *w, int x, int y)
{
    if (Y.grid->drag_from == LONG_MIN)
        return;
    long day = day_at(w, x, y, NULL, NULL);
    if (day != LONG_MIN && day != Y.grid->drag_to) {
        Y.grid->drag_to = day;
        sx_tip_hide();
        sx_widget_redraw(w);
    }
}

static void grid_motion(SxWidget *w, int x, int y)
{
    static long at = LONG_MIN;
    int cx = 0, cy = 0;
    long day = day_at(w, x, y, &cx, &cy);
    if (day == at)
        return;
    if (at != LONG_MIN)
        sx_tip_hide();
    at = LONG_MIN;
    if (day == LONG_MIN)
        return;
    int yy, mm, dd;
    cal_ymd(day, &yy, &mm, &dd);
    Tip t = { 0 };
    char hol[512];
    if (cal_holiday(yy, mm, dd, hol, sizeof hol))
        tip_put(&t, hol);
    for (int i = 0; i < Y.n; i++) {
        if (Y.L[i].hidden)
            continue;
        for (int k = 0; k < Y.L[i].n && t.count < 12; k++) {
            TipCtx ctx = { &t, i, k };
            cal_event_days(&Y.L[i].ev[k], day, day, tip_add, &ctx);
        }
    }
    if (t.s) {
        Geo g;
        geo(w, &g);
        sx_tip(w, w->x + cx, w->y + cy, g.cell, g.cell, t.s);
        at = day;
    }
    free(t.s);
}

static long now_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000L + tv.tv_usec / 1000;
}

static void add_date(long day);
static void add_span(long first, long last);

static int shift_held(void)
{
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    XQueryPointer(Y.a->dpy, Y.a->root, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    return (mask & ShiftMask) != 0;
}

static void grid_press(SxWidget *w, int x, int y, int button)
{
    if (button != Button1)
        return;
    long day = day_at(w, x, y, NULL, NULL);
    if (day == LONG_MIN)
        return;
    if (shift_held() && Y.pick != day) {        /* Shift+click: from the picked day to this one */
        long from = Y.pick;
        pick(day);
        add_span(from < day ? from : day, from < day ? day : from);
        return;
    }
    Y.grid->drag_from = Y.grid->drag_to = day;
    long t = now_ms();
    int twice = day == Y.grid->last_day && t - Y.grid->last_click < 400;
    Y.grid->last_click = twice ? 0 : t, Y.grid->last_day = day;
    pick(day);
    if (twice)
        add_date(day);
}

static void grid_release(SxWidget *w, int x, int y, int inside)
{
    long from = Y.grid->drag_from, to = Y.grid->drag_to;
    long there = inside ? day_at(w, x, y, NULL, NULL) : LONG_MIN;
    if (from != LONG_MIN && there != LONG_MIN)
        to = there;                             /* where it was let go (a quick drag moves once) */
    Y.grid->drag_from = Y.grid->drag_to = LONG_MIN;
    if (from == LONG_MIN || from == to)
        return;                                 /* a click: as before */
    sx_widget_redraw(w);
    Y.grid->last_click = 0;
    pick(to);
    add_span(from < to ? from : to, from < to ? to : from);
}

static void set_year(int year);

static int grid_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) w, (void) x, (void) y;
    set_year(Y.year + dir);
    return 1;
}

static const SxClass GRID = { .name = "cal-year", .paint = grid_paint, .press = grid_press,
                              .release = grid_release, .drag = grid_drag, .motion = grid_motion,
                              .scroll = grid_scroll };

/* ---- the right: the picked day ---- */
typedef struct {
    int list, ev;
} DayCtx;

static int day_hit(long day, long first, void *d)
{
    (void) day;
    DayCtx *x = d;
    Hit *m = realloc(Y.hits, sizeof *m * (size_t) (Y.n_hits + 1));
    if (!m)
        return 1;
    Y.hits = m;
    Y.hits[Y.n_hits++] = (Hit) { x->list, x->ev, first };
    return 1;
}

static int hit_order(const void *x, const void *y)  /* whole days first, then by time */
{
    const Hit *a = x, *b = y;
    const CalEvent *ea = &Y.L[a->list].ev[a->ev], *eb = &Y.L[b->list].ev[b->ev];
    int ka = ea->allday ? -1 : ea->smin, kb = eb->allday ? -1 : eb->smin;
    return ka != kb ? ka - kb : strcasecmp(ea->title, eb->title);
}

static void day_show(void)
{
    if (!Y.day_list)
        return;
    int y, m, d;
    cal_ymd(Y.pick, &y, &m, &d);
    struct tm tm = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d, .tm_hour = 12 };
    mktime(&tm);
    char head[128];
    strftime(head, sizeof head, "%A %-d %B %Y", &tm);
    sx_label_set(Y.day_title, head);
    char hol[512];
    sx_para_set(Y.day_hol, cal_holiday(y, m, d, hol, sizeof hol) ? hol : "");
    free(Y.hits);
    Y.hits = NULL, Y.n_hits = 0;
    for (int i = 0; i < Y.n; i++) {
        if (Y.L[i].hidden)
            continue;
        for (int k = 0; k < Y.L[i].n; k++) {
            DayCtx ctx = { i, k };
            cal_event_days(&Y.L[i].ev[k], Y.pick, Y.pick, day_hit, &ctx);
        }
    }
    if (Y.n_hits > 1)
        qsort(Y.hits, (size_t) Y.n_hits, sizeof *Y.hits, hit_order);
    char **rows = calloc((size_t) Y.n_hits + 1, sizeof *rows);
    for (int i = 0; rows && i < Y.n_hits; i++) {
        const CalEvent *e = &Y.L[Y.hits[i].list].ev[Y.hits[i].ev];
        char line[400], full[600];
        date_line(e, Y.pick, Y.hits[i].first, line, sizeof line);
        snprintf(full, sizeof full, "%s\t%s", line, Y.L[Y.hits[i].list].name);
        rows[i] = strdup(full);
    }
    sx_list_set_items(Y.day_list, (const char *const *) rows, Y.n_hits, Y.n_hits ? 0 : -1);
    for (int i = 0; rows && i < Y.n_hits; i++)
        free(rows[i]);
    free(rows);
    sx_widget_disable(Y.b_edit, Y.n_hits == 0);
    sx_widget_disable(Y.b_del, Y.n_hits == 0);
    sx_window_relayout(Y.win);
}

static void pick(long day)
{
    int y, m, d;
    cal_ymd(day, &y, &m, &d);
    Y.pick = day;
    if (y != Y.year)
        set_year(y);
    sx_widget_redraw(&Y.grid->base);
    day_show();
}

static void set_year(int year)
{
    if (year < 1 || year > 9999)
        return;
    Y.year = year;
    char t[16];
    snprintf(t, sizeof t, "%d", year);
    sx_label_set(Y.title, t);
    int y, m, d;                            /* the picked day comes along: the same date that year */
    cal_ymd(Y.pick, &y, &m, &d);
    if (y != year) {
        if (d > cal_days_in(year, m))
            d = cal_days_in(year, m);
        Y.pick = cal_day(year, m, d);
    }
    marks_make();
    sx_widget_redraw(&Y.grid->base);
    day_show();
    sx_window_relayout(Y.win);
}

/* ---- adding, editing, deleting ---- */
static void new_list_then_add(int button, const char *text, void *d);

static void add_date(long day)
{
    if (!Y.n) {                             /* no list yet: one first */
        const char *b[] = { _("Cancel"), _("Make it") };
        sx_ask_text(Y.a, Y.win, _("A new list"), _("Your dates go into a list (Birthdays, Work …). Its name:"),
                    _("Dates"), -1, b, 2, new_list_then_add, (void *) (intptr_t) 1);
        return;
    }
    int list = 0;                           /* the first one shown (one of yours, not the contact book's) */
    while (list < Y.n && (Y.L[list].hidden || Y.L[list].readonly))
        list++;
    if (list == Y.n)                        /* every one of yours hidden: the first of yours */
        for (list = 0; list < Y.n && Y.L[list].readonly; list++)
            ;
    if (list == Y.n) {                      /* only the contact book's: a list of your own first */
        const char *b[] = { _("Cancel"), _("Make it") };
        sx_ask_text(Y.a, Y.win, _("A new list"), _("Your dates go into a list (Birthdays, Work …). Its name:"),
                    _("Dates"), -1, b, 2, new_list_then_add, (void *) (intptr_t) 1);
        return;
    }
    edit_open(Y.a, Y.win, list, NULL, day);
}

/* a new date over several days (dragged, or Shift+click): as add_date, its last day filled in */
static void add_span(long first, long last)
{
    if (!Y.n) {
        add_date(first);
        return;
    }
    int list = 0;
    while (list < Y.n && (Y.L[list].hidden || Y.L[list].readonly))
        list++;
    if (list == Y.n)
        for (list = 0; list < Y.n && Y.L[list].readonly; list++)
            ;
    if (list == Y.n) {
        add_date(first);
        return;
    }
    edit_open_span(Y.a, Y.win, list, first, last);
}

static void on_add(SxWidget *w, void *d)
{
    (void) w, (void) d;
    add_date(Y.pick);
}

static void edit_row(int row)
{
    if (row < 0 || row >= Y.n_hits)
        return;
    Hit h = Y.hits[row];
    CalKey key = cal_key(h.list, &Y.L[h.list].ev[h.ev]);
    edit_open(Y.a, Y.win, h.list, &key, Y.pick);
}

static void on_edit(SxWidget *w, void *d)
{
    (void) w, (void) d;
    edit_row(sx_list_get(Y.day_list));
}

static void on_row_activate(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    edit_row(row);
}

static CalKey DEL_KEY;
static long DEL_DAY;

static void delete_answer(int button, void *d)
{
    (void) d;
    int list, k = cal_find(&DEL_KEY, &list);
    if (k < 0 || button <= 0)
        return;
    CalList *l = &Y.L[list];
    CalEvent *e = &l->ev[k];
    int repeats = e->freq && !e->odd;
    if (repeats && button == 2) {           /* this day only: left out from now on */
        ics_leave_day(e, DEL_DAY);
    } else {                                /* all of it */
        ics_remove(l, k);
    }
    int err = cal_save(l);
    if (err) {
        char t[300];
        snprintf(t, sizeof t, _("Couldn't save “%s”: %s"), l->name, cal_why(err));
        reload();
        cal_say(t);
        return;
    }
    reload();
}

static void on_delete(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int row = sx_list_get(Y.day_list);
    if (row < 0 || row >= Y.n_hits)
        return;
    if (Y.L[Y.hits[row].list].readonly) {
        cal_say(_("Birthdays from the contact book: change them in slynxmail → Contacts."));
        return;
    }
    const CalEvent *e = &Y.L[Y.hits[row].list].ev[Y.hits[row].ev];
    DEL_KEY = cal_key(Y.hits[row].list, e);
    DEL_DAY = Y.hits[row].first;
    char q[600];
    if (e->freq && !e->odd) {
        snprintf(q, sizeof q, _("“%s” repeats. Delete it on this day only, or all of it?"), e->title);
        const char *b[] = { _("Cancel"), _("All of it"), _("This day") };   /* Enter: the smaller one */
        sx_ask(Y.a, Y.win, _("Delete"), q, b, 3, delete_answer, NULL);
    } else {
        snprintf(q, sizeof q, _("Delete “%s”?"), e->title);
        const char *b[] = { _("Cancel"), _("Delete") };
        sx_ask(Y.a, Y.win, _("Delete"), q, b, 2, delete_answer, NULL);
        /* button 1 here: "all of it" (it doesn't repeat) */
    }
}

static void row_menu_pick(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    if ((intptr_t) d == 1)
        on_edit(NULL, NULL);
    else
        on_delete(NULL, NULL);
}

static void menu_free(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void on_row_menu(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (row < 0)
        return;
    sx_list_set(Y.day_list, row);
    SxMenu *m = sx_menu_new(Y.a);
    sx_menu_add(m, _("Edit…"), row_menu_pick, (void *) 1);
    sx_menu_add(m, _("Delete…"), row_menu_pick, (void *) 2);
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- lists: new, rename, colour, export, delete, import ---- */
static void say_err(const char *what, int err)
{
    char t[400];
    snprintf(t, sizeof t, "%s: %s", what, cal_why(err));
    cal_say(t);
}

static int make_list(const char *name)      /* its index after reloading, -1 not made */
{
    char path[1024], col[8];
    cal_next_colour(Y.n, col);
    int err = cal_new_list(name, col, path, sizeof path);
    if (err) {
        say_err(_("Couldn't make the list"), err);
        return -1;
    }
    reload();
    for (int i = 0; i < Y.n; i++)
        if (!strcmp(Y.L[i].path, path))
            return i;
    return -1;
}

static void new_list_then_add(int button, const char *text, void *d)
{
    if (button != 1 || !text || !*sx_trim((char *) text))
        return;
    int li = make_list(text);
    if (li >= 0 && d)
        edit_open(Y.a, Y.win, li, NULL, Y.pick);
}

static void on_new_list(SxWidget *w, void *d)
{
    (void) w, (void) d;
    const char *b[] = { _("Cancel"), _("Make it") };
    sx_ask_text(Y.a, Y.win, _("A new list"), _("Its name (Birthdays, Friends, Work …):"), "", -1, b, 2,
                new_list_then_add, NULL);
}

static void rename_answer(int button, const char *text, void *d)
{
    (void) d;
    int li = Y.menu_list;
    if (button != 1 || li < 0 || li >= Y.n || !text || !*text)
        return;
    snprintf(Y.L[li].name, sizeof Y.L[li].name, "%s", text);
    int err = cal_save(&Y.L[li]);
    reload();
    if (err)
        say_err(_("Couldn't save the list"), err);
}

static void colour_picked(const char *hex, void *d)
{
    (void) d;
    int li = Y.menu_list;
    if (!hex || li < 0 || li >= Y.n)
        return;
    snprintf(Y.L[li].colour, sizeof Y.L[li].colour, "%.7s", hex);
    if (Y.L[li].readonly) {                 /* the contact book's: its colour is slynxcal's setting */
        sx_setting_put("cal", "contacts-colour", Y.L[li].colour);
        sx_settings_save(Y.a, "cal");
        reload();
        return;
    }
    int err = cal_save(&Y.L[li]);
    reload();
    if (err)
        say_err(_("Couldn't save the list"), err);
}

/* the contact book's dates: one reminder for all, slynxcal's setting; the dates themselves stay the contacts' */
static void remind_answer(int button, const char *text, int ticked, void *d)
{
    (void) d;
    if (button != 1)
        return;
    int v = text ? atoi(text) : 0;
    char t[16];
    snprintf(t, sizeof t, "%d", !ticked ? -1 : v < 0 ? 0 : v > 365 ? 365 : v);
    sx_setting_put("cal", "contacts-remind", t);
    sx_settings_save(Y.a, "cal");
    reload();
}

static void export_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) d;
    Y.picking = 0;
    int li = Y.menu_list;
    char p[1024];
    snprintf(p, sizeof p, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*p || li < 0 || li >= Y.n)
        return;
    CalList copy = Y.L[li];                 /* the same dates, another file */
    copy.readonly = 0;                      /* the contact book's birthdays may go out as .ics too */
    copy.stamp[0] = 0;                      /* (millerSX asked when there's one of that name) */
    if ((size_t) snprintf(copy.path, sizeof copy.path, "%s", p) >= sizeof copy.path)
        return;
    int err = cal_save(&copy);
    char t[1200];
    if (err)
        snprintf(t, sizeof t, _("Couldn't export to %s: %s"), p, strerror(err));
    else
        snprintf(t, sizeof t, _("Exported: %s"), p);
    cal_say(t);
}

static void delete_list_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    int li = Y.menu_list;
    if (button != 1 || li < 0 || li >= Y.n)
        return;
    if (sx_trash(Y.L[li].path) != 0) {      /* into the Trash: it can come back */
        say_err(_("Couldn't move the list to the Trash"), errno ? errno : EIO);
        return;
    }
    char t[300];
    snprintf(t, sizeof t, _("“%s” is in the Trash."), Y.L[li].name);
    reload();
    cal_say(t);
}

/* ---- a list's window: every date in it, sorted by its first day; a search on top; Add…, Edit…,
 * Delete under it (the date window does the adding and editing). One at a time; it follows every
 * save. ---- */
static struct {
    SxWindow *win;
    char path[1024];                        /* which list: its file (indices change on reload) */
    SxWidget *search, *rows, *b_add, *b_edit, *b_del, *count;
    CalKey *key;                            /* each row's date */
    int n;
} LW;

static int listwin_list(void)               /* its index now, -1 gone */
{
    for (int i = 0; LW.win && i < Y.n; i++)
        if (!strcmp(Y.L[i].path, LW.path))
            return i;
    return -1;
}

static int by_start(const void *x, const void *y)
{
    const CalEvent *a = *(CalEvent *const *) x, *b = *(CalEvent *const *) y;
    if (a->start != b->start)
        return a->start < b->start ? -1 : 1;
    return a->allday != b->allday ? (a->allday ? -1 : 1) : a->smin - b->smin;
}

static void day_short(long day, char *out, size_t n)
{
    int y, m, d;
    cal_ymd(day, &y, &m, &d);
    struct tm tm = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d, .tm_hour = 12 };
    mktime(&tm);
    strftime(out, n, "%a %-d %b %Y", &tm);
}

static void listwin_fill(void)
{
    if (!LW.win)
        return;
    int li = listwin_list();
    if (li < 0) {                           /* the list went (deleted): its window too */
        sx_window_close(LW.win);
        return;
    }
    CalList *l = &Y.L[li];
    sx_set_title(Y.a, LW.win->win, l->name);     /* renamed meanwhile: its new name */
    const char *q = sx_entry_get(LW.search);
    CalEvent **ev = calloc((size_t) l->n + 1, sizeof *ev);
    int n = 0;
    for (int k = 0; ev && k < l->n; k++)
        if (!*q || sx_fold_contains(l->ev[k].title, q) || (l->ev[k].note && sx_fold_contains(l->ev[k].note, q)) ||
            (l->ev[k].cat && sx_fold_contains(l->ev[k].cat, q)))
            ev[n++] = &l->ev[k];
    qsort(ev, (size_t) n, sizeof *ev, by_start);
    free(LW.key);
    LW.key = calloc((size_t) n + 1, sizeof *LW.key);
    char **rows = calloc((size_t) n + 1, sizeof *rows);
    static const char *const REP[] = { "", N_("every day"), N_("every week"), N_("every month"), N_("every year") };
    static const char *const REPS[] = { "", N_("every %d days"), N_("every %d weeks"), N_("every %d months"), N_("every %d years") };
    for (int i = 0; rows && LW.key && i < n; i++) {
        const CalEvent *e = ev[i];
        char when[160], a[64], b[64], times[48] = "", from[16];
        cal_time_text(e->smin, from, sizeof from);
        day_short(e->start, a, sizeof a);
        if (e->end > e->start) {
            day_short(e->end, b, sizeof b);
            snprintf(when, sizeof when, "%s – %s", a, b);
        } else
            snprintf(when, sizeof when, "%s", a);
        if (!e->allday && e->end == e->start && e->emin == e->smin)     /* no end */
            snprintf(times, sizeof times, "  %s", from);
        else if (!e->allday) {
            strcpy(times, "  ");
            span_text(e, times + 2, sizeof times - 2);
        }
        char line[800], rep[80] = "";
        int often = e->freq > 0 && e->freq <= REP_YEARLY;
        if (often && e->interval > 1)
            snprintf(rep, sizeof rep, _(REPS[e->freq]), e->interval);
        else if (often)
            snprintf(rep, sizeof rep, "%s", _(REP[e->freq]));
        snprintf(line, sizeof line, "%s%s\t%s%s%.200s%s%s", when, times, *e->title ? e->title : _("(no title)"),
                 e->cat ? "  · " : "", e->cat ? e->cat : "", often ? "  · " : "", rep);
        rows[i] = strdup(line);
        LW.key[i] = cal_key(li, e);
    }
    LW.n = n;
    int keep = sx_list_get(LW.rows);
    sx_list_set_items(LW.rows, (const char *const *) rows, n, n ? (keep >= 0 && keep < n ? keep : 0) : -1);
    for (int i = 0; rows && i < n; i++)
        free(rows[i]);
    free(rows);
    free(ev);
    char c[120];
    snprintf(c, sizeof c, ngettext("%d date", "%d dates", (unsigned long) l->n), l->n);
    sx_label_set(LW.count, c);
    sx_widget_disable(LW.b_edit, n == 0);
    sx_widget_disable(LW.b_del, n == 0);
    sx_window_relayout(LW.win);
}

static void lw_search(SxWidget *w, void *d)
{
    (void) w, (void) d;
    listwin_fill();
}

static void lw_add(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int li = listwin_list();
    if (li >= 0)
        edit_open(Y.a, LW.win, li, NULL, Y.pick);
}

static void lw_edit_row(int row)
{
    int li = listwin_list();
    if (li >= 0 && row >= 0 && row < LW.n)
        edit_open(Y.a, LW.win, li, &LW.key[row], 0);
}

static void lw_edit(SxWidget *w, void *d)
{
    (void) w, (void) d;
    lw_edit_row(sx_list_get(LW.rows));
}

static void lw_activate(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    lw_edit_row(row);
}

static void lw_delete(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int row = sx_list_get(LW.rows), li, k;
    if (row < 0 || row >= LW.n || (k = cal_find(&LW.key[row], &li)) < 0)
        return;
    if (Y.L[li].readonly) {
        cal_say(_("Birthdays from the contact book: change them in slynxmail → Contacts."));
        return;
    }
    const CalEvent *e = &Y.L[li].ev[k];
    DEL_KEY = cal_key(li, e);
    DEL_DAY = e->start;
    char q[600];                            /* here: the whole date, every time it repeats too */
    snprintf(q, sizeof q, e->freq && !e->odd ? _("Delete “%s”, every time it repeats?") : _("Delete “%s”?"),
             *e->title ? e->title : _("(no title)"));
    const char *b[] = { _("Cancel"), _("Delete") };
    sx_ask(Y.a, LW.win, _("Delete"), q, b, 2, delete_answer, NULL);
}

static void lw_layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    if (!LW.b_del)
        return;                                 /* sx_window_new lays out before its widgets are made */
    int pad = sx_pt(a, 9), ch = sx_control_height(a), x = pad, y = pad, wi = w->w - 2 * pad;
    sx_widget_place(LW.search, x, y, wi, ch);
    y += ch + pad / 2;
    int by = w->h - pad - ch;
    sx_widget_place(LW.rows, x, y, wi, by - pad / 2 - y);
    int cw, chh;
    sx_widget_size(LW.count, &cw, &chh);
    sx_widget_place(LW.count, x, by + (ch - chh) / 2, cw, chh);
    int bw[3], bx = x + wi;
    SxWidget *btn[3] = { LW.b_del, LW.b_edit, LW.b_add };
    for (int i = 0; i < 3; i++) {
        int bh;
        sx_widget_size(btn[i], &bw[i], &bh);
        bx -= bw[i];
        sx_widget_place(btn[i], bx, by, bw[i], ch);
        bx -= pad / 2;
    }
}

static void lw_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void lw_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    LW.win = NULL;
    LW.search = LW.rows = LW.b_add = LW.b_edit = LW.b_del = LW.count = NULL;   /* gone with it */
    free(LW.key);
    LW.key = NULL, LW.n = 0;
}

static void listwin_open(int li)
{
    if (li < 0 || li >= Y.n)
        return;
    if (LW.win && !strcmp(LW.path, Y.L[li].path)) {
        sx_window_present(LW.win);
        return;
    }
    if (LW.win)
        sx_window_close(LW.win);            /* one at a time: the other list's goes */
    SxApp *a = Y.a;
    LW.search = LW.rows = LW.b_add = LW.b_edit = LW.b_del = LW.count = NULL;
    LW.win = sx_window_new(a, Y.L[li].name, 480, 390, 315, 225, lw_paint,
                           lw_layout, NULL);
    if (!LW.win)
        return;
    snprintf(LW.path, sizeof LW.path, "%s", Y.L[li].path);
    LW.win->on_destroy = lw_gone;
    LW.search = sx_entry_new(LW.win, "", _("Search its dates"));
    sx_entry_search(LW.search, 1);
    sx_entry_live(LW.search, 1);
    sx_widget_on_change(LW.search, lw_search, NULL);
    LW.rows = sx_list_new(LW.win, NULL, 0, -1);
    sx_list_on_activate(LW.rows, lw_activate, NULL);
    LW.count = sx_label_new(LW.win, "", SX_LABEL_DIM);
    LW.b_add = sx_button_new(LW.win, _("Add…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(LW.b_add, lw_add, NULL);
    LW.b_edit = sx_button_new(LW.win, _("Edit…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(LW.b_edit, lw_edit, NULL);
    LW.b_del = sx_button_new(LW.win, _("Delete"), SX_BUTTON_DANGER);
    sx_widget_on_change(LW.b_del, lw_delete, NULL);
    sx_window_relayout(LW.win);
    listwin_fill();
    sx_window_focus(LW.win, LW.search);
}

static void list_menu_pick(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    int li = Y.menu_list, what = (int) (intptr_t) d;
    if (li < 0 || li >= Y.n)
        return;
    if (what == 5) {
        listwin_open(li);
    } else if (what == 1) {
        const char *b[] = { _("Cancel"), _("Rename") };
        sx_ask_text(Y.a, Y.win, _("Rename"), _("The list's new name:"), Y.L[li].name, -1, b, 2, rename_answer, NULL);
    } else if (what == 2) {
        int x, y, wx, wy;
        unsigned mask;
        Window r, ch;
        XQueryPointer(Y.a->dpy, Y.a->root, &r, &ch, &x, &y, &wx, &wy, &mask);
        sx_color_pick(Y.a, x, y, Y.L[li].colour, colour_picked, NULL);
    } else if (what == 6) {
        int v = sx_setting_int("cal", "contacts-remind", -1, -1, 365);
        char t[16];
        snprintf(t, sizeof t, "%d", v < 0 ? 10 : v);
        const char *b[] = { _("Cancel"), _("Save") };
        SxAskOpts o = { .value = t, .select_to = -1, .tick = _("Remind of all birthdays & anniversaries"), .ticked = 1 };     /* a number typed & the tick forgotten would do nothing */
        sx_ask_full(Y.a, Y.win, _("Reminder"), _("Days before (& on the day itself):"), b, 2, &o, remind_answer, NULL);
    } else if (what == 3 && !Y.picking) {
        char name[200], dir[1024];
        snprintf(name, sizeof name, "%s.ics", Y.L[li].name);
        for (char *c = name; *c; c++)
            if (*c == '/')
                *c = '_';
        const char *h = getenv("HOME");
        snprintf(dir, sizeof dir, "%s", h ? h : "/");
        char *argv[] = { "millersx", "--choose", "save", name, dir, NULL };
        if (sx_run_async(Y.a, argv, NULL, NULL, SX_RUN_QUIET, export_chosen, NULL) >= 0)
            Y.picking = 1;
    } else if (what == 4) {
        char q[600];
        snprintf(q, sizeof q, ngettext("Move the list “%s” and its %d date to the Trash?",
                                       "Move the list “%s” and its %d dates to the Trash?", (unsigned long) Y.L[li].n),
                 Y.L[li].name, Y.L[li].n);
        const char *b[] = { _("Cancel"), _("Delete") };
        SxAskOpts o = { .danger = 1 };
        sx_ask_full(Y.a, Y.win, _("Delete the list"), q, b, 2, &o, delete_list_answer, NULL);
    }
}

static void list_menu(int li)
{
    Y.menu_list = li;
    SxMenu *m = sx_menu_new(Y.a);
    sx_menu_add(m, _("Open…"), list_menu_pick, (void *) 5);
    if (!Y.L[li].readonly)                  /* the contact book's: renamed or deleted in slynxmail only */
        sx_menu_add(m, _("Rename…"), list_menu_pick, (void *) 1);
    sx_menu_add(m, _("Colour…"), list_menu_pick, (void *) 2);
    if (Y.L[li].readonly)
        sx_menu_add(m, _("Reminder…"), list_menu_pick, (void *) 6);
    sx_menu_add(m, _("Export…"), list_menu_pick, (void *) 3);
    if (!Y.L[li].readonly) {
        sx_menu_add_separator(m);
        sx_menu_add(m, _("Delete…"), list_menu_pick, (void *) 4);
        sx_menu_icon(m, "edit-delete");
    }
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* import: a file's dates become a new list (named as inside it, else as the file) */
static char IMPORT_PATH[1024];

static void import_answer(int button, void *d)
{
    (void) d;
    if (button != 1)
        return;
    struct stat st;
    FILE *f = fopen(IMPORT_PATH, "re");
    if (!f || fstat(fileno(f), &st) != 0 || st.st_size > (64 << 20)) {
        if (f)
            fclose(f);
        say_err(_("Couldn't read the file"), errno ? errno : EIO);
        return;
    }
    char *text = malloc((size_t) st.st_size + 1);
    size_t n = text ? fread(text, 1, (size_t) st.st_size, f) : 0;
    fclose(f);
    if (!text)
        return;
    if (n < (size_t) st.st_size) {          /* half a file: not imported as if it were all */
        free(text);
        say_err(_("Couldn't read the file"), EIO);
        return;
    }
    text[n] = 0;
    CalList in = { 0 };
    ics_read(text, &in);
    free(text);
    if (!*in.name) {
        const char *b = strrchr(IMPORT_PATH, '/');
        b = b ? b + 1 : IMPORT_PATH;
        size_t l = strlen(b);
        if (l > 4 && !strcasecmp(b + l - 4, ".ics"))
            l -= 4;
        snprintf(in.name, sizeof in.name, "%.*s", (int) (l < 127 ? l : 127), b);
    }
    int li = make_list(in.name);
    if (li < 0) {
        for (int k = 0; k < in.n; k++)  /* (not cal_free: the list itself lies on the stack) */
            cal_event_free(&in.ev[k]);
        free(in.ev);
        free(in.head);
        return;
    }
    CalList *l = &Y.L[li];                  /* the new, empty list gets the file's dates */
    char keep_path[1024], keep_name[128], keep_col[8];
    snprintf(keep_path, sizeof keep_path, "%s", l->path);
    snprintf(keep_name, sizeof keep_name, "%s", l->name);
    snprintf(keep_col, sizeof keep_col, "%s", *in.colour ? in.colour : l->colour);
    free(l->ev);
    free(l->head);
    memcpy(in.stamp, l->stamp, sizeof in.stamp);
    *l = in;
    snprintf(l->path, sizeof l->path, "%s", keep_path);
    snprintf(l->name, sizeof l->name, "%s", keep_name);
    snprintf(l->colour, sizeof l->colour, "%s", keep_col);
    int err = cal_save(l);
    char t[400];
    if (err)
        snprintf(t, sizeof t, _("Couldn't save “%s”: %s"), keep_name, cal_why(err));
    else
        snprintf(t, sizeof t, ngettext("“%s”: %d date imported.", "“%s”: %d dates imported.", (unsigned long) in.n),
                 keep_name, in.n);
    reload();
    cal_say(t);
}

static void import_ask(const char *path)
{
    snprintf(IMPORT_PATH, sizeof IMPORT_PATH, "%s", path);
    FILE *f = fopen(path, "re");
    if (!f) {
        say_err(_("Couldn't read the file"), errno);
        return;
    }
    static char head[65536];
    size_t n = fread(head, 1, sizeof head - 1, f);
    fclose(f);
    head[n] = 0;
    int count = 0;
    for (const char *p = head; (p = strstr(p, "BEGIN:VEVENT")); p += 12)
        count++;
    const char *b = strrchr(path, '/');
    char q[1400];
    if (!count && !strstr(head, "BEGIN:VCALENDAR")) {
        snprintf(q, sizeof q, _("“%s” isn't a calendar file."), b ? b + 1 : path);
        cal_say(q);
        return;
    }
    snprintf(q, sizeof q, _("Import the dates of “%s” as a new list?"), b ? b + 1 : path);
    const char *bt[] = { _("Cancel"), _("Import") };
    sx_ask(Y.a, Y.win, _("Import"), q, bt, 2, import_answer, NULL);
}

static void import_chosen(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code, (void) d;
    Y.picking = 0;
    char p[1024];
    snprintf(p, sizeof p, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (*p)
        import_ask(p);
}

static void on_import(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (Y.picking)
        return;
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (h ? h : "/"), NULL };
    if (sx_run_async(Y.a, argv, NULL, NULL, SX_RUN_QUIET, import_chosen, NULL) >= 0)
        Y.picking = 1;
}

/* ---- the window ---- */
static void on_prev(SxWidget *w, void *d) { (void) w, (void) d; set_year(Y.year - 1); }
static void on_next(SxWidget *w, void *d) { (void) w, (void) d; set_year(Y.year + 1); }
static void on_today(SxWidget *w, void *d) { (void) w, (void) d; pick(cal_today()); }

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    SxTheme *t = &w->app->theme;
    sx_fill(c, &t->bg, 0, 0, w->w, w->h);
    sx_fill(c, &t->sidebar, 0, 0, sx_pt(w->app, 165), w->h);
    XftColor r;
    sx_rule_color(w->app, &r);
    sx_fill(c, &r, w->w - sx_pt(w->app, 225), 0, 1, w->h);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 7.5), ch = sx_control_height(a), lw = sx_pt(a, 165), rw = sx_pt(a, 225), bw, bh;
    /* left: lists, then the two buttons under them */
    int y = pad, lh = (Y.n + 1) * lrow_h();
    sx_widget_place(&Y.lists->base, pad / 2, y, lw - pad, lh);
    y += lh + pad;
    sx_widget_place(Y.b_newlist, pad, y, lw - 2 * pad, ch);
    y += ch + pad / 2;
    sx_widget_place(Y.b_import, pad, y, lw - 2 * pad, ch);
    /* middle: ‹ 2027 › Today, the months */
    int mx = lw + pad, mw = w->w - lw - rw - 2 * pad;
    sx_widget_place(Y.b_prev, mx, pad, ch, ch);
    sx_widget_size(Y.title, &bw, &bh);
    sx_widget_place(Y.title, mx + ch + pad, pad + (ch - bh) / 2, bw, bh);
    int tx = mx + ch + pad + bw + pad;
    sx_widget_place(Y.b_next, tx, pad, ch, ch);
    sx_widget_size(Y.b_today, &bw, &bh);
    sx_widget_place(Y.b_today, tx + ch + pad, pad, bw, ch);
    int sh;
    sx_widget_size(Y.status, &bw, &sh);
    int gy = pad + ch + pad;
    sx_widget_place(&Y.grid->base, mx, gy, mw, w->h - gy - sh - pad);
    sx_widget_place(Y.status, mx, w->h - sh - pad / 2, mw, sh);
    /* right: the day */
    int rx = w->w - rw + pad, rwi = rw - 2 * pad;
    sx_widget_size(Y.day_title, &bw, &bh);
    sx_widget_place(Y.day_title, rx, pad + (ch - bh) / 2, rwi, bh);
    y = pad + ch + pad / 2;
    int hh = sx_para_height(Y.day_hol, rwi);
    sx_widget_place(Y.day_hol, rx, y, rwi, hh);
    y += hh + (hh ? pad / 2 : 0);
    int by = w->h - pad - ch;
    sx_widget_place(Y.day_list, rx, y, rwi, by - pad - y);
    SxWidget *btn[3] = { Y.b_add, Y.b_edit, Y.b_del };      /* side by side, each as wide as its text needs */
    int want[3], sum = 0, room = rwi - 2 * (pad / 2), bx = rx;
    for (int i = 0; i < 3; i++) {
        sx_widget_size(btn[i], &want[i], &bh);
        sum += want[i];
    }
    for (int i = 0; i < 3; i++) {
        int wi = i == 2 ? rx + rwi - bx : sum > room ? want[i] * room / sum : want[i] + (room - sum) / 3;
        sx_widget_place(btn[i], bx, by, wi, ch);
        bx += wi + pad / 2;
    }
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w, (void) d;
    if (state & (ControlMask | Mod1Mask))
        return 0;
    if (w->focus && w->focus == Y.day_list && (ks == XK_Up || ks == XK_Down || ks == XK_Return))
        return 0;                           /* the day's list: its own keys */
    switch (ks) {
    case XK_Left: pick(Y.pick - 1); return 1;
    case XK_Right: pick(Y.pick + 1); return 1;
    case XK_Up: pick(Y.pick - 7); return 1;
    case XK_Down: pick(Y.pick + 7); return 1;
    case XK_Page_Up: set_year(Y.year - 1); return 1;
    case XK_Page_Down: set_year(Y.year + 1); return 1;
    case XK_Home: pick(cal_today()); return 1;
    case XK_Return: case XK_KP_Enter: case XK_Insert: add_date(Y.pick); return 1;
    case XK_Delete: if (Y.n_hits) on_delete(NULL, NULL); return 1;
    case XK_Escape: return sx_esc_closes(Y.win, ks, 0, NULL);
    default: return 0;
    }
}

/* ---- one year window: a second slynxcal hands its wish over ---- */
static void asked(char *line)
{
    sx_window_present(Y.win);
    if (!strncmp(line, "import ", 7))
        import_ask(line + 7);
}

static void after_start(SxApp *a, void *d)
{
    (void) a;
    if (d)
        import_ask(d);
}

int year_main(SxApp *a, const char *import_path)
{
    char abs[1024] = "";
    if (import_path) {                      /* the running one needs the whole path */
        if (*import_path == '/')
            snprintf(abs, sizeof abs, "%s", import_path);
        else {
            char cwd[512];
            snprintf(abs, sizeof abs, "%s/%s", getcwd(cwd, sizeof cwd) ? cwd : ".", import_path);
        }
    }
    char wish[1100];
    snprintf(wish, sizeof wish, "%s%s", *abs ? "import " : "show", abs);
    if (sx_one_ask("slynxcal", wish))
        return 0;
    Y.a = a;
    cal_colours_from(a);
    Y.year = 0;
    Y.pick = cal_today();
    int y, m, d;
    cal_ymd(Y.pick, &y, &m, &d);
    Y.year = y;
    Y.menu_list = -1;
    int mx, my, sw, sh;                     /* the monitor it opens on */
    sx_pointer_monitor(a, &mx, &my, &sw, &sh);
    int ww = sw * 4 / 5 > sx_pt(a, 1050) ? sx_pt(a, 1050) : sw * 4 / 5;
    int wh = sh * 4 / 5 > sx_pt(a, 615) ? sx_pt(a, 615) : sh * 4 / 5;
    Y.win = sx_window_new(a, _("slynxcal"), sx_to_pt(a, ww), sx_to_pt(a, wh), 675, 420, paint, NULL, NULL);
    if (!Y.win)
        return 1;
    sx_window_main(Y.win);
    Y.lists = calloc(1, sizeof *Y.lists);
    Y.lists->base.cls = &LISTS;
    Y.lists->base.visible = 1;
    Y.lists->hot = -1;
    sx_window_add(Y.win, &Y.lists->base);
    Y.grid = calloc(1, sizeof *Y.grid);
    Y.grid->drag_from = Y.grid->drag_to = LONG_MIN;    /* 0 is a day (1970-01-01): none */
    Y.grid->base.cls = &GRID;
    Y.grid->base.visible = 1;
    Y.grid->last_day = LONG_MIN;
    sx_window_add(Y.win, &Y.grid->base);
    Y.b_newlist = sx_button_new(Y.win, _("New list…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_newlist, on_new_list, NULL);
    Y.b_import = sx_button_new(Y.win, _("Import .ics…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_import, on_import, NULL);
    Y.b_prev = sx_button_new(Y.win, "‹", SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_prev, on_prev, NULL);
    sx_widget_tip(Y.b_prev, _("The year before (Page Up)"));
    Y.title = sx_label_new(Y.win, "", SX_LABEL_HEADING);
    Y.b_next = sx_button_new(Y.win, "›", SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_next, on_next, NULL);
    sx_widget_tip(Y.b_next, _("The year after (Page Down)"));
    Y.b_today = sx_button_new(Y.win, _("Today"), SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_today, on_today, NULL);
    sx_widget_tip(Y.b_today, _("Home"));
    Y.status = sx_label_new(Y.win, "", SX_LABEL_DIM);
    Y.day_title = sx_label_new(Y.win, "", SX_LABEL_BOLD);
    Y.day_hol = sx_para_new(Y.win, "", SX_LABEL_DIM);
    Y.day_list = sx_list_new(Y.win, NULL, 0, -1);
    sx_list_on_activate(Y.day_list, on_row_activate, NULL);
    sx_list_on_menu(Y.day_list, on_row_menu, NULL);
    Y.b_add = sx_button_new(Y.win, _("Add…"), SX_BUTTON_ACCENT);
    sx_widget_on_change(Y.b_add, on_add, NULL);
    sx_widget_tip(Y.b_add, _("A date on this day (Enter, or a double click on the day)"));
    Y.b_edit = sx_button_new(Y.win, _("Edit…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_edit, on_edit, NULL);
    Y.b_del = sx_button_new(Y.win, _("Delete"), SX_BUTTON_NORMAL);
    sx_widget_on_change(Y.b_del, on_delete, NULL);
    Y.win->layout = layout;
    Y.win->on_key = on_key;
    Y.n = cal_load(&Y.L);
    colours_make();
    set_year(Y.year);
    say_unread();
    sx_window_relayout(Y.win);
    sx_window_focus(Y.win, &Y.grid->base);
    sx_one_listen(Y.a, "slynxcal", asked);
    static char keep[1024];
    if (*abs) {
        snprintf(keep, sizeof keep, "%s", abs);
        sx_after(a, 50, after_start, keep);
    }
    sx_main(a);
    edit_close();
    return 0;
}
