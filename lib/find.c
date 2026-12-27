/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What is looked for in a line of text (slynxedit's find bar): the text itself, wildcards, or a regular
 * expression. Upper and lower case are alike in all three.
 *
 *   text          strcasestr
 *   wildcards     * any characters, ? one; neither goes over a space, so slynx* is one word
 *   a regex       POSIX extended, the C library's (as grep -E); in what replaces it \0 is all that was found,
 *                 \1 … \9 its ( )s, \n a new line, \t a tab, \\ a backslash
 *
 * Wildcards become a regex too; sx_find_ere gives either for grep -E. */
#define _GNU_SOURCE
#include "slynx.h"
#include <regex.h>
#include <stdlib.h>
#include <string.h>

#define GROUPS 10

struct SxFind {
    int how;
    char *text, *ere;                   /* as typed; as a regex (NULL: SX_FIND_TEXT) */
    regex_t re;
    regmatch_t at[GROUPS];              /* the last one found */
};

SxFind *sx_find_new(const char *text, int how, char *why, size_t n)
{
    if (n)
        *why = 0;
    if (!*text)
        return NULL;
    SxFind *f = calloc(1, sizeof *f);
    if (!f)
        return NULL;
    f->how = how;
    f->text = strdup(text);
    if (how == SX_FIND_TEXT)
        return f;
    if (how == SX_FIND_REGEX) {
        f->ere = strdup(text);
    } else {
        char *o = f->ere = malloc(strlen(text) * 16 + 1);
        for (const char *p = text; o && *p; p++) {
            const char *as = *p == '*' ? "[^[:space:]]*" : *p == '?' ? "[^[:space:]]" : NULL;
            if (as) {
                o = stpcpy(o, as);
                continue;
            }
            if (strchr(".[](){}+^$|\\", *p))
                *o++ = '\\';
            *o++ = *p;
        }
        if (o)
            *o = 0;
    }
    int bad = f->ere ? regcomp(&f->re, f->ere, REG_EXTENDED | REG_ICASE) : REG_ESPACE;
    if (bad) {
        if (n)
            regerror(bad, &f->re, why, n);
        free(f->text);
        free(f->ere);
        free(f);
        return NULL;
    }
    return f;
}

void sx_find_free(SxFind *f)
{
    if (!f)
        return;
    if (f->ere)
        regfree(&f->re);
    free(f->ere);
    free(f->text);
    free(f);
}

const char *sx_find_text(const SxFind *f)
{
    return f->text;
}

const char *sx_find_ere(const SxFind *f)
{
    return f->ere;
}

/* the first one in line[lo … hi), len the whole line's length: from *a to *b (a regex may find nothing at all
 * at a place: *a == *b); 0 none */
int sx_find_in(SxFind *f, const char *line, int len, int lo, int hi, int *a, int *b)
{
    if (lo > hi)
        return 0;
    if (!f->ere) {
        const char *p = strcasestr(line + lo, f->text);
        int k = (int) strlen(f->text);
        if (!p || p - line + k > hi)
            return 0;
        f->at[0].rm_so = *a = (int) (p - line);
        f->at[0].rm_eo = *b = *a + k;
        return 1;
    }
    regmatch_t *at = f->at;
    at[0] = (regmatch_t) { .rm_so = lo, .rm_eo = hi };
    if (regexec(&f->re, line, GROUPS, at, REG_STARTEND | (lo ? REG_NOTBOL : 0) | (hi < len ? REG_NOTEOL : 0)))
        return 0;
    *a = f->at[0].rm_so, *b = f->at[0].rm_eo;
    return 1;
}

/* what takes the place of the last one found in line: malloc'd */
char *sx_find_put(const SxFind *f, const char *line, const char *repl)
{
    if (f->how != SX_FIND_REGEX)
        return strdup(repl);
    size_t n = 1;
    for (const char *p = repl; *p; p++)
        n += p[0] == '\\' && p[1] >= '0' && p[1] <= '9' ? (size_t) (f->at[p[1] - '0'].rm_eo - f->at[p[1] - '0'].rm_so) + 1 : 1;
    char *out = malloc(n), *o = out;
    for (const char *p = repl; o && *p; p++) {
        if (*p != '\\' || !p[1]) {
            *o++ = *p;
            continue;
        }
        p++;
        if (*p >= '0' && *p <= '9') {
            regmatch_t m = f->at[*p - '0'];
            if (m.rm_so >= 0) {
                memcpy(o, line + m.rm_so, (size_t) (m.rm_eo - m.rm_so));
                o += m.rm_eo - m.rm_so;
            }
        } else if (*p == 'n' || *p == 't') {
            *o++ = *p == 'n' ? '\n' : '\t';
        } else {
            if (*p != '\\')
                *o++ = '\\';            /* no such sign: as typed */
            *o++ = *p;
        }
    }
    if (out)
        *o = 0;
    return out;
}
