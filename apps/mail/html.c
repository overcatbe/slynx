/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* An HTML mail made harmless, for "As HTML" (apps/mail). The second lock: the first is the browser
 * window it opens in (a profile of its own, no JavaScript, no network: see main.c), and the page's
 * Content-Security-Policy. Here, tag by tag:
 *
 *   gone with what's in them   script, iframe, frame(set), object, applet, embed, noembed, template,
 *                              svg, math, title, select, textarea
 *   gone, their text stays     form, input, button, option, html, head, link, meta, base, noscript
 *   body                       a div with its attributes (its colours stay the sender's)
 *   attributes gone            on… (every event), srcset, srcdoc, formaction, action, ping, background
 *   href                       http(s): slynxmail-link:… (slynxmail asks, then your browser opens it);
 *                              # stays; other schemes (mailto:, javascript:, data:, file: …) go
 *   img 1 × 1                  gone (a tracker)
 *   src                        cid: → the attached picture, built in (data:); anything else: gone,
 *                              its alt text (or "a picture from the web") instead; HTML (web: not
 *                              Private HTML): pictures from the web stay (src, background, url()),
 *                              1 × 1 ones (trackers) go all the same
 *   style (attribute, <style>) url(…) that isn't data:, expression(), @import: made dead
 *
 * The rest stays as the sender made it: tables, colours, fonts that are there. */
#define _GNU_SOURCE
#include "mail.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

typedef struct {
    char *s;
    size_t n, cap;
} Buf;

static void put(Buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 16384;
        while (nc < b->n + n + 1)
            nc *= 2;
        char *p = realloc(b->s, nc);
        if (!p)
            return;
        b->s = p;
        b->cap = nc;
    }
    memcpy(b->s + b->n, s, n);
    b->n += n;
    b->s[b->n] = 0;
}

static void puts_(Buf *b, const char *s)
{
    put(b, s, strlen(s));
}

static int in(const char *name, const char *const *list)
{
    for (; *list; list++)
        if (!strcasecmp(name, *list))
            return 1;
    return 0;
}

static const char *const GONE_WITH_CONTENT[] = { "script", "iframe", "frame", "frameset", "object", "applet",
                                                 "embed", "noembed", "template", "svg", "math", "title",
                                                 "select", "textarea", "head-title", NULL };
static const char *const GONE_TAG[] = { "form", "input", "button", "option", "optgroup", "html", "head", "link",
                                        "meta", "base", "noscript", "basefont", "isindex", "keygen", "portal",
                                        "dialog", NULL };
static int WEB;                             /* pictures from the web allowed (HTML, not Private HTML) */

static const char *const GONE_ATTR[] = { "srcset", "srcdoc", "formaction", "action", "ping", "background",
                                         "dynsrc", "lowsrc", "xmlns", "http-equiv", NULL };

/* an attribute value as the browser would read it: entities undone, controls and spaces out, lower */
static void plain_value(const char *v, char *out, size_t n)
{
    size_t o = 0;
    for (const char *p = v; *p && o + 1 < n; p++) {
        if (*p == '&') {
            const char *semi = strchr(p, ';');
            if (semi && semi - p < 10) {
                unsigned c = 0;
                if (p[1] == '#')
                    c = (unsigned) (p[2] == 'x' || p[2] == 'X' ? strtoul(p + 3, NULL, 16) : strtoul(p + 2, NULL, 10));
                else if (!strncasecmp(p + 1, "colon;", 6))
                    c = ':';
                else if (!strncasecmp(p + 1, "tab;", 4) || !strncasecmp(p + 1, "newline;", 8))
                    c = ' ';
                if (c) {
                    if (c > 32 && c < 127)
                        out[o++] = (char) tolower((int) c);
                    p = semi;
                    continue;
                }
            }
        }
        if ((unsigned char) *p > 32)
            out[o++] = (char) tolower((unsigned char) *p);
    }
    out[o] = 0;
}

