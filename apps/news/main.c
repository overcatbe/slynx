/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnews: news from your feeds (RSS, Atom), collected on this computer.
 *   slynxnews                                 the window
 *   slynxnews --fetch                         every feed that's on, what's new into the list (cron does it)
 *   slynxnews --cron-sync                     the crontab as "collect" and "hours" in ~/.config/slynx/news say (slynxsys)
 *   slynxnews --search [WORDS] [--category C] [--days N] [--most N] [--bytes N] [--best-voted] [--json]
 *                                             the list, for people and for AIs
 * state.json beside the list: each feed's ETag, date and newest entry, so an unchanged one isn't sent again. */
#define _GNU_SOURCE
#include "news.h"
#include "../aicovesx/buf.h"
#include "../../lib/slynx.h"
#include <errno.h>
#include <fcntl.h>
#include <langinfo.h>
#include <locale.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/file.h>
#include <unistd.h>

#define FEED_MOST "10000000"            /* bytes; less than sx_run keeps */
#define AGENT "slynxnews (RSS reader)"

/* one header of the answer ("etag"), the last there is (after a redirect) */
static void header(const char *all, const char *name, char *out, size_t n)
{
    char line[1200];
    size_t l = strlen(name);
    *out = 0;
    while (sx_next_line(&all, line, sizeof line)) {
        if (!strncasecmp(line, "HTTP/", 5))
            *out = 0;
        if (!strncasecmp(line, name, l) && line[l] == ':')
            snprintf(out, n, "%s", sx_trim(line + l + 1));
    }
}

static void why_not(int code, char *why, size_t n)      /* curl's exit code */
{
    snprintf(why, n, "%s", code == 6 ? "no such site" : code == 28 ? "no answer" : code == 63 ? "too big" : "not reached");
}

static const char *no_way(int ok)               /* news_outside's answer */
{
    return ok == -2 ? "write its name with xn--, as the browser copies it" : ok < 0 ? "no such site" : "leads into your own network";
}

/* the feed at url into the file body, the answer's headers into heads (NULL: not wanted); tag, since: headers to send ("").
 * A redirect is followed by hand: a feed from outside may not lead into this computer's own network, one that is there
 * itself may. The site's answer (200, 304 …), 0: why says it */
static int download(const char *url, const char *tag, const char *since, const char *heads, const char *body, char *why, size_t wn)
{
    char at[2000], pin[700], to[2000];
    int ok = news_outside(url, pin, sizeof pin), outside = ok == 1;     /* 0: in the own network, the user's own choice */
    snprintf(at, sizeof at, "%s", url);
    *why = 0;
    if (ok < 0) {
        snprintf(why, wn, "%s", no_way(ok));
        return 0;
    }
    for (int hop = 0; hop < 6; hop++) {
        char *argv[40] = { "curl", "-sg", "--compressed", "--proto", "=http,https", "--connect-timeout", "10", "--max-time", "30",
                           "--max-filesize", FEED_MOST, "-A", AGENT, "-o", (char *) body, "-w", "%{http_code} %{redirect_url}" };
        int n = 17;
        char *out = NULL;
        if (heads)
            argv[n++] = "-D", argv[n++] = (char *) heads;
        if (*tag)
            argv[n++] = "-H", argv[n++] = (char *) tag;
        if (*since)
            argv[n++] = "-H", argv[n++] = (char *) since;
        if (*pin)
            argv[n++] = "--resolve", argv[n++] = pin;
        argv[n++] = "--";
        argv[n++] = at;
        argv[n] = NULL;
        unlink(body);
        int code = sx_run(argv, NULL, NULL, SX_RUN_QUIET, &out), status = out ? atoi(out) : 0;
        const char *sp = out ? strchr(out, ' ') : NULL;
        snprintf(to, sizeof to, "%s", sp ? sp + 1 : "");
        sx_run_free(out);
        if (code != 0 || !status) {
            why_not(code, why, wn);
            return 0;
        }
        if (!*to || status < 300 || status >= 400 || status == 304) {
            if (status >= 400)
                snprintf(why, wn, "%d", status);
            return status >= 400 ? 0 : status;
        }
        if (outside && (ok = news_outside(to, pin, sizeof pin)) != 1) {
            snprintf(why, wn, "%s", no_way(ok));
            return 0;
        }
        snprintf(at, sizeof at, "%s", to);
    }
    snprintf(why, wn, "too many redirects");
    return 0;
}

