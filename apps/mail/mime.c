/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A mail taken apart (apps/mail): RFC 5322 headers (folded lines), RFC 2047 encoded words, RFC 2045
 * parts (base64, quoted-printable), RFC 2231 file names, charsets through iconv, and HTML made a
 * text to read (no pictures, nothing fetched: a mail can't tell anyone it was opened). */
#define _GNU_SOURCE
#include "mail.h"
#include <ctype.h>
#include <errno.h>
#include <iconv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* ---- a growing text ---- */
typedef struct {
    char *s;
    size_t n, cap;
} Buf;

static void put(Buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 4096;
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

static void put_cp(Buf *b, unsigned cp)          /* one character as UTF-8 */
{
    char u[4];
    int n;
    if (cp < 0x80)
        u[0] = (char) cp, n = 1;
    else if (cp < 0x800)
        u[0] = (char) (0xc0 | cp >> 6), u[1] = (char) (0x80 | (cp & 63)), n = 2;
    else if (cp < 0x10000)
        u[0] = (char) (0xe0 | cp >> 12), u[1] = (char) (0x80 | (cp >> 6 & 63)), u[2] = (char) (0x80 | (cp & 63)), n = 3;
    else if (cp < 0x110000)
        u[0] = (char) (0xf0 | cp >> 18), u[1] = (char) (0x80 | (cp >> 12 & 63)), u[2] = (char) (0x80 | (cp >> 6 & 63)),
        u[3] = (char) (0x80 | (cp & 63)), n = 4;
    else
        return;
    put(b, u, (size_t) n);
}

/* ---- encodings ---- */
static int b64v(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c - 'A';
    if (c >= 'a' && c <= 'z')
        return c - 'a' + 26;
    if (c >= '0' && c <= '9')
        return c - '0' + 52;
    if (c == '+')
        return 62;
    if (c == '/')
        return 63;
    return -1;
}

static size_t b64_decode(const char *in, size_t n, char *out)   /* out: n bytes are enough */
{
    size_t o = 0;
    unsigned acc = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        int v = b64v((unsigned char) in[i]);
        if (v < 0)
            continue;                       /* line ends, '=' */
        acc = acc << 6 | (unsigned) v;
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out[o++] = (char) (acc >> bits & 0xff);
        }
    }
    return o;
}

static int hexv(int c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    c = tolower(c);
    return c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
}

static size_t qp_decode(const char *in, size_t n, char *out, int header)
{
    size_t o = 0;
    for (size_t i = 0; i < n; i++) {
        char c = in[i];
        if (c == '=' && i + 1 < n && (in[i + 1] == '\r' || in[i + 1] == '\n')) {   /* a soft line end */
            i++;
            if (in[i] == '\r' && i + 1 < n && in[i + 1] == '\n')
                i++;
        } else if (c == '=' && i + 2 < n && hexv((unsigned char) in[i + 1]) >= 0 && hexv((unsigned char) in[i + 2]) >= 0) {
            out[o++] = (char) (hexv((unsigned char) in[i + 1]) << 4 | hexv((unsigned char) in[i + 2]));
            i += 2;
        } else if (c == '_' && header) {
            out[o++] = ' ';
        } else {
            out[o++] = c;
        }
    }
    return o;
}

static int utf8_ok(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned c = s[i];
        int k = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
        if (k < 0 || i + (size_t) k >= n + (k ? 0 : 1))
            return 0;
        for (int j = 1; j <= k; j++)
            if (i + (size_t) j >= n || (s[i + (size_t) j] & 0xc0) != 0x80)
                return 0;
        i += (size_t) k + 1;
    }
    return 1;
}

