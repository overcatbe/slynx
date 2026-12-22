/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* IMAP (RFC 3501) for slynxmail (apps/mail): a thread per mailbox, its own connection, so a slow
 * server never holds up the window or the other mailboxes. The window hands it jobs (open a mail,
 * delete one, mark it read); it tells the window through a pipe what's new (Notes, mail.h).
 *
 * A sync, every few minutes and on Refresh, per folder (LIST, without \Noselect and the virtual
 * \All and \Flagged ones):
 *   EXAMINE (read only)  UIDVALIDITY: another one than in the cache throws the cache away
 *   UID SEARCH ALL       what's there: gone ones leave the cache
 *   UID FETCH 1:n FLAGS  read or not, as other programs left them
 *   UID FETCH new        newest first, a few hundred at a time, each lot written and shown at once:
 *                        UID FLAGS INTERNALDATE RFC822.SIZE and From, To, Subject, Message-ID only
 *   the spam list        new mail in the inbox and junk from a sender on it is deleted there and then;
 *                        from a domain on it, into Junk (never a contact's: contacts_known)
 * Deleting: STORE \Deleted, then UID EXPUNGE (UIDPLUS) or EXPUNGE. A mail's whole text is fetched
 * (BODY.PEEK[]) when it's opened, and kept in the cache. Login: AUTHENTICATE PLAIN, else LOGIN;
 * a refused login isn't tried again by itself (servers lock you out). */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include <ctype.h>
#include <pthread.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <openssl/evp.h>

static int SYNC_EVERY_S = 300;      /* a sync every 5 minutes (slynxsys → Programs → slynxmail) */
#define CHUNK 300                   /* new heads fetched at a time */

enum { J_FETCH, J_DELETE, J_SEEN, J_ANSWERED, J_APPEND_SENT, J_ARCHIVE, J_FLAGGED, J_EMPTY_TRASH, J_TRASH, J_BACK, J_TAG };

typedef struct Job {
    int kind, fi, on;
    unsigned uid, validity;         /* validity: of the list uid is from (0 not known) */
    char folder[512];
    char *data;                     /* J_APPEND_SENT: the mail; J_BACK: the folder it goes back to; J_TAG: the key (malloc'd) */
    char *uids;                     /* J_TAG: its mails, "3,7,12" (malloc'd) */
    size_t n;
    struct Job *next;
} Job;

static void job_free(Job *j)
{
    if (j)
        free(j->data), free(j->uids);
    free(j);
}

typedef struct {
    int i;
    unsigned gen;
    int stop, want_sync, auth_failed;
    Account a;
    char pw[512];
    pthread_mutex_t lock;
    pthread_cond_t cond;
    Job *head, *tail;
    int doing;                      /* a job is being done (not just a mail fetched to read) */
    /* the connection: only the thread touches these */
    Conn *c;
    int tag;
    char *line;
    size_t cap;
    int uidplus, auth_plain, starttls, move;
    char selected[512];
    int sel_rw, exists;
    unsigned validity;
    char err[300];
    void *live;                     /* the heads sync_folder holds (Heads *): jobs change them too */
    const char *live_folder;
    Folder f[MAIL_FOLDERS];
    int nf;
} Worker;

static Worker *W[MAIL_ACCOUNTS];
static unsigned GEN;
static int PIPE_FD = -1;
static pthread_mutex_t W_LOCK = PTHREAD_MUTEX_INITIALIZER;

void imap_start(int pipe_fd)
{
    PIPE_FD = pipe_fd;
}

static void note(Worker *w, int kind, int folder, unsigned uid, const char *fmt, ...)
{
    Note n = { kind, w->i, folder, uid, w->gen, "" };
    if (fmt) {
        va_list ap;
        va_start(ap, fmt);
        vsnprintf(n.text, sizeof n.text, fmt, ap);
        va_end(ap);
    }
    if (PIPE_FD >= 0 && !w->stop)
        (void) !write(PIPE_FD, &n, sizeof n);   /* smaller than PIPE_BUF: whole, never torn */
}

/* ---- responses: a line, its literals ({n} and n bytes) taken in; then parsed into a tree ---- */
typedef struct {
    char *s;                        /* the response with each literal as \1<k>\2 */
    size_t n, cap;
    char **lit;
    size_t *litn;
    int nlit, litcap;
} Resp;

static void resp_add(Resp *r, const char *s, size_t n)
{
    if (r->n + n + 1 > r->cap) {
        size_t nc = r->cap ? r->cap : 1024;
        while (nc < r->n + n + 1)
            nc *= 2;
        char *p = realloc(r->s, nc);
        if (!p)
            return;
        r->s = p;
        r->cap = nc;
    }
    memcpy(r->s + r->n, s, n);
    r->n += n;
    r->s[r->n] = 0;
}

static void resp_clear(Resp *r)
{
    for (int i = 0; i < r->nlit; i++)
        free(r->lit[i]);
    r->nlit = 0;
    r->n = 0;
    if (r->s)
        *r->s = 0;
}

static void resp_free(Resp *r)
{
    resp_clear(r);
    free(r->s);
    free(r->lit);
    free(r->litn);
    memset(r, 0, sizeof *r);
}

static int read_resp(Worker *w, Resp *r)
{
    resp_clear(r);
    for (;;) {
        int n = conn_line(w->c, &w->line, &w->cap);
        if (n < 0)
            return 0;
        char *l = w->line;
        size_t ln = (size_t) n;
        /* a literal at its end: {123} or {123+} */
        if (ln > 2 && l[ln - 1] == '}') {
            char *ob = memrchr(l, '{', ln);
            if (ob) {
                char *e;
                unsigned long sz = strtoul(ob + 1, &e, 10);
                if (e > ob + 1 && (*e == '}' || (*e == '+' && e[1] == '}')) && sz < 200UL * 1024 * 1024) {
                    resp_add(r, l, (size_t) (ob - l));
                    if (r->nlit == r->litcap) {
                        int nc = r->litcap ? r->litcap * 2 : 8;
                        char **nl = realloc(r->lit, sizeof *nl * (size_t) nc);
                        size_t *nn = realloc(r->litn, sizeof *nn * (size_t) nc);
                        if (nl)
                            r->lit = nl;
                        if (nn)
                            r->litn = nn;
                        if (!nl || !nn)
                            return 0;
                        r->litcap = nc;
                    }
                    char *buf = malloc(sz + 1);
                    if (!buf || !conn_read(w->c, buf, sz)) {
                        free(buf);
                        return 0;
                    }
                    buf[sz] = 0;
                    char mark[24];
                    int ml = snprintf(mark, sizeof mark, "\1%d\2", r->nlit);
                    r->lit[r->nlit] = buf;
                    r->litn[r->nlit++] = sz;
                    resp_add(r, mark, (size_t) ml);
                    continue;               /* the line goes on after the literal */
                }
            }
        }
        resp_add(r, l, ln);
        return 1;
    }
}

typedef struct Node {
    char kind;                      /* a atom, s string, l list, n NIL */
    char *s;                        /* atom, string (owned, NUL ended) */
    size_t n;
    struct Node *kid, *next;
} Node;

static void node_free(Node *x)
{
    while (x) {
        Node *nx = x->next;
        node_free(x->kid);
        free(x->s);
        free(x);
        x = nx;
    }
}

static Node *parse(Resp *r, const char **p, int depth)
{
    Node *first = NULL, **tail = &first;
    const char *s = *p;
    while (*s) {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        if (*s == ')') {
            s++;
            break;
        }
        Node *x = calloc(1, sizeof *x);
        if (!x)
            break;
        if (*s == '(') {
            s++;
            x->kind = 'l';
            if (depth < 30)
                x->kid = parse(r, &s, depth + 1);
        } else if (*s == '"') {
            x->kind = 's';
            x->s = malloc(strlen(s) + 1);
            size_t o = 0;
            for (s++; *s && *s != '"'; s++) {
                if (*s == '\\' && s[1])
                    s++;
                if (x->s)
                    x->s[o++] = *s;
            }
            if (*s)
                s++;
            if (x->s)
                x->s[o] = 0;
            x->n = o;
        } else if (*s == '\1') {
            int k = (int) strtol(s + 1, (char **) &s, 10);
            if (*s == '\2')
                s++;
            x->kind = 's';
            if (k >= 0 && k < r->nlit) {
                x->s = r->lit[k];           /* the node owns it now */
                x->n = r->litn[k];
                r->lit[k] = NULL;
            }
        } else {
            const char *a = s;
            while (*s && *s != ' ' && *s != '(' && *s != ')') {
                if (*s == '[') {            /* BODY[HEADER.FIELDS (FROM TO)]: one atom */
                    const char *e = strchr(s, ']');
                    s = e ? e + 1 : s + strlen(s);
                    continue;
                }
                s++;
            }
            if (s == a) {                   /* a stray character: past it */
                free(x);
                s++;
                continue;
            }
            x->n = (size_t) (s - a);
            x->s = strndup(a, x->n);
            x->kind = x->n == 3 && !strncasecmp(a, "NIL", 3) ? 'n' : 'a';
        }
        *tail = x;
        tail = &x->next;
    }
    *p = s;
    return first;
}

static int is(const Node *x, const char *word)
{
    return x && x->kind == 'a' && !strcasecmp(x->s, word);
}

static const char *str(const Node *x)
{
    return x && (x->kind == 'a' || x->kind == 's') && x->s ? x->s : "";
}

/* ---- commands ---- */
typedef void (*Untagged)(Worker *w, Resp *r, Node *t, void *data);

static void capabilities(Worker *w, const char *s)
{
    char up[2048];
    snprintf(up, sizeof up, " %s ", s);
    for (char *p = up; *p; p++)
        *p = (char) toupper((unsigned char) *p);
    w->uidplus = strstr(up, " UIDPLUS ") != NULL;
    w->move = strstr(up, " MOVE ") != NULL;
    w->auth_plain = strstr(up, " AUTH=PLAIN ") != NULL;
    w->starttls = strstr(up, " STARTTLS ") != NULL;
}

/* fmt sent with a tag; the untagged answers to cb; 1 OK, 0 NO/BAD (w->err), -1 the connection's gone */
static int cmd(Worker *w, Untagged cb, void *data, const char *fmt, ...)
{
    char tag[16], line[4096];
    snprintf(tag, sizeof tag, "a%04d", ++w->tag % 10000);
    va_list ap;
    va_start(ap, fmt);
    int n = snprintf(line, sizeof line, "%s ", tag);
    n += vsnprintf(line + n, sizeof line - (size_t) n - 2, fmt, ap);
    va_end(ap);
    if (n > (int) sizeof line - 3)
        return 0;
    memcpy(line + n, "\r\n", 3);
    if (!conn_puts(w->c, line))
        return -1;
    Resp r = { 0 };
    int rc = -1;
    size_t tl = strlen(tag);
    while (read_resp(w, &r)) {
        if (!strncmp(r.s, "* ", 2)) {
            const char *p = r.s + 2;
            if (!strncasecmp(p, "CAPABILITY ", 11))
                capabilities(w, p + 11);
            const char *code = strstr(p, "[CAPABILITY ");
            if (code)
                capabilities(w, code + 12);
            if (!strncasecmp(p, "BYE", 3) && strncasecmp(line + tl + 1, "LOGOUT", 6)) {
                mail_copy(w->err, sizeof w->err, p);
                rc = -1;
                break;
            }
            if (cb) {
                Node *t = parse(&r, &p, 0);
                cb(w, &r, t, data);
                node_free(t);
            }
            continue;
        }
        if (!strncmp(r.s, tag, tl) && r.s[tl] == ' ') {
            const char *st = r.s + tl + 1;
            rc = !strncasecmp(st, "OK", 2) ? 1 : 0;
            const char *code = strstr(st, "[CAPABILITY ");
            if (code)
                capabilities(w, code + 12);
            if (!rc)
                mail_copy(w->err, sizeof w->err, st);
            break;
        }
        /* "+ …": nothing here waits for one */
    }
    resp_free(&r);
    return rc;
}

static void quote(const char *s, char *out, size_t n)       /* "…" with \ and " escaped */
{
    size_t o = 0;
    if (n < 3)
        return;
    out[o++] = '"';
    for (; *s && o + 3 < n; s++) {
        if (*s == '"' || *s == '\\')
            out[o++] = '\\';
        out[o++] = *s;
    }
    out[o++] = '"';
    out[o] = 0;
}

static int plain_ok(const char *s)          /* fits in a quoted string */
{
    for (; *s; s++)
        if ((unsigned char) *s < 32 || (unsigned char) *s > 126)
            return 0;
    return 1;
}

static int authenticate_plain(Worker *w)
{
    char tag[16];
    snprintf(tag, sizeof tag, "a%04d", ++w->tag % 10000);
    char line[64];
    snprintf(line, sizeof line, "%s AUTHENTICATE PLAIN\r\n", tag);
    if (!conn_puts(w->c, line))
        return -1;
    Resp r = { 0 };
    int rc = -1;
    if (read_resp(w, &r) && r.s[0] == '+') {
        size_t ul = strlen(w->a.imap_user), pl = strlen(w->pw);
        unsigned char *raw = malloc(ul + pl + 2);
        char *b64 = malloc(4 * ((ul + pl + 2 + 2) / 3) + 4);
        if (raw && b64) {
            raw[0] = 0;                     /* no one to act for, then the user and the password */
            memcpy(raw + 1, w->a.imap_user, ul);
            raw[1 + ul] = 0;
            memcpy(raw + 2 + ul, w->pw, pl);
            int bn = EVP_EncodeBlock((unsigned char *) b64, raw, (int) (ul + pl + 2));
            explicit_bzero(raw, ul + pl + 2);
            memcpy(b64 + bn, "\r\n", 3);
            int sent = conn_puts(w->c, b64);
            explicit_bzero(b64, (size_t) bn);
            while (sent && read_resp(w, &r)) {
                if (!strncmp(r.s, tag, strlen(tag))) {
                    const char *st = r.s + strlen(tag) + 1;
                    rc = !strncasecmp(st, "OK", 2);
                    if (!rc)
                        mail_copy(w->err, sizeof w->err, st);
                    const char *code = strstr(st, "[CAPABILITY ");
                    if (code)
                        capabilities(w, code + 12);
                    break;
                }
                if (!strncmp(r.s, "* CAPABILITY ", 13))
                    capabilities(w, r.s + 13);
            }
        }
        free(raw);
        free(b64);
    }
    resp_free(&r);
    return rc;
}

static void disconnect(Worker *w)
{
    conn_close(w->c);
    w->c = NULL;
    *w->selected = 0;
}

/* connected and logged in: 1; 0 not (w->err) */
static int connect_(Worker *w)
{
    if (w->c)
        return 1;
    char err[300];
    note(w, N_STATUS, -1, 0, _("%s: connecting…"), w->a.name);
    w->c = conn_open(w->a.imap_host, w->a.imap_port, w->a.imap_sec, err, sizeof err);
    if (!w->c) {
        mail_copy(w->err, sizeof w->err, err);
        return 0;
    }
    Resp r = { 0 };
    int ok = read_resp(w, &r) && !strncasecmp(r.s, "* OK", 4);
    if (!ok)
        snprintf(w->err, sizeof w->err, "%s: %s", w->a.imap_host, r.s && *r.s ? r.s : "no greeting");
    resp_free(&r);
    if (!ok || cmd(w, NULL, NULL, "CAPABILITY") != 1)
        goto fail;
    if (w->a.imap_sec == SEC_STARTTLS) {
        if (!w->starttls) {
            snprintf(w->err, sizeof w->err, "%s: no STARTTLS", w->a.imap_host);
            goto fail;
        }
        if (cmd(w, NULL, NULL, "STARTTLS") != 1 || !conn_starttls(w->c, w->a.imap_host, err, sizeof err)) {
            mail_copy(w->err, sizeof w->err, *err ? err : "STARTTLS");
            goto fail;
        }
        if (cmd(w, NULL, NULL, "CAPABILITY") != 1)
            goto fail;
    }
    int rc;
    if (w->auth_plain || !plain_ok(w->pw) || !plain_ok(w->a.imap_user)) {
        rc = authenticate_plain(w);
    } else {
        char qu[600], qp[1100];
        quote(w->a.imap_user, qu, sizeof qu);
        quote(w->pw, qp, sizeof qp);
        rc = cmd(w, NULL, NULL, "LOGIN %s %s", qu, qp);
        explicit_bzero(qp, sizeof qp);
    }
    if (rc != 1) {
        if (rc == 0) {
            w->auth_failed = 1;
            char why[300];
            mail_copy(why, sizeof why, w->err);
            snprintf(w->err, sizeof w->err, _("the server refused the login (%.200s); fix the password, then Refresh"), why);
        }
        goto fail;
    }
    cmd(w, NULL, NULL, "CAPABILITY");
    return 1;
fail:
    disconnect(w);
    return 0;
}

/* the mailbox settings' Check connection: connected and logged in with these, then out again; 1 it
 * worked, else why in err. A worker of its own, for no mailbox (its notes are for nobody) */
int imap_check(const Account *a, const char *pw, char *err, size_t en)
{
    Worker *w = calloc(1, sizeof *w);
    if (!w) {
        snprintf(err, en, "out of memory");
        return 0;
    }
    w->i = -1;
    w->a = *a;
    mail_copy(w->pw, sizeof w->pw, pw);
    int ok = connect_(w);
    if (ok) {
        cmd(w, NULL, NULL, "LOGOUT");
        disconnect(w);
    } else {
        snprintf(err, en, "%s", *w->err ? w->err : "no answer");
    }
    explicit_bzero(w->pw, sizeof w->pw);
    free(w->line);
    free(w);
    return ok;
}

/* ---- folders ---- */
static int guess_use(const char *shown)
{
    static const struct { const char *name; int use; } G[] = {
        { "Sent", USE_SENT }, { "Sent Items", USE_SENT }, { "Sent Messages", USE_SENT }, { "Sent Mail", USE_SENT },
        { "Gesendet", USE_SENT }, { "Gesendete Objekte", USE_SENT }, { "Drafts", USE_DRAFTS }, { "Entwürfe", USE_DRAFTS },
        { "Trash", USE_TRASH }, { "Deleted Items", USE_TRASH }, { "Deleted Messages", USE_TRASH }, { "Papierkorb", USE_TRASH },
        { "Junk", USE_JUNK }, { "Spam", USE_JUNK }, { "Junk E-mail", USE_JUNK }, { "Archive", USE_ARCHIVE }, { "Archiv", USE_ARCHIVE },
    };
    const char *last = shown;               /* INBOX.Sent, INBOX/Sent */
    for (const char *s = shown; *s; s++)
        if (*s == '.' || *s == '/')
            last = s + 1;
    for (size_t i = 0; i < sizeof G / sizeof G[0]; i++)
        if (!strcasecmp(last, G[i].name))
            return G[i].use;
    return USE_NONE;
}

typedef struct {
    Folder *f;
    int n, max;
} FList;

static void on_list(Worker *w, Resp *r, Node *t, void *data)
{
    (void) w, (void) r;
    FList *l = data;
    if (!is(t, "LIST") || !t->next || t->next->kind != 'l' || l->n >= l->max)
        return;
    Node *flags = t->next, *delim = flags->next, *name = delim ? delim->next : NULL;
    if (!name || !name->s)
        return;
    int use = USE_NONE, skip = 0;
    for (Node *f = flags->kid; f; f = f->next) {
        const char *s = str(f);
        skip |= !strcasecmp(s, "\\Noselect") || !strcasecmp(s, "\\NonExistent") || !strcasecmp(s, "\\All") || !strcasecmp(s, "\\Flagged");
        if (!strcasecmp(s, "\\Sent"))
            use = USE_SENT;
        else if (!strcasecmp(s, "\\Drafts"))
            use = USE_DRAFTS;
        else if (!strcasecmp(s, "\\Trash"))
            use = USE_TRASH;
        else if (!strcasecmp(s, "\\Junk"))
            use = USE_JUNK;
        else if (!strcasecmp(s, "\\Archive"))
            use = USE_ARCHIVE;
    }
    if (skip)
        return;
    Folder *f = &l->f[l->n++];
    mail_copy(f->name, sizeof f->name, name->s);
    if (!strcasecmp(f->name, "INBOX")) {
        mail_copy(f->shown, sizeof f->shown, _("Inbox"));
        use = USE_INBOX;
    } else {
        mime_utf7_decode(f->name, f->shown, sizeof f->shown);
    }
    f->use = use ? use : guess_use(f->shown);
}

static int by_folder(const void *a, const void *b)
{
    const Folder *x = a, *y = b;
    if ((x->use == USE_INBOX) != (y->use == USE_INBOX))
        return x->use == USE_INBOX ? -1 : 1;
    return strcasecmp(x->shown, y->shown);
}

static int list_folders(Worker *w)
{
    FList l = { calloc(MAIL_FOLDERS, sizeof(Folder)), 0, MAIL_FOLDERS };
    if (!l.f)
        return 0;
    int rc = cmd(w, on_list, &l, "LIST \"\" \"*\"");
    if (rc == 1) {
        qsort(l.f, (size_t) l.n, sizeof *l.f, by_folder);
        int same = l.n == w->nf;
        for (int i = 0; same && i < l.n; i++)
            same = !strcmp(l.f[i].name, w->f[i].name) && l.f[i].use == w->f[i].use;
        if (!same) {
            memcpy(w->f, l.f, sizeof *l.f * (size_t) l.n);
            w->nf = l.n;
            store_folders_write(&w->a, w->f, w->nf);
            note(w, N_FOLDERS, -1, 0, NULL);
        }
    }
    free(l.f);
    return rc;
}

static void on_select(Worker *w, Resp *r, Node *t, void *data)
{
    (void) t, (void) data;
    const char *v = strstr(r->s, "[UIDVALIDITY ");
    if (v)
        w->validity = (unsigned) strtoul(v + 13, NULL, 10);
    char *e;
    long n = strtol(r->s + 2, &e, 10);
    if (e > r->s + 2 && !strncasecmp(e, " EXISTS", 7))
        w->exists = (int) n;
}

/* the folder open (rw: to change it): 1 */
static int select_(Worker *w, const char *folder, int rw)
{
    if (!strcmp(w->selected, folder) && (w->sel_rw || !rw))
        return 1;
    char q[1100];
    quote(folder, q, sizeof q);
    w->validity = 0;
    w->exists = 0;
    *w->selected = 0;
    int rc = cmd(w, on_select, NULL, "%s %s", rw ? "SELECT" : "EXAMINE", q);
    if (rc == 1) {
        mail_copy(w->selected, sizeof w->selected, folder);
        w->sel_rw = rw;
    }
    return rc;
}

/* ---- uids ---- */
typedef struct {
    unsigned *u;
    int n, cap;
} Uids;

static void uid_add(Uids *x, unsigned u)
{
    if (x->n == x->cap) {
        int nc = x->cap ? x->cap * 2 : 1024;
        unsigned *p = realloc(x->u, sizeof *p * (size_t) nc);
        if (!p)
            return;
        x->u = p;
        x->cap = nc;
    }
    x->u[x->n++] = u;
}

static int by_uint(const void *a, const void *b)
{
    unsigned x = *(const unsigned *) a, y = *(const unsigned *) b;
    return x < y ? -1 : x > y;
}

static void on_search(Worker *w, Resp *r, Node *t, void *data)
{
    (void) w, (void) r;
    if (!is(t, "SEARCH"))
        return;
    for (Node *x = t->next; x; x = x->next)
        if (x->kind == 'a')
            uid_add(data, (unsigned) strtoul(x->s, NULL, 10));
}

/* uids (sorted) as a set "1:5,7,9:12" */
static void uid_set(const unsigned *u, int n, char *out, size_t on)
{
    size_t o = 0;
    *out = 0;
    for (int i = 0; i < n && o + 24 < on;) {
        int j = i;
        while (j + 1 < n && u[j + 1] == u[j] + 1)
            j++;
        o += (size_t) (j > i ? snprintf(out + o, on - o, "%s%u:%u", o ? "," : "", u[i], u[j])
                             : snprintf(out + o, on - o, "%s%u", o ? "," : "", u[i]));
        i = j + 1;
    }
}

/* ---- heads ---- */
typedef struct {
    Head *h;
    int n, cap;
    int flags_only;                 /* UID FLAGS only: update the ones we have */
} Heads;

static Head *head_find(Heads *hs, unsigned uid)
{
    int lo = 0, hi = hs->n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (hs->h[m].uid == uid)
            return &hs->h[m];
        if (hs->h[m].uid < uid)
            lo = m + 1;
        else
            hi = m - 1;
    }
    return NULL;
}

