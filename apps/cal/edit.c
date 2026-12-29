/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A date's window: its title, its list, the day (typed, or picked from a month: pick.c), all day or from
 * and to, the last day (several days: a trip), how it repeats, "count the years" (Anna (36)), a note. Save
 * (Ctrl+Enter), Cancel (Escape), Delete. One at a time; a repeating date is edited as a whole (its first day
 * is shown). A date as it came from a file keeps its own time lines until its times are changed here. */
#define _GNU_SOURCE
#include "cal.h"
#include <errno.h>
#include <ctype.h>
#include <langinfo.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { L_TITLE, L_LIST, L_DATE, L_FROM, L_LAST, L_REPEAT, L_REMIND, L_CAT, L_NOTE, N_LAB };

static struct {
    SxApp *a;
    SxWindow *win, *parent;
    SxWidget *lab[N_LAB], *title, *list, *date, *b_date, *wday, *allday, *from, *dash, *to, *last, *b_last, *lwday, *every, *times, *repeat, *count, *remind, *rdays, *rtext, *cat, *note;
    SxWidget *err, *b_del, *b_cancel, *b_save;
    int li;                                 /* the list it's in now (-1 new) */
    CalKey key;                             /* the date being edited */
    int old;                                /* there is one: 0 a new date */
    char (*files)[1024];                    /* the lists as the dropdown shows them (they move on a reload) */
    int n_files;
    int odd;                                /* its rule: as imported */
    SxSuggest *cats;                        /* the categories used before, under the field */
    char *cat_was, *times_was;              /* these two as their fields showed them: untouched, the date's own stays */
    char *was;                              /* what its fields said when it opened */
} E;

static const char *rep_names[6];

static int month_first(void)        /* the locale writes 3/14/2027 */
{
    const char *f = nl_langinfo(D_FMT), *d = strpbrk(f, "de"), *m = strstr(f, "%m"), *y = strpbrk(f, "yY");
    return strstr(f, "%D") || (m && d && m < d && !(y && y < m));     /* 2027-03-14 says nothing about 3/4 */
}

/* a day as typed: 2027-03-14, 14.3.2027, 14/3/2027 (3/14/2027 where the locale writes it so; when only one way
 * gives a day, that one). The year always with four digits. 1 a day, 0 not finished, -1 no day */
static int read_date(const char *s, long *day)
{
    int v[3] = { 0 }, len[3] = { 0 }, n = 0;
    char sep = 0;
    s += strspn(s, " ");
    for (; *s; s++) {
        if (*s >= '0' && *s <= '9') {
            if (++len[n] > 4)
                return -1;
            v[n] = v[n] * 10 + (*s - '0');
        } else if (strchr("-./", *s) && len[n] && n < 2 && (!sep || sep == *s)) {
            sep = *s, n++;
        } else if (*s == ' ' && (!s[strspn(s, " ")] || (n && !len[n]))) {
            ;                           /* after it, or "14. 3. 2027" */
        } else {
            return -1;
        }
    }
    int y, m, d;
    if (len[0] > 2) {                   /* the year first */
        if (n && len[0] != 4)
            return -1;
        y = v[0], m = v[1], d = v[2];
        if (len[1] > 2 || len[2] > 2 || (n > 0 && (m > 12 || (len[1] == 2 && !m))) || (n > 1 && (!m || d > 31)))
            return -1;
        if (n < 2 || !len[2] || (len[2] == 1 && !d))
            return 0;
    } else {
        if (len[1] > 2 || v[0] > 31 || v[1] > 31 || (n > 1 && (!v[0] || !v[1])))
            return -1;
        if (n < 2 || len[2] < 4)
            return 0;
        y = v[2];
        int us = sep != '.' && month_first();
        m = v[us ? 0 : 1], d = v[us ? 1 : 0];
        if (m > 12 && d <= 12 && sep != '.') {
            int x = m;
            m = d, d = x;
        }
    }
    if (y < 1 || m < 1 || m > 12 || d < 1 || d > cal_days_in(y, m))
        return -1;
    *day = cal_day(y, m, d);
    return 1;
}

static int parse_date(const char *s, long *day)
{
    return read_date(s, day) == 1;
}

