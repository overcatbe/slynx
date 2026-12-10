/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* SMTP (RFC 5321) for slynxmail (apps/mail): a mail handed to your mailbox's server, in a thread of
 * its own (sending never holds up the window). TLS from the start (465) or STARTTLS (587), then
 * AUTH PLAIN (else LOGIN), MAIL FROM, a RCPT TO per receiver (To, Cc), DATA with the lines that start
 * with a dot doubled; what the server says when it refuses comes back word for word. */
#define _GNU_SOURCE
#include "mail.h"
#include "slynx.h"
#include <ctype.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <openssl/evp.h>

typedef struct {
    Conn *c;
    char *line;
    size_t cap;
    char last[300];                 /* the server's last answer, for an error */
    int auth_plain, auth_login, starttls;
} Smtp;

/* an answer (its lines: 250-… 250 …): its code, 0 the connection's gone */
static int reply(Smtp *s)
{
    int code = 0;
    for (;;) {
        int n = conn_line(s->c, &s->line, &s->cap);
        if (n < 4)
            return 0;
        code = atoi(s->line);
        mail_copy(s->last, sizeof s->last, s->line);
        char up[512];
        mail_copy(up, sizeof up, s->line + 4);
        for (char *p = up; *p; p++)
            *p = (char) toupper((unsigned char) *p);
        if (!strncmp(up, "AUTH", 4) && (up[4] == ' ' || up[4] == '=')) {
            s->auth_plain |= strstr(up, " PLAIN") != NULL || strstr(up, "=PLAIN") != NULL;
            s->auth_login |= strstr(up, " LOGIN") != NULL || strstr(up, "=LOGIN") != NULL;
        }
        if (!strcmp(up, "STARTTLS"))
            s->starttls = 1;
        if (s->line[3] != '-')
            return code;
    }
}

static int say(Smtp *s, const char *fmt, const char *arg)
{
    char l[1200];
    snprintf(l, sizeof l, fmt, arg);
    return conn_puts(s->c, l) ? reply(s) : 0;
}

static void b64(const char *in, size_t n, char *out)      /* out: 4 * (n + 2) / 3 + 1 */
{
    EVP_EncodeBlock((unsigned char *) out, (const unsigned char *) in, (int) n);
}

static int hello(Smtp *s, const char *domain)
{
    s->auth_plain = s->auth_login = s->starttls = 0;
    return say(s, "EHLO %s\r\n", domain) == 250;
}

