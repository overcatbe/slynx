/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A feed's text into entries. RSS (<item>, also inside RDF) and Atom (<entry>): no XML library, as feeds in the wild
 * are often no XML. Only what's needed is read: tags are walked, CDATA and comments jumped over, a tag that never
 * closes ends with its entry. What comes out is plain text: no tag, no entity, one line. */
#define _GNU_SOURCE
#include "news.h"
#include "../aicovesx/buf.h"
#include <ctype.h>
#include <iconv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define ENTRIES 2000                    /* from one feed at a time */
#define TEASER 400                      /* bytes, about */

/* ---- dates ---- */
static int month_of(const char *s)
{
    static const char M[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    for (int i = 0; i < 12; i++)
        if (!strncasecmp(s, M + 3 * i, 3))
            return i;
    return -1;
}

static int zone_of(const char *s)       /* seconds east of Greenwich */
{
    static const struct { const char *name; int h; } Z[] = {
        { "EST", -5 }, { "EDT", -4 }, { "CST", -6 }, { "CDT", -5 }, { "MST", -7 }, { "MDT", -6 }, { "PST", -8 },
        { "PDT", -7 }, { "BST", 1 }, { "CET", 1 }, { "CEST", 2 }, { "EET", 2 }, { "EEST", 3 } };
    s += strspn(s, " ");
    int h = 0, m = 0;
    if (*s == '+' || *s == '-') {
        if (sscanf(s + 1, "%2d:%2d", &h, &m) < 1 || (s[1] && s[2] && s[3] != ':' && sscanf(s + 1, "%2d%2d", &h, &m) < 1))
            return 0;
        if (h < 0 || h > 14 || m < 0 || m > 59)
            return 0;
        return (*s == '-' ? -1 : 1) * (h * 3600 + m * 60);
    }
    size_t l = strspn(s, "ABCDEFGHIJKLMNOPQRSTUVWXYZ");
    for (size_t i = 0; i < sizeof Z / sizeof *Z; i++)
        if (strlen(Z[i].name) == l && !strncmp(s, Z[i].name, l))
            return Z[i].h * 3600;
    return 0;
}

time_t news_date(const char *s)
{
    struct tm tm = { 0 };
    int y, mo, d, h = 0, mi = 0, sec = 0, used = 0;
    char mon[12];
    s += strspn(s, " \t\r\n");
    if (sscanf(s, "%4d-%2d-%2d%n", &y, &mo, &d, &used) == 3 && used >= 8) {
        s += used;
        if (*s == 'T' || *s == 't' || *s == ' ') {
            used = 0;
            if (sscanf(s + 1, "%2d:%2d%n", &h, &mi, &used) == 2) {
                s += 1 + used;
                if (*s == ':' && isdigit((unsigned char) s[1])) {
                    sec = atoi(s + 1);
                    s += 1 + strspn(s + 1, "0123456789");
                }
                if (*s == '.' || *s == ',')
                    s += 1 + strspn(s + 1, "0123456789");
            }
        }
        mo--;
    } else {
        const char *c = strchr(s, ',');
        if (c)
            s = c + 1;
        else if (isalpha((unsigned char) *s))   /* "Wed 30 Dec …" */
            s += strcspn(s, " ");
        used = 0;
        if (sscanf(s, " %2d%*[ -]%11[A-Za-z]%*[ .-]%4d%n", &d, mon, &y, &used) != 3 || (mo = month_of(mon)) < 0)
            return 0;
        s += used;
        if (y < 100)
            y += y < 70 ? 2000 : 1900;
        used = 0;
        if (sscanf(s, " %2d:%2d%n", &h, &mi, &used) == 2) {
            s += used;
            if (*s == ':') {
                sec = atoi(s + 1);
                s += 1 + strspn(s + 1, "0123456789");
            }
        }
    }
    if (y < 1990 || y > 2200 || mo < 0 || mo > 11 || d < 1 || d > 31 || h < 0 || h > 24 || mi < 0 || mi > 59 || sec < 0 || sec > 60)
        return 0;
    tm.tm_year = y - 1900, tm.tm_mon = mo, tm.tm_mday = d, tm.tm_hour = h, tm.tm_min = mi, tm.tm_sec = sec;
    time_t t = timegm(&tm);
    return t <= 0 || tm.tm_mday != d + (h == 24) ? 0 : t - zone_of(s);      /* 31 February */
}

/* ---- text ---- */
static void put_char(Buf *b, unsigned long c)
{
    char u[5] = "";
    static const unsigned WIN[32] = {       /* &#146; is meant as Windows-1252 has it: an apostrophe */
        0x20ac, 0, 0x201a, 0x192, 0x201e, 0x2026, 0x2020, 0x2021, 0x2c6, 0x2030, 0x160, 0x2039, 0x152, 0, 0x17d, 0,
        0, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014, 0x2dc, 0x2122, 0x161, 0x203a, 0x153, 0, 0x17e, 0x178 };
    if (c >= 0x80 && c < 0xa0)
        c = WIN[c - 0x80];
    else if (c == 0x7f || (c && c < 0x20))
        c = ' ';
    if (!c || c > 0x10ffff || (c >= 0xd800 && c < 0xe000))
        return;                             /* no character */
    if (c < 0x80)
        u[0] = (char) c;
    else if (c < 0x800)
        u[0] = (char) (0xc0 | c >> 6), u[1] = (char) (0x80 | (c & 63));
    else if (c < 0x10000)
        u[0] = (char) (0xe0 | c >> 12), u[1] = (char) (0x80 | (c >> 6 & 63)), u[2] = (char) (0x80 | (c & 63));
    else
        u[0] = (char) (0xf0 | c >> 18), u[1] = (char) (0x80 | (c >> 12 & 63)), u[2] = (char) (0x80 | (c >> 6 & 63)),
        u[3] = (char) (0x80 | (c & 63));
    buf_puts(b, u);
}

/* s[0 … n) with its entities read, once */
static void put_entities(Buf *b, const char *s, size_t n)
{
    static const struct { const char *name; unsigned c; } E[] = {
        { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' }, { "nbsp", ' ' },
        { "hellip", 0x2026 }, { "ndash", 0x2013 }, { "mdash", 0x2014 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 },
        { "ldquo", 0x201c }, { "rdquo", 0x201d }, { "bull", 0x2022 }, { "euro", 0x20ac }, { "pound", 0xa3 },
        { "copy", 0xa9 }, { "reg", 0xae }, { "laquo", 0xab }, { "raquo", 0xbb }, { "deg", 0xb0 }, { "middot", 0xb7 },
        { "auml", 0xe4 }, { "ouml", 0xf6 }, { "uuml", 0xfc }, { "Auml", 0xc4 }, { "Ouml", 0xd6 }, { "Uuml", 0xdc },
        { "szlig", 0xdf }, { "eacute", 0xe9 }, { "egrave", 0xe8 }, { "agrave", 0xe0 }, { "ccedil", 0xe7 },
        { "ntilde", 0xf1 }, { "aacute", 0xe1 }, { "iacute", 0xed }, { "oacute", 0xf3 }, { "uacute", 0xfa } };
    for (size_t i = 0; i < n;) {
        const char *semi = s[i] == '&' ? memchr(s + i, ';', n - i < 12 ? n - i : 12) : NULL;
        if (semi) {
            const char *e = s + i + 1;
            size_t l = (size_t) (semi - e);
            char *end = NULL;
            if (*e == '#' && l > 1) {
                unsigned long c = e[1] == 'x' || e[1] == 'X' ? strtoul(e + 2, &end, 16) : strtoul(e + 1, &end, 10);
                if (end == semi) {
                    put_char(b, c);
                    i += l + 2;
                    continue;
                }
            }
            size_t k = 0;
            while (k < sizeof E / sizeof *E && (strlen(E[k].name) != l || strncmp(E[k].name, e, l)))
                k++;
            if (k < sizeof E / sizeof *E) {
                put_char(b, E[k].c);
                i += l + 2;
                continue;
            }
        }
        buf_add(b, s + i, 1);
        i++;
    }
}

/* an element's content: CDATA as it is, the rest with its entities read */
static char *content(const char *s, const char *end)
{
    Buf b = { 0 };
    while (s < end) {
        const char *c = memmem(s, (size_t) (end - s), "<![CDATA[", 9), *stop = c ? c : end;
        put_entities(&b, s, (size_t) (stop - s));
        if (!c)
            break;
        c += 9;
        const char *e = memmem(c, (size_t) (end - c), "]]>", 3);
        buf_add(&b, c, (size_t) ((e ? e : end) - c));
        s = e ? e + 3 : end;
    }
    return buf_take(&b);
}

/* a control character (ESC, DEL, C1) or a sign that turns the reading direction: its bytes, else 0 */
static int hidden_char(const char *s)
{
    const unsigned char *p = (const unsigned char *) s;
    if ((*p < ' ' && !strchr("\t\r\n", *p)) || *p == 0x7f)
        return 1;
    if (*p == 0xc2 && p[1] >= 0x80 && p[1] < 0xa0)
        return 2;
    if (*p == 0xe2 && p[1] == 0x80 && ((p[2] >= 0xaa && p[2] <= 0xae) || p[2] == 0x8e || p[2] == 0x8f))
        return 3;
    return *p == 0xe2 && p[1] == 0x81 && p[2] >= 0xa6 && p[2] <= 0xa9 ? 3 : 0;
}

/* HTML into one line of plain text, at most most bytes (cut at a word) */
static char *plain(const char *html, size_t most)
{
    Buf b = { 0 }, t = { 0 };
    for (const char *p = html; *p;) {
        if (*p == '<' && (isalpha((unsigned char) p[1]) || p[1] == '/' || p[1] == '!')) {
            size_t skip = !strncasecmp(p, "<script", 7) ? 7 : !strncasecmp(p, "<style", 6) ? 6 : 0;
            const char *e = skip ? strcasestr(p, skip == 7 ? "</script" : "</style") : p;
            e = e ? strchr(e, '>') : NULL;
            buf_puts(&b, " ");
            if (!e)
                break;
            p = e + 1;
        } else
            buf_add(&b, p++, 1);
    }
    char *raw = buf_take(&b);
    put_entities(&t, raw, strlen(raw));
    free(raw);
    char *s = buf_take(&t), *o = s;
    int gap = 0;
    for (const char *p = s; *p; p++) {
        int hidden = hidden_char(p);        /* gone: a title is printed into terminals */
        if (hidden)
            p += hidden - 1;
        else if ((unsigned char) *p <= ' ')
            gap = o > s;
        else {
            if (gap)
                *o++ = ' ';
            gap = 0;
            *o++ = *p;
        }
    }
    *o = 0;
    if (strlen(s) > most) {
        size_t k = most;
        while (k > most / 2 && s[k] != ' ')
            k--;
        if (s[k] != ' ')
            for (k = most; k && ((unsigned char) s[k] & 0xc0) == 0x80;)
                k--;
        char *cut = NULL;
        if (asprintf(&cut, "%.*s…", (int) k, s) >= 0) {
            free(s);
            return cut;
        }
        s[k] = 0;
    }
    return s;
}

/* ---- tags ---- */
typedef struct {
    const char *name, *attr, *attr_end;     /* its attributes: attr … attr_end */
    size_t nl;
    int close, empty;                       /* </x>, <x/> */
    const char *at, *after;                 /* its "<", behind its ">" */
} Tag;

static char PREFIX[24];                     /* of the feed's own tags: "a:" in <a:feed>, mostly none */
static char BASE[1200];                     /* the site: a link "/3" is one there */

/* the next tag from p on; 0: none any more */
static int next_tag(const char *p, const char *end, Tag *t)
{
    while (p < end && (p = memchr(p, '<', (size_t) (end - p)))) {
        size_t left = (size_t) (end - p);
        const char *e;
        if (left > 9 && !memcmp(p, "<![CDATA[", 9)) {
            e = memmem(p, left, "]]>", 3);
            p = e ? e + 3 : end;
            continue;
        }
        if (left > 4 && !memcmp(p, "<!--", 4)) {
            e = memmem(p + 4, left - 4, "-->", 3);
            p = e ? e + 3 : end;
            continue;
        }
        if (left > 2 && p[1] == '?') {
            e = memmem(p, left, "?>", 2);
            p = e ? e + 2 : end;
            continue;
        }
        const char *n = p + 1;
        t->close = n < end && *n == '/';
        n += t->close;
        if (n >= end || !(isalpha((unsigned char) *n) || *n == '_')) {
            p++;
            continue;
        }
        char q = 0;                         /* a ">" inside quotes isn't the end */
        for (e = n; e < end && (q || *e != '>'); e++)
            if (q ? *e == q : *e == '"' || *e == '\'')
                q = q ? 0 : *e;
        if (e >= end)
            return 0;
        t->at = p;
        if (*PREFIX && !strncmp(n, PREFIX, strlen(PREFIX)))
            n += strlen(PREFIX);
        t->name = n;
        t->nl = strcspn(n, " \t\r\n/>");
        t->attr = n + t->nl;
        t->attr_end = e;
        t->empty = !t->close && e[-1] == '/';
        t->after = e + 1;
        return 1;
    }
    return 0;
}

static int is(const Tag *t, const char *name)
{
    return t->nl == strlen(name) && !strncasecmp(t->name, name, t->nl);
}

static int attr(const Tag *t, const char *name, char *out, size_t n)
{
    size_t l = strlen(name);
    *out = 0;
    for (const char *p = t->attr; p < t->attr_end;) {
        p += strspn(p, " \t\r\n/");
        const char *k = p;
        while (p < t->attr_end && !strchr("= \t\r\n", *p))
            p++;
        size_t kl = (size_t) (p - k);
        while (p < t->attr_end && isspace((unsigned char) *p))
            p++;
        if (p >= t->attr_end || *p != '=') {
            if (!kl)
                p++;
            continue;
        }
        p++;
        while (p < t->attr_end && isspace((unsigned char) *p))
            p++;
        char q = p < t->attr_end && (*p == '"' || *p == '\'') ? *p++ : 0;
        const char *v = p;
        while (p < t->attr_end && (q ? *p != q : !isspace((unsigned char) *p)))
            p++;
        if (kl == l && !strncasecmp(k, name, l)) {
            Buf b = { 0 };
            put_entities(&b, v, (size_t) (p - v));
            char *s = buf_take(&b);
            int fits = snprintf(out, n, "%s", s) < (int) n;
            free(s);
            if (!fits)
                *out = 0;
            return *out != 0;
        }
        p += q && p < t->attr_end;
    }
    return 0;
}

/* where t's element ends: its closing tag's "<"; after: behind it. Never closed: end */
static const char *closing(const Tag *t, const char *end, const char **after)
{
    char name[64];
    snprintf(name, sizeof name, "%.*s", (int) (t->nl < 63 ? t->nl : 63), t->name);
    Tag k;
    int deep = 1;
    for (const char *p = t->after; next_tag(p, end, &k); p = k.after)
        if (is(&k, name) && !k.empty && (deep += k.close ? -1 : 1) == 0) {
            *after = k.after;
            return k.at;
        }
    *after = end;
    return end;
}

static int web(const char *u)
{
    for (const char *p = u; *p; p++)
        if (hidden_char(p))                     /* it's printed into terminals too */
            return 0;
    return (!strncasecmp(u, "http://", 7) || !strncasecmp(u, "https://", 8)) && !u[strcspn(u, " \t\r\n\"<>\\")];
}

/* an address as a feed gives it into out, "/3" with its site before it; 0: none for a browser */
static int address(const char *u, char *out, size_t n)
{
    int l = -1;
    if (web(u))
        l = snprintf(out, n, "%s", u);
    else if (*u == '/' && web(BASE)) {
        const char *host = strstr(BASE, "://") + 3;
        l = u[1] == '/' ? snprintf(out, n, "%.*s%s", (int) (host - 2 - BASE), BASE, u)
                        : snprintf(out, n, "%.*s%s", (int) (host - BASE + (long) strcspn(host, "/?#")), BASE, u);
    }
    if (l < 0 || (size_t) l >= n || !web(out))
        *out = 0;
    return *out != 0;
}

static int picture_name(const char *u)
{
    char low[1200];
    snprintf(low, sizeof low, "%.*s", (int) strcspn(u, "?#"), u);
    const char *dot = strrchr(low, '.');
    return dot && (!strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg") || !strcasecmp(dot, ".png") || !strcasecmp(dot, ".webp"));
}

/* one <item> or <entry>, its inside s … end; NULL: without a title or an address */
static SxJson *entry(const char *s, const char *end)
{
    char *title = NULL, *teaser = NULL, url[1200] = "", guid[1200] = "", image[1200] = "";
    time_t when = 0, changed = 0;
    int image_px = 0;
    Tag t;
    for (const char *p = s; next_tag(p, end, &t);) {
        if (t.close) {
            p = t.after;
            continue;
        }
        const char *after = t.after, *stop = t.after;
        char u[1200], v[1200], kind[80];
        if (!t.empty && !is(&t, "media:group") && !is(&t, "media:content"))     /* those two are walked into */
            stop = closing(&t, end, &after);
        if (is(&t, "media:group")) {            /* what's in it counts as if it weren't */
            p = t.after;
            continue;
        }
        if (is(&t, "media:thumbnail") || is(&t, "media:content") || is(&t, "enclosure") || is(&t, "itunes:image")) {
            attr(&t, "type", kind, sizeof kind);
            if (!*kind)
                attr(&t, "medium", kind, sizeof kind);
            char wide[12];
            attr(&t, "width", wide, sizeof wide);
            int px = atoi(wide), better = !*image || (px > image_px && px <= 800 && image_px < 450);    /* the same picture in sizes: a preview's */
            if (better && attr(&t, is(&t, "itunes:image") ? "href" : "url", v, sizeof v) && address(v, u, sizeof u) &&
                (is(&t, "media:thumbnail") || is(&t, "itunes:image") || !strncasecmp(kind, "image", 5) || (!*kind && picture_name(u)))) {
                snprintf(image, sizeof image, "%s", u);
                image_px = px;
            }
            p = is(&t, "media:content") ? t.after : after;      /* a thumbnail may be inside */
            continue;
        }
        if (is(&t, "link") && attr(&t, "href", u, sizeof u)) {  /* Atom */
            attr(&t, "rel", kind, sizeof kind);
            if ((!*kind || !strcasecmp(kind, "alternate")) && !*url)
                address(u, url, sizeof url);
            p = after;
            continue;
        }
        char *c = content(t.after, stop);
        if (is(&t, "title") && !title)
            title = plain(c, 300);
        else if (is(&t, "link") || is(&t, "guid") || is(&t, "id")) {
            char *one = plain(c, sizeof url - 8);
            if (is(&t, "link")) {
                if (!*url)
                    address(one, url, sizeof url);
            } else if (web(one) && !*guid && !(attr(&t, "isPermaLink", kind, sizeof kind) && !strcasecmp(kind, "false")))
                snprintf(guid, sizeof guid, "%s", one);
            free(one);
        } else if (is(&t, "pubDate") || is(&t, "dc:date") || is(&t, "published"))
            when = when ? when : news_date(c);
        else if (is(&t, "updated") || is(&t, "dcterms:modified"))
            changed = changed ? changed : news_date(c);
        else if (is(&t, "description") || is(&t, "summary") || is(&t, "content") || is(&t, "content:encoded")) {
            const char *im = *image ? NULL : strcasestr(c, "<img");
            Tag i;
            if (im && next_tag(im, c + strlen(c), &i) && is(&i, "img") && attr(&i, "src", u, sizeof u))
                address(u, image, sizeof image);
            int whole = is(&t, "content") || is(&t, "content:encoded");
            if (!teaser || !*teaser || !whole) {        /* the short one wins over the whole article */
                char *w = plain(c, TEASER);
                if (*w || !teaser) {
                    free(teaser);
                    teaser = w;
                } else
                    free(w);
            }
        }
        free(c);
        p = after;
    }
    if (!*url)
        snprintf(url, sizeof url, "%s", guid);
    SxJson *o = NULL;
    if (*url && ((title && *title) || (teaser && *teaser))) {
        o = sx_json_new_object();
        sx_json_set(o, "title", sx_json_new_string(title && *title ? title : teaser));
        sx_json_set(o, "teaser", sx_json_new_string(title && *title && teaser ? teaser : ""));
        sx_json_set(o, "url", sx_json_new_string(url));
        if (*image)
            sx_json_set(o, "image", sx_json_new_string(image));
        sx_json_set(o, "time", sx_json_new_int(when ? when : changed));
    }
    free(title);
    free(teaser);
    return o;
}

/* the character sets feeds are written in: a stranger doesn't choose among iconv's hundreds */
static int known_set(const char *set)
{
    static const char *const SETS[] = { "utf-8", "utf8", "us-ascii", "ascii", "iso-8859-", "windows-125", "cp125", "koi8-r", "koi8-u",
                                        "shift_jis", "euc-jp", "euc-kr", "gb2312", "gbk", "gb18030", "big5" };
    size_t l = strlen(set);
    if (strchr(set, '/'))                       /* "…//IGNORE" */
        return 0;
    for (size_t i = 0; i < sizeof SETS / sizeof *SETS; i++) {
        size_t n = strlen(SETS[i]);
        int open = SETS[i][n - 1] == '-' || SETS[i][n - 1] == '5';      /* a number follows; big5 & cp125x */
        if (!strncasecmp(set, SETS[i], n) && (l == n || (open && l <= n + 2 && strspn(set + n, "0123456789") == l - n)))
            return 1;
    }
    return 0;
}

static int good_utf8(const char *s, size_t n)
{
    iconv_t cd = iconv_open("UTF-16LE", "UTF-8");
    char out[4096], *i = (char *) s;
    int good = cd != (iconv_t) -1;
    while (good && n) {
        char *o = out;
        size_t ol = sizeof out;
        if (iconv(cd, &i, &n, &o, &ol) == (size_t) -1 && ol >= 4)
            good = 0;
    }
    if (cd != (iconv_t) -1)
        iconv_close(cd);
    return good;
}

/* into UTF-8 as its first bytes or its first line say (encoding="…"), but what is good UTF-8 stays that, whatever it
 * says; what isn't a character is "?" */
static char *utf8(const char *in, size_t il)
{
    char head[300], set[40] = "UTF-8";
    const unsigned char *b = (const unsigned char *) in;
    if (il > 3 && ((b[0] == 0xff && b[1] == 0xfe) || (b[0] == 0xfe && b[1] == 0xff)))
        snprintf(set, sizeof set, "UTF-16");
    else if (il > 3 && b[0] == '<' && !b[1])
        snprintf(set, sizeof set, "UTF-16LE");
    else if (il > 3 && !b[0] && b[1] == '<')
        snprintf(set, sizeof set, "UTF-16BE");
    else if (!good_utf8(in, il)) {
        snprintf(head, sizeof head, "%.*s", (int) (il < sizeof head ? il : sizeof head - 1), in);
        char *e = strstr(head, "encoding="), *close = strstr(head, "?>");
        if (e && close && e < close)
            snprintf(set, sizeof set, "%.*s", (int) strcspn(e + 10, "\"'"), e + 10);
        if (!known_set(set))
            snprintf(set, sizeof set, "UTF-8");
    }
    iconv_t cd = iconv_open("UTF-8", set);
    if (cd == (iconv_t) -1)
        cd = iconv_open("UTF-8", "UTF-8");
    size_t ol = il * 4;
    char *out = malloc(ol + 1), *o = out, *i = (char *) in;
    if (!out || cd == (iconv_t) -1) {
        free(out);
        if (cd != (iconv_t) -1)
            iconv_close(cd);
        return NULL;
    }
    while (il && ol && iconv(cd, &i, &il, &o, &ol) == (size_t) -1 && il && ol) {
        *o++ = '?';
        ol--, i++, il--;
    }
    for (char *z = out; z < o; z++)         /* a zero byte would end the text */
        if (!*z)
            *z = ' ';
    *o = 0;
    iconv_close(cd);
    return out;
}

SxJson *news_parse(const char *text, size_t len, const char *base, char *title, size_t tn)
{
    if (title && tn)
        *title = 0;
    char *u = text ? utf8(text, len) : NULL;
    if (!u)
        return NULL;
    const char *end = u + strlen(u);
    SxJson *all = NULL;
    Tag t;
    *PREFIX = 0;
    snprintf(BASE, sizeof BASE, "%s", base ? base : "");
    for (const char *p = u; next_tag(p, end, &t);) {
        p = t.after;
        if (t.close)
            continue;
        if (!all) {                             /* the first tag says what it is */
            const char *colon = memchr(t.name, ':', t.nl);
            if (colon && t.name + t.nl - colon == 5 && !strncasecmp(colon, ":feed", 5) && colon - t.name < 20)
                snprintf(PREFIX, sizeof PREFIX, "%.*s", (int) (colon + 1 - t.name), t.name);
            else if (!is(&t, "rss") && !is(&t, "feed") && !is(&t, "rdf:RDF"))
                break;
            char site[1200];
            if (attr(&t, "xml:base", site, sizeof site) && web(site))
                snprintf(BASE, sizeof BASE, "%s", site);
            all = sx_json_new_array();
            continue;
        }
        if (title && tn && !*title && !t.empty && is(&t, "title")) {        /* before the entries: the feed's */
            const char *e = closing(&t, end, &p);
            char *c = content(t.after, e), *one = plain(c, tn > 4 ? tn - 4 : 0);
            snprintf(title, tn, "%s", one);
            free(c);
            free(one);
            continue;
        }
        if (t.empty || (!is(&t, "item") && !is(&t, "entry")))
            continue;
        const char *stop = closing(&t, end, &p);
        SxJson *o = entry(t.after, stop);
        if (o)
            sx_json_push(all, o);
        if (sx_json_len(all) >= ENTRIES)
            break;
    }
    free(u);
    return all;
}