/* the flags we keep; the keywords (anything not \System) into kw, space-separated */
static unsigned flags_of(Node *l, char *kw, size_t kn)
{
    unsigned f = 0;
    size_t k = 0;
    if (kw && kn)
        *kw = 0;
    for (Node *x = l ? l->kid : NULL; x; x = x->next) {
        const char *s = str(x);
        if (kw && *s && *s != '\\' && k + strlen(s) + 2 < kn) {
            if (k)
                kw[k++] = ' ';
            k += (size_t) snprintf(kw + k, kn - k, "%s", s);
        }
        if (!strcasecmp(s, "\\Seen"))
            f |= F_SEEN;
        else if (!strcasecmp(s, "\\Answered"))
            f |= F_ANSWERED;
        else if (!strcasecmp(s, "\\Flagged"))
            f |= F_FLAGGED;
        else if (!strcasecmp(s, "\\Deleted"))
            f |= F_DELETED;
    }
    return f;
}

static time_t internaldate(const char *s)          /* "09-Dec-2026 10:00:00 +0200" */
{
    static const char *MON = "JanFebMarAprMayJunJulAugSepOctNovDec";
    int d, y, hh, mm, ss, zone;
    char mon[4];
    if (sscanf(s, " %d-%3s-%d %d:%d:%d %d", &d, mon, &y, &hh, &mm, &ss, &zone) != 7 || y < 1900 || y > 9999 || zone < -9999 || zone > 9999)
        return 0;
    const char *m = strstr(MON, mon);
    if (!m)
        return 0;
    struct tm tm = { 0 };
    tm.tm_mday = d, tm.tm_mon = (int) (m - MON) / 3, tm.tm_year = y - 1900;
    tm.tm_hour = hh, tm.tm_min = mm, tm.tm_sec = ss;
    int sign = zone < 0 ? -1 : 1;
    zone *= sign;
    return timegm(&tm) - sign * ((zone / 100) * 3600 + (zone % 100) * 60);
}