/* why: "" fine; how many entries were new */
static int fetch(NewsFeed *f, SxJson *state, SxJson **list, time_t now, char *why, size_t wn)
{
    SxJson *old = sx_json_get(state, f->url), *st = old ? sx_json_copy(old) : sx_json_new_object();
    char tag[420] = "", since[200] = "", heads[1100], body[1100];
    const char *e = sx_json_str(sx_json_get(st, "etag")), *m = sx_json_str(sx_json_get(st, "modified"));
    if (e && *e)
        snprintf(tag, sizeof tag, "If-None-Match: %s", e);
    if (m && *m)
        snprintf(since, sizeof since, "If-Modified-Since: %s", m);
    char dir[1000];
    news_dir(dir, sizeof dir);
    snprintf(heads, sizeof heads, "%s/headers", dir);
    snprintf(body, sizeof body, "%s/feed", dir);
    int fresh = 0, status = download(f->url, tag, since, heads, body, why, wn);
    if (status && status != 304) {
        size_t len = 0;
        char *text = file_bytes(body, &len);    /* a file, not sx_run's text: UTF-16 has zero bytes */
        char title[60];
        SxJson *all = news_parse(text, len, f->url, title, sizeof title);
        free(text);
        if (!all)
            snprintf(why, wn, "not a feed");
        else {
            if (!sx_json_get(st, "name")) {     /* the first time: what it calls itself, a hue of its own */
                char name[80], cat[30];
                long long hue = -1;
                int taken = 0;
                news_cut(name, sizeof name, *title ? title : f->name);
                for (size_t i = 0; i < sx_json_len(state); i++) {
                    const SxJson *o = sx_json_at(state, i);
                    long long h = sx_json_int(sx_json_get(o, "hue"), -1);
                    hue = h > hue ? h : hue;
                    taken |= !strcmp(sx_json_str_or(sx_json_get(o, "name"), ""), name);
                }
                if (taken) {                    /* "BBC News" is what all of the BBC's are called */
                    news_cut(name, 42, *title ? title : f->name);
                    news_cut(cat, sizeof cat, f->cats);
                    cat[strcspn(cat, ",")] = 0;
                    size_t l = strlen(name);
                    snprintf(name + l, sizeof name - l, " · %s", cat);
                }
                sx_json_set(st, "name", sx_json_new_string(name));
                sx_json_set(st, "hue", sx_json_new_int(hue + 1));
                if (!f->named)
                    snprintf(f->name, sizeof f->name, "%s", name);
            }
            time_t newest = 0;
            SxJson *undated = sx_json_new_object();
            for (size_t i = 0; i < sx_json_len(all); i++) {
                SxJson *o = sx_json_at(all, i);
                time_t t = (time_t) sx_json_int(sx_json_get(o, "time"), 0);
                if (t <= 0 || t > now) {    /* no date, or tomorrow's: when it was seen first */
                    const char *u = sx_json_str_or(sx_json_get(o, "url"), "");
                    t = (time_t) sx_json_int(sx_json_get(sx_json_get(st, "undated"), u), now);
                    sx_json_set(undated, u, sx_json_new_int(t));
                    sx_json_set(o, "time", sx_json_new_int(t));
                }
                newest = t > newest ? t : newest;
            }
            sx_json_set(st, "undated", undated);
            fresh = news_merge(list, all, f, now);
            if (newest)
                sx_json_set(st, "newest", sx_json_new_int(newest));
            char *h = NULL;
            FILE *hf = fopen(heads, "re");
            char buf[16384];
            size_t k = hf ? fread(buf, 1, sizeof buf - 1, hf) : 0;
            buf[k] = 0;
            if (hf)
                fclose(hf);
            h = buf;
            header(h, "etag", tag, 400);
            header(h, "last-modified", since, 160);
            sx_json_set(st, "etag", sx_json_new_string(tag));
            sx_json_set(st, "modified", sx_json_new_string(since));
        }
        sx_json_free(all);
    }
    unlink(heads);
    unlink(body);
    sx_json_set(st, "asked", sx_json_new_int(now));
    sx_json_set(st, "error", sx_json_new_string(why));
    sx_json_set(state, f->url, st);
    return fresh;
}

