/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Texts compared line by line: the longest run of lines both have in common; what's not in it differs.
 *
 * A proposal has three texts. What the AI wants is base against its text, what you typed is base against yours: two
 * texts alone can't tell a line you added from one the AI wants gone. Where base's lines are in yours is followed from
 * change to change, never searched: the same lines may stand in another function too. */
#include <stdlib.h>
#include <string.h>
#include "blocks.h"

#define CMP_MAX_CELLS (16u << 20)       /* lines × lines worked out (a byte each); more: all of it differs */

int cmp_lines(const char *t, CmpLine **out)
{
    int n = 1;
    for (const char *p = t; *p; p++)
        n += *p == '\n';
    CmpLine *v = calloc((size_t) n, sizeof *v);
    if (!v)
        return -1;
    const char *p = t;
    for (int i = 0; i < n; i++) {
        const char *e = strchr(p, '\n');
        int len = e ? (int) (e - p) : (int) strlen(p);
        unsigned h = 2166136261u;
        for (int k = 0; k < len; k++)
            h = (h ^ (unsigned char) p[k]) * 16777619u;
        v[i] = (CmpLine) { p, len, h, (size_t) (p - t) };
        p = e ? e + 1 : p + len;
    }
    *out = v;
    return n;
}

static int same(const CmpLine *a, const CmpLine *b)
{
    return a->h == b->h && a->len == b->len && !memcmp(a->s, b->s, (size_t) a->len);
}

/* which ways are open from a cell without losing a line in common */
enum { BOTH = 1, LEFT = 2, RIGHT = 4 };     /* both have the line; the left's differs; the right's differs */

/* the way through the cells, the first of the three that is open each time: to[i], the right's line for the
 * left's line i, else -1 */
static void walk(const unsigned char *way, int n, int m, const int first[3], int *to)
{
    int i = 0, j = 0;
    while (i < n && j < m) {
        int w = way[(size_t) i * (size_t) m + (size_t) j], k = 0;
        while (k < 2 && !(w & first[k]))
            k++;
        if (first[k] == BOTH)
            to[i++] = j++;
        else if (first[k] == LEFT)
            i++;
        else
            j++;
    }
}

/* to[i]: the line of b that line i of a is, else -1. certain: only where every longest run says the same (of two equal
 * lines one was deleted: which one?). 1, 2 too much differs (none between the same start and end), 0 no memory */
static int match(const CmpLine *a, int na, const CmpLine *b, int nb, int certain, int *to)
{
    int p = 0, q = 0, res = 1;          /* the same at the start and at the end: not worked out */
    while (p < na && p < nb && same(&a[p], &b[p]))
        p++;
    while (q < na - p && q < nb - p && same(&a[na - 1 - q], &b[nb - 1 - q]))
        q++;
    if (certain && (na - p - q || nb - p - q)) {
        /* what differs could sit further up or down among equal lines: some of the start and end with it */
        int more = na - p - q > nb - p - q ? na - p - q : nb - p - q;
        more = more < 32 ? 32 : more;
        while (more && (double) (na - p - q + 2 * more) * (nb - p - q + 2 * more) > CMP_MAX_CELLS)
            more /= 2;
        p = p > more ? p - more : 0;
        q = q > more ? q - more : 0;
    }
    int n = na - p - q, m = nb - p - q;
    for (int i = 0; i < na; i++)
        to[i] = i < p ? i : i >= na - q ? i - na + nb : -1;
    if (!n || !m)
        return 1;
    if ((size_t) n * (size_t) m > CMP_MAX_CELLS)
        return 2;
    unsigned char *way = malloc((size_t) n * (size_t) m);
    int *row = calloc((size_t) (m + 1) * 2, sizeof *row), *other = malloc((size_t) n * sizeof *other);
    if (!way || !row || !other) {
        res = 0;
        goto done;
    }
    int *now = row, *below = row + m + 1;       /* the row worked out last is the one under this */
    for (int i = n - 1; i >= 0; i--) {
        now[m] = 0;
        for (int j = m - 1; j >= 0; j--) {
            int eq = same(&a[p + i], &b[p + j]);
            int v = eq ? below[j + 1] + 1 : below[j] >= now[j + 1] ? below[j] : now[j + 1];
            way[(size_t) i * (size_t) m + (size_t) j] =
                (unsigned char) ((eq ? BOTH : 0) | (below[j] == v ? LEFT : 0) | (now[j + 1] == v ? RIGHT : 0));
            now[j] = v;
        }
        int *t = now;
        now = below, below = t;
    }
    for (int i = 0; i < n; i++)
        other[i] = -1;
    if (certain) {                      /* the two outermost ways: every other one lies between them */
        walk(way, n, m, (const int[]) { LEFT, BOTH, RIGHT }, to + p);
        walk(way, n, m, (const int[]) { RIGHT, BOTH, LEFT }, other);
    } else {
        walk(way, n, m, (const int[]) { BOTH, LEFT, RIGHT }, to + p);
    }
    for (int i = 0; i < n; i++)
        to[p + i] = to[p + i] < 0 || (certain && other[i] != to[p + i]) ? -1 : to[p + i] + p;
done:
    free(way);
    free(row);
    free(other);
    return res;
}