static void on_fetch_heads(Worker *w, Resp *r, Node *t, void *data)
{
    (void) w, (void) r;
    Heads *hs = data;
    if (!t || !is(t->next, "FETCH") || !t->next->next || t->next->next->kind != 'l')
        return;
    Head x = { 0 };
    Node *hdr = NULL, *flags = NULL;
    for (Node *k = t->next->next->kid; k && k->next; k = k->next->next) {
        const char *key = str(k);
        Node *v = k->next;
        if (!strcasecmp(key, "UID"))
            x.uid = (unsigned) strtoul(str(v), NULL, 10);
        else if (!strcasecmp(key, "FLAGS"))
            flags = v;
        else if (!strcasecmp(key, "INTERNALDATE"))
            x.date = internaldate(str(v));
        else if (!strcasecmp(key, "RFC822.SIZE"))
            x.size = strtol(str(v), NULL, 10);
        else if (!strncasecmp(key, "BODY[", 5))
            hdr = v;
    }
    if (!x.uid)
        return;
    char kw[1024];
    x.flags = flags_of(flags, kw, sizeof kw);
    if (hs->flags_only) {
        Head *have = head_find(hs, x.uid);
        if (have && flags) {
            have->flags = x.flags;
            if (strcmp(have->kw ? have->kw : "", kw))   /* tags set elsewhere (another machine, Betterbird) */
                store_head_set(have, have->from, have->to, have->subject, have->msgid, kw, have->list);
        }
        return;
    }
    char raw[4096], from[1024], to[1024], subject[1024], id[512];
    const char *hb = hdr && hdr->s ? hdr->s : "";
    size_t hn = hdr && hdr->s ? hdr->n : 0;
    mime_header(hb, hn, "From", raw, sizeof raw);
    mime_words(raw, from, sizeof from);
    mime_header(hb, hn, "To", raw, sizeof raw);
    mime_words(raw, to, sizeof to);
    mime_header(hb, hn, "Subject", raw, sizeof raw);
    mime_words(raw, subject, sizeof subject);
    mime_header(hb, hn, "Message-ID", id, sizeof id);
    if (hs->n == hs->cap) {
        int nc = hs->cap ? hs->cap * 2 : 512;
        Head *p = realloc(hs->h, sizeof *p * (size_t) nc);
        if (!p)
            return;
        hs->h = p;
        hs->cap = nc;
    }
    char list[512];
    mime_header(hb, hn, "List-Id", raw, sizeof raw);
    mime_words(raw, list, sizeof list);
    if (store_head_set(&x, from, to, subject, id, kw, sx_trim(list)))
        hs->h[hs->n++] = x;
}

