/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxcal's parts: your lists of dates (store.c), read from and written to .ics (ics.c), the year
 * window (year.c), a date's window (edit.c), the month to pick a day from (pick.c), the holidays and the month beside the clock (main.c). */
#ifndef SLYNXCAL_H
#define SLYNXCAL_H

#include "slynx.h"

/* a day as a number: days since 1970-01-01 (negative before), so days add and compare simply */
long cal_day(int y, int m, int d);                  /* m 1 … 12 */
void cal_ymd(long day, int *y, int *m, int *d);
int cal_weekday(long day);                          /* 0 Sunday … 6 Saturday */
int cal_days_in(int y, int m);                      /* m 1 … 12 */
long cal_today(void);
void cal_time_text(int min, char *out, size_t n);   /* 14:00, or 2:00 PM (sx_hours12) */

enum { REP_NONE, REP_DAILY, REP_WEEKLY, REP_MONTHLY, REP_YEARLY };

typedef struct {
    char *uid, *title, *note;
    char *cat;                      /* its category; several: "Health, Family" (CATEGORIES). NULL: none */
    int allday;
    long start, end;                /* the first day and the last (whole days: inclusive) */
    int smin, emin;                 /* with times: minutes after midnight, local; the same: no end */
    /* repeating (RRULE): what slynxcal shows and edits */
    int freq, interval, count;      /* count 0: no end by count */
    long until;                     /* the last day it may fall on; 0: none */
    int until_min;                  /* reading only: UNTIL's minute that day (a time after it: the day before) */
    unsigned wdays;                 /* weekly: bit 0 Sunday … bit 6 Saturday (0: the start's day) */
    int nth, nth_wd;                /* monthly / yearly: the nth (1 … 5, -1 last) weekday nth_wd; nth 0: by date */
    int monthday;                   /* monthly: this day of the month (-1 the last); 0: the start's */
    int month;                      /* yearly: this month (1 … 12); 0: the start's */
    long *ex;                       /* EXDATE: days left out */
    int n_ex;
    long *over;                     /* days of the series that have a date of their own (RECURRENCE-ID): shown there */
    int n_over;
    int odd;                        /* a rule slynxcal can't show fully: only its first day is shown */
    int remind;                     /* a reminder: days before + 1 (1: only on the day); 0 none */
    int count_years;                /* "Anna (36)": the years since its first day */
    /* as it was in the file, written back unchanged unless the date was edited here */
    char *when;                     /* DTSTART, DTEND, DURATION, RRULE, EXDATE, RDATE lines */
    char *cat_as;                   /* CATEGORIES as the file has them, until the field is changed here */
    char *extra;                    /* every other line of the VEVENT (VALARM blocks too) */
    int touched;                    /* edited here: its times are written anew */
} CalEvent;

typedef struct {
    char path[1024];                /* its .ics file */
    char name[128];
    char colour[8];                 /* #rrggbb */
    int hidden;
    int readonly;                   /* the contact book's birthdays: shown, never written (slynxmail keeps them) */
    CalEvent *ev;
    int n, cap;
    char *head;                     /* the calendar's own lines kept (VTIMEZONE blocks, X- lines) */
    long long stamp[3];             /* the file as it was read: cal_save won't go over a newer one (0: not asked) */
} CalList;

/* which date: its list's file, its UID, and for one changed date of a series its RECURRENCE-ID (it has
 * the series' UID). from tells two apart that have all of that in common */
typedef struct {
    char list[1024], uid[512], rid[160];
    long from;
} CalKey;

/* ics.c */
int ics_read(const char *text, CalList *l);         /* adds its events; how many */
char *ics_write(const CalList *l);                  /* the whole file (malloc'd) */
/* gone, one changed date of a series, is deleted: the series leaves that day out (else it's back at its old time) */
void ics_leave_out(CalList *l, const CalEvent *gone);
void ics_leave_day(CalEvent *series, long day);             /* that day of the series is left out, its times stay as they are */
void ics_remove(CalList *l, int k);                         /* date k away: with a series its changed dates, with one of those its day */
int ics_recurrence(const CalEvent *e, char *out, size_t n);  /* its RECURRENCE-ID line; 0 none */
void cal_event_free(CalEvent *e);
void cal_event_copy(CalEvent *to, const CalEvent *from);
/* every day e falls on in [from, to] (a date over several days: each of them); hit's 1 stops it */
void cal_event_days(const CalEvent *e, long from, long to, int (*hit)(long day, long first, void *d), void *d);
char *cal_uid(void);                                /* a new UID (malloc'd) */

/* store.c: ~/.local/share/slynx/calendar/<name>.ics, one per list; and the contact book's
 * birthdays and anniversaries as a list of their own (path CAL_CONTACTS, read only) */
#define CAL_CONTACTS "contacts"
void cal_dir(char *out, size_t n);
void cal_without_contacts(void);                    /* cal_load leaves the contact book closed from now on */
int cal_load(CalList **out);                        /* every list, sorted by name; how many */
const char *cal_unread(void);                       /* a list the last cal_load couldn't read ("" none) */
void cal_free(CalList *l, int n);
int cal_save(const CalList *l);                     /* 0 done, else errno (ESTALE: changed by another program) */
int cal_stale(const CalList *l);                    /* the file isn't the one that was read */
const char *cal_why(int err);                       /* cal_save's answer in words */
int cal_new_list(const char *name, const char *colour, char *path, size_t pn);   /* 0 done */
void cal_hidden_set(const CalList *l, int n);       /* ~/.config/slynx/cal: hidden = a.ics,b.ics */
void cal_next_colour(int i, char out[8]);           /* the theme's accent turned round the colour wheel */
void cal_colours_from(SxApp *a);                   /* the theme those colours come from */

/* remind.c: slynxcal --today */
int cal_today_main(void);
char *cal_remind_text(const CalList *L, int n, long today, int now);

/* main.c: the holidays (slynxsys → Fetch now) */
int cal_holidays_on(void);
const char *cal_holiday(int y, int m, int d, char *out, size_t n);  /* all of the day's names, or NULL */
int cal_holidays_have(int y);                       /* that year was fetched */
int cal_sunday_first(void);
void cal_weekday_name(int wd, char *out, size_t n);   /* over a column: Mo, sá, Δευ; wd 0 Sunday */
void cal_holidays_reread(void);                    /* the setting changed */

/* year.c: the year window; its lists, shared with the edit window */
int year_main(SxApp *a, const char *import_path);
CalList *cal_lists(int *n);
CalKey cal_key(int list, const CalEvent *e);        /* to find it again after a reload */
int cal_find(const CalKey *key, int *list);         /* its index in *list's dates, -1 gone */
void cal_changed(void);                             /* a list was saved: drawn anew */
void cal_say(const char *text);                     /* a line in the year window's status */
/* pick.c: a small month under a widget, day marked, the days before least switched off (LONG_MIN: none are); taken is
 * told the day clicked, not when it was closed without one */
void pick_open(SxWidget *under, long day, long least, void (*taken)(long day, void *data), void *data);
/* edit.c: a date's window; key NULL: a new one on day (in list) */
void edit_open(SxApp *a, SxWindow *parent, int list, const CalKey *key, long day);
void edit_open_span(SxApp *a, SxWindow *parent, int list, long first, long last);   /* a new one, several days */
void edit_close(void);
#endif