static int parse_time(const char *text, int *min)   /* 14:00, 14.00, 1400, 14; 2:00 PM, 2pm, 2 p.m. */
{
    int h = 0, m = 0, half = 0;             /* half: 1 AM, 2 PM */
    char extra, s[32];
    size_t k = 0;
    for (const char *p = text; *p; p++) {
        if (isalpha((unsigned char) *p)) {
            int c = tolower((unsigned char) *p);
            if (half ? c != 'm' : c != 'a' && c != 'p')
                return 0;
            if (half) {                     /* its m: nothing more after it */
                p += 1 + (p[1] == '.');
                if (p[strspn(p, " ")])
                    return 0;
                break;
            }
            half = c == 'a' ? 1 : 2;
            if (p[1] == '.')
                p++;
        } else if (half ? *p != ' ' : k + 1 < sizeof s) {
            if (half)
                return 0;
            s[k++] = *p;
        }
    }
    s[k] = 0;
    if (sscanf(s, " %d:%d %c", &h, &m, &extra) != 2 && sscanf(s, " %d.%d %c", &h, &m, &extra) != 2) {
        int v;
        if (sscanf(s, " %d %c", &v, &extra) != 1)
            return 0;
        if (v >= 100)
            h = v / 100, m = v % 100;
        else
            h = v, m = 0;
    }
    if (half) {
        if (h < 1 || h > 12)
            return 0;
        h = h % 12 + (half == 2 ? 12 : 0);
    }
    if (h < 0 || h > 24 || m < 0 || m > 59 || (h == 24 && m))
        return 0;
    *min = h * 60 + m;
    return 1;
}

static void day_text(long day, char *out, size_t n)
{
    int y, m, d;
    cal_ymd(day, &y, &m, &d);
    snprintf(out, n, "%04d-%02d-%02d", y, m, d);
}

static void say(const char *t)
{
    sx_para_set(E.err, t);
    sx_window_relayout(E.win);
}

/* beside a date what it is, a check: the weekday, and the day itself when it was typed another way; in red what's
 * wrong with it. left: the keyboard is elsewhere, half a date is a wrong one then */
static void show_day(SxWidget *field, SxWidget *lab, int left)
{
    const char *s = sx_entry_get(field);
    long day, first;
    char t[128] = "", iso[32];
    int st = read_date(s, &day), empty = !s[strspn(s, " ")];
    if (field == E.last && empty)
        st = 2;                             /* the same day */
    if (st == 1) {
        int y, m, d;
        cal_ymd(day, &y, &m, &d);
        struct tm tm = { .tm_year = y - 1900, .tm_mon = m - 1, .tm_mday = d, .tm_hour = 12 };
        tm.tm_wday = cal_weekday(day);
        strftime(t, sizeof t, "%A", &tm);
        day_text(day, iso, sizeof iso);
        if (strcmp(iso, s))
            snprintf(t + strlen(t), sizeof t - strlen(t), ", %s", iso);
        if (field == E.last && parse_date(sx_entry_get(E.date), &first) && day < first) {
            snprintf(t, sizeof t, "%s", _("before the first day"));
            st = -1;
        }
    } else if (st < 0 || (!st && left)) {
        snprintf(t, sizeof t, "%s", _("no such day"));
        st = -1;
    }
    sx_label_color(lab, st < 0 ? &E.a->theme.danger : NULL);
    sx_label_set(lab, t);
}

static void show_days(void)
{
    SxWidget *at = E.win->focus;
    show_day(E.date, E.wday, at != E.date);
    show_day(E.last, E.lwday, at != E.last);
    sx_window_relayout(E.win);
}

static void date_typed(SxWidget *w, void *d)
{
    (void) w, (void) d;
    show_days();
}

static void on_focus(SxWindow *w, SxWidget *at, void *d)    /* a date left: written 2027-03-14 */
{
    (void) w, (void) d;
    SxWidget *f[] = { E.date, E.last };
    for (int i = 0; i < 2; i++) {
        long day;
        char t[32];
        if (f[i] != at && parse_date(sx_entry_get(f[i]), &day)) {
            day_text(day, t, sizeof t);
            if (strcmp(t, sx_entry_get(f[i])))
                sx_entry_set(f[i], t);
        }
    }
    show_days();
}

