/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A connection to a mail server (apps/mail): TLS through OpenSSL with the system's certificates
 * and the server's name checked; STARTTLS after a plain start; plain only to this computer.
 * Blocking, with time limits (it runs in a mailbox's own thread, never in the window's). */
#define _GNU_SOURCE
#include "mail.h"
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <openssl/err.h>
#include <openssl/ssl.h>
#include <openssl/x509v3.h>

#define CONNECT_S 20                /* to reach it */
#define TALK_S 90                   /* for each answer (a big folder's list takes a while) */

struct Conn {
    int fd;
    SSL_CTX *ctx;
    SSL *ssl;
    char buf[16384];
    size_t at, len;
};

int net_local(const char *host)
{
    return !strcasecmp(host, "localhost") || !strncmp(host, "127.", 4) || !strcmp(host, "::1");
}

static int dial(const char *host, int port, char *err, size_t en)
{
    struct addrinfo hints = { 0 }, *res = NULL;
    hints.ai_socktype = SOCK_STREAM;
    char ps[16];
    snprintf(ps, sizeof ps, "%d", port);
    int rc = getaddrinfo(host, ps, &hints, &res);
    if (rc) {
        snprintf(err, en, "%s: %s", host, gai_strerror(rc));
        return -1;
    }
    int fd = -1;
    for (struct addrinfo *r = res; r; r = r->ai_next) {
        fd = socket(r->ai_family, r->ai_socktype | SOCK_CLOEXEC, r->ai_protocol);
        if (fd < 0)
            continue;
        int fl = fcntl(fd, F_GETFL);
        fcntl(fd, F_SETFL, fl | O_NONBLOCK);
        if (connect(fd, r->ai_addr, r->ai_addrlen) == 0 || errno == EINPROGRESS) {
            struct pollfd p = { fd, POLLOUT, 0 };
            int soerr = 0;
            socklen_t sl = sizeof soerr;
            if (poll(&p, 1, CONNECT_S * 1000) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &sl) == 0 && !soerr) {
                fcntl(fd, F_SETFL, fl);
                struct timeval tv = { TALK_S, 0 };
                setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
                setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
                break;
            }
            snprintf(err, en, "%s:%d: %s", host, port, soerr ? strerror(soerr) : "no answer");
        } else {
            snprintf(err, en, "%s:%d: %s", host, port, strerror(errno));
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int tls_on(Conn *c, const char *host, char *err, size_t en)
{
    c->ctx = SSL_CTX_new(TLS_client_method());
    if (!c->ctx)
        goto bad;
    SSL_CTX_set_min_proto_version(c->ctx, TLS1_2_VERSION);
    SSL_CTX_set_default_verify_paths(c->ctx);
    SSL_CTX_set_verify(c->ctx, SSL_VERIFY_PEER, NULL);
    c->ssl = SSL_new(c->ctx);
    if (!c->ssl)
        goto bad;
    SSL_set_tlsext_host_name(c->ssl, host);
    SSL_set1_host(c->ssl, host);            /* the certificate must name this server */
    SSL_set_fd(c->ssl, c->fd);
    if (SSL_connect(c->ssl) != 1) {
        long v = SSL_get_verify_result(c->ssl);
        if (v != X509_V_OK)
            snprintf(err, en, "%s: the certificate: %s", host, X509_verify_cert_error_string(v));
        else
            snprintf(err, en, "%s: TLS: %s", host, ERR_reason_error_string(ERR_get_error()) ?: "failed");
        return 0;
    }
    return 1;
bad:
    snprintf(err, en, "TLS: %s", ERR_reason_error_string(ERR_get_error()) ?: "failed");
    return 0;
}

Conn *conn_open(const char *host, int port, int sec, char *err, size_t en)
{
    *err = 0;
    if (sec == SEC_NONE && !net_local(host)) {      /* your password never goes out in plain text */
        snprintf(err, en, "%s: no encryption, only allowed to this computer", host);
        return NULL;
    }
    Conn *c = calloc(1, sizeof *c);
    if (!c)
        return NULL;
    c->fd = dial(host, port, err, en);
    if (c->fd < 0) {
        free(c);
        return NULL;
    }
    if (sec == SEC_TLS && !tls_on(c, host, err, en)) {
        conn_close(c);
        return NULL;
    }
    return c;
}

int conn_starttls(Conn *c, const char *host, char *err, size_t en)
{
    c->at = c->len = 0;                     /* nothing read before may count (RFC 3207's warning) */
    return tls_on(c, host, err, en);
}

int conn_write(Conn *c, const char *s, size_t n)
{
    while (n) {
        ssize_t w = c->ssl ? SSL_write(c->ssl, s, (int) n) : write(c->fd, s, n);
        if (w <= 0) {
            if (!c->ssl && w < 0 && errno == EINTR)
                continue;
            return 0;
        }
        s += w;
        n -= (size_t) w;
    }
    return 1;
}

int conn_puts(Conn *c, const char *s)
{
    return conn_write(c, s, strlen(s));
}

static int fill(Conn *c)
{
    if (c->at < c->len)
        return 1;
    c->at = 0;
    for (;;) {
        ssize_t r = c->ssl ? SSL_read(c->ssl, c->buf, sizeof c->buf) : read(c->fd, c->buf, sizeof c->buf);
        if (r > 0) {
            c->len = (size_t) r;
            return 1;
        }
        if (!c->ssl && r < 0 && errno == EINTR)
            continue;
        c->len = 0;
        return 0;
    }
}

/* the longest real lines are lists of all a folder's mails, about 8 bytes for each; mails themselves aren't lines */
#define LINE_MAX_BYTES ((size_t) 16 << 20)

int conn_line(Conn *c, char **line, size_t *cap)
{
    size_t n = 0;
    for (;;) {
        if (!fill(c))
            return -1;
        char *nl = memchr(c->buf + c->at, '\n', c->len - c->at);
        size_t take = nl ? (size_t) (nl - (c->buf + c->at)) + 1 : c->len - c->at;
        if (n + take > LINE_MAX_BYTES)
            return -1;                  /* no server's line is that long: it would fill the memory */
        if (n + take + 1 > *cap) {
            size_t nc = *cap ? *cap : 1024;
            while (nc < n + take + 1)
                nc *= 2;
            char *p = realloc(*line, nc);
            if (!p)
                return -1;
            *line = p;
            *cap = nc;
        }
        memcpy(*line + n, c->buf + c->at, take);
        n += take;
        c->at += take;
        if (nl)
            break;
    }
    while (n && ((*line)[n - 1] == '\n' || (*line)[n - 1] == '\r'))
        n--;
    (*line)[n] = 0;
    return (int) n;
}

int conn_read(Conn *c, char *out, size_t n)
{
    while (n) {
        if (!fill(c))
            return 0;
        size_t take = c->len - c->at < n ? c->len - c->at : n;
        memcpy(out, c->buf + c->at, take);
        out += take;
        n -= take;
        c->at += take;
    }
    return 1;
}

void conn_close(Conn *c)
{
    if (!c)
        return;
    if (c->ssl) {
        SSL_shutdown(c->ssl);
        SSL_free(c->ssl);
    }
    if (c->ctx)
        SSL_CTX_free(c->ctx);
    if (c->fd >= 0)
        close(c->fd);
    free(c);
}
