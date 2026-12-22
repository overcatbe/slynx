/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A text that grows, and files read whole */
#define _GNU_SOURCE
#include "buf.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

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

void text_commas(int n, char *out, size_t len)
{
    char d[32];
    snprintf(d, sizeof d, "%d", n);
    size_t k = 0, l = strlen(d);
    for (size_t i = 0; i < l && k + 2 < len; i++) {
        out[k++] = d[i];
        if ((l - i - 1) % 3 == 0 && i + 1 < l)
            out[k++] = ',';
    }
    out[k] = 0;
}

int text_line_in(const char *lines, const char *what)
{
    size_t k = strlen(what);
    for (const char *l = lines; l && *l;) {
        size_t n = strcspn(l, "\n");
        if (n == k && !strncmp(l, what, k))
            return 1;
        l += n + (l[n] == '\n');
    }
    return 0;
}

const char *file_name(const char *path)
{
    const char *s = strrchr(path, '/');
    return s ? s + 1 : path;
}

void aicovesx_path(char *out, size_t n)
{
    ssize_t l = readlink("/proc/self/exe", out, n - 1);
    if (l <= 0)
        snprintf(out, n, "aicovesx");
    else
        out[l] = 0;
}
