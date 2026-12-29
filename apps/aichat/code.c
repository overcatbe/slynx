/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Models answer in their own ways: a sentence before the code, <rewrite> or ```, line numbers copied along, the lines
 * around the selection too, the indentation lost, only the function that changed, "… rest unchanged", or cut off in the
 * middle. What can be put right without guessing is put right; for the rest there is no proposal, *why says
 * so: a wrong one would offer to delete half of the file. */
#define _GNU_SOURCE
#include "code.h"
#include "../edit/blocks.h"
#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CONTEXT 3                   /* lines around a changed place, for the check */

/* ---- lines ---- */
typedef struct {
    CmpLine *v;
    int n;
} Lines;

static int blank(const CmpLine *l)
{
    for (int i = 0; i < l->len; i++)
        if (!isspace((unsigned char) l->s[i]))
            return 0;
    return 1;
}

static int same(const CmpLine *a, const CmpLine *b)
{
    return a->h == b->h && a->len == b->len && !memcmp(a->s, b->s, (size_t) a->len);
}

/* does the line say anything? "}" and "" stand everywhere */
static int telling(const CmpLine *l)
{
    int n = 0;
    for (int i = 0; i < l->len; i++)
        n += isalnum((unsigned char) l->s[i]) || (l->s[i] & 0x80);
    return n >= 4;
}

static int times_in(const CmpLine *l, const Lines *t, int from, int to)
{
    int n = 0;
    for (int i = from; i < to; i++)
        n += same(l, &t->v[i]);
    return n;
}

/* the text's lines without the empty one after its last line's end */
static int lines_of(const char *s, Lines *l)
{
    l->v = NULL;
    l->n = cmp_lines(s, &l->v);
    if (l->n > 0 && !l->v[l->n - 1].len)
        l->n--;
    return l->n >= 0 && l->v;
}

static void put(FILE *f, const Lines *l, int from, int to)
{
    for (int i = from; i < to; i++)
        fprintf(f, "%.*s\n", l->v[i].len, l->v[i].s);
}

/* ---- the question ---- */
/* a fence longer than any in the text (a Markdown file has its own) */
static void fence_for(const char *text, char *out, size_t n)
{
    size_t most = 2;
    for (const char *p = text; (p = strstr(p, "```"));) {
        size_t k = strspn(p, "`");
        most = k > most ? k : most;
        p += k;
    }
    most = most + 1 < n ? most + 1 : n - 1;
    memset(out, '`', most);
    out[most] = 0;
}

static void selection(const CodeAsk *a, const Lines *l, int *from, int *to)     /* *to: behind the last */
{
    *from = a->count > 0 && a->first > 0 ? a->first : 0;
    *from = *from > l->n ? l->n : *from;
    *to = a->count > 0 && a->count < l->n - *from ? *from + a->count : l->n;
    int f = *from, t = *to;             /* blank lines at its edges stay out of that: models leave them away */
    while (a->count > 0 && f < t && blank(&l->v[f]))
        f++;
    while (a->count > 0 && t > f && blank(&l->v[t - 1]))
        t--;
    if (f < t)
        *from = f, *to = t;
}

/* the lines [*a, *z) around [from, to) that fit into the room: all of them, else the nearest, as many above as below */
static void around_it(const CodeAsk *ask, const Lines *l, int from, int to, int *a, int *z)
{
    int room = ask->room > 0 ? ask->room : INT_MAX;
    for (int i = from; i < to; i++)
        room -= l->v[i].len + 1;
    *a = from, *z = to;
    for (int more = 1; more;) {
        more = 0;
        if (*a > 0 && l->v[*a - 1].len < room)
            room -= l->v[--*a].len + 1, more = 1;
        if (*z < l->n && l->v[*z].len < room)
            room -= l->v[(*z)++].len + 1, more = 1;
    }
}

static void talk(FILE *f, const CodeAsk *a)
{
    if (a->chat && *a->chat)
        fprintf(f, "The chat about it, the newest line last:\n%s\n\n", a->chat);
    if (a->about && *a->about)
        fprintf(f, "Your message the user agreed to:\n%s\n\n", a->about);
}

static int written(FILE *f, char **s, int ok)
{
    if (!f || fclose(f) != 0 || !ok) {
        free(*s);
        *s = NULL;
        return 0;
    }
    return 1;
}

