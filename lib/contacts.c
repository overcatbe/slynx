/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The contact book: see contacts.h. The file is built like slynxvault's (one sealed file, written
 * whole into a new one and renamed over it: never half a book); the cards inside are plain vCard
 * 4.0, so what Import reads and Export writes is the same thing the book keeps. */
#define _GNU_SOURCE
#include "slynx.h"
#include "contacts.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <iconv.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <wchar.h>
#include <wctype.h>

#define MAGIC "SLYNXCB1"
#define HEADER 60                       /* magic 8, four u32, salt 16, key id 8, nonce 12 */
#define NONCE_AT 48
#define T_COST 3
#define M_COST (64 * 1024)              /* KiB: the keyring's; opened once a session */
#define LANES 4
#define MAX_BOOK ((size_t) 64 << 20)    /* 64 MiB of cards: not an address book any more */
#define MAX_CARDS 200000

/* ---- memory: personal data, wiped when it goes ---- */
static char *dupn(const char *s, size_t n)
{
    char *d = malloc(n + 1);
    if (d) {
        memcpy(d, s, n);
        d[n] = 0;
    }
    return d;
}

static char *dup0(const char *s)
{
    return dupn(s ? s : "", s ? strlen(s) : 0);
}

static void free_text(char *s)
{
    if (s) {
        sx_wipe(s, strlen(s));
        free(s);
    }
}

/* a growing text */
typedef struct {
    char *s;
    size_t len, cap;
    int bad;
} Str;

static void str_grow(Str *o, size_t more)
{
    if (o->bad || o->len + more + 1 <= o->cap)
        return;
    size_t cap = o->cap ? o->cap : 1024;
    while (cap < o->len + more + 1)
        cap *= 2;
    char *n = malloc(cap);              /* not realloc: the old copy is wiped, not left behind */
    if (!n) {
        o->bad = 1;
        return;
    }
    if (o->s) {
        memcpy(n, o->s, o->len);
        sx_wipe(o->s, o->cap);
        free(o->s);
    }
    o->s = n;
    o->cap = cap;
    o->s[o->len] = 0;
}

static void str_put(Str *o, const char *s, size_t n)
{
    str_grow(o, n);
    if (!o->bad) {
        memcpy(o->s + o->len, s, n);
        o->len += n;
        o->s[o->len] = 0;
    }
}

static void str_puts(Str *o, const char *s)
{
    str_put(o, s, strlen(s));
}

static void str_putc(Str *o, char c)
{
    str_put(o, &c, 1);
}

static void str_free(Str *o)
{
    if (o->s) {
        sx_wipe(o->s, o->cap);
        free(o->s);
    }
    memset(o, 0, sizeof *o);
}

static char *str_take(Str *o)          /* its text (malloc'd), o empty again */
{
    if (o->bad) {
        str_free(o);
        return NULL;
    }
    char *s = o->s ? o->s : dup0("");
    memset(o, 0, sizeof *o);
    return s;
}

/* ---- a card's lines ---- */
int sx_card_is(const SxVProp *p, const char *name)
{
    const char *dot = strrchr(p->name, '.');
    return !strcasecmp(dot ? dot + 1 : p->name, name);
}

int sx_card_find(const SxCard *c, const char *name, int from)
{
    for (int i = from < 0 ? 0 : from; i < c->n; i++)
        if (sx_card_is(&c->p[i], name))
            return i;
    return -1;
}

int sx_card_add(SxCard *c, const char *name, const char *params, const char *value)
{
    if (c->n == c->cap) {
        int cap = c->cap ? c->cap * 2 : 16;
        SxVProp *m = realloc(c->p, sizeof *m * (size_t) cap);
        if (!m)
            return 0;
        c->p = m;
        c->cap = cap;
    }
    SxVProp *p = &c->p[c->n];
    p->name = dup0(name);
    p->params = dup0(params);
    p->value = dup0(value);
    if (!p->name || !p->params || !p->value) {
        free_text(p->name), free_text(p->params), free_text(p->value);
        return 0;
    }
    for (char *s = p->name; *s; s++)
        *s = (char) toupper((unsigned char) *s);
    c->n++;
    return 1;
}

char *sx_vescape(const char *text, int structured)
{
    Str o = { 0 };
    str_grow(&o, strlen(text));
    for (const char *s = text; *s; s++) {
        if (*s == '\\')
            str_puts(&o, "\\\\");
        else if (*s == '\n')
            str_puts(&o, "\\n");
        else if (*s == '\r')
            continue;
        else if (*s == ',')
            str_puts(&o, structured ? "," : "\\,");   /* in a structured part, a comma lists */
        else if (*s == ';')
            str_puts(&o, "\\;");
        else
            str_putc(&o, *s);
    }
    return str_take(&o);
}

int sx_card_add_text(SxCard *c, const char *name, const char *params, const char *text)
{
    char *v = sx_vescape(text, 0);
    int ok = v && sx_card_add(c, name, params, v);
    free_text(v);
    return ok;
}

void sx_card_drop_at(SxCard *c, int i)
{
    if (i < 0 || i >= c->n)
        return;
    free_text(c->p[i].name), free_text(c->p[i].params), free_text(c->p[i].value);
    memmove(&c->p[i], &c->p[i + 1], sizeof *c->p * (size_t) (c->n - i - 1));
    c->n--;
}

void sx_card_drop(SxCard *c, const char *name)
{
    for (int i = c->n - 1; i >= 0; i--)
        if (sx_card_is(&c->p[i], name))
            sx_card_drop_at(c, i);
}

void sx_card_free(SxCard *c)
{
    for (int i = 0; i < c->n; i++)
        free_text(c->p[i].name), free_text(c->p[i].params), free_text(c->p[i].value);
    free(c->p);
    memset(c, 0, sizeof *c);
}

void sx_cards_free(SxCard *cards, int n)
{
    for (int i = 0; i < n; i++)
        sx_card_free(&cards[i]);
    free(cards);
}

char *sx_vtext(const char *v)
{
    Str o = { 0 };
    str_grow(&o, strlen(v));
    for (const char *s = v; *s; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            str_putc(&o, *s == 'n' || *s == 'N' ? '\n' : *s);
        } else
            str_putc(&o, *s);
    }
    return str_take(&o);
}

void sx_vpart(const char *value, int part, char *out, size_t n)
{
    const char *s = value;
    for (int k = 0; k < part;) {        /* to the part's start: past `part` unescaped ; */
        if (!*s) {
            *out = 0;                   /* fewer parts than that */
            return;
        }
        if (*s == '\\' && s[1])
            s += 2;
        else if (*s++ == ';')
            k++;
    }
    size_t k = 0;
    for (; *s && *s != ';' && k + 1 < n; s++) {
        if (*s == '\\' && s[1]) {
            s++;
            out[k++] = *s == 'n' || *s == 'N' ? '\n' : *s;
        } else
            out[k++] = *s;
    }
    out[k] = 0;
}

char *sx_card_text(const SxCard *c, const char *name)
{
    int i = sx_card_find(c, name, 0);
    return i < 0 ? NULL : sx_vtext(c->p[i].value);
}

void sx_card_type(const SxVProp *p, char *out, size_t n)
{
    *out = 0;
    const char *s = p->params;
    while (*s) {
        size_t len = strcspn(s, ";");
        if (!strncasecmp(s, "TYPE=", 5)) {
            const char *v = s + 5, *end = s + len;
            if (*v == '"')
                v++;
            while (v < end) {
                size_t w = strcspn(v, ",\";");
                if (v + w > end)
                    w = (size_t) (end - v);
                if (w && strncasecmp(v, "pref", w)) {
                    snprintf(out, n, "%.*s", (int) w, v);
                    for (char *o = out; *o; o++)
                        *o = (char) tolower((unsigned char) *o);
                    return;
                }
                v += w + 1;
            }
        }
        s += len;
        if (*s)
            s++;
    }
}

void sx_card_name(const SxCard *c, char *out, size_t n)
{
    char *fn = sx_card_text(c, "FN");
    if (fn && *sx_trim(fn)) {
        snprintf(out, n, "%s", fn);
        free_text(fn);
        return;
    }
    free_text(fn);
    int i = sx_card_find(c, "N", 0);
    if (i >= 0) {
        char given[256], family[256];
        sx_vpart(c->p[i].value, 1, given, sizeof given);
        sx_vpart(c->p[i].value, 0, family, sizeof family);
        snprintf(out, n, "%s%s%s", given, *given && *family ? " " : "", family);
        if (*out)
            return;
    }
    if ((i = sx_card_find(c, "ORG", 0)) >= 0) {
        sx_vpart(c->p[i].value, 0, out, n);
        if (*out)
            return;
    }
    if ((i = sx_card_find(c, "EMAIL", 0)) >= 0) {
        char *e = sx_vtext(c->p[i].value);
        snprintf(out, n, "%s", e ? e : "");
        free_text(e);
        return;
    }
    *out = 0;
}

