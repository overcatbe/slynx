/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxcal: a month to look at. Nothing to fill in, no appointments: the days, the weekends and
 * today in the theme's colours, ‹ › or the wheel for the months before and after, a click on the
 * month's name back to today. A calendar program of your own, if you want one: its button at the
 * bottom (slynxsys → Programs → slynxcal: the default for text/calendar, or none).
 *
 *   slynxcal                          a small window
 *   slynxcal --at X Y --edge EDGE     beside a bar (slynxbar's clock: a left click), EDGE bottom,
 *                                     top, left or right: the bar's; closes on Escape or a click
 *                                     outside, or when started again
 *
 * ~/.config/slynx/cal (slynxsys): hours = 24 | 12 (slynxbar's clock too), weekstart = auto (the
 * region's) | monday | sunday, app = auto | none, holidays = off | on, country = GR (empty: the
 * locale's).
 *
 * Holidays (off unless switched on): only what slynxsys → Programs → slynxcal → Fetch now stored in
 * ~/.cache/slynx/holidays/CC-YEAR.json (Nager.Date's JSON). slynxcal itself never goes online. */
#define _GNU_SOURCE
#include "slynx.h"
#include <X11/Xatom.h>
#include <ctype.h>
#include <langinfo.h>
#include <signal.h>
#include <unistd.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    SxWidget base;
    int year, month;                    /* the one shown: month 0 … 11 */
    int hot;                            /* under the mouse: 1 ‹, 2 the name, 3 › */
} Month;

#define MAX_HOL 40
static struct {
    int on;                             /* the setting */
    char cc[4];                         /* the country */
    int year;                           /* the year read (0 none) */
    int have;                           /* that year was fetched */
    int n;
    struct { int month, day; char name[96]; } h[MAX_HOL];
} HOL;

static SxApp *A;
static SxWindow *W;
static Month *M;
static SxWidget *OPEN;                  /* "Open …": the calendar program, if there is one */
static SxProgram *APP;
static int POPUP;

/* the country: the setting, else the locale's (el_GR → GR) */
static void hol_country(char *cc)
{
    const char *v = sx_setting_get("cal", "country");
    char loc[64] = "";
    cc[0] = 0;
    if (v && strlen(v) == 2) {
        cc[0] = (char) toupper((unsigned char) v[0]), cc[1] = (char) toupper((unsigned char) v[1]), cc[2] = 0;
        return;
    }
    sx_locale_chosen(loc, sizeof loc);
    if (!*loc) {
        const char *e = getenv("LANG");
        snprintf(loc, sizeof loc, "%s", e ? e : "");
    }
    const char *u = strchr(loc, '_');
    if (u && isupper((unsigned char) u[1]) && isupper((unsigned char) u[2]))
        cc[0] = u[1], cc[1] = u[2], cc[2] = 0;
}

/* a JSON string's value after "key":"…" from p on (no escapes but \" kept simple), into out */
static const char *json_str(const char *p, const char *key, char *out, size_t n)
{
    char k[32];
    snprintf(k, sizeof k, "\"%s\"", key);
    const char *q = strstr(p, k);
    out[0] = 0;
    if (!q)
        return NULL;
    q = strchr(q + strlen(k), '"');
    if (!q)
        return NULL;
    size_t i = 0;
    for (q++; *q && *q != '"' && i + 1 < n; q++)
        out[i++] = *q == '\\' && q[1] ? *++q : *q;
    out[i] = 0;
    return q;
}

/* the stored holidays of a year (once per year shown); names in slynx's language if the country
 * speaks it (localName), else English (name) */
static void hol_load(int year)
{
    if (HOL.year == year)
        return;
    HOL.year = year, HOL.n = 0, HOL.have = 0;
    if (!HOL.on || !HOL.cc[0])
        return;
    char path[1024], cache[900];
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(cache, sizeof cache, "%s/slynx/holidays", x);
    else
        snprintf(cache, sizeof cache, "%s/.cache/slynx/holidays", h ? h : "");
    snprintf(path, sizeof path, "%s/%s-%d.json", cache, HOL.cc, year);
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    static char buf[65536];
    size_t len = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[len] = 0;
    HOL.have = 1;
    char lang[32], loc[64] = "";
    sx_language_resolved(lang, sizeof lang);
    sx_locale_chosen(loc, sizeof loc);
    int local = *lang && !strncmp(lang, loc, strlen(lang)) && strcmp(lang, "en");
    /* each holiday: {"date":"2027-05-02","localName":"…","name":"…",…} */
    for (const char *p = buf; (p = strstr(p, "\"date\"")) && HOL.n < MAX_HOL;) {
        char date[16], ln[96], en[96];
        const char *e = json_str(p, "date", date, sizeof date);
        if (!e)
            break;
        const char *next = strstr(e, "\"date\"");
        json_str(e, "localName", ln, sizeof ln);
        json_str(e, "name", en, sizeof en);
        int y, m, d;
        if (sscanf(date, "%d-%d-%d", &y, &m, &d) == 3 && y == year) {
            HOL.h[HOL.n].month = m - 1, HOL.h[HOL.n].day = d;
            snprintf(HOL.h[HOL.n].name, sizeof HOL.h[0].name, "%s", local && *ln ? ln : en);
            HOL.n++;
        }
        p = next ? next : e + 1;
        if (!next)
            break;
    }
}

static const char *hol_on(int month, int day)
{
    for (int i = 0; i < HOL.n; i++)
        if (HOL.h[i].month == month && HOL.h[i].day == day)
            return HOL.h[i].name;
    return NULL;
}

static int foot_px(void)                /* the holidays' lines under the month, if on */
{
    return HOL.on ? 2 * (sx_font_height(A->font_small ? A->font_small : A->font) + sx_px(A, 3)) + sx_px(A, 6) : 0;
}

static int cell_px(void)
{
    return sx_font_height(A->font) * 2 + sx_px(A, 4);
}

static int head_px(void)
{
    return sx_font_height(A->font_bold ? A->font_bold : A->font) + sx_px(A, 16);
}

/* Monday first, or Sunday: the setting, else the region's (LC_TIME) */
static int sunday_first(void)
{
    const char *v = sx_setting_get("cal", "weekstart");
    if (v && !strcmp(v, "sunday"))
        return 1;
    if (v && !strcmp(v, "monday"))
        return 0;
    return *nl_langinfo(_NL_TIME_FIRST_WEEKDAY) == 1;     /* 1: Sunday (glibc, from 1997-11-30) */
}

static int days_in(int y, int m)
{
    static const int D[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 1 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : D[m];
}

/* 0 Sunday … 6 Saturday, for the 1st of the month */
static int first_weekday(int y, int m)
{
    struct tm t = { .tm_year = y - 1900, .tm_mon = m, .tm_mday = 1, .tm_hour = 12 };
    mktime(&t);
    return t.tm_wday;
}

static void month_rects(SxWidget *w, int *arrow)
{
    *arrow = head_px();
    (void) w;
}

static void month_paint(SxWidget *w, SxCanvas *c)
{
    Month *mo = (Month *) w;
    SxTheme *t = &A->theme;
    XftFont *bold = A->font_bold ? A->font_bold : A->font, *small = A->font_small ? A->font_small : A->font;
    int cs = cell_px(), hh = head_px(), aw;
    month_rects(w, &aw);
    /* the month's name, ‹ and › beside it */
    struct tm tm = { .tm_year = mo->year - 1900, .tm_mon = mo->month, .tm_mday = 1 };
    char name[64];
    strftime(name, sizeof name, "%B %Y", &tm);
    if (mo->hot) {
        XftColor h;
        sx_color_mix(A, &t->bg, &t->fg, t->hover, &h);
        int hx = mo->hot == 1 ? w->x : mo->hot == 3 ? w->x + w->w - aw : w->x + aw;
        int hw = mo->hot == 2 ? w->w - 2 * aw : aw;
        sx_rrect(c, &h, hx, w->y, hw, hh, sx_px(A, t->radius));
    }
    sx_text(c, bold, &t->fg, w->x + (w->w - sx_text_width(A, bold, name)) / 2, w->y + (hh - sx_font_height(bold)) / 2, name);
    double cy = w->y + hh / 2.0, s = sx_px(A, 4), lw = sx_px(A, 2) > 0 ? sx_px(A, 2) : 1;
    double lx = w->x + aw / 2.0, rx = w->x + w->w - aw / 2.0;
    sx_line(c, &t->fg, lx + s / 2, cy - s, lx - s / 2, cy, lw);
    sx_line(c, &t->fg, lx - s / 2, cy, lx + s / 2, cy + s, lw);
    sx_line(c, &t->fg, rx - s / 2, cy - s, rx + s / 2, cy, lw);
    sx_line(c, &t->fg, rx + s / 2, cy, rx - s / 2, cy + s, lw);
    /* the weekdays' short names, the weekend's in the accent */
    int sun = sunday_first(), gx = w->x + (w->w - 7 * cs) / 2, gy = w->y + hh;
    for (int col = 0; col < 7; col++) {
        int wd = (col + (sun ? 0 : 1)) % 7;               /* 0 Sunday … 6 Saturday */
        struct tm d = { .tm_year = 97, .tm_mon = 10, .tm_mday = 30 + wd };   /* 1997-11-30 was a Sunday */
        mktime(&d);
        char ab[16];
        strftime(ab, sizeof ab, "%a", &d);
        ab[2] = 0;                      /* two letters (ASCII names; others stay as they are) */
        if ((unsigned char) ab[0] >= 0x80)
            strftime(ab, sizeof ab, "%a", &d);
        int weekend = wd == 0 || wd == 6;
        sx_text(c, small, weekend ? &t->accent : &t->dim, gx + col * cs + (cs - sx_text_width(A, small, ab)) / 2,
                gy + (cs / 2 - sx_font_height(small)) / 2, ab);
    }
    gy += cs / 2;
    /* the days: the weekends' columns tinted, today filled in the accent */
    time_t now = time(NULL);
    struct tm today;
    localtime_r(&now, &today);
    int first = first_weekday(mo->year, mo->month), lead = sun ? first : (first + 6) % 7, n = days_in(mo->year, mo->month);
    XftColor tint;
    sx_color_mix(A, &t->bg, &t->accent, 12, &tint);
    for (int col = 0; col < 7; col++) {
        int wd = (col + (sun ? 0 : 1)) % 7;
        if (wd == 0 || wd == 6)
            sx_rrect(c, &tint, gx + col * cs + 1, gy, cs - 2, 6 * cs, sx_px(A, t->radius));
    }
    for (int d = 1; d <= n; d++) {
        int i = lead + d - 1, col = i % 7, row = i / 7;
        int wd = (col + (sun ? 0 : 1)) % 7, weekend = wd == 0 || wd == 6;
        int is_today = mo->year == today.tm_year + 1900 && mo->month == today.tm_mon && d == today.tm_mday;
        int x = gx + col * cs, y = gy + row * cs;
        char num[16];
        snprintf(num, sizeof num, "%d", d);
        int holiday = hol_on(mo->month, d) != NULL;
        if (is_today)
            sx_rrect(c, &t->accent, x + 2, y + 2, cs - 4, cs - 4, sx_px(A, t->radius));
        else if (holiday)               /* a holiday: tinted like the weekends, with a dot */
            sx_rrect(c, &tint, x + 2, y + 2, cs - 4, cs - 4, sx_px(A, t->radius));
        sx_text(c, A->font, is_today ? &t->accent_text : weekend || holiday ? &t->accent : &t->fg,
                x + (cs - sx_text_width(A, A->font, num)) / 2, y + (cs - sx_font_height(A->font)) / 2, num);
        if (holiday)
            sx_circle(c, is_today ? &t->accent_text : &t->accent, x + cs / 2.0, y + cs - sx_px(A, 6), sx_px(A, 2));
    }
    /* under the month: its holidays by name, and where they come from (or that the year isn't
     * fetched yet) */
    if (HOL.on) {
        char line[512] = "";
        size_t k = 0;
        if (!HOL.have)
            snprintf(line, sizeof line, _("%d not fetched yet: slynxsys → slynxcal → Fetch now"), mo->year);
        else
            for (int i = 0; i < HOL.n; i++)
                if (HOL.h[i].month == mo->month && k + 1 < sizeof line)
                    k += (size_t) snprintf(line + k, sizeof line - k, "%s%d %s", k ? " · " : "", HOL.h[i].day,
                                           HOL.h[i].name);
        int fy = gy + 6 * cs + sx_px(A, 6), fh = sx_font_height(small) + sx_px(A, 3);
        char fit[512];
        sx_text_fit(A, small, line, w->w, fit, sizeof fit);
        sx_text(c, small, HOL.have ? &t->fg : &t->dim, w->x, fy, fit);
        char src[96];
        snprintf(src, sizeof src, _("Holidays: %s, Nager.Date"), HOL.cc);
        sx_text(c, small, &t->dim, w->x, fy + fh, src);
    }
}

static void month_size(SxWidget *w, int *width, int *height)
{
    (void) w;
    *width = 7 * cell_px() + sx_px(A, 8);
    *height = head_px() + cell_px() / 2 + 6 * cell_px() + foot_px();
}

static void go(Month *mo, int by)
{
    mo->month += by;
    while (mo->month < 0)
        mo->month += 12, mo->year--;
    while (mo->month > 11)
        mo->month -= 12, mo->year++;
    hol_load(mo->year);
    sx_widget_redraw(&mo->base);
}

static void to_today(Month *mo)
{
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    mo->year = t.tm_year + 1900, mo->month = t.tm_mon;
    hol_load(mo->year);
    sx_widget_redraw(&mo->base);
}

static int part_at(SxWidget *w, int x, int y)
{
    int aw;
    month_rects(w, &aw);
    if (y < 0 || y >= head_px())
        return 0;
    return x < aw ? 1 : x >= w->w - aw ? 3 : 2;
}

static void month_press(SxWidget *w, int x, int y, int button)
{
    Month *mo = (Month *) w;
    if (button != Button1)
        return;
    int p = part_at(w, x, y);
    if (p == 1 || p == 3)
        go(mo, p == 1 ? -1 : 1);
    else if (p == 2)
        to_today(mo);
}

static void month_motion(SxWidget *w, int x, int y)
{
    Month *mo = (Month *) w;
    int p = part_at(w, x, y);
    if (p != mo->hot) {
        mo->hot = p;
        sx_widget_redraw(w);
    }
}

static int month_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    go((Month *) w, dir);
    return 1;
}

static const SxClass MONTH = { .name = "month", .paint = month_paint, .size = month_size, .press = month_press,
                               .motion = month_motion, .scroll = month_scroll };   /* the wheel: months */

/* the calendar program for the button: the setting, else the default for text/calendar */
static SxProgram *calendar_app(void)
{
    const char *v = sx_setting_get("cal", "app");
    if (v && !strcmp(v, "none"))
        return NULL;
    char id[256] = "";
    sx_default_program("text/calendar", id, sizeof id);
    if (!*id)
        return NULL;
    int n = 0;
    SxProgram **all = sx_programs_load(&n), *found = NULL;
    for (int i = 0; i < n && !found; i++)
        if (!strcmp(all[i]->id, id)) {
            found = sx_program_read(all[i]->file);
            break;
        }
    sx_programs_free(all, n);
    return found;
}

static void on_open(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (APP)
        sx_program_run(APP, NULL);
    A->quit = 1;
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxTheme *t = &A->theme;
    if (POPUP)
        sx_rrect_border(c, &t->bg, &t->border, 0, 0, w->w, w->h, sx_px(A, t->radius), 1);
    else
        sx_fill(c, &t->bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sx_px(A, 8), mw, mh;
    sx_widget_size(&M->base, &mw, &mh);
    sx_widget_place(&M->base, (w->w - mw) / 2, pad, mw, mh);
    if (OPEN) {
        int bw, bh;
        sx_widget_size(OPEN, &bw, &bh);
        sx_widget_place(OPEN, (w->w - bw) / 2, pad + mh + pad, bw, bh);
    }
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) state; (void) data;
    if (ks == XK_Escape) {
        A->quit = 1;
        return 1;
    }
    if (ks == XK_Left || ks == XK_Page_Up || ks == XK_Right || ks == XK_Page_Down) {
        go(M, ks == XK_Left || ks == XK_Page_Up ? -1 : 1);
        return 1;
    }
    if (ks == XK_Home) {
        to_today(M);
        return 1;
    }
    return 0;
}

static void gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    A->quit = 1;
}

/* the one already open beside the bar: closed, and nothing new (a second click on the clock) */
static int close_other(void)
{
    Atom a = XInternAtom(A->dpy, "_SLYNX_CAL", False), type;
    int fmt;
    unsigned long n, after;
    unsigned char *data = NULL;
    long pid = 0;
    if (XGetWindowProperty(A->dpy, A->root, a, 0, 1, False, XA_CARDINAL, &type, &fmt, &n, &after, &data) == Success &&
        data && n == 1)
        pid = *(long *) data;
    if (data)
        XFree(data);
    if (pid > 1 && pid != getpid() && kill((pid_t) pid, 0) == 0) {
        char comm[64] = "", path[64];
        snprintf(path, sizeof path, "/proc/%ld/comm", pid);
        FILE *f = fopen(path, "r");
        if (f) {
            if (!fgets(comm, sizeof comm, f))
                comm[0] = 0;
            fclose(f);
        }
        if (!strncmp(comm, "slynxcal", 8)) {
            kill((pid_t) pid, SIGTERM);
            XDeleteProperty(A->dpy, A->root, a);
            XFlush(A->dpy);
            return 1;
        }
    }
    pid = getpid();
    XChangeProperty(A->dpy, A->root, a, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &pid, 1);
    XFlush(A->dpy);
    return 0;
}

int main(int argc, char **argv)
{
    int at_x = -1, at_y = -1;
    const char *edge = "bottom";
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--at") && i + 2 < argc) {
            at_x = atoi(argv[++i]);
            at_y = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--edge") && i + 1 < argc) {
            edge = argv[++i];
        } else {
            printf("usage: slynxcal [--at X Y --edge bottom|top|left|right]\n");
            return 2;
        }
    }
    A = sx_open();
    if (!A)
        return 1;
    setlocale(LC_TIME, "");             /* the month's and the days' names, the week's first day */
    POPUP = at_x >= 0;
    if (POPUP && close_other())
        return 0;
    M = calloc(1, sizeof *M);
    M->base.cls = &MONTH;
    M->base.visible = 1;
    APP = calendar_app();
    int pad = sx_px(A, 8), mw, mh;
    /* the size: the month, and the button under it if there is one */
    mw = 7 * cell_px() + sx_px(A, 8);
    const char *hv = sx_setting_get("cal", "holidays");
    HOL.on = hv && !strcmp(hv, "on");
    hol_country(HOL.cc);
    mh = head_px() + cell_px() / 2 + 6 * cell_px() + foot_px();
    int bh = APP ? sx_control_height(A) + pad : 0;
    int ww = mw + 2 * pad, wh = mh + 2 * pad + bh;
    if (POPUP) {
        int sw = DisplayWidth(A->dpy, A->screen), sh = DisplayHeight(A->dpy, A->screen), gap = sx_px(A, 4);
        int x = at_x - ww / 2, y = at_y - wh - gap;
        if (!strcmp(edge, "top"))
            y = at_y + gap;
        else if (!strcmp(edge, "left"))
            x = at_x + gap, y = at_y - wh / 2;
        else if (!strcmp(edge, "right"))
            x = at_x - ww - gap, y = at_y - wh / 2;
        if (x + ww > sw) x = sw - ww;
        if (y + wh > sh) y = sh - wh;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
        W = sx_popup_new(A, x, y, ww, wh, paint, NULL, NULL);
        if (W)
            W->on_outside = gone;
    } else {
        W = sx_window_new(A, _("slynxcal"), ww, wh, ww, wh, paint, NULL, NULL);
    }
    if (!W)
        return 1;
    sx_window_add(W, &M->base);
    to_today(M);
    if (APP) {
        char label[160];
        snprintf(label, sizeof label, _("Open %s"), APP->name);
        OPEN = sx_button_new(W, label, SX_BUTTON_NORMAL);
        sx_widget_on_change(OPEN, on_open, NULL);
    }
    W->layout = layout;
    W->on_key = on_key;
    W->on_close = gone;
    sx_window_relayout(W);
    if (POPUP) {
        XMapRaised(A->dpy, W->win);
        XSetInputFocus(A->dpy, W->win, RevertToParent, CurrentTime);
    } else {
        sx_window_main(W);
    }
    sx_main(A);
    return 0;
}
