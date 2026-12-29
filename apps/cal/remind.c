/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxcal --today: the dates to be reminded of, in one notification that stays until it's clicked away, till midnight at most. slynxbar
 * starts it once a day (after login, and when a new day begins); it looks, tells and ends. No window, nothing runs on.
 *
 * A date with a reminder is told twice: so many days before, and on its day (when it isn't over by then). Only on
 * those two days: the PC off on one of them, nothing later. ~/.cache/slynx/cal-reminded has the day looked at last, so
 * a second login the same day tells nothing again.
 *
 * The contacts' birthdays need the keyring. It is never made to ask for its password: locked, everything else is told,
 * the day is noted as "DAY contacts" and the exit code is 3; slynxbar tries again later, then only for the contacts. */
#include "cal.h"
#include "contacts.h"
#include <fcntl.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    long day;                               /* the date's (first) day */
    const CalEvent *e;
} Due;

typedef struct {
    const CalEvent *e;
    long today;
    int now;                                /* minutes since midnight */
    Due *due;
    int n;
} Look;

static int over(const Look *k, long first)
{
    const CalEvent *e = k->e;
    long end = first + (e->end - e->start);
    return end < k->today || (end == k->today && !e->allday && e->emin <= k->now);
}

static int look(long day, long first, void *d)
{
    Look *k = d;
    if (day != first)                       /* over several days: its first one counts */
        return 0;
    if ((first != k->today && first - (k->e->remind - 1) != k->today) || over(k, first))
        return 0;
    Due *m = realloc(k->due, sizeof *m * (size_t) (k->n + 1));
    if (m) {
        k->due = m;
        k->due[k->n++] = (Due) { first, k->e };
    }
    return 0;
}

static int by_day(const void *a, const void *b)
{
    const Due *x = a, *y = b;
    int xm = x->e->allday ? -1 : x->e->smin, ym = y->e->allday ? -1 : y->e->smin;
    return x->day != y->day ? (x->day < y->day ? -1 : 1) : xm - ym;
}

/* what's to be told on today, now minutes after midnight: a line for each (malloc'd), NULL nothing */
char *cal_remind_text(const CalList *L, int n, long today, int now)
{
    Look k = { .today = today, .now = now };
    for (int i = 0; i < n; i++)
        for (int j = 0; j < L[i].n; j++) {
            k.e = &L[i].ev[j];
            if (k.e->remind)
                cal_event_days(k.e, today, today + k.e->remind - 1, look, &k);
        }
    if (!k.n)
        return NULL;
    qsort(k.due, (size_t) k.n, sizeof *k.due, by_day);
    char *out = NULL;
    size_t on = 0;
    FILE *f = open_memstream(&out, &on);
    for (int i = 0; f && i < k.n; i++) {
        const CalEvent *e = k.due[i].e;
        long in = k.due[i].day - today;
        char what[400], at[16] = "";
        if (e->count_years) {
            int y0, y, m, d;
            cal_ymd(e->start, &y0, &m, &d);
            cal_ymd(k.due[i].day, &y, &m, &d);
            snprintf(what, sizeof what, "%.300s (%d)", e->title, y - y0);
        } else
            snprintf(what, sizeof what, "%.300s", *e->title ? e->title : _("(no title)"));
        if (!e->allday)
            cal_time_text(e->smin, at, sizeof at);
        if (i)
            fputc('\n', f);
        if (in <= 0)
            fprintf(f, _("Today: %s"), what);
        else if (in == 1)
            fprintf(f, _("Tomorrow: %s"), what);
        else
            fprintf(f, _("In %d days: %s"), (int) in, what);
        if (*at)
            fprintf(f, ", %s", at);
    }
    if (f)
        fclose(f);
    free(k.due);
    return out;
}

static char *escaped(const char *s)         /* a notification's text is markup */
{
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    for (; f && *s; s++)
        if (*s == '&')
            fputs("&amp;", f);
        else if (*s == '<')
            fputs("&lt;", f);
        else if (*s == '>')
            fputs("&gt;", f);
        else
            fputc(*s, f);
    if (f)
        fclose(f);
    return out;
}

int cal_today_main(void)
{
    char path[1024], was[32] = "";
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(path, sizeof path, "%s/slynx/cal-reminded", x);
    else
        snprintf(path, sizeof path, "%s/.cache/slynx/cal-reminded", h ? h : "");
    long today = cal_today(), last = 0;
    sx_mkdirs_for(path, 0700);
    int fd = open(path, O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd < 0)
        return 1;
    flock(fd, LOCK_EX);                     /* two bars start it at the same moment: the second one waits, then sees today */
    if (read(fd, was, sizeof was - 1) > 0)
        last = atol(was);
    int waits = last == today && strstr(was, "contacts") != NULL;       /* only they are left */
    if (last == today && !waits) {
        close(fd);
        return 0;
    }
    sx_language_init();
    setlocale(LC_TIME, "");
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    int wanted = sx_setting_int("cal", "contacts-remind", -1, -1, 365) >= 0 && sx_book_how(sx_book_path()) == SX_BOOK_KEYRING;
    int locked = wanted && !sx_secret_unlocked();
    if (waits && locked) {
        close(fd);
        return 3;
    }
    if (!wanted || locked)
        cal_without_contacts();
    CalList *L = NULL;
    int n = cal_load(&L), shown = 1;
    for (int i = 0; waits && i < n; i++)    /* the lists were told already */
        for (int j = 0; !L[i].readonly && j < L[i].n; j++)
            L[i].ev[j].remind = 0;
    char *text = cal_remind_text(L, n, today, tm.tm_hour * 60 + tm.tm_min), *body = text ? escaped(text) : NULL;
    if (body)                               /* 0: nobody there to show it, the next login today tries again */
        shown = sx_notify_full(&(SxNotify) { .app = "slynxcal", .icon = "slynxcal", .summary = _("Calendar"), .body = body,
                                             .timeout_ms = (86400 - tm.tm_hour * 3600 - tm.tm_min * 60 - tm.tm_sec) * 1000, .wait = 1 });
    free(text), free(body);
    cal_free(L, n);
    int ok = shown && ftruncate(fd, 0) == 0 && lseek(fd, 0, SEEK_SET) == 0 && dprintf(fd, "%ld%s\n", today, locked ? " contacts" : "") > 0;
    close(fd);                              /* the lock goes with it */
    return !ok ? 1 : locked ? 3 : 0;
}
