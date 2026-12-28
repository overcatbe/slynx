/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* blocks.c tested: known cases, then random texts (meson test; test-blocks N: N rounds) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "blocks.h"

static int FAILED;

static void check(int ok, const char *what, const char *got, const char *want)
{
    if (ok)
        return;
    FAILED++;
    printf("FAILED: %s\n--- got\n%s\n--- wanted\n%s\n---\n", what, got ? got : "(none)", want ? want : "(none)");
}

/* takes block k into *yours (malloc'd) */
static int take(Blocks *p, int k, char **yours)
{
    size_t from, to, n = strlen(*yours);
    char *put;
    if (!blocks_take(p, k, &from, &to, &put))
        return 0;
    char *s = malloc(n + strlen(put) + 1);
    if (from > to || to > n || !s)
        abort();
    memcpy(s, *yours, from);
    strcpy(s + from, put);
    strcat(s, *yours + to);
    free(put);
    free(*yours);
    *yours = s;
    return blocks_yours(p, s);
}

/* only lines [at, at + n) of the AI's text, from block k: the proposal after it, *yours with them. p is compared: it stays */
static Blocks *take_part(const Blocks *p, int k, int at, int n, char **yours)
{
    size_t from, to, len = strlen(*yours);
    char *put, *ai = strdup(blocks_ai(p)), *next = blocks_next(p);
    Blocks *q = blocks_take_part(p, k, at, n, &from, &to, &put);
    char *same = blocks_next(p);
    check(!strcmp(ai, blocks_ai(p)) && !strcmp(next, same), "p stays as it is", same, next);
    free(ai), free(next), free(same);
    if (!q)
        return NULL;
    char *s = malloc(len + strlen(put) + 1);
    if (from > to || to > len || !s)
        abort();
    memcpy(s, *yours, from);
    strcpy(s + from, put);
    strcat(s, *yours + to);
    free(put);
    free(*yours);
    *yours = s;
    return q;
}

static void states(const Blocks *p, char *out)      /* F C S T, one per block */
{
    int n;
    const Block *b = blocks_all(p, &n);
    for (int k = 0; k < n && k < 60; k++)
        *out++ = "FCST"[b[k].state];
    *out = 0;
}

/* the states expected, and the text with everything taken that fits */
static void known(const char *what, const char *base, const char *yours, const char *ai, const char *want, const char *text)
{
    char got[64];
    Blocks *p = blocks_new(base, ai);
    if (!p || !blocks_yours(p, yours))
        abort();
    states(p, got);
    check(!strcmp(got, want), what, got, want);
    char *next = blocks_next(p), *t = strdup(yours);
    check(!strcmp(next, text), what, next, text);
    for (int n, k = (blocks_all(p, &n), 0); k < n; k++)
        take(p, k, &t);
    check(!strcmp(t, text), what, t, text);
    free(next);
    free(t);
    blocks_free(p);
}

#define A(first, middle) "int a(void)\n{\n" first middle "    unlock();\n}\n"
#define B "int b(void)\n{\n    lock();\n    n++;\n    unlock();\n}\n"
#define LOCK "    lock();\n"