/* styles: no url() to the outside, no expression(), no @import */
static void style_pass(Buf *b, const char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        if (n - i >= 4 && !strncasecmp(s + i, "url(", 4)) {
            size_t j = i + 4;
            while (j < n && (s[j] == ' ' || s[j] == '"' || s[j] == '\''))
                j++;
            if ((n - j >= 5 && !strncasecmp(s + j, "data:", 5)) ||
                (WEB && ((n - j >= 7 && !strncasecmp(s + j, "http://", 7)) || (n - j >= 8 && !strncasecmp(s + j, "https://", 8))))) {
                put(b, s + i, 4);           /* a picture: built in, or (HTML) from the web */
            } else {
                puts_(b, "x-gone(");        /* not CSS: the rule is dropped by the browser */
            }
            i += 4;
            continue;
        }
        if (n - i >= 11 && (!strncasecmp(s + i, "expression(", 11) || !strncasecmp(s + i, "image-set(", 10))) {
            puts_(b, "x-gone(");        /* image-set("https://…") loads without url( */
            i += tolower((unsigned char) s[i]) == 'e' ? 11 : 10;
            continue;
        }
        if (n - i >= 7 && !strncasecmp(s + i, "@import", 7)) {
            puts_(b, "@x-gone");
            i += 7;
            continue;
        }
        put(b, s + i, 1);
        i++;
    }
}

/* CSS may write a letter as \75 or \u: a browser reads \75rl( as url(. So these letters first, then the pass above.
 * Only letters & the - of image-set: any other character written so (a quote, a bracket) stays as it is, there it means itself */
static void style_clean(Buf *b, const char *s, size_t n)
{
    char *t = malloc(2 * n + 1);
    size_t k = 0;
    if (!t)
        return;                         /* no style rather than an unread one */
    for (size_t i = 0; i < n;) {
        if (s[i] == '\\' && i + 1 < n) {
            size_t j = i + 1, hex;
            unsigned c = 0;
            while (j < n && j < i + 7 && isxdigit((unsigned char) s[j])) {
                c = c * 16 + (unsigned) (isdigit((unsigned char) s[j]) ? s[j] - '0' : tolower((unsigned char) s[j]) - 'a' + 10);
                j++;
            }
            hex = j;
            if (j == i + 1)             /* \ and the character itself */
                c = (unsigned char) s[j++];
            else if (j < n && s[j] == '\r' && j + 1 < n && s[j + 1] == '\n')
                j += 2;                 /* one space after the number belongs to it */
            else if (j < n && isspace((unsigned char) s[j]))
                j++;
            if (c < 128 && (isalpha((int) c) || c == '-')) {
                t[k++] = (char) c;
                i = j;
                continue;
            }
            if (hex > i + 1) {          /* a number stays one: with its space, or a letter undone after it would join it */
                memcpy(t + k, s + i, hex - i);
                k += hex - i;
                t[k++] = ' ';
                i = j;
                continue;
            }
            t[k++] = s[i++];            /* as it is, both: \\ isn't the start of another one */
            t[k++] = s[i++];
            continue;
        }
        t[k++] = s[i++];
    }
    style_pass(b, t, k);
    free(t);
}

static void attr_put(Buf *b, const char *name, const char *val)
{
    put(b, " ", 1);
    puts_(b, name);
    puts_(b, "=\"");
    for (const char *p = val; *p; p++) {
        if (*p == '"')
            puts_(b, "&quot;");
        else if (*p == '<')
            puts_(b, "&lt;");
        else
            put(b, p, 1);
    }
    put(b, "\"", 1);
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void data_uri(Buf *b, const char *type, const unsigned char *d, size_t n)
{
    puts_(b, " src=\"data:");
    puts_(b, type);
    puts_(b, ";base64,");
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned) d[i] << 16 | (i + 1 < n ? (unsigned) d[i + 1] << 8 : 0) | (i + 2 < n ? d[i + 2] : 0);
        char q[4] = { B64[v >> 18 & 63], B64[v >> 12 & 63], i + 1 < n ? B64[v >> 6 & 63] : '=', i + 2 < n ? B64[v & 63] : '=' };
        put(b, q, 4);
    }
    put(b, "\"", 1);
}

/* a picture's src: the attached one (cid:) built in; 1 put */
static int cid_src(Buf *b, const char *val, const char *raw, const Mail *m)
{
    if (strncasecmp(val, "cid:", 4))
        return 0;
    const char *id = val + 4;
    for (int i = 0; i < m->n_att; i++) {
        if (!*m->att[i].cid || strcmp(m->att[i].cid, id) || strncasecmp(m->att[i].type, "image/", 6))
            continue;
        size_t n;
        char *bytes = mime_part_bytes(raw, &m->att[i], &n);
        if (!bytes)
            return 0;
        char type[96];                      /* a type of words only: nothing else goes into the page */
        size_t k = 0;
        for (const char *t = m->att[i].type; *t && k + 1 < sizeof type; t++)
            if (isalnum((unsigned char) *t) || strchr("/+-.", *t))
                type[k++] = *t;
        type[k] = 0;
        data_uri(b, type, (const unsigned char *) bytes, n);
        free(bytes);
        return 1;
    }
    return 0;
}

