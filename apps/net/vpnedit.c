/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A saved OpenVPN config on its way to the user's editor and back. Certificates and keys don't go along:
 * what's inside <ca> … </ca>, <key> … </key> and the like is VPN_KEPT, and is put back from the saved one. */
#define _GNU_SOURCE
#include "netd.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* "<ca>" as "ca"; a <connection>'s lines are lines like the others. 0: no such line */
static int tag_of(const char *l, size_t n, char tag[32])
{
    while (n && (*l == ' ' || *l == '\t'))
        l++, n--;
    const char *e = n > 2 && *l == '<' && l[1] != '/' ? memchr(l, '>', n) : NULL;
    if (!e || e - l - 1 >= 32)
        return 0;
    snprintf(tag, 32, "%.*s", (int) (e - l - 1), l + 1);
    return strcmp(tag, "connection") != 0;
}

/* where what's inside <tag> begins, *n long (its last line's end included); NULL: it isn't there. *after: behind </tag> */
static const char *inside(const char *text, const char *tag, size_t *n, const char **after)
{
    char is[32], end[40];
    snprintf(end, sizeof end, "</%s>", tag);
    for (const char *l = text; l && *l;) {
        const char *e = strchrnul(l, '\n'), *next = *e ? e + 1 : e;
        if (tag_of(l, (size_t) (e - l), is) && !strcmp(is, tag)) {
            for (const char *m = next; *m;) {
                const char *me = strchrnul(m, '\n');
                const char *w = m + strspn(m, " \t");
                if (!strncmp(w, end, strlen(end))) {
                    *n = (size_t) (m - next);
                    if (after)
                        *after = *me ? me + 1 : me;
                    return next;
                }
                m = *me ? me + 1 : me;
            }
            return NULL;
        }
        l = next;
    }
    return NULL;
}

char *vpn_part(const char *text, const char *tag)
{
    size_t n;
    const char *p = inside(text, tag, &n, NULL);
    return p ? strndup(p, n) : NULL;
}

/* every part through `part`: what it writes instead of what's inside. 0 from it: stop */
static char *each_part(const char *text, int (*part)(FILE *f, const char *tag, const char *in, size_t n, void *data), void *data)
{
    char *out = NULL, tag[32];
    size_t n = 0, k;
    int ok = 1;
    FILE *f = open_memstream(&out, &n);
    for (const char *l = text; f && ok && *l;) {
        const char *e = strchrnul(l, '\n'), *next = *e ? e + 1 : e, *after, *in;
        if (tag_of(l, (size_t) (e - l), tag)) {
            if (!(in = inside(l, tag, &k, &after))) {       /* no end: nothing is put into such a text */
                ok = 0;
                break;
            }
            fprintf(f, "<%s>\n", tag);
            ok = part(f, tag, in, k, data);
            fprintf(f, "</%s>\n", tag);
            l = after;
            continue;
        }
        fprintf(f, "%.*s\n", (int) (e - l), l);
        l = next;
    }
    if (f)
        fclose(f);
    if (!ok && out) {
        explicit_bzero(out, n);
        free(out);
        out = NULL;
    }
    return out;
}

static int blank(FILE *f, const char *tag, const char *in, size_t n, void *data)
{
    (void) tag, (void) in, (void) n, (void) data;
    fputs(VPN_KEPT "\n", f);
    return 1;
}

char *vpn_blank(const char *text)
{
    return each_part(text, blank, NULL);
}

typedef struct { const char *was; char *why; size_t wn; } Back;

static int back_in(FILE *f, const char *tag, const char *in, size_t n, void *data)
{
    Back *b = data;
    char *said = strndup(in, n), *t = said;
    if (!said)
        return 0;
    t += strspn(t, " \t\r\n");
    size_t l = strlen(t);
    while (l && strchr(" \t\r\n", t[l - 1]))
        t[--l] = 0;
    int kept = !strcmp(t, VPN_KEPT), ok = 1;
    explicit_bzero(said, strlen(said));
    free(said);
    if (kept && !(in = inside(b->was, tag, &n, NULL))) {
        snprintf(b->why, b->wn, "<%s>: there is none saved, its file has to be chosen", tag);
        ok = 0;
    }
    if (ok)
        fwrite(in, 1, n, f);
    return ok;
}

/* text: from ovpn_clean(), each part closed and its lines ended by \n alone. login: it wants one, which the cleaned text doesn't say */
char *vpn_unblank(const char *text, const char *was, int login, char *why, size_t wn)
{
    Back b = { was, why, wn };
    *why = 0;
    char *out = each_part(text, back_in, &b), *full = NULL;
    if (out && asprintf(&full, "%s%s", out, login ? "auth-user-pass\n" : "") < 0)
        full = NULL;
    if (out)
        explicit_bzero(out, strlen(out));
    free(out);
    return full;
}

/* the certificates in it and nothing else, whatever got in there; NULL: none */
char *vpn_certs(const char *part)
{
    static const char B[] = "-----BEGIN CERTIFICATE-----\n", E[] = "-----END CERTIFICATE-----";
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    for (const char *p = part, *e; f && (p = strstr(p, B)); p = e) {
        const char *in = p + sizeof B - 1;
        e = strstr(in, E);
        if (!e)
            break;
        if (strspn(in, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/=\n") == (size_t) (e - in))
            fprintf(f, "%.*s%s\n", (int) (e - p), p, E);
        e += sizeof E - 1;
    }
    if (f)
        fclose(f);
    if (out && !*out) {
        free(out);
        out = NULL;
    }
    return out;
}

/* the lines "word …" outside of the parts, one after another: *at goes on. 1: one, its rest in out */
int vpn_line(const char *text, const char **at, const char *word, char *out, size_t n)
{
    char tag[32];
    size_t k, wl = strlen(word);
    for (const char *l = *at ? *at : text; *l;) {
        const char *e = strchrnul(l, '\n'), *next = *e ? e + 1 : e, *after;
        if (tag_of(l, (size_t) (e - l), tag) && inside(l, tag, &k, &after)) {
            l = after;
            continue;
        }
        const char *w = l + strspn(l, " \t");
        if (!strncmp(w, word, wl) && (w + wl == e || w[wl] == ' ' || w[wl] == '\t')) {
            w += wl;
            w += strspn(w, " \t");
            snprintf(out, n, "%.*s", (int) (e - w), w);
            *at = next;
            return 1;
        }
        l = next;
    }
    return 0;
}

/* a saved password goes on to the same server only: every server there was there before, and the CA that vouches is the same */
int vpn_same_server(const char *was, const char *now)
{
    char a[300], b[300];
    for (const char *at = NULL; vpn_line(now, &at, "remote", a, sizeof a);) {
        int known = 0;
        a[strcspn(a, " \t")] = 0;
        for (const char *in = NULL; !known && vpn_line(was, &in, "remote", b, sizeof b);) {
            b[strcspn(b, " \t")] = 0;
            known = !strcasecmp(a, b);
        }
        if (!known)
            return 0;
    }
    char *x = vpn_part(was, "ca"), *y = vpn_part(now, "ca");
    int same = x && y ? !strcmp(x, y) : !x && !y;
    free(x);
    free(y);
    return same;
}