static void known_cases(void)
{
    known("nothing typed", "1\n2\n3\n", "1\n2\n3\n", "1\ntwo\n3\n", "F", "1\ntwo\n3\n");
    known("the same", "1\n2\n", "1\n2\n", "1\n2\n", "", "1\n2\n");
    known("a line of yours stays", "1\n2\n3\n4\n5\n6\n", "1\nmine\n2\n3\n4\n5\n6\n", "1\n2\n3\n4\nfive\n6\n", "F", "1\nmine\n2\n3\n4\nfive\n6\n");
    known("the twin function", A(LOCK, "    n++;\n") B, A("    lock_all();\n", "    n++;\n") B, A("    lock_it();\n", "    n++;\n") B,
          "C", A("    lock_all();\n", "    n++;\n") B);
    known("beside what you changed", A(LOCK, "    n++;\n") B, A("    lock_all();\n", "    n++;\n") B, A(LOCK, "    n += 2;\n") B,
          "F", A("    lock_all();\n", "    n += 2;\n") B);
    known("the function is gone", A(LOCK, "    n++;\n") B, B, A(LOCK, "    n += 2;\n") B, "C", B);
    known("added, untouched", "1\n2\n3\n", "0\n1\n2\n3\n", "1\n2\nnew\n3\n", "F", "0\n1\n2\nnew\n3\n");
    known("added where you typed", "1\n2\n3\n", "1\n2\nmine\n3\n", "1\n2\nnew\n3\n", "C", "1\n2\nmine\n3\n");
    known("you did the same", "1\n2\n3\n", "1\ntwo\n3\n", "1\ntwo\n3\n", "S", "1\ntwo\n3\n");
    known("you did the same and more", "1\n2\n3\n4\n", "1\ntwo\nthree\n4\n", "1\ntwo\n3\n4\n", "S", "1\ntwo\nthree\n4\n");
    known("both deleted", "1\n2\n3\n", "1\n3\n", "1\n3\n", "S", "1\n3\n");
    known("deleted in the middle of a block", "1\n2\n3\n4\n5\n", "1\n2\n4\n5\n", "1\nx\n5\n", "C", "1\n2\n4\n5\n");
    known("typed in the middle of a block", "1\n2\n3\n4\n", "1\n2\nmine\n3\n4\n", "1\nx\n4\n", "C", "1\n2\nmine\n3\n4\n");
    known("one of two equal lines deleted", "a\nx\nx\nb\n", "a\nx\nb\n", "a\ny\nx\nb\n", "C", "a\nx\nb\n");
    known("the very start and end", "1\n2\n3", "1\nmine\n2\n3", "0\n1\n2\n3\n4", "FF", "0\n1\nmine\n2\n3\n4");
    known("the first and last deleted", "1\n2\n3", "1\n2\nmine\n3", "2", "FF", "2\nmine");
    known("empty base", "", "", "1\n2\n", "F", "1\n2\n");
    known("an empty one from the AI", "1\n2\n", "1\n2\n", "", "F", "");
    known("all deleted by you", "1\n2\n", "", "1\ntwo\n", "C", "");
    known("the last line's end added", "1\n2", "0\n1\n2", "1\n2\n", "F", "0\n1\n2\n");
    known("the last line's end gone", "1\n2\n", "0\n1\n2\n", "1\n2", "F", "0\n1\n2");
    known("CRLF from the AI", "1\n2\n3\n", "1\n2\n3\n", "1\r\ntwo\r\n3\r\n", "F", "1\ntwo\n3\n");
}

static void undo_and_dismiss(void)
{
    char got[64];
    Blocks *p = blocks_new("1\n2\n3\n4\n5\n", "1\ntwo\n3\n4\n4b\n5\n");
    char *t = strdup("1\n2\n3\n4\n5\n");
    take(p, 0, &t);
    states(p, got);
    check(!strcmp(got, "TF"), "taken", got, "TF");
    blocks_yours(p, "1\ntwo, my way\n3\n4\n5\n");
    states(p, got);
    check(!strcmp(got, "TF"), "taken, then changed by you", got, "TF");
    blocks_yours(p, "1\n2\n3\n4\n5\n");
    states(p, got);
    check(!strcmp(got, "FF"), "taken, then Ctrl+Z", got, "FF");
    blocks_dismiss(p, 0);
    check(!strcmp(blocks_ai(p), "1\n2\n3\n4\n4b\n5\n"), "the first dismissed", blocks_ai(p), "1\n2\n3\n4\n4b\n5\n");
    strcpy(t, "1\n2\n3\n4\n5\n");
    take(p, 0, &t);
    check(!strcmp(t, "1\n2\n3\n4\n4b\n5\n"), "the other taken after that", t, "1\n2\n3\n4\n4b\n5\n");
    free(t);
    blocks_free(p);
}