/* "19800517", "1980-05-17", "--0517", "--05-17", with a time after it or not */
static int parse_date(const char *v, int *y, int *m, int *d)
{
    char digits[16];
    int k = 0, noyear = !strncmp(v, "--", 2);
    for (const char *s = noyear ? v + 2 : v; *s && *s != 'T' && k < 15; s++)
        if (isdigit((unsigned char) *s))
            digits[k++] = *s;
        else if (*s != '-')
            return 0;
    digits[k] = 0;
    if (noyear && k == 4)
        *y = 0, *m = (digits[0] - '0') * 10 + digits[1] - '0', *d = (digits[2] - '0') * 10 + digits[3] - '0';
    else if (!noyear && k == 8)
        *y = atoi((char[]) { digits[0], digits[1], digits[2], digits[3], 0 }),
        *m = (digits[4] - '0') * 10 + digits[5] - '0', *d = (digits[6] - '0') * 10 + digits[7] - '0';
    else
        return 0;
    return *m >= 1 && *m <= 12 && *d >= 1 && *d <= 31;
}

int sx_card_bday(const SxCard *c, const char *what, int *y, int *m, int *d)
{
    int i = sx_card_find(c, what, 0);
    return i >= 0 && !strcasestr(c->p[i].params, "VALUE=text") && parse_date(c->p[i].value, y, m, d);
}

static void new_uid(char *out, size_t n)
{
    unsigned char r[16];
    if (!sx_random(r, sizeof r))
        memset(r, 0, sizeof r);
    r[6] = (unsigned char) ((r[6] & 0x0f) | 0x40);  /* a version 4 UUID */
    r[8] = (unsigned char) ((r[8] & 0x3f) | 0x80);
    snprintf(out, n, "urn:uuid:%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x", r[0], r[1],
             r[2], r[3], r[4], r[5], r[6], r[7], r[8], r[9], r[10], r[11], r[12], r[13], r[14], r[15]);
}

void sx_card_touch(SxCard *c)
{
    char t[32];
    time_t now = time(NULL);
    struct tm tm;
    gmtime_r(&now, &tm);
    strftime(t, sizeof t, "%Y%m%dT%H%M%SZ", &tm);
    sx_card_drop(c, "REV");
    sx_card_add(c, "REV", "", t);
}

static void card_complete(SxCard *c)    /* a UID and an FN, as 4.0 wants every card to have */
{
    if (sx_card_find(c, "UID", 0) < 0) {
        char u[64];
        new_uid(u, sizeof u);
        sx_card_add(c, "UID", "", u);
    }
    if (sx_card_find(c, "FN", 0) < 0) {
        char name[512];
        sx_card_name(c, name, sizeof name);
        sx_card_add_text(c, "FN", "", name);
    }
}

/* ---- reading vCard text ---- */
static int utf8_ok(const char *s, size_t n)
{
    const unsigned char *p = (const unsigned char *) s, *e = p + n;
    while (p < e) {
        int k = *p < 0x80 ? 0 : (*p & 0xe0) == 0xc0 ? 1 : (*p & 0xf0) == 0xe0 ? 2 : (*p & 0xf8) == 0xf0 ? 3 : -1;
        if (k < 0 || e - p <= k)
            return 0;
        for (int i = 1; i <= k; i++)
            if ((p[i] & 0xc0) != 0x80)
                return 0;
        p += k + 1;
    }
    return 1;
}

/* bytes in charset (NULL/"": UTF-8 if it is, else Windows-1252) → UTF-8, malloc'd */
static char *to_utf8(const char *s, size_t n, const char *charset)
{
    if ((!charset || !*charset || !strcasecmp(charset, "UTF-8") || !strcasecmp(charset, "UTF8")) && utf8_ok(s, n))
        return dupn(s, n);
    const char *from = charset && *charset && strcasecmp(charset, "UTF-8") ? charset : "WINDOWS-1252";
    iconv_t cd = iconv_open("UTF-8", from);
    if (cd == (iconv_t) -1 && (cd = iconv_open("UTF-8", "WINDOWS-1252")) == (iconv_t) -1)
        return dupn(s, n);
    size_t cap = n * 4 + 8, left = cap - 1, in_left = n;
    char *out = malloc(cap), *o = out, *in = (char *) s;
    if (!out) {
        iconv_close(cd);
        return NULL;
    }
    while (in_left && iconv(cd, &in, &in_left, &o, &left) == (size_t) -1) {
        if (errno != EILSEQ && errno != EINVAL)
            break;
        in++, in_left--;                    /* a byte it can't take: left out */
        if (left) {
            *o++ = '?';
            left--;
        }
    }
    iconv_close(cd);
    *o = 0;
    return out;
}