int cmp_lines_compared(const CmpLine *a, int na, const CmpLine *b, int nb, Cmp *out)
{
    int least = na < nb ? na : nb;
    *out = (Cmp) { 0 };
    int *to = malloc(((size_t) na + 1) * sizeof *to), ok = to ? match(a, na, b, nb, 0, to) : 0;
    out->change = calloc((size_t) least + 2, sizeof *out->change);  /* at most one before, between and after the pairs */
    out->pair[0] = malloc(((size_t) least + 1) * sizeof(int));
    out->pair[1] = malloc(((size_t) least + 1) * sizeof(int));
    if (!ok || !out->change || !out->pair[0] || !out->pair[1]) {
        free(to);
        cmp_free(out);
        return 0;
    }
    out->rough = ok == 2;
    for (int i = 0, j = 0; i < na || j < nb; i++, j++) {
        CmpChange c = { { i, j }, { 0, 0 } };
        while (i < na && to[i] < 0)
            i++, c.n[0]++;
        c.n[1] = (i < na ? to[i] : nb) - j;
        j += c.n[1];
        if (c.n[0] || c.n[1])
            out->change[out->n_change++] = c;
        if (i < na)
            out->pair[0][out->n_pair] = i, out->pair[1][out->n_pair++] = j;
    }
    free(to);
    return 1;
}

void cmp_free(Cmp *c)
{
    free(c->change);
    free(c->pair[0]);
    free(c->pair[1]);
    *c = (Cmp) { 0 };
}

/* ---- a proposal ---- */
typedef struct {
    char *s;
    CmpLine *line;
    int n;
} Text;

typedef struct {                        /* yours before or after a block was taken: seen again, it was Ctrl+Z or Ctrl+Y */
    unsigned long long hash;
    char *taken;                        /* a byte per block */
    int *to;
} Snap;

#define SNAPS 200                       /* the oldest go */

struct Blocks {
    Text t[3];                          /* BLOCK_BASE, _YOURS, _AI */
    int *to;                            /* base's lines in yours, -1 not there (or another line instead) */
    Block *v;
    int n, rough;
    Snap *snap;
    int n_snap;
    Cmp level;
};

static unsigned long long text_hash(const char *s)
{
    unsigned long long h = 14695981039346656037ull;
    for (; *s; s++)
        h = (h ^ (unsigned char) *s) * 1099511628211ull;
    return h;
}

static void text_free(Text *t)
{
    free(t->s);
    free(t->line);
    *t = (Text) { 0 };
}

static int text_own(Text *t, char *s)   /* s is t's now */
{
    *t = (Text) { .s = s };
    t->n = s ? cmp_lines(s, &t->line) : -1;
    if (t->n < 0)
        text_free(t);
    return t->s != NULL;
}

