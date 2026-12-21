/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Writing window's Review tab: notes on the open chapter, from Check or a persona (review.c) */
#ifndef AICOVESX_REVIEW_H
#define AICOVESX_REVIEW_H
#include "writing.h"
#include "suggest.h"

typedef struct {
    WrProject *(*project)(void);
    const char *(*file)(void);          /* the chapter open ("" none) */
    char *(*text)(void);                /* its text as its file has it; all places are places in it */
    void (*save)(void);                 /* what was typed into its file first */
    void (*status)(const char *text);
    void (*relabel)(void);              /* the chapter list again (· 3 notes) */
    int (*suggest)(Sug *s, int n);      /* changes for the open chapter: how many went in */
    int (*selection)(size_t *from, size_t *to);
    void (*select)(size_t from, size_t to);     /* in view */
    /* the dotted lines: set (unseen: followed, not drawn; now: the one looked at, -1 none), and where they are now */
    void (*marks_set)(size_t (*spans)[2], const unsigned char *unseen, int n, int now);
    int (*marks_get)(size_t (*spans)[2], int max);
    void (*show_tab)(int review);       /* Review, or Talk */
} ReviewHost;

void review_init(SxApp *app, SxWindow *win, const ReviewHost *host);
void review_place(int x, int y, int w, int h);
void review_show(int on);
void review_run(const char *name, const char *style, const char *prompt);   /* a review template */
int review_busy(void);
int review_open(const char *file);      /* how many notes are open in a chapter of this project */
void review_leave(void);                /* before another text comes into the editor: the notes as they are now */
void review_chapter_changed(void);      /* the open chapter's notes, on their places */
void review_typed(void);                /* after a pause: notes whose passage changed too much are outdated */
void review_drop(const char *file);     /* the chapter is deleted */
void review_close(void);                /* a review coming stops, the notes are gone */

#endif