char *mime_to_utf8(const char *s, size_t n, const char *charset)
{
    char cs[64];
    mail_copy(cs, sizeof cs, charset && *charset ? charset : "us-ascii");
    if (!strcasecmp(cs, "us-ascii") || !strcasecmp(cs, "ascii") || !strcasecmp(cs, "utf-8") || !strcasecmp(cs, "utf8")) {
        if (utf8_ok((const unsigned char *) s, n)) {
            char *r = malloc(n + 1);
            if (r) {
                memcpy(r, s, n);
                r[n] = 0;
            }
            return r;
        }
        snprintf(cs, sizeof cs, "WINDOWS-1252");    /* said ASCII or UTF-8 but isn't: the usual culprit */
    }
    if (!strcasecmp(cs, "iso-8859-1") || !strcasecmp(cs, "latin1"))
        snprintf(cs, sizeof cs, "WINDOWS-1252");    /* what "Latin-1" mails really are (curly quotes) */
    iconv_t cd = iconv_open("UTF-8", cs);
    if (cd == (iconv_t) -1)
        cd = iconv_open("UTF-8", "WINDOWS-1252");
    Buf b = { 0 };
    put(&b, "", 0);
    char out[4096];
    char *in = (char *) s;
    size_t left = n;
    while (left) {
        char *o = out;
        size_t ol = sizeof out;
        size_t r = iconv(cd, &in, &left, &o, &ol);
        put(&b, out, (size_t) (o - out));
        if (r == (size_t) -1) {
            if (errno == E2BIG)
                continue;
            put_cp(&b, 0xfffd);             /* a byte it can't read: � and on */
            in++;
            left--;
        }
    }
    iconv_close(cd);
    return b.s;
}

/* ---- headers ---- */
static size_t head_end(const char *raw, size_t n)     /* where the body starts */
{
    for (size_t i = 0; i < n; i++) {
        if (raw[i] != '\n')
            continue;
        if (i + 1 < n && raw[i + 1] == '\n')
            return i + 2;
        if (i + 2 < n && raw[i + 1] == '\r' && raw[i + 2] == '\n')
            return i + 3;
    }
    return n;
}

int mime_header(const char *h, size_t n, const char *name, char *out, size_t on)
{
    size_t nl = strlen(name);
    *out = 0;
    for (size_t i = 0; i < n;) {
        size_t e = i;
        while (e < n && h[e] != '\n')
            e++;
        if (e == i || (e == i + 1 && h[i] == '\r'))
            break;                          /* the blank line: the headers end */
        if (e - i > nl && !strncasecmp(h + i, name, nl) && h[i + nl] == ':') {
            size_t o = 0;
            size_t p = i + nl + 1;
            for (;;) {
                for (; p < e && o + 1 < on; p++)
                    if (h[p] != '\r')
                        out[o++] = h[p] == '\t' ? ' ' : h[p];
                if (e + 1 < n && (h[e + 1] == ' ' || h[e + 1] == '\t')) {     /* folded on */
                    p = e + 1;
                    e = p;
                    while (e < n && h[e] != '\n')
                        e++;
                    continue;
                }
                break;
            }
            out[o] = 0;
            char *t = out;
            while (*t == ' ')
                t++;
            memmove(out, t, strlen(t) + 1);
            return 1;
        }
        i = e + 1;
    }
    return 0;
}

void mime_words(const char *in, char *out, size_t on)
{
    Buf b = { 0 };
    put(&b, "", 0);
    const char *s = in;
    int last_word = 0;                      /* spaces between two encoded words go */
    while (*s) {
        if (s[0] == '=' && s[1] == '?') {
            const char *q1 = strchr(s + 2, '?');
            const char *q2 = q1 ? strchr(q1 + 1, '?') : NULL;
            const char *end = q2 ? strstr(q2 + 1, "?=") : NULL;
            if (q1 && q2 && end && q2 == q1 + 2) {
                char cs[64];
                snprintf(cs, sizeof cs, "%.*s", (int) (q1 - s - 2), s + 2);
                char *star = strchr(cs, '*');   /* RFC 2231's language */
                if (star)
                    *star = 0;
                int kind = toupper((unsigned char) q1[1]);
                const char *data = q2 + 1;
                size_t dn = (size_t) (end - data);
                char *raw = malloc(dn + 1);
                if (raw) {
                    size_t rn = kind == 'B' ? b64_decode(data, dn, raw) : qp_decode(data, dn, raw, 1);
                    char *u = mime_to_utf8(raw, rn, cs);
                    if (u) {
                        puts_(&b, u);
                        free(u);
                    }
                    free(raw);
                }
                s = end + 2;
                last_word = 1;
                continue;
            }
        }
        if (last_word && (*s == ' ' || *s == '\t')) {   /* only spaces up to the next encoded word? */
            const char *t = s;
            while (*t == ' ' || *t == '\t')
                t++;
            if (t[0] == '=' && t[1] == '?') {
                s = t;
                continue;
            }
        }
        const char *t = s;                  /* plain text up to the next =? */
        while (*t && !(t[0] == '=' && t[1] == '?'))
            t++;
        char *u = mime_to_utf8(s, (size_t) (t - s), "utf-8");   /* raw 8-bit: UTF-8, else Windows-1252 */
        if (u) {
            puts_(&b, u);
            free(u);
        }
        if (t > s)
            last_word = 0;
        if (*t && t == s) {                 /* a "=?" that isn't a word: as it is */
            put(&b, s, 2);
            t = s + 2;
            last_word = 0;
        }
        s = t;
    }
    snprintf(out, on, "%s", b.s ? b.s : "");
    /* no control characters (a tab or a line end in a subject breaks the list's columns) */
    for (char *p = out; *p; p++)
        if ((unsigned char) *p < 32)
            *p = ' ';
    free(b.s);
}