int code_write(const CodeAsk *a, char **rules, char **user)
{
    char fence[32];
    size_t n = 0;
    Lines l;
    int from, to;
    *rules = *user = NULL;
    if (!lines_of(a->text, &l))
        return 0;
    selection(a, &l, &from, &to);
    fence_for(a->text, fence, sizeof fence);
    /* a text with ``` of its own (Markdown): other marks, or the answer seems to end at the first of them */
    int own = strstr(a->text, "```") != NULL;
    const char *open = own ? "<rewrite>" : fence, *shut = own ? "</rewrite>" : fence;
    const char *name = a->name && *a->name ? a->name : "(no name yet)";
    int part = from > 0 || to < l.n;
    FILE *f = open_memstream(user, &n);
    if (!f) {
        free(l.v);
        return 0;
    }
    if (!l.n) {
        fprintf(f, "The file %s is still empty.\n\n", name);
    } else if (!part) {
        fprintf(f, "The file %s, complete:\n%s\n", name, fence);
        put(f, &l, 0, l.n);
        fprintf(f, "%s\n\n", fence);
    } else {
        int top, foot;
        around_it(a, &l, from, to, &top, &foot);
        if (top < from) {
            fprintf(f, "The file %s, the lines before the selection, only to read:\n%s\n", name, fence);
            put(f, &l, top, from);
            fprintf(f, "%s\n\n", fence);
        }
        if (foot > to) {
            fprintf(f, "The file %s, the lines after the selection, only to read:\n%s\n", name, fence);
            put(f, &l, to, foot);
            fprintf(f, "%s\n\n", fence);
        }
        fprintf(f, "The selected lines between those, these are to be changed:\n%s\n", fence);
        put(f, &l, from, to);
        fprintf(f, "%s\n\n", fence);
    }
    talk(f, a);
    fprintf(f, "Write it now: one short sentence about the change, then one block between %s and %s with %s", open, shut,
            part ? "the new text of the selected lines only, with the same indentation."
                 : "the complete new text of the file, from its first line to its last, the unchanged lines too.");
    int ok = written(f, user, 1);
    free(l.v);
    *rules = strdup("You write code for the user, in the editor slynxedit. Your answer is put in place of the text you were given, "
                    "by a program: so the block has to be complete. Never leave lines out, never write \"...\" or \"rest unchanged\" "
                    "in place of code. No line numbers. Change only what was asked for, keep the style, the names and the comments "
                    "of the file. One block, nothing after it.");
    if (!ok || !*rules) {
        free(*rules);
        free(*user);
        *rules = *user = NULL;
        return 0;
    }
    return 1;
}

int code_check(const CodeAsk *a, const char *proposed, char **rules, char **user)
{
    size_t n = 0;
    Lines x = { 0 }, y = { 0 };
    Cmp c = { 0 };
    FILE *f = NULL;
    int ok = 0, whole = 0;
    *rules = *user = NULL;
    if (lines_of(a->text, &x) && lines_of(proposed, &y) && cmp_lines_compared(x.v, x.n, y.v, y.n, &c))
        f = open_memstream(user, &n);
    if (f) {
        if ((whole = x.n && (a->room <= 0 || strlen(a->text) <= (size_t) a->room))) {
            char fence[32];
            fence_for(a->text, fence, sizeof fence);
            fprintf(f, "The file %s as it is now:\n%s\n", a->name && *a->name ? a->name : "(no name yet)", fence);
            put(f, &x, 0, x.n);
            fprintf(f, "%s\n\n", fence);
        }
        fprintf(f, "A proposed change to the file %s. Lines with - go, lines with + are new, the others stay:\n\n",
                a->name && *a->name ? a->name : "(no name yet)");
        int at = 0;                     /* the old lines shown so far */
        for (int k = 0; k < c.n_change; k++) {
            const CmpChange *h = &c.change[k];
            int from = h->at[0] - CONTEXT;
            if (from > at) {
                fprintf(f, "(line %d on)\n", from + 1);
                at = from;
            }
            for (; at < h->at[0]; at++)
                fprintf(f, "  %.*s\n", x.v[at].len, x.v[at].s);
            for (; at < h->at[0] + h->n[0]; at++)
                fprintf(f, "- %.*s\n", x.v[at].len, x.v[at].s);
            for (int j = h->at[1]; j < h->at[1] + h->n[1]; j++)
                fprintf(f, "+ %.*s\n", y.v[j].len, y.v[j].s);
            int next = k + 1 < c.n_change ? c.change[k + 1].at[0] : x.n;
            for (int e = at + CONTEXT; at < e && at < next; at++)
                fprintf(f, "  %.*s\n", x.v[at].len, x.v[at].s);
        }
        if (!c.n_change)
            fprintf(f, "(nothing is changed)\n");
        fputc('\n', f);
        talk(f, a);
        fprintf(f, "Check this change.");
        ok = written(f, user, 1);
    }
    cmp_free(&c);
    free(x.v);
    free(y.v);
    if (ok)
        *rules = strdup(whole ? "You check a change to the user's code before the user takes it. Does it do what was asked? Does it "
                                "break anything? Is something forgotten? Name the line and say what is wrong with it. If it is right, "
                                "say so in one sentence. Few words, no code block."
                              : "You check a change to the user's code before the user takes it. Does it do what was asked? Does it "
                                "break anything? Is something forgotten? Name the line and say what is wrong with it. If it is right, "
                                "say so in one sentence. You see only the changed places of a long file: don't complain about what you "
                                "can't see. Few words, no code block.");
    if (!*rules) {
        free(*user);
        *user = NULL;
    }
    return *rules != NULL;
}