static void picked(long day, void *field)
{
    char t[32];
    if (!E.win)
        return;
    day_text(day, t, sizeof t);
    sx_entry_set(field, t);
    sx_window_focus(E.win, field);
    show_days();
}

static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    SxWidget *field = w == E.b_last ? E.last : E.date;
    long first, day;
    int known = parse_date(sx_entry_get(E.date), &first);
    if (!parse_date(sx_entry_get(field), &day))
        day = known ? first : cal_today();
    pick_open(field, day, field == E.last && known ? first : LONG_MIN, picked, field);
}

static void allday_changed(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int on = sx_check_get(E.allday);
    sx_widget_show(E.from, !on);
    sx_widget_show(E.dash, !on);
    sx_widget_show(E.to, !on);
    sx_window_relayout(E.win);
}

static void close_now(void)
{
    if (E.win)
        sx_window_close(E.win);
}

void edit_close(void)
{
    close_now();
}

static void gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    free(E.files);
    free(E.was), free(E.cat_was), free(E.times_was);
    E.cat_was = E.times_was = NULL;
    if (E.cats)
        sx_suggest_free(E.cats);
    E.cats = NULL;
    E.was = NULL;
    E.files = NULL, E.n_files = 0;
    E.win = NULL;
}

/* the categories used in any list, each once, offered under the field */
static void cats_offer(const CalList *L, int n)
{
    char **w = NULL;
    int nw = 0;
    for (int i = 0; i < n; i++)
        for (int k = 0; k < L[i].n; k++)
            for (const char *p = L[i].ev[k].cat; p && *p;) {
                p += strspn(p, " ,");
                size_t l = strcspn(p, ",");
                int there = !l;
                for (int j = 0; j < nw && !there; j++)
                    there = strlen(w[j]) == l && !strncmp(w[j], p, l);
                char **m = there ? NULL : realloc(w, sizeof *w * (size_t) (nw + 1));
                if (m) {
                    w = m;
                    if ((w[nw] = strndup(p, l)))
                        nw++;
                }
                p += l;
            }
    E.cats = sx_suggest_new(E.win, (const char *const *) w, nw);
    if (E.cats) {
        sx_suggest_list(E.cats, ',');
        sx_suggest_attach(E.cats, E.cat, NULL, NULL);
    }
    for (int j = 0; j < nw; j++)
        free(w[j]);
    free(w);
}

static void on_cancel(SxWidget *w, void *d)
{
    (void) w, (void) d;
    close_now();
}

static int every_now(void)                  /* every so many days, weeks … */
{
    int v = atoi(sx_entry_get(E.times));
    return v < 1 ? 1 : v > 999 ? 999 : v;
}