/* the List-Id of mails cached before slynxmail kept it (a header line each, once) */
static void on_fetch_list(Worker *w, Resp *r, Node *t, void *data)
{
    (void) w, (void) r;
    Heads *hs = data;
    if (!t || !is(t->next, "FETCH") || !t->next->next || t->next->next->kind != 'l')
        return;
    unsigned uid = 0;
    Node *hdr = NULL;
    for (Node *k = t->next->next->kid; k && k->next; k = k->next->next) {
        const char *key = str(k);
        if (!strcasecmp(key, "UID"))
            uid = (unsigned) strtoul(str(k->next), NULL, 10);
        else if (!strncasecmp(key, "BODY[", 5))
            hdr = k->next;
    }
    Head *have = uid ? head_find(hs, uid) : NULL;
    if (!have)
        return;
    char raw[4096], list[512];
    mime_header(hdr && hdr->s ? hdr->s : "", hdr && hdr->s ? hdr->n : 0, "List-Id", raw, sizeof raw);
    mime_words(raw, list, sizeof list);
    store_head_set(have, have->from, have->to, have->subject, have->msgid, have->kw, sx_trim(list));
}

static int by_uid(const void *a, const void *b)
{
    const Head *x = a, *y = b;
    return x->uid < y->uid ? -1 : x->uid > y->uid;
}

static void run_jobs(Worker *w);

/* uids deleted in the open folder (it must be open rw): 1 */
static int expunge(Worker *w, const unsigned *u, int n)
{
    char set[4000];
    for (int i = 0; i < n;) {
        int k = n - i < 200 ? n - i : 200;
        uid_set(u + i, k, set, sizeof set);
        int rc = cmd(w, NULL, NULL, "UID STORE %s +FLAGS.SILENT (\\Deleted)", set);
        if (rc == 1)
            rc = w->uidplus ? cmd(w, NULL, NULL, "UID EXPUNGE %s", set) : cmd(w, NULL, NULL, "EXPUNGE");
        if (rc != 1)
            return rc;
        i += k;
    }
    return 1;
}

static int folder_for(Worker *w, int use, const char *name);

