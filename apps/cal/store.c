/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your lists of dates: one .ics file each in ~/.local/share/slynx/calendar/ (XDG_DATA_HOME), its
 * name and colour inside it (X-WR-CALNAME, X-APPLE-CALENDAR-COLOR: other calendars read them too).
 * Which are hidden: ~/.config/slynx/cal, hidden = a.ics,b.ics. A list is written whole into a
 * temporary file beside it, then renamed over it: a crash never leaves half a list.
 *
 * Birthdays (contacts): the birthdays and anniversaries in slynxmail's contact book, a list that is
 * only read, when the book opens by itself (its key in the keyring; a book with a password of its
 * own is left closed here). Its colour: contacts-colour in ~/.config/slynx/cal. */
#define _GNU_SOURCE
#include "cal.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

void cal_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/calendar", x);
    else
        snprintf(out, n, "%s/.local/share/slynx/calendar", h ? h : "");
}

static void stamp_of(const struct stat *st, long long out[3])
{
    out[0] = (long long) st->st_ino;
    out[1] = (long long) st->st_size;
    out[2] = (long long) st->st_mtim.tv_sec * 1000000000LL + st->st_mtim.tv_nsec;
}

/* all of it or nothing: half a list would be saved as the whole one later */
static char *read_all(const char *path, long long stamp[3])
{
    FILE *f = fopen(path, "re");
    if (!f)
        return NULL;
    struct stat st;
    if (fstat(fileno(f), &st) == 0)
        stamp_of(&st, stamp);
    size_t cap = 65536, n = 0;
    char *s = malloc(cap);
    while (s) {
        size_t r = fread(s + n, 1, cap - n - 1, f);
        n += r;
        if (r == 0)
            break;
        if (n + 1 >= cap) {
            char *m = cap < (size_t) 64 << 20 ? realloc(s, cap *= 2) : NULL;    /* 64 MB: not a list of dates */
            if (!m) {
                free(s);
                s = NULL;
                break;
            }
            s = m;
        }
    }
    if (s && ferror(f)) {
        free(s);
        s = NULL;
    }
    fclose(f);
    if (s)
        s[n] = 0;
    return s;
}

static int hidden_has(const char *base)
{
    const char *v = sx_setting_get("cal", "hidden");
    size_t l = strlen(base);
    for (const char *p = v; p && *p;) {
        size_t k = strcspn(p, ",");
        if (k == l && !strncmp(p, base, l))
            return 1;
        p += k + (p[k] == ',');
    }
    return 0;
}

static int NO_CONTACTS;

void cal_without_contacts(void)
{
    NO_CONTACTS = 1;
}

/* the contact book's dates as a list (read only); 1 made */
static int contacts_list(CalList *c, int i)
{
    SxBook b = { 0 };
    if (NO_CONTACTS || sx_book_how(sx_book_path()) != SX_BOOK_KEYRING || !sx_book_open(&b, NULL, NULL))
        return 0;
    memset(c, 0, sizeof *c);
    snprintf(c->path, sizeof c->path, "%s", CAL_CONTACTS);
    snprintf(c->name, sizeof c->name, "%s", _("Birthdays (contacts)"));
    c->readonly = 1;
    const char *col = sx_setting_get("cal", "contacts-colour");
    if (col && col[0] == '#' && strlen(col) == 7)
        snprintf(c->colour, sizeof c->colour, "%s", col);
    else
        cal_next_colour(i, c->colour);
    c->hidden = hidden_has(CAL_CONTACTS);
    int remind = sx_setting_int("cal", "contacts-remind", -1, -1, 365) + 1;     /* one for all of them */
    for (int k = 0; k < b.n; k++) {
        static const char *const WHAT[2] = { "BDAY", "ANNIVERSARY" };
        for (int w = 0; w < 2; w++) {
            int y, m, d;
            if (!sx_card_bday(&b.c[k], WHAT[w], &y, &m, &d))
                continue;
            if (c->n == c->cap) {
                CalEvent *ev = realloc(c->ev, sizeof *ev * (size_t) (c->cap = c->cap ? c->cap * 2 : 64));
                if (!ev)
                    break;
                c->ev = ev;
            }
            CalEvent *e = &c->ev[c->n];
            memset(e, 0, sizeof *e);
            char name[512], title[600];
            int u = sx_card_find(&b.c[k], "UID", 0);
            sx_card_name(&b.c[k], name, sizeof name);
            if (w)
                snprintf(title, sizeof title, _("%s, anniversary"), name);
            else
                snprintf(title, sizeof title, "%s", name);
            if (asprintf(&e->uid, "contact:%s:%s", u >= 0 ? b.c[k].p[u].value : name, WHAT[w]) < 0)
                e->uid = NULL;
            e->title = strdup(title);
            e->note = strdup("");
            if (!e->uid || !e->title || !e->note) {
                cal_event_free(e);
                continue;
            }
            e->allday = 1;
            e->start = e->end = cal_day(y ? y : 1904, m, d);    /* no year: from 1904 on (29 February too) */
            e->freq = REP_YEARLY, e->interval = 1;
            e->remind = remind;
            e->count_years = y != 0;                            /* "Anna (36)" */
            c->n++;
        }
    }
    sx_book_close(&b);
    return 1;
}