/* the fields into e (a copy): 0 and a word in the window when something doesn't fit */
static int fields_into(CalEvent *e, const CalEvent *was)
{
    const char *title = sx_entry_get(E.title);
    long start, last;
    if (!parse_date(sx_entry_get(E.date), &start)) {
        say(_("The day: as 2027-03-14."));
        return 0;
    }
    const char *lt = sx_entry_get(E.last);
    last = start;
    if (*lt && !parse_date(lt, &last)) {
        say(_("The last day: as 2027-03-16, or empty for one day."));
        return 0;
    }
    if (last < start) {
        say(_("The last day is before the first."));
        return 0;
    }
    int allday = sx_check_get(E.allday), smin = 0, emin = 0;
    if (!allday) {
        const char *to = sx_entry_get(E.to);
        int no_end = last == start && !to[strspn(to, " ")];     /* left empty: no end */
        if (!parse_time(sx_entry_get(E.from), &smin) || (!no_end && !parse_time(to, &emin))) {
            say(sx_hours12() ? _("The times: as 2:00 PM.") : _("The times: as 14:00."));
            return 0;
        }
        if (no_end)
            emin = smin;
        if (last == start && emin < smin) {
            say(_("It ends before it begins."));
            return 0;
        }
    }
    free(e->title);
    e->title = strdup(title);
    free(e->note);
    e->note = strdup(sx_textbox_get(E.note));
    char cat[1024];                         /* (picked from the list it ends with ", ") */
    snprintf(cat, sizeof cat, "%s", sx_entry_get(E.cat) + strspn(sx_entry_get(E.cat), " ,"));
    for (size_t k = strlen(cat); k && strchr(" ,", cat[k - 1]); k--)
        cat[k - 1] = 0;
    if (!E.cat_was || strcmp(sx_entry_get(E.cat), E.cat_was)) {
        free(e->cat), free(e->cat_as);
        e->cat = *cat ? strdup(cat) : NULL;
        e->cat_as = NULL;
    }
    int rep = sx_dropdown_get(E.repeat), freq = rep >= 0 && rep <= 4 ? rep : 0;
    int changed = !was || was->start != start || was->end != last || was->allday != allday ||
                  (!allday && (was->smin != smin || was->emin != emin));
    if (rep == 5 && E.odd) {
        ;                                   /* as imported: its rule stays */
    } else if (!was || was->odd || was->freq != freq) {
        e->freq = freq, e->odd = 0, e->interval = freq ? every_now() : 1, e->count = 0, e->until = 0;
        e->wdays = 0, e->nth = 0, e->monthday = 0, e->month = 0;
        changed = 1;
    } else if (changed && freq == REP_WEEKLY && e->wdays == 1u << cal_weekday(was->start)) {
        e->wdays = 0;                       /* moved to another weekday: that one */
    }
    if (e->freq && !e->odd && e->interval != every_now() && (!E.times_was || strcmp(sx_entry_get(E.times), E.times_was))) {     /* the rest of its rule stays */
        e->interval = every_now();
        changed = 1;
    }
    e->start = start, e->end = last, e->allday = allday;
    e->smin = allday ? 0 : smin, e->emin = allday ? 0 : emin;
    e->count_years = sx_check_get(E.count);
    int rd = atoi(sx_entry_get(E.rdays));
    e->remind = sx_check_get(E.remind) ? (rd < 0 ? 0 : rd > 365 ? 365 : rd) + 1 : 0;
    if (changed)
        e->touched = 1;
    return 1;
}

static void repeat_changed(SxWidget *w, void *d)     /* never, or as in the file: no number */
{
    (void) w, (void) d;
    int rep = sx_dropdown_get(E.repeat);
    sx_widget_disable(E.times, rep < 1 || rep > 4);
}

static void remind_changed(SxWidget *w, void *d)
{
    (void) w, (void) d;
    sx_widget_disable(E.rdays, !sx_check_get(E.remind));
}

static void on_save(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int n;
    CalList *L = cal_lists(&n);
    int pick = sx_dropdown_get(E.list), to = -1;
    for (int i = 0; pick >= 0 && pick < E.n_files && i < n; i++)
        if (!strcmp(L[i].path, E.files[pick]))
            to = i;
    if (to < 0) {
        say(_("Which list?"));
        return;
    }
    if (L[to].readonly) {
        say(_("That list is the contact book's birthdays: pick another one."));
        return;
    }
    CalEvent e = { 0 };
    int from = -1, k = -1;
    int at = -1;
    if ((E.old && (at = cal_find(&E.key, &from)) >= 0 && cal_stale(&L[from])) || cal_stale(&L[to])) {
        cal_changed();                      /* read anew; what was typed stays here */
        say(cal_why(ESTALE));
        return;
    }
    if (E.old) {
        k = at;
        if (k < 0) {
            say(_("This date is gone (deleted meanwhile)."));
            return;
        }
        cal_event_copy(&e, &L[from].ev[k]);
    } else {
        e.uid = cal_uid();
    }
    if (!fields_into(&e, k >= 0 ? &L[from].ev[k] : NULL)) {
        cal_event_free(&e);
        return;
    }
    if (!*e.title) {
        cal_event_free(&e);
        say(_("A title, please."));
        sx_window_focus(E.win, E.title);
        return;
    }
    CalList *dst = &L[to];
    if (k >= 0 && from == to) {             /* in its place */
        CalEvent old = dst->ev[k];
        dst->ev[k] = e;
        int err = cal_save(dst);
        if (err) {
            dst->ev[k] = old;
            cal_event_free(&e);
            char t[300];
            snprintf(t, sizeof t, _("Couldn't save: %s"), strerror(err));
            say(t);
            return;
        }
        cal_event_free(&old);
    } else {                                /* new, or into another list */
        int had = dst->n;                   /* a series: its changed dates come along */
        char r[200];
        const CalList *was = k >= 0 && !ics_recurrence(&L[from].ev[k], r, sizeof r) ? &L[from] : NULL;
        CalEvent *m = realloc(dst->ev, sizeof *m * (size_t) (dst->n + 1 + (was ? was->n : 0)));
        if (!m) {
            cal_event_free(&e);
            return;
        }
        dst->ev = m;
        dst->ev[dst->n++] = e;
        for (int i = 0; was && i < was->n; i++)
            if (i != k && was->ev[i].uid && e.uid && !strcmp(was->ev[i].uid, e.uid) && ics_recurrence(&was->ev[i], r, sizeof r))
                cal_event_copy(&dst->ev[dst->n++], &was->ev[i]);
        int err = cal_save(dst);
        if (err) {
            while (dst->n > had)
                cal_event_free(&dst->ev[--dst->n]);
            char t[300];
            snprintf(t, sizeof t, _("Couldn't save: %s"), strerror(err));
            say(t);
            return;
        }
        if (k >= 0) {                       /* out of the list it was in */
            CalList *src = &L[from];
            ics_remove(src, k);
            int err2 = cal_save(src);
            if (err2) {
                char t[300];
                snprintf(t, sizeof t, _("Saved in “%s”, but couldn't take it out of “%s”: %s"), dst->name, src->name,
                         strerror(err2));
                cal_changed();
                cal_say(t);
                close_now();
                return;
            }
        }
    }
    close_now();
    cal_changed();
}