/* one folder brought up to date; -1 the connection's gone */
static int sync_folder(Worker *w, int fi)
{
    char name[512];                         /* a copy: the folder list may be read anew meanwhile (Junk made) */
    mail_copy(name, sizeof name, w->f[fi].name);
    note(w, N_STATUS, fi, 0, _("%s: %s…"), w->a.name, w->f[fi].shown);
    int rc = select_(w, name, 0);
    if (rc != 1)
        return rc;
    unsigned validity = w->validity;
    Heads hs = { 0 };
    unsigned cached_v = 0;
    hs.h = store_heads_read(&w->a, name, &hs.n, &cached_v);
    hs.cap = hs.n;
    int changed = 0;
    if (cached_v != validity) {                 /* another folder now, for the server: start again */
        store_heads_free(hs.h, hs.n);
        hs.h = NULL;
        hs.n = hs.cap = 0;
        changed = 1;
    }
    qsort(hs.h, (size_t) hs.n, sizeof *hs.h, by_uid);
    w->live = &hs;
    w->live_folder = name;
    Uids there = { 0 };
    if (w->exists && (rc = cmd(w, on_search, &there, "UID SEARCH ALL")) != 1)
        goto out;
    qsort(there.u, (size_t) there.n, sizeof *there.u, by_uint);
    /* gone on the server: out of the cache */
    int k = 0;
    for (int i = 0; i < hs.n; i++) {
        if (bsearch(&hs.h[i].uid, there.u, (size_t) there.n, sizeof *there.u, by_uint)) {
            hs.h[k++] = hs.h[i];
        } else {
            store_mail_remove(&w->a, name, hs.h[i].uid);
            free(hs.h[i].from);
            changed = 1;
        }
    }
    hs.n = k;
    /* read or not: as they are now */
    if (hs.n) {
        unsigned sum = 0;
        for (int i = 0; i < hs.n; i++)
            sum = sum * 31 + hs.h[i].flags;
        hs.flags_only = 1;
        rc = cmd(w, on_fetch_heads, &hs, "UID FETCH 1:%u (UID FLAGS)", hs.h[hs.n - 1].uid);
        hs.flags_only = 0;
        if (rc != 1)
            goto out;
        unsigned sum2 = 0;
        for (int i = 0; i < hs.n; i++)
            sum2 = sum2 * 31 + hs.h[i].flags;
        changed |= sum != sum2;
    }
    {                                           /* cached before the List-Id was kept: fetched once */
        Uids old = { 0 };
        for (int i = 0; i < hs.n; i++)
            if (hs.h[i].list && !strcmp(hs.h[i].list, LIST_UNKNOWN))
                uid_add(&old, hs.h[i].uid);
        for (int i = 0; i < old.n && rc == 1; i += CHUNK) {
            int nn = old.n - i < CHUNK ? old.n - i : CHUNK;
            char set[CHUNK * 12];
            uid_set(old.u + i, nn, set, sizeof set);
            rc = cmd(w, on_fetch_list, &hs, "UID FETCH %s (UID BODY.PEEK[HEADER.FIELDS (LIST-ID)])", set);
            changed = 1;
        }
        for (int i = 0; rc == 1 && i < hs.n; i++)   /* none came back (gone meanwhile): none */
            if (hs.h[i].list && !strcmp(hs.h[i].list, LIST_UNKNOWN))
                store_head_set(&hs.h[i], hs.h[i].from, hs.h[i].to, hs.h[i].subject, hs.h[i].msgid, hs.h[i].kw, "");
        free(old.u);
        if (rc != 1)
            goto out;
    }
    if (changed) {
        store_heads_write(&w->a, name, hs.h, hs.n, validity);
        note(w, N_FOLDER, fi, 0, NULL);
    }
    /* new ones, newest first */
    Uids fresh = { 0 };
    for (int i = there.n - 1; i >= 0; i--)
        if (!head_find(&hs, there.u[i]))
            uid_add(&fresh, there.u[i]);
    int spam_here = w->f[fi].use == USE_INBOX || w->f[fi].use == USE_JUNK, in_inbox = w->f[fi].use == USE_INBOX;
    Uids spam = { 0 }, junk = { 0 };
    for (int i = 0; i < fresh.n; i += CHUNK) {
        int nn = fresh.n - i < CHUNK ? fresh.n - i : CHUNK;
        qsort(fresh.u + i, (size_t) nn, sizeof *fresh.u, by_uint);
        char set[CHUNK * 12];
        uid_set(fresh.u + i, nn, set, sizeof set);
        int had = hs.n;
        rc = cmd(w, on_fetch_heads, &hs, "UID FETCH %s (UID FLAGS INTERNALDATE RFC822.SIZE "
                 "BODY.PEEK[HEADER.FIELDS (FROM TO SUBJECT MESSAGE-ID LIST-ID)])", set);
        if (rc != 1)
            break;
        if (spam_here)                  /* the address on the list: deleted; its domain: into Junk (not a contact's) */
            for (int j = had; j < hs.n; j++) {
                char addr[320];
                int k = mime_address(hs.h[j].from, addr, sizeof addr) ? store_spam_has(addr) : 0;
                if (k == SPAM_JUNK && contacts_known(addr))
                    k = 0;
                if (k == SPAM_DELETE || (k == SPAM_JUNK && in_inbox)) {
                    uid_add(k == SPAM_DELETE ? &spam : &junk, hs.h[j].uid);
                    hs.h[j].flags |= F_DELETED;
                }
            }
        qsort(hs.h, (size_t) hs.n, sizeof *hs.h, by_uid);
        store_heads_write(&w->a, name, hs.h, hs.n, validity);
        note(w, N_FOLDER, fi, 0, NULL);
        if (fresh.n > CHUNK)
            note(w, N_STATUS, fi, 0, _("%s: %s, %d of %d new…"), w->a.name, w->f[fi].shown,
                 i + nn, fresh.n);
        run_jobs(w);                    /* you opened a mail meanwhile: it comes first */
        if (w->stop || !w->c)
            break;
        if (strcmp(w->selected, name) && (rc = select_(w, name, 0)) != 1)
            break;
    }
    if (spam.n && w->c && (rc = select_(w, name, 1)) == 1 && (rc = expunge(w, spam.u, spam.n)) == 1) {
        qsort(spam.u, (size_t) spam.n, sizeof *spam.u, by_uint);
        int m = 0;
        for (int i = 0; i < hs.n; i++) {
            if (bsearch(&hs.h[i].uid, spam.u, (size_t) spam.n, sizeof *spam.u, by_uint))
                free(hs.h[i].from);
            else
                hs.h[m++] = hs.h[i];
        }
        hs.n = m;
        store_heads_write(&w->a, name, hs.h, hs.n, validity);
        note(w, N_FOLDER, fi, 0, NULL);
    }
    int ji = junk.n && w->c ? folder_for(w, USE_JUNK, "Junk") : -1;
    if (ji >= 0 && (rc = select_(w, name, 1)) == 1) {  /* the domain's: into Junk */
        char q[1100], set[4000];
        quote(w->f[ji].name, q, sizeof q);
        qsort(junk.u, (size_t) junk.n, sizeof *junk.u, by_uint);
        for (int i = 0; rc == 1 && i < junk.n; i += 200) {
            int k = junk.n - i < 200 ? junk.n - i : 200;
            uid_set(junk.u + i, k, set, sizeof set);
            if (w->move)
                rc = cmd(w, NULL, NULL, "UID MOVE %s %s", set, q);
            else if ((rc = cmd(w, NULL, NULL, "UID COPY %s %s", set, q)) == 1)
                rc = expunge(w, junk.u + i, k);
        }
        if (rc == 1) {
            int m = 0;
            for (int i = 0; i < hs.n; i++) {
                if (bsearch(&hs.h[i].uid, junk.u, (size_t) junk.n, sizeof *junk.u, by_uint))
                    free(hs.h[i].from);
                else
                    hs.h[m++] = hs.h[i];
            }
            hs.n = m;
            store_heads_write(&w->a, name, hs.h, hs.n, validity);
            note(w, N_FOLDER, fi, 0, NULL);
        }
    }
    free(junk.u);
    free(spam.u);
    free(fresh.u);
out:
    w->live = NULL;
    free(there.u);
    store_heads_free(hs.h, hs.n);
    return rc;
}

static int empty_trash(Worker *w);

static void push(int i, Job *j, int sync);