static int hexval(int c)
{
    return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static char *qp_decode(const char *s, size_t *n)
{
    Str o = { 0 };
    str_grow(&o, strlen(s));
    for (; *s; s++) {
        if (*s == '=' && hexval((unsigned char) s[1]) >= 0 && hexval((unsigned char) s[2]) >= 0) {
            str_putc(&o, (char) (hexval((unsigned char) s[1]) * 16 + hexval((unsigned char) s[2])));
            s += 2;
        } else if (*s == '=' && (s[1] == '\r' || s[1] == '\n' || !s[1]))
            ;                               /* a soft line break left over */
        else
            str_putc(&o, *s);
    }
    *n = o.len;
    return str_take(&o);
}

/* where the value starts: the first ':' outside quotes */
static const char *colon_of(const char *line)
{
    int q = 0;
    for (const char *s = line; *s; s++)
        if (*s == '"')
            q = !q;
        else if (*s == ':' && !q)
            return s;
    return NULL;
}

static int is_qp(const char *line)
{
    const char *c = colon_of(line);
    size_t n = c ? (size_t) (c - line) : strlen(line);
    for (size_t i = 0; i + 16 <= n; i++)
        if (!strncasecmp(line + i, "QUOTED-PRINTABLE", 16))
            return 1;
    return 0;
}

typedef struct {
    SxCard *c;
    int n, cap;
    int photos;
} Cards;

static SxCard *cards_new(Cards *cs)
{
    if (cs->n == cs->cap) {
        int cap = cs->cap ? cs->cap * 2 : 64;
        if (cap > MAX_CARDS)
            return NULL;
        SxCard *m = realloc(cs->c, sizeof *m * (size_t) cap);
        if (!m)
            return NULL;
        cs->c = m;
        cs->cap = cap;
    }
    SxCard *c = &cs->c[cs->n++];
    memset(c, 0, sizeof *c);
    return c;
}

/* a text that only uses the 2.1 way: newlines real, commas bare; written the 4.0 way */
static char *escape_21(const char *v, int structured)
{
    Str o = { 0 };
    for (const char *s = v; *s; s++) {
        if (*s == '\r')
            continue;
        if (*s == '\n')
            str_puts(&o, "\\n");
        else if (*s == ',' && !structured)
            str_puts(&o, "\\,");
        else if (*s == '\\' && s[1] == ';')
            str_puts(&o, "\\;"), s++;
        else if (*s == '\\')
            str_puts(&o, "\\\\");
        else
            str_putc(&o, *s);
    }
    return str_take(&o);
}

static int structured_name(const char *bare)
{
    static const char *const S[] = { "N", "ADR", "ORG", "GENDER", "CATEGORIES", "NICKNAME", NULL };
    for (int i = 0; S[i]; i++)
        if (!strcmp(bare, S[i]))
            return 1;
    return 0;
}

/* "1980-05-17" (3.0) → "19800517", "--05-17" → "--0517"; others as they are */
static void date_40(char *v)
{
    int y, m, d;
    if (!parse_date(v, &y, &m, &d))
        return;
    if (y)
        snprintf(v, strlen(v) + 1, "%04d%02d%02d", y, m, d);
    else
        snprintf(v, strlen(v) + 1, "--%02d%02d", m, d);
}

/* one unfolded line of a card: into c, the 4.0 way */
static void take_line(SxCard *c, const char *line, int version, int *photos)
{
    const char *colon = colon_of(line);
    if (!colon)
        return;
    size_t hn = (size_t) (colon - line);
    char *head = dupn(line, hn);
    if (!head)
        return;
    char *semi = head;
    for (int q = 0; *semi; semi++)          /* the name ends at the first ; outside quotes */
        if (*semi == '"')
            q = !q;
        else if (*semi == ';' && !q)
            break;
    char name[128];
    snprintf(name, sizeof name, "%.*s", (int) (semi - head), head);
    for (char *s = name; *s; s++)
        *s = (char) toupper((unsigned char) *s);
    const char *bare = strrchr(name, '.') ? strrchr(name, '.') + 1 : name;
    if (!*bare || !strcmp(bare, "VERSION") || !strcmp(bare, "PRODID") || !strcmp(bare, "BEGIN") ||
        !strcmp(bare, "END")) {
        free(head);
        return;
    }
    if (!strcmp(bare, "PHOTO") || !strcmp(bare, "LOGO")) {      /* no pictures in the book */
        if (!strcmp(bare, "PHOTO"))
            (*photos)++;
        free(head);
        return;
    }
    /* the parameters: TYPE gathered into one, ENCODING and CHARSET used here and dropped */
    Str types = { 0 }, rest = { 0 };
    char charset[64] = "";
    int qp = 0, b64 = 0, pref = 0;
    char *p = *semi ? semi + 1 : semi;
    while (*p) {
        char *e = p;
        for (int q = 0; *e; e++)
            if (*e == '"')
                q = !q;
            else if (*e == ';' && !q)
                break;
        char one[512];
        snprintf(one, sizeof one, "%.*s", (int) (e - p), p);
        p = *e ? e + 1 : e;
        char *eq = strchr(one, '=');
        char key[64], val[512];
        if (eq) {
            snprintf(key, sizeof key, "%.*s", (int) (eq - one), one);
            snprintf(val, sizeof val, "%s", eq + 1);
        } else {                            /* 2.1: a bare word */
            snprintf(val, sizeof val, "%s", one);
            snprintf(key, sizeof key, "%s", !strcasecmp(one, "QUOTED-PRINTABLE") || !strcasecmp(one, "BASE64") ||
                                                    !strcasecmp(one, "8BIT") || !strcasecmp(one, "7BIT")
                                                ? "ENCODING" : "TYPE");
        }
        for (char *s = key; *s; s++)
            *s = (char) toupper((unsigned char) *s);
        if (!strcmp(key, "ENCODING")) {
            qp |= !strcasecmp(val, "QUOTED-PRINTABLE");
            b64 |= !strcasecmp(val, "BASE64") || !strcasecmp(val, "b");
        } else if (!strcmp(key, "CHARSET"))
            snprintf(charset, sizeof charset, "%.63s", val);   /* a charset's name: short */
        else if (!strcmp(key, "TYPE")) {
            char *v = val;
            if (*v == '"') {
                v++;
                v[strcspn(v, "\"")] = 0;
            }
            char *save = NULL;
            for (char *t = strtok_r(v, ",", &save); t; t = strtok_r(NULL, ",", &save)) {
                for (char *s = t; *s; s++)
                    *s = (char) tolower((unsigned char) *s);
                if (!strcmp(t, "pref"))
                    pref = 1;
                else if (strcmp(t, "internet") && strcmp(t, "x400") && *t) {
                    if (types.len)
                        str_putc(&types, ',');
                    str_puts(&types, t);
                }
            }
        } else if (*key) {
            if (!strcmp(key, "PREF"))
                pref = 0;                   /* already there as a number */
            if (rest.len)
                str_putc(&rest, ';');
            str_puts(&rest, key);
            str_putc(&rest, '=');
            str_puts(&rest, val);
        }
    }
    Str params = { 0 };
    if (types.len) {
        str_puts(&params, "TYPE=");
        str_put(&params, types.s, types.len);
    }
    if (pref) {
        if (params.len)
            str_putc(&params, ';');
        str_puts(&params, "PREF=1");
    }
    if (rest.len) {
        if (params.len)
            str_putc(&params, ';');
        str_put(&params, rest.s, rest.len);
    }
    str_free(&types), str_free(&rest);
    /* the value */
    const char *raw = colon + 1;
    char *value = NULL;
    if (b64) {                              /* binary: only a key is kept (as a data: address) */
        if (!strcmp(bare, "KEY") && asprintf(&value, "data:application/pgp-keys;base64,%s", raw) < 0)
            value = NULL;
        if (!value) {
            str_free(&params);
            free(head);
            return;
        }
    } else {
        size_t n = strlen(raw);
        char *dec = qp ? qp_decode(raw, &n) : dupn(raw, n);
        char *u = dec ? to_utf8(dec, n, charset) : NULL;
        free_text(dec);
        if (u && (version < 30 || qp)) {    /* 2.1 (or real newlines from quoted-printable) */
            value = escape_21(u, structured_name(bare));
            free_text(u);
        } else
            value = u;
    }
    if (value) {
        if (!strcmp(bare, "BDAY") || !strcmp(bare, "ANNIVERSARY"))
            date_40(value);
        sx_card_add(c, name, params.s ? params.s : "", value);
    }
    free_text(value);
    str_free(&params);
    free(head);
}

int sx_vcard_read(const char *text, size_t len, SxCard **out, int *photos)
{
    Cards cs = { 0 };
    *out = NULL;
    if (photos)
        *photos = 0;
    const char *s = text, *end = text + len;
    if (len >= 3 && !memcmp(s, "\xef\xbb\xbf", 3))
        s += 3;
    Str line = { 0 };
    SxCard *cur = NULL;
    int ph = 0;
    int depth = 0, version = 40;
    for (;;) {
        /* one physical line */
        const char *nl = memchr(s, '\n', (size_t) (end - s));
        const char *le = nl ? nl : end;
        size_t ln = (size_t) (le - s);
        if (ln && s[ln - 1] == '\r')
            ln--;
        int more = s < end;
        int cont = more && ln && (*s == ' ' || *s == '\t') && line.len;
        int soft = more && line.len && line.s[line.len - 1] == '=' && is_qp(line.s);
        if (cont) {                         /* folded: the line goes on (one space eaten) */
            if (line.s[line.len - 1] == '=' && is_qp(line.s))
                line.len--;                 /* a soft break folded as well */
            str_put(&line, s + 1, ln - 1);
        }
        else if (soft) {                    /* quoted-printable's soft break: the = goes */
            line.len--;
            str_put(&line, s, ln);
        }
        if (!cont && !soft) {
            /* the line before is whole: use it */
            if (line.len) {
                if (!strncasecmp(line.s, "BEGIN:VCARD", 11)) {
                    if (depth++ == 0) {
                        cur = cards_new(&cs);
                        version = 40;
                        if (!cur)
                            break;
                    }
                } else if (!strncasecmp(line.s, "END:VCARD", 9)) {
                    if (depth > 0 && --depth == 0 && cur) {
                        card_complete(cur);
                        cur = NULL;
                    }
                } else if (depth == 1 && cur) {
                    if (!strncasecmp(line.s, "VERSION:", 8)) {
                        const char *v = line.s + 8;
                        version = !strncmp(v, "2.1", 3) ? 21 : !strncmp(v, "3.0", 3) ? 30 : 40;
                    } else
                        take_line(cur, line.s, version, &ph);
                }
            }
            line.len = 0;
            if (line.s)
                line.s[0] = 0;
            if (more)
                str_put(&line, s, ln);
        }
        if (!more)
            break;
        s = nl ? nl + 1 : end;
    }
    if (cur && depth > 0) {                 /* a last card without its END: kept */
        card_complete(cur);
    }
    str_free(&line);
    if (photos)
        *photos = ph;
    *out = cs.c;
    return cs.n;
}

/* one line written: folded at 75 bytes, never inside a character */
static void put_line(Str *o, const SxVProp *p)
{
    Str l = { 0 };
    str_puts(&l, p->name);
    if (*p->params) {
        str_putc(&l, ';');
        str_puts(&l, p->params);
    }
    str_putc(&l, ':');
    str_puts(&l, p->value);
    if (l.bad) {
        str_free(&l);
        return;
    }
    size_t at = 0, room = 75;
    while (l.len - at > room) {
        size_t k = room;
        while (k && ((unsigned char) l.s[at + k] & 0xc0) == 0x80)
            k--;
        str_put(o, l.s + at, k);
        str_puts(o, "\r\n ");
        at += k;
        room = 74;                          /* the space counts */
    }
    str_put(o, l.s + at, l.len - at);
    str_puts(o, "\r\n");
    str_free(&l);
}

char *sx_vcard_write(const SxCard *const *cards, int n)
{
    Str o = { 0 };
    for (int i = 0; i < n; i++) {
        str_puts(&o, "BEGIN:VCARD\r\nVERSION:4.0\r\nPRODID:-//slynx//contacts//EN\r\n");
        for (int k = 0; k < cards[i]->n; k++)
            put_line(&o, &cards[i]->p[k]);
        str_puts(&o, "END:VCARD\r\n");
    }
    return str_take(&o);
}

/* ---- CSV (Google's and Outlook's exports): the columns by their names ---- */
typedef struct {
    char **f;
    int n, cap;
} Row;

static void row_free(Row *r)
{
    for (int i = 0; i < r->n; i++)
        free_text(r->f[i]);
    free(r->f);
    memset(r, 0, sizeof *r);
}

/* one record (quoted fields may hold newlines); 0 at the end */
static int csv_row(const char **pos, const char *end, char sep, Row *r)
{
    const char *s = *pos;
    if (s >= end)
        return 0;
    r->n = 0;
    Str f = { 0 };
    int q = 0, started = 0;
    for (;;) {
        int at_end = s >= end;
        char ch = at_end ? '\n' : *s;
        if (q) {
            if (at_end)
                q = 0;
            else if (ch == '"' && s + 1 < end && s[1] == '"')
                str_putc(&f, '"'), s++;
            else if (ch == '"')
                q = 0;
            else
                str_putc(&f, ch);
            if (!at_end)
                s++;
            continue;
        }
        if (ch == '"' && !started) {
            q = started = 1;
            s++;
            continue;
        }
        if (ch == sep || ch == '\n' || (ch == '\r' && s + 1 < end && s[1] == '\n') || at_end) {
            if (r->n == r->cap) {
                int cap = r->cap ? r->cap * 2 : 64;
                char **m = realloc(r->f, sizeof *m * (size_t) cap);
                if (!m)
                    break;
                r->f = m;
                r->cap = cap;
            }
            r->f[r->n++] = str_take(&f);
            started = 0;
            if (ch == '\r')
                s++;
            if (!at_end)
                s++;
            if (ch != sep)
                break;
            continue;
        }
        str_putc(&f, ch);
        started = 1;
        s++;
    }
    str_free(&f);
    *pos = s;
    return 1;
}

/* a column name made plain: lower case, "e-mail" → "email" */
static void col_plain(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (const char *s = in; *s && k + 1 < n; s++) {
        if (!strncasecmp(s, "e-mail", 6)) {
            for (const char *w = "email"; *w && k + 1 < n; w++)
                out[k++] = *w;
            s += 5;
            continue;
        }
        out[k++] = (char) tolower((unsigned char) *s);
    }
    out[k] = 0;
}

enum { C_SKIP, C_FN, C_GIVEN, C_FAMILY, C_MIDDLE, C_PREFIX, C_SUFFIX, C_NICK, C_EMAIL, C_TEL, C_ORG, C_TITLE,
       C_BDAY, C_ANNIV, C_NOTE, C_URL, C_ADR, C_LABEL };
enum { A_STREET, A_CITY, A_REGION, A_CODE, A_COUNTRY, A_POBOX, A_EXT, A_FORMATTED };

typedef struct {
    int kind, part;                 /* C_*; for C_ADR the part (A_*) */
    char group[256];                /* columns that belong together: "email 1", "home", "address 1" */
    char type[32];                  /* home, work, cell … from the name itself */
} Col;

static int has(const char *s, const char *w)
{
    return strstr(s, w) != NULL;
}

static void type_from(const char *c, char *out, size_t n)
{
    *out = 0;
    if (has(c, "mobile") || has(c, "cell"))
        snprintf(out, n, "cell");
    else if (has(c, "fax"))
        snprintf(out, n, "fax");
    else if (has(c, "pager"))
        snprintf(out, n, "pager");
    else if (has(c, "home"))
        snprintf(out, n, "home");
    else if (has(c, "business") || has(c, "work") || has(c, "company main"))
        snprintf(out, n, "work");
    else if (has(c, "other"))
        snprintf(out, n, "other");
}

/* "email 1 - value" → group "email 1"; "home street" → "home" (the column's words before the part) */
static void group_of(const char *c, const char *word, char *out, size_t n)
{
    const char *dash = strstr(c, " - ");
    if (dash)
        snprintf(out, n, "%.*s", (int) (dash - c), c);
    else {
        const char *w = word ? strstr(c, word) : NULL;
        snprintf(out, n, "%.*s", w ? (int) (w - c) : (int) strlen(c), c);
    }
    sx_trim(out);
}

static Col classify(const char *name)
{
    Col k = { C_SKIP, 0, "", "" };
    char c[256];
    col_plain(name, c, sizeof c);
    sx_trim(c);
    type_from(c, k.type, sizeof k.type);
    int label = has(c, " - type") || has(c, " - label");
    if (has(c, "phonetic") || has(c, "yomi"))  /* how a name is said: not a phone, not a name */
        return k;
    static const struct { const char *w; int part; } ADR[] = {
        { "street", A_STREET }, { "city", A_CITY }, { "region", A_REGION }, { "state", A_REGION },
        { "postal code", A_CODE }, { "zip", A_CODE }, { "country", A_COUNTRY }, { "po box", A_POBOX },
        { "extended address", A_EXT }, { "formatted", A_FORMATTED },
    };
    if (has(c, "address") && !has(c, "email") && label) {
        k.kind = C_LABEL;
        group_of(c, NULL, k.group, sizeof k.group);
        return k;
    }
    for (size_t i = 0; i < sizeof ADR / sizeof ADR[0]; i++)
        if (has(c, ADR[i].w) && !has(c, "email") && !has(c, "phone")) {
            k.kind = C_ADR, k.part = ADR[i].part;
            group_of(c, ADR[i].w, k.group, sizeof k.group);
            return k;
        }
    if (has(c, "email")) {
        if (has(c, "display") || (has(c, "type") && !label))
            return k;
        k.kind = label ? C_LABEL : C_EMAIL;
        group_of(c, NULL, k.group, sizeof k.group);
        if (!strstr(c, " - "))              /* Outlook: "email address", "email 2 address" */
            snprintf(k.group, sizeof k.group, "%s", c);
        return k;
    }
    if (has(c, "phone") || has(c, "mobile") || has(c, "fax") || has(c, "pager")) {
        k.kind = label ? C_LABEL : C_TEL;
        group_of(c, NULL, k.group, sizeof k.group);
        if (!strstr(c, " - "))
            snprintf(k.group, sizeof k.group, "%s", c);
        return k;
    }
    if (has(c, "website") || has(c, "web page") || has(c, "web site")) {
        k.kind = label ? C_LABEL : C_URL;
        group_of(c, NULL, k.group, sizeof k.group);
        return k;
    }
    if (!strcmp(c, "first name") || !strcmp(c, "given name"))
        k.kind = C_GIVEN;
    else if (!strcmp(c, "last name") || !strcmp(c, "family name") || !strcmp(c, "surname"))
        k.kind = C_FAMILY;
    else if (!strcmp(c, "middle name") || !strcmp(c, "additional name"))
        k.kind = C_MIDDLE;
    else if (!strcmp(c, "name prefix") || !strcmp(c, "title") || !strcmp(c, "prefix"))
        k.kind = C_PREFIX;
    else if (!strcmp(c, "name suffix") || !strcmp(c, "suffix"))
        k.kind = C_SUFFIX;
    else if (!strcmp(c, "name") || !strcmp(c, "display name") || !strcmp(c, "full name"))
        k.kind = C_FN;
    else if (!strcmp(c, "nickname"))
        k.kind = C_NICK;
    else if (!strcmp(c, "organization name") || !strcmp(c, "organization 1 - name") || !strcmp(c, "company"))
        k.kind = C_ORG;
    else if (!strcmp(c, "organization title") || !strcmp(c, "organization 1 - title") || !strcmp(c, "job title"))
        k.kind = C_TITLE;
    else if (!strcmp(c, "birthday"))
        k.kind = C_BDAY;
    else if (!strcmp(c, "anniversary"))
        k.kind = C_ANNIV;
    else if (!strcmp(c, "notes") || !strcmp(c, "note"))
        k.kind = C_NOTE;
    return k;
}

/* "* Home", "Work", "Mobile" → a vCard type ("" none) */
static void label_type(const char *label, char *out, size_t n)
{
    char c[128];
    col_plain(label, c, sizeof c);
    type_from(c, out, n);
    if (!*out && has(c, "work"))
        snprintf(out, n, "work");
}

/* a CSV birthday: 1980-05-17, --05-17, 17.05.1980, 5/17/1980 (17/5/1980 when the first is over 12) */
static int csv_date(const char *v, char *out, size_t n)
{
    int y, m, d;
    if (parse_date(v, &y, &m, &d)) {
        if (y)
            snprintf(out, n, "%04d%02d%02d", y, m, d);
        else
            snprintf(out, n, "--%02d%02d", m, d);
        return 1;
    }
    int a, b, c;
    char s1, s2;
    if (sscanf(v, "%d%c%d%c%d", &a, &s1, &b, &s2, &c) != 5 || s1 != s2)
        return 0;
    if (s1 == '.')                          /* day.month.year */
        d = a, m = b, y = c;
    else if (s1 == '/')
        a > 12 ? (d = a, m = b) : (m = a, d = b), y = c;
    else
        return 0;
    if (y < 100)
        y += y < 30 ? 2000 : 1900;
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1800)
        return 0;
    snprintf(out, n, "%04d%02d%02d", y, m, d);
    return 1;
}