int mime_address(const char *from, char *out, size_t on)
{
    *out = 0;
    const char *lt = strrchr(from, '<'), *gt = lt ? strchr(lt, '>') : NULL;
    const char *a = NULL, *e = NULL;
    if (lt && gt) {
        a = lt + 1, e = gt;
    } else {
        const char *at = strchr(from, '@');
        if (!at)
            return 0;
        a = at, e = at;
        while (a > from && !strchr(" \t,;:\"(", a[-1]))
            a--;
        while (*e && !strchr(" \t,;\")", *e))
            e++;
    }
    while (a < e && *a == ' ')
        a++;
    size_t n = (size_t) (e - a);
    if (!n || n + 1 > on || !memchr(a, '@', n))
        return 0;
    for (size_t i = 0; i < n; i++)
        out[i] = (char) tolower((unsigned char) a[i]);
    out[n] = 0;
    return 1;
}

void mime_who(const char *from, char *out, size_t on)
{
    const char *lt = strrchr(from, '<');
    if (lt && lt > from) {
        const char *a = from, *e = lt;
        while (a < e && (*a == ' ' || *a == '"'))
            a++;
        while (e > a && (e[-1] == ' ' || e[-1] == '"'))
            e--;
        if (e > a) {
            snprintf(out, on, "%.*s", (int) (e - a), a);
            return;
        }
    }
    if (!mime_address(from, out, on))
        snprintf(out, on, "%s", from);
}

/* a parameter of a Content-Type or Content-Disposition: name="x", name*=utf-8''%e2…, name*0=…
 * name*1=… (RFC 2231), unquoted; 1 found */
static int param(const char *v, const char *name, char *out, size_t on)
{
    Buf b = { 0 };
    put(&b, "", 0);
    char cs[48] = "";
    int found = 0;
    size_t nl = strlen(name);
    for (int part = -1; part < 64; part++) {
        int got = 0;
        for (const char *p = strchr(v, ';'); p; p = strchr(p + 1, ';')) {
            const char *k = p + 1;
            while (*k == ' ')
                k++;
            if (strncasecmp(k, name, nl))
                continue;
            const char *r = k + nl;
            int ext = 0, num = -1;
            if (*r == '*') {
                r++;
                if (isdigit((unsigned char) *r)) {
                    num = (int) strtol(r, (char **) &r, 10);
                    if (*r == '*')
                        ext = 1, r++;
                } else {
                    ext = 1;
                }
            }
            if (*r != '=' || num != part)
                continue;
            r++;
            char val[1024];
            size_t o = 0;
            if (*r == '"') {
                for (r++; *r && *r != '"' && o + 1 < sizeof val; r++) {
                    if (*r == '\\' && r[1])
                        r++;
                    val[o++] = *r;
                }
            } else {
                for (; *r && *r != ';' && *r != ' ' && o + 1 < sizeof val; r++)
                    val[o++] = *r;
            }
            val[o] = 0;
            const char *dv = val;
            if (ext) {                      /* charset'language'%xx… */
                if (part <= 0) {
                    const char *q = strchr(val, '\'');
                    const char *q2 = q ? strchr(q + 1, '\'') : NULL;
                    if (q && q2) {
                        snprintf(cs, sizeof cs, "%.*s", (int) (q - val), val);
                        dv = q2 + 1;
                    }
                }
                char dec[1024];
                size_t d = 0;
                for (const char *s = dv; *s && d + 1 < sizeof dec; s++) {
                    if (*s == '%' && hexv((unsigned char) s[1]) >= 0 && hexv((unsigned char) s[2]) >= 0) {
                        dec[d++] = (char) (hexv((unsigned char) s[1]) << 4 | hexv((unsigned char) s[2]));
                        s += 2;
                    } else {
                        dec[d++] = *s;
                    }
                }
                put(&b, dec, d);
            } else {
                puts_(&b, dv);
            }
            got = found = 1;
            break;
        }
        if (part >= 0 && !got)
            break;
        if (part == -1 && got)             /* a whole one: no parts after it */
            break;
    }
    if (found) {
        if (*cs) {
            char *u = mime_to_utf8(b.s, b.n, cs);
            snprintf(out, on, "%s", u ? u : "");
            free(u);
        } else {
            mime_words(b.s, out, on);       /* some send =?…?= in a file name anyway */
        }
    }
    free(b.s);
    return found;
}

