/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Long dashes in what a model writes: short ones instead (dash.c) */
#ifndef AICOVESX_DASH_H
#define AICOVESX_DASH_H
#include <stddef.h>

int dashes_wanted(void);                /* 1: the long ones stay (Never write, the tick is out) */
/* a text that comes in pieces: {0} before the first. What is ready of it (malloc'd); a dash at a piece's end waits for
 * the next one. text NULL: the end, what still waits */
typedef struct {
    int waits;                          /* the dash that waits: '-' an en dash, '=' a long one, 0 none */
    int prev;                           /* the byte before it, * left out (0: a line's beginning, an opening quote or bracket) */
    unsigned last;                      /* the last three bytes */
    int quote, single, star;            /* a " a ' a * is open in this line */
    int ticks, code, fence;             /* `code` and ``` blocks stay as they are */
} Dashes;
char *dashes_short(Dashes *d, const char *text);
char *dashes_all(const char *text);     /* a whole text (malloc'd, NULL for NULL) */
char *dashes_between(const char *text, size_t at, const char *part, const char *after);   /* a part that goes to text + at */
char *dashes_file(const char *path, const char *old, const char *text);   /* a file it writes: .txt & .md, new lines only */
int dashes_only(const char *a, const char *b);   /* 1: a and b differ in nothing but dashes and the spaces around them */

#endif