static int fetch_main(void)
{
    char dir[1000], lock[1100], path[1100], tmp[1120];
    news_dir(dir, sizeof dir);
    snprintf(lock, sizeof lock, "%s/lock", dir);
    snprintf(path, sizeof path, "%s/state.json", dir);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (sx_mkdirs(dir, 0700) != 0) {
        fprintf(stderr, "slynxnews: %s: %s\n", dir, strerror(errno));
        return 1;
    }
    int fd = open(lock, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB) != 0) {
        fprintf(stderr, "slynxnews: another --fetch is running\n");
        return 1;
    }
    NewsFeed *f;
    int wrong, n = news_feeds_load(&f, &wrong), bad = 0, on = 0;
    if (wrong)
        fprintf(stderr, "slynxnews: feeds.json, line %d: can't be read, the last good list is used\n", wrong);
    SxJson *list = news_load(), *state = sx_json_read_file(path, NULL);
    if (!sx_json_is(state, SX_JSON_OBJECT)) {
        sx_json_free(state);
        state = sx_json_new_object();
    }
    if (!sx_json_len(list)) {               /* the list is gone: nothing is "unchanged" */
        sx_json_free(state);
        state = sx_json_new_object();
    }
    time_t now = time(NULL);
    news_tidy(&list, f, n);
    for (int i = 0; i < n; i++) {
        if (!f[i].on || !news_cats_on(f[i].cats))
            continue;
        char why[80];
        int fresh = fetch(&f[i], state, &list, now, why, sizeof why);
        on++;
        bad += *why != 0;
        printf("%-28s ", f[i].name);
        if (*why)
            printf("%s\n", why);
        else
            printf("%d new\n", fresh);
    }
    news_trim(&list);
    int err = news_save(list), pictures = err ? 0 : news_pictures_fetch(list);
    if (sx_json_write_file(tmp, state, 0) != 0 || rename(tmp, path) != 0)
        err = -1;
    if (err)
        fprintf(stderr, "slynxnews: %s: can't be written\n", dir);
    printf("%d feeds, %d failed, %zu entries, %d new pictures\n", on, bad, sx_json_len(list), pictures);
    sx_json_free(list);
    sx_json_free(state);
    free(f);
    close(fd);
    return err || (on && bad == on);
}

#define MARK "# slynxnews"

/* one line of ours, every other as it is. The minute is this computer's own: not every slynx asks the BBC at the full
 * hour. SLYNXNEWS_CRONTAB: a file instead (tests) */
static int cron_main(void)
{
    char self[1100], host[200] = "", line[1400] = "";
    int hours = sx_setting_int("news", "hours", 3, 1, 24);
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    if (k <= 0 || strchr((self[k] = 0, self), '\'') || strchr(self, '%'))
        return 1;
    if (sx_setting_bool("news", "collect", 0)) {
        char when[40];
        unsigned minute = getuid();
        gethostname(host, sizeof host - 1);
        for (const char *p = host; *p; p++)
            minute = minute * 31 + (unsigned char) *p;
        minute %= 60;
        if (hours == 1)
            snprintf(when, sizeof when, "%u * * * *", minute);
        else if (hours == 24)
            snprintf(when, sizeof when, "%u 6 * * *", minute);
        else
            snprintf(when, sizeof when, "%u */%d * * *", minute, hours);
        snprintf(line, sizeof line, "%s '%s' --fetch >/dev/null 2>&1 " MARK "\n", when, self);
    }
    if (sx_crontab_set(MARK, line, getenv("SLYNXNEWS_CRONTAB")) != 0) {
        fprintf(stderr, "slynxnews: the crontab can't be read or written, nothing changed\n");
        return 1;
    }
    return 0;
}

static void categories_say(void)                /* asked for one there isn't: those there are */
{
    NewsFeed *f;
    char seen[2000] = "";
    int n = news_feeds_load(&f, NULL);
    for (int i = 0; i < n; i++) {
        char all[200], one[90], *s = all, *c;
        snprintf(all, sizeof all, "%s", f[i].cats);
        while ((c = strsep(&s, ","))) {
            snprintf(one, sizeof one, "%s\n", sx_trim(c));
            const char *at = strstr(seen, one);     /* a whole line: "East" isn't "Middle East" */
            while (at && at > seen && at[-1] != '\n')
                at = strstr(at + 1, one);
            if (one[0] != '\n' && !at && !news_cat_off(sx_trim(c)) && strlen(seen) + strlen(one) < sizeof seen)
                strcat(seen, one);
        }
    }
    free(f);
    printf("The categories are:\n%s", seen);
}