int code_tokens(const CodeAsk *a)
{
    Lines l;
    int from, to, bytes = 0;
    if (lines_of(a->text, &l)) {
        selection(a, &l, &from, &to);
        for (int i = from; i < to; i++)
            bytes += l.v[i].len + 1;
    }
    free(l.v);
    return bytes / 3 + bytes / 6 + 1500;    /* code: about three bytes each; half as much again, and room for new lines */
}

/* ---- the answer: where its code is ---- */
typedef struct {
    size_t a, z;                    /* the code */
    size_t out_a, out_z;            /* …with its marks */
    int open;                       /* its end is missing */
} Span;

#define SPANS 16

static size_t line_end(const char *s, size_t at)
{
    const char *e = strchr(s + at, '\n');
    return e ? (size_t) (e - s) : strlen(s);
}

/* ``` … ``` blocks: a line that starts with three or more, up to a line of only as many or more */
static int fences(const char *s, Span *v)
{
    int n = 0;
    size_t len = strlen(s);
    for (size_t at = 0; at < len && n < SPANS;) {
        size_t e = line_end(s, at), in = at + strspn(s + at, " \t"), k = strspn(s + in, "`"), t = 0;
        char mark = '`';
        if (!k && (k = strspn(s + in, "~")))
            mark = '~';
        if (in >= e || k < 3 || memchr(s + in + k, mark, e - in - k)) {
            at = e + 1;
            continue;
        }
        Span b = { .a = e < len ? e + 1 : len, .out_a = at, .open = 1 };
        b.z = b.out_z = len;
        for (size_t l = b.a; l < len; l = line_end(s, l) + 1) {
            size_t le = line_end(s, l), li = l + strspn(s + l, " \t"), lk = 0;
            while (s[li + lk] == mark)
                lk++;
            t = li + lk + strspn(s + li + lk, " \t\r");
            if (lk >= k && t >= le) {
                b.z = l, b.out_z = le, b.open = 0;
                break;
            }
        }
        v[n++] = b;
        at = b.out_z + 1;
    }
    return n;
}

/* the file has ``` of its own, and the answer took the same marks around everything: from the first one to the last */
static int outermost(const char *s, Span *v)
{
    size_t len = strlen(s), last = 0, last_end = 0;
    int marks = 0;
    Span b = { .open = 1 };
    for (size_t at = 0; at < len; at = line_end(s, at) + 1) {
        size_t in = at + strspn(s + at, " \t");
        if (strncmp(s + in, "```", 3))
            continue;
        if (!marks++)
            b.out_a = at, b.a = line_end(s, at) + 1;
        last = at, last_end = line_end(s, at);
    }
    if (!marks)
        return 0;
    size_t bare = last + strspn(s + last, " \t`");
    b.open = marks % 2 || bare < last_end || b.a > last;    /* one is missing, or the last one opens another */
    b.a = b.a > len ? len : b.a;
    b.z = b.open ? len : last;
    b.out_z = b.open ? len : last_end;
    v[0] = b;
    return 1;
}