/* lines [at, at + n) of the AI's text from block k: yours after it, the states after it, everything taken in the end */
static void part(const char *what, const char *base, const char *yours, const char *ai, int k, int at, int n,
                 const char *want, const char *left, const char *end)
{
    char got[64], *t = strdup(yours);
    Blocks *p = blocks_new(base, ai);
    if (!p || !blocks_yours(p, yours))
        abort();
    Blocks *q = take_part(p, k, at, n, &t);
    check(q != NULL, what, "refused", want);
    if (q) {
        states(q, got);
        char *next = blocks_next(q);
        check(!strcmp(t, want), what, t, want);
        check(!strcmp(got, left), what, got, left);
        check(!strcmp(next, end), what, next, end);
        free(next);
    }
    free(t);
    blocks_free(p), blocks_free(q);
}

static void parts(void)
{
    part("an empty file, the middle", "", "", "1\n2\n3", 0, 1, 1, "2", "FF", "1\n2\n3");
    part("an empty file, the middle, a last line's end", "", "", "1\n2\n3\n", 0, 1, 1, "2\n", "FF", "1\n2\n3\n");
    part("an empty file, the start", "", "", "1\n2\n3", 0, 0, 2, "1\n2", "F", "1\n2\n3");
    part("an empty file, the end", "", "", "1\n2\n3", 0, 2, 1, "3", "F", "1\n2\n3");
    part("new lines, one of them", "a\nb\n", "a\nb\n", "a\n1\n2\n3\nb\n", 0, 2, 1, "a\n2\nb\n", "FF", "a\n1\n2\n3\nb\n");
    part("as many: line for line", "a\n1\n2\n3\nb", "a\n1\n2\n3\nb", "a\nx\ny\nz\nb", 0, 2, 1, "a\n1\ny\n3\nb", "FF", "a\nx\ny\nz\nb");
    part("more than before: yours stay", "a\n1\nb", "a\n1\nb", "a\nx\ny\nb", 0, 1, 1, "a\n1\nx\nb", "FF", "a\nx\ny\nb");
    part("fewer than before: yours stay", "a\n1\n2\n3\nb", "a\n1\n2\n3\nb", "a\nx\ny\nb", 0, 2, 1, "a\n1\n2\n3\ny\nb", "F", "a\nx\ny\nb");
    part("all of it", "a\n1\nb", "a\n1\nb", "a\nx\ny\nb", 0, 1, 2, "a\nx\ny\nb", "T", "a\nx\ny\nb");
    part("at the very end", "a", "mine\na", "a\n1\n2", 0, 2, 1, "mine\na\n2", "F", "mine\na\n1\n2");
    part("yours below, the rest above it", "a\n1\nb", "a\n1\nmine\nB", "a\nx\ny\nz\nb", 0, 1, 1, "a\n1\nx\nmine\nB", "FF", "a\nx\ny\nz\nmine\nB");
    part("the others stay", "a\nb\nc\nd", "a\nb\nmine\nd", "0\na\nb\nC\nd\n1\n2", 2, 5, 1, "a\nb\nmine\nd\n1", "FCF", "0\na\nb\nmine\nd\n1\n2");
    char *t = strdup("a\nb"), got[64];
    Blocks *p = blocks_new("a\nb", "a\n1\n2\n3\nb"), *q;
    check(!take_part(p, 0, 0, 1, &t) && !take_part(p, 0, 3, 2, &t) && !take_part(p, 0, 1, 0, &t) &&
          !take_part(p, 1, 1, 1, &t) && !take_part(p, 0, 2, 0x7fffffff, &t), "lines outside the block", "taken", "refused");
    q = take_part(p, 0, 2, 1, &t);
    blocks_dismiss(q, 0);
    check(!strcmp(blocks_ai(q), "a\n2\n3\nb"), "the rest above dismissed", blocks_ai(q), "a\n2\n3\nb");
    take(q, 0, &t);
    check(!strcmp(t, "a\n2\n3\nb"), "the rest below taken", t, "a\n2\n3\nb");
    blocks_yours(q, "a\n2\nb");
    states(q, got);
    check(!strcmp(got, "F"), "the rest below, then Ctrl+Z", got, "F");
    blocks_free(p), blocks_free(q);
    p = blocks_new("a\n1\nb", "a\nx\ny\nb");      /* you type the rest yourself: nothing left to take */
    strcpy(t, "a\n1\nb");
    q = take_part(p, 0, 1, 1, &t);
    blocks_yours(q, "a\n1\nx\ny\nb");
    states(q, got);
    check(!strcmp(got, "FS"), "the rest typed by you", got, "FS");
    blocks_free(p), blocks_free(q);
    free(t);
}

