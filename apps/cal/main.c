/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxcal: your calendar. Two faces:
 *
 *   slynxcal                          the year window (year.c): your lists of dates, the twelve
 *                                     months, the day you picked; a date's window (edit.c)
 *   slynxcal FILE.ics                 the same, and the file's dates offered as a new list
 *   slynxcal --at X Y --edge EDGE     the month beside a bar (slynxbar's clock: a left click), EDGE
 *                                     bottom, top, left or right: the bar's; closes on Escape or a
 *                                     click outside, or when started again. Your dates tinted and
 *                                     in the tooltip; its button opens the year window
 *
 * ~/.config/slynx/cal (slynxsys): 12-hours = on | off (slynxbar's clock; before: hours = 12), weekstart = auto (the
 * region's) | monday | sunday, app = auto (slynxcal's year window) | default (the default for
 * text/calendar) | none, holidays = off | on, country = GR (empty: the locale's), months = 1 | 2 | 3
 * (under each other; 2: this one and the next, 3: the one before, this one and the next; as many
 * as fit on the screen), hidden = the lists not shown (store.c). The lists: store.c, ics.c.
 *
 * Holidays (off unless switched on): only what slynxsys → slynxbar → Widgets → Clock → Fetch now stored in
 * ~/.cache/slynx/holidays/CC-YEAR.json (Nager.Date's JSON). slynxcal itself never goes online. */
#define _GNU_SOURCE
#include "cal.h"
#include <X11/Xatom.h>
#include <ctype.h>
#include <langinfo.h>
#include <signal.h>
#include <unistd.h>
#include <locale.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef struct {
    SxWidget base;
    int year, month;                    /* the one shown (with three: the middle one): month 0 … 11 */
    int count;                          /* 1, 2 or 3 months under each other */
    int hot, hotcol;                    /* under the mouse: 1 ‹, 2 a month's name (hotcol), 3 › */
} Month;

/* the holidays of up to three years at once (three months can cross the new year) */
#define MAX_HOL 40
typedef struct {
    int year;                           /* the year read (0 none) */
    int have;                           /* that year was fetched */
    int n;
    struct { int month, day; char name[96]; } h[MAX_HOL];
} HolYear;
static struct {
    int on;                             /* the setting */
    char cc[4];                         /* the country */
    HolYear y[3];
} HOL;

static SxApp *A;
static SxWindow *W;
static Month *M;
static SxWidget *OPEN;                  /* "Open …": the calendar program, if there is one */
static SxProgram *APP;
static int OWN;                         /* the button opens slynxcal's year window */
static int POPUP;

/* your lists (the shown ones), and which of them has a date on each day of the months shown */
static CalList *PL;
static int PN;
static XftColor *PCOL;
static struct {
    long first;                         /* the first day of the months shown */
    int days;
    signed char list[100];              /* the first list with a date that day, -1 none */
} PM = { .first = LONG_MIN };

static int pm_hit(long day, long first, void *d)
{
    (void) first;
    long i = day - PM.first;
    if (i >= 0 && i < PM.days && PM.list[i] < 0)
        PM.list[i] = (signed char) (intptr_t) d;
    return 0;
}

static void pm_make(long first, int days)
{
    if (first == PM.first && days == PM.days)
        return;
    PM.first = first, PM.days = days < 100 ? days : 100;
    memset(PM.list, -1, sizeof PM.list);
    for (int i = 0; i < PN && i < 127; i++)
        if (!PL[i].hidden)
            for (int k = 0; k < PL[i].n; k++)
                cal_event_days(&PL[i].ev[k], first, first + PM.days - 1, pm_hit, (void *) (intptr_t) i);
}

static int own_on(long day)                 /* the list, or -1 */
{
    long i = day - PM.first;
    return i >= 0 && i < PM.days ? PM.list[i] : -1;
}

static void own_load(void)
{
    cal_colours_from(A);
    PN = cal_load(&PL);
    PCOL = calloc((size_t) (PN ? PN : 1), sizeof *PCOL);
    for (int i = 0; PCOL && i < PN; i++) {
        unsigned r = 0, g = 0, b = 0;
        sscanf(PL[i].colour + 1, "%2x%2x%2x", &r, &g, &b);
        XRenderColor rc = { (unsigned short) (r * 257), (unsigned short) (g * 257), (unsigned short) (b * 257), 0xffff };
        XftColorAllocValue(A->dpy, A->visual, A->cmap, &rc, &PCOL[i]);
    }
}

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

/* the stored holidays of a year (read once, kept while it is near the months shown); names in
 * slynx's language if the country speaks it (localName), else English (name) */
static HolYear *hol_year(int year)
{
    HolYear *Y = &HOL.y[0];
    for (int i = 0; i < 3; i++) {
        if (HOL.y[i].year == year)
            return &HOL.y[i];
        if (abs(HOL.y[i].year - year) > abs(Y->year - year))  /* the farthest away goes */
            Y = &HOL.y[i];
    }
    Y->year = year, Y->n = 0, Y->have = 0;
    if (!HOL.on || !HOL.cc[0])
        return Y;
    char path[1024], cache[900];
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(cache, sizeof cache, "%s/slynx/holidays", x);
    else
        snprintf(cache, sizeof cache, "%s/.cache/slynx/holidays", h ? h : "");
    snprintf(path, sizeof path, "%s/%s-%d.json", cache, HOL.cc, year);
    FILE *f = fopen(path, "r");
    if (!f)
        return Y;
    static char buf[65536];
    size_t len = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[len] = 0;
    Y->have = 1;
    char lang[32], loc[64] = "";
    sx_language_resolved(lang, sizeof lang);
    sx_locale_chosen(loc, sizeof loc);
    size_t ll = strcspn(lang, "_");     /* the same language, in any country (de_DE, de_AT); English: the English names */
    int local = ll && !strncmp(lang, loc, ll) && !isalpha((unsigned char) loc[ll]) && strncmp(lang, "en", 2);
    /* each holiday: {"date":"2027-05-02","localName":"…","name":"…",…} */
    for (const char *p = buf; (p = strstr(p, "\"date\"")) && Y->n < MAX_HOL;) {
        char date[16], ln[96], en[96];
        const char *e = json_str(p, "date", date, sizeof date);
        if (!e)
            break;
        const char *next = strstr(e, "\"date\"");
        json_str(e, "localName", ln, sizeof ln);
        json_str(e, "name", en, sizeof en);
        int y, m, d;
        if (sscanf(date, "%d-%d-%d", &y, &m, &d) == 3 && y == year) {
            Y->h[Y->n].month = m - 1, Y->h[Y->n].day = d;
            snprintf(Y->h[Y->n].name, sizeof Y->h[0].name, "%s", local && *ln ? ln : en);
            Y->n++;
        }
        p = next ? next : e + 1;
        if (!next)
            break;
    }
    return Y;
}

static const char *hol_on(const HolYear *Y, int month, int day)
{
    for (int i = 0; i < Y->n; i++)
        if (Y->h[i].month == month && Y->h[i].day == day)
            return Y->h[i].name;
    return NULL;
}

/* for the year window: m 1 … 12 */
void cal_holidays_reread(void)
{
    const char *hv = sx_setting_get("cal", "holidays");
    HOL.on = hv && !strcmp(hv, "on");
    hol_country(HOL.cc);
    for (int i = 0; i < 3; i++)
        HOL.y[i].year = 0, HOL.y[i].n = 0, HOL.y[i].have = 0;
}

int cal_holidays_on(void)
{
    return HOL.on;
}

int cal_holidays_have(int y)
{
    return HOL.on && hol_year(y)->have;
}

const char *cal_holiday(int y, int m, int d, char *out, size_t n)
{
    if (!HOL.on)
        return NULL;
    const HolYear *Y = hol_year(y);
    size_t k = 0;
    *out = 0;
    for (int i = 0; i < Y->n && k + 1 < n; i++)
        if (Y->h[i].month == m - 1 && Y->h[i].day == d) {
            if (k && k + 4 + strlen(Y->h[i].name) >= n)
                break;                      /* the rest doesn't fit: the ones before stay whole */
            k += (size_t) snprintf(out + k, n - k, "%.*s%s", k ? 4 : 0, " · ", Y->h[i].name);
            if (k >= n)
                k = n - 1;                  /* one long name: cut, shown cut (it's a holiday all the same) */
        }
    return k ? out : NULL;
}

static int line_px(void)                /* one small line of text, and the room under it */
{
    return sx_font_height(A->font_small ? A->font_small : A->font) + sx_pt(A, 2.25);
}

static int foot_px(void)                /* a month's holidays' line under it, if on */
{
    return HOL.on ? line_px() + sx_pt(A, 4.5) : 0;
}

static int cell_px(void)
{
    return sx_font_height(A->font) * 2 + sx_pt(A, 3);
}

static int head_px(void)
{
    return sx_font_height(A->font_bold ? A->font_bold : A->font) + sx_pt(A, 12);
}

/* Monday first, or Sunday: the setting, else the region's (LC_TIME) */
int cal_sunday_first(void)
{
    const char *v = sx_setting_get("cal", "weekstart");
    if (v && !strcmp(v, "sunday"))
        return 1;
    if (v && !strcmp(v, "monday"))
        return 0;
    return *nl_langinfo(_NL_TIME_FIRST_WEEKDAY) == 1;     /* 1: Sunday (glibc, from 1997-11-30) */
}

/* the locale's short name; Latin ones cut to two letters (not bytes: sábado), others whole */
void cal_weekday_name(int wd, char *out, size_t n)
{
    struct tm d = { .tm_year = 97, .tm_mon = 10, .tm_mday = 30 + wd };      /* 1997-11-30: a Sunday */
    mktime(&d);
    if (!strftime(out, n, "%a", &d))
        *out = 0;
    if ((unsigned char) out[0] >= 0x80)
        return;
    int letters = 0;
    for (char *p = out; *p; p++)
        if ((*p & 0xc0) != 0x80 && ++letters > 2) {
            *p = 0;
            break;
        }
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

static int one_px(void)                 /* one month's width */
{
    return 7 * cell_px() + sx_pt(A, 6);
}

static int gap_px(void)                 /* between two months */
{
    return sx_pt(A, 9);
}

static int month_h(void)                /* one month's height: its name, the days, its holidays' line */
{
    return head_px() + cell_px() / 2 + 6 * cell_px() + foot_px();
}

/* one month at x, y, width one_px(): its name (‹ and › beside the first's), the days, its holidays
 * under it */
static void paint_one(Month *mo, SxCanvas *c, int x0, int y0, int year, int month, int col)
{
    SxTheme *t = &A->theme;
    XftFont *bold = A->font_bold ? A->font_bold : A->font, *small = A->font_small ? A->font_small : A->font;
    int cs = cell_px(), hh = head_px(), aw = head_px(), ow = one_px();
    int first = col == 0, last = col == 0;     /* ‹ and › both at the top */
    const HolYear *Y = hol_year(year);
    struct tm tm = { .tm_year = year - 1900, .tm_mon = month, .tm_mday = 1 };
    char name[64];
    strftime(name, sizeof name, "%OB %Y", &tm);         /* the name alone: Απρίλιος, not Απριλίου */
    XftColor h;
    sx_color_mix(A, &t->bg, &t->fg, t->hover, &h);
    if (mo->hot == 1 && first)
        sx_rrect(c, &h, x0, y0, aw, hh, sx_line_px(A, t->radius));
    else if (mo->hot == 3 && last)
        sx_rrect(c, &h, x0 + ow - aw, y0, aw, hh, sx_line_px(A, t->radius));
    if (mo->hot == 2 && mo->hotcol == col) {
        int hx = x0 + (first ? aw : 0), hw = ow - (first ? aw : 0) - (last ? aw : 0);
        sx_rrect(c, &h, hx, y0, hw, hh, sx_line_px(A, t->radius));
    }
    sx_text(c, bold, &t->fg, x0 + (ow - sx_text_width(A, bold, name)) / 2, y0 + (hh - sx_font_height(bold)) / 2, name);
    double cy = y0 + hh / 2.0, s = sx_pt(A, 3), lw = sx_pt(A, 1.5) > 0 ? sx_pt(A, 1.5) : 1;
    if (first) {
        double lx = x0 + aw / 2.0;
        sx_line(c, &t->fg, lx + s / 2, cy - s, lx - s / 2, cy, lw);
        sx_line(c, &t->fg, lx - s / 2, cy, lx + s / 2, cy + s, lw);
    }
    if (last) {
        double rx = x0 + ow - aw / 2.0;
        sx_line(c, &t->fg, rx - s / 2, cy - s, rx + s / 2, cy, lw);
        sx_line(c, &t->fg, rx + s / 2, cy, rx - s / 2, cy + s, lw);
    }
    /* the weekdays' short names, the weekend's in the accent */
    int sun = cal_sunday_first(), gx = x0 + (ow - 7 * cs) / 2, gy = y0 + hh;
    for (int col = 0; col < 7; col++) {
        int wd = (col + (sun ? 0 : 1)) % 7;               /* 0 Sunday … 6 Saturday */
        char ab[32];
        cal_weekday_name(wd, ab, sizeof ab);
        int weekend = wd == 0 || wd == 6;
        sx_text(c, small, weekend ? &t->accent : &t->dim, gx + col * cs + (cs - sx_text_width(A, small, ab)) / 2,
                gy + (cs / 2 - sx_font_height(small)) / 2, ab);
    }
    gy += cs / 2;
    /* the days: the weekends' columns tinted, today filled in the accent */
    time_t now = time(NULL);
    struct tm today;
    localtime_r(&now, &today);
    int fw = first_weekday(year, month), lead = sun ? fw : (fw + 6) % 7, n = days_in(year, month);
    XftColor tint;
    sx_color_mix(A, &t->bg, &t->accent, 12, &tint);
    for (int col = 0; col < 7; col++) {
        int wd = (col + (sun ? 0 : 1)) % 7;
        if (wd == 0 || wd == 6)
            sx_rrect(c, &tint, gx + col * cs + 1, gy, cs - 2, 6 * cs, sx_line_px(A, t->radius));
    }
    for (int d = 1; d <= n; d++) {
        int i = lead + d - 1, col = i % 7, row = i / 7;
        int wd = (col + (sun ? 0 : 1)) % 7, weekend = wd == 0 || wd == 6;
        int is_today = year == today.tm_year + 1900 && month == today.tm_mon && d == today.tm_mday;
        int x = gx + col * cs, y = gy + row * cs, in = sx_pt(A, 1.5);
        char num[16];
        snprintf(num, sizeof num, "%d", d);
        int holiday = hol_on(Y, month, d) != NULL, own = own_on(cal_day(year, month + 1, d));
        if (is_today)
            sx_rrect(c, &t->accent, x + in, y + in, cs - 2 * in, cs - 2 * in, sx_line_px(A, t->radius));
        else if (own >= 0 && own < PN) {    /* one of your dates: its list's colour */
            XftColor oc;
            sx_color_mix(A, &t->bg, &PCOL[own], 40, &oc);
            sx_rrect(c, &oc, x + in, y + in, cs - 2 * in, cs - 2 * in, sx_line_px(A, t->radius));
        } else if (holiday)             /* a holiday: tinted like the weekends, with a dot */
            sx_rrect(c, &tint, x + in, y + in, cs - 2 * in, cs - 2 * in, sx_line_px(A, t->radius));
        sx_text(c, A->font, is_today ? &t->accent_text : weekend || holiday ? &t->accent : &t->fg,
                x + (cs - sx_text_width(A, A->font, num)) / 2, y + (cs - sx_font_height(A->font)) / 2, num);
        if (holiday)
            sx_circle(c, is_today ? &t->accent_text : &t->accent, x + cs / 2.0 - (is_today && own >= 0 ? sx_pt(A, 2.25) : 0),
                      y + cs - sx_pt(A, 4.5), sx_pt(A, 1.5));
        if (is_today && own >= 0 && own < PN)   /* today is the accent: its date a dot */
            sx_circle(c, &PCOL[own], x + cs / 2.0 + (holiday ? sx_pt(A, 2.25) : 0), y + cs - sx_pt(A, 4.5), sx_pt(A, 1.5));
    }
    /* under the month: its holidays by name, and where they come from (or that the year isn't
     * fetched yet) */
    if (HOL.on) {
        char line[512] = "";
        size_t k = 0;
        if (!Y->have)
            snprintf(line, sizeof line, _("%d not fetched yet: slynxsys → slynxbar → Widgets → Clock → Fetch now"), year);
        else
            for (int i = 0; i < Y->n; i++)
                if (Y->h[i].month == month && k + 1 < sizeof line)
                    k += (size_t) snprintf(line + k, sizeof line - k, "%s%d %s", k ? " · " : "", Y->h[i].day,
                                           Y->h[i].name);
        int fy = gy + 6 * cs + sx_pt(A, 4.5), fh = sx_font_height(small) + sx_pt(A, 2.25);
        char fit[512];
        sx_text_fit(A, small, line, ow, fit, sizeof fit);
        sx_text(c, small, Y->have ? &t->fg : &t->dim, x0, fy, fit);
        if (col == mo->count - 1) {     /* where they come from: once, at the bottom */
            char src[96];
            snprintf(src, sizeof src, _("Holidays: %s, Nager.Date"), HOL.cc);
            sx_text(c, small, &t->dim, x0, fy + fh, src);
        }
    }
}

static void month_paint(SxWidget *w, SxCanvas *c)
{
    Month *mo = (Month *) w;
    {
        int y = mo->year, m = mo->month - (mo->count == 3);
        if (m < 0)
            m += 12, y--;
        long first = cal_day(y, m + 1, 1);
        pm_make(first, 31 * mo->count + 3);
    }
    for (int col = 0; col < mo->count; col++) {
        int y = mo->year, m = mo->month + col - (mo->count == 3);   /* 2: this one and the next */
        if (m < 0)
            m += 12, y--;
        else if (m > 11)
            m -= 12, y++;
        paint_one(mo, c, w->x, w->y + col * (month_h() + gap_px()), y, m, col);
    }
}

static int months_px(int count)         /* the height of them all, the source's line at the bottom */
{
    return count * month_h() + (count - 1) * gap_px() + (HOL.on ? line_px() : 0);
}

static void month_size(SxWidget *w, int *width, int *height)
{
    *width = one_px();
    *height = months_px(((Month *) w)->count);
}

static void go(Month *mo, int by)
{
    mo->month += by;
    while (mo->month < 0)
        mo->month += 12, mo->year--;
    while (mo->month > 11)
        mo->month -= 12, mo->year++;
    sx_widget_redraw(&mo->base);
}

static void to_today(Month *mo)
{
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    mo->year = t.tm_year + 1900, mo->month = t.tm_mon;
    sx_widget_redraw(&mo->base);
}

/* what is at x, y: 1 ‹, 2 a month's name (its column into *col), 3 ›, 0 nothing */
static int part_at(SxWidget *w, int x, int y, int *col)
{
    int aw = head_px(), step = month_h() + gap_px();
    *col = y >= 0 ? y / step : 0;
    if (y < 0 || x < 0 || x >= w->w || y % step >= head_px())
        return 0;
    if (*col == 0 && (x < aw || x >= w->w - aw))
        return x < aw ? 1 : 3;
    return 2;
}

static void month_press(SxWidget *w, int x, int y, int button)
{
    Month *mo = (Month *) w;
    if (button != Button1)
        return;
    int col, p = part_at(w, x, y, &col);
    if (p == 1 || p == 3)
        go(mo, p == 1 ? -1 : 1);
    else if (p == 2)
        to_today(mo);
}

/* your dates on a day, one a line under the holidays: "14:00 Dentist", "Anna (36)" */
typedef struct {
    char *tip;
    size_t n, *k;
    const CalEvent *e;
} OwnTip;

static int own_tip_hit(long day, long first, void *d)
{
    OwnTip *o = d;
    const CalEvent *e = o->e;
    char line[400], title[300];
    if (e->count_years) {
        int y0, m0, d0, y, m, dd;
        cal_ymd(e->start, &y0, &m0, &d0);
        cal_ymd(first, &y, &m, &dd);
        snprintf(title, sizeof title, "%s (%d)", e->title, y - y0);
    } else
        snprintf(title, sizeof title, "%s", e->title);
    if (!e->allday && day == first) {
        char at[16];
        cal_time_text(e->smin, at, sizeof at);
        snprintf(line, sizeof line, "%s %s", at, title);
    } else
        snprintf(line, sizeof line, "%s", title);
    int w = snprintf(o->tip + *o->k, o->n - *o->k, "%s%s", *o->k ? "\n" : "", line);
    *o->k = w > 0 && (size_t) w < o->n - *o->k ? *o->k + (size_t) w : o->n - 1;
    return 1;
}

static void own_tip(long day, char *tip, size_t n, size_t *k)
{
    for (int i = 0; i < PN; i++)
        if (!PL[i].hidden)
            for (int j = 0; j < PL[i].n && *k + 2 < n; j++) {
                OwnTip o = { tip, n, k, &PL[i].ev[j] };
                cal_event_days(&PL[i].ev[j], day, day, own_tip_hit, &o);
            }
}

/* the mouse on a holiday: its name (all of them, if a day has several) as a tooltip; it goes as
 * soon as the mouse is on another day or off the days */
static void holiday_tip(Month *mo, SxWidget *w, int x, int y)
{
    static long at = -1;                /* the day the tip is for: year * 10000 + month * 100 + day */
    long here = -1;
    int cs = cell_px(), step = month_h() + gap_px(), col = y / step, ly = y - col * step;
    int gx = (one_px() - 7 * cs) / 2, gy = head_px() + cs / 2, year = 0, month = 0, day = 0, row = 0, c = 0;
    if (col >= 0 && col < mo->count && ly >= gy && ly < gy + 6 * cs && x >= gx && x < gx + 7 * cs) {
        year = mo->year, month = mo->month + col - (mo->count == 3);
        if (month < 0)
            month += 12, year--;
        else if (month > 11)
            month -= 12, year++;
        int sun = cal_sunday_first(), fw = first_weekday(year, month), lead = sun ? fw : (fw + 6) % 7;
        row = (ly - gy) / cs, c = (x - gx) / cs, day = row * 7 + c - lead + 1;
        if (day >= 1 && day <= days_in(year, month))
            here = (long) year * 10000 + month * 100 + day;
    }
    if (here == at)
        return;                         /* the same day: the tip stays as it is */
    if (at >= 0)
        sx_tip_hide();
    at = -1;
    if (here < 0)
        return;
    char tip[2048] = "";
    size_t k = 0;
    if (HOL.on) {
        const HolYear *Y = hol_year(year);
        for (int i = 0; i < Y->n && k + 1 < sizeof tip; i++)
            if (Y->h[i].month == month && Y->h[i].day == day) {
                int w2 = snprintf(tip + k, sizeof tip - k, "%s%s", k ? " · " : "", Y->h[i].name);
                k = w2 > 0 && (size_t) w2 < sizeof tip - k ? k + (size_t) w2 : sizeof tip - 1;
            }
    }
    own_tip(cal_day(year, month + 1, day), tip, sizeof tip, &k);
    if (*tip) {
        sx_tip(w, w->x + gx + c * cs, w->y + col * step + gy + row * cs, cs, cs, tip);
        at = here;
    }
}

static void month_motion(SxWidget *w, int x, int y)
{
    Month *mo = (Month *) w;
    int col, p = part_at(w, x, y, &col);
    if (p != mo->hot || (p == 2 && col != mo->hotcol)) {
        mo->hot = p, mo->hotcol = col;
        sx_widget_redraw(w);
    }
    if (!p)
        holiday_tip(mo, w, x, y);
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
    if (!v || strcmp(v, "default")) {       /* auto: slynxcal's own year window */
        OWN = 1;
        return NULL;
    }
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
    if (OWN) {
        char p0[] = "slynxcal";
        char *argv[] = { p0, NULL };
        sx_spawn(argv, NULL);
    } else if (APP)
        sx_program_run(APP, NULL);
    A->quit = 1;
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxTheme *t = &A->theme;
    if (POPUP)
        sx_rrect_border(c, &t->bg, &t->border, 0, 0, w->w, w->h, sx_line_px(A, t->radius), 1);
    else
        sx_fill(c, &t->bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sx_pt(A, 6), mw, mh;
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
        if (sx_window_is_full(w)) {     /* full screen first */
            sx_window_full(w, 0);
            return 1;
        }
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
    if (sx_help(argc, argv, "slynxcal"))
        return 0;
    if (argc == 2 && !strcmp(argv[1], "--today"))
        return cal_today_main();            /* the reminders, no window */
    int at_x = -1, at_y = -1;
    const char *edge = "bottom", *file = NULL;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--at") && i + 2 < argc) {
            at_x = atoi(argv[++i]);
            at_y = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--edge") && i + 1 < argc) {
            edge = argv[++i];
        } else if (argv[i][0] != '-' && !file) {
            file = argv[i];                 /* an .ics to import (a file manager's "Open with") */
            if (!strncmp(file, "file://", 7))
                file += 7;
        } else {
            printf("usage: slynxcal [FILE.ics] | --today | --at X Y --edge bottom|top|left|right\n");
            return 2;
        }
    }
    A = sx_open();
    if (!A)
        return 1;
    setlocale(LC_TIME, "");             /* the month's and the days' names, the week's first day */
    cal_holidays_reread();
    if (at_x < 0)
        return year_main(A, file);      /* the year window */
    POPUP = at_x >= 0;
    if (POPUP && close_other())
        return 0;
    M = calloc(1, sizeof *M);
    M->base.cls = &MONTH;
    M->base.visible = 1;
    APP = calendar_app();
    int pad = sx_pt(A, 6), mw, mh;
    /* the size: the month (or three, if they fit on the screen), and the button under it if there
     * is one */
    own_load();
    int bh = APP || OWN ? sx_control_height(A) + pad : 0;
    M->count = sx_setting_int("cal", "months", 1, 1, 3);
    while (M->count > 1 && months_px(M->count) + 2 * pad + bh > DisplayHeight(A->dpy, A->screen) * 9 / 10)
        M->count--;                     /* as many as fit (the bar takes some of the height too) */
    mw = one_px();
    mh = months_px(M->count);
    int ww = mw + 2 * pad, wh = mh + 2 * pad + bh;
    if (POPUP) {
        int sw = DisplayWidth(A->dpy, A->screen), sh = DisplayHeight(A->dpy, A->screen), gap = sx_pt(A, 3);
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
        W = sx_window_new(A, _("slynxcal"), sx_to_pt(A, ww), sx_to_pt(A, wh), sx_to_pt(A, ww), sx_to_pt(A, wh), paint, NULL, NULL);
    }
    if (!W)
        return 1;
    sx_window_add(W, &M->base);
    to_today(M);
    if (APP || OWN) {
        char label[160];
        if (OWN)
            snprintf(label, sizeof label, "%s", _("Open the calendar"));
        else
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