static int search_main(int argc, char **argv)
{
    char words[400] = "";
    NewsAsk a = { .words = words, .most = 20 };
    int json = 0;
    int only_words = 0;
    size_t bytes = 0, said = 0;             /* no longer than this, in whole entries; 0: all */
    for (int i = 2; i < argc; i++) {
        if (!only_words && !strcmp(argv[i], "--"))      /* the rest is words, whatever it looks like */
            only_words = 1;
        else if (only_words) {
            size_t l = strlen(words);
            snprintf(words + l, sizeof words - l, "%s%s", l ? " " : "", argv[i]);
        } else if (!strcmp(argv[i], "--category") && i + 1 < argc)
            a.cat = argv[++i];
        else if (!strcmp(argv[i], "--days") && i + 1 < argc)
            a.days = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--most") && i + 1 < argc)
            a.most = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--bytes") && i + 1 < argc)
            bytes = (size_t) strtoul(argv[++i], NULL, 10);
        else if (!strcmp(argv[i], "--best-voted"))
            a.voted = 1;
        else if (!strcmp(argv[i], "--json"))
            json = 1;
        else {
            size_t l = strlen(words);
            snprintf(words + l, sizeof words - l, "%s%s", l ? " " : "", argv[i]);
        }
    }
    SxJson *list = news_load(), *r = news_find(list, &a, time(NULL));
    if (a.partly)                           /* first: a model believes what it reads first */
        fputs("No entry has all these words. These have the most of them:\n\n", json ? stderr : stdout);
    if (json) {
        char *t = sx_json_write(r, 1);
        puts(t ? t : "[]");
        free(t);
    } else
        for (size_t i = 0; i < sx_json_len(r); i++) {
            const SxJson *o = sx_json_at(r, i), *c = sx_json_get(o, "cats"), *also = sx_json_get(o, "also");
            char *entry = NULL;
            size_t len = 0;
            FILE *e = open_memstream(&entry, &len);
            if (!e)
                break;
            time_t t = (time_t) sx_json_int(sx_json_get(o, "time"), 0);
            char when[80];
            struct tm tm;
            localtime_r(&t, &tm);
            strftime(when, sizeof when, "%a %d %b %Y %H:%M", &tm);
            fprintf(e, "%zu. %s\n%s, %s", i + 1, sx_json_str_or(sx_json_get(o, "title"), ""), sx_json_str_or(sx_json_get(o, "source"), ""),
                   when);
            for (size_t k = 0; k < sx_json_len(c); k++)
                fprintf(e, "%s%s", k ? ", " : " | ", sx_json_str_or(sx_json_at(c, k), ""));
            for (size_t k = 0; k < sx_json_len(also); k++)
                fprintf(e, "%s%s", k ? ", " : " | also: ", sx_json_str_or(sx_json_at(also, k), ""));
            const char *teaser = sx_json_str_or(sx_json_get(o, "teaser"), "");
            fprintf(e, "\n%s\n%s%s\n", sx_json_str_or(sx_json_get(o, "url"), ""), teaser, *teaser ? "\n" : "");
            fclose(e);
            int fits = !bytes || !i || said + len <= bytes;
            if (fits)
                fputs(entry, stdout);
            free(entry);
            if (!fits) {
                printf("%zu more entries are left out, there was no room for them.\n", sx_json_len(r) - i);
                break;
            }
            said += len;
        }
    if (!json && !sx_json_len(r))
        puts(sx_json_len(list) ? "Nothing found." : "No news collected yet.");
    if (!json && !sx_json_len(r) && a.cat && *a.cat)
        categories_say();
    sx_json_free(r);
    sx_json_free(list);
    return 0;
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxnews"))
        return 0;
    if (!setlocale(LC_CTYPE, "") || strcasecmp(nl_langinfo(CODESET), "UTF-8"))     /* capitals of every script */
        setlocale(LC_CTYPE, "C.UTF-8");
    if (argc == 1)
        return window_main();
    if (argc == 2 && !strcmp(argv[1], "--fetch"))
        return fetch_main();
    if (argc == 2 && !strcmp(argv[1], "--cron-sync"))
        return cron_main();
    if (argc >= 2 && !strcmp(argv[1], "--search"))
        return search_main(argc, argv);
    fprintf(stderr, "usage: slynxnews | --fetch | --search [WORDS] [--category C] [--days N] [--most N] [--bytes N] [--best-voted] [--json] [-- WORDS]\n");
    return 2;
}