int sx_contacts_csv(const char *text, size_t len, SxCard **out)
{
    Cards cs = { 0 };
    *out = NULL;
    char *u = to_utf8(text, len, NULL);
    if (!u)
        return 0;
    const char *s = u, *end = u + strlen(u);
    if (end - s >= 3 && !memcmp(s, "\xef\xbb\xbf", 3))
        s += 3;
    size_t first = strcspn(s, "\n");        /* the separator: ; when the head has more of them (Outlook in some languages) */
    int commas = 0, semis = 0;
    for (size_t i = 0; i < first; i++)
        commas += s[i] == ',', semis += s[i] == ';';
    char sep = semis > commas ? ';' : ',';
    Row head = { 0 }, r = { 0 };
    if (!csv_row(&s, end, sep, &head) || head.n < 2) {
        row_free(&head);
        free_text(u);
        return 0;
    }
    Col *col = calloc((size_t) head.n, sizeof *col);
    for (int i = 0; col && i < head.n; i++)
        col[i] = classify(head.f[i]);
    while (col && csv_row(&s, end, sep, &r)) {
        int any = 0;
        for (int i = 0; i < r.n && i < head.n; i++)
            any |= col[i].kind != C_SKIP && *sx_trim(r.f[i]);
        if (!any)
            continue;
        SxCard *c = cards_new(&cs);
        if (!c)
            break;
        char nparts[5][256] = { "", "", "", "", "" };   /* family, given, middle, prefix, suffix */
        int have_n = 0;
        /* addresses: one per group, its parts gathered */
        struct { char group[256], type[32], part[8][256]; } adr[8];
        int nadr = 0;
        for (int i = 0; i < r.n && i < head.n; i++) {
            const char *v = sx_trim(r.f[i]);
            if (!*v)
                continue;
            Col *k = &col[i];
            char type[32];
            snprintf(type, sizeof type, "%s", k->type);
            if (k->kind == C_EMAIL || k->kind == C_TEL || k->kind == C_URL || k->kind == C_ADR) {
                for (int j = 0; j < head.n && j < r.n; j++)   /* its "- Type"/"- Label" column, if any */
                    if (col[j].kind == C_LABEL && !strcmp(col[j].group, k->group) && *r.f[j]) {
                        char lt[32];
                        label_type(r.f[j], lt, sizeof lt);
                        if (*lt)
                            snprintf(type, sizeof type, "%s", lt);
                    }
            }
            char params[64] = "";
            if (*type)
                snprintf(params, sizeof params, "TYPE=%s", type);
            switch (k->kind) {
            case C_FN: sx_card_add_text(c, "FN", "", v); break;
            case C_GIVEN: snprintf(nparts[1], sizeof nparts[1], "%s", v), have_n = 1; break;
            case C_FAMILY: snprintf(nparts[0], sizeof nparts[0], "%s", v), have_n = 1; break;
            case C_MIDDLE: snprintf(nparts[2], sizeof nparts[2], "%s", v), have_n = 1; break;
            case C_PREFIX: snprintf(nparts[3], sizeof nparts[3], "%s", v), have_n = 1; break;
            case C_SUFFIX: snprintf(nparts[4], sizeof nparts[4], "%s", v), have_n = 1; break;
            case C_NICK: sx_card_add_text(c, "NICKNAME", "", v); break;
            case C_ORG: {
                char *e = sx_vescape(v, 1);
                if (e)
                    sx_card_add(c, "ORG", "", e);
                free_text(e);
                break;
            }
            case C_TITLE: sx_card_add_text(c, "TITLE", "", v); break;
            case C_NOTE: sx_card_add_text(c, "NOTE", "", v); break;
            case C_BDAY:
            case C_ANNIV: {
                char d[16];
                if (csv_date(v, d, sizeof d))
                    sx_card_add(c, k->kind == C_BDAY ? "BDAY" : "ANNIVERSARY", "", d);
                break;
            }
            case C_EMAIL:
            case C_TEL:
            case C_URL: {
                /* Google puts several in one cell: "a@x ::: b@y" */
                char *copy = dup0(v);
                for (char *one = copy, *next; one && *one; one = next) {
                    next = strstr(one, ":::");
                    if (next) {
                        *next = 0;
                        next += 3;
                    }
                    one = sx_trim(one);
                    if (*one)
                        sx_card_add_text(c, k->kind == C_EMAIL ? "EMAIL" : k->kind == C_TEL ? "TEL" : "URL", params,
                                         one);
                }
                free_text(copy);
                break;
            }
            case C_ADR: {
                int a = 0;
                while (a < nadr && strcmp(adr[a].group, k->group))
                    a++;
                if (a == nadr && nadr < 8) {
                    memset(&adr[nadr], 0, sizeof adr[0]);
                    snprintf(adr[nadr].group, sizeof adr[0].group, "%s", k->group);
                    nadr++;
                }
                if (a < nadr) {
                    snprintf(adr[a].part[k->part], sizeof adr[a].part[0], "%s", v);
                    if (*type)
                        snprintf(adr[a].type, sizeof adr[a].type, "%s", type);
                }
                break;
            }
            default: break;
            }
        }
        for (int a = 0; a < nadr; a++) {
            int any_part = 0;
            for (int p = A_STREET; p <= A_EXT; p++)
                any_part |= *adr[a].part[p] != 0;
            if (!any_part && *adr[a].part[A_FORMATTED])     /* only the whole address: as the street */
                snprintf(adr[a].part[A_STREET], sizeof adr[a].part[0], "%s", adr[a].part[A_FORMATTED]);
            static const int ORDER[7] = { A_POBOX, A_EXT, A_STREET, A_CITY, A_REGION, A_CODE, A_COUNTRY };
            Str v = { 0 };
            for (int p = 0; p < 7; p++) {
                char *e = sx_vescape(adr[a].part[ORDER[p]], 1);
                if (p)
                    str_putc(&v, ';');
                if (e)
                    str_puts(&v, e);
                free_text(e);
            }
            char params[64] = "";
            if (*adr[a].type)
                snprintf(params, sizeof params, "TYPE=%s", adr[a].type);
            if (v.s && strspn(v.s, ";") != v.len)
                sx_card_add(c, "ADR", params, v.s);
            str_free(&v);
        }
        if (have_n) {
            Str v = { 0 };
            for (int p = 0; p < 5; p++) {
                char *e = sx_vescape(nparts[p], 1);
                if (p)
                    str_putc(&v, ';');
                if (e)
                    str_puts(&v, e);
                free_text(e);
            }
            if (v.s)
                sx_card_add(c, "N", "", v.s);
            str_free(&v);
        }
        card_complete(c);
        char shown[512];
        sx_card_name(c, shown, sizeof shown);
        if (!*shown) {                      /* no name, no address: nothing to keep */
            sx_card_free(c);
            cs.n--;
        }
    }
    row_free(&r);
    row_free(&head);
    free(col);
    free_text(u);
    *out = cs.c;
    return cs.n;
}