int smtp_send(const Account *a, const char *pw, const char *from, char *const *rcpt, int nr, const char *raw,
              size_t rn, char *err, size_t en)
{
    Smtp s = { 0 };
    char e[300] = "", domain[256];
    const char *at = strrchr(from, '@');
    mail_copy(domain, sizeof domain, at && at[1] ? at + 1 : "localhost");
    int ok = 0;
    s.c = conn_open(a->smtp_host, a->smtp_port, a->smtp_sec, e, sizeof e);
    if (!s.c) {
        snprintf(err, en, "%s", e);
        return 0;
    }
    if (reply(&s) != 220 || !hello(&s, domain))
        goto refused;
    if (a->smtp_sec == SEC_STARTTLS) {
        if (!s.starttls || say(&s, "%sSTARTTLS\r\n", "") != 220 || !conn_starttls(s.c, a->smtp_host, e, sizeof e)) {
            snprintf(err, en, "%s: %s", a->smtp_host, *e ? e : "no STARTTLS");
            goto out;
        }
        if (!hello(&s, domain))
            goto refused;
    }
    const char *user = *a->smtp_user ? a->smtp_user : a->imap_user;
    size_t ul = strlen(user), pl = strlen(pw);
    char *buf = malloc(ul + pl + 2), *enc = malloc(4 * (ul + pl + 4) / 3 + 8);
    int authed = 0;
    if (buf && enc) {
        if (s.auth_plain || !s.auth_login) {    /* PLAIN: no one to act for, the user, the password */
            buf[0] = 0;
            memcpy(buf + 1, user, ul);
            buf[1 + ul] = 0;
            memcpy(buf + 2 + ul, pw, pl);
            b64(buf, ul + pl + 2, enc);
            authed = say(&s, "AUTH PLAIN %s\r\n", enc) == 235;
        } else if (say(&s, "%sAUTH LOGIN\r\n", "") == 334) {
            b64(user, ul, enc);
            if (say(&s, "%s\r\n", enc) == 334) {
                b64(pw, pl, enc);
                authed = say(&s, "%s\r\n", enc) == 235;
            }
        }
        explicit_bzero(buf, ul + pl + 2);
        explicit_bzero(enc, 4 * (ul + pl + 4) / 3 + 8);
    }
    free(buf);
    free(enc);
    if (!authed) {
        snprintf(err, en, _("%s refused the login: %s"), a->smtp_host, s.last);
        goto out;
    }
    if (!raw) {                         /* Check connection: logged in is all it asks */
        ok = 1;
        say(&s, "%sQUIT\r\n", "");
        goto out;
    }
    char addr[400];
    snprintf(addr, sizeof addr, "<%.380s>", from);
    if (say(&s, "MAIL FROM:%s\r\n", addr) != 250)
        goto refused;
    for (int i = 0; i < nr; i++) {
        snprintf(addr, sizeof addr, "<%.380s>", rcpt[i]);
        int c = say(&s, "RCPT TO:%s\r\n", addr);
        if (c != 250 && c != 251) {
            snprintf(err, en, _("%s: not taken (%s)"), rcpt[i], s.last);
            goto out;
        }
    }
    if (say(&s, "%sDATA\r\n", "") != 354)
        goto refused;
    /* the mail, a line that starts with a dot gets a second one (it would end the mail) */
    int sent = 1;
    for (size_t i = 0; sent && i < rn;) {
        const char *nl = memchr(raw + i, '\n', rn - i);
        size_t ll = nl ? (size_t) (nl - (raw + i)) + 1 : rn - i;
        if (raw[i] == '.')
            sent = conn_write(s.c, ".", 1);
        sent = sent && conn_write(s.c, raw + i, ll);
        i += ll;
    }
    if (!sent || !conn_puts(s.c, rn && raw[rn - 1] == '\n' ? ".\r\n" : "\r\n.\r\n") || reply(&s) != 250)
        goto refused;
    ok = 1;
    say(&s, "%sQUIT\r\n", "");
    goto out;
refused:
    snprintf(err, en, "%s: %s", a->smtp_host, *s.last ? s.last : "no answer");
out:
    conn_close(s.c);
    free(s.line);
    return ok;
}

/* ---- in a thread: the window learns through the pipe (N_SENT, uid = which window) ---- */
typedef struct {
    Account a;
    char pw[512];
    char from[300];
    char **rcpt;
    int nr;
    char *raw;
    size_t rn;
    int acct;
    unsigned id;
    int fd;
} Job;

static void *thread(void *arg)
{
    Job *j = arg;
    char err[300] = "";
    int ok = smtp_send(&j->a, j->pw, j->from, j->rcpt, j->nr, j->raw, j->rn, err, sizeof err);
    explicit_bzero(j->pw, sizeof j->pw);
    Note n = { ok ? N_SENT : N_SENDFAIL, j->acct, -1, j->id, 0, "" };
    mail_copy(n.text, sizeof n.text, err);
    (void) !write(j->fd, &n, sizeof n);
    for (int i = 0; i < j->nr; i++)
        free(j->rcpt[i]);
    free(j->rcpt);
    free(j->raw);
    free(j);
    return NULL;
}

int smtp_send_async(int fd, int acct, unsigned id, const Account *a, const char *pw, const char *from,
                    char *const *rcpt, int nr, const char *raw, size_t rn)
{
    Job *j = calloc(1, sizeof *j);
    if (!j)
        return 0;
    j->a = *a;
    mail_copy(j->pw, sizeof j->pw, pw);
    mail_copy(j->from, sizeof j->from, from);
    j->rcpt = calloc((size_t) nr + 1, sizeof *j->rcpt);
    j->raw = malloc(rn + 1);
    if (!j->rcpt || !j->raw) {
        free(j->rcpt);
        free(j->raw);
        free(j);
        return 0;
    }
    for (int i = 0; i < nr; i++)
        j->rcpt[i] = strdup(rcpt[i]);
    j->nr = nr;
    memcpy(j->raw, raw, rn);
    j->rn = rn;
    j->acct = acct, j->id = id, j->fd = fd;
    pthread_t th;
    if (pthread_create(&th, NULL, thread, j)) {
        explicit_bzero(j->pw, sizeof j->pw);
        for (int i = 0; i < nr; i++)
            free(j->rcpt[i]);
        free(j->rcpt);
        free(j->raw);
        free(j);
        return 0;
    }
    pthread_detach(th);
    return 1;
}