/* the same, but a first mark that stands in the file just so is one of its own: no frame, no code (an empty block) */
static int frame_or_none(const char *s, const char *file, Span *v)
{
    int n = outermost(s, v);
    size_t len = n ? line_end(s, v->out_a) - v->out_a : 0;
    for (size_t at = 0, all = strlen(file); n && at < all; at = line_end(file, at) + 1)
        if (line_end(file, at) - at == len && !strncmp(file + at, s + v->out_a, len))
            v->z = v->a, v->open = 0;
    return n;
}

static int tagged(const char *s, Span *b)       /* <rewrite> … </rewrite>, what's asked for in Writing */
{
    const char *a = strstr(s, "<rewrite>");
    if (!a)
        return 0;
    const char *z = strstr(a, "</rewrite>");
    b->out_a = (size_t) (a - s);
    b->a = b->out_a + strlen("<rewrite>");
    b->open = !z;
    b->z = z ? (size_t) (z - s) : strlen(s);
    b->out_z = z ? b->z + strlen("</rewrite>") : b->z;
    if (s[b->a] == '\n')
        b->a++;
    char *t = strndup(s + b->a, b->z - b->a);       /* a fence around it in there too */
    Span in;
    if (t && !strncmp(t + strspn(t, " \t\n"), "```", 3) && outermost(t, &in) && !in.open && !t[in.out_z + strspn(t + in.out_z, " \t\r\n")]) {
        b->z = b->a + in.z;
        b->a += in.a;
    }
    free(t);
    return 1;
}

/* ---- its lines, put right ---- */
/* "12| code", "12: code": numbers going up by one in front of each line; the width of what goes, 0 none */
static int numbered(const Lines *l)
{
    long last = -1;
    if (l->n < 2)
        return 0;
    for (int i = 0; i < l->n; i++) {
        const char *s = l->v[i].s, *e = s + l->v[i].len;
        while (s < e && *s == ' ')
            s++;
        const char *d = s;
        long v = 0;
        while (s < e && isdigit((unsigned char) *s) && s - d < 7)
            v = v * 10 + (*s++ - '0');
        if (s == d || (last >= 0 && v != last + 1) || (s < e && !strchr("|:\t", *s)))
            return 0;
        last = v;
    }
    return 1;
}

static char *without_numbers(const Lines *l)
{
    char *s = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&s, &n);
    int gap = 1;                        /* "12| code": the space belongs to the number when every line has one */
    for (int pass = 0; f && pass < 2; pass++)
        for (int i = 0; i < l->n; i++) {
            const char *p = l->v[i].s, *e = p + l->v[i].len;
            p += strspn(p, " ");
            p += strspn(p, "0123456789");
            p += p < e;
            if (!pass)
                gap &= p >= e || *p == ' ';
            else
                fprintf(f, "%.*s\n", (int) (e - p - (gap && p < e)), p + (gap && p < e));
        }
    if (f && fclose(f) != 0) {
        free(s);
        return NULL;
    }
    return s;
}

static int indent_of(const CmpLine *l)
{
    int k = 0;
    while (k < l->len && (l->s[k] == ' ' || l->s[k] == '\t'))
        k++;
    return k;
}

static int least_indent(const Lines *l, int from, int to, int *line)
{
    int least = -1;
    for (int i = from; i < to; i++)
        if (!blank(&l->v[i]) && (least < 0 || indent_of(&l->v[i]) < least))
            least = indent_of(&l->v[i]), *line = i;
    return least;
}