static int text_set(Text *t, const char *s)
{
    char *own = malloc(strlen(s) + 1), *o = own;
    if (own) {
        for (; *s; s++)
            if (*s != '\r')
                *o++ = *s;
        *o = 0;
    }
    return text_own(t, own);
}

/* lines [at, at + n) without the last one's end */
static const char *lines_of(const Text *t, int at, int n, size_t *len)
{
    const CmpLine *l = &t->line[at + n - 1];
    *len = l->at + (size_t) l->len - t->line[at].at;
    return t->s + t->line[at].at;
}

/* what makes n lines from at in t into the many lines of src from there: these bytes out, that text in */
static char *lines_put(const Text *t, int at, int n, const Text *src, int there, int many, size_t *from, size_t *to)
{
    size_t len = 0, k = 0;
    const char *s = many ? lines_of(src, there, many, &len) : "";
    char *put = malloc(len + 2);
    if (!put)
        return NULL;
    if (n) {
        const char *old = lines_of(t, at, n, to);
        *from = (size_t) (old - t->s);
        *to += *from;
        if (!many && at + n < t->n)     /* none for them: a line's end goes too */
            ++*to;
        else if (!many && *from)
            --*from;
    } else if (at < t->n) {             /* before that line */
        *from = *to = t->line[at].at;
    } else {                            /* after the last one */
        *from = *to = strlen(t->s);
        if (many)
            put[k++] = '\n';
    }
    memcpy(put + k, s, len);
    k += len;
    if (many && !n && at < t->n)
        put[k++] = '\n';
    put[k] = 0;
    return put;
}

/* t with bytes [from, to) replaced by put (freed) */
static char *spliced(const char *t, size_t from, size_t to, char *put)
{
    size_t n = strlen(t), k = put ? strlen(put) : 0;
    char *s = put ? malloc(n - (to - from) + k + 1) : NULL;
    if (s) {
        memcpy(s, t, from);
        memcpy(s + from, put, k);
        memcpy(s + from + k, t + to, n - to + 1);
    }
    free(put);
    return s;
}

Blocks *blocks_new(const char *base, const char *ai)
{
    Blocks *p = calloc(1, sizeof *p);
    Cmp c = { 0 };
    if (!p || !text_set(&p->t[BLOCK_BASE], base) || !text_set(&p->t[BLOCK_AI], ai) ||
        !cmp_lines_compared(p->t[BLOCK_BASE].line, p->t[BLOCK_BASE].n, p->t[BLOCK_AI].line, p->t[BLOCK_AI].n, &c) ||
        !(p->v = calloc((size_t) c.n_change + 1, sizeof *p->v)) ||
        !(p->to = malloc((size_t) p->t[BLOCK_BASE].n * sizeof *p->to)) || !(p->snap = calloc(SNAPS, sizeof *p->snap)))
        goto no;
    p->n = c.n_change;
    p->rough = c.rough;
    for (int k = 0; k < p->n; k++) {
        p->v[k].at[BLOCK_BASE] = c.change[k].at[0], p->v[k].n[BLOCK_BASE] = c.change[k].n[0];
        p->v[k].at[BLOCK_AI] = c.change[k].at[1], p->v[k].n[BLOCK_AI] = c.change[k].n[1];
    }
    for (int i = 0; i < p->t[BLOCK_BASE].n; i++)
        p->to[i] = i;
    if (!text_set(&p->t[BLOCK_YOURS], base) || !blocks_yours(p, base))
        goto no;
    cmp_free(&c);
    return p;
no:
    cmp_free(&c);
    blocks_free(p);
    return NULL;
}

static void snap_drop(Blocks *p, int i)
{
    free(p->snap[i].taken);
    free(p->snap[i].to);
    memmove(&p->snap[i], &p->snap[i + 1], (size_t) (--p->n_snap - i) * sizeof *p->snap);
}

void blocks_free(Blocks *p)
{
    if (!p)
        return;
    for (int i = 0; i < 3; i++)
        text_free(&p->t[i]);
    cmp_free(&p->level);
    while (p->n_snap)
        snap_drop(p, p->n_snap - 1);
    free(p->snap);
    free(p->to);
    free(p->v);
    free(p);
}

