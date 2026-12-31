/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The collected list: ~/.local/share/slynx/news/news.json, an array, newest first, of
 *   {"title","teaser","url","image","time","source","cats":[…]}
 * One article is one entry, whatever feeds bring it: its address without what only counts readers is the key, the
 * categories come together. The votes are in the list of links (feeds.c); voted.json beside it says which entry was voted
 * for, so a second click takes it back: {"url":{"v":1,"cats":[…]}}. */
#define _GNU_SOURCE
#include "news.h"
#include "../../lib/slynx.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <wctype.h>
#include <unistd.h>

static const char *str(const SxJson *o, const char *key)
{
    return sx_json_str_or(sx_json_get(o, key), "");
}

static time_t time_of(const SxJson *o)
{
    return (time_t) sx_json_int(sx_json_get(o, "time"), 0);
}

void news_clean_url(const char *url, char *out, size_t n)
{
    static const char *const COUNTS[] = { "utm_", "at_", "fbclid", "gclid", "ftag", "cmpid", "ns_", "partner=rss", "ref=rss",
                                          "traffic_source", "smid=", "maca=" };
    size_t base = strcspn(url, "?#");
    snprintf(out, n, "%.*s", (int) base, url);
    if (url[base] != '?')
        return;
    char sep = '?';
    for (const char *p = url + base + 1; *p && *p != '#';) {
        size_t l = strcspn(p, "&#"), used = strlen(out);
        int drop = !l;
        for (size_t i = 0; i < sizeof COUNTS / sizeof *COUNTS; i++)
            drop |= !strncasecmp(p, COUNTS[i], strlen(COUNTS[i]));
        if (!drop && used + l + 2 < n) {
            snprintf(out + used, n - used, "%c%.*s", sep, (int) l, p);
            sep = '&';
        }
        p += l + (p[l] == '&');
    }
}

static void list_path(const char *name, char *out, size_t n)
{
    char dir[1100];
    news_dir(dir, sizeof dir);
    snprintf(out, n, "%s/%s", dir, name);
}

SxJson *news_load(void)
{
    char path[1200];
    list_path("news.json", path, sizeof path);
    SxJson *j = sx_json_read_file(path, NULL);
    if (sx_json_is(j, SX_JSON_ARRAY))
        return j;
    sx_json_free(j);
    return sx_json_new_array();
}