/* ---- parts ---- */
typedef struct {
    const char *raw;
    Mail *m;
    Buf text;
    int depth;
} Walk;

static char *body_bytes(const char *raw, size_t off, size_t len, int enc, size_t *on)
{
    char *o = malloc(len + 1);
    if (!o)
        return NULL;
    size_t n = enc == 1 ? b64_decode(raw + off, len, o) : enc == 2 ? qp_decode(raw + off, len, o, 0) : (memcpy(o, raw + off, len), len);
    o[n] = 0;
    *on = n;
    return o;
}

char *mime_part_bytes(const char *raw, const Part *p, size_t *out_n)
{
    return body_bytes(raw, p->off, p->len, p->enc, out_n);
}

static void add_text(Walk *w, const char *u, int html)
{
    Buf *t = &w->text;
    if (t->n)
        puts_(t, "\n\n");
    for (const char *s = u; *s; s++)       /* CR LF → LF */
        if (*s != '\r')
            put(t, s, 1);
    if (html)
        w->m->html = 1;
}

static void entity(Walk *w, size_t off, size_t len);

/* the parts of a multipart body between its boundaries: their offsets; how many */
static int parts_of(const char *raw, const char *ct, size_t off, size_t len, size_t *at, size_t *end, int max)
{
    char bound[256];
    if (!param(ct, "boundary", bound, sizeof bound) || !*bound)
        return 0;
    char mark[300];
    int ml = snprintf(mark, sizeof mark, "--%s", bound);
    int n = 0;
    size_t i = off, stop = off + len, start = 0;
    int open = 0;
    while (i < stop) {
        size_t e = i;
        while (e < stop && raw[e] != '\n')
            e++;
        size_t ll = e - i;
        if (ll && raw[i + ll - 1] == '\r')
            ll--;
        if (ll >= (size_t) ml && !memcmp(raw + i, mark, (size_t) ml)) {
            int last = ll >= (size_t) ml + 2 && raw[i + ml] == '-' && raw[i + ml + 1] == '-';
            if (open && n < max) {
                size_t pe = i;              /* the line end before the boundary belongs to it */
                if (pe > start && raw[pe - 1] == '\n')
                    pe--;
                if (pe > start && raw[pe - 1] == '\r')
                    pe--;
                at[n] = start, end[n] = pe, n++;
            }
            open = !last;
            start = e + 1;
            if (last)
                break;
        }
        i = e + 1;
    }
    return n;
}

/* the parts of a multipart body; alternative: only the best one (plain text before HTML) */
static void multipart(Walk *w, const char *type, const char *ct, size_t off, size_t len)
{
    const char *raw = w->raw;
    size_t at[256], end[256];
    int n = parts_of(raw, ct, off, len, at, end, 256);
    if (!strcasecmp(type, "multipart/alternative")) {
        int best = -1, best_score = -1;
        for (int k = 0; k < n; k++) {
            char h[512];
            size_t he = head_end(raw + at[k], end[k] - at[k]);
            if (!mime_header(raw + at[k], he, "Content-Type", h, sizeof h))
                snprintf(h, sizeof h, "text/plain");
            int score = !strncasecmp(h, "text/plain", 10) ? 3 : !strncasecmp(h, "multipart/", 10) ? 2
                      : !strncasecmp(h, "text/html", 9) ? 1 : 0;
            if (score >= best_score)        /* the later of equals: the richer one, as senders order them */
                best = k, best_score = score;
        }
        if (best >= 0)
            entity(w, at[best], end[best] - at[best]);
        return;
    }
    for (int k = 0; k < n; k++)
        entity(w, at[k], end[k] - at[k]);
}