static void too_large(void)
{
    enum { N = 6000 };
    char *x = malloc(N * 8), *y = malloc(N * 8), *px = x, *py = y;
    for (int i = 0; i < N; i++)
        px += sprintf(px, "a%d\n", i), py += sprintf(py, "b%d\n", i);
    Blocks *p = blocks_new(x, y);
    int n;
    blocks_all(p, &n);
    char *t = strdup(x), *next = blocks_next(p);
    check(blocks_rough(p) && n == 1 && !take(p, 0, &t) && !strcmp(next, x), "too large: nothing to take", "", "");
    blocks_free(p);
    p = blocks_new(x, x);               /* typed far apart in a long file */
    check(p && blocks_yours(p, y) && !blocks_rough(p), "yours too large", "", "");
    free(x), free(y), free(t), free(next);
    blocks_free(p);
}

/* ---- random texts: few different lines, so many are equal. id: which line of base it is, -1 yours ---- */
typedef struct {
    int what[80], id[80], n;
} Lines;

static unsigned SEED = 1;

static int rnd(int n)
{
    SEED = SEED * 1103515245u + 12345u;
    return (int) ((SEED >> 16) % (unsigned) n);
}

static void edits(Lines *l, int many, int mine)     /* mine: lines nobody else has, from 1000 on */
{
    for (; many; many--) {
        int at = rnd(l->n + 1), way = rnd(3);
        if (way == 0 && l->n < 70) {
            memmove(l->what + at + 1, l->what + at, sizeof(int) * (size_t) (l->n - at));
            memmove(l->id + at + 1, l->id + at, sizeof(int) * (size_t) (l->n++ - at));
        } else if (at == l->n) {
            continue;
        } else if (way == 1 && l->n > 1) {
            l->n--;
            memmove(l->what + at, l->what + at + 1, sizeof(int) * (size_t) (l->n - at));
            memmove(l->id + at, l->id + at + 1, sizeof(int) * (size_t) (l->n - at));
            continue;
        }
        l->what[at] = mine ? mine + rnd(1000) : rnd(6);
        l->id[at] = -1;
    }
}

static char *text_of(const Lines *l)
{
    char *s = malloc((size_t) l->n * 6 + 1), *p = s;
    *p = 0;
    for (int i = 0; i < l->n; i++)
        p += sprintf(p, "%s%d", i ? "\n" : "", l->what[i]);
    return s;
}

static int mine_in(const char *t)       /* a sum over the lines only you have */
{
    int sum = 0;
    for (const char *p = t; p; p = strchr(p, '\n'), p = p ? p + 1 : NULL)
        sum += atoi(p) >= 1000 ? atoi(p) : 0;
    return sum;
}

