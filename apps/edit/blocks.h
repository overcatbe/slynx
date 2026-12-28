/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Texts compared line by line, and an AI's proposal for a text you go on typing in (blocks.c). Text in, blocks out:
 * no window, no files */
#ifndef SLYNXEDIT_BLOCKS_H
#define SLYNXEDIT_BLOCKS_H
#include <stddef.h>

typedef struct {
    const char *s;
    int len;
    unsigned h;
    size_t at;                          /* its first byte in the text */
} CmpLine;

/* t's lines, pointing into t (*out malloc'd); how many (1 for ""), -1 no memory */
int cmp_lines(const char *t, CmpLine **out);

/* two texts: lines only one of them has, between lines both have */
typedef struct {
    int at[2], n[2];                    /* from which line (from 0), how many, on the left and the right */
} CmpChange;

typedef struct {
    CmpChange *change;
    int n_change;
    int *pair[2], n_pair;               /* the lines in common: pair[0][k] on the left is pair[1][k] on the right */
    int rough;                          /* too much differs to go line by line: one change, start to end */
} Cmp;

int cmp_lines_compared(const CmpLine *a, int na, const CmpLine *b, int nb, Cmp *out);   /* 0 no memory */
void cmp_free(Cmp *c);

/* ---- a proposal: three texts. base: as the AI got it, ai: the AI's, yours: as it is now ---- */
enum { BLOCK_BASE, BLOCK_YOURS, BLOCK_AI };
enum {
    BLOCK_FITS,                         /* its lines are untouched in yours: it can be taken */
    BLOCK_CHANGED,                      /* you changed them meanwhile, or their place isn't certain */
    BLOCK_SAME,                         /* yours says already what the AI proposes */
    BLOCK_TAKEN                         /* taken before. Ctrl+Z in yours: it fits again */
};
typedef struct {
    int at[3], n[3];                    /* its lines in BLOCK_BASE, _YOURS, _AI (from 0); n 0: before line at */
    int state;
    int behind;                         /* the rest of a block taken in part: right behind the line above it, whatever
                                         * stands below that one */
} Block;
typedef struct Blocks Blocks;

/* a \r goes, as in the editor. yours is base until blocks_yours() says otherwise. NULL no memory */
Blocks *blocks_new(const char *base, const char *ai);
void blocks_free(Blocks *p);
int blocks_yours(Blocks *p, const char *yours);     /* the text as it is now, after every change; 0 no memory */
const Block *blocks_all(const Blocks *p, int *n);   /* in order; valid until the next blocks_yours or _dismiss */
int blocks_rough(const Blocks *p);                  /* too much differs: nothing can be taken */
const Cmp *blocks_level(const Blocks *p);           /* yours (left) against the AI's (right): to scroll them level */
const char *blocks_ai(const Blocks *p);             /* the AI's text, without what was dismissed */
/* block k into yours: put *text (malloc'd) in place of bytes [*from, *to), then blocks_yours(). 0: it doesn't fit */
int blocks_take(Blocks *p, int k, size_t *from, size_t *to, char **text);
/* only lines [at, at + n) of the AI's text, all inside block k: put *text in place of bytes [*from, *to). The proposal
 * as it is after that comes back, the rest of the block still offered (up to two blocks, those behind k count on);
 * p stays as it is, for Ctrl+Z. As many lines as the block replaces: each takes its counterpart's place. Else yours
 * stay, the AI's come behind them. NULL: it doesn't fit, or no memory */
Blocks *blocks_take_part(const Blocks *p, int k, int at, int n, size_t *from, size_t *to, char **text);
int blocks_dismiss(Blocks *p, int k);               /* the AI's text gets base's lines back, the block is gone; 0 taken, or no memory */
/* yours with every block that fits (malloc'd): the AI's text for the next question, yours its base. NULL no memory */
char *blocks_next(const Blocks *p);

#endif