static void entity(Walk *w, size_t off, size_t len)
{
    if (w->depth > 20)
        return;
    w->depth++;
    const char *raw = w->raw + off;
    size_t he = head_end(raw, len);
    char ct[1024], cte[64], cd[1024], type[96];
    if (!mime_header(raw, he, "Content-Type", ct, sizeof ct))
        snprintf(ct, sizeof ct, "text/plain");
    mime_header(raw, he, "Content-Transfer-Encoding", cte, sizeof cte);
    mime_header(raw, he, "Content-Disposition", cd, sizeof cd);
    size_t tl = strcspn(ct, "; \t");
    snprintf(type, sizeof type, "%.*s", (int) tl, ct);
    for (char *p = type; *p; p++)
        *p = (char) tolower((unsigned char) *p);
    int enc = !strncasecmp(cte, "base64", 6) ? 1 : !strncasecmp(cte, "quoted-printable", 16) ? 2 : 0;
    size_t boff = off + he, blen = len - he;
    char name[256] = "";
    if (!param(cd, "filename", name, sizeof name))
        param(ct, "name", name, sizeof name);
    int attached = !strncasecmp(cd, "attachment", 10);
    if (!strncmp(type, "multipart/", 10)) {
        multipart(w, type, ct, boff, blen);
    } else if (!attached && (!strcmp(type, "text/plain") || !strcmp(type, "text/html")) && !(*name && strcmp(type, "text/plain"))) {
        char cs[64] = "";
        param(ct, "charset", cs, sizeof cs);
        size_t bn;
        char *b = body_bytes(w->raw, boff, blen, enc, &bn);
        if (b) {
            char *u = mime_to_utf8(b, bn, cs);
            if (u) {
                if (!strcmp(type, "text/html")) {
                    char *t = mime_html_text(u, strlen(u));
                    if (t)
                        add_text(w, t, 1);
                    free(t);
                } else {
                    add_text(w, u, 0);
                }
                free(u);
            }
            free(b);
        }
    } else if (w->m->n_att < MAIL_ATTACH) {
        Part *p = &w->m->att[w->m->n_att++];
        memset(p, 0, sizeof *p);
        if (!*name && !strcmp(type, "message/rfc822"))
            mail_copy(name, sizeof name, "mail.eml");
        if (!*name) {
            const char *sl = strchr(type, '/');
            snprintf(name, sizeof name, "part-%d.%s", w->m->n_att, sl && sl[1] ? sl + 1 : "bin");
        }
        for (char *s = name; *s; s++)       /* a file name, never a path */
            if (*s == '/' || *s == '\\')
                *s = '_';
        mail_copy(p->name, sizeof p->name, name);
        mail_copy(p->type, sizeof p->type, type);
        p->off = boff, p->len = blen, p->enc = enc;
        char cid[300];
        if (mime_header(raw, he, "Content-ID", cid, sizeof cid)) {
            char *a = cid, *e;
            while (*a == '<' || *a == ' ')
                a++;
            if ((e = strchr(a, '>')))
                *e = 0;
            mail_copy(p->cid, sizeof p->cid, a);
        }
    }
    w->depth--;
}

/* the first HTML part anywhere (in an alternative too, where the plain text was shown) */
static void find_html(const char *raw, size_t off, size_t len, int depth, Mail *m)
{
    if (m->has_html || depth > 20)
        return;
    const char *r = raw + off;
    size_t he = head_end(r, len);
    char ct[1024], cte[64], cd[256];
    if (!mime_header(r, he, "Content-Type", ct, sizeof ct))
        return;
    mime_header(r, he, "Content-Transfer-Encoding", cte, sizeof cte);
    mime_header(r, he, "Content-Disposition", cd, sizeof cd);
    if (!strncasecmp(ct, "multipart/", 10)) {
        size_t at[256], end[256];
        int n = parts_of(raw, ct, off + he, len - he, at, end, 256);
        for (int k = 0; k < n && !m->has_html; k++)
            find_html(raw, at[k], end[k] - at[k], depth + 1, m);
    } else if (!strncasecmp(ct, "text/html", 9) && strncasecmp(cd, "attachment", 10)) {
        m->has_html = 1;
        m->html_off = off + he, m->html_len = len - he;
        m->html_enc = !strncasecmp(cte, "base64", 6) ? 1 : !strncasecmp(cte, "quoted-printable", 16) ? 2 : 0;
        param(ct, "charset", m->html_cs, sizeof m->html_cs);
    }
}