static void random_texts(int rounds)
{
    long fit = 0, wrong = 0, all = 0, parted = 0;
    for (int r = 0; r < rounds; r++) {
        Lines b = { .n = 5 + rnd(40) }, y, a;
        for (int i = 0; i < b.n; i++)
            b.what[i] = rnd(6), b.id[i] = i;
        y = a = b;
        edits(&a, 1 + rnd(5), 0);
        char *tb = text_of(&b), *ta = text_of(&a), *ty = NULL, was[64], now[64];
        Blocks *p = blocks_new(tb, ta), *q = blocks_new(tb, ta);
        for (int step = 1 + rnd(4); step; step--) {     /* you type, pause, type */
            edits(&y, 1 + rnd(3), 1000);
            free(ty);
            ty = text_of(&y);
            if (!p || !q || !blocks_yours(p, ty) || !blocks_yours(q, ty))
                abort();
        }
        char *t = strdup(ty), *back = strdup(ty);
        int n;
        const Block *v = blocks_all(p, &n);
        for (int k = 0; k < n; k++) {
            all++;
            if (v[k].state != BLOCK_FITS)
                continue;
            fit++;
            int bad = 0;                /* are they the lines meant? */
            for (int i = 0; i < v[k].n[BLOCK_BASE]; i++)
                bad |= y.id[v[k].at[BLOCK_YOURS] + i] != v[k].at[BLOCK_BASE] + i;
            wrong += bad;
            check(!bad, "not the lines meant", ty, tb);
        }
        for (int k = 0; k < n; k++) {   /* a part of each, a part of the rest, ...: in the end the same as all of it */
            char *some = strdup(ty), *whole = blocks_next(p), *then;
            Blocks *part = NULL;
            for (int j = 0, m = n; j < 4; j++) {
                const Block *w = blocks_all(part ? part : p, &m);
                int i = j ? rnd(m) : k;
                if (w[i].state != BLOCK_FITS || !w[i].n[BLOCK_AI])
                    continue;
                int at = rnd(w[i].n[BLOCK_AI]), many = 1 + rnd(w[i].n[BLOCK_AI] - at);
                Blocks *more = take_part(part ? part : p, i, w[i].at[BLOCK_AI] + at, many, &some);
                if (!more)
                    abort();
                parted++;
                blocks_free(part);
                part = more;
                then = blocks_next(part);
                check(!strcmp(then, whole), "a part, then the rest", then, whole);
                check(!strcmp(blocks_ai(part), ta), "the AI's text after a part", blocks_ai(part), ta);
                check(mine_in(some) == mine_in(ty), "your lines all stay after a part", some, ty);
                free(then);
                states(part, was);
                blocks_yours(part, some);       /* what the window does after it: nothing changes */
                states(part, now);
                check(!strcmp(was, now), "a part, then the text as it is", now, was);
            }
            if (part) {
                for (int m, i = (blocks_all(part, &m), m - 1); i >= 0; i--)
                    take(part, i, &some);
                check(!strcmp(some, whole), "a part, then the rest one by one", some, whole);
            }
            blocks_free(part);
            free(some), free(whole);
        }
        states(p, was);
        char *next = blocks_next(p);
        check(mine_in(next) == mine_in(ty), "your lines all stay", next, ty);
        int again = 0;                  /* two that cancel each other out: the text as it was, taken or not */
        for (int k = 0; k < n; k++) {   /* one by one, from the start and from the end: the same */
            again |= take(p, k, &t) && !strcmp(t, ty);
            take(q, n - 1 - k, &back);
        }
        check(!strcmp(t, next), "taken from the start", t, next);
        check(!strcmp(back, next), "taken from the end", back, next);
        blocks_yours(p, ty);            /* Ctrl+Z all the way, then Ctrl+Y all the way */
        states(p, now);
        check(again || !strcmp(was, now), "after Ctrl+Z", now, was);
        blocks_yours(p, next);
        states(p, now);
        check(!strchr(now, 'F'), "after Ctrl+Y", now, was);
        blocks_free(q);
        q = blocks_new(tb, ta);         /* nothing typed: all of it taken is the AI's text; dismissed: base */
        free(back);
        back = blocks_next(q);
        check(!strcmp(back, ta), "all taken", back, ta);
        while (blocks_all(q, &n) && n)
            blocks_dismiss(q, rnd(n));
        check(!strcmp(blocks_ai(q), tb), "all dismissed", blocks_ai(q), tb);
        const Cmp *c = blocks_level(q);
        check(c->n_pair == b.n, "level again", "", "");
        blocks_free(p), blocks_free(q);
        free(tb), free(ty), free(ta), free(t), free(back), free(next);
        if (FAILED > 5)
            return;
    }
    printf("%d rounds: %ld blocks, %ld fit, %ld of them not the lines meant, %ld parts taken\n", rounds, all, fit, wrong, parted);
}

int main(int argc, char **argv)
{
    known_cases();
    undo_and_dismiss();
    parts();
    too_large();
    random_texts(argc > 1 ? atoi(argv[1]) : 20000);
    printf(FAILED ? "%d failed\n" : "all passed\n", FAILED);
    return FAILED != 0;
}