/* how often each mailbox looks for new mail; every worker wakes to wait anew */
void imap_sync_every(int minutes)
{
    int s = (minutes < 1 ? 1 : minutes) * 60;
    if (__atomic_exchange_n(&SYNC_EVERY_S, s, __ATOMIC_RELAXED) == s)
        return;
    for (int i = 0; i < MAIL_ACCOUNTS; i++)
        push(i, NULL, 0);
}

static int TRASH_EVERY;                     /* days; 0: the Trash is emptied only when asked */

void imap_trash_every(int days)
{
    TRASH_EVERY = days;
}

/* emptied by itself: once every TRASH_EVERY days (the first sync only starts counting) */
static void trash_by_itself(Worker *w)
{
    int days = TRASH_EVERY;
    if (days <= 0 || !w->c)
        return;
    char d[700], p[800];
    store_dir(&w->a, d, sizeof d);
    snprintf(p, sizeof p, "%s/trash-emptied", d);
    struct stat st;
    time_t now = time(NULL);
    if (stat(p, &st) != 0) {                /* the first time: from now on */
        FILE *f = fopen(p, "w");
        if (f)
            fclose(f);
        return;
    }
    if (now - st.st_mtime < (time_t) days * 86400)
        return;
    if (empty_trash(w) == 1) {
        FILE *f = fopen(p, "w");            /* its time: now */
        if (f)
            fclose(f);
        note(w, N_STATUS, -1, 0, _("%s: the Trash emptied (every %d days)."), w->a.name, days);
    }
}

static void sync_all(Worker *w)
{
    if (!connect_(w)) {
        note(w, N_ERROR, -1, 0, "%s: %s", w->a.name, w->err);
        return;
    }
    int rc = list_folders(w);
    for (int i = 0; rc != -1 && i < w->nf && !w->stop; i++) {
        rc = sync_folder(w, i);
        run_jobs(w);
        if (!w->c)
            rc = -1;
    }
    if (rc == -1) {
        note(w, N_ERROR, -1, 0, _("%s: the connection broke off (%s)"), w->a.name, *w->err ? w->err : "network");
        disconnect(w);
    } else {
        note(w, N_STATUS, -1, 0, NULL);
        trash_by_itself(w);
    }
}

/* ---- jobs ---- */
typedef struct {
    char *raw;
    size_t n;
} Body;

static void on_body(Worker *w, Resp *r, Node *t, void *data)
{
    (void) w, (void) r;
    Body *b = data;
    if (!t || !is(t->next, "FETCH") || !t->next->next || t->next->next->kind != 'l')
        return;
    for (Node *k = t->next->next->kid; k && k->next; k = k->next->next)
        if (!strncasecmp(str(k), "BODY[", 5) && k->next->s && !b->raw) {
            b->raw = k->next->s;
            b->n = k->next->n;
            k->next->s = NULL;              /* ours now */
        }
}

static int heads_update(Worker *w, const char *folder, unsigned uid, int remove, unsigned set, unsigned clear);

char *imap_get(const Account *a, const char *pw, const char *folder, unsigned uid, unsigned validity, size_t *n, char *err,
               size_t en)
{
    Worker *w = calloc(1, sizeof *w);
    Body b = { 0 };
    if (!w) {
        snprintf(err, en, "out of memory");
        return NULL;
    }
    w->i = -1;                          /* as imap_check: for no mailbox, its notes are for nobody */
    w->a = *a;
    mail_copy(w->pw, sizeof w->pw, pw);
    if (!connect_(w)) {
        snprintf(err, en, "%s", *w->err ? w->err : "the server didn't answer");
    } else {
        if (select_(w, folder, 0) != 1 || (validity && w->validity && w->validity != validity))
            snprintf(err, en, "its folder has changed, slynxmail has to look for new mail first");
        else if (cmd(w, on_body, &b, "UID FETCH %u (BODY.PEEK[])", uid) != 1 || !b.raw)
            snprintf(err, en, "it isn't on the server any more");
        cmd(w, NULL, NULL, "LOGOUT");
        disconnect(w);
    }
    explicit_bzero(w->pw, sizeof w->pw);
    free(w->line);
    free(w);
    *n = b.n;
    return b.raw;
}

static int heads_update(Worker *w, const char *folder, unsigned uid, int remove, unsigned set, unsigned clear)
{
    Heads *live = w->live;
    if (live && !strcmp(w->live_folder, folder)) {     /* a sync holds this folder: in its copy too */
        int k = 0;
        for (int i = 0; i < live->n; i++) {
            if (live->h[i].uid == uid) {
                if (remove) {
                    free(live->h[i].from);
                    continue;
                }
                live->h[i].flags = (live->h[i].flags | set) & ~clear;
            }
            live->h[k++] = live->h[i];
        }
        live->n = k;
    }
    int n;
    unsigned v;
    Head *h = store_heads_read(&w->a, folder, &n, &v);
    int k = 0, hit = 0;
    for (int i = 0; i < n; i++) {
        if (h[i].uid == uid) {
            hit = 1;
            if (remove) {
                free(h[i].from);
                continue;
            }
            h[i].flags = (h[i].flags | set) & ~clear;
        }
        h[k++] = h[i];
    }
    if (hit)
        store_heads_write(&w->a, folder, h, k, v);
    store_heads_free(h, k);
    return hit;
}

static int in_set(const char *set, unsigned uid)     /* "3,7,12" */
{
    for (const char *s = set; *s;) {
        if ((unsigned) strtoul(s, NULL, 10) == uid)
            return 1;
        s += strcspn(s, ",");
        if (*s == ',')
            s++;
    }
    return 0;
}

/* a tag's key on these mails, or off them, in the sync's copy and the cache */
static void heads_kw(Worker *w, const char *folder, const char *set, const char *key, int on)
{
    char kw[1024];
    Heads *live = w->live;
    if (live && !strcmp(w->live_folder, folder))
        for (int i = 0; i < live->n; i++)
            if (in_set(set, live->h[i].uid)) {
                Head *x = &live->h[i];
                store_kw_with(x->kw, key, on, kw, sizeof kw);
                store_head_set(x, x->from, x->to, x->subject, x->msgid, kw, x->list);
            }
    int n;
    unsigned v;
    Head *h = store_heads_read(&w->a, folder, &n, &v);
    int hit = 0;
    for (int i = 0; i < n; i++)
        if (in_set(set, h[i].uid)) {
            hit = 1;
            store_kw_with(h[i].kw, key, on, kw, sizeof kw);
            store_head_set(&h[i], h[i].from, h[i].to, h[i].subject, h[i].msgid, kw, h[i].list);
        }
    if (hit)
        store_heads_write(&w->a, folder, h, n, v);
    store_heads_free(h, n);
}

/* the folder for a use (Sent, Archive): its index; none: made (CREATE), the list read again; -1 not */
static int folder_for(Worker *w, int use, const char *name)
{
    for (int i = 0; i < w->nf; i++)
        if (w->f[i].use == use)
            return i;
    char q[600];
    quote(name, q, sizeof q);
    if (cmd(w, NULL, NULL, "CREATE %s", q) == -1)   /* NO: it may be there by another use; the list says */
        return -1;
    if (list_folders(w) != 1)
        return -1;
    for (int i = 0; i < w->nf; i++)
        if (w->f[i].use == use || !strcmp(w->f[i].name, name))
            return i;
    return -1;
}

/* a mail into a folder, read (APPEND with a literal: the server says "+" before it takes it) */
static int append_(Worker *w, const char *folder, const char *raw, size_t n)
{
    char tag[16], q[1100], line[1300];
    quote(folder, q, sizeof q);
    snprintf(tag, sizeof tag, "a%04d", ++w->tag % 10000);
    snprintf(line, sizeof line, "%s APPEND %s (\\Seen) {%zu}\r\n", tag, q, n);
    if (!conn_puts(w->c, line))
        return -1;
    Resp r = { 0 };
    int rc = -1;
    size_t tl = strlen(tag);
    while (read_resp(w, &r)) {
        if (r.s[0] == '+') {
            if (!conn_write(w->c, raw, n) || !conn_puts(w->c, "\r\n"))
                break;
            continue;
        }
        if (!strncmp(r.s, tag, tl) && r.s[tl] == ' ') {
            rc = !strncasecmp(r.s + tl + 1, "OK", 2) ? 1 : 0;
            if (!rc)
                mail_copy(w->err, sizeof w->err, r.s + tl + 1);
            break;
        }
    }
    resp_free(&r);
    return rc;
}