/* are lines [at, at + n) of t the many lines of src from there? */
static int lines_same(const Text *t, int at, int n, const Text *src, int there, int many)
{
    if (n != many)
        return 0;
    for (int k = 0; k < n; k++)
        if (!same(&t->line[at + k], &src->line[there + k]))
            return 0;
    return 1;
}

static void line_add(char **o, int *first, const CmpLine *l)
{
    if (!*first)
        *(*o)++ = '\n';
    *first = 0;
    memcpy(*o, l->s, (size_t) l->len);
    *o += l->len;
}

/* a text (BLOCK_BASE or _YOURS) with the AI's lines for the blocks in that state. malloc'd, NULL no memory */
static char *text_with(const Blocks *p, int side, int state)
{
    const Text *t = &p->t[side], *ai = &p->t[BLOCK_AI];
    char *s = malloc(strlen(t->s) + strlen(ai->s) + 2), *o = s;
    int first = 1, i = 0;
    if (!s)
        return NULL;
    for (int k = 0; k <= p->n; k++) {
        const Block *b = &p->v[k];
        if (k < p->n && b->state != state)
            continue;
        for (int end = k < p->n ? b->at[side] : t->n; i < end; i++)
            line_add(&o, &first, &t->line[i]);
        for (int j = 0; k < p->n && j < b->n[BLOCK_AI]; j++)
            line_add(&o, &first, &ai->line[b->at[BLOCK_AI] + j]);
        i += k < p->n ? b->n[side] : 0;
    }
    *o = 0;
    return s;
}

/* where b is in yours, and whether it can be taken there. The lines around a block are never another block's */
static void place(Blocks *p, Block *b)
{
    const Text *base = &p->t[BLOCK_BASE], *yours = &p->t[BLOCK_YOURS], *ai = &p->t[BLOCK_AI];
    int *to = p->to, at = b->at[BLOCK_BASE], n = b->n[BLOCK_BASE], many = b->n[BLOCK_AI];
    int i = at - 1, j = at + n;         /* the nearest lines around it that yours has too */
    while (i >= 0 && to[i] < 0)
        i--;
    while (j < base->n && to[j] < 0)
        j++;
    int from = i < 0 ? 0 : to[i] + 1, end = j < base->n ? to[j] : yours->n, beside = i == at - 1 && j == at + n;
    b->at[BLOCK_YOURS] = from;
    b->n[BLOCK_YOURS] = end - from;
    if (b->state == BLOCK_TAKEN) {
        if (!beside || !lines_same(yours, from, end - from, base, at, n))
            return;
        for (int k = 0; k < n; k++)     /* its old lines back in place: not taken any more */
            to[at + k] = from + k;
    }
    int fits = n ? to[at] >= 0 : beside && from == end;
    for (int k = 1; k < n && fits; k++)
        fits = to[at + k] == to[at] + k;
    b->state = fits ? BLOCK_FITS : many == 0 && from == end ? BLOCK_SAME : BLOCK_CHANGED;
    if (fits && n)
        b->at[BLOCK_YOURS] = to[at], b->n[BLOCK_YOURS] = n;
    int only_yours = beside || !b->behind;      /* else a line another block put there could look the same */
    for (int f = from; !fits && many && only_yours && f + many <= end; f++)   /* the AI's lines there already, among yours? */
        if (lines_same(yours, f, many, ai, b->at[BLOCK_AI], many)) {
            b->at[BLOCK_YOURS] = f, b->n[BLOCK_YOURS] = many;
            b->state = BLOCK_SAME;
            break;
        }
    if (b->state == BLOCK_CHANGED && b->behind && i == at - 1) {
        b->n[BLOCK_YOURS] = 0;
        b->state = BLOCK_FITS;
    }
}

