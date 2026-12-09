/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your lists of dates: one .ics file each in ~/.local/share/slynx/calendar/ (XDG_DATA_HOME), its
 * name and colour inside it (X-WR-CALNAME, X-APPLE-CALENDAR-COLOR: other calendars read them too).
 * Which are hidden: ~/.config/slynx/cal, hidden = a.ics,b.ics. A list is written whole into a
 * temporary file beside it, then renamed over it: a crash never leaves half a list. */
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

static char *read_all(const char *path)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return NULL;
    size_t cap = 65536, n = 0;
    char *s = malloc(cap);
    while (s) {
        size_t r = fread(s + n, 1, cap - n - 1, f);
        n += r;
        if (r == 0)
            break;
        if (n + 1 >= cap) {
            if (cap >= (size_t) 64 << 20)   /* 64 MB: not a list of dates */
                break;
            char *m = realloc(s, cap *= 2);
            if (!m) {
                free(s);
                s = NULL;
                break;
            }
            s = m;
        }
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

int cal_load(CalList **out)
{
    char dir[1024];
    cal_dir(dir, sizeof dir);
    *out = NULL;
    DIR *d = opendir(dir);
    if (!d)
        return 0;
    int n = 0, cap = 0;
    CalList *l = NULL;
    struct dirent *de;
    while ((de = readdir(d))) {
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
        char *text = read_all(c->path);
        if (!text)
            continue;
        ics_read(text, c);
        free(text);
        if (!*c->name)                      /* no name inside: the file's */
            snprintf(c->name, sizeof c->name, "%.*s", (int) (len - 4 < 127 ? len - 4 : 127), de->d_name);
        if (!*c->colour)
            cal_next_colour(n, c->colour);
        c->hidden = hidden_has(de->d_name);
        n++;
    }
    closedir(d);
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

int cal_save(const CalList *l)
{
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