/* ---- the same person? ---- */
/* the name made a key: letters and digits only, lower case in every script ("Anna-Maria Weber" and
 * "anna maria WEBER" alike); "" when it has none, or only an address for a name */
static void name_key(const SxCard *c, char *out, size_t n)
{
    char name[512];
    sx_card_name(c, name, sizeof name);
    *out = 0;
    if (strchr(name, '@'))
        return;
    size_t k = 0;
    mbstate_t in, o;
    memset(&in, 0, sizeof in);
    memset(&o, 0, sizeof o);
    for (const char *s = name; *s;) {
        wchar_t wc;
        size_t len = mbrtowc(&wc, s, MB_CUR_MAX, &in);
        if (len == (size_t) -1 || len == (size_t) -2 || len == 0) {
            memset(&in, 0, sizeof in);
            if (k + 2 < n && (unsigned char) *s >= 0x80)
                out[k++] = *s;              /* a byte it can't read: kept as it is */
            else if (k + 2 < n && isalnum((unsigned char) *s))
                out[k++] = (char) tolower((unsigned char) *s);
            s++;
            continue;
        }
        s += len;
        if (!iswalnum((wint_t) wc))
            continue;
        wc = (wchar_t) towlower((wint_t) wc);
        /* Greek: capitals are written without accents (ΝΙΚΟΣ for Νίκος), and a word's last σ is ς */
        static const wchar_t TONOS[][2] = { { 0x3ac, 0x3b1 }, { 0x3ad, 0x3b5 }, { 0x3ae, 0x3b7 }, { 0x3af, 0x3b9 },
                                            { 0x3cc, 0x3bf }, { 0x3cd, 0x3c5 }, { 0x3ce, 0x3c9 }, { 0x3ca, 0x3b9 },
                                            { 0x390, 0x3b9 }, { 0x3cb, 0x3c5 }, { 0x3b0, 0x3c5 }, { 0x3c2, 0x3c3 } };
        for (size_t t = 0; t < sizeof TONOS / sizeof TONOS[0]; t++)
            if (wc == TONOS[t][0])
                wc = TONOS[t][1];
        char mb[MB_LEN_MAX];
        size_t m = wcrtomb(mb, wc, &o);
        if (m == (size_t) -1 || k + m + 1 >= n)
            continue;
        memcpy(out + k, mb, m);
        k += m;
    }
    out[k] = 0;
}