/* the Trash emptied: every mail in it but the starred ones (never deleted by the way); 1 done or none */
static int empty_trash(Worker *w)
{
    int ti = -1;
    for (int i = 0; i < w->nf && ti < 0; i++)
        if (w->f[i].use == USE_TRASH)
            ti = i;
    if (ti < 0)
        return 1;                           /* no Trash: nothing to empty */
    int rc = select_(w, w->f[ti].name, 1);
    if (rc != 1)
        return rc;
    Uids u = { 0 };
    if (w->exists && (rc = cmd(w, on_search, &u, "UID SEARCH UNFLAGGED")) == 1 && u.n) {
        qsort(u.u, (size_t) u.n, sizeof *u.u, by_uint);
        rc = expunge(w, u.u, u.n);
    }
    free(u.u);
    if (rc == 1)
        rc = sync_folder(w, ti);            /* the cache and the list: empty now */
    return rc;
}

static int job(Worker *w, Job *j)
{
    int rc;
    if (!connect_(w))
        return 0;
    if (j->validity) {                      /* the folder was made anew there: uid is another mail now */
        if ((rc = select_(w, j->folder, j->kind != J_FETCH)) != 1)
            return rc;
        if (w->validity && w->validity != j->validity) {
            for (int k = 0; k < w->nf; k++)
                if (!strcmp(w->f[k].name, j->folder))
                    return sync_folder(w, k);       /* the list as it is now; nothing is touched */
            return 1;
        }
    }
    switch (j->kind) {
    case J_FETCH: {
        if ((rc = select_(w, j->folder, 0)) != 1)
            return rc;
        Body b = { 0 };
        rc = cmd(w, on_body, &b, "UID FETCH %u (BODY.PEEK[])", j->uid);
        if (rc == 1 && b.raw) {
            store_mail_write(&w->a, j->folder, j->uid, b.raw, b.n);
            note(w, N_MAIL, j->fi, j->uid, NULL);
        } else if (rc == 1) {
            note(w, N_GONE, j->fi, j->uid, NULL);  /* not there any more */
        }
        free(b.raw);
        return rc;
    }
    case J_DELETE:
        if ((rc = select_(w, j->folder, 1)) != 1)
            return rc;
        if ((rc = expunge(w, &j->uid, 1)) == 1) {
            heads_update(w, j->folder, j->uid, 1, 0, 0);
            store_mail_remove(&w->a, j->folder, j->uid);
            note(w, N_GONE, j->fi, j->uid, NULL);
        }
        return rc;
    case J_SEEN:
        if ((rc = select_(w, j->folder, 1)) != 1)
            return rc;
        rc = cmd(w, NULL, NULL, "UID STORE %u %cFLAGS.SILENT (\\Seen)", j->uid, j->on ? '+' : '-');
        if (rc == 1)
            heads_update(w, j->folder, j->uid, 0, j->on ? F_SEEN : 0, j->on ? 0 : F_SEEN);
        return rc;
    case J_EMPTY_TRASH:
        return empty_trash(w);
    case J_TAG: {                           /* a tag's IMAP keyword off mails (0.3.0 wrote them; nothing is written now) */
        if ((rc = select_(w, j->folder, 1)) != 1)
            return rc;
        rc = cmd(w, NULL, NULL, "UID STORE %s -FLAGS.SILENT (%s)", j->uids, j->data);   /* only ever off */
        if (rc == 1) {
            heads_kw(w, j->folder, j->uids, j->data, 0);
            note(w, N_FOLDER, j->fi, 0, NULL);
        } else if (rc == -1) {              /* NO: this server keeps no keywords, so none of ours are there */
            rc = 1;
        }
        return rc;
    }
    case J_FLAGGED:                         /* the star: important */
        if ((rc = select_(w, j->folder, 1)) != 1)
            return rc;
        rc = cmd(w, NULL, NULL, "UID STORE %u %cFLAGS.SILENT (\\Flagged)", j->uid, j->on ? '+' : '-');
        if (rc == 1)
            heads_update(w, j->folder, j->uid, 0, j->on ? F_FLAGGED : 0, j->on ? 0 : F_FLAGGED);
        return rc;
    case J_ANSWERED:
        if ((rc = select_(w, j->folder, 1)) != 1)
            return rc;
        rc = cmd(w, NULL, NULL, "UID STORE %u +FLAGS.SILENT (\\Answered)", j->uid);
        if (rc == 1)
            heads_update(w, j->folder, j->uid, 0, F_ANSWERED, 0);
        return rc;
    case J_APPEND_SENT: {
        int fi = folder_for(w, USE_SENT, "Sent");
        if (fi < 0)
            return w->c ? 0 : -1;
        if ((rc = append_(w, w->f[fi].name, j->data, j->n)) == 1)
            rc = sync_folder(w, fi);        /* it shows in the list at once */
        return rc;
    }
    case J_ARCHIVE:
    case J_BACK:
    case J_TRASH: {                         /* into the archive, or the trash (Trash it: random_guy), or
                                             * out of the trash, back where it was (else the inbox) */
        int trash = j->kind == J_TRASH, ai = -1;
        if (j->kind == J_BACK) {
            for (int k = 0; k < w->nf && ai < 0 && j->data; k++)
                if (!strcmp(w->f[k].name, j->data) && w->f[k].use != USE_TRASH)
                    ai = k;
            if (ai < 0)                     /* that folder is gone (or never known): the inbox */
                ai = folder_for(w, USE_INBOX, "INBOX");
        } else {
            ai = trash ? folder_for(w, USE_TRASH, "Trash") : folder_for(w, USE_ARCHIVE, "Archive");
        }
        if (ai < 0)
            return w->c ? 0 : -1;
        if (!strcmp(w->f[ai].name, j->folder)) {
            if (!trash)
                return 1;                   /* there already */
            if ((rc = select_(w, j->folder, 1)) != 1)   /* in the trash already: gone for good */
                return rc;
            if ((rc = expunge(w, &j->uid, 1)) == 1) {
                heads_update(w, j->folder, j->uid, 1, 0, 0);
                store_mail_remove(&w->a, j->folder, j->uid);
                note(w, N_GONE, j->fi, j->uid, NULL);
            }
            return rc;
        }
        if ((rc = select_(w, j->folder, 1)) != 1)
            return rc;
        char q[1100];
        quote(w->f[ai].name, q, sizeof q);
        if (w->move)
            rc = cmd(w, NULL, NULL, "UID MOVE %u %s", j->uid, q);
        else if ((rc = cmd(w, NULL, NULL, "UID COPY %u %s", j->uid, q)) == 1)
            rc = expunge(w, &j->uid, 1);
        if (rc != 1)
            return rc;
        heads_update(w, j->folder, j->uid, 1, 0, 0);
        store_mail_remove(&w->a, j->folder, j->uid);
        note(w, N_GONE, j->fi, j->uid, NULL);
        pthread_mutex_lock(&w->lock);       /* more to move right after: the folder read once, at the end */
        int more = w->head && w->head->kind == j->kind
                   && (j->kind != J_BACK || (w->head->data && j->data && !strcmp(w->head->data, j->data)));
        pthread_mutex_unlock(&w->lock);
        return more ? 1 : sync_folder(w, ai);
    }
    }
    return 1;
}

