/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Notes on a chapter (Writing's Review): Check, which counts patterns without a model, a model's
 * answer read as notes, and where a quoted passage is in the text (notes.c). Never stored. */
#ifndef AICOVESX_NOTES_H
#define AICOVESX_NOTES_H
#include <stddef.h>

enum { NOTE_SLOP, NOTE_PATTERN, NOTE_CLICHE, NOTE_REPETITION, NOTE_CONTINUITY, NOTE_ERROR, NOTE_DIALOGUE, NOTE_PACING,
       NOTE_UNDERDEVELOPED, NOTE_GIVES_AWAY, NOTE_OTHER, NOTE_KINDS };
enum { NOTE_OPEN, NOTE_OUTDATED, NOTE_DONE, NOTE_DISMISSED };
extern const char *const NOTE_KIND_NAMES[NOTE_KINDS];   /* as the model writes them; N_() for the window */

typedef struct {
    int id, kind, status;
    int check;                      /* from Check (else from a review) */
    int placed;                     /* its words were found in the chapter */
    size_t at;                      /* where quote starts in the chapter file's text (bytes) */
    char *quote, *original;         /* as it is now, as it was */
    char *why, *suggestion;         /* suggestion "" none */
    char by[200];
} Note;

typedef struct {
    Note *v;
    int n;
} Notes;

void notes_free(Notes *l);
void note_clear(Note *n);
Note *notes_add(Notes *l, int kind, const char *quote, size_t quote_len, const char *why, const char *suggestion);

/* the patterns in text[from, to), in order; translated: for the window (else for a model) */
void notes_check(const char *text, size_t from, size_t to, int translated, Notes *out);
void notes_slop_path(char *out, size_t n);          /* writing/slop.txt, made the first time */

void notes_parse(const char *answer, Notes *out);   /* the <note> blocks in a model's answer */
/* where quote is in text, the place nearest to near: as it is, then with quotes, dashes and spaces evened out,
 * then (short ones) the most alike sentences. 0: not there */
int notes_find(const char *text, const char *quote, size_t near_, size_t *from, size_t *to);
int notes_place(const char *text, const Note *n, size_t *from, size_t *to);     /* 0: gone, or changed too much */
int notes_same(const char *now, size_t len, const char *original);      /* still about the same words */

#endif
