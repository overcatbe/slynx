/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Long dashes in what a model writes: short ones instead, before anybody sees the text. Asked for in the instructions
 * a model forgets it. "light—information" becomes "light - information", "3–5" "3-5", "return—”" "return-”": a long
 * one gets a space on both sides, but not at a line's beginning or end, inside a quote or bracket at its edge, before
 * .,;:!? and between digits. Code stays as it is. What people type isn't touched. Never write has the tick (setting
 * long-dashes of "ai"). */
#include "dash.h"
#include "slynx.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

int dashes_wanted(void)
{
    return sx_setting_bool("ai", "long-dashes", 0);
}

/* the dash at s: '=' a long one (— ―), '-' an en or a figure dash (– ‒), 0 none; each is 3 bytes */
static int dash_at(const char *s)
{
    if (strncmp(s, "\xE2\x80", 2))
        return 0;
    unsigned char c = (unsigned char) s[2];
    return c == 0x94 || c == 0x95 ? '=' : c == 0x93 || c == 0x92 ? '-' : 0;
}

static int digit(int c)
{
    return c >= '0' && c <= '9';
}

/* what follows the dash wants no space before it: the end, a closing quote or bracket, a stop */
static int closes(const Dashes *d, const char *s)
{
    return !*s || strchr("\n\r.,;:!?)]}", *s) || (*s == '"' && d->quote) || (*s == '\'' && d->single) ||
           (*s == '*' && d->star) || !strncmp(s, "”", 3) || !strncmp(s, "’", 3) || !strncmp(s, "»", 2) || !strncmp(s, "…", 3);
}

/* the waiting dash, now that what follows is known (next "": the end) */
static void put(Dashes *d, const char *next, FILE *f)
{
    int before = d->prev, after = (unsigned char) *next, wide = d->waits == '=';
    if (!wide && (before == ' ') != (after == ' ') && !digit(after))
        wide = 1;                       /* an en dash with a space on one side only */
    if (!before || before == '-' || dash_at(next) || closes(d, next) || (digit(before) && digit(after)))
        wide = 0;
    if (wide && before != ' ')
        fputc(' ', f);
    fputc('-', f);
    if (wide && after != ' ')
        fputc(' ', f);
    d->prev = wide && after != ' ' ? ' ' : '-';
    d->last = (unsigned) d->prev;
    d->waits = 0;
}

/* one byte that isn't part of a dash: what the next dash has to know */
static void seen(Dashes *d, int c)
{
    int was = (int) (d->last & 0xFF), open = !d->prev || was == ' ' || was == '-' || was == '(' || was == '*';
    if (c == '\n') {
        d->code = d->quote = d->single = d->star = d->prev = 0;
        d->last = 0;
        return;
    }
    if (was == '\'' && d->single == 1 && !digit(c) && !(c >= 'A' && c <= 'Z') && !(c >= 'a' && c <= 'z') && c < 0x80)
        d->single = 0;                  /* the ' before was a closing one */
    if (d->single == 2)
        d->single = 1;
    if (c == '"')
        d->quote = !d->quote;
    else if (c == '\'' && open && !d->single)
        d->single = 2;                  /* just opened */
    else if (c == '*' && was != '*')
        d->star = !d->star;
    else if (c == ' ' && was == '*')
        d->star = 0;                    /* a list's point, or closed */
    d->last = (d->last << 8 | (unsigned) c) & 0xFFFFFF;
    if (c == '*')
        return;
    unsigned two = d->last & 0xFFFF;
    d->prev = d->last == 0xE2809C || d->last == 0xE2809E || d->last == 0xE28098 || d->last == 0xE2809A ||   /* “ „ ‘ ‚ */
                      two == 0xC2AB || two == 0xC2BF || two == 0xC2A1 ||      /* « ¿ ¡ */
                      c == '(' || c == '[' || c == '{' || (c == '"' && d->quote) || (c == '\'' && d->single == 2)
                  ? 0 : c;
}

char *dashes_short(Dashes *d, const char *text)
{
    char *out = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    if (!f)
        return strdup(text ? text : "");
    if (d->waits && (!text || *text))
        put(d, text ? text : "", f);
    for (const char *s = text ? text : ""; *s;) {
        if (*s == '`') {
            d->ticks++;
        } else if (d->ticks) {          /* three or more: a block begins or ends; one or two: code in a line */
            if (d->ticks >= 3)
                d->fence = !d->fence, d->code = 0;
            else if (!d->fence)
                d->code = !d->code;
            d->ticks = 0;
        }
        int dash = d->fence || d->code ? 0 : dash_at(s);
        if (dash) {
            d->waits = dash;
            s += 3;
            if (*s)
                put(d, s, f);
            continue;
        }
        fputc(*s, f);
        seen(d, (unsigned char) *s++);
    }
    fclose(f);
    return out;
}

char *dashes_between(const char *text, size_t at, const char *part, const char *after)
{
    if (!part || dashes_wanted())
        return part ? strdup(part) : NULL;
    Dashes d = { 0 };
    size_t from = at;
    while (from && text[from - 1] != '\n')
        from--;
    for (; from < at; from++)
        seen(&d, (unsigned char) text[from]);
    char *a = dashes_short(&d, part), *all = NULL;
    size_t n = 0;
    FILE *f = a && d.waits ? open_memstream(&all, &n) : NULL;
    if (!f)
        return a;
    fputs(a, f);
    put(&d, after, f);
    fclose(f);
    free(a);
    return all;
}

char *dashes_all(const char *text)
{
    return dashes_between("", 0, text, "");
}

/* the line s (n bytes) is in text as it is */
static int has_line(const char *text, const char *s, size_t n)
{
    for (const char *l = text; l && *l;) {
        size_t k = strcspn(l, "\n");
        if (k == n && !memcmp(l, s, n))
            return 1;
        l += k + (l[k] == '\n');
    }
    return 0;
}

/* what is to stand in a file: text & Markdown only, and a line that was in it before stays as it was */
char *dashes_file(const char *path, const char *old, const char *text)
{
    const char *dot = strrchr(path, '.');
    if (!dot || (strcasecmp(dot, ".txt") && strcasecmp(dot, ".md") && strcasecmp(dot, ".markdown")))
        return strdup(text);
    char *all = dashes_all(text), *out = NULL;
    size_t n = 0;
    FILE *f = all && old ? open_memstream(&out, &n) : NULL;
    if (!f)
        return all;
    for (const char *a = text, *b = all; *a || *b;) {       /* both have the same lines */
        size_t k = strcspn(a, "\n"), m = strcspn(b, "\n");
        int keep = (k != m || memcmp(a, b, k)) && has_line(old, a, k);
        fwrite(keep ? a : b, 1, keep ? k : m, f);
        a += k, b += m;
        if (*a) {
            fputc('\n', f);
            a++;
        }
        b += *b == '\n';
    }
    fclose(f);
    free(all);
    return out;
}

int dashes_only(const char *a, const char *b)
{
    int any = 0;
    for (;;) {
        while (*a == ' ')
            a++;
        while (*b == ' ')
            b++;
        int da = dash_at(a), db = dash_at(b);
        if ((da || *a == '-') && (db || *b == '-')) {
            any |= da || db;
            a += da ? 3 : 1, b += db ? 3 : 1;
            continue;
        }
        if (*a != *b)
            return 0;
        if (!*a)
            return any;
        a++, b++;
    }
}
