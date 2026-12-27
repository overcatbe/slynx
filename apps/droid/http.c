/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxdroid's HTTP: only what its own page sends. HTTP/1.1, a length instead of chunks, no line folded, a
 * header that counts not twice. All else is refused, not guessed at. */
#define _GNU_SOURCE
#include "droid.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>

#define MOST_HEAD 8192
#define MOST_BODY 32768

static int put(char *out, size_t size, const char *s, size_t n)
{
    if (*out || !n || n >= size)
        return 0;
    memcpy(out, s, n);
    out[n] = 0;
    return 1;
}

/* "a=1; __Host-slynxdroid=KEY; b=2" */
static void cookie(Request *r, const char *s, size_t n)
{
    static const char NAME[] = "__Host-slynxdroid=";
    const char *end = s + n;
    while (s < end) {
        while (s < end && (*s == ' ' || *s == ';'))
            s++;
        const char *e = memchr(s, ';', (size_t) (end - s));
        if (!e)
            e = end;
        if ((size_t) (e - s) == sizeof NAME - 1 + KEY_HEX && !memcmp(s, NAME, sizeof NAME - 1)) {
            memcpy(r->key, s + sizeof NAME - 1, KEY_HEX);
            r->key[KEY_HEX] = 0;
        }
        s = e;
    }
}

int http_parse(const char *in, size_t n, Request *r)
{
    const char *end = memmem(in, n, "\r\n\r\n", 4);
    if (!end)
        return n > MOST_HEAD ? -431 : 0;
    memset(r, 0, sizeof *r);
    size_t head = (size_t) (end - in);
    if (head > MOST_HEAD)
        return -431;
    if (memchr(in, 0, head))
        return -400;
    const char *l = in, *stop = end + 2;        /* each line with its \r\n */
    const char *e = memmem(l, (size_t) (stop - l), "\r\n", 2);
    const char *a = memchr(l, ' ', (size_t) (e - l)), *b = a ? memchr(a + 1, ' ', (size_t) (e - a - 1)) : NULL;
    if (!b || !put(r->method, sizeof r->method, l, (size_t) (a - l)) || e - b != 9 || memcmp(b + 1, "HTTP/1.1", 8))
        return -400;
    if (!put(r->path, sizeof r->path, a + 1, (size_t) (b - a - 1)) || *r->path != '/')
        return -414;
    int sized = 0;
    for (l = e + 2; l < stop; l = e + 2) {
        e = memmem(l, (size_t) (stop - l), "\r\n", 2);
        const char *c = e ? memchr(l, ':', (size_t) (e - l)) : NULL;
        if (!c || c == l || isspace((unsigned char) *l) || isspace((unsigned char) c[-1]))
            return -400;
        size_t k = (size_t) (c - l), m;
        const char *v = c + 1, *w = e;
        while (v < w && (*v == ' ' || *v == '\t'))
            v++;
        while (w > v && (w[-1] == ' ' || w[-1] == '\t'))
            w--;
        m = (size_t) (w - v);
#define IS(name) (k == sizeof name - 1 && !strncasecmp(l, name, k))
        if (IS("Transfer-Encoding"))
            return -411;
        if (IS("Host") && !put(r->host, sizeof r->host, v, m))
            return -400;
        if (IS("Origin") && !put(r->origin, sizeof r->origin, v, m))
            return -400;
        if (IS("Content-Type") && !put(r->type, sizeof r->type, v, m))
            return -400;
        if (IS("Cookie"))
            cookie(r, v, m);
        if (IS("Content-Length")) {
            if (sized++ || !m || m > 6)
                return sized > 1 || !m ? -400 : -413;
            for (size_t i = 0; i < m; i++) {
                if (!isdigit((unsigned char) v[i]))
                    return -400;
                r->len = r->len * 10 + (size_t) (v[i] - '0');
            }
            if (r->len > MOST_BODY)
                return -413;
        }
#undef IS
    }
    r->body = head + 4;
    return n - r->body >= r->len;
}