static int by_name(const void *a, const void *b)
{
    return strcasecmp(((const CalList *) a)->name, ((const CalList *) b)->name);
}

static SxApp *APP_FOR_COLOURS;

void cal_colours_from(SxApp *a)
{
    APP_FOR_COLOURS = a;
}

/* the i-th list's colour: the theme's accent turned round the colour wheel (same strength and
 * lightness, so they all suit the theme) */
void cal_next_colour(int i, char out[8])
{
    static const double HUE[] = { 140, 30, 210, 280, 90, 330, 180, 50, 240, 0 };     /* never the accent first: today and the holidays have it */
    char acc[8] = "#3584e4";
    if (APP_FOR_COLOURS) {
        const XRenderColor *c = &APP_FOR_COLOURS->theme.accent.color;
        snprintf(acc, sizeof acc, "#%02x%02x%02x", c->red >> 8, c->green >> 8, c->blue >> 8);
    }
    double h0 = 0;
    sx_color_hue(acc, &h0);
    double h = h0 + HUE[i % 10];
    while (h >= 360)
        h -= 360;
    if (!sx_color_at_hue(acc, h, out))
        snprintf(out, 8, "%s", acc);
}

static char UNREAD[256];

const char *cal_unread(void)
{
    return UNREAD;
}

int cal_load(CalList **out)
{
    *UNREAD = 0;
    char dir[1024];
    cal_dir(dir, sizeof dir);
    *out = NULL;
    DIR *d = opendir(dir);
    int n = 0, cap = 0;
    CalList *l = NULL;
    struct dirent *de;
    while (d && (de = readdir(d))) {
        size_t len = strlen(de->d_name);
        if (de->d_name[0] == '.' || len < 5 || strcasecmp(de->d_name + len - 4, ".ics"))
            continue;
        if (n == cap) {
            CalList *m = realloc(l, sizeof *m * (size_t) (cap = cap ? cap * 2 : 8));
            if (!m)
                break;
            l = m;
        }
        CalList *c = &l[n];
        memset(c, 0, sizeof *c);
        if ((size_t) snprintf(c->path, sizeof c->path, "%s/%s", dir, de->d_name) >= sizeof c->path)
            continue;                       /* a path that doesn't fit: left out, never a cut one */
        char *text = read_all(c->path, c->stamp);
        if (!text) {
            if (access(c->path, F_OK) == 0 || errno != ENOENT)      /* there, but not readable: said (not just gone) */
                snprintf(UNREAD, sizeof UNREAD, "%.250s", de->d_name);
            continue;
        }
        ics_read(text, c);
        free(text);
        if (!*c->name)                      /* no name inside: the file's */
            snprintf(c->name, sizeof c->name, "%.*s", (int) (len - 4 < 127 ? len - 4 : 127), de->d_name);
        if (!*c->colour)
            cal_next_colour(n, c->colour);
        c->hidden = hidden_has(de->d_name);
        n++;
    }
    if (d)
        closedir(d);
    CalList *m = realloc(l, sizeof *m * (size_t) (n + 1));
    if (m) {
        l = m;
        if (contacts_list(&l[n], n))
            n++;
    }
    qsort(l, (size_t) n, sizeof *l, by_name);
    *out = l;
    return n;
}