/* one tag, from '<' to '>' (s, n): put as it may stay; *skip_to: a tag whose content goes too */
static void tag(Buf *b, const char *s, size_t n, const char *raw, const Mail *m, char *skip_to, size_t sn)
{
    size_t i = 1;
    int closing = 0;
    if (i < n && s[i] == '/')
        closing = 1, i++;
    char name[32];
    size_t k = 0;
    while (i < n && (isalnum((unsigned char) s[i]) || s[i] == '-') && k + 1 < sizeof name)
        name[k++] = (char) tolower((unsigned char) s[i++]);
    name[k] = 0;
    if (!*name)
        return;                             /* "< " and the like: dropped */
    if (in(name, GONE_WITH_CONTENT)) {
        if (!closing && !(n > 2 && s[n - 2] == '/'))
            snprintf(skip_to, sn, "%s", name);
        return;
    }
    if (in(name, GONE_TAG))
        return;
    int body = !strcmp(name, "body");
    if (closing) {
        puts_(b, body ? "</div>" : "</");
        if (!body) {
            puts_(b, name);
            put(b, ">", 1);
        }
        return;
    }
    put(b, "<", 1);
    puts_(b, body ? "div" : name);
    int img = !strcmp(name, "img") || !strcmp(name, "image"), had_alt = 0, had_src = 0, tiny = 0;
    size_t start = b->n;                    /* a tracker's tag goes again, whole */
    char alt[512] = "";
    while (i < n) {                         /* the attributes */
        while (i < n && (isspace((unsigned char) s[i]) || s[i] == '/'))
            i++;
        if (i >= n || s[i] == '>')
            break;
        char an[64];
        size_t a = 0;
        while (i < n && !isspace((unsigned char) s[i]) && s[i] != '=' && s[i] != '>' && s[i] != '/') {
            if (a + 1 < sizeof an)
                an[a++] = (char) tolower((unsigned char) s[i]);
            i++;
        }
        an[a] = 0;
        while (i < n && isspace((unsigned char) s[i]))
            i++;
        char val[8192] = "";
        if (i < n && s[i] == '=') {
            i++;
            while (i < n && isspace((unsigned char) s[i]))
                i++;
            size_t v = 0;
            if (i < n && (s[i] == '"' || s[i] == '\'')) {
                char q = s[i++];
                while (i < n && s[i] != q) {
                    if (v + 1 < sizeof val)
                        val[v++] = s[i];
                    i++;
                }
                i++;
            } else {
                while (i < n && !isspace((unsigned char) s[i]) && s[i] != '>') {
                    if (v + 1 < sizeof val)
                        val[v++] = s[i];
                    i++;
                }
            }
            val[v] = 0;
        }
        char plain[512];
        plain_value(val, plain, sizeof plain);
        int web_url = !strncmp(plain, "http:", 5) || !strncmp(plain, "https:", 6);
        if (WEB && !strcmp(an, "background") && web_url) {     /* a table cell's picture (HTML) */
            attr_put(b, an, val);
            continue;
        }
        if (!*an || !strncmp(an, "on", 2) || in(an, GONE_ATTR) || strchr(an, ':'))
            continue;                       /* events, and xlink:href and its kind */
        if (!strcmp(an, "href")) {          /* to the web: through slynxmail, which asks first */
            if (!strncmp(plain, "http:", 5) || !strncmp(plain, "https:", 6)) {
                char to[8300];
                snprintf(to, sizeof to, "slynxmail-link:%s", val);
                attr_put(b, an, to);
            } else if (plain[0] == '#') {
                attr_put(b, an, val);
            }
            continue;                       /* mailto:, javascript:, data:, file: …: a word, not a link */
        }
        if (!strcmp(an, "cite") || !strcmp(an, "longdesc"))
            continue;
        if (body && (!strcmp(an, "bgcolor") || !strcmp(an, "text"))) {     /* a div has none: as its style */
            char st[300];
            int ok = 1;
            for (const char *c = val; *c; c++)
                ok &= isalnum((unsigned char) *c) || *c == '#';
            if (ok && *val) {
                snprintf(st, sizeof st, "%s:%.200s", !strcmp(an, "bgcolor") ? "background-color" : "color", val);
                attr_put(b, "style", st);
            }
            continue;
        }
        if (img && (!strcmp(an, "width") || !strcmp(an, "height")) && atoi(val) <= 2 && *val && isdigit((unsigned char) *val))
            tiny = 1;                       /* a 1 × 1: a tracker, nothing to see */
        if (!strcmp(an, "src") || !strcmp(an, "poster") || !strcmp(an, "data")) {
            if (img && !had_src && !strcmp(an, "src") && cid_src(b, val, raw, m))
                had_src = 1;
            else if (img && !had_src && !strcmp(an, "src") && WEB && web_url) {
                attr_put(b, "src", val);    /* HTML: a picture from the web (1 × 1 ones still go, below) */
                had_src = 1;
            }
            continue;                       /* from the web (Private HTML), or anything else: not loaded */
        }
        if (!strcmp(an, "style")) {
            Buf st = { 0 };
            put(&st, "", 0);
            style_clean(&st, val, strlen(val));
            attr_put(b, an, st.s);
            free(st.s);
            continue;
        }
        if (!strcmp(an, "alt")) {
            had_alt = 1;
            mail_copy(alt, sizeof alt, val);
        }
        if (!strcmp(an, "alt") && img && !had_src)
            continue;                       /* put below, with what it was */
        attr_put(b, an, val);
    }
    if (img && tiny && (!had_src || WEB)) {  /* a 1 × 1: a tracker, from the web too */
        b->n = start;
        b->s[b->n] = 0;
        return;
    }
    if (img && !had_src) {                  /* a picture from the web: its words, never its bytes */
        char t[700];
        snprintf(t, sizeof t, "%s", had_alt && *alt ? alt : "a picture from the web");
        attr_put(b, "alt", t);
        attr_put(b, "title", "not loaded: from the web");
    } else if (img && had_alt) {
        attr_put(b, "alt", alt);
    }
    if (body)
        attr_put(b, "class", "sx-body");
    put(b, ">", 1);
}

