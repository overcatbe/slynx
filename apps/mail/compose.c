/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Writing a mail (apps/mail): a window of its own. From (which mailbox), To, Cc, Subject, the text
 * (the code editor in plain text: undo, find, wrapped lines), attachments (Attach… or files dropped
 * on the window). A reply goes to the sender (Reply-To first), Reply all to everyone but you; your
 * answer on top, your signature under it, the mail you answer quoted below (as Thunderbird does by
 * default). Forward takes the mail's text and its attachments along.
 *
 * The mail as it leaves (RFC 5322, 2045 to 2047, 2231): UTF-8 text, quoted-printable where it isn't
 * plain ASCII or has long lines; names and the subject in encoded words when they aren't ASCII;
 * attachments in base64, their names in RFC 2231 too. Sent through the mailbox's SMTP server
 * (smtp.c, a thread), then a copy into its Sent folder (imap.c), and the mail you answered marked
 * answered. Nothing is kept on the way: closing the window with text in it asks first. */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <X11/keysym.h>

#define MAX_ATT 32
#define MAX_BYTES (25 * 1024 * 1024)        /* what a mail may carry: most servers take 25 MB */

typedef struct {
    char name[256];
    char *data;
    size_t n;
} Att;

typedef struct Comp {
    unsigned id;
    SxWindow *win;
    SxWidget *lab[5], *from, *to, *cc, *bcc, *subject, *atts, *body, *b_attach, *b_send, *status;
    SxSuggest *people;                  /* under To, Cc, Bcc: who you write to, who writes to you */
    Att att[MAX_ATT];
    int na;
    int kind, acct;
    char in_reply_to[512], references[2600];
    int orig_acct;
    char orig_folder[512];
    unsigned orig_uid;
    char *raw;                      /* what went out: its copy for Sent */
    size_t rn;
    int sending, picking;
    struct Comp *next;
} Comp;

static Comp *ALL;
static unsigned NEXT_ID = 1;

/* ---- a growing text ---- */
typedef struct {
    char *s;
    size_t n, cap;
} Buf;