static int email_in(const SxCard *c, const char *value)
{
    for (int i = sx_card_find(c, "EMAIL", 0); i >= 0; i = sx_card_find(c, "EMAIL", i + 1))
        if (!strcasecmp(c->p[i].value, value))
            return 1;
    return 0;
}

int sx_card_same(const SxCard *a, const SxCard *b)
{
    if (sx_card_is_not_dup(a, b))
        return 0;
    for (int i = sx_card_find(a, "EMAIL", 0); i >= 0; i = sx_card_find(a, "EMAIL", i + 1))
        if (*a->p[i].value && email_in(b, a->p[i].value))
            return 1;
    char ka[512], kb[512];
    name_key(a, ka, sizeof ka);
    name_key(b, kb, sizeof kb);
    return *ka && !strcmp(ka, kb);
}

static void digits(const char *s, char *out, size_t n)
{
    size_t k = 0;
    for (; *s && k + 1 < n; s++)
        if (isdigit((unsigned char) *s))
            out[k++] = *s;
    out[k] = 0;
}

static int has_line(const SxCard *c, const SxVProp *p)
{
    const char *dot = strrchr(p->name, '.');
    const char *name = dot ? dot + 1 : p->name;
    for (int i = sx_card_find(c, name, 0); i >= 0; i = sx_card_find(c, name, i + 1)) {
        if (!strcmp(name, "EMAIL") && !strcasecmp(c->p[i].value, p->value))
            return 1;
        if (!strcmp(name, "TEL")) {
            char x[64], y[64];
            digits(c->p[i].value, x, sizeof x);
            digits(p->value, y, sizeof y);
            if (*x && !strcmp(x, y))
                return 1;
        }
        if (!strcmp(c->p[i].value, p->value))
            return 1;
    }
    return 0;
}

/* a line added to a's note (made when it has none): what a merge couldn't keep elsewhere */
static void note_add(SxCard *a, const char *label, const char *text)
{
    char *line;
    if (asprintf(&line, "%s: %s", label, text) < 0)
        return;
    char *v = sx_vescape(line, 0);
    free_text(line);
    if (!v)
        return;
    int k = sx_card_find(a, "NOTE", 0);
    if (k < 0)
        sx_card_add(a, "NOTE", "", v);
    else if (!strstr(a->p[k].value, v)) {
        char *joined;
        if (asprintf(&joined, "%s\\n%s", a->p[k].value, v) >= 0) {
            free_text(a->p[k].value);
            a->p[k].value = joined;
        }
    }
    free_text(v);
}

void sx_card_merge(SxCard *a, const SxCard *b)
{
    for (int i = 0; i < b->n; i++) {
        const SxVProp *p = &b->p[i];
        const char *bare = strrchr(p->name, '.') ? strrchr(p->name, '.') + 1 : p->name;
        if (sx_card_is(p, "UID") || sx_card_is(p, "REV") || sx_card_is(p, "X-SLYNX-NOT-DUP") ||
            sx_card_is(p, "VERSION") || sx_card_is(p, "PRODID"))
            continue;
        int k = sx_card_find(a, bare, 0);
        if (sx_card_is(p, "FN") || sx_card_is(p, "N") || sx_card_is(p, "KIND") || sx_card_is(p, "GENDER")) {
            if (k < 0)                      /* one of a kind: a's stays */
                sx_card_add(a, p->name, p->params, p->value);
            else if (sx_card_is(p, "FN")) {     /* another name: kept in the note */
                char *x = sx_vtext(a->p[k].value), *y = sx_vtext(p->value);
                if (x && y && !(sx_fold_prefix(x, y) && sx_fold_prefix(y, x)))
                    note_add(a, _("Also"), y);
                free_text(x), free_text(y);
            }
            continue;
        }
        if (sx_card_is(p, "BDAY") || sx_card_is(p, "ANNIVERSARY")) {
            int ya, ma, da, yb, mb, db;
            int ha = k >= 0 && parse_date(a->p[k].value, &ya, &ma, &da);
            int hb = parse_date(p->value, &yb, &mb, &db);
            if (k < 0)
                sx_card_add(a, p->name, p->params, p->value);
            else if (ha && hb && ma == mb && da == db && (!yb || !ya || ya == yb)) {
                if (!ya && yb) {            /* the same day: the one that knows the year */
                    free_text(a->p[k].value);
                    a->p[k].value = dup0(p->value);
                }
            } else if (strcmp(a->p[k].value, p->value)) {   /* another day (or year): kept in the note */
                char d[32];
                if (hb && yb)
                    snprintf(d, sizeof d, "%04d-%02d-%02d", yb, mb, db);
                else if (hb)
                    snprintf(d, sizeof d, "%02d-%02d", mb, db);
                else
                    snprintf(d, sizeof d, "%.31s", p->value);
                note_add(a, sx_card_is(p, "BDAY") ? _("Birthday on the other card")
                                                   : _("Anniversary on the other card"), d);
            }
            continue;
        }
        if (sx_card_is(p, "NOTE")) {        /* notes: both kept, one under the other */
            int n = sx_card_find(a, "NOTE", 0);
            if (n < 0)
                sx_card_add(a, p->name, p->params, p->value);
            else if (!strstr(a->p[n].value, p->value)) {
                char *joined;
                if (asprintf(&joined, "%s\\n\\n%s", a->p[n].value, p->value) >= 0) {
                    free_text(a->p[n].value);
                    a->p[n].value = joined;
                }
            }
            continue;
        }
        if (!has_line(a, p))                /* everything else (ORG, TITLE too): added unless a has it */
            sx_card_add(a, p->name, p->params, p->value);
    }
    sx_card_touch(a);
}

static void uid_of(const SxCard *c, char *out, size_t n)
{
    int i = sx_card_find(c, "UID", 0);
    snprintf(out, n, "%s", i >= 0 ? c->p[i].value : "");
}

int sx_card_is_not_dup(const SxCard *a, const SxCard *b)
{
    char ua[256], ub[256];
    uid_of(a, ua, sizeof ua);
    uid_of(b, ub, sizeof ub);
    for (int i = sx_card_find(a, "X-SLYNX-NOT-DUP", 0); i >= 0; i = sx_card_find(a, "X-SLYNX-NOT-DUP", i + 1))
        if (*ub && !strcmp(a->p[i].value, ub))
            return 1;
    for (int i = sx_card_find(b, "X-SLYNX-NOT-DUP", 0); i >= 0; i = sx_card_find(b, "X-SLYNX-NOT-DUP", i + 1))
        if (*ua && !strcmp(b->p[i].value, ua))
            return 1;
    return 0;
}

void sx_card_not_dup(SxCard *a, SxCard *b)
{
    char ua[256], ub[256];
    uid_of(a, ua, sizeof ua);
    uid_of(b, ub, sizeof ub);
    if (*ub)
        sx_card_add(a, "X-SLYNX-NOT-DUP", "", ub);
    if (*ua)
        sx_card_add(b, "X-SLYNX-NOT-DUP", "", ua);
}