char *html_clean(const char *h, const char *raw, const Mail *m, int web)
{
    WEB = web;
    Buf b = { 0 };
    put(&b, "", 0);
    size_t n = strlen(h);
    char skip_to[32] = "";
    int in_style = 0;
    for (size_t i = 0; i < n;) {
        if (*skip_to) {                     /* inside what goes with its content: to its end tag */
            const char *e = h + i;
            size_t sl = strlen(skip_to);
            for (;;) {
                e = strchr(e, '<');
                if (!e || (e[1] == '/' && !strncasecmp(e + 2, skip_to, sl) && !isalnum((unsigned char) e[2 + sl])))
                    break;
                e++;
            }
            if (!e)
                break;
            const char *gt = strchr(e, '>');
            i = gt ? (size_t) (gt - h) + 1 : n;
            *skip_to = 0;
            continue;
        }
        if (h[i] == '<') {
            if (!strncmp(h + i, "<!--", 4)) {   /* comments: gone (conditional ones too) */
                const char *e = strstr(h + i + 4, "-->");
                i = e ? (size_t) (e - h) + 3 : n;
                continue;
            }
            if (h[i + 1] == '!' || h[i + 1] == '?') {   /* <!DOCTYPE …>, <?xml …?> */
                const char *e = strchr(h + i, '>');
                i = e ? (size_t) (e - h) + 1 : n;
                continue;
            }
            if (!isalpha((unsigned char) h[i + 1]) && !(h[i + 1] == '/' && isalpha((unsigned char) h[i + 2]))) {
                if (!in_style)
                    puts_(&b, "&lt;");      /* "<9", "< ", "</3": text, as a browser reads it */
                i++;
                continue;
            }
            size_t e = i + 1;               /* the tag's end, quotes minded */
            char q = 0;
            while (e < n && (q || h[e] != '>')) {
                if (q && h[e] == q)
                    q = 0;
                else if (!q && (h[e] == '"' || h[e] == '\'') && isspace((unsigned char) h[e - 1]) == 0 && h[e - 1] == '=')
                    q = h[e];
                e++;
            }
            if (e >= n)
                break;
            const char *t = h + i;
            if (!strncasecmp(t, "<style", 6) && !isalnum((unsigned char) t[6])) {
                in_style = 1;
                puts_(&b, "<style>");
            } else if (!strncasecmp(t, "</style", 7)) {
                in_style = 0;
                puts_(&b, "</style>");
            } else {
                tag(&b, t, e - i + 1, raw, m, skip_to, sizeof skip_to);
            }
            i = e + 1;
            continue;
        }
        size_t e = i;                       /* text (or a style sheet's rules) up to the next tag */
        while (e < n && h[e] != '<')
            e++;
        if (in_style)
            style_clean(&b, h + i, e - i);
        else
            put(&b, h + i, e - i);
        i = e;
    }
    if (in_style)
        puts_(&b, "</style>");
    return b.s;
}
