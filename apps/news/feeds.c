/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The links: ~/.local/share/slynx/news/feeds.json, an array, everything about a link in it:
 *   { "link": "https://…", "name": "BBC World", "on": true, "colour": "auto",
 *     "categories": { "Daily news": 11, "Europe": -2 } }          the number: your votes for it in that category
 * Only link and categories have to be there. Without a name it's called what the feed calls itself (state.json, from the
 * first fetch); colour: "auto" or "#rrggbb". Written by slynxsys, by a vote and by hand in slynxedit: before each
 * change it's read anew, under a lock, and what isn't known here stays in it. None yet: slynx's prepared one. A list
 * that can't be read (a comma forgotten) is never written; feeds.good.json, its last good state, is used meanwhile. */
#define _GNU_SOURCE
#include "news.h"
#include "../../lib/slynx.h"
#include <fcntl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

static void in_dir(const char *name, char *out, size_t n)
{
    char dir[1000];
    news_dir(dir, sizeof dir);
    snprintf(out, n, "%s/%s", dir, name);
}

void news_feeds_path(char *out, size_t n)
{
    in_dir("feeds.json", out, n);
}

void news_cut(char *out, size_t n, const char *s)
{
    size_t l = strnlen(s, n - 1);
    if (s[l])
        while (l && ((unsigned char) s[l] & 0xc0) == 0x80)
            l--;
    memcpy(out, s, l);
    out[l] = 0;
}

int news_cat_off(const char *cat)
{
    char all[1000], *s = all, *one;
    const char *v = sx_setting_get("news", "off");
    snprintf(all, sizeof all, "%s", v ? v : "");
    while ((one = strsep(&s, ",")))
        if (!strcasecmp(sx_trim(one), cat))
            return 1;
    return 0;
}

int news_cats_on(const char *cats)
{
    char all[200], *s = all, *one;
    snprintf(all, sizeof all, "%s", cats);
    while ((one = strsep(&s, ",")))
        if (*(one = sx_trim(one)) && !news_cat_off(one))
            return 1;
    return 0;
}

void news_dir(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(out, n, "%s/slynx/news", x);
    else
        snprintf(out, n, "%s/.local/share/slynx/news", h ? h : "");
}

/* a "string" as JSON writes it */
static void put_string(FILE *f, const char *s)
{
    SxJson *j = sx_json_new_string(s);
    char *t = sx_json_write(j, 0);
    fputs(t ? t : "\"\"", f);
    free(t);
    sx_json_free(j);
}

static void put_value(FILE *f, const SxJson *v)
{
    char *t = sx_json_write(v, 0);
    fputs(t ? t : "null", f);
    free(t);
}

