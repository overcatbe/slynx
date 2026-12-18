/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A text that grows, and files read whole (buf.c) */
#ifndef AICOVESX_BUF_H
#define AICOVESX_BUF_H
#include <stddef.h>

typedef struct {
    char *s;                            /* NULL until something is in it */
    size_t len, cap;
} Buf;

void buf_add(Buf *b, const char *s, size_t n);
void buf_puts(Buf *b, const char *s);
void buf_putf(Buf *b, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
char *buf_take(Buf *b);                 /* its text, yours to free ("" when nothing was in it) */

size_t utf8_chars(const char *s, size_t len);           /* how many characters */
size_t utf8_first(const char *s, size_t len, size_t n); /* the bytes of the first n */

char *file_text(const char *path);      /* a text file ("" an empty one), NULL none; free() */
char *file_bytes(const char *path, size_t *len);        /* any file (len may be NULL), a 0 after it */

#endif