/* base's lines in t, the next yours: those yours had, followed; then those that are back. malloc'd, NULL no memory */
static int *followed(const Blocks *p, const Text *t)
{
    const Text *base = &p->t[BLOCK_BASE], *yours = &p->t[BLOCK_YOURS];
    Text now;                           /* base with what was taken, as yours has it */
    if (!text_own(&now, text_with(p, BLOCK_BASE, BLOCK_TAKEN)))
        return NULL;
    int *step = malloc((size_t) yours->n * sizeof *step), *back = malloc((size_t) now.n * sizeof *back);
    int *to = malloc((size_t) base->n * sizeof *to);
    if (!step || !back || !to || !match(yours->line, yours->n, t->line, t->n, 1, step) ||
        !match(now.line, now.n, t->line, t->n, 1, back)) {
        free(to);
        to = NULL;
        goto done;
    }
    for (int i = 0; i < base->n; i++)
        to[i] = p->to[i] < 0 ? -1 : step[p->to[i]];
    int next = t->n, moved = now.n - base->n;
    for (int i = base->n - 1, k = p->n - 1; i >= 0; i--) {      /* from the end */
        while (k >= 0 && p->v[k].at[BLOCK_BASE] > i)            /* a taken one with no lines in base */
            moved -= p->v[k].state == BLOCK_TAKEN ? p->v[k].n[BLOCK_AI] - p->v[k].n[BLOCK_BASE] : 0, k--;
        int in = k >= 0 && p->v[k].state == BLOCK_TAKEN && i < p->v[k].at[BLOCK_BASE] + p->v[k].n[BLOCK_BASE];
        if (to[i] < 0 && !in && back[i + moved] >= 0 && back[i + moved] < next) {
            int prev = i - 1;           /* only between the ones it stands between */
            while (prev >= 0 && to[prev] < 0)
                prev--;
            if (prev < 0 || to[prev] < back[i + moved])
                to[i] = back[i + moved];
        }
        next = to[i] >= 0 ? to[i] : next;
    }
done:
    free(step);
    free(back);
    text_free(&now);
    return to;
}

/* yours as it is, with its hash; no memory: only Ctrl+Z knows less */
static void snap_add(Blocks *p, unsigned long long hash)
{
    if (p->n_snap == SNAPS)
        snap_drop(p, 0);
    size_t n = (size_t) p->t[BLOCK_BASE].n * sizeof(int);
    Snap s = { hash, malloc((size_t) p->n + 1), malloc(n) };
    if (!s.taken || !s.to) {
        free(s.taken);
        free(s.to);
        return;
    }
    for (int k = 0; k < p->n; k++)
        s.taken[k] = p->v[k].state == BLOCK_TAKEN;
    memcpy(s.to, p->to, n);
    p->snap[p->n_snap++] = s;
}

int blocks_yours(Blocks *p, const char *text)
{
    Text t;
    Cmp level;
    const Text *ai = &p->t[BLOCK_AI];
    if (!text_set(&t, text))
        return 0;
    unsigned long long hash = text_hash(t.s);
    int i = p->n_snap - 1, *to = NULL;
    while (i >= 0 && p->snap[i].hash != hash)
        i--;
    if (i >= 0) {
        if ((to = malloc((size_t) p->t[BLOCK_BASE].n * sizeof *to)))
            memcpy(to, p->snap[i].to, (size_t) p->t[BLOCK_BASE].n * sizeof *to);
    } else {
        to = followed(p, &t);
    }
    if (!to || !cmp_lines_compared(t.line, t.n, ai->line, ai->n, &level)) {
        free(to);
        text_free(&t);
        return 0;
    }
    text_free(&p->t[BLOCK_YOURS]);
    p->t[BLOCK_YOURS] = t;
    free(p->to);
    p->to = to;
    cmp_free(&p->level);
    p->level = level;
    for (int k = 0; k < p->n; k++) {
        if (i >= 0)
            p->v[k].state = p->snap[i].taken[k] ? BLOCK_TAKEN : BLOCK_FITS;
        place(p, &p->v[k]);
    }
    return 1;
}

const Block *blocks_all(const Blocks *p, int *n)
{
    *n = p->n;
    return p->v;
}

int blocks_rough(const Blocks *p)
{
    return p->rough;
}