static void put(Buf *b, const char *s, size_t n)
{
    if (b->n + n + 1 > b->cap) {
        size_t nc = b->cap ? b->cap : 8192;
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

static void printf_(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void printf_(Buf *b, const char *fmt, ...)
{
    char *s = NULL;
    va_list ap;
    va_start(ap, fmt);
    int n = vasprintf(&s, fmt, ap);
    va_end(ap);
    if (n > 0)
        put(b, s, (size_t) n);
    free(s);
}

static int ascii(const char *s)
{
    for (; *s; s++)
        if ((unsigned char) *s > 126 || ((unsigned char) *s < 32 && *s != '\t'))
            return 0;
    return 1;
}

static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static void b64_put(Buf *b, const unsigned char *s, size_t n, int lines)     /* lines: 76 a line, CRLF */
{
    int col = 0;
    for (size_t i = 0; i < n; i += 3) {
        unsigned v = (unsigned) s[i] << 16 | (i + 1 < n ? (unsigned) s[i + 1] << 8 : 0) | (i + 2 < n ? s[i + 2] : 0);
        char q[4] = { B64[v >> 18 & 63], B64[v >> 12 & 63], i + 1 < n ? B64[v >> 6 & 63] : '=', i + 2 < n ? B64[v & 63] : '=' };
        put(b, q, 4);
        if (lines && (col += 4) >= 76 && i + 3 < n) {
            put(b, "\r\n", 2);
            col = 0;
        }
    }
}

/* a header's words: as they are when ASCII, else encoded words of UTF-8, a line each (folded) */
static void words_put(Buf *b, const char *s)
{
    if (ascii(s)) {
        puts_(b, s);
        return;
    }
    size_t n = strlen(s);
    for (size_t i = 0; i < n;) {
        size_t k = n - i > 45 ? 45 : n - i;
        while (k < n - i && k && ((unsigned char) s[i + k] & 0xc0) == 0x80)     /* never inside a character */
            k--;
        if (i)
            puts_(b, "\r\n ");
        puts_(b, "=?UTF-8?B?");
        b64_put(b, (const unsigned char *) s + i, k, 0);
        puts_(b, "?=");
        i += k;
    }
}

/* ---- addresses: "Name <a@b>, c@d" ---- */
typedef struct {
    char name[256], addr[320];
} Addr;

static int addrs_parse_(const char *s, Addr *out, int max, char *bad, size_t bn, int lenient);

static int addrs_parse(const char *s, Addr *out, int max, char *bad, size_t bn)
{
    return addrs_parse_(s, out, max, bad, bn, 0);
}

/* lenient: what isn't an address is passed over (a header's "undisclosed-recipients:;") */
static int addrs_parse_(const char *s, Addr *out, int max, char *bad, size_t bn, int lenient)
{
    int n = 0;
    *bad = 0;
    while (*s) {
        const char *e = s;
        int q = 0, angle = 0;
        for (; *e && (q || angle || (*e != ',' && *e != ';')); e++) {
            if (*e == '"')
                q = !q;
            else if (*e == '<' && !q)
                angle = 1;
            else if (*e == '>' && !q)
                angle = 0;
        }
        char one[700];
        snprintf(one, sizeof one, "%.*s", (int) (e - s), s);
        char *t = sx_trim(one);
        if (*t) {
            Addr a = { "", "" };
            char *lt = strrchr(t, '<'), *gt = lt ? strchr(lt, '>') : NULL;
            if (lt && gt) {
                *gt = 0;
                mail_copy(a.addr, sizeof a.addr, sx_trim(lt + 1));
                *lt = 0;
                char *nm = sx_trim(t);
                size_t l = strlen(nm);
                if (l >= 2 && nm[0] == '"' && nm[l - 1] == '"') {
                    nm[l - 1] = 0;
                    nm++;
                }
                mail_copy(a.name, sizeof a.name, nm);
            } else {
                mail_copy(a.addr, sizeof a.addr, t);
            }
            const char *at = strchr(a.addr, '@');
            if (!at || at == a.addr || !at[1] || strpbrk(a.addr, " \t\"<>,;")) {
                mail_copy(bad, bn, t);
                if (lenient) {
                    s = *e ? e + 1 : e;
                    continue;
                }
                return -1;
            }
            if (n < max)
                out[n++] = a;
        }
        s = *e ? e + 1 : e;
    }
    return n;
}

/* addresses into a header, folded between them */
static void addrs_put(Buf *b, const char *field, const Addr *a, int n)
{
    puts_(b, field);
    puts_(b, ": ");
    size_t line = strlen(field) + 2;
    for (int i = 0; i < n; i++) {
        Buf one = { 0 };
        put(&one, "", 0);
        if (*a[i].name) {
            if (ascii(a[i].name)) {
                put(&one, "\"", 1);
                for (const char *p = a[i].name; *p; p++) {
                    if (*p == '"' || *p == '\\')
                        put(&one, "\\", 1);
                    put(&one, p, 1);
                }
                put(&one, "\" ", 2);
            } else {
                words_put(&one, a[i].name);
                put(&one, " ", 1);
            }
        }
        printf_(&one, "<%s>", a[i].addr);
        if (i) {
            puts_(b, ",");
            if (line + one.n > 76) {
                puts_(b, "\r\n ");
                line = 1;
            } else {
                puts_(b, " ");
                line += 2;
            }
        }
        put(b, one.s, one.n);
        line += one.n;
        free(one.s);
    }
    puts_(b, "\r\n");
}

/* the text: LF → CRLF; plain 7bit when it can be, else quoted-printable (lines at most 76) */
static int text_plain(const char *t)
{
    int col = 0;
    for (const char *p = t; *p; p++) {
        if ((unsigned char) *p > 126 || ((unsigned char) *p < 32 && *p != '\n' && *p != '\t'))
            return 0;
        col = *p == '\n' ? 0 : col + 1;
        if (col > 76)
            return 0;
        if (*p == '\n' && p > t && (p[-1] == ' ' || p[-1] == '\t'))
            return 0;                       /* a space at a line's end: lost on the way */
        if (col == 1 && !strncmp(p, "From ", 5))
            return 0;                       /* some servers would make it ">From " */
    }
    return 1;
}

static void text_put(Buf *b, const char *t, int qp)
{
    if (!qp) {
        for (const char *p = t; *p; p++)
            if (*p == '\n')
                put(b, "\r\n", 2);
            else
                put(b, p, 1);
        put(b, "\r\n", 2);
        return;
    }
    static const char HEX[] = "0123456789ABCDEF";
    int col = 0;
    for (const char *p = t;; p++) {
        if (!*p || *p == '\n') {
            put(b, "\r\n", 2);
            col = 0;
            if (!*p)
                break;
            continue;
        }
        unsigned char c = (unsigned char) *p;
        int at_end = p[1] == '\n' || !p[1];
        char enc[4];
        int k;
        if ((c == ' ' || c == '\t') && !at_end)
            enc[0] = (char) c, k = 1;
        else if (c >= 33 && c <= 126 && c != '=' && !(col == 0 && !strncmp(p, "From ", 5)) && !(col == 0 && c == '.'))
            enc[0] = (char) c, k = 1;
        else
            enc[0] = '=', enc[1] = HEX[c >> 4], enc[2] = HEX[c & 15], k = 3;
        if (col + k > 75) {                 /* a soft line end: "=" and on */
            put(b, "=\r\n", 3);
            col = 0;
        }
        put(b, enc, (size_t) k);
        col += k;
    }
}

static const char *mime_type(const char *name)
{
    static const struct { const char *ext, *type; } T[] = {
        { "pdf", "application/pdf" }, { "png", "image/png" }, { "jpg", "image/jpeg" }, { "jpeg", "image/jpeg" },
        { "gif", "image/gif" }, { "webp", "image/webp" }, { "svg", "image/svg+xml" }, { "txt", "text/plain" },
        { "md", "text/markdown" }, { "html", "text/html" }, { "csv", "text/csv" }, { "zip", "application/zip" },
        { "gz", "application/gzip" }, { "tgz", "application/gzip" }, { "xz", "application/x-xz" },
        { "txz", "application/x-xz" }, { "odt", "application/vnd.oasis.opendocument.text" },
        { "ods", "application/vnd.oasis.opendocument.spreadsheet" },
        { "docx", "application/vnd.openxmlformats-officedocument.wordprocessingml.document" },
        { "xlsx", "application/vnd.openxmlformats-officedocument.spreadsheetml.sheet" },
        { "mp3", "audio/mpeg" }, { "ogg", "audio/ogg" }, { "mp4", "video/mp4" }, { "eml", "message/rfc822" },
        { "ics", "text/calendar" }, { "json", "application/json" }, { "xml", "application/xml" },
    };
    const char *dot = strrchr(name, '.');
    for (size_t i = 0; dot && i < sizeof T / sizeof T[0]; i++)
        if (!strcasecmp(dot + 1, T[i].ext))
            return T[i].type;
    return "application/octet-stream";
}

static void hex_rand(char *out, int bytes)
{
    unsigned char r[32];
    if (bytes > 32)
        bytes = 32;
    if (getrandom(r, (size_t) bytes, 0) != bytes)
        for (int i = 0; i < bytes; i++)
            r[i] = (unsigned char) (rand() ^ (int) time(NULL) >> (i % 8));
    for (int i = 0; i < bytes; i++)
        sprintf(out + 2 * i, "%02x", r[i]);
}

/* the whole mail, CRLF lines; rcpt: who gets it (To, Cc); NULL and why in err when it can't be */
/* the mail, the same now and id twice: as it goes out (no Bcc line: nobody sees who else got it),
 * and your copy for Sent (with it, so you know) */
static char *build(Comp *c, const Account *a, Addr *rcpt, int *nr, size_t *rn, char *err, size_t en, time_t now,
                   const char *id, int with_bcc)
{
    static Addr to[64], cc[64], bcc[64];
    char bad[700];
    int nt = addrs_parse(sx_entry_get(c->to), to, 64, bad, sizeof bad);
    int ncc = nt < 0 ? 0 : addrs_parse(sx_entry_get(c->cc), cc, 64, bad, sizeof bad);
    int nb = nt < 0 || ncc < 0 ? 0 : addrs_parse(sx_entry_get(c->bcc), bcc, 64, bad, sizeof bad);
    if (nt < 0 || ncc < 0 || nb < 0) {
        snprintf(err, en, _("“%s” isn't an address."), bad);
        return NULL;
    }
    if (!nt && !ncc && !nb) {
        snprintf(err, en, "%s", _("Who gets it? An address in To."));
        return NULL;
    }
    *nr = 0;
    for (int i = 0; i < nt; i++)
        rcpt[(*nr)++] = to[i];
    for (int i = 0; i < ncc; i++)
        rcpt[(*nr)++] = cc[i];
    for (int i = 0; i < nb; i++)
        rcpt[(*nr)++] = bcc[i];
    Buf b = { 0 };
    put(&b, "", 0);
    /* Date in English, as the standard wants it, whatever the language here */
    static const char *const DAY[] = { "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat" };
    static const char *const MON[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
    struct tm tm;
    localtime_r(&now, &tm);
    long off = tm.tm_gmtoff / 60;
    printf_(&b, "Date: %s, %d %s %d %02d:%02d:%02d %c%02ld%02ld\r\n", DAY[tm.tm_wday], tm.tm_mday, MON[tm.tm_mon],
            tm.tm_year + 1900, tm.tm_hour, tm.tm_min, tm.tm_sec, off < 0 ? '-' : '+', labs(off) / 60, labs(off) % 60);
    Addr me = { "", "" };
    mail_copy(me.name, sizeof me.name, a->person);
    mail_copy(me.addr, sizeof me.addr, *a->address ? a->address : a->imap_user);
    addrs_put(&b, "From", &me, 1);
    if (nt)
        addrs_put(&b, "To", to, nt);
    else if (!ncc)
        puts_(&b, "To: undisclosed-recipients:;\r\n");     /* Bcc only: an empty To, as the standard has it */
    if (ncc)
        addrs_put(&b, "Cc", cc, ncc);
    if (with_bcc && nb)
        addrs_put(&b, "Bcc", bcc, nb);
    puts_(&b, "Subject: ");
    words_put(&b, sx_entry_get(c->subject));
    puts_(&b, "\r\n");
    char rnd[40];
    const char *dom = strrchr(me.addr, '@');
    printf_(&b, "Message-ID: <%s.%lld@%s>\r\n", id, (long long) now, dom ? dom + 1 : "localhost");
    if (*c->in_reply_to)
        printf_(&b, "In-Reply-To: %s\r\n", c->in_reply_to);
    if (*c->references)
        printf_(&b, "References: %s\r\n", c->references);
    puts_(&b, "MIME-Version: 1.0\r\n");
    char *text = strdup(sx_textbox_get(c->body));
    int plain = text_plain(text ? text : "");
    char bound[64] = "";
    if (c->na) {
        hex_rand(rnd, 12);
        snprintf(bound, sizeof bound, "=_slynxmail_%s", rnd);
        printf_(&b, "Content-Type: multipart/mixed; boundary=\"%s\"\r\n\r\n", bound);
        puts_(&b, "This is a mail in several parts (MIME).\r\n\r\n");
        printf_(&b, "--%s\r\n", bound);
    }
    printf_(&b, "Content-Type: text/plain; charset=UTF-8\r\nContent-Transfer-Encoding: %s\r\n\r\n",
            plain ? "7bit" : "quoted-printable");
    text_put(&b, text ? text : "", !plain);
    free(text);
    for (int i = 0; i < c->na; i++) {
        const Att *t = &c->att[i];
        printf_(&b, "\r\n--%s\r\nContent-Type: %s; name=\"", bound, mime_type(t->name));
        if (ascii(t->name))
            puts_(&b, t->name);
        else
            words_put(&b, t->name);         /* the old way, for old readers */
        puts_(&b, "\"\r\nContent-Disposition: attachment; ");
        if (ascii(t->name)) {
            printf_(&b, "filename=\"%s\"\r\n", t->name);
        } else {                            /* RFC 2231: filename*=UTF-8''%e2%80… */
            puts_(&b, "filename*=UTF-8''");
            for (const unsigned char *p = (const unsigned char *) t->name; *p; p++)
                if (isalnum(*p) || strchr("-._~", *p))
                    put(&b, (const char *) p, 1);
                else
                    printf_(&b, "%%%02X", *p);
            puts_(&b, "\r\n");
        }
        puts_(&b, "Content-Transfer-Encoding: base64\r\n\r\n");
        b64_put(&b, (const unsigned char *) t->data, t->n, 1);
        puts_(&b, "\r\n");
    }
    if (c->na)
        printf_(&b, "\r\n--%s--\r\n", bound);
    *rn = b.n;
    return b.s;
}

/* ---- the window ---- */
static void say(Comp *c, const char *s)
{
    sx_label_set(c->status, s);
    sx_window_relayout(c->win);
}

static void atts_show(Comp *c)
{
    char *rows[MAX_ATT];
    for (int i = 0; i < c->na; i++) {
        char sz[32];
        if (c->att[i].n >= 1024 * 1024)
            snprintf(sz, sizeof sz, "%.1f MB", c->att[i].n / 1048576.0);
        else
            snprintf(sz, sizeof sz, "%zu KB", (c->att[i].n + 1023) / 1024);
        if (asprintf(&rows[i], "📎 %s\t%s", c->att[i].name, sz) < 0)
            rows[i] = NULL;
    }
    sx_list_set_items(c->atts, (const char *const *) rows, c->na, -1);
    static const char *const ICON[] = { "edit-delete" };
    const char *TIP[] = { _("Take it out") };
    for (int i = 0; i < c->na; i++) {
        sx_list_row_actions(c->atts, i, ICON, TIP, 1);
        free(rows[i]);
    }
    sx_widget_show(c->atts, c->na > 0);
    sx_window_relayout(c->win);
}

static size_t att_bytes(Comp *c)
{
    size_t n = 0;
    for (int i = 0; i < c->na; i++)
        n += c->att[i].n;
    return n;
}

static int att_add(Comp *c, const char *name, char *data, size_t n)    /* takes data */
{
    if (c->na >= MAX_ATT || att_bytes(c) + n > MAX_BYTES) {
        free(data);
        say(c, _("That's more than a mail can carry (25 MB)."));
        return 0;
    }
    Att *t = &c->att[c->na++];
    const char *sl = strrchr(name, '/');
    mail_copy(t->name, sizeof t->name, sl ? sl + 1 : name);
    t->data = data;
    t->n = n;
    return 1;
}

static void att_file(Comp *c, const char *path)
{
    struct stat st;
    if (stat(path, &st) || !S_ISREG(st.st_mode)) {
        char m[600];
        snprintf(m, sizeof m, _("Not a file: %.500s"), path);
        say(c, m);
        return;
    }
    if (att_bytes(c) + (size_t) st.st_size > MAX_BYTES) {
        say(c, _("That's more than a mail can carry (25 MB)."));
        return;
    }
    FILE *f = fopen(path, "rb");
    char *d = f ? malloc((size_t) st.st_size + 1) : NULL;
    size_t n = d ? fread(d, 1, (size_t) st.st_size, f) : 0;
    if (f)
        fclose(f);
    if (!d || n != (size_t) st.st_size) {
        free(d);
        say(c, _("Couldn't read it."));
        return;
    }
    if (att_add(c, path, d, n))
        say(c, "");
    atts_show(c);
}

static void on_att_remove(SxWidget *w, int row, int act, void *d)
{
    (void) w, (void) act;
    Comp *c = d;
    if (row < 0 || row >= c->na)
        return;
    free(c->att[row].data);
    memmove(&c->att[row], &c->att[row + 1], sizeof c->att[0] * (size_t) (c->na - row - 1));
    c->na--;
    atts_show(c);
}

static void on_drop(SxWindow *w, char **paths, int n, void *d)
{
    (void) w;
    for (int i = 0; i < n; i++)
        att_file(d, paths[i]);
}

static Comp *alive(Comp *c)                 /* still one of ours (a chooser answers late) */
{
    for (Comp *x = ALL; x; x = x->next)
        if (x == c)
            return c;
    return NULL;
}

static void picked(SxApp *a, int code, const char *out, void *d)
{
    (void) a, (void) code;
    Comp *c = alive(d);
    if (!c || !c->win)
        return;
    c->picking = 0;
    char p[4200];
    snprintf(p, sizeof p, "%.*s", (int) strcspn(out, "\n"), out);
    if (*p)
        att_file(c, p);
}

static void on_attach(SxWidget *w, void *d)
{
    (void) w;
    Comp *c = d;
    if (c->picking)
        return;
    const char *h = getenv("HOME");
    char *argv[] = { "millersx", "--choose", "file", (char *) (h ? h : "/"), NULL };
    if (sx_run_async(mail_app(), argv, NULL, NULL, 0, picked, c) >= 0)
        c->picking = 1;
}

static void comp_free(Comp *c)
{
    for (Comp **p = &ALL; *p; p = &(*p)->next)
        if (*p == c) {
            *p = c->next;
            break;
        }
    for (int i = 0; i < c->na; i++)
        free(c->att[i].data);
    free(c->raw);
    free(c);
}

/* ---- suggestions: everyone you wrote to (counts five times) or who wrote to you, most first;
 * never you, the spam list, or a no-reply address ---- */
typedef struct {
    char addr[256], name[256];
    int score;
    int book;                               /* from the contact book: its name wins, and it comes first */
} Person;

typedef struct {
    Person *p;
    int n, cap;
} People;

static void people_take(const char *list, int sent, void *d)
{
    People *pp = d;
    static Addr a[64];
    char bad[8];
    int n = addrs_parse_(list ? list : "", a, 64, bad, sizeof bad, 1);
    for (int i = 0; i < n; i++) {
        if (pp->n == pp->cap) {
            Person *m = realloc(pp->p, sizeof *m * (size_t) (pp->cap = pp->cap ? pp->cap * 2 : 1024));
            if (!m)
                return;
            pp->p = m;
        }
        Person *p = &pp->p[pp->n++];
        mail_copy(p->addr, sizeof p->addr, a[i].addr);
        for (char *c = p->addr; *c; c++)
            *c = (char) tolower((unsigned char) *c);
        mail_copy(p->name, sizeof p->name, a[i].name);
        p->score = sent ? 5 : 1;
        p->book = 0;
    }
}

static void people_book(const char *name, const char *addr, void *d)   /* the contact book's */
{
    People *pp = d;
    if (pp->n == pp->cap) {
        Person *m = realloc(pp->p, sizeof *m * (size_t) (pp->cap = pp->cap ? pp->cap * 2 : 1024));
        if (!m)
            return;
        pp->p = m;
    }
    Person *p = &pp->p[pp->n++];
    mail_copy(p->addr, sizeof p->addr, addr);
    for (char *c = p->addr; *c; c++)
        *c = (char) tolower((unsigned char) *c);
    mail_copy(p->name, sizeof p->name, name);
    p->score = 1 << 20;                     /* before anyone only seen in mails */
    p->book = 1;
}

static int by_addr(const void *x, const void *y)
{
    return strcmp(((const Person *) x)->addr, ((const Person *) y)->addr);
}

static int by_score(const void *x, const void *y)
{
    return ((const Person *) y)->score - ((const Person *) x)->score;
}

static int not_a_person(const char *addr)
{
    static const char *const NO[] = { "noreply", "no-reply", "donotreply", "do-not-reply", "mailer-daemon" };
    for (size_t k = 0; k < sizeof NO / sizeof NO[0]; k++)
        if (strstr(addr, NO[k]))
            return 1;
    for (int i = 0; i < mail_accounts(); i++) {
        const Account *a = mail_account(i);
        if (!strcasecmp(addr, a->address) || !strcasecmp(addr, a->imap_user))
            return 1;
    }
    return store_spam_has(addr) != 0;
}

static SxSuggest *people_suggest(SxWindow *win)
{
    People pp = { 0 };
    contacts_people(people_book, &pp);
    mail_people(people_take, &pp);
    qsort(pp.p, (size_t) pp.n, sizeof *pp.p, by_addr);
    int m = 0;                              /* each address once: the scores added, a name kept */
    for (int i = 0; i < pp.n; i++) {
        if (m && !strcmp(pp.p[m - 1].addr, pp.p[i].addr)) {
            pp.p[m - 1].score += pp.p[i].score;
            if (pp.p[i].book || (!*pp.p[m - 1].name && !pp.p[m - 1].book)) {   /* the book's name first */
                mail_copy(pp.p[m - 1].name, sizeof pp.p[m - 1].name, pp.p[i].name);
                pp.p[m - 1].book |= pp.p[i].book;
            }
            continue;
        }
        if (!not_a_person(pp.p[i].addr))
            pp.p[m++] = pp.p[i];
    }
    qsort(pp.p, (size_t) m, sizeof *pp.p, by_score);
    if (m > 3000)
        m = 3000;
    char **words = calloc((size_t) m + 1, sizeof *words);
    int n = 0;
    for (int i = 0; words && i < m; i++) {
        const Person *p = &pp.p[i];
        char w[600];
        if (!*p->name || !strcasecmp(p->name, p->addr))
            snprintf(w, sizeof w, "%s", p->addr);
        else if (strpbrk(p->name, ",;\"<>"))   /* a name with a comma: quoted, as the standard has it */
            snprintf(w, sizeof w, "\"%s\" <%s>", p->name, p->addr);
        else
            snprintf(w, sizeof w, "%s <%s>", p->name, p->addr);
        if (!strchr(p->name, '"'))
            words[n++] = strdup(w);
    }
    SxSuggest *s = sx_suggest_new(win, (const char *const *) words, n);
    for (int i = 0; i < n; i++)
        free(words[i]);
    free(words);
    free(pp.p);
    sx_suggest_list(s, ',');
    return s;
}

static void on_gone(SxWindow *w, void *d)
{
    (void) w;
    Comp *c = d;
    c->win = NULL;
    sx_suggest_free(c->people);         /* its list went with the window */
    c->people = NULL;
    if (!c->sending)                        /* sending: kept till the server answers (its Sent copy) */
        comp_free(c);
}

static void close_answer(int button, void *d)
{
    Comp *c = alive(d);
    if (c && c->win && button == 1)
        sx_window_close(c->win);
}

int compose_sending(void)
{
    int n = 0;
    for (Comp *c = ALL; c; c = c->next)
        n += c->sending != 0;
    return n;
}

static void on_close(SxWindow *w, void *d)
{
    Comp *c = d;
    if (c->sending && !mail_gives_up) {     /* it goes by itself once it's sent; not sent: the words are still here */
        say(c, _("Sending…"));
        return;
    }
    char *t = strdup(sx_textbox_get(c->body));
    int empty = !sx_textbox_modified(c->body) && !*sx_entry_get(c->to) && !c->na;
    free(t);
    if (empty || c->sending) {
        sx_window_close(w);
        return;
    }
    const char *b[] = { _("Keep writing"), _("Throw it away") };
    sx_ask(mail_app(), w, _("Close"), _("Throw this mail away? Nothing of it is kept."), b, 2, close_answer, c);
}

static void on_send(SxWidget *w, void *d)
{
    (void) w;
    Comp *c = d;
    if (c->sending)
        return;
    int i = sx_dropdown_get(c->from);
    const Account *a = mail_account(i);
    if (!a)
        return;
    if (!*a->smtp_host) {
        say(c, _("This mailbox has no outgoing server (Mailboxes ▾)."));
        return;
    }
    char pw[512];
    if (!account_password(a, 1, pw, sizeof pw) && !account_password(a, 0, pw, sizeof pw)) {
        say(c, _("No password in the keyring for this mailbox (Mailboxes ▾)."));
        return;
    }
    static Addr rc[128];
    int nr = 0;
    char err[400];
    size_t rn = 0;
    time_t now = time(NULL);
    char id[40];
    hex_rand(id, 12);
    size_t cn = 0;
    char *raw = build(c, a, rc, &nr, &rn, err, sizeof err, now, id, 0);
    char *copy = raw ? build(c, a, rc, &nr, &cn, err, sizeof err, now, id, 1) : NULL;
    if (!raw || !copy) {
        explicit_bzero(pw, sizeof pw);
        free(raw);
        say(c, err);
        return;
    }
    char *list[128];
    for (int k = 0; k < nr; k++)
        list[k] = rc[k].addr;
    int started = smtp_send_async(mail_pipe_fd(), i, c->id, a, pw, *a->address ? a->address : a->imap_user, list, nr, raw, rn);
    explicit_bzero(pw, sizeof pw);
    free(raw);                              /* the thread has its own copy */
    if (!started) {
        free(copy);
        say(c, _("Couldn't start sending."));
        return;
    }
    free(c->raw);
    c->raw = copy, c->rn = cn, c->acct = i;     /* for Sent: with its Bcc line */
    c->sending = 1;
    sx_widget_disable(c->b_send, 1);
    say(c, _("Sending…"));
}

void compose_note(const Note *n)
{
    Comp *c = ALL;
    while (c && c->id != n->uid)
        c = c->next;
    if (!c)
        return;
    c->sending = 0;
    if (n->kind == N_SENDFAIL) {
        if (c->win) {
            char m[300];
            snprintf(m, sizeof m, _("Not sent: %s"), n->text);
            say(c, m);
            sx_widget_disable(c->b_send, 0);
        } else {                            /* the window was closed meanwhile: tell the main one */
            char m[300];
            snprintf(m, sizeof m, _("Not sent: %s"), n->text);
            mail_status(m);
            comp_free(c);
        }
        return;
    }
    imap_append_sent(c->acct, c->raw, c->rn);
    if (c->kind == WRITE_REPLY || c->kind == WRITE_REPLY_ALL)
        imap_answered(c->orig_acct, c->orig_folder, c->orig_uid);
    mail_status(_("Sent."));
    if (c->win)
        sx_window_close(c->win);            /* on_gone frees it */
    else
        comp_free(c);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w;
    if ((state & ControlMask) && (ks == XK_Return || ks == XK_KP_Enter)) {
        on_send(NULL, d);
        return 1;
    }
    return 0;
}

static void layout(SxWindow *w, void *d)
{
    Comp *c = d;
    SxApp *a = w->app;
    int pad = sx_px(a, 10), ch = sx_control_height(a), lw = 0, y = pad, bw, bh;
    for (int k = 0; k < 5; k++) {
        sx_widget_size(c->lab[k], &bw, &bh);
        if (bw > lw)
            lw = bw;
    }
    int fx = pad + lw + pad, fw = w->w - fx - pad;
    SxWidget *rows[] = { c->from, c->to, c->cc, c->bcc, c->subject };
    for (int k = 0; k < 5; k++) {
        sx_widget_size(c->lab[k], &bw, &bh);
        sx_widget_place(c->lab[k], pad, y + (ch - bh) / 2, bw, bh);
        sx_widget_place(rows[k], fx, y, k == 0 && fw > sx_px(a, 420) ? sx_px(a, 420) : fw, ch);
        y += ch + pad / 2;
    }
    if (c->na) {
        int n = c->na < 4 ? c->na : 4;
        int rh = sx_font_height(a->font) + 2 * sx_px(a, a->theme.spacing);
        sx_widget_place(c->atts, fx, y, fw, n * rh + 2);
        y += n * rh + 2 + pad / 2;
    }
    int bottom = w->h - pad - ch;
    sx_widget_place(c->body, pad, y + pad / 2, w->w - 2 * pad, bottom - pad - y - pad / 2);
    sx_widget_size(c->b_attach, &bw, &bh);
    sx_widget_place(c->b_attach, pad, bottom, bw, ch);
    int sx = pad + bw + pad;
    sx_widget_size(c->b_send, &bw, &bh);
    sx_widget_place(c->b_send, w->w - pad - bw, bottom, bw, ch);
    int sw, sh;
    sx_widget_size(c->status, &sw, &sh);
    sx_widget_place(c->status, sx, bottom + (ch - sh) / 2, w->w - pad - bw - pad - sx, sh);
}

static void paint(SxWindow *w, SxCanvas *cv, void *d)
{
    (void) d;
    sx_fill(cv, &w->app->theme.bg, 0, 0, w->w, w->h);
}

/* "Re: " once */
static void prefixed(const char *pre, const char *subj, char *out, size_t n)
{
    size_t pl = strlen(pre);
    if (!strncasecmp(subj, pre, pl) || (!strcmp(pre, "Re: ") && !strncasecmp(subj, "Re:", 3)))
        mail_copy(out, n, subj);
    else
        snprintf(out, n, "%s%.*s", pre, (int) (n > pl + 1 ? n - pl - 1 : 0), subj);
}

static int mine(const char *addr)          /* one of your mailboxes' addresses */
{
    for (int i = 0; i < mail_accounts(); i++) {
        const Account *a = mail_account(i);
        if (!strcasecmp(a->address, addr) || !strcasecmp(a->imap_user, addr))
            return 1;
    }
    return 0;
}

/* list of the addresses in s, but yours and those in skip, into out ("a, b") */
static void others(const char *s, const char *skip, char *out, size_t n)
{
    static Addr l[64];
    char bad[700];
    int k = addrs_parse(s, l, 64, bad, sizeof bad);
    for (int i = 0; i < k; i++) {
        if (mine(l[i].addr) || strcasestr(skip, l[i].addr) || strcasestr(out, l[i].addr))
            continue;
        size_t o = strlen(out);
        if (*l[i].name)
            snprintf(out + o, n - o, "%s%s <%s>", o ? ", " : "", l[i].name, l[i].addr);
        else
            snprintf(out + o, n - o, "%s%s", o ? ", " : "", l[i].addr);
    }
}

static void quote_put(Buf *b, const char *text)
{
    for (const char *p = text; p && *p;) {
        const char *nl = strchr(p, '\n');
        size_t l = nl ? (size_t) (nl - p) : strlen(p);
        put(b, *p == '>' ? ">" : "> ", *p == '>' ? 1 : 2);
        put(b, p, l);
        put(b, "\n", 1);
        p = nl ? nl + 1 : NULL;
    }
}

void compose_open(int kind, int from, const Mail *orig, const char *raw, const char *folder, unsigned uid)
{
    if (mail_accounts() <= 0)
        return;
    if (from < 0 || from >= mail_accounts())
        from = 0;
    Comp *c = calloc(1, sizeof *c);
    if (!c)
        return;
    c->id = NEXT_ID++;
    c->kind = orig ? kind : WRITE_NEW;
    c->orig_acct = from;
    if (folder)
        mail_copy(c->orig_folder, sizeof c->orig_folder, folder);
    c->orig_uid = uid;
    c->next = ALL;
    ALL = c;
    const char *title = c->kind == WRITE_FORWARD ? _("Forward") : c->kind == WRITE_NEW ? _("A new mail") : _("Reply");
    c->win = sx_window_new(mail_app(), title, 820, 720, 480, 420, paint, NULL, c);
    c->win->on_destroy = on_gone;
    c->win->on_close = on_close;
    c->win->on_key = on_key;
    sx_window_take_drops(c->win, on_drop, c);
    const char *names[MAIL_ACCOUNTS];
    char shown[MAIL_ACCOUNTS][400];
    for (int i = 0; i < mail_accounts(); i++) {
        const Account *a = mail_account(i);
        if (*a->address && strcmp(a->name, a->address))
            snprintf(shown[i], sizeof shown[i], "%.180s <%.200s>", a->name, a->address);
        else
            mail_copy(shown[i], sizeof shown[i], *a->address ? a->address : a->name);
        names[i] = shown[i];
    }
    c->lab[0] = sx_label_new(c->win, _("From:"), SX_LABEL_NORMAL);
    c->from = sx_dropdown_new(c->win, names, mail_accounts(), from);
    c->lab[1] = sx_label_new(c->win, _("To:"), SX_LABEL_NORMAL);
    c->to = sx_entry_new(c->win, "", _("addresses, with commas between"));
    c->lab[2] = sx_label_new(c->win, _("Cc:"), SX_LABEL_NORMAL);
    c->cc = sx_entry_new(c->win, "", "");
    c->lab[3] = sx_label_new(c->win, _("Bcc:"), SX_LABEL_NORMAL);
    c->bcc = sx_entry_new(c->win, "", _("they get it too, unseen by the others"));
    c->lab[4] = sx_label_new(c->win, _("Subject:"), SX_LABEL_NORMAL);
    c->subject = sx_entry_new(c->win, "", "");
    c->atts = sx_list_new(c->win, NULL, 0, -1);
    sx_list_on_action(c->atts, on_att_remove, c);
    sx_widget_show(c->atts, 0);
    c->body = sx_textbox_new(c->win, "", 6);
    sx_textbox_wrap(c->body, 1);
    sx_textbox_links(c->body, 1);           /* addresses as links while writing: they'll be links */
    c->b_attach = sx_button_new(c->win, _("Attach…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(c->b_attach, on_attach, c);
    sx_widget_tip(c->b_attach, _("Or drop files on this window"));
    c->status = sx_label_new(c->win, "", SX_LABEL_DIM);
    c->b_send = sx_button_new(c->win, _("Send"), SX_BUTTON_ACCENT);
    sx_widget_on_change(c->b_send, on_send, c);
    sx_widget_tip(c->b_send, _("Ctrl+Enter"));
    /* what's in it at the start */
    const Account *me = mail_account(from);
    Buf t = { 0 };
    put(&t, "", 0);
    char sig[2100] = "";
    if (*me->signature)
        snprintf(sig, sizeof sig, "\n\n-- \n%s", me->signature);
    if (c->kind == WRITE_NEW) {
        puts_(&t, sig);
    } else {
        char subj[1100], who[300], v[4200] = "";
        mime_who(orig->from, who, sizeof who);
        if (c->kind == WRITE_FORWARD) {
            prefixed("Fwd: ", orig->subject, subj, sizeof subj);
            puts_(&t, sig);
            printf_(&t, "\n\n%s\n%s %s\n%s %s\n%s %s\n%s %s\n\n", _("-------- Forwarded mail --------"), _("Subject:"),
                    orig->subject, _("Date:"), orig->date, _("From:"), orig->from, _("To:"), orig->to);
            puts_(&t, orig->text ? orig->text : "");
            for (int i = 0; i < orig->n_att && raw; i++) {   /* its attachments along */
                size_t n;
                char *bytes = mime_part_bytes(raw, &orig->att[i], &n);
                if (bytes)
                    att_add(c, orig->att[i].name, bytes, n);
            }
        } else {
            prefixed("Re: ", orig->subject, subj, sizeof subj);
            sx_entry_set(c->to, *orig->reply_to ? orig->reply_to : orig->from);
            if (c->kind == WRITE_REPLY_ALL) {
                others(orig->to, *orig->reply_to ? orig->reply_to : orig->from, v, sizeof v);
                others(orig->cc, *orig->reply_to ? orig->reply_to : orig->from, v, sizeof v);
                sx_entry_set(c->cc, v);
            }
            mail_copy(c->in_reply_to, sizeof c->in_reply_to, orig->msgid);
            if (*orig->references)
                snprintf(c->references, sizeof c->references, "%.2000s %.500s", orig->references, orig->msgid);
            else
                mail_copy(c->references, sizeof c->references, orig->msgid);
            puts_(&t, sig);
            printf_(&t, "\n\n");
            printf_(&t, _("On %s, %s wrote:"), orig->date, who);
            puts_(&t, "\n");
            int cut = orig->sig_at >= 0 && orig->text ? orig->sig_at : -1;   /* their signature stays out */
            char *q = orig->text ? strndup(orig->text, cut >= 0 ? (size_t) cut : strlen(orig->text)) : NULL;
            quote_put(&t, q);
            free(q);
        }
        sx_entry_set(c->subject, subj);
    }
    sx_textbox_set(c->body, t.s);
    free(t.s);
    if (c->na)
        atts_show(c);
    c->people = people_suggest(c->win);
    SxWidget *who[] = { c->to, c->cc, c->bcc };
    for (int k = 0; k < 3; k++)
        sx_suggest_attach(c->people, who[k], NULL, NULL);
    c->win->layout = layout;
    sx_window_relayout(c->win);
    sx_window_focus(c->win, c->kind == WRITE_NEW || c->kind == WRITE_FORWARD ? c->to : c->body);
}

/* ---- a mailto: link (RFC 6068), from a browser or another program: a new mail, filled in. Only
 * to, cc, bcc, subject and body are taken (never attach= and the like: no file ever comes along),
 * the subject on one line; you look at it and send it yourself. ---- */
static void pct_decode(const char *in, size_t n, char *out, size_t on)
{
    size_t k = 0;
    for (size_t i = 0; i < n && k + 1 < on; i++) {
        if (in[i] == '%' && i + 2 < n && isxdigit((unsigned char) in[i + 1]) && isxdigit((unsigned char) in[i + 2])) {
            char h[3] = { in[i + 1], in[i + 2], 0 };
            out[k++] = (char) strtol(h, NULL, 16);
            i += 2;
        } else
            out[k++] = in[i];
    }
    out[k] = 0;
}

static void list_add(char *list, size_t n, const char *more)    /* "a" + "b" → "a, b"; never a cut one */
{
    size_t l = strlen(list), m = strlen(more), sep = l ? 2 : 0;
    if (!m || l + sep + m + 1 > n)
        return;
    memcpy(list + l, ", ", sep);
    memcpy(list + l + sep, more, m + 1);
}

void compose_mailto(int from, const char *url)
{
    if (strncasecmp(url, "mailto:", 7))
        return;
    url += 7;
    static char to[4096], cc[4096], bcc[4096], subject[1024], body[65536], v[65536];
    *to = *cc = *bcc = *subject = *body = 0;
    const char *q = strchr(url, '?');
    pct_decode(url, q ? (size_t) (q - url) : strlen(url), v, sizeof v);
    list_add(to, sizeof to, v);
    for (const char *p = q ? q + 1 : NULL; p && *p; ) {
        const char *amp = strchr(p, '&'), *end = amp ? amp : p + strlen(p), *eq = memchr(p, '=', (size_t) (end - p));
        if (eq) {
            char key[16];
            snprintf(key, sizeof key, "%.*s", (int) (eq - p) < 15 ? (int) (eq - p) : 15, p);
            pct_decode(eq + 1, (size_t) (end - eq - 1), v, sizeof v);
            if (!strcasecmp(key, "to"))
                list_add(to, sizeof to, v);
            else if (!strcasecmp(key, "cc"))
                list_add(cc, sizeof cc, v);
            else if (!strcasecmp(key, "bcc"))
                list_add(bcc, sizeof bcc, v);
            else if (!strcasecmp(key, "subject"))
                mail_copy(subject, sizeof subject, v);
            else if (!strcasecmp(key, "body"))
                mail_copy(body, sizeof body, v);
        }
        p = amp ? amp + 1 : NULL;
    }
    for (char *c = subject; *c; c++)        /* one line: nothing slips in as a header */
        if ((unsigned char) *c < 32)
            *c = ' ';
    char *w = body;                         /* CRLF → LF */
    for (const char *r = body; *r; r++)
        if (!(*r == '\r' && r[1] == '\n'))
            *w++ = *r;
    *w = 0;
    Comp *was = ALL;
    compose_open(WRITE_NEW, from, NULL, NULL, NULL, 0);
    Comp *c = ALL;
    if (!c || c == was || !c->win)
        return;
    sx_entry_set(c->to, to);
    sx_entry_set(c->cc, cc);
    sx_entry_set(c->bcc, bcc);
    sx_entry_set(c->subject, subject);
    if (*body) {                            /* the text on top, your signature under it */
        const char *sig = sx_textbox_get(c->body);
        size_t n = strlen(body) + strlen(sig) + 1;
        char *all = malloc(n);
        if (all) {
            snprintf(all, n, "%s%s", body, sig);
            sx_textbox_set(c->body, all);
            free(all);
        }
    }
    sx_window_focus(c->win, !*to ? c->to : !*subject ? c->subject : c->body);
}

/* Write to … (an address in a mail, right click): a new mail, To filled in */
void compose_to(int from, const char *addr)
{
    Comp *was = ALL;
    compose_open(WRITE_NEW, from, NULL, NULL, NULL, 0);
    Comp *c = ALL;
    if (!c || c == was || !c->win)         /* none opened */
        return;
    sx_entry_set(c->to, addr);
    sx_window_focus(c->win, c->subject);
}