/* every pair that looks like one person, found by sorting the keys (names, addresses), not by
 * comparing each card with every other: thousands of cards take no time */
typedef struct {
    char *key;
    int card;
} Key;

static int by_key(const void *x, const void *y)
{
    const Key *a = x, *b = y;
    int r = strcmp(a->key, b->key);
    return r ? r : a->card - b->card;
}

static int by_pair(const void *x, const void *y)
{
    const int *a = x, *b = y;
    return a[0] != b[0] ? a[0] - b[0] : a[1] - b[1];
}

typedef struct {
    Key *k;
    int n, cap, bad;
} Keys;

static void key_add(Keys *ks, char *key, int card)  /* takes key */
{
    if (!key || !*key || ks->bad) {
        free_text(key);
        return;
    }
    if (ks->n == ks->cap) {
        int cap = ks->cap ? ks->cap * 2 : 256;
        Key *m = realloc(ks->k, sizeof *m * (size_t) cap);
        if (!m) {
            ks->bad = 1;
            free_text(key);
            return;
        }
        ks->k = m;
        ks->cap = cap;
    }
    ks->k[ks->n].key = key, ks->k[ks->n++].card = card;
}

int sx_book_dups(const SxBook *b, int (*pairs)[2], int max)
{
    Keys ks = { 0 };
    for (int i = 0; i < b->n; i++) {
        const SxCard *c = &b->c[i];
        char name[512];
        name_key(c, name, sizeof name);
        if (*name)
            key_add(&ks, dup0(name), i);
        for (int e = sx_card_find(c, "EMAIL", 0); e >= 0; e = sx_card_find(c, "EMAIL", e + 1)) {
            char *a = sx_vtext(c->p[e].value), *key = NULL;
            if (a) {
                sx_trim(a);
                for (char *s = a; *s; s++)
                    *s = (char) tolower((unsigned char) *s);
                if (*a && asprintf(&key, "@%s", a) < 0)   /* "@": addresses and names never meet */
                    key = NULL;
            }
            free_text(a);
            key_add(&ks, key, i);
        }
    }
    Key *k = ks.k;
    int nk = ks.n, np = 0;
    if (!k)
        return 0;
    qsort(k, (size_t) nk, sizeof *k, by_key);
    for (int i = 0; i < nk && np < max;) {
        int j = i + 1;
        while (j < nk && !strcmp(k[j].key, k[i].key))
            j++;
        for (int a = i; a < j && a < i + 50; a++)       /* a group: every pair in it (50 at most) */
            for (int c = a + 1; c < j && c < i + 50 && np < max; c++)
                if (k[a].card != k[c].card && !sx_card_is_not_dup(&b->c[k[a].card], &b->c[k[c].card])) {
                    pairs[np][0] = k[a].card < k[c].card ? k[a].card : k[c].card;
                    pairs[np][1] = k[a].card < k[c].card ? k[c].card : k[a].card;
                    np++;
                }
        i = j;
    }
    for (int i = 0; i < nk; i++)
        free_text(k[i].key);
    free(k);
    qsort(pairs, (size_t) np, sizeof *pairs, by_pair);  /* each pair once (a name and an address alike) */
    int m = 0;
    for (int i = 0; i < np; i++)
        if (!m || pairs[m - 1][0] != pairs[i][0] || pairs[m - 1][1] != pairs[i][1]) {
            pairs[m][0] = pairs[i][0], pairs[m][1] = pairs[i][1];
            m++;
        }
    return m;
}

/* ---- the book's cards ---- */
SxCard *sx_book_add(SxBook *b)
{
    if (b->n == b->cap) {
        int cap = b->cap ? b->cap * 2 : 64;
        SxCard *m = realloc(b->c, sizeof *m * (size_t) cap);
        if (!m)
            return NULL;
        b->c = m;
        b->cap = cap;
    }
    SxCard *c = &b->c[b->n++];
    memset(c, 0, sizeof *c);
    char u[64];
    new_uid(u, sizeof u);
    sx_card_add(c, "UID", "", u);
    sx_card_touch(c);
    return c;
}

int sx_book_take(SxBook *b, SxCard *from)
{
    if (b->n == b->cap) {
        int cap = b->cap ? b->cap * 2 : 64;
        SxCard *m = realloc(b->c, sizeof *m * (size_t) cap);
        if (!m)
            return 0;
        b->c = m;
        b->cap = cap;
    }
    b->c[b->n++] = *from;
    memset(from, 0, sizeof *from);
    SxCard *c = &b->c[b->n - 1];
    char u[256];                            /* a UID the book has already: a new one */
    uid_of(c, u, sizeof u);
    for (int i = 0; *u && i < b->n - 1; i++) {
        char o[256];
        uid_of(&b->c[i], o, sizeof o);
        if (!strcmp(o, u)) {
            sx_card_drop(c, "UID");
            new_uid(u, sizeof u);
            sx_card_add(c, "UID", "", u);
            break;
        }
    }
    card_complete(c);
    return 1;
}

void sx_book_remove(SxBook *b, int i)
{
    if (i < 0 || i >= b->n)
        return;
    sx_card_free(&b->c[i]);
    memmove(&b->c[i], &b->c[i + 1], sizeof *b->c * (size_t) (b->n - i - 1));
    b->n--;
}

int sx_book_find_email(const SxBook *b, const char *addr)
{
    for (int i = 0; i < b->n; i++)
        for (int k = sx_card_find(&b->c[i], "EMAIL", 0); k >= 0; k = sx_card_find(&b->c[i], "EMAIL", k + 1)) {
            char *e = sx_vtext(b->c[i].p[k].value);
            int hit = e && !strcasecmp(sx_trim(e), addr);
            free_text(e);
            if (hit)
                return i;
        }
    return -1;
}

static int by_name(const void *x, const void *y)
{
    char a[512], b[512];
    sx_card_name(x, a, sizeof a);
    sx_card_name(y, b, sizeof b);
    int r = strcoll(a, b);
    return r ? r : strcmp(a, b);
}

void sx_book_sort(SxBook *b)
{
    if (b->n > 1)
        qsort(b->c, (size_t) b->n, sizeof *b->c, by_name);
}

/* ---- the file ---- */
static void put32(unsigned char *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (unsigned char) (v >> (8 * i));
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

const char *sx_book_path(void)
{
    static char p[1024];
    const char *t = getenv("SLYNX_CONTACTS"), *d = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (t && *t)
        snprintf(p, sizeof p, "%s", t);
    else if (d && *d == '/')
        snprintf(p, sizeof p, "%s/slynx/contacts/book", d);
    else
        snprintf(p, sizeof p, "%s/.local/share/slynx/contacts/book", h ? h : "");
    return p;
}

static int read_file(const char *path, unsigned char **out, size_t *n, long long st[3])
{
    *out = NULL;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return errno == ENOENT ? -1 : 0;
    struct stat s;
    if (fstat(fd, &s) != 0 || !S_ISREG(s.st_mode) || (size_t) s.st_size > MAX_BOOK + HEADER + 16 ||
        s.st_size < HEADER + 16) {
        close(fd);
        return 0;
    }
    unsigned char *b = malloc((size_t) s.st_size);
    size_t got = 0;
    while (b && got < (size_t) s.st_size) {
        ssize_t r = read(fd, b + got, (size_t) s.st_size - got);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0)
            break;
        got += (size_t) r;
    }
    close(fd);
    if (!b || got != (size_t) s.st_size) {
        free(b);
        return 0;
    }
    if (st)
        st[0] = (long long) s.st_size, st[1] = (long long) s.st_mtim.tv_sec, st[2] = (long long) s.st_mtim.tv_nsec;
    *out = b;
    *n = got;
    return 1;
}

int sx_book_how(const char *path)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return errno == ENOENT ? SX_BOOK_NONE : -1;
    unsigned char h[12];
    ssize_t r = read(fd, h, sizeof h);
    close(fd);
    if (r != (ssize_t) sizeof h || memcmp(h, MAGIC, 8))
        return -1;
    uint32_t how = get32(h + 8);
    return how == SX_BOOK_KEYRING || how == SX_BOOK_PASSWORD ? (int) how : -1;
}

static void hex(const unsigned char *b, size_t n, char *out)
{
    for (size_t i = 0; i < n; i++)
        sprintf(out + 2 * i, "%02x", b[i]);
    out[2 * n] = 0;
}

static int unhex(const char *s, unsigned char *out, size_t n)
{
    if (strlen(s) != 2 * n)
        return 0;
    for (size_t i = 0; i < n; i++) {
        int a = hexval((unsigned char) s[2 * i]), b = hexval((unsigned char) s[2 * i + 1]);
        if (a < 0 || b < 0)
            return 0;
        out[i] = (unsigned char) (a * 16 + b);
    }
    return 1;
}