int news_save(const SxJson *list)
{
    char path[1200], tmp[1220];
    list_path("news.json", path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (sx_mkdirs_for(path, 0700) != 0 || sx_json_write_file(tmp, list, 0) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static int has_cat(const SxJson *o, const char *cat)
{
    const SxJson *c = sx_json_get(o, "cats");
    for (size_t i = 0; i < sx_json_len(c); i++)
        if (!strcasecmp(sx_json_str_or(sx_json_at(c, i), ""), cat))
            return 1;
    return 0;
}

static void add_cats(SxJson *o, const char *cats)
{
    char all[200], *s = all, *one;
    snprintf(all, sizeof all, "%s", cats);
    if (!sx_json_get(o, "cats"))
        sx_json_set(o, "cats", sx_json_new_array());
    while ((one = strsep(&s, ",")))
        if (*(one = sx_trim(one)) && !has_cat(o, one))
            sx_json_push(sx_json_get(o, "cats"), sx_json_new_string(one));
}

void news_tidy(SxJson **list, const NewsFeed *f, int n)
{
    SxJson *out = sx_json_new_array();
    for (size_t i = 0; n && i < sx_json_len(*list); i++) {
        SxJson *o = sx_json_at(*list, i), *stay = sx_json_new_array();
        const SxJson *c = sx_json_get(o, "cats");
        for (size_t x = 0; x < sx_json_len(c); x++) {
            const char *cat = sx_json_str_or(sx_json_at(c, x), "");
            int k = 0;
            while (k < n && !news_cat_in(f[k].cats, cat))
                k++;
            if (k < n)
                sx_json_push(stay, sx_json_new_string(cat));
        }
        int left = sx_json_len(stay) > 0;
        sx_json_set(o, "cats", stay);
        for (int k = 0; !left && k < n; k++)
            if (!strcmp(f[k].name, str(o, "source"))) {
                add_cats(o, f[k].cats);
                left = 1;
            }
        if (left)
            sx_json_push(out, sx_json_copy(o));
    }
    if (!n) {                               /* no links at all: nothing to go by */
        sx_json_free(out);
        return;
    }
    sx_json_free(*list);
    *list = out;
}

typedef struct { char *key; SxJson *o; } Known;

static int by_key(const void *a, const void *b)
{
    return strcmp(((const Known *) a)->key, ((const Known *) b)->key);
}

static int newest_time(const void *a, const void *b)
{
    time_t x = *(const time_t *) a, y = *(const time_t *) b;
    return x < y ? 1 : x > y ? -1 : 0;
}

static int keeps(void)
{
    const char *v = sx_setting_get("news", "keep");
    int n = atoi(v ? v : NEWS_KEEP);
    return n < 10 ? atoi(NEWS_KEEP) : n > 5000 ? 5000 : n;
}

/* older than this has no place in any of these categories any more (0: there's room) */
static time_t full_since(const SxJson *list, const char *cats)
{
    size_t n = sx_json_len(list);
    time_t *t = calloc(n + 1, sizeof *t), since = 0;
    char all[200], *s = all, *one;
    int first = 1;
    size_t most = (size_t) keeps();
    snprintf(all, sizeof all, "%s", cats);
    while (t && (one = strsep(&s, ","))) {
        size_t k = 0;
        if (!*(one = sx_trim(one)))
            continue;
        for (size_t i = 0; i < n; i++)
            if (has_cat(sx_json_at(list, i), one))
                t[k++] = time_of(sx_json_at(list, i));
        qsort(t, k, sizeof *t, newest_time);
        time_t c = k >= most ? t[most - 1] : 0;
        since = first || c < since ? c : since;
        first = 0;
    }
    free(t);
    return since;
}

int news_merge(SxJson **list, const SxJson *entries, const NewsFeed *f, time_t now)
{
    size_t n = sx_json_len(*list), m = sx_json_len(entries), have = n;
    Known *k = calloc(n + m + 1, sizeof *k);
    int fresh = 0;
    char key[1200];
    if (!k)
        return 0;
    time_t since = full_since(*list, f->cats);
    for (size_t i = 0; i < n; i++) {
        news_clean_url(str(sx_json_at(*list, i), "url"), key, sizeof key);
        k[i] = (Known) { strdup(key), sx_json_at(*list, i) };
    }
    qsort(k, n, sizeof *k, by_key);
    for (size_t i = 0; i < m; i++) {
        SxJson *e = sx_json_at(entries, i);
        news_clean_url(str(e, "url"), key, sizeof key);
        Known want = { key, NULL }, *old = bsearch(&want, k, n, sizeof *k, by_key);
        for (size_t x = n; !old && x < have; x++)       /* twice in this feed */
            if (!strcmp(k[x].key, key))
                old = &k[x];
        if (old) {                          /* its first date and source stay; a headline may be corrected */
            if (!strcmp(str(old->o, "source"), f->name)) {
                sx_json_set(old->o, "title", sx_json_new_string(str(e, "title")));
                sx_json_set(old->o, "teaser", sx_json_new_string(str(e, "teaser")));
            }
            if (!sx_json_get(old->o, "image") && *str(e, "image"))
                sx_json_set(old->o, "image", sx_json_new_string(str(e, "image")));
            add_cats(old->o, f->cats);
            continue;
        }
        time_t t = time_of(e);
        if (since && t > 0 && t <= since)   /* was here and went, or never had a place */
            continue;
        SxJson *o = sx_json_copy(e);
        sx_json_set(o, "url", sx_json_new_string(key));
        sx_json_set(o, "time", sx_json_new_int(t <= 0 || t > now ? now : t));     /* no date, or tomorrow's: now */
        sx_json_set(o, "source", sx_json_new_string(f->name));
        add_cats(o, f->cats);
        sx_json_push(*list, o);
        k[have++] = (Known) { strdup(key), o };
        fresh++;
    }
    for (size_t i = 0; i < have; i++)
        free(k[i].key);
    free(k);
    return fresh;
}

static int newest_first(const void *a, const void *b)
{
    time_t x = time_of(*(SxJson *const *) a), y = time_of(*(SxJson *const *) b);
    return x < y ? 1 : x > y ? -1 : 0;
}

void news_trim(SxJson **list)
{
    size_t n = sx_json_len(*list);
    SxJson **v = calloc(n + 1, sizeof *v), *out = sx_json_new_array();
    struct { char name[80]; int n; } cat[64] = { 0 };
    int nc = 0, most = keeps();
    if (!v) {
        sx_json_free(out);
        return;
    }
    for (size_t i = 0; i < n; i++)
        v[i] = sx_json_at(*list, i);
    qsort(v, n, sizeof *v, newest_first);
    for (size_t i = 0; i < n; i++) {
        const SxJson *c = sx_json_get(v[i], "cats");
        int keep = 0;
        for (size_t x = 0; x < sx_json_len(c); x++) {
            const char *name = sx_json_str_or(sx_json_at(c, x), "");
            int k = 0;
            while (k < nc && strcasecmp(cat[k].name, name))
                k++;
            if (k == nc && nc < 64)
                snprintf(cat[nc++].name, sizeof cat[0].name, "%s", name);
            if (k < nc && cat[k].n < most) {
                cat[k].n++;
                keep = 1;
            }
        }
        if (keep)
            sx_json_push(out, sx_json_copy(v[i]));
    }
    free(v);
    sx_json_free(*list);
    *list = out;
}

/* ---- searching ---- */
/* the character at *s, and past it (broken bytes one by one) */
static unsigned next_char(const char **s)
{
    const unsigned char *p = (const unsigned char *) *s;
    int n = *p < 0xc0 ? 1 : *p < 0xe0 ? 2 : *p < 0xf0 ? 3 : 4;
    unsigned c = n == 1 ? *p : *p & (0xffu >> (n + 1));
    for (int i = 1; i < n; i++) {
        if ((p[i] & 0xc0) != 0x80) {
            n = i;
            break;
        }
        c = c << 6 | (p[i] & 63);
    }
    *s += n;
    return c;
}

static int in_word(unsigned c)
{
    return c < 0x80 ? (c >= '0' && c <= '9') || ((c | 32) >= 'a' && (c | 32) <= 'z')
                    : c >= 0xc0 && c != 0xd7 && c != 0xf7 && !(c >= 0x2000 && c < 0x2c00) && !(c >= 0x3000 && c < 0x3040);
}

/* the next character of *s as searched for: small, without its accents ("βουλη" finds Βουλή, "malaga" Málaga) */
static unsigned bare(const char **s)
{
    static const char LATIN[] = "aaaaaa.ceeeeiiii.nooooo.ouuuuy.y",         /* U+00E0 to U+00FF; a dot: stays */
        EXT[] = "aaaaaaccccccccdd.deeeeeeeeeegggggggghh.hiiiiiiiiii..jjkk.llllll."
                "l.lnnnnnn...oooooo..rrrrrrsssssssstttt.tuuuuuuuuuuuuwwyyyzzzzzz.";       /* U+0100 to U+017F */
    static const unsigned GREEK[][2] = { { 0x3ac, 0x3b1 }, { 0x3ad, 0x3b5 }, { 0x3ae, 0x3b7 }, { 0x3af, 0x3b9 }, { 0x3cc, 0x3bf }, { 0x3cd, 0x3c5 },
        { 0x3ce, 0x3c9 }, { 0x3ca, 0x3b9 }, { 0x390, 0x3b9 }, { 0x3cb, 0x3c5 }, { 0x3b0, 0x3c5 }, { 0x3c2, 0x3c3 } };
    unsigned c = (unsigned) towlower((wint_t) next_char(s));
    if (c >= 0xe0 && c <= 0xff)
        c = LATIN[c - 0xe0] != '.' ? (unsigned) LATIN[c - 0xe0] : c;
    else if (c >= 0x100 && c <= 0x17f)
        c = EXT[c - 0x100] != '.' ? (unsigned) EXT[c - 0x100] : c;
    for (size_t i = 0; c >= 0x390 && c <= 0x3ce && i < sizeof GREEK / sizeof *GREEK; i++)
        if (c == GREEK[i][0]) {
            c = GREEK[i][1];
            break;
        }
    for (const char *p = *s; *p; *s = p) {      /* an accent written as a sign of its own */
        unsigned mark = next_char(&p);
        if (mark < 0x300 || mark > 0x36f)
            break;
    }
    return c;
}

/* w at the beginning of s: what comes behind it, NULL no */
static const char *starts(const char *s, const char *w)
{
    while (*w)
        if (!*s || bare(&s) != bare(&w))
            return NULL;
    return s;
}

/* w stands in s: at the beginning of a word, or as a whole one; exact: capitals count */
static int word_in(const char *s, const char *w, int whole, int exact)
{
    size_t l = strlen(w);
    int before = 0;
    for (const char *p = s; *p;) {
        const char *e = before ? NULL : !exact ? starts(p, w) : !strncmp(p, w, l) ? p + l : NULL;
        if (e) {
            if (!whole || !*e || !in_word(next_char(&e)))
                return 1;
        }
        before = in_word(next_char(&p));
    }
    return 0;
}

/* one word of a question: up to 3 letters a whole word, in capitals only in capitals, with dots too (UK, U.K.); the USA
 * in all its spellings. w: without dots, see question() */
static int asked_in(const char *s, const char *w)
{
    if (!strcasecmp(w, "usa") || !strcmp(w, "US"))
        return word_in(s, "USA", 1, 1) || word_in(s, "US", 1, 1) || word_in(s, "U.S.", 0, 1);
    int letters = 0, capitals = 1, ascii = 1;
    for (const char *p = w; *p; letters++) {
        unsigned c = next_char(&p);
        capitals &= c >= 'A' && c <= 'Z';
        ascii &= c < 0x80;
    }
    if (letters > 3 || !ascii)
        return word_in(s, w, letters <= 3, 0);
    char dots[8] = "";
    for (int i = 0; i < letters; i++)
        dots[2 * i] = w[i], dots[2 * i + 1] = '.';
    return word_in(s, w, 1, capitals) || (letters > 1 && word_in(s, dots, 0, capitals));
}

#define ASKED 16

/* a question's words into w: signs and 's off the ends, U.K. as UK, no words that only ask ("latest news about …"), but
 * WHO in capitals stays, unless a whole question is in capitals. How many */
static int question(const char *q, char w[ASKED][60])
{
    static const char *const ASKS[] = { "a", "an", "the", "about", "and", "or", "any", "are", "at", "for", "from", "give", "happened",
                                        "happening", "how", "in", "is", "latest", "me", "news", "newest", "new", "of", "on", "please",
                                        "recent", "search", "show", "tell", "to", "today", "today's", "todays", "was", "what", "what's",
                                        "whats", "when", "who", "why", "with", "headlines", "headline", "current", "events", "find",
                                        "s", "do", "does", "did", "there", "going" };
    int n = 0, small = q && q[strcspn(q, "abcdefghijklmnopqrstuvwxyz")], gaps = 0;
    for (const char *p = q ? q : ""; *p; p++)
        gaps += *p != ' ' && p[1] == ' ';
    small |= gaps < 2;                      /* one or two words in capitals are names, not a loud question */
    for (const char *p = q ? q : ""; *p && n < ASKED;) {
        size_t l = strcspn(p, " \t\n,;/|()[]{}\"");
        const char *b = p, *e = p + l;
        while (b < e && (unsigned char) *b < 0x80 && !in_word((unsigned char) *b))
            b++;
        while (e > b && (unsigned char) e[-1] < 0x80 && !in_word((unsigned char) e[-1]))
            e--;
        p += l;
        p += *p != 0;
        if (e == b || (size_t) (e - b) >= sizeof w[0])
            continue;
        char *o = w[n];
        snprintf(o, sizeof w[0], "%.*s", (int) (e - b), b);
        size_t k = 1;                       /* U.K: a letter, a dot, a letter … */
        while (k < strlen(o) && (k % 2 ? o[k] == '.' : (o[k] | 32) >= 'a' && (o[k] | 32) <= 'z'))
            k++;
        if ((*o | 32) >= 'a' && (*o | 32) <= 'z' && k > 2 && k == strlen(o) && k % 2) {
            for (size_t x = 1; 2 * x < k; x++)
                o[x] = o[2 * x];
            o[(k + 1) / 2] = 0;
        }
        size_t ol = strlen(o);
        if (ol > 3 && (!strcasecmp(o + ol - 2, "'s")))
            o[ol - 2] = 0;
        else if (ol > 5 && !strcasecmp(o + ol - 4, "’s"))
            o[ol - 4] = 0;
        int asks = 0;
        for (size_t x = 0; x < sizeof ASKS / sizeof *ASKS; x++)
            asks |= !strcasecmp(o, ASKS[x]);
        if (small && strlen(o) > 1 && !o[strcspn(o, "abcdefghijklmnopqrstuvwxyz")])
            asks = 0;
        n += !asks;
    }
    return n;
}

/* how many of the n words are in it */
static int fits(const SxJson *o, char w[ASKED][60], int n)
{
    int have = 0;
    for (int k = 0; k < n; k++) {
        int in = asked_in(str(o, "title"), w[k]) || asked_in(str(o, "teaser"), w[k]) || asked_in(str(o, "source"), w[k]);
        const SxJson *c = sx_json_get(o, "cats");
        for (size_t i = 0; !in && i < sx_json_len(c); i++)
            in = asked_in(sx_json_str_or(sx_json_at(c, i), ""), w[k]);
        have += in;
    }
    return have;
}

/* ---- the same story ---- */
#define WORDS 24

typedef struct {
    SxJson *o;
    unsigned w[WORDS];                      /* its title's words that say something */
    int nw, have, others, first;            /* have: words of the question; others: more media with the story; first: the entry that stands for it */
    double weight;                          /* its medium's, by the votes */
} Item;

typedef struct { unsigned w; int n; } Seen;

/* a title's words of 4 letters or more, their first 6 letters: "strikes" and "strike" are one */
static void words_of(Item *it)
{
    static const char *const NONE[] = { "after", "about", "with", "from", "that", "this", "what", "when", "will", "have",
                                        "says", "said", "over", "into", "more", "than", "their", "they", "news", "live",
                                        "were", "been", "your", "how", "video", "watch", "latest", "update" };
    const char *s = str(it->o, "title");
    while (*s && it->nw < WORDS) {
        char w[32];
        size_t n = 0;
        int letters = 0;
        while (*s) {
            const char *at = s;
            unsigned c = next_char(&s);
            if (!in_word(c))
                break;
            if (letters++ < 6 && n + (size_t) (s - at) < sizeof w)
                for (; at < s; at++)
                    w[n++] = (char) (*at >= 'A' && *at <= 'Z' ? *at | 32 : *at);
        }
        w[n] = 0;
        int no = letters < 4;
        for (size_t i = 0; !no && i < sizeof NONE / sizeof *NONE; i++)
            no = !strncmp(w, NONE[i], 6);
        unsigned h = 2166136261u;
        for (size_t i = 0; i < n; i++)
            h = (h ^ (unsigned char) w[i]) * 16777619u;
        for (int i = 0; !no && i < it->nw; i++)
            no = it->w[i] == h;
        if (!no)
            it->w[it->nw++] = h;
    }
}

static int by_word(const void *a, const void *b)
{
    unsigned x = ((const Seen *) a)->w, y = ((const Seen *) b)->w;
    return x < y ? -1 : x > y;
}

static double worth(const Seen *seen, int ns, int n, unsigned w)     /* a rare word says more */
{
    Seen k = { w, 0 };
    const Seen *s = bsearch(&k, seen, (size_t) ns, sizeof *seen, by_word);
    return log((double) (n + 1) / (s ? s->n : 1));
}

/* what several media report within two days: the newest entry stands for all of them */
static void stories(Item *it, int n)
{
    int total = 0, ns = 0;
    for (int i = 0; i < n; i++)
        total += it[i].nw;
    Seen *seen = calloc((size_t) total + 1, sizeof *seen);
    double *sum = calloc((size_t) n + 1, sizeof *sum);
    for (int i = 0; seen && sum && i < n; i++)
        for (int k = 0; k < it[i].nw; k++)
            seen[ns++] = (Seen) { it[i].w[k], 1 };
    if (seen && sum && ns) {
        qsort(seen, (size_t) ns, sizeof *seen, by_word);
        int o = 0;
        for (int i = 1; i < ns; i++)
            if (seen[i].w == seen[o].w)
                seen[o].n++;
            else
                seen[++o] = seen[i];
        ns = o + 1;
        for (int i = 0; i < n; i++)
            for (int k = 0; k < it[i].nw; k++)
                sum[i] += worth(seen, ns, n, it[i].w[k]);
        for (int i = 0; i < n; i++)
            for (int j = 0; j < i; j++) {
                if (it[j].first != j || time_of(it[j].o) - time_of(it[i].o) > 2 * 86400)
                    continue;
                int same = 0;
                double shared = 0;
                for (int a = 0; a < it[i].nw; a++)
                    for (int b = 0; b < it[j].nw; b++)
                        if (it[i].w[a] == it[j].w[b])
                            same++, shared += worth(seen, ns, n, it[i].w[a]);
                if (same >= 3 && shared >= 0.45 * (sum[i] < sum[j] ? sum[i] : sum[j])) {
                    it[i].first = j;
                    break;
                }
            }
    }
    free(seen);
    free(sum);
}

/* ---- the choice ---- */
/* a medium's weight by its votes in the category asked for (none: the mean of the entry's): 0.4 to 2.5 */
static double weight_of(const SxJson *votes, const SxJson *o, const char *cat)
{
    const SxJson *c = sx_json_get(o, "cats");
    double v = 0;
    int n = 0;
    for (size_t i = 0; i < sx_json_len(c); i++) {
        const char *name = sx_json_str_or(sx_json_at(c, i), "");
        if (cat && *cat && strcasecmp(cat, name))
            continue;
        v += (double) sx_json_int(sx_json_get(sx_json_get(votes, name), str(o, "source")), 0);
        n++;
    }
    v = n ? v / n : 0;
    return exp(0.916 * v / (fabs(v) + 5));
}

static int shown(const SxJson *o)               /* one of its categories is on */
{
    const SxJson *c = sx_json_get(o, "cats");
    for (size_t i = 0; i < sx_json_len(c); i++)
        if (!news_cat_off(sx_json_str_or(sx_json_at(c, i), "")))
            return 1;
    return 0;
}

SxJson *news_find(const SxJson *list, NewsAsk *a, time_t now)
{
    size_t all = sx_json_len(list);
    Item *it = calloc(all + 1, sizeof *it);
    SxJson *out = sx_json_new_array(), *votes;
    char word[ASKED][60];
    int n = 0, asked = question(a->words, word), top_have = 0;
    a->partly = 0;
    if (!it)
        return out;
    votes = news_votes();
    int some_off = sx_setting_get("news", "off") != NULL;
    for (size_t i = 0; i < all; i++) {
        SxJson *o = sx_json_at(list, i);
        if (some_off && !a->plain && !shown(o))
            continue;
        if ((a->cat && *a->cat && !has_cat(o, a->cat)) || (a->days > 0 && now - time_of(o) > (time_t) a->days * 86400))
            continue;
        int have = fits(o, word, asked);
        if (asked && !have)
            continue;
        top_have = have > top_have ? have : top_have;
        it[n].have = have;
        it[n].o = o;
        it[n].first = n;
        it[n].weight = weight_of(votes, o, a->cat);
        n++;
    }
    int k = 0;                              /* those with all the words; none: those with the most of them */
    for (int i = 0; i < n; i++)
        if (it[i].have == top_have) {
            it[k] = it[i];
            it[k].first = k;
            words_of(&it[k++]);
        }
    n = k;
    a->partly = n && top_have < asked;
    if (!a->plain)
        stories(it, n);
    for (int i = 0; i < n; i++)             /* the medium with the best votes tells it; the same votes: the newest */
        if (it[i].first == i) {
            int best = i;
            for (int j = i + 1; j < n; j++)
                if (it[j].first == i && it[j].weight > it[best].weight + 1e-9)
                    best = j;
            for (int j = i; best != i && j < n; j++)
                if (it[j].first == i)
                    it[j].first = best + n;     /* + n: done, not looked at again */
        }
    for (int i = 0; i < n; i++)
        it[i].first -= it[i].first >= n ? n : 0;
    for (int i = 0; i < n; i++) {           /* another medium, not the same one twice */
        int f = it[i].first, twice = !strcmp(str(it[i].o, "source"), str(it[f].o, "source"));
        for (int j = 0; !twice && j < i; j++)
            twice = j != f && it[j].first == f && !strcmp(str(it[j].o, "source"), str(it[i].o, "source"));
        if (f != i && !twice)
            it[f].others++;
    }
    int *taken = calloc((size_t) n + 1, sizeof *taken);
    for (int got = 0; taken && got < a->most; got++) {
        int best = -1;
        double top = 0;
        for (int i = 0; i < n; i++) {
            if (it[i].first != i || (taken[i] & 1))
                continue;
            /* newer is better, a medium with entries in the choice already steps back, less so with votes */
            double age = (double) (now - time_of(it[i].o)) / 3600,
                   v = 2 * log2(1 + it[i].others) - log2(1 + (age > 0 ? age : 0) / 6) - 0.6 * (taken[i] >> 1) / it[i].weight +
                       log(it[i].weight);
            if (a->plain)
                v = (double) time_of(it[i].o);
            double more = best < 0 || !a->voted ? 0 : it[i].weight - it[best].weight;
            if (best < 0 || more > 1e-9 || (more > -1e-9 && v > top))
                best = i, top = v;
        }
        if (best < 0)
            break;
        SxJson *o = sx_json_copy(it[best].o), *also = sx_json_new_array();
        const char *src = str(it[best].o, "source");
        for (int i = 0; i < n; i++) {
            const char *s = str(it[i].o, "source");
            if (it[i].first == best && i != best && strcmp(s, src)) {
                size_t k = 0;
                while (k < sx_json_len(also) && strcmp(sx_json_str_or(sx_json_at(also, k), ""), s))
                    k++;
                if (k == sx_json_len(also))
                    sx_json_push(also, sx_json_new_string(s));
            }
            if (!strcmp(s, src))
                taken[i] += 2;              /* bit 0: chosen; above it: how many of its medium are */
        }
        taken[best] |= 1;
        if (a->plain)                           /* as it was when it got its star */
            sx_json_free(also);
        else
            sx_json_set(o, "also", also);
        sx_json_push(out, o);
    }
    free(taken);
    free(it);
    sx_json_free(votes);
    return out;
}

/* ---- votes ---- */
static int save_as(const char *name, const SxJson *j)
{
    char path[1200], tmp[1220];
    list_path(name, path, sizeof path);
    snprintf(tmp, sizeof tmp, "%s.new", path);
    if (sx_mkdirs_for(path, 0700) != 0 || sx_json_write_file(tmp, j, 0) != 0 || rename(tmp, path) != 0) {
        unlink(tmp);
        return -1;
    }
    return 0;
}

static SxJson *object_of(const char *name)
{
    char path[1200];
    list_path(name, path, sizeof path);
    SxJson *j = sx_json_read_file(path, NULL);
    if (sx_json_is(j, SX_JSON_OBJECT))
        return j;
    sx_json_free(j);
    return sx_json_new_object();
}

SxJson *news_voted_load(void)
{
    return object_of("voted.json");
}

int news_voted(const SxJson *voted, const char *url)
{
    long long v = sx_json_int(sx_json_get(sx_json_get(voted, url), "v"), 0);
    return v > 0 ? 1 : v < 0 ? -1 : 0;
}

int news_vote(const SxJson *o, const char *cat, int dir)
{
    SxJson *voted = news_voted_load(), *mine = sx_json_new_object();
    const char *url = str(o, "url"), *source = str(o, "source");
    int was = news_voted(voted, url), now = was == dir ? 0 : dir, bad = 0;
    SxJson *cats = cat && *cat ? sx_json_new_array() : sx_json_copy(sx_json_get(o, "cats"));
    if (cat && *cat)
        sx_json_push(cats, sx_json_new_string(cat));
    if (was)                                    /* the old one back, where it counted */
        bad = news_feeds_vote(source, sx_json_get(sx_json_get(voted, url), "cats"), -was);
    if (now && !bad)
        bad = news_feeds_vote(source, cats, now);
    sx_json_set(mine, "v", sx_json_new_int(now));
    sx_json_set(mine, "cats", cats);
    sx_json_set(voted, url, mine);
    if (bad || save_as("voted.json", voted) != 0)
        now = was;
    sx_json_free(voted);
    return now;
}

/* ---- the archive ---- */
SxJson *news_archive_load(int *bad)
{
    char path[1200];
    list_path("archive.json", path, sizeof path);
    SxJson *j = sx_json_read_file(path, NULL);
    int there = access(path, F_OK) == 0, ok = sx_json_is(j, SX_JSON_ARRAY);
    if (bad)
        *bad = there && !ok;
    if (ok)
        return j;
    sx_json_free(j);
    return sx_json_new_array();
}

int news_archived(const SxJson *archive, const char *url)
{
    for (size_t i = 0; i < sx_json_len(archive); i++)
        if (!strcmp(str(sx_json_at(archive, i), "url"), url))
            return 1;
    return 0;
}

int news_star(const SxJson *o, const char *colour)
{
    int bad;
    const char *url = str(o, "url");
    SxJson *was = news_archive_load(&bad), *now = sx_json_new_array();
    int in = news_archived(was, url);
    for (size_t i = 0; i < sx_json_len(was); i++)
        if (strcmp(str(sx_json_at(was, i), "url"), url))
            sx_json_push(now, sx_json_copy(sx_json_at(was, i)));
    if (!in) {
        SxJson *mine = sx_json_copy(o);
        sx_json_set(mine, "colour", sx_json_new_string(colour));
        sx_json_push(now, mine);
    }
    if (!bad && *url && save_as("archive.json", now) == 0)
        in = !in;
    sx_json_free(was);
    sx_json_free(now);
    return in;
}