const Cmp *blocks_level(const Blocks *p)
{
    return &p->level;
}

const char *blocks_ai(const Blocks *p)
{
    return p->t[BLOCK_AI].s;
}

static char *put_of(const Blocks *p, const Block *b, size_t *from, size_t *to)
{
    return lines_put(&p->t[BLOCK_YOURS], b->at[BLOCK_YOURS], b->n[BLOCK_YOURS],
                     &p->t[BLOCK_AI], b->at[BLOCK_AI], b->n[BLOCK_AI], from, to);
}

int blocks_take(Blocks *p, int k, size_t *from, size_t *to, char **text)
{
    if (k < 0 || k >= p->n || p->rough || p->v[k].state != BLOCK_FITS || !(*text = put_of(p, &p->v[k], from, to)))
        return 0;
    Text *yours = &p->t[BLOCK_YOURS], t;
    if (!text_own(&t, spliced(yours->s, *from, *to, strdup(*text)))) {
        free(*text);
        *text = NULL;
        return 0;
    }
    Block *b = &p->v[k];
    snap_add(p, text_hash(yours->s));
    for (int i = 0; i < p->t[BLOCK_BASE].n; i++)        /* its lines aren't base's any more, those below move */
        if (i >= b->at[BLOCK_BASE] && i < b->at[BLOCK_BASE] + b->n[BLOCK_BASE])
            p->to[i] = -1;
        else if (p->to[i] >= b->at[BLOCK_YOURS] + b->n[BLOCK_YOURS])
            p->to[i] += b->n[BLOCK_AI] - b->n[BLOCK_YOURS];
    b->state = BLOCK_TAKEN;
    snap_add(p, text_hash(t.s));
    text_free(yours);
    *yours = t;
    return 1;
}

/* p with block k cut in two around the lines taken. Those are in all three texts from now on: a new base, where they
 * stand beside the lines of base that are still to be replaced */