/* the list to read and change by hand: two lines a link, what it is, then its categories */
static int write_list(const SxJson *list, const char *name)
{
    static const char *const FIRST[] = { "link", "name", "on", "colour" };
    char path[1200], tmp[1220];
    in_dir(name, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.%d", path, (int) getpid());     /* two at once, each its own */
    FILE *f = sx_mkdirs_for(path, 0700) == 0 ? fopen(tmp, "we") : NULL;
    if (!f)
        return -1;
    fputs("[\n", f);
    for (size_t i = 0; i < sx_json_len(list); i++) {
        const SxJson *o = sx_json_at(list, i), *c = sx_json_get(o, "categories");
        if (!sx_json_is(o, SX_JSON_OBJECT)) {
            fputs("  ", f);
            put_value(f, o);
        } else {
            int n = 0;
            fputs("  { ", f);
            for (size_t k = 0; k < 4; k++)
                if (sx_json_get(o, FIRST[k])) {
                    fprintf(f, "%s\"%s\": ", n++ ? ", " : "", FIRST[k]);
                    put_value(f, sx_json_get(o, FIRST[k]));
                }
            for (size_t k = 0; k < sx_json_len(o); k++) {       /* what somebody else put in */
                const char *key = sx_json_key_at(o, k);
                int known = !strcmp(key, "categories");
                for (size_t x = 0; x < 4; x++)
                    known |= !strcmp(key, FIRST[x]);
                if (known)
                    continue;
                fputs(n++ ? ", " : "", f);
                put_string(f, key);
                fputs(": ", f);
                put_value(f, sx_json_at(o, k));
            }
            if (sx_json_is(c, SX_JSON_OBJECT)) {
                fprintf(f, "%s\"categories\": {", n ? ",\n    " : "");
                for (size_t k = 0; k < sx_json_len(c); k++) {
                    fputs(k ? ", " : " ", f);
                    put_string(f, sx_json_key_at(c, k));
                    fputs(": ", f);
                    put_value(f, sx_json_at(c, k));
                }
                fputs(" }", f);
            } else if (c) {
                fprintf(f, "%s\"categories\": ", n ? ",\n    " : "");
                put_value(f, c);
            }
            fputs(" }", f);
        }
        fputs(i + 1 < sx_json_len(list) ? ",\n" : "\n", f);
    }
    fputs("]\n", f);
    int bad = ferror(f);
    if (fclose(f) || bad || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

/* the list as it is now; bad: the line where it can't be read (then NULL) */
static SxJson *read_list(int *bad)
{
    char path[1200];
    SxJsonError e = { 0 };
    *bad = 0;
    in_dir("feeds.json", path, sizeof path);
    int mine = access(path, F_OK) == 0;
    SxJson *j = sx_json_read_file(mine ? path : SLYNX_DATADIR "/news-feeds.json", &e);
    if (j && !sx_json_is(j, SX_JSON_ARRAY)) {
        sx_json_free(j);
        j = NULL;
        e.line = 1;
    }
    if (!j && mine)
        *bad = e.line > 0 ? e.line : 1;
    return j ? j : mine ? NULL : sx_json_new_array();
}

static int lock_list(void)
{
    char path[1200];
    in_dir("feeds.lock", path, sizeof path);
    int fd = sx_mkdirs_for(path, 0700) == 0 ? open(path, O_CREAT | O_RDWR | O_CLOEXEC, 0600) : -1;
    if (fd >= 0 && flock(fd, LOCK_EX) != 0) {
        close(fd);
        fd = -1;
    }
    return fd;
}

static int is_link(const char *u)
{
    return (!strncasecmp(u, "https://", 8) || !strncasecmp(u, "http://", 7)) && !u[strcspn(u, " \t\r\n\"<>")] && strlen(u) < 1000;
}

/* the name of category x as slynx shows it: cut to 79 bytes, no comma in it */
static char *cat_name(const SxJson *c, size_t x, char out[80])
{
    news_cut(out, 80, sx_json_is(c, SX_JSON_OBJECT) ? sx_json_key_at(c, x) : sx_json_str_or(sx_json_at(c, x), ""));
    for (char *p = out; *p; p++)
        if (*p == ',')
            *p = ' ';
    return sx_trim(out);
}

int news_feeds_load(NewsFeed **out, int *bad)
{
    char path[1200], good[1200];
    int n = 0, wrong;
    struct stat a, b;
    SxJson *list = read_list(&wrong), *state = news_state();
    *out = NULL;
    if (bad)
        *bad = wrong;
    in_dir("feeds.json", path, sizeof path);
    in_dir("feeds.good.json", good, sizeof good);
    if (wrong)
        list = sx_json_read_file(good, NULL);
    else if (stat(path, &a) == 0 && (stat(good, &b) != 0 || b.st_mtim.tv_sec < a.st_mtim.tv_sec ||
                                     (b.st_mtim.tv_sec == a.st_mtim.tv_sec && b.st_mtim.tv_nsec < a.st_mtim.tv_nsec)))
        write_list(list, "feeds.good.json");
    for (size_t i = 0; i < sx_json_len(list); i++) {
        const SxJson *o = sx_json_at(list, i), *c = sx_json_get(o, "categories"), *s;
        const char *u = sx_json_str_or(sx_json_get(o, "link"), ""), *name = sx_json_str_or(sx_json_get(o, "name"), ""),
                   *colour = sx_json_str_or(sx_json_get(o, "colour"), "");
        double r, g, bl;
        int k = 0;
        if (!is_link(u))
            continue;
        NewsFeed *more = realloc(*out, (size_t) (n + 1) * sizeof *more), *f;
        if (!more)
            break;
        *out = more;
        f = &more[n];
        memset(f, 0, sizeof *f);
        s = sx_json_get(state, u);
        snprintf(f->url, sizeof f->url, "%s", u);
        snprintf(f->was, sizeof f->was, "%s", u);
        f->on = sx_json_bool(sx_json_get(o, "on"), 1);
        for (size_t x = 0; x < sx_json_len(c) && k < NEWS_CATS; x++) {
            char room[80], *cat = cat_name(c, x, room);
            size_t l = strlen(f->cats);
            if (!*cat || l + strlen(cat) + 3 >= sizeof f->cats)
                continue;
            snprintf(f->cats + l, sizeof f->cats - l, "%s%s", l ? ", " : "", cat);
            f->votes[k++] = (int) sx_json_int(sx_json_at(c, x), 0);
        }
        snprintf(f->had, sizeof f->had, "%s", f->cats);
        f->named = *name != 0;
        news_cut(f->name, sizeof f->name, f->named ? name : sx_json_str_or(sx_json_get(s, "name"), ""));
        if (!*f->name) {
            const char *host = strstr(u, "://") + 3;
            snprintf(f->name, sizeof f->name, "%.*s", (int) strcspn(host, "/:?#"), host);
        }
        if (sx_color_parts(colour, &r, &g, &bl))
            snprintf(f->colour, sizeof f->colour, "%.7s", colour);
        else
            snprintf(f->colour, sizeof f->colour, "%d", (int) sx_json_int(sx_json_get(s, "hue"), n));
        n++;
    }
    sx_json_free(list);
    sx_json_free(state);
    return n;
}

int news_feed_votes(const NewsFeed *f, const char *cat)
{
    char all[200], *s = all, *one;
    snprintf(all, sizeof all, "%s", f->cats);
    for (int k = 0; k < NEWS_CATS && (one = strsep(&s, ",")); k++)
        if (!strcasecmp(sx_trim(one), cat))
            return f->votes[k];
    return 0;
}

int news_cat_in(const char *cats, const char *cat)
{
    char all[200], *s = all, *one;
    snprintf(all, sizeof all, "%s", cats);
    while ((one = strsep(&s, ",")))
        if (!strcasecmp(sx_trim(one), cat))
            return 1;
    return 0;
}

void news_feed_cats(NewsFeed *f, const char *cats)
{
    NewsFeed old = *f;
    char all[200], *s = all, *one;
    int k = 0;
    snprintf(all, sizeof all, "%s", cats);
    *f->cats = 0;
    memset(f->votes, 0, sizeof f->votes);
    while (k < NEWS_CATS && (one = strsep(&s, ","))) {
        size_t l = strlen(f->cats);
        if (!*(one = sx_trim(one)) || news_cat_in(f->cats, one) || l + strlen(one) + 3 >= sizeof f->cats)
            continue;
        snprintf(f->cats + l, sizeof f->cats - l, "%s%s", l ? ", " : "", one);
        f->votes[k++] = news_feed_votes(&old, one);
    }
    if (!*f->cats) {
        strcpy(f->cats, NEWS_GENERAL);
        f->votes[0] = news_feed_votes(&old, NEWS_GENERAL);
    }
}

/* the categories of a link in the list, changed as slynxsys changed them; a vote or a category that came meanwhile stays */
static SxJson *new_cats(const SxJson *c, const NewsFeed *f)
{
    SxJson *out = sx_json_new_object();
    char all[200], *s = all, *one, room[80], have[80];
    for (size_t x = 0; x < sx_json_len(c); x++) {
        const char *cat = cat_name(c, x, room);
        if (*cat && (news_cat_in(f->cats, cat) || !news_cat_in(f->had, cat)))
            sx_json_set(out, cat, sx_json_new_int(sx_json_int(sx_json_at(c, x), 0)));
    }
    snprintf(all, sizeof all, "%s", f->cats);
    while ((one = strsep(&s, ","))) {
        int there = !*(one = sx_trim(one)) || news_cat_in(f->had, one);
        for (size_t x = 0; !there && x < sx_json_len(out); x++)
            there = !strcasecmp(cat_name(out, x, have), one);
        if (!there)
            sx_json_set(out, one, sx_json_new_int(0));
    }
    if (!sx_json_len(out))
        sx_json_set(out, NEWS_GENERAL, sx_json_new_int(0));
    return out;
}

static SxJson *find_link(SxJson *list, const char *u)
{
    for (size_t i = 0; i < sx_json_len(list); i++)
        if (!strcmp(sx_json_str_or(sx_json_get(sx_json_at(list, i), "link"), ""), u))
            return sx_json_at(list, i);
    return NULL;
}

int news_feeds_save(const NewsFeed *f, int n)
{
    int fd = lock_list(), bad;
    SxJson *list = fd >= 0 ? read_list(&bad) : NULL;
    SxJson *left = list ? sx_json_new_array() : NULL;
    for (size_t k = 0; k < sx_json_len(list); k++) {        /* without those deleted */
        const SxJson *o = sx_json_at(list, k);
        int i = 0;
        while (i < n && !(f[i].gone && *f[i].was && !strcmp(f[i].was, sx_json_str_or(sx_json_get(o, "link"), ""))))
            i++;
        if (i == n)
            sx_json_push(left, sx_json_copy(o));
    }
    sx_json_free(list);
    list = left;
    for (int i = 0; list && i < n; i++) {       /* the votes and what else is in it stay as the list has them now */
        if (f[i].gone)
            continue;
        SxJson *o = *f[i].was ? find_link(list, f[i].was) : NULL;
        if (!o) {
            if (*f[i].was)
                continue;                       /* taken out by hand meanwhile */
            char all[200], *s = all, *one;
            SxJson *c = sx_json_new_object();
            o = sx_json_new_object();
            snprintf(all, sizeof all, "%s", f[i].cats);
            while ((one = strsep(&s, ",")))
                if (*(one = sx_trim(one)))
                    sx_json_set(c, one, sx_json_new_int(0));
            sx_json_set(o, "categories", c);
            sx_json_push(list, o);
        } else if (strcmp(f[i].cats, f[i].had))
            sx_json_set(o, "categories", new_cats(sx_json_get(o, "categories"), &f[i]));
        sx_json_set(o, "link", sx_json_new_string(f[i].url));
        if (f[i].named)
            sx_json_set(o, "name", sx_json_new_string(f[i].name));
        sx_json_set(o, "on", sx_json_new_bool(f[i].on));
        sx_json_set(o, "colour", sx_json_new_string(*f[i].colour == '#' ? f[i].colour : "auto"));
    }
    int r = list ? write_list(list, "feeds.json") : -1;
    sx_json_free(list);
    if (fd >= 0)
        close(fd);
    return r;
}

int news_feeds_vote(const char *source, const SxJson *cats, int by)
{
    NewsFeed *f;
    int n = news_feeds_load(&f, NULL), i = 0, bad, r = -1, fd = lock_list();
    SxJson *list = fd >= 0 ? read_list(&bad) : NULL, *o = NULL, *c;
    while (i < n && strcmp(f[i].name, source))
        i++;
    if (list && i < n && (o = find_link(list, f[i].url))) {
        c = sx_json_get(o, "categories");
        for (size_t k = 0; sx_json_is(c, SX_JSON_OBJECT) && k < sx_json_len(cats); k++) {
            const char *cat = sx_json_str_or(sx_json_at(cats, k), "");
            for (size_t x = 0; x < sx_json_len(c); x++)
                if (!strcasecmp(sx_json_key_at(c, x), cat)) {
                    sx_json_set(c, sx_json_key_at(c, x), sx_json_new_int(sx_json_int(sx_json_at(c, x), 0) + by));
                    break;
                }
        }
        r = write_list(list, "feeds.json");
    }
    sx_json_free(list);
    if (fd >= 0)
        close(fd);
    free(f);
    return r;
}

SxJson *news_votes(void)
{
    NewsFeed *f;
    int n = news_feeds_load(&f, NULL);
    SxJson *all = sx_json_new_object();
    for (int i = 0; i < n; i++) {
        char cats[200], *s = cats, *one;
        snprintf(cats, sizeof cats, "%s", f[i].cats);
        for (int k = 0; k < NEWS_CATS && (one = strsep(&s, ",")); k++) {
            one = sx_trim(one);
            if (!f[i].votes[k])
                continue;
            if (!sx_json_get(all, one))
                sx_json_set(all, one, sx_json_new_object());
            sx_json_set(sx_json_get(all, one), f[i].name, sx_json_new_int(f[i].votes[k]));
        }
    }
    free(f);
    return all;
}

void news_colour(SxApp *a, const char *colour, char out[8])
{
    char accent[8];
    double r, g, b, hue = 0;
    if (sx_color_parts(colour, &r, &g, &b)) {
        snprintf(out, 8, "%.7s", colour);
        return;
    }
    sx_color_hex(&a->theme.accent, accent);
    if (sx_color_parts(accent, &r, &g, &b) && fmax(r, fmax(g, b)) - fmin(r, fmin(g, b)) < 0.25)
        snprintf(accent, sizeof accent, "#4f86c6");     /* a grey accent: every medium would be the same grey */
    sx_color_hue(accent, &hue);
    if (!sx_color_at_hue(accent, hue + atoi(colour) * 137.508, out))
        snprintf(out, 8, "#4f86c6");
}

SxJson *news_state(void)
{
    char dir[1000], path[1100];
    news_dir(dir, sizeof dir);
    snprintf(path, sizeof path, "%s/state.json", dir);
    SxJson *j = sx_json_read_file(path, NULL);
    if (sx_json_is(j, SX_JSON_OBJECT))
        return j;
    sx_json_free(j);
    return sx_json_new_object();
}