/* spaces where the file has tabs: as many tabs as steps. NULL: nothing to do */
static char *with_tabs(const Lines *file, const Lines *l)
{
    int tabs = 0, spaces = 0, step = 0;
    for (int i = 0; i < file->n; i++)
        tabs += file->v[i].len && file->v[i].s[0] == '\t', spaces += file->v[i].len > 1 && !strncmp(file->v[i].s, "  ", 2);
    for (int i = 0; i < l->n; i++) {
        int k = indent_of(&l->v[i]);
        if (k && memchr(l->v[i].s, '\t', (size_t) k))
            return NULL;
        for (int a = blank(&l->v[i]) ? 0 : k, t; a; t = step % a, step = a, a = t)
            ;                           /* the greatest step that is in all of them */
    }
    if (!tabs || spaces || step < 2)
        return NULL;
    char *s = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&s, &n);
    for (int i = 0; f && i < l->n; i++) {
        int k = indent_of(&l->v[i]);
        for (int t = 0; t < k / step; t++)
            fputc('\t', f);
        fprintf(f, "%.*s\n", l->v[i].len - k, l->v[i].s + k);
    }
    if (f && fclose(f) != 0) {
        free(s);
        return NULL;
    }
    return s;
}

/* "// ... rest of the code ...", "...": a place where code was left out */
static int left_out(const CmpLine *l, const Lines *file)
{
    static const char *const WORD[] = { "rest", "existing", "unchanged", "remain", "same as", "previous", "other ", "omitted", "as before", "your code" };
    char s[200];
    snprintf(s, sizeof s, "%.*s", l->len, l->s);
    const char *dots = strstr(s, "...") ? strstr(s, "...") : strstr(s, "…");
    if (!dots || times_in(l, file, 0, file->n))
        return 0;
    const char *p = s + strspn(s, " \t/*#-<!;\"'(");
    if (p == dots) {                    /* nothing before them: alone, or a comment that begins so */
        const char *q = p + strspn(p, ".…\xe2\x80\xa6 \t");
        q += strspn(q, " \t*/->)");
        if (!*q)
            return 1;
    }
    int comment = strchr("/*#-<;", s[strspn(s, " \t")]) != NULL && s[strspn(s, " \t")];
    for (size_t i = 0; (comment || p == dots) && i < sizeof WORD / sizeof *WORD; i++)
        if (strcasestr(s, WORD[i]))
            return 1;
    return 0;
}

/* ---- where the code belongs ---- */
/* the code is the whole text, or a piece of the file: *from, *to the lines it is for. 0: neither can be said */
static int place_whole(const Lines *file, const Lines *l, int *from, int *to)
{
    *from = 0, *to = file->n;
    int say = 0, kept = 0, first = 0, last = l->n - 1, a = -1, z = -1;
    for (int i = 0; i < file->n; i++)
        if (telling(&file->v[i]))
            say++, kept += times_in(&file->v[i], l, 0, l->n) > 0;
    if (say < 4 || kept * 10 >= say * 6)
        return 1;                       /* most of the file is in there: all of it, with what the model took out */
    while (first < l->n && blank(&l->v[first]))
        first++;
    while (last >= 0 && blank(&l->v[last]))
        last--;
    if (first > last)
        return 0;
    /* lines that stand once in both: they say where the piece is from */
    for (int i = first; i <= last; i++)
        if (telling(&l->v[i]) && times_in(&l->v[i], file, 0, file->n) == 1 && times_in(&l->v[i], l, 0, l->n) == 1)
            for (int j = 0; j < file->n; j++)
                if (same(&l->v[i], &file->v[j])) {
                    if (z >= 0 && j <= z)
                        return 0;       /* in another order: pieces from here and there */
                    a = a < 0 ? j : a, z = j;
                }
    if (a < 0)
        return 0;
    while (a >= 0 && !same(&l->v[first], &file->v[a]))      /* its first line: at that place or above, its last: below */
        a--;
    while (z < file->n && !same(&l->v[last], &file->v[z]))
        z++;
    if (a < 0 || z >= file->n)
        return 0;
    *from = a, *to = z + 1;
    return 1;
}

/* are the first (or last) k lines of l the ones around the selection? sure: one of them says so by itself, a line that
 * stands only there in the file ("return 0;" says nothing); or two of them do, where the selection has another line */
static int around(const Lines *file, int from, int to, const Lines *l, int k, int behind, int *sure)
{
    int some = 0;
    *sure = 0;
    for (int i = 0; i < k; i++) {
        const CmpLine *x = &l->v[behind ? l->n - k + i : i];
        if (!same(x, &file->v[behind ? to + i : from - k + i]))
            return 0;
        *sure |= telling(x) && times_in(x, file, 0, file->n) == 1;
        some += !blank(x);
    }
    if (some >= 2 && to > from && !same(&l->v[behind ? l->n - 1 : 0], &file->v[behind ? to - 1 : from]))
        *sure = 1;
    return 1;
}