char *mime_html_utf8(const char *raw, const Mail *m)
{
    if (!m->has_html)
        return NULL;
    size_t bn;
    char *b = body_bytes(raw, m->html_off, m->html_len, m->html_enc, &bn);
    if (!b)
        return NULL;
    char *u = mime_to_utf8(b, bn, m->html_cs);
    free(b);
    return u;
}

int mime_parse(const char *raw, size_t n, Mail *m)
{
    memset(m, 0, sizeof *m);
    size_t he = head_end(raw, n);
    char v[4096];
    if (mime_header(raw, he, "From", v, sizeof v))
        mime_words(v, m->from, sizeof m->from);
    if (mime_header(raw, he, "To", v, sizeof v))
        mime_words(v, m->to, sizeof m->to);
    if (mime_header(raw, he, "Cc", v, sizeof v))
        mime_words(v, m->cc, sizeof m->cc);
    if (mime_header(raw, he, "Subject", v, sizeof v))
        mime_words(v, m->subject, sizeof m->subject);
    mime_header(raw, he, "Date", m->date, sizeof m->date);
    mime_header(raw, he, "Message-ID", m->msgid, sizeof m->msgid);
    if (mime_header(raw, he, "Reply-To", v, sizeof v))
        mime_words(v, m->reply_to, sizeof m->reply_to);
    mime_header(raw, he, "References", m->references, sizeof m->references);
    Walk w = { raw, m, { 0 }, 0 };
    put(&w.text, "", 0);
    entity(&w, 0, n);
    find_html(raw, 0, n, 0, m);
    m->text = w.text.s;
    m->sig_at = -1;                         /* the signature: after the last "-- " line (RFC 3676 4.3) */
    for (char *p = m->text; p && *p; p = strchr(p, '\n') ? strchr(p, '\n') + 1 : NULL)
        if (!strncmp(p, "-- \n", 4) || !strcmp(p, "-- ") || !strncmp(p, "--\n", 3))
            m->sig_at = (int) (p - m->text);
    return 1;
}

void mime_free(Mail *m)
{
    free(m->text);
    m->text = NULL;
    m->n_att = 0;                           /* its attachments were its own */
}

/* ---- HTML → text ---- */
static const struct { const char *name; unsigned cp; } ENT[] = {
    { "nbsp", 0xa0 }, { "amp", '&' }, { "lt", '<' }, { "gt", '>' }, { "quot", '"' }, { "apos", '\'' },
    { "copy", 0xa9 }, { "reg", 0xae }, { "trade", 0x2122 }, { "hellip", 0x2026 }, { "mdash", 0x2014 },
    { "ndash", 0x2013 }, { "lsquo", 0x2018 }, { "rsquo", 0x2019 }, { "ldquo", 0x201c }, { "rdquo", 0x201d },
    { "laquo", 0xab }, { "raquo", 0xbb }, { "bull", 0x2022 }, { "middot", 0xb7 }, { "euro", 0x20ac },
    { "pound", 0xa3 }, { "yen", 0xa5 }, { "cent", 0xa2 }, { "deg", 0xb0 }, { "times", 0xd7 }, { "zwnj", 0x200c },
    { "zwj", 0x200d }, { "shy", 0xad }, { "auml", 0xe4 }, { "ouml", 0xf6 }, { "uuml", 0xfc }, { "Auml", 0xc4 },
    { "Ouml", 0xd6 }, { "Uuml", 0xdc }, { "szlig", 0xdf }, { "eacute", 0xe9 }, { "egrave", 0xe8 }, { "aacute", 0xe1 },
};