static void delete_answer(int button, const char *text, int ticked, void *d)
{
    (void) text, (void) ticked, (void) d;
    if (button != 1)
        return;
    int n, from;
    CalList *L = cal_lists(&n);
    int k = cal_find(&E.key, &from);
    if (k < 0) {
        close_now();
        return;
    }
    CalList *l = &L[from];
    if (cal_stale(l)) {
        cal_changed();
        say(cal_why(ESTALE));
        return;
    }
    ics_remove(l, k);
    int err = cal_save(l);
    if (err) {                              /* the file is as it was: read again */
        cal_changed();
        char t[300];
        snprintf(t, sizeof t, _("Couldn't save: %s"), cal_why(err));
        say(t);
        return;
    }
    close_now();
    cal_changed();
}

static void on_delete(SxWidget *w, void *d)
{
    (void) w, (void) d;
    char q[400];
    snprintf(q, sizeof q, _("Delete “%s”%s?"), sx_entry_get(E.title),
             sx_dropdown_get(E.repeat) > 0 ? _(" and every time it repeats") : "");
    const char *b[] = { _("Cancel"), _("Delete") };
    SxAskOpts o = { .danger = 1 };
    sx_ask_full(E.a, E.win, _("Delete"), q, b, 2, &o, delete_answer, NULL);
}

static char *fields_now(void)                /* all of them in one text (malloc'd) */
{
    char *t = NULL;
    if (asprintf(&t, "%s\n%d\n%s\n%d\n%s\n%s\n%s\n%d\n%s\n%d\n%d\n%s\n%s\n%s", sx_entry_get(E.title), sx_dropdown_get(E.list),
                 sx_entry_get(E.date), sx_check_get(E.allday), sx_entry_get(E.from), sx_entry_get(E.to),
                 sx_entry_get(E.last), sx_dropdown_get(E.repeat), sx_entry_get(E.times), sx_check_get(E.count), sx_check_get(E.remind), sx_entry_get(E.rdays), sx_entry_get(E.cat), sx_textbox_get(E.note)) < 0)
        return NULL;
    return t;
}

static void close_answer(int button, void *d)
{
    (void) d;
    if (!E.win)
        return;
    if (button == 1)
        close_now();
    else if (button == 2)
        on_save(NULL, NULL);                /* it closes when that worked */
}