static void key_attrs(const SxBook *b, char id[17], const char *v[5])
{
    hex(b->key_id, 8, id);
    v[0] = "application", v[1] = "slynx-contacts", v[2] = "book", v[3] = id, v[4] = NULL;
}

static void book_reset(SxBook *b)
{
    sx_wipe(b->key, sizeof b->key);
    munlock(b->key, sizeof b->key);
    sx_cards_free(b->c, b->n);
    memset(b, 0, sizeof *b);
}

void sx_book_close(SxBook *b)
{
    book_reset(b);
}

int sx_book_open(SxBook *b, const char *password, int *why)
{
    int dummy;
    why = why ? why : &dummy;
    if (b->open)
        book_reset(b);
    memset(b, 0, sizeof *b);
    snprintf(b->path, sizeof b->path, "%s", sx_book_path());
    unsigned char *f;
    size_t n;
    int r = read_file(b->path, &f, &n, b->stamp);
    if (r <= 0) {
        *why = r < 0 ? SX_BOOK_NO_FILE : SX_BOOK_UNREADABLE;
        return 0;
    }
    if (memcmp(f, MAGIC, 8)) {
        free(f);
        *why = SX_BOOK_BROKEN;
        return 0;
    }
    b->how = (int) get32(f + 8);
    b->t_cost = get32(f + 12), b->m_cost = get32(f + 16), b->lanes = get32(f + 20);
    memcpy(b->salt, f + 24, 16);
    memcpy(b->key_id, f + 40, 8);
    mlock(b->key, sizeof b->key);
    if (b->how == SX_BOOK_KEYRING) {
        char id[17], k[128];
        const char *v[5];
        key_attrs(b, id, v);
        int got = sx_secret_get(v, k, sizeof k) && unhex(k, b->key, 32);
        sx_wipe(k, sizeof k);
        if (!got) {
            free(f);
            book_reset(b);
            *why = SX_BOOK_NO_KEY;
            return 0;
        }
    } else if (b->how == SX_BOOK_PASSWORD) {
        if (!password || b->t_cost < 1 || b->t_cost > 64 || b->m_cost < 8 * 1024 || b->m_cost > 4 * 1024 * 1024 ||
            b->lanes < 1 || b->lanes > 64 ||
            !sx_argon2id(password, strlen(password), b->salt, b->t_cost, b->m_cost, b->lanes, b->key)) {
            free(f);
            book_reset(b);
            *why = SX_BOOK_WRONG_PW;
            return 0;
        }
    } else {
        free(f);
        book_reset(b);
        *why = SX_BOOK_BROKEN;
        return 0;
    }
    size_t len = n - HEADER - 16;
    unsigned char *plain = malloc(len + 1);
    int ok = plain && sx_unseal(b->key, f + NONCE_AT, f, HEADER, f + HEADER, len, f + n - 16, plain);
    free(f);
    if (!ok) {
        free(plain);
        int how = b->how;
        book_reset(b);
        *why = how == SX_BOOK_PASSWORD ? SX_BOOK_WRONG_PW : SX_BOOK_BROKEN;
        return 0;
    }
    plain[len] = 0;
    SxCard *cards;
    int nc = sx_vcard_read((const char *) plain, len, &cards, NULL);
    sx_wipe(plain, len);
    free(plain);
    b->c = cards;
    b->n = b->cap = nc;
    b->open = 1;
    sx_book_sort(b);
    *why = SX_BOOK_OK;
    return 1;
}

int sx_book_create(SxBook *b, const char *password, int *why)
{
    int dummy;
    why = why ? why : &dummy;
    if (b->open)
        book_reset(b);
    memset(b, 0, sizeof *b);
    snprintf(b->path, sizeof b->path, "%s", sx_book_path());
    if (sx_book_how(b->path) != SX_BOOK_NONE) {     /* one is there: never a new one over it */
        *why = SX_BOOK_CANT_WRITE;
        return 0;
    }
    mlock(b->key, sizeof b->key);
    b->t_cost = T_COST, b->m_cost = M_COST, b->lanes = LANES;
    if (!sx_random(b->salt, 16) || !sx_random(b->key_id, 8)) {
        book_reset(b);
        *why = SX_BOOK_CANT_WRITE;
        return 0;
    }
    if (!password) {
        b->how = SX_BOOK_KEYRING;
        char id[17], k[65], back[128];
        const char *v[5];
        key_attrs(b, id, v);
        int ok = sx_random(b->key, 32);
        hex(b->key, 32, k);
        ok = ok && sx_secret_store(_("slynx: the contact book's key"), v, k) &&
             sx_secret_get(v, back, sizeof back) && !strcmp(back, k);   /* read back: really kept */
        sx_wipe(k, sizeof k);
        sx_wipe(back, sizeof back);
        if (!ok) {
            book_reset(b);
            *why = SX_BOOK_NO_KEYRING;
            return 0;
        }
    } else {
        b->how = SX_BOOK_PASSWORD;
        if (!sx_argon2id(password, strlen(password), b->salt, b->t_cost, b->m_cost, b->lanes, b->key)) {
            book_reset(b);
            *why = SX_BOOK_CANT_WRITE;
            return 0;
        }
    }
    b->open = 1;
    *why = SX_BOOK_OK;
    return 1;
}

static int write_all(int fd, const unsigned char *p, size_t n)
{
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        p += w;
        n -= (size_t) w;
    }
    return 1;
}

static void stamp_of(const char *path, long long st[3])
{
    struct stat s;
    if (stat(path, &s) == 0)
        st[0] = (long long) s.st_size, st[1] = (long long) s.st_mtim.tv_sec, st[2] = (long long) s.st_mtim.tv_nsec;
    else
        st[0] = st[1] = st[2] = -1;
}

int sx_book_changed_outside(const SxBook *b)
{
    long long now[3];
    stamp_of(b->path, now);
    return memcmp(now, b->stamp, sizeof now) != 0;
}

int sx_book_save(SxBook *b, int *why)
{
    int dummy;
    why = why ? why : &dummy;
    *why = SX_BOOK_CANT_WRITE;
    if (!b->open)
        return 0;
    const SxCard **v = malloc(sizeof *v * (size_t) (b->n ? b->n : 1));
    if (!v)
        return 0;
    for (int i = 0; i < b->n; i++)
        v[i] = &b->c[i];
    char *text = sx_vcard_write(v, b->n);
    free(v);
    if (!text)
        return 0;
    size_t len = strlen(text);
    unsigned char head[HEADER], tag[16];
    memcpy(head, MAGIC, 8);
    put32(head + 8, (uint32_t) b->how);
    put32(head + 12, b->t_cost);
    put32(head + 16, b->m_cost);
    put32(head + 20, b->lanes);
    memcpy(head + 24, b->salt, 16);
    memcpy(head + 40, b->key_id, 8);
    unsigned char *sealed = malloc(len ? len : 1);
    int ok = sealed && sx_random(head + NONCE_AT, 12) &&      /* a new nonce, every time */
             sx_seal(b->key, head + NONCE_AT, head, HEADER, (const unsigned char *) text, len, sealed, tag);
    sx_wipe(text, len);
    free(text);
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.new", b->path);
    int fd = ok && sx_mkdirs_for(b->path, 0700) == 0 ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    ok = fd >= 0 && write_all(fd, head, HEADER) && write_all(fd, sealed, len) && write_all(fd, tag, 16) &&
         fsync(fd) == 0;
    free(sealed);
    if (fd >= 0)
        close(fd);
    if (!ok || rename(tmp, b->path) != 0) {
        unlink(tmp);
        return 0;
    }
    stamp_of(b->path, b->stamp);
    *why = SX_BOOK_OK;
    return 1;
}

const char *sx_book_why(int why)
{
    switch (why) {
    case SX_BOOK_NO_FILE: return _("There is no contact book yet.");
    case SX_BOOK_UNREADABLE: return _("The contact book can't be read.");
    case SX_BOOK_NO_KEY:
        return _("The contact book's key isn't in the keyring: it is locked, or another keyring is running than "
                 "the one that keeps it. Open that keyring, then try again.");
    case SX_BOOK_WRONG_PW: return _("That isn't the contact book's password.");
    case SX_BOOK_BROKEN: return _("The contact book file is damaged or not a contact book.");
    case SX_BOOK_NO_KEYRING: return _("No keyring took the contact book's key.");
    case SX_BOOK_CANT_WRITE: return _("The contact book can't be written.");
    default: return "";
    }
}
