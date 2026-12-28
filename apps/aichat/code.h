/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona writes code for slynxedit (code.c): the question for its model, and the new text out of the answer. Text in,
 * text out: no window, no files, no network */
#ifndef AICHAT_CODE_H
#define AICHAT_CODE_H

typedef struct {
    const char *name, *text;        /* the file's name (NULL, "": none yet); its text as it stands in the editor */
    int first, count;               /* the lines selected (from 0); count 0: none, the whole file */
    const char *chat, *about;       /* the last lines of the chat; the message that was clicked (NULL, "": none) */
    int room;                       /* bytes of the file the model may see (its context: about three to a token), 0: all.
                                     * More than that: with a selection the nearest lines, the eye only the changed places */
} CodeAsk;

/* the pencil: *rules go behind the persona's own prompt, *user is the question; malloc'd. 0 no memory */
int code_write(const CodeAsk *a, char **rules, char **user);
/* the eye: the changed places of `proposed`, and the file as it is, when there is room for it */
int code_check(const CodeAsk *a, const char *proposed, char **rules, char **user);
/* the complete new text of the file, malloc'd. NULL: none; *why says it for the user, NULL when the answer is only talk.
 * *words: what stood around the code, malloc'd ("" nothing). cut: the model stopped at its limit */
char *code_answer(const CodeAsk *a, const char *answer, int cut, char **words, const char **why);
int code_tokens(const CodeAsk *a);  /* how many the answer to the pencil may need */

#endif