static void on_close(SxWindow *w, void *d)  /* its ×, or the year window's: not silently when something was typed */
{
    (void) d;
    char *now = fields_now();
    int same = now && E.was && !strcmp(now, E.was);
    free(now);
    if (same) {
        sx_window_close(w);
        return;
    }
    const char *b[] = { _("Cancel"), _("Close without saving"), _("Save") };
    sx_ask(E.a, w, _("Not saved"), _("This date isn't saved."), b, 3, close_answer, NULL);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) d;
    if (ks == XK_Down && (state & Mod1Mask) && (w->focus == E.date || w->focus == E.last)) {
        on_pick(w->focus == E.last ? E.b_last : E.b_date, NULL);
        return 1;
    }
    if (ks == XK_Escape) {
        on_close(w, NULL);                  /* as its ×: asked when something was typed */
        return 1;
    }
    if ((ks == XK_Return || ks == XK_KP_Enter) && (state & ControlMask)) {
        on_save(NULL, NULL);
        return 1;
    }
    return 0;
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 7.5), ch = sx_control_height(a), lw = 0, bw, bh;
    for (int i = 0; i < N_LAB; i++) {
        sx_widget_size(E.lab[i], &bw, &bh);
        if (bw > lw)
            lw = bw;
    }
    int fx = pad + lw + pad, fw = w->w - fx - pad, y = pad;
#define ROW(i) do { sx_widget_size(E.lab[i], &bw, &bh); sx_widget_place(E.lab[i], pad, y + (ch - bh) / 2, bw, bh); } while (0)
    ROW(L_TITLE);
    sx_widget_place(E.title, fx, y, fw, ch);
    y += ch + pad / 2;
    ROW(L_LIST);
    sx_widget_place(E.list, fx, y, fw < sx_pt(a, 195) ? fw : sx_pt(a, 195), ch);
    y += ch + pad / 2;
    ROW(L_DATE);
    int dw = sx_pt(a, 97.5);
    sx_widget_place(E.date, fx, y, dw, ch);
    int px = fx + dw + pad / 2;             /* the month's button, then what day it is */
    sx_widget_place(E.b_date, px, y, ch, ch);
    sx_widget_size(E.wday, &bw, &bh);
    sx_widget_place(E.wday, px + ch + pad, y + (ch - bh) / 2, w->w - pad - px - ch - pad, bh);
    y += ch + pad / 2;
    ROW(L_FROM);
    sx_widget_size(E.allday, &bw, &bh);
    sx_widget_place(E.allday, fx, y + (ch - bh) / 2, bw, bh);
    int tx = fx + bw + pad, tw = sx_pt(a, 60);
    sx_widget_place(E.from, tx, y, tw, ch);
    sx_widget_size(E.dash, &bw, &bh);
    sx_widget_place(E.dash, tx + tw + pad / 2, y + (ch - bh) / 2, bw, bh);
    sx_widget_place(E.to, tx + tw + pad + bw, y, tw, ch);
    y += ch + pad / 2;
    ROW(L_LAST);
    sx_widget_place(E.last, fx, y, dw, ch);
    sx_widget_place(E.b_last, px, y, ch, ch);
    sx_widget_size(E.lwday, &bw, &bh);
    sx_widget_place(E.lwday, px + ch + pad, y + (ch - bh) / 2, w->w - pad - px - ch - pad, bh);
    y += ch + pad / 2;
    ROW(L_REPEAT);
    sx_widget_size(E.every, &bw, &bh);      /* every [2] [weeks] */
    sx_widget_place(E.every, fx, y + (ch - bh) / 2, bw, bh);
    int nx = fx + bw + pad;
    sx_widget_size(E.times, &bw, &bh);
    sx_widget_place(E.times, nx, y, bw, ch);
    nx += bw + pad / 2;
    int rw = w->w - pad - nx, most = sx_pt(a, E.odd ? 165 : 97.5);
    sx_widget_place(E.repeat, nx, y, most < rw ? most : rw, ch);
    sx_widget_size(E.count, &bw, &bh);
    y += ch + pad / 2;
    sx_widget_place(E.count, fx, y + (ch - bh) / 2, bw, bh);
    y += ch + pad / 2;
    ROW(L_REMIND);                          /* [x] [10] days before and on the day */
    sx_widget_size(E.remind, &bw, &bh);
    sx_widget_place(E.remind, fx, y + (ch - bh) / 2, bw, bh);
    nx = fx + bw + pad / 2;
    sx_widget_size(E.rdays, &bw, &bh);
    sx_widget_place(E.rdays, nx, y, bw, ch);
    nx += bw + pad / 2;
    sx_widget_size(E.rtext, &bw, &bh);
    sx_widget_place(E.rtext, nx, y + (ch - bh) / 2, w->w - pad - nx, bh);
    y += ch + pad / 2;
    ROW(L_CAT);
    sx_widget_place(E.cat, fx, y, fw < sx_pt(a, 195) ? fw : sx_pt(a, 195), ch);
    y += ch + pad / 2;
    ROW(L_NOTE);
    int by = w->h - pad - ch, eh;
    eh = sx_para_height(E.err, fw);
    sx_widget_place(E.note, fx, y, fw, by - pad - eh - pad / 2 - y);
    sx_widget_place(E.err, fx, by - pad / 2 - eh, fw, eh);
