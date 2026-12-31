/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* iCalendar (RFC 5545) as slynxcal needs it: VEVENTs read and written, their repeats worked out.
 *
 * Read: DTSTART / DTEND / DURATION as a date (a whole day) or a time: in UTC (…Z), in a zone (TZID,
 * through /usr/share/zoneinfo) or as wall time; all of it turned into local days and minutes.
 * RRULE: FREQ DAILY, WEEKLY, MONTHLY, YEARLY with INTERVAL, COUNT, UNTIL; BYDAY (weekly: the days;
 * monthly and yearly: one "2TU" or "-1FR"), BYMONTHDAY (one), BYMONTH (one); EXDATE. A rule beyond
 * that (BYSETPOS, several months …) is "odd": only its first day is shown, and it's written back as
 * it was.
 *
 * Kept: every line slynxcal doesn't use stays as it was (a VALARM, ATTENDEEs, the calendar's
 * VTIMEZONEs), and a date's own time lines too, unless it was edited here; then its times are
 * written as local wall time (whole days as VALUE=DATE). */
#define _GNU_SOURCE
#include "cal.h"
#include "winzones.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <time.h>
#include <unistd.h>

/* ---- days ---- */
long cal_day(int y, int m, int d)           /* Howard Hinnant's days_from_civil */
{
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    long yoe = y - era * 400;
    long doy = (153L * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

void cal_ymd(long z, int *y, int *m, int *d)
{
    z += 719468;
    long era = (z >= 0 ? z : z - 146096) / 146097;
    long doe = z - era * 146097;
    long yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    long mp = (5 * doy + 2) / 153;
    *d = (int) (doy - (153 * mp + 2) / 5 + 1);
    *m = (int) (mp < 10 ? mp + 3 : mp - 9);
    *y = (int) (yoe + era * 400 + (*m <= 2));
}

int cal_weekday(long day)
{
    long w = (day + 4) % 7;                 /* 1970-01-01 was a Thursday */
    return (int) (w < 0 ? w + 7 : w);
}

int cal_days_in(int y, int m)
{
    static const int D[] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    return m == 2 && ((y % 4 == 0 && y % 100) || y % 400 == 0) ? 29 : D[m - 1];
}

long cal_today(void)
{
    time_t now = time(NULL);
    struct tm t;
    localtime_r(&now, &t);
    return cal_day(t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
}

/* ---- a growing text ---- */
typedef struct {
    char *s;
    size_t n, cap;
} Buf;

static void put(Buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t c = b->cap ? b->cap * 2 : 4096;
        while (c < b->n + n + 1)
            c *= 2;
        char *m = realloc(b->s, c);
        if (!m)
            return;
        b->s = m, b->cap = c;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void puts_(Buf *b, const char *s)
{
    put(b, s, strlen(s));
}

static void putf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
#include <stdarg.h>
static void putf(Buf *b, const char *fmt, ...)
{
    char t[512];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(t, sizeof t, fmt, ap);
    va_end(ap);
    if (n > 0)
        put(b, t, (size_t) n < sizeof t ? (size_t) n : sizeof t - 1);
}

/* a content line, folded at 75 bytes (never inside a UTF-8 character), CRLF */
static void line_out(Buf *b, const char *s)
{
    size_t n = strlen(s), at = 0, room = 75;
    while (n - at > room) {
        size_t cut = at + room;
        while (cut > at + 1 && ((unsigned char) s[cut] & 0xC0) == 0x80)
            cut--;
        put(b, s + at, cut - at);
        puts_(b, "\r\n ");
        at = cut;
        room = 74;
    }
    put(b, s + at, n - at);
    puts_(b, "\r\n");
}

/* TEXT values: \ ; , and line breaks escaped */
static char *text_esc(const char *s)
{
    Buf b = { 0 };
    put(&b, "", 0);
    for (; s && *s; s++) {
        if (*s == '\\' || *s == ';' || *s == ',')
            put(&b, "\\", 1), put(&b, s, 1);
        else if (*s == '\n')
            puts_(&b, "\\n");
        else if (*s != '\r')
            put(&b, s, 1);
    }
    return b.s;
}

void cal_time_text(int min, char *out, size_t n)
{
    int h = min / 60, m = min % 60;
    if (sx_hours12() && min < 1440)
        snprintf(out, n, "%d:%02d %s", (h + 11) % 12 + 1, m, h < 12 ? "AM" : "PM");
    else
        snprintf(out, n, "%02d:%02d", h, m);
}

static char *text_unesc(const char *s)
{
    char *o = malloc(strlen(s) + 1), *p = o;
    if (!o)
        return NULL;
    for (; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            *p++ = *s == 'n' || *s == 'N' ? '\n' : *s;
        } else
            *p++ = *s;
    }
    *p = 0;
    return o;
}

/* ---- times ---- */
static int zone_known(const char *tz)
{
    if (!*tz || strstr(tz, "..") || *tz == '/')
        return 0;
    char p[512];
    snprintf(p, sizeof p, "/usr/share/zoneinfo/%s", tz);
    return access(p, R_OK) == 0;
}

/* the usual name for Windows' one ("Eastern Standard Time" → America/New_York), else tz itself */
static const char *zone_name(const char *tz)
{
    for (size_t i = 0; i < sizeof WINZONES / sizeof *WINZONES; i++)
        if (!strcasecmp(tz, WINZONES[i][0]))
            return WINZONES[i][1];
    return tz;
}

static time_t in_zone(const char *tz, struct tm *t)    /* t as wall time in zone tz */
{
    const char *old = getenv("TZ");
    char keep[256] = "";
    int had = old != NULL;
    if (had)
        snprintf(keep, sizeof keep, "%s", old);
    setenv("TZ", tz, 1);
    tzset();
    t->tm_isdst = -1;
    time_t r = mktime(t);
    if (had)
        setenv("TZ", keep, 1);
    else
        unsetenv("TZ");
    tzset();
    return r;
}

/* a parameter's value (TZID="Europe/Vienna" or TZID=Europe/Vienna), quotes away */
static void param(const char *params, const char *key, char *out, size_t n)
{
    *out = 0;
    size_t kl = strlen(key);
    for (const char *p = params; p && *p; p++) {
        if (*p == ';' && !strncasecmp(p + 1, key, kl) && p[1 + kl] == '=') {
            const char *v = p + 2 + kl, *e;
            if (*v == '"')
                v++, e = strchr(v, '"');
            else
                e = v + strcspn(v, ";:");
            if (!e)
                e = v + strlen(v);
            snprintf(out, n, "%.*s", (int) (e - v), v);
            return;
        }
    }
}

/* DTSTART and its kind: into a local day and minutes; whole day: *allday 1. 0: not a time */
static int when_parse(const char *params, const char *v, long *day, int *min, int *allday)
{
    int y, mo, d, h = 0, mi = 0, s = 0;
    if (strlen(v) < 8 || sscanf(v, "%4d%2d%2d", &y, &mo, &d) != 3 || mo < 1 || mo > 12 || d < 1 || d > 31)
        return 0;
    const char *t = strchr(v, 'T');
    if (!t) {
        *day = cal_day(y, mo, d), *min = 0, *allday = 1;
        return 1;
    }
    if (sscanf(t + 1, "%2d%2d%2d", &h, &mi, &s) < 2)
        return 0;
    *allday = 0;
    struct tm tm = { .tm_year = y - 1900, .tm_mon = mo - 1, .tm_mday = d, .tm_hour = h, .tm_min = mi, .tm_sec = s };
    char tz[200];
    param(params, "TZID", tz, sizeof tz);
    char *slash = tz;                       /* "/mozilla.org/20050126_1/Europe/Vienna": the last two parts */
    if (*tz == '/') {
        char *last = strrchr(tz, '/');
        while (last > tz && last[-1] != '/')
            last--;
        char *prev = last > tz + 1 ? last - 2 : tz;
        while (prev > tz && *prev != '/')
            prev--;
        slash = *prev == '/' ? prev + 1 : prev;
    }
    const char *zone = zone_name(slash);
    time_t at;
    if (v[strlen(v) - 1] == 'Z')
        at = timegm(&tm);
    else if (*tz && zone_known(zone))
        at = in_zone(zone, &tm);
    else {                                  /* wall time, as it is */
        *day = cal_day(y, mo, d), *min = h * 60 + mi;
        return 1;
    }
    struct tm l;
    localtime_r(&at, &l);
    *day = cal_day(l.tm_year + 1900, l.tm_mon + 1, l.tm_mday), *min = l.tm_hour * 60 + l.tm_min;
    return 1;
}

static long duration_min(const char *v)     /* P1D, PT1H30M, -P1W: minutes */
{
    int neg = *v == '-';
    if (*v == '-' || *v == '+')
        v++;
    if (*v++ != 'P')
        return 0;
    long m = 0, n = 0;
    int in_t = 0;
    for (; *v; v++) {
        if (isdigit((unsigned char) *v)) {
            if (n < 100000000)              /* 190 years in minutes: longer is no date */
                n = n * 10 + (*v - '0');
        } else {
            switch (*v) {
            case 'W': m += n * 7 * 1440; break;
            case 'D': m += n * 1440; break;
            case 'T': in_t = 1; break;
            case 'H': m += n * 60; break;
            case 'M': m += in_t ? n : 0; break;
            default: break;
            }
            n = 0;
        }
    }
    return neg ? -m : m;
}

static const char *const WD[] = { "SU", "MO", "TU", "WE", "TH", "FR", "SA" };

static int wd_of(const char *s)
{
    for (int i = 0; i < 7; i++)
        if (!strncasecmp(s, WD[i], 2))
            return i;
    return -1;
}

/* RRULE into e; parts it can't show: e->odd */
static void rule_parse(CalEvent *e, const char *v)
{
    char r[1024];
    snprintf(r, sizeof r, "%s", v);
    e->interval = 1;
    char *byday = NULL;
    int n_bymonth = 0, n_bymd = 0;
    for (char *save = NULL, *part = strtok_r(r, ";", &save); part; part = strtok_r(NULL, ";", &save)) {
        char *eq = strchr(part, '=');
        if (!eq)
            continue;
        *eq = 0;
        const char *k = part, *val = eq + 1;
        if (!strcasecmp(k, "FREQ")) {
            e->freq = !strcasecmp(val, "DAILY") ? REP_DAILY : !strcasecmp(val, "WEEKLY") ? REP_WEEKLY
                    : !strcasecmp(val, "MONTHLY") ? REP_MONTHLY : !strcasecmp(val, "YEARLY") ? REP_YEARLY : -1;
        } else if (!strcasecmp(k, "INTERVAL")) {
            e->interval = atoi(val) > 0 ? atoi(val) : 1;
        } else if (!strcasecmp(k, "COUNT")) {
            e->count = atoi(val) > 0 ? atoi(val) : 0;
        } else if (!strcasecmp(k, "UNTIL")) {
            int m, ad;
            long d;
            if (when_parse("", val, &d, &m, &ad))
                e->until = d, e->until_min = ad ? 1440 : m;
        } else if (!strcasecmp(k, "BYDAY")) {
            byday = (char *) val;
        } else if (!strcasecmp(k, "BYMONTHDAY")) {
            n_bymd = strchr(val, ',') ? 2 : 1;
            e->monthday = atoi(val);
            if (e->monthday < -1 || e->monthday == 0 || e->monthday > 31)
                e->odd = 1;
        } else if (!strcasecmp(k, "BYMONTH")) {
            n_bymonth = strchr(val, ',') ? 2 : 1;
            e->month = atoi(val);
            if (e->month < 1 || e->month > 12)
                e->odd = 1;
        } else if (!strcasecmp(k, "WKST")) {
            ;                               /* the week's start: no difference for what's shown */
        } else {
            e->odd = 1;                     /* BYSETPOS, BYYEARDAY, BYWEEKNO, BYHOUR … */
        }
    }
    if (e->freq < 0 || n_bymonth > 1 || n_bymd > 1)
        e->odd = 1;
    if (byday) {
        int n_days = 0, ordinal = 0;
        unsigned mask = 0;
        for (const char *p = byday; *p;) {
            int sign = 1, num = 0;
            if (*p == '+' || *p == '-')
                sign = *p == '-' ? -1 : 1, p++;
            for (; isdigit((unsigned char) *p); p++)
                if (num < 1000)             /* a 53rd at most: more is nothing */
                    num = num * 10 + (*p - '0');
            int w = wd_of(p);
            if (w < 0) {
                e->odd = 1;
                break;
            }
            mask |= 1u << w;
            n_days++;
            if (num) {
                ordinal = 1;
                e->nth = sign * num, e->nth_wd = w;
            }
            p += 2;
            if (*p == ',')
                p++;
        }
        if (e->freq == REP_WEEKLY && !ordinal)
            e->wdays = mask;
        else if (e->freq == REP_DAILY && !ordinal && e->interval == 1)
            e->freq = REP_WEEKLY, e->wdays = mask;      /* workdays: the same as weekly on them */
        else if ((e->freq == REP_MONTHLY || e->freq == REP_YEARLY) && ordinal && n_days == 1 && !e->monthday &&
                 e->nth >= -1 && e->nth <= 5 && e->nth)
            ;                               /* the 2nd Tuesday, the last Friday */
        else
            e->odd = 1;
    }
    if (e->freq == REP_WEEKLY && (e->monthday || e->month))
        e->odd = 1;
    if (e->freq == REP_DAILY && (e->monthday || e->month))
        e->odd = 1;
    if (e->freq == REP_MONTHLY && e->month)
        e->odd = 1;
    if (e->freq < 0)
        e->freq = REP_NONE;
}

static void exdate_parse(CalEvent *e, const char *params, const char *v)
{
    char one[64];
    while (*v) {
        size_t l = strcspn(v, ",");
        snprintf(one, sizeof one, "%.*s", (int) (l < 63 ? l : 63), v);
        long d;
        int m, ad;
        char par[600];                      /* ";" + the line's parameters (at most 511) */
        snprintf(par, sizeof par, ";%s", params);
        if (when_parse(par, one, &d, &m, &ad)) {
            long *x = realloc(e->ex, sizeof *x * (size_t) (e->n_ex + 1));
            if (x)
                e->ex = x, e->ex[e->n_ex++] = d;
        }
        v += l + (v[l] == ',');
    }
}

/* ---- reading ---- */
/* our own reminder out of the lines kept (a VALARM with X-SLYNX-DAYS): a field now. Other programs' alarms stay there */
static void remind_take(CalEvent *e)
{
    for (char *b = e->extra; b && *b;) {
        char *end = strchr(b, '\n');
        size_t l = end ? (size_t) (end - b) : strlen(b);
        if (l == 12 && !strncasecmp(b, "BEGIN:VALARM", 12)) {
            char *stop = strcasestr(b, "\nEND:VALARM"), *x = strcasestr(b, "\nX-SLYNX-DAYS:");
            if (stop && x && x < stop) {
                int v = atoi(x + 14);
                e->remind = (v < 0 ? 0 : v > 365 ? 365 : v) + 1;
                stop += 11;
                stop += *stop == '\n';
                memmove(b, stop, strlen(stop) + 1);
                continue;
            }
        }
        b += l + (end != NULL);
    }
    size_t n = e->extra ? strlen(e->extra) : 0;
    if (n && e->extra[n - 1] == '\n')
        e->extra[n - 1] = 0;
    if (e->extra && !*e->extra)
        free(e->extra), e->extra = NULL;
}

/* "Health,Family" behind what is there: "Health, Family" */
static void cat_parse(char **cat, const char *v)
{
    while (*v) {
        size_t l = 0;
        while (v[l] && v[l] != ',')
            l += v[l] == '\\' && v[l + 1] ? 2 : 1;
        char *one = strndup(v, l), *t = one ? text_unesc(one) : NULL, *all = NULL;
        if (t && t[strspn(t, " ")] && asprintf(&all, "%s%s%s", *cat ? *cat : "", *cat ? ", " : "", t + strspn(t, " ")) >= 0) {
            free(*cat);
            *cat = all;
        }
        free(one), free(t);
        v += l + (v[l] == ',');
    }
}

static void add_line(char **to, const char *line)  /* kept as it was (unfolded), one per line */
{
    size_t o = *to ? strlen(*to) : 0, l = strlen(line);
    char *n = realloc(*to, o + l + 2);
    if (!n)
        return;
    memcpy(n + o, line, l);
    n[o + l] = '\n', n[o + l + 1] = 0;
    *to = n;
}

/* the lines, unfolded (a line starting with a space or a tab goes on the one before) */
static char **unfold(const char *text, int *count)
{
    int cap = 256, n = 0;
    char **lines = malloc(sizeof *lines * (size_t) cap);
    const char *p = text;
    while (lines && *p) {
        const char *e = p;
        Buf b = { 0 };
        put(&b, "", 0);
        for (;;) {
            e = p + strcspn(p, "\r\n");
            put(&b, p, (size_t) (e - p));
            p = e;
            if (*p == '\r')
                p++;
            if (*p == '\n')
                p++;
            if (*p == ' ' || *p == '\t')
                p++;                        /* folded: goes on */
            else
                break;
        }
        if (n == cap) {
            char **m = realloc(lines, sizeof *lines * (size_t) (cap *= 2));
            if (!m)
                break;
            lines = m;
        }
        lines[n++] = b.s;
    }
    *count = n;
    return lines;
}

static void event_add(CalList *l, CalEvent *e)
{
    if (l->n == l->cap) {
        CalEvent *m = realloc(l->ev, sizeof *m * (size_t) (l->cap = l->cap ? l->cap * 2 : 32));
        if (!m) {
            cal_event_free(e);
            return;
        }
        l->ev = m;
    }
    l->ev[l->n++] = *e;
}

int ics_recurrence(const CalEvent *e, char *out, size_t n)
{
    *out = 0;
    for (const char *p = e->extra; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
        if (!strncasecmp(p, "RECURRENCE-ID", 13) && (p[13] == ':' || p[13] == ';')) {
            snprintf(out, n, "%.*s", (int) strcspn(p, "\n"), p);
            return 1;
        }
    return 0;
}

/* "RECURRENCE-ID;TZID=Europe/Vienna:20270111T100000" → its parameters, its value; 0 not one day (RANGE) */
static int line_parts(const char *line, size_t name, char *par, size_t pn, char *val, size_t vn)
{
    const char *colon = NULL;
    int q = 0;
    for (const char *c = line; *c && !colon; c++) {
        if (*c == '"')
            q = !q;
        else if (*c == ':' && !q)
            colon = c;
    }
    if (!colon)
        return 0;
    snprintf(par, pn, "%.*s", (int) (colon - line) - (int) name, line + name);
    snprintf(val, vn, "%s", colon + 1);
    return 1;
}

static int recurrence_parts(const char *line, char *par, size_t pn, char *val, size_t vn)
{
    return !strcasestr(line, "RANGE=") && line_parts(line, 13, par, pn, val, vn);
}

static CalEvent *series_of(CalList *l, const CalEvent *one)
{
    char r[200];
    for (int i = 0; one->uid && i < l->n; i++)
        if (&l->ev[i] != one && l->ev[i].uid && !strcmp(l->ev[i].uid, one->uid) && l->ev[i].freq &&
            !ics_recurrence(&l->ev[i], r, sizeof r))
            return &l->ev[i];
    return NULL;
}

/* the changed dates of series: their old day isn't drawn (kept apart from EXDATE: never written) */
static void mark_changed(CalList *l)
{
    char line[200], par[200], val[100];
    long day;
    int min, ad;
    for (int i = 0; i < l->n; i++) {
        if (!ics_recurrence(&l->ev[i], line, sizeof line) || !recurrence_parts(line, par, sizeof par, val, sizeof val) ||
            !when_parse(par, val, &day, &min, &ad))
            continue;
        CalEvent *s = series_of(l, &l->ev[i]);
        long *x = s ? realloc(s->over, sizeof *x * (size_t) (s->n_over + 1)) : NULL;
        if (x)
            s->over = x, s->over[s->n_over++] = day;
    }
}

void ics_leave_out(CalList *l, const CalEvent *gone)
{
    char line[200], par[200], val[100], ex[320];
    long day;
    int min, ad;
    if (!ics_recurrence(gone, line, sizeof line) || !recurrence_parts(line, par, sizeof par, val, sizeof val))
        return;
    CalEvent *s = series_of(l, gone);
    if (!s)
        return;
    if (s->when && !s->touched) {           /* as the file has its times: its zone stays, one line more */
        snprintf(ex, sizeof ex, "EXDATE%s:%s", par, val);
        add_line(&s->when, ex);
    } else if (when_parse(par, val, &day, &min, &ad)) {
        long *x = realloc(s->ex, sizeof *x * (size_t) (s->n_ex + 1));
        if (x)
            s->ex = x, s->ex[s->n_ex++] = day;
    }
}

/* "DTSTART;TZID=Europe/Vienna:20270104T100000" and the day → "EXDATE;TZID=Europe/Vienna:20270111T100000" */
void ics_leave_day(CalEvent *s, long day)
{
    char line[300], par[260], val[100], ex[400];
    int y, m, d;
    for (const char *p = s->touched ? NULL : s->when; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL) {
        if (strncasecmp(p, "DTSTART", 7) || (p[7] != ':' && p[7] != ';') || strcspn(p, "\n") >= sizeof line)
            continue;
        snprintf(line, sizeof line, "%.*s", (int) strcspn(p, "\n"), p);
        if (!line_parts(line, 7, par, sizeof par, val, sizeof val) || sscanf(val, "%4d%2d%2d", &y, &m, &d) != 3)
            break;
        cal_ymd(cal_day(y, m, d) + day - s->start, &y, &m, &d);     /* its own zone's day may be another one than here */
        snprintf(ex, sizeof ex, "EXDATE%s:%04d%02d%02d%s", par, y, m, d, val + 8);
        add_line(&s->when, ex);
        return;
    }
    long *x = realloc(s->ex, sizeof *x * (size_t) (s->n_ex + 1));
    if (!x)
        return;
    s->ex = x, s->ex[s->n_ex++] = day;
    s->touched = 1;
}

static void take_away(CalList *l, int k)
{
    cal_event_free(&l->ev[k]);
    memmove(&l->ev[k], &l->ev[k + 1], sizeof *l->ev * (size_t) (l->n - k - 1));
    l->n--;
}

void ics_remove(CalList *l, int k)
{
    char r[200];
    if (ics_recurrence(&l->ev[k], r, sizeof r)) {
        ics_leave_out(l, &l->ev[k]);
    } else if (l->ev[k].uid) {
        for (int i = l->n - 1; i >= 0; i--)
            if (i != k && l->ev[i].uid && !strcmp(l->ev[i].uid, l->ev[k].uid) && ics_recurrence(&l->ev[i], r, sizeof r)) {
                take_away(l, i);
                k -= i < k;
            }
    }
    take_away(l, k);
}

int ics_read(const char *text, CalList *l)
{
    int n_lines, added = 0, depth = 0;      /* depth: nested blocks inside a VEVENT (VALARM) */
    char **lines = unfold(text, &n_lines);
    CalEvent e;
    int in_ev = 0, in_other = 0;            /* in_other: a block at the calendar's level (VTIMEZONE …) */
    char *other_name = NULL;
    const char *dtend_p = NULL, *dtend_v = NULL, *dur = NULL;
    char dtend_params[512] = "";
    for (int i = 0; i < n_lines; i++) {
        char *line = lines[i];
        if (!*line)
            continue;
        /* name;params:value (a ':' inside a quoted parameter doesn't end the name) */
        char *colon = NULL;
        int q = 0;
        for (char *c = line; *c; c++) {
            if (*c == '"')
                q = !q;
            else if (*c == ':' && !q) {
                colon = c;
                break;
            }
        }
        if (!colon)
            continue;
        size_t nl = strcspn(line, ";:");
        char name[64];
        snprintf(name, sizeof name, "%.*s", (int) (nl < 63 ? nl : 63), line);
        const char *params = line + nl, *val = colon + 1;
        char par[512];
        snprintf(par, sizeof par, "%.*s", (int) (colon - params), params);
        if (in_other) {                     /* a VTIMEZONE (or a VTODO): kept whole */
            add_line(&l->head, line);
            if (!strcasecmp(name, "END") && !strcasecmp(val, other_name))
                in_other = 0;
            continue;
        }
        if (!in_ev) {
            if (!strcasecmp(name, "BEGIN") && !strcasecmp(val, "VEVENT")) {
                memset(&e, 0, sizeof e);
                in_ev = 1, depth = 0, dtend_p = dtend_v = dur = NULL;
            } else if (!strcasecmp(name, "BEGIN") && strcasecmp(val, "VCALENDAR")) {
                free(other_name);
                other_name = strdup(val);
                in_other = 1;
                add_line(&l->head, line);
            } else if (!strcasecmp(name, "X-WR-CALNAME")) {
                if (!*l->name) {
                    char *t = text_unesc(val);
                    snprintf(l->name, sizeof l->name, "%s", t ? t : "");
                    free(t);
                }
            } else if (!strcasecmp(name, "X-APPLE-CALENDAR-COLOR")) {
                if (!*l->colour && val[0] == '#' && strlen(val) >= 7)
                    snprintf(l->colour, sizeof l->colour, "%.7s", val);
            } else if (strcasecmp(name, "VERSION") && strcasecmp(name, "PRODID") && strcasecmp(name, "CALSCALE") &&
                       strcasecmp(name, "METHOD") && strcasecmp(name, "BEGIN") && strcasecmp(name, "END")) {
                add_line(&l->head, line);   /* X-WR-TIMEZONE and the like */
            }
            continue;
        }
        if (depth) {                        /* inside a VALARM: kept whole */
            add_line(&e.extra, line);
            if (!strcasecmp(name, "BEGIN"))
                depth++;
            else if (!strcasecmp(name, "END"))
                depth--;
            continue;
        }
        if (!strcasecmp(name, "BEGIN")) {
            depth = 1;
            add_line(&e.extra, line);
        } else if (!strcasecmp(name, "END") && !strcasecmp(val, "VEVENT")) {
            in_ev = 0;
            if (!e.uid)
                e.uid = cal_uid();
            if (!e.title)
                e.title = strdup("");
            /* the end: DTEND (whole days: the day after), else DURATION, else the start */
            long ed = e.start;
            int em = e.smin, ad = e.allday;
            if (dtend_v && when_parse(dtend_params, dtend_v, &ed, &em, &ad)) {
                if (e.allday)
                    ed = ed > e.start ? ed - 1 : e.start;
            } else if (dur) {
                long m = duration_min(dur);
                if (e.allday)
                    ed = e.start + (m >= 1440 ? m / 1440 - 1 : 0);
                else {
                    long t = e.smin + m;
                    ed = e.start + t / 1440, em = (int) (t % 1440);
                }
            }
            if (ed < e.start)
                ed = e.start, em = e.smin;
            if (!e.allday && ed > e.start && em == 0)   /* till midnight: not the next day too */
                ed--, em = 1440;
            if (!e.allday && e.until && e.until_min < e.smin)
                e.until--;                  /* UNTIL 02:00, the date at 19:00: that day is past */
            e.end = ed, e.emin = e.allday ? 0 : em;
            remind_take(&e);
            event_add(l, &e);
            added++;
        } else if (!strcasecmp(name, "UID")) {
            free(e.uid);
            e.uid = strdup(val);
        } else if (!strcasecmp(name, "SUMMARY")) {
            free(e.title);
            e.title = text_unesc(val);
        } else if (!strcasecmp(name, "DESCRIPTION")) {
            free(e.note);
            e.note = text_unesc(val);
        } else if (!strcasecmp(name, "CATEGORIES")) {
            add_line(&e.cat_as, line);
            cat_parse(&e.cat, val);
        } else if (!strcasecmp(name, "X-SLYNX-COUNT-YEARS")) {
            e.count_years = atoi(val) != 0;
        } else if (!strcasecmp(name, "DTSTART")) {
            add_line(&e.when, line);
            when_parse(par, val, &e.start, &e.smin, &e.allday);
        } else if (!strcasecmp(name, "DTEND")) {
            add_line(&e.when, line);
            snprintf(dtend_params, sizeof dtend_params, "%s", par);
            dtend_p = par, dtend_v = val;
        } else if (!strcasecmp(name, "DURATION")) {
            add_line(&e.when, line);
            dur = val;
        } else if (!strcasecmp(name, "RRULE")) {
            add_line(&e.when, line);
            rule_parse(&e, val);
        } else if (!strcasecmp(name, "EXDATE")) {
            add_line(&e.when, line);
            exdate_parse(&e, par[0] == ';' ? par + 1 : par, val);
        } else if (!strcasecmp(name, "RDATE")) {
            add_line(&e.when, line);        /* extra days: kept, not shown */
        } else if (!strcasecmp(name, "DTSTAMP")) {
            ;                               /* written anew */
        } else {
            add_line(&e.extra, line);
        }
    }
    (void) dtend_p;
    if (in_ev)
        cal_event_free(&e);                 /* cut off: not half of it */
    free(other_name);
    for (int i = 0; i < n_lines; i++)
        free(lines[i]);
    free(lines);
    mark_changed(l);
    return added;
}

/* ---- writing ---- */
static void day_str(long day, char *out, size_t n)
{
    int y, m, d;
    cal_ymd(day, &y, &m, &d);
    snprintf(out, n, "%04d%02d%02d", y, m, d);
}

static void time_str(long day, int min, char *out, size_t n)    /* wall time: 20270314T140000 */
{
    if (min >= 1440)
        day += min / 1440, min %= 1440;
    char d[16];
    day_str(day, d, sizeof d);
    snprintf(out, n, "%sT%02d%02d00", d, min / 60, min % 60);
}

static void rule_out(Buf *b, const CalEvent *e)
{
    static const char *const F[] = { "", "DAILY", "WEEKLY", "MONTHLY", "YEARLY" };
    Buf r = { 0 };
    putf(&r, "RRULE:FREQ=%s", F[e->freq]);
    if (e->interval > 1)
        putf(&r, ";INTERVAL=%d", e->interval);
    if (e->count)
        putf(&r, ";COUNT=%d", e->count);
    else if (e->until) {
        char u[32];
        if (e->allday)
            day_str(e->until, u, sizeof u);
        else
            time_str(e->until, 23 * 60 + 59, u, sizeof u);
        putf(&r, ";UNTIL=%s", u);
    }
    if (e->freq == REP_WEEKLY && e->wdays) {
        puts_(&r, ";BYDAY=");
        int first = 1;
        for (int i = 1; i <= 7; i++)        /* Monday first */
            if (e->wdays & (1u << (i % 7))) {
                putf(&r, "%s%s", first ? "" : ",", WD[i % 7]);
                first = 0;
            }
    }
    if ((e->freq == REP_MONTHLY || e->freq == REP_YEARLY) && e->nth)
        putf(&r, ";BYDAY=%d%s", e->nth, WD[e->nth_wd]);
    else if ((e->freq == REP_MONTHLY || e->freq == REP_YEARLY) && e->monthday)
        putf(&r, ";BYMONTHDAY=%d", e->monthday);
    if (e->freq == REP_YEARLY && e->month)
        putf(&r, ";BYMONTH=%d", e->month);
    line_out(b, r.s);
    free(r.s);
}

static void text_line(Buf *b, const char *name, const char *v)
{
    char *t = text_esc(v);
    Buf l = { 0 };
    puts_(&l, name);
    puts_(&l, ":");
    puts_(&l, t ? t : "");
    line_out(b, l.s);
    free(l.s);
    free(t);
}

static void lines_out(Buf *b, const char *kept, int only_rule)    /* kept lines, folded again */
{
    for (const char *p = kept; p && *p;) {
        const char *e = strchr(p, '\n');
        size_t l = e ? (size_t) (e - p) : strlen(p);
        char *one = strndup(p, l);
        if (one && (!only_rule || !strncasecmp(one, "RRULE", 5)))
            line_out(b, one);
        free(one);
        p = e ? e + 1 : p + l;
    }
}

static void cat_out(Buf *b, const char *cat)    /* "Health, Family": two, the comma between them isn't text */
{
    Buf l = { 0 };
    int n = 0;
    for (const char *p = cat; *p;) {
        p += strspn(p, " ,");
        size_t k = strcspn(p, ","), end = k;
        while (end && p[end - 1] == ' ')
            end--;
        char *one = end ? strndup(p, end) : NULL, *t = one ? text_esc(one) : NULL;
        if (t) {
            puts_(&l, n++ ? "," : "CATEGORIES:");
            puts_(&l, t);
        }
        free(one), free(t);
        p += k;
    }
    if (n)
        line_out(b, l.s);
    free(l.s);
}

char *ics_write(const CalList *l)
{
    Buf b = { 0 };
    puts_(&b, "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//slynx//slynxcal//EN\r\nCALSCALE:GREGORIAN\r\n");
    text_line(&b, "X-WR-CALNAME", l->name);
    if (*l->colour)
        putf(&b, "X-APPLE-CALENDAR-COLOR:%s\r\n", l->colour);
    lines_out(&b, l->head, 0);
    char stamp[32];
    time_t now = time(NULL);
    struct tm u;
    gmtime_r(&now, &u);
    strftime(stamp, sizeof stamp, "%Y%m%dT%H%M%SZ", &u);
    for (int i = 0; i < l->n; i++) {
        const CalEvent *e = &l->ev[i];
        puts_(&b, "BEGIN:VEVENT\r\n");
        Buf u2 = { 0 };
        putf(&u2, "UID:%s", e->uid);
        line_out(&b, u2.s);
        free(u2.s);
        putf(&b, "DTSTAMP:%s\r\n", stamp);
        text_line(&b, "SUMMARY", e->title);
        if (!e->touched && e->when) {
            lines_out(&b, e->when, 0);      /* as it came: its zone, its rule */
        } else {
            char s[32], t[32];
            if (e->allday) {
                day_str(e->start, s, sizeof s);
                day_str(e->end + 1, t, sizeof t);
                putf(&b, "DTSTART;VALUE=DATE:%s\r\nDTEND;VALUE=DATE:%s\r\n", s, t);
            } else {
                time_str(e->start, e->smin, s, sizeof s);
                time_str(e->end, e->emin, t, sizeof t);
                if (e->end == e->start && e->emin == e->smin)
                    putf(&b, "DTSTART:%s\r\n", s);     /* no end */
                else
                    putf(&b, "DTSTART:%s\r\nDTEND:%s\r\n", s, t);
            }
            if (e->odd)
                lines_out(&b, e->when, 1);  /* a rule slynxcal can't edit: as it was */
            else if (e->freq)
                rule_out(&b, e);
            for (int k = 0; k < e->n_ex; k++) {
                if (e->allday)
                    day_str(e->ex[k], s, sizeof s), putf(&b, "EXDATE;VALUE=DATE:%s\r\n", s);
                else
                    time_str(e->ex[k], e->smin, s, sizeof s), putf(&b, "EXDATE:%s\r\n", s);
            }
        }
        if (e->note && *e->note)
            text_line(&b, "DESCRIPTION", e->note);
        if (e->cat_as)
            lines_out(&b, e->cat_as, 0);
        else if (e->cat && *e->cat)
            cat_out(&b, e->cat);
        if (e->count_years)
            puts_(&b, "X-SLYNX-COUNT-YEARS:1\r\n");
        if (e->remind) {                    /* other programs read the TRIGGER */
            puts_(&b, "BEGIN:VALARM\r\nACTION:DISPLAY\r\n");
            text_line(&b, "DESCRIPTION", *e->title ? e->title : "-");
            if (e->remind > 1)
                putf(&b, "TRIGGER:-P%dD\r\n", e->remind - 1);
            else
                puts_(&b, "TRIGGER:PT0S\r\n");
            putf(&b, "X-SLYNX-DAYS:%d\r\nEND:VALARM\r\n", e->remind - 1);
        }
        lines_out(&b, e->extra, 0);
        puts_(&b, "END:VEVENT\r\n");
    }
    puts_(&b, "END:VCALENDAR\r\n");
    return b.s;
}

/* ---- events ---- */
void cal_event_free(CalEvent *e)
{
    free(e->uid), free(e->title), free(e->note), free(e->ex), free(e->over), free(e->when), free(e->extra);
    free(e->cat), free(e->cat_as);
    memset(e, 0, sizeof *e);
}

static char *dup_or_null(const char *s)
{
    return s ? strdup(s) : NULL;
}

void cal_event_copy(CalEvent *to, const CalEvent *from)
{
    *to = *from;
    to->uid = dup_or_null(from->uid), to->title = dup_or_null(from->title), to->note = dup_or_null(from->note);
    to->when = dup_or_null(from->when), to->extra = dup_or_null(from->extra);
    to->cat = dup_or_null(from->cat), to->cat_as = dup_or_null(from->cat_as);
    to->ex = NULL, to->over = NULL, to->n_over = 0;     /* (over: worked out again by the next reading) */
    if (from->n_ex && (to->ex = malloc(sizeof *to->ex * (size_t) from->n_ex)))
        memcpy(to->ex, from->ex, sizeof *to->ex * (size_t) from->n_ex);
    else
        to->n_ex = 0;
}

char *cal_uid(void)
{
    unsigned char r[12];
    if (getrandom(r, sizeof r, 0) != (ssize_t) sizeof r)
        for (size_t i = 0; i < sizeof r; i++)
            r[i] = (unsigned char) (rand() ^ (int) time(NULL));
    char *u = malloc(48);
    if (!u)
        return NULL;
    int k = 0;
    for (size_t i = 0; i < sizeof r; i++)
        k += snprintf(u + k, 48 - (size_t) k, "%02x", r[i]);
    snprintf(u + k, 48 - (size_t) k, "@slynxcal");
    return u;
}

/* the nth weekday wd of a month (nth -1: the last); LONG_MIN: there's none (a 5th) */
static long nth_weekday(int y, int m, int nth, int wd)
{
    if (nth > 0) {
        long first = cal_day(y, m, 1), day = first + (wd - cal_weekday(first) + 7) % 7 + 7L * (nth - 1);
        int yy, mm, dd;
        cal_ymd(day, &yy, &mm, &dd);
        return mm == m ? day : LONG_MIN;
    }
    long last = cal_day(y, m, cal_days_in(y, m)), day = last - (cal_weekday(last) - wd + 7) % 7 + 7L * (nth + 1);
    int yy, mm, dd;
    cal_ymd(day, &yy, &mm, &dd);
    return mm == m ? day : LONG_MIN;
}

static int excluded(const CalEvent *e, long day)
{
    for (int i = 0; i < e->n_ex; i++)
        if (e->ex[i] == day)
            return 1;
    for (int i = 0; e->freq && !e->odd && i < e->n_over; i++)
        if (e->over[i] == day)
            return 1;
    return 0;
}

/* one start day: its days inside [from, to] go to hit. 1: stop */
static int deliver(const CalEvent *e, long o, long from, long to, int (*hit)(long, long, void *), void *d)
{
    if (excluded(e, o))
        return 0;
    long span = e->end - e->start, a = o > from ? o : from, z = o + span < to ? o + span : to;
    for (long day = a; day <= z; day++)
        if (hit(day, o, d))
            return 1;
    return 0;
}

void cal_event_days(const CalEvent *e, long from, long to, int (*hit)(long day, long first, void *d), void *d)
{
    long span = e->end - e->start;
    if (!e->freq || e->odd) {
        if (e->start <= to && e->end >= from)
            deliver(e, e->start, from, to, hit, d);
        return;
    }
    int y0, m0, d0, n = 0, iv = e->interval > 0 ? e->interval : 1;
    cal_ymd(e->start, &y0, &m0, &d0);
    for (long k = 0; k < 200000; k++) {
        long days[7];
        int nd = 0;
        if (e->freq == REP_DAILY) {
            days[nd++] = e->start + k * iv;
        } else if (e->freq == REP_WEEKLY) {
            unsigned mask = e->wdays ? e->wdays : 1u << cal_weekday(e->start);
            long monday = e->start - (cal_weekday(e->start) + 6) % 7 + 7 * k * iv;
            for (int i = 0; i < 7; i++)
                if (mask & (1u << ((i + 1) % 7)) && monday + i >= e->start)
                    days[nd++] = monday + i;
        } else if (e->freq == REP_MONTHLY) {
            long mi = (long) y0 * 12 + (m0 - 1) + k * iv;
            int y = (int) (mi / 12), m = (int) (mi % 12) + 1;
            long day = LONG_MIN;
            if (e->nth)
                day = nth_weekday(y, m, e->nth, e->nth_wd);
            else {
                int md = e->monthday ? e->monthday : d0;
                if (md == -1)
                    md = cal_days_in(y, m);
                if (md <= cal_days_in(y, m))
                    day = cal_day(y, m, md);
            }
            if (day != LONG_MIN && day >= e->start)
                days[nd++] = day;
            if (cal_day(y, m, 1) > to)
                return;
        } else {                            /* yearly */
            int y = y0 + (int) (k * iv), m = e->month ? e->month : m0;
            long day = LONG_MIN;
            if (e->nth)
                day = nth_weekday(y, m, e->nth, e->nth_wd);
            else {
                int md = e->monthday ? e->monthday : d0;
                if (md == -1)
                    md = cal_days_in(y, m);
                if (md <= cal_days_in(y, m))        /* 29 February: only in leap years */
                    day = cal_day(y, m, md);
            }
            if (day != LONG_MIN && day >= e->start)
                days[nd++] = day;
            if (cal_day(y, 1, 1) > to)
                return;
        }
        for (int i = 0; i < nd; i++) {
            long o = days[i];
            if ((e->count && n >= e->count) || (e->until && o > e->until) || o > to)
                return;
            n++;
            if (o + span >= from && deliver(e, o, from, to, hit, d))
                return;
        }
    }
}