Blocks *blocks_take_part(const Blocks *p, int k, int at, int n, size_t *from, size_t *to, char **text)
{
    if (k < 0 || k >= p->n || p->rough || p->v[k].state != BLOCK_FITS || n < 1 || at < p->v[k].at[BLOCK_AI] ||
        n > p->v[k].at[BLOCK_AI] + p->v[k].n[BLOCK_AI] - at)
        return NULL;
    const Block b = p->v[k];
    const Text *base = &p->t[BLOCK_BASE], *yours = &p->t[BLOCK_YOURS], *ai = &p->t[BLOCK_AI];
    int before = at - b.at[BLOCK_AI], after = b.n[BLOCK_AI] - before - n, all = !before && !after;
    int empty = yours->n == 1 && !yours->line[0].len && b.n[BLOCK_BASE] == 1;   /* its one line isn't one to keep */
    int skip = empty ? 0 : b.n[BLOCK_BASE] == b.n[BLOCK_AI] ? before : b.n[BLOCK_BASE];     /* lines above them */
    int gone = empty ? 1 : b.n[BLOCK_BASE] == b.n[BLOCK_AI] ? n : 0;    /* lines whose place they take */
    int put = b.at[BLOCK_BASE] + skip, here = b.at[BLOCK_YOURS] + skip, many = n - gone;
    size_t f, e;
    Blocks *q = calloc(1, sizeof *q);
    *text = NULL;
    if (!q || !text_set(&q->t[BLOCK_AI], ai->s) || !(q->snap = calloc(SNAPS, sizeof *q->snap)) ||
        !(q->v = calloc((size_t) p->n + 2, sizeof *q->v)))
        goto no;
    if (all) {                          /* nothing is left of it: taken as ever */
        q->n = p->n;
        memcpy(q->v, p->v, (size_t) p->n * sizeof *q->v);
        if (!text_set(&q->t[BLOCK_BASE], base->s) || !text_set(&q->t[BLOCK_YOURS], yours->s) ||
            !(q->to = malloc((size_t) base->n * sizeof *q->to)))
            goto no;
        memcpy(q->to, p->to, (size_t) base->n * sizeof *q->to);
        if (!blocks_take(q, k, from, to, text) ||
            !cmp_lines_compared(q->t[BLOCK_YOURS].line, q->t[BLOCK_YOURS].n, ai->line, ai->n, &q->level))
            goto no;
        for (int i = 0; i < q->n; i++)
            place(q, &q->v[i]);
        return q;
    }
    char *more = lines_put(base, put, gone, ai, at, n, &f, &e);
    if (!text_own(&q->t[BLOCK_BASE], spliced(base->s, f, e, more)) ||
        !(*text = lines_put(yours, here, gone, ai, at, n, from, to)) ||
        !text_own(&q->t[BLOCK_YOURS], spliced(yours->s, *from, *to, strdup(*text))) ||
        !(q->to = malloc((size_t) q->t[BLOCK_BASE].n * sizeof *q->to)) ||
        !cmp_lines_compared(q->t[BLOCK_YOURS].line, q->t[BLOCK_YOURS].n, ai->line, ai->n, &q->level))
        goto no;
    for (int i = 0; i < q->t[BLOCK_BASE].n; i++) {
        int was = i < put ? i : i - many;       /* the line of the old base */
        if (i >= put && i < put + n)
            q->to[i] = here + i - put;
        else
            q->to[i] = p->to[was] + (p->to[was] >= here + gone ? many : 0);
    }
    for (int i = 0; i < p->n; i++) {
        Block c = p->v[i];
        if (i > k)
            c.at[BLOCK_BASE] += many;
        if (i != k) {
            q->v[q->n++] = c;
            continue;
        }
        c.n[BLOCK_BASE] = skip, c.n[BLOCK_AI] = before;
        if (skip || before)
            q->v[q->n++] = c;
        c.at[BLOCK_BASE] = put + n, c.n[BLOCK_BASE] = b.n[BLOCK_BASE] - skip - gone;
        c.at[BLOCK_AI] = at + n, c.n[BLOCK_AI] = after;
        c.behind = !c.n[BLOCK_BASE];
        if (c.n[BLOCK_BASE] || after)
            q->v[q->n++] = c;
    }
    for (int i = 0; i < q->n; i++)
        place(q, &q->v[i]);
    snap_add(q, text_hash(q->t[BLOCK_YOURS].s));
    return q;
no:
    free(*text);
    *text = NULL;
    blocks_free(q);
    return NULL;
}

int blocks_dismiss(Blocks *p, int k)
{
    if (k < 0 || k >= p->n || p->v[k].state == BLOCK_TAKEN)
        return 0;
    const Block b = p->v[k];
    size_t from, to;
    Text t;
    Cmp level;
    char *put = lines_put(&p->t[BLOCK_AI], b.at[BLOCK_AI], b.n[BLOCK_AI],
                          &p->t[BLOCK_BASE], b.at[BLOCK_BASE], b.n[BLOCK_BASE], &from, &to);
    if (!text_own(&t, spliced(p->t[BLOCK_AI].s, from, to, put)))
        return 0;
    if (!cmp_lines_compared(p->t[BLOCK_YOURS].line, p->t[BLOCK_YOURS].n, t.line, t.n, &level)) {
        text_free(&t);
        return 0;
    }
    text_free(&p->t[BLOCK_AI]);
    p->t[BLOCK_AI] = t;
    cmp_free(&p->level);
    p->level = level;
    p->n--;
    for (int i = k; i < p->n; i++) {
        p->v[i] = p->v[i + 1];
        p->v[i].at[BLOCK_AI] += b.n[BLOCK_BASE] - b.n[BLOCK_AI];
    }
    for (int i = p->n_snap - 1; i >= 0; i--)
        if (p->snap[i].taken[k])        /* taken and put back: that can't come again */
            snap_drop(p, i);
        else
            memmove(p->snap[i].taken + k, p->snap[i].taken + k + 1, (size_t) (p->n - k));
    return 1;
}

char *blocks_next(const Blocks *p)
{
    return text_with(p, BLOCK_YOURS, p->rough ? -1 : BLOCK_FITS);
}