void cal_free(CalList *l, int n)
{
    for (int i = 0; i < n; i++) {
        for (int k = 0; k < l[i].n; k++)
            cal_event_free(&l[i].ev[k]);
        free(l[i].ev);
        free(l[i].head);
    }
    free(l);
}

int cal_stale(const CalList *l)
{
    struct stat st;
    long long now[3] = { -1, -1, -1 };
    if (!l->stamp[0])
        return 0;
    if (stat(l->path, &st) == 0)
        stamp_of(&st, now);
    return memcmp(now, l->stamp, sizeof now) != 0;
}

const char *cal_why(int err)
{
    return err == ESTALE ? _("This list was changed by another program and read anew. Please do it again.")
                         : strerror(err);
}

int cal_save(const CalList *l)
{
    if (l->readonly)                        /* the contact book's: slynxmail writes those */
        return EROFS;
    if (cal_stale(l))                       /* a sync program wrote it meanwhile: its dates stay */
        return ESTALE;
    char *text = ics_write(l);
    if (!text)
        return ENOMEM;
    char tmp[1100];
    if ((size_t) snprintf(tmp, sizeof tmp, "%s.slynxcal-new", l->path) >= sizeof tmp) {
        free(text);
        return ENAMETOOLONG;
    }
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0) {
        int e = errno;
        free(text);
        return e;
    }
    size_t len = strlen(text);
    ssize_t w = write(fd, text, len);
    int err = w == (ssize_t) len ? 0 : errno ? errno : EIO;
    if (!err && fsync(fd) != 0)
        err = errno;
    if (close(fd) != 0 && !err)
        err = errno;
    free(text);
    if (!err && rename(tmp, l->path) != 0)
        err = errno;
    if (err)
        unlink(tmp);
    return err;
}

/* a file name from a list's name: letters, digits, - and _ kept, the rest _, never two the same */
int cal_new_list(const char *name, const char *colour, char *path, size_t pn)
{
    char dir[1024], base[96];
    cal_dir(dir, sizeof dir);
    if (sx_mkdirs(dir, 0700) != 0)
        return errno ? errno : EIO;
    size_t k = 0;
    for (const char *p = name; *p && k + 1 < 64; p++)
        base[k++] = (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '-'
                        ? *p : '_';
    base[k] = 0;
    if (!k || strspn(base, "_") == k)
        snprintf(base, sizeof base, "list");
    for (int i = 1; i < 1000; i++) {
        int r = i == 1 ? snprintf(path, pn, "%s/%s.ics", dir, base) : snprintf(path, pn, "%s/%s-%d.ics", dir, base, i);
        if (r < 0 || (size_t) r >= pn)
            return ENAMETOOLONG;
        int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
        if (fd < 0) {
            if (errno == EEXIST)
                continue;
            return errno;
        }
        close(fd);
        CalList l = { 0 };
        snprintf(l.path, sizeof l.path, "%s", path);
        snprintf(l.name, sizeof l.name, "%s", name);
        snprintf(l.colour, sizeof l.colour, "%s", colour);
        int e = cal_save(&l);
        if (e)
            unlink(path);
        return e;
    }
    return EEXIST;
}

void cal_hidden_set(const CalList *l, int n)
{
    char v[4096] = "";
    size_t k = 0;
    for (int i = 0; i < n; i++) {
        if (!l[i].hidden)
            continue;
        const char *base = strrchr(l[i].path, '/');
        base = base ? base + 1 : l[i].path;
        if (k + strlen(base) + 2 >= sizeof v)
            break;
        k += (size_t) snprintf(v + k, sizeof v - k, "%s%s", k ? "," : "", base);
    }
    if (*v)
        sx_setting_put("cal", "hidden", v);
    else
        sx_setting_remove("cal", "hidden");
}