static int tag_is(const char *t, const char *name)
{
    size_t n = strlen(name);
    return !strncasecmp(t, name, n) && (t[n] == '>' || t[n] == ' ' || t[n] == '/' || t[n] == '\t' || t[n] == '\n' || t[n] == '\r');
}

static void newline(Buf *b, int want)      /* at most want line ends in a row */
{
    int have = 0;
    for (size_t i = b->n; i > 0 && b->s[i - 1] == '\n'; i--)
        have++;
    while (b->n && b->s[b->n - 1] == ' ')
        b->s[--b->n] = 0;
    if (!b->n)
        return;
    for (; have < want; have++)
        put(b, "\n", 1);
}

char *mime_html_text(const char *h, size_t n)
{
    Buf b = { 0 };
    put(&b, "", 0);
    char href[1024] = "";
    size_t link_from = 0;
    int pre = 0;
    for (size_t i = 0; i < n;) {
        if (h[i] == '<') {
            if (!strncmp(h + i, "<!--", 4)) {
                const char *e = strstr(h + i + 4, "-->");
                i = e ? (size_t) (e - h) + 3 : n;
                continue;
            }
            const char *t = h + i + 1;
            int closing = *t == '/';
            if (closing)
                t++;
            const char *gt = memchr(h + i, '>', n - i);
            size_t te = gt ? (size_t) (gt - h) + 1 : n;
            if (!closing && (tag_is(t, "style") || tag_is(t, "script") || tag_is(t, "head") || tag_is(t, "title"))) {
                char endtag[16];
                snprintf(endtag, sizeof endtag, "</%.*s", tag_is(t, "style") ? 5 : tag_is(t, "script") ? 6 : tag_is(t, "head") ? 4 : 5, t);
                const char *e = strcasestr(h + te, endtag);
                const char *e2 = e ? strchr(e, '>') : NULL;
                i = e2 ? (size_t) (e2 - h) + 1 : n;
                continue;
            }
            if (tag_is(t, "br")) {
                newline(&b, 1);
                if (b.n && b.s[b.n - 1] != '\n')
                    put(&b, "\n", 1);
            } else if (tag_is(t, "p") || tag_is(t, "div") || tag_is(t, "table") || tag_is(t, "blockquote") || tag_is(t, "ul") || tag_is(t, "ol")
                       || (t[0] == 'h' && t[1] >= '1' && t[1] <= '6')) {
                newline(&b, tag_is(t, "div") ? 1 : 2);
            } else if (tag_is(t, "tr")) {
                newline(&b, 1);
            } else if (tag_is(t, "td") || tag_is(t, "th")) {
                if (!closing && b.n && b.s[b.n - 1] != '\n')
                    put(&b, "  ", 2);
            } else if (tag_is(t, "li")) {
                if (!closing) {
                    newline(&b, 1);
                    puts_(&b, "• ");
                }
            } else if (tag_is(t, "hr")) {
                newline(&b, 1);
                puts_(&b, "──────────");
                newline(&b, 1);
            } else if (tag_is(t, "pre")) {
                pre = !closing;
                newline(&b, 1);
            } else if (tag_is(t, "a")) {
                if (!closing) {
                    *href = 0;
                    const char *hr = strcasestr(t, "href=");
                    if (hr && hr < h + te) {
                        hr += 5;
                        char q = *hr == '"' || *hr == '\'' ? *hr++ : ' ';
                        size_t k = 0;
                        while (hr < h + te && *hr != q && *hr != '>' && k + 1 < sizeof href)
                            href[k++] = *hr++;
                        href[k] = 0;
                    }
                    link_from = b.n;
                } else if (*href && (!strncasecmp(href, "http", 4) || !strncasecmp(href, "mailto:", 7))) {
                    /* the link's address after its words, unless the words are the address */
                    char words[1024];
                    snprintf(words, sizeof words, "%.*s", (int) (b.n - link_from), b.s + link_from);
                    const char *bare = !strncasecmp(href, "mailto:", 7) ? href + 7 : href;
                    if (!strstr(words, bare)) {
                        char *amp;          /* &amp; in the address was never decoded: do it */
                        while ((amp = strstr(href, "&amp;")))
                            memmove(amp + 1, amp + 5, strlen(amp + 5) + 1);
                        puts_(&b, " <");
                        puts_(&b, bare);
                        puts_(&b, ">");
                    }
                    *href = 0;
                }
            } else if (tag_is(t, "img") && !closing) {
                const char *alt = strcasestr(t, "alt=");
                if (alt && alt < h + te && (alt[4] == '"' || alt[4] == '\'')) {
                    const char *e = memchr(alt + 5, alt[4], (size_t) (h + te - alt - 5));
                    if (e && e > alt + 5) {
                        puts_(&b, "[");
                        put(&b, alt + 5, (size_t) (e - alt - 5));
                        puts_(&b, "]");
                    }
                }
            }
            i = te;
            continue;
        }
        if (h[i] == '&') {
            const char *semi = memchr(h + i, ';', n - i < 12 ? n - i : 12);
            if (semi) {
                const char *e = h + i + 1;
                unsigned cp = 0;
                int ok = 0;
                if (*e == '#') {
                    cp = (unsigned) (e[1] == 'x' || e[1] == 'X' ? strtoul(e + 2, NULL, 16) : strtoul(e + 1, NULL, 10));
                    ok = cp > 0;
                } else {
                    for (size_t k = 0; k < sizeof ENT / sizeof ENT[0]; k++)
                        if (strlen(ENT[k].name) == (size_t) (semi - e) && !strncmp(e, ENT[k].name, (size_t) (semi - e))) {
                            cp = ENT[k].cp, ok = 1;
                            break;
                        }
                }
                if (ok) {
                    if (cp == 0xa0)
                        cp = ' ';
                    if (cp != 0xad && cp != 0x200c && cp != 0x200d && cp != 0x34f)
                        put_cp(&b, cp);
                    i = (size_t) (semi - h) + 1;
                    continue;
                }
            }
        }
        if (!pre && (h[i] == ' ' || h[i] == '\t' || h[i] == '\n' || h[i] == '\r')) {
            if (b.n && b.s[b.n - 1] != ' ' && b.s[b.n - 1] != '\n')
                put(&b, " ", 1);
            i++;
            continue;
        }
        if (h[i] != '\r')
            put(&b, h + i, 1);
        i++;
    }
    newline(&b, 0);
    while (b.n && (b.s[b.n - 1] == '\n' || b.s[b.n - 1] == ' '))
        b.s[--b.n] = 0;
    /* each line's leading spaces away (table cells leave them) */
    Buf o = { 0 };
    put(&o, "", 0);
    for (char *l = b.s; l && *l;) {
        char *nl = strchr(l, '\n');
        size_t len = nl ? (size_t) (nl - l) : strlen(l);
        size_t s = 0;
        while (s < len && l[s] == ' ')
            s++;
        put(&o, l + s, len - s);
        if (nl)
            put(&o, "\n", 1);
        l = nl ? nl + 1 : NULL;
    }
    free(b.s);
    return o.s;
}