static void run_jobs(Worker *w)
{
    for (;;) {
        pthread_mutex_lock(&w->lock);
        Job *j = w->head;
        if (j) {
            w->head = j->next;
            if (!w->head)
                w->tail = NULL;
        }
        if (j && j->kind != J_FETCH)
            w->doing++;                     /* (a sync inside a job looks for jobs too) */
        pthread_mutex_unlock(&w->lock);
        if (!j || w->stop) {
            job_free(j);
            return;
        }
        int rc = job(w, j);
        if (rc == -1) {                     /* broken: once more on a new connection */
            disconnect(w);
            rc = job(w, j);
        }
        if (rc != 1)
            note(w, N_ERROR, j->fi, j->uid, "%s: %s", w->a.name, *w->err ? w->err : _("no connection"));
        if (j->kind != J_FETCH) {
            pthread_mutex_lock(&w->lock);
            w->doing--;
            pthread_mutex_unlock(&w->lock);
        }
        job_free(j);
    }
}

static void *thread(void *arg)
{
    Worker *w = arg;
    time_t last = 0;                    /* the last sync; the next one an interval on (as set now) */
    while (!w->stop) {
        run_jobs(w);
        if (w->stop)
            break;
        time_t next = last + __atomic_load_n(&SYNC_EVERY_S, __ATOMIC_RELAXED);
        int sync_now = w->want_sync || (!w->auth_failed && time(NULL) >= next);
        if (sync_now) {
            w->want_sync = 0;
            w->auth_failed = 0;
            sync_all(w);
            last = time(NULL);
            continue;
        }
        pthread_mutex_lock(&w->lock);
        if (!w->head && !w->want_sync && !w->stop) {
            struct timespec ts;
            clock_gettime(CLOCK_REALTIME, &ts);
            ts.tv_sec += next > time(NULL) ? next - time(NULL) : 1;
            pthread_cond_timedwait(&w->cond, &w->lock, &ts);
        }
        pthread_mutex_unlock(&w->lock);
    }
    if (w->c) {
        cmd(w, NULL, NULL, "LOGOUT");
        disconnect(w);
    }
    explicit_bzero(w->pw, sizeof w->pw);
    for (Job *j = w->head; j;) {
        Job *nx = j->next;
        job_free(j);
        j = nx;
    }
    free(w->line);
    pthread_mutex_destroy(&w->lock);
    pthread_cond_destroy(&w->cond);
    free(w);
    return NULL;
}

unsigned imap_worker(int i, const Account *a, const char *password)
{
    if (i < 0 || i >= MAIL_ACCOUNTS)
        return 0;
    imap_stop(i);
    Worker *w = calloc(1, sizeof *w);
    if (!w)
        return 0;
    w->i = i;
    w->a = *a;
    mail_copy(w->pw, sizeof w->pw, password);
    w->nf = store_folders_read(a, w->f, MAIL_FOLDERS);
    pthread_mutex_init(&w->lock, NULL);
    pthread_cond_init(&w->cond, NULL);
    pthread_mutex_lock(&W_LOCK);
    w->gen = ++GEN;
    pthread_t th;
    if (pthread_create(&th, NULL, thread, w) != 0) {
        pthread_mutex_unlock(&W_LOCK);
        explicit_bzero(w->pw, sizeof w->pw);
        free(w);
        return 0;
    }
    pthread_detach(th);
    W[i] = w;
    unsigned g = w->gen;
    pthread_mutex_unlock(&W_LOCK);
    return g;
}

/* it finishes what it's at (a network wait, at most a minute and a half) and goes; its notes don't count */
void imap_stop(int i)
{
    pthread_mutex_lock(&W_LOCK);
    Worker *w = i >= 0 && i < MAIL_ACCOUNTS ? W[i] : NULL;
    if (w) {
        W[i] = NULL;
        pthread_mutex_lock(&w->lock);
        w->stop = 1;
        pthread_cond_signal(&w->cond);
        pthread_mutex_unlock(&w->lock);
    }
    pthread_mutex_unlock(&W_LOCK);
}

static void push(int i, Job *j, int sync)
{
    pthread_mutex_lock(&W_LOCK);
    Worker *w = i >= 0 && i < MAIL_ACCOUNTS ? W[i] : NULL;
    if (w) {
        pthread_mutex_lock(&w->lock);
        if (j) {
            if (w->tail)
                w->tail->next = j;
            else
                w->head = j;
            w->tail = j;
            j = NULL;
        }
        if (sync)
            w->want_sync = 1;
        pthread_cond_signal(&w->cond);
        pthread_mutex_unlock(&w->lock);
    }
    pthread_mutex_unlock(&W_LOCK);
    job_free(j);
}

int imap_busy(void)
{
    int n = 0;
    pthread_mutex_lock(&W_LOCK);
    for (int i = 0; i < MAIL_ACCOUNTS; i++) {
        Worker *w = W[i];
        if (!w)
            continue;
        pthread_mutex_lock(&w->lock);
        n += w->doing;
        for (Job *j = w->head; j; j = j->next)
            n += j->kind != J_FETCH;
        pthread_mutex_unlock(&w->lock);
    }
    pthread_mutex_unlock(&W_LOCK);
    return n;
}

void imap_sync(int i)
{
    push(i, NULL, 1);
}

static Job *new_job(int kind, const char *folder, int fi, unsigned uid, unsigned validity, int on)
{
    Job *j = calloc(1, sizeof *j);
    if (j) {
        j->kind = kind, j->fi = fi, j->uid = uid, j->validity = validity, j->on = on;
        mail_copy(j->folder, sizeof j->folder, folder);
    }
    return j;
}

void imap_fetch(int i, const char *folder, int fi, unsigned uid, unsigned validity)
{
    push(i, new_job(J_FETCH, folder, fi, uid, validity, 0), 0);
}

void imap_delete(int i, const char *folder, int fi, unsigned uid, unsigned validity)
{
    push(i, new_job(J_DELETE, folder, fi, uid, validity, 0), 0);
}

void imap_trash(int i, const char *folder, int fi, unsigned uid, unsigned validity)
{
    push(i, new_job(J_TRASH, folder, fi, uid, validity, 0), 0);
}

void imap_seen(int i, const char *folder, unsigned uid, unsigned validity, int on)
{
    push(i, new_job(J_SEEN, folder, -1, uid, validity, on), 0);
}

void imap_empty_trash(int i)
{
    push(i, new_job(J_EMPTY_TRASH, "", -1, 0, 0, 0), 0);
}

void imap_flagged(int i, const char *folder, unsigned uid, unsigned validity, int on)
{
    push(i, new_job(J_FLAGGED, folder, -1, uid, validity, on), 0);
}

void imap_tag(int i, const char *folder, int fi, unsigned validity, const unsigned *uids, int n, const char *key, int on)
{
    for (int at = 0; at < n;) {             /* a few hundred a command */
        size_t cap = 0, len = 0;
        char *set = NULL;
        int k = 0;
        for (; at < n && k < 400; at++, k++) {
            if (len + 16 >= cap) {
                char *m = realloc(set, cap = cap ? cap * 2 : 1024);
                if (!m) {
                    free(set);
                    return;
                }
                set = m;
            }
            len += (size_t) snprintf(set + len, cap - len, "%s%u", k ? "," : "", uids[at]);
        }
        Job *j = new_job(J_TAG, folder, fi, 0, validity, on);
        if (!j || !(j->data = strdup(key))) {
            job_free(j);
            free(set);
            return;
        }
        j->uids = set;
        push(i, j, 0);
    }
}

void imap_answered(int i, const char *folder, unsigned uid)
{
    push(i, new_job(J_ANSWERED, folder, -1, uid, 0, 0), 0);
}

void imap_append_sent(int i, const char *raw, size_t n)
{
    Job *j = new_job(J_APPEND_SENT, "", -1, 0, 0, 0);
    if (j && (j->data = malloc(n + 1))) {
        memcpy(j->data, raw, n);
        j->n = n;
        push(i, j, 0);
    } else {
        job_free(j);
    }
}

void imap_archive(int i, const char *folder, int fi, unsigned uid, unsigned validity)
{
    push(i, new_job(J_ARCHIVE, folder, fi, uid, validity, 0), 0);
}

void imap_back(int i, const char *folder, int fi, unsigned uid, unsigned validity, const char *to)
{
    Job *j = new_job(J_BACK, folder, fi, uid, validity, 0);
    if (j && to && *to)
        j->data = strdup(to);
    push(i, j, 0);
}