/* the code is for the selected lines [from, to): without lines around them that came along. 0: there is more in there */
static int place_part(const Lines *file, int from, int to, const Lines *l, int *a, int *z)
{
    int sure, rest = file->n - to;
    *a = 0, *z = l->n;
    for (int k = from < l->n ? from : l->n; k > 0 && !*a; k--)
        if (around(file, from, to, l, k, 0, &sure) && sure)
            *a = k;
    for (int k = rest < l->n - *a ? rest : l->n - *a; k > 0 && *z == l->n; k--)
        if (around(file, from, to, l, k, 1, &sure) && (sure || (*a == from && *a && k == rest)))    /* the whole file came */
            *z = l->n - k;
    if (!*a && from && *z == l->n - rest && rest && from <= *z && around(file, from, to, l, from, 0, &sure))
        *a = from;
    int foreign = 0;
    for (int i = *a; i < *z; i++)
        foreign += telling(&l->v[i]) && !times_in(&l->v[i], file, from, to) &&
                   times_in(&l->v[i], file, 0, from) + times_in(&l->v[i], file, to, file->n) == 1;
    return foreign < 3;
}

/* did a piece lose its indentation? The lines it kept say so: all of them stand `less` further left than in the file.
 * None kept: then it begins at the left edge, and the file doesn't */
static int moved_left(const Lines *file, int from, int to, const Lines *l, int a, int z, int less, int least)
{
    int moved = 0, stayed = 0;
    for (int i = a; i < z; i++) {
        int k = indent_of(&l->v[i]), n = l->v[i].len - k, here = 0, there = 0;
        for (int j = from; j < to && !blank(&l->v[i]); j++) {
            int kj = indent_of(&file->v[j]);
            if (file->v[j].len - kj == n && !memcmp(file->v[j].s + kj, l->v[i].s + k, (size_t) n))
                here |= kj == k, there |= kj == k + less;
        }
        stayed += here, moved += !here && there;
    }
    return !stayed && (moved || !least);
}

/* the file with l's lines [a, z) in place of [from, to) */
static char *placed(const char *text, const Lines *file, int from, int to, const Lines *l, int a, int z)
{
    char *s = NULL;
    size_t n = 0, len = strlen(text);
    FILE *f = open_memstream(&s, &n);
    if (!f)
        return NULL;
    put(f, file, 0, from);
    int i1 = 0, i2 = 0, had = least_indent(file, from, to, &i1), has = least_indent(l, a, z, &i2);
    int more = from > 0 || to < file->n ? had - has : 0;
    if (more > 0 && has >= 0 && !moved_left(file, from, to, l, a, z, more, has))
        more = 0;
    for (int i = a; i < z; i++)
        if (more > 0 && has >= 0 && !blank(&l->v[i]))
            fprintf(f, "%.*s%.*s\n", more, file->v[i1].s, l->v[i].len, l->v[i].s);
        else
            fprintf(f, "%.*s\n", l->v[i].len, l->v[i].s);
    put(f, file, to, file->n);
    if (fclose(f) != 0) {
        free(s);
        return NULL;
    }
    if (n && len && text[len - 1] != '\n' && s[n - 1] == '\n')
        s[n - 1] = 0;                   /* the last line had no end */
    return s;
}

/* ---- */
static char *words_of(const char *s, const Span *v, int n)      /* without the code, no gaps left by it */
{
    char *out = malloc(strlen(s) + 1), *o = out;
    size_t at = 0, len = strlen(s);
    if (!out)
        return NULL;
    for (int i = 0; i <= n; i++) {
        size_t to = i < n ? v[i].out_a : len;
        if (to > at) {
            memcpy(o, s + at, to - at);
            o += to - at;
        }
        at = i < n && v[i].out_z > at ? v[i].out_z : at;
    }
    *o = 0;
    char *w = out;
    int lines = 0;
    for (char *r = out + strspn(out, " \t\r\n"); *r; r++) {
        if (*r == '\r')
            continue;
        lines = *r == '\n' ? lines + 1 : 0;
        if (lines < 3)
            *w++ = *r;
    }
    while (w > out && isspace((unsigned char) w[-1]))
        w--;
    *w = 0;
    return out;
}