/* ---- IMAP folder names: modified UTF-7 (RFC 3501 5.1.3) ---- */
void mime_utf7_decode(const char *in, char *out, size_t on)
{
    Buf b = { 0 };
    put(&b, "", 0);
    for (const char *s = in; *s;) {
        if (*s != '&') {
            put(&b, s++, 1);
            continue;
        }
        if (s[1] == '-') {
            put(&b, "&", 1);
            s += 2;
            continue;
        }
        const char *e = strchr(s + 1, '-');
        if (!e)
            e = s + strlen(s);
        unsigned acc = 0;
        int bits = 0;
        unsigned hi = 0;
        for (const char *p = s + 1; p < e; p++) {
            int v = *p == ',' ? 63 : b64v((unsigned char) *p);
            if (v < 0)
                continue;
            acc = acc << 6 | (unsigned) v;
            bits += 6;
            if (bits >= 16) {
                bits -= 16;
                unsigned u = acc >> bits & 0xffff;
                if (u >= 0xd800 && u < 0xdc00)
                    hi = u;
                else if (u >= 0xdc00 && u < 0xe000 && hi)
                    put_cp(&b, 0x10000 + ((hi - 0xd800) << 10) + (u - 0xdc00)), hi = 0;
                else
                    put_cp(&b, u);
            }
        }
        s = *e ? e + 1 : e;
    }
    snprintf(out, on, "%s", b.s);
    free(b.s);
}
