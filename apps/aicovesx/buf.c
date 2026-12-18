/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A text that grows, and files read whole */
#define _GNU_SOURCE
#include "buf.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void buf_add(Buf *b, const char *s, size_t n)
{
    if (b->len + n + 1 > b->cap) {
        size_t cap = b->cap ? b->cap : 1024;
        while (b->len + n + 1 > cap)
            cap *= 2;
        char *t = realloc(b->s, cap);
        if (!t)
            return;
        b->s = t;
        b->cap = cap;
    }
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

void buf_puts(Buf *b, const char *s)
{
    buf_add(b, s, strlen(s));
}

void buf_putf(Buf *b, const char *fmt, ...)
{
    char *t = NULL;
    va_list ap;
    va_start(ap, fmt);
    int n = vasprintf(&t, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    buf_add(b, t, (size_t) n);
    free(t);
}

char *buf_take(Buf *b)
{
    return b->s ? b->s : strdup("");
}

size_t utf8_chars(const char *s, size_t len)
{
    size_t n = 0;
    for (size_t i = 0; i < len; i++)
        n += ((unsigned char) s[i] & 0xC0) != 0x80;
    return n;
}

size_t utf8_first(const char *s, size_t len, size_t n)
{
    size_t i = 0;
    for (; i < len && n; n--) {
        i++;
        while (i < len && ((unsigned char) s[i] & 0xC0) == 0x80)
            i++;
    }
    return i;
}

char *file_text(const char *path)
{
    FILE *f = fopen(path, "re");
    if (!f)
        return NULL;
    char *s = NULL;
    size_t n = 0;
    ssize_t got = getdelim(&s, &n, '\0', f);   /* the whole file (it has no zero bytes) */
    fclose(f);
    if (got < 0) {
        free(s);
        return strdup("");              /* an empty file */
    }
    return s;
}

char *file_bytes(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rbe");
    if (!f)
        return NULL;
    Buf b = { 0 };
    char tmp[65536];
    size_t n;
    while ((n = fread(tmp, 1, sizeof tmp, f)) > 0)
        buf_add(&b, tmp, n);
    fclose(f);
    if (len)
        *len = b.len;
    return buf_take(&b);
}