/* how much of the file is in that code */
static int likeness(const Lines *file, const char *s, size_t n)
{
    char *t = strndup(s, n);
    Lines l = { 0 };
    int sum = 0;
    if (t && lines_of(t, &l))
        for (int i = 0; i < l.n; i++)
            sum += telling(&l.v[i]) && times_in(&l.v[i], file, 0, file->n) ? 1000 : 1;
    free(l.v);
    free(t);
    return sum;
}

#ifndef N_
#define N_(s) (s)                   /* for xgettext; main.c shows them translated (this file is tested without libslynx) */
#endif
enum { CUT, PARTS, SAME, N_WHY };
static const char *const WHY[N_WHY] = {
    N_("No proposal: the answer was cut off. Select fewer lines, or give the model more context."),
    N_("No proposal: only parts of the text came back. Select the lines to change & click the pencil again."),
    N_("No proposal: the answer changes nothing."),
};

char *code_answer(const CodeAsk *a, const char *answer, int cut, char **words, const char **why)
{
    int n = 0, best = 0, from, to;
    Span v[SPANS];
    Lines file = { 0 }, l = { 0 };
    char *own = NULL, *code = NULL;
    *why = WHY[PARTS];
    const char *think = strstr(answer, "</think>");
    if (think)
        answer = think + strlen("</think>");
    else if (!strncmp(answer + strspn(answer, " \t\r\n"), "<think>", 7)) {
        *words = strdup("");            /* never came to its answer */
        *why = WHY[CUT];
        return NULL;
    }
    char mark[32];
    fence_for(a->text, mark, sizeof mark);
    if (tagged(answer, &v[0]))
        n = 1;
    else if (strstr(a->text, "```") && !strstr(answer, mark))
        n = frame_or_none(answer, a->text, v);
    else
        n = fences(answer, v);
    *words = words_of(answer, v, n);
    if (!n) {
        *why = cut ? WHY[CUT] : NULL;   /* only talk */
        return NULL;
    }
    if (!lines_of(a->text, &file))
        goto done;
    selection(a, &file, &from, &to);
    for (int i = 1, most = likeness(&file, answer + v[0].a, v[0].z - v[0].a); i < n; i++) {
        int k = likeness(&file, answer + v[i].a, v[i].z - v[i].a);
        if (k > most)
            most = k, best = i;
    }
    if (cut || v[best].open) {
        *why = WHY[CUT];
        goto done;
    }
    own = strndup(answer + v[best].a, v[best].z - v[best].a);
    if (own) {
        char *o = own;                  /* a \r goes, as in the editor */
        for (char *p = own; *p; p++)
            if (*p != '\r')
                *o++ = *p;
        *o = 0;
    }
    if (!own || !lines_of(own, &l))
        goto done;
    for (int pass = 0; pass < 2; pass++) {
        char *better = pass ? with_tabs(&file, &l) : numbered(&l) && !numbered(&file) ? without_numbers(&l) : NULL;
        if (better) {
            free(l.v);
            free(own);
            own = better;
            if (!lines_of(own, &l))
                goto done;
        }
    }
    int p = 0, q = l.n, whole = !from && to == file.n;
    for (int i = 0; i < l.n; i++)
        if (left_out(&l.v[i], &file))
            goto done;
    if (!whole && !place_part(&file, from, to, &l, &p, &q))
        goto done;
    while (p < q && blank(&l.v[p]) && !(from < to && blank(&file.v[from])))     /* blank lines at its edges: the fence's */
        p++;
    while (q > p && blank(&l.v[q - 1]) && !(from < to && blank(&file.v[to - 1])))
        q--;
    if (p == q && file.n)
        goto done;                      /* an empty block isn't "delete everything" */
    Lines mid = { l.v + p, q - p };
    if (whole && !place_whole(&file, &mid, &from, &to))
        goto done;
    code = placed(a->text, &file, from, to, &mid, 0, mid.n);
    if (code && !strcmp(code, a->text)) {
        *why = WHY[SAME];
        free(code);
        code = NULL;
    } else if (code) {
        *why = NULL;
    }
done:
    free(own);
    free(l.v);
    free(file.v);
    return code;
}
