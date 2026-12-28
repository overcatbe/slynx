/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Writing window's talk: a persona reads the open chapter and talks about it (talk.c) */
#ifndef AICOVESX_TALK_H
#define AICOVESX_TALK_H
#include "persona.h"
#include "writing.h"
#include "suggest.h"

typedef struct {
    WrProject *(*project)(void);        /* the story shown (NULL none) */
    const char *(*file)(void);          /* its chapter in the editor ("" none) */
    void (*save)(void);                 /* what was typed into its file first */
    void (*status)(const char *text);
    SxWidget *editor;
    char *(*text)(void);                /* the chapter as its file has it (changes waiting left out) */
    size_t (*to_file)(size_t at);       /* a place in the editor as a place in that text */
    int (*suggest)(Sug *s, int n);      /* changes for the open chapter: how many went in */
    void (*review)(const char *name, const char *style, const char *prompt);    /* a review template was run */
} TalkHost;

void talk_init(SxApp *app, SxWindow *win, const TalkHost *host);   /* its widgets, in win */
void talk_place(int x, int y, int w, int h);
void talk_show(int on);
int talk_shown(void);                   /* as it was left (remembered) */
void talk_widgets(int on);              /* its widgets shown or not (the Memory tab instead), nothing kept */
void talk_project_changed(void);        /* its persona */
void talk_chapter_changed(void);        /* its talk (once an answer coming is in) */
int talk_key(KeySym ks, unsigned state);    /* Enter in its box sends: 1 taken */
/* for Review, which asks the same persona */
const Persona *talk_persona(void);      /* the one chosen (NULL none) */
int talk_think(void);
int talk_busy(void);
size_t talk_room(void);                 /* how much of a chapter fits into a request (bytes) */
/* the system prompt with text[from, to) as the chapter and without the rules for a <rewrite>; malloc'd */
char *talk_system(const char *text, size_t from, size_t to);
int talk_review_template(const char **name, const char **style, const char **prompt);  /* the first; 0 none */
void talk_add(const char *file, const char *content, const char *shown, const char *who);  /* an answer into the open chapter's talk */
void talk_ask(const char *text);        /* into the box, the keyboard there */
/* what the window keeps (its file: talk.c); "" when it isn't there */
void talk_state_get(const char *key, char *out, size_t n);
void talk_state_put(const char *key, const char *value);
void talk_close(void);                  /* an answer coming stops; the widgets go with the window */

#endif