#undef ROW
    sx_widget_size(E.b_save, &bw, &bh);
    sx_widget_place(E.b_save, w->w - pad - bw, by, bw, ch);
    int sx = w->w - pad - bw;
    sx_widget_size(E.b_cancel, &bw, &bh);
    sx_widget_place(E.b_cancel, sx - pad / 2 - bw, by, bw, ch);
    sx_widget_size(E.b_del, &bw, &bh);
    sx_widget_place(E.b_del, pad, by, bw, ch);
}

static SxWidget *month_button(void)
{
    SxWidget *b = sx_button_new(E.win, "▾", SX_BUTTON_NORMAL);
    sx_button_set_icon(b, "cat-calendar", _("Pick a day (Alt+↓)"));
    sx_widget_on_change(b, on_pick, NULL);
    return b;
}

static long SPAN_LAST;                      /* a new one over several days: its last (0 none) */

/* a new date from first to last (dragged across the days in the year) */
void edit_open_span(SxApp *a, SxWindow *parent, int list, long first, long last)
{
    SPAN_LAST = last > first ? last : 0;
    edit_open(a, parent, list, NULL, first);
    SPAN_LAST = 0;
}

void edit_open(SxApp *a, SxWindow *parent, int list, const CalKey *key, long day)
{
    if (E.win) {
        sx_window_present(E.win);
        return;
    }
    int n;
    CalList *L = cal_lists(&n);
    if (n <= 0)
        return;
    memset(&E, 0, sizeof E);
    E.a = a, E.parent = parent;
    const CalEvent *e = NULL;
    int from = list;
    if (key) {
        int k = cal_find(key, &from);
        if (k >= 0) {
            e = &L[from].ev[k];
            E.key = *key, E.old = 1;
        }
    }
    if (from >= 0 && from < n && L[from].readonly) {     /* the contact book's: changed in slynxmail */
        cal_say(_("Birthdays from the contact book: change them in slynxmail → Contacts."));
        return;
    }
    E.li = from;
    E.odd = e && e->odd;
    E.win = sx_window_new(a, e ? _("A date") : _("A new date"), 420, 480, 345,
                          405, paint, NULL, NULL);
    if (!E.win)
        return;
    E.win->on_destroy = gone;
    E.win->on_key = on_key;
    E.win->on_close = on_close;
    static const char *const LAB[] = { N_("Title"), N_("List"), N_("Day"), N_("Time"), N_("Last day"), N_("Repeats"),
                                       N_("Reminder"), N_("Category"), N_("Note") };
    for (int i = 0; i < N_LAB; i++)
        E.lab[i] = sx_label_new(E.win, _(LAB[i]), SX_LABEL_NORMAL);
    E.title = sx_entry_new(E.win, e ? e->title : "", _("Anna's birthday, the dentist …"));
    const char **names = calloc((size_t) n, sizeof *names);
    E.files = calloc((size_t) n, sizeof *E.files);
    for (int i = 0; names && i < n; i++)
        names[i] = L[i].name;
    for (int i = 0; E.files && i < n; i++)
        snprintf(E.files[E.n_files++], sizeof *E.files, "%s", L[i].path);
    E.list = sx_dropdown_new(E.win, names, n, from >= 0 && from < n ? from : 0);
    free(names);
    char t[32];
    day_text(e ? e->start : day, t, sizeof t);
    E.date = sx_entry_new(E.win, t, "2027-03-14");
    sx_entry_live(E.date, 1);
    sx_widget_on_change(E.date, date_typed, NULL);
    E.b_date = month_button();
    E.wday = sx_label_new(E.win, "", SX_LABEL_DIM);
    E.allday = sx_check_new(E.win, _("All day"), e ? e->allday : 1);
    sx_widget_on_change(E.allday, allday_changed, NULL);
    char f1[16], f2[16];
    cal_time_text(9 * 60, f1, sizeof f1);
    cal_time_text(10 * 60, f2, sizeof f2);
    if (e && !e->allday) {
        cal_time_text(e->smin, f1, sizeof f1);
        if (e->end == e->start && e->emin == e->smin)
            f2[0] = 0;                      /* no end */
        else
            cal_time_text(e->emin, f2, sizeof f2);
    }
    E.from = sx_entry_new(E.win, f1, sx_hours12() ? "2:00 PM" : "14:00");
    E.dash = sx_label_new(E.win, "–", SX_LABEL_NORMAL);
    E.to = sx_entry_new(E.win, f2, "");
    char lt[32] = "";
    if (e && e->end > e->start)
        day_text(e->end, lt, sizeof lt);
    else if (!e && SPAN_LAST)
        day_text(SPAN_LAST, lt, sizeof lt);
    E.last = sx_entry_new(E.win, lt, _("the same day"));
    sx_entry_live(E.last, 1);
    sx_widget_on_change(E.last, date_typed, NULL);
    E.b_last = month_button();
    E.lwday = sx_label_new(E.win, "", SX_LABEL_DIM);
    rep_names[0] = _("never");
    rep_names[1] = _("days");
    rep_names[2] = _("weeks");
    rep_names[3] = _("months");
    rep_names[4] = _("years");
    rep_names[5] = _("As in the file (shown once)");
    /* TRANSLATORS: before a number and a word from the list: every [2] [weeks] */
    E.every = sx_label_new(E.win, _("every"), SX_LABEL_NORMAL);
    char iv[16];
    snprintf(iv, sizeof iv, "%d", e && e->freq && !e->odd && e->interval > 0 ? e->interval : 1);
    E.times = sx_entry_new(E.win, iv, "1");
    sx_entry_digits(E.times, 1);
    sx_entry_spin(E.times, 1, 999);
    sx_entry_chars(E.times, 3);
    E.repeat = sx_dropdown_new(E.win, rep_names, E.odd ? 6 : 5, E.odd ? 5 : e ? e->freq : REP_NONE);
    sx_widget_on_change(E.repeat, repeat_changed, NULL);
    E.count = sx_check_new(E.win, _("Show age: “Anna (36)”"), e && e->count_years);
    E.remind = sx_check_new(E.win, "", e && e->remind);
    sx_widget_on_change(E.remind, remind_changed, NULL);
    snprintf(iv, sizeof iv, "%d", e && e->remind ? e->remind - 1 : 1);
    E.rdays = sx_entry_new(E.win, iv, "0");
    sx_entry_digits(E.rdays, 1);
    sx_entry_spin(E.rdays, 0, 365);
    sx_entry_chars(E.rdays, 3);
    /* TRANSLATORS: behind a number: [10] days before and on the day */
    E.rtext = sx_label_new(E.win, _("days before & on the day"), SX_LABEL_NORMAL);
    E.cat = sx_entry_new(E.win, e && e->cat ? e->cat : "", "");
    cats_offer(L, n);
    E.note = sx_textbox_new(E.win, e && e->note ? e->note : "", 3);
    sx_textbox_wrap(E.note, 1);
    sx_textbox_links(E.note, 1);
    E.err = sx_para_new(E.win, "", SX_LABEL_DIM);
    E.b_del = sx_button_new(E.win, _("Delete…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_del, on_delete, NULL);
    sx_widget_show(E.b_del, e != NULL);
    E.b_cancel = sx_button_new(E.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_cancel, on_cancel, NULL);
    E.b_save = sx_button_new(E.win, _("Save"), SX_BUTTON_ACCENT);
    sx_widget_on_change(E.b_save, on_save, NULL);
    sx_widget_tip(E.b_save, _("Ctrl+Enter"));
    E.win->layout = layout;
    allday_changed(NULL, NULL);
    repeat_changed(NULL, NULL);
    remind_changed(NULL, NULL);
    E.was = fields_now();
    E.cat_was = strdup(sx_entry_get(E.cat)), E.times_was = strdup(sx_entry_get(E.times));
    sx_window_focus(E.win, E.title);
    E.win->on_focus = on_focus;
    show_days();
}
