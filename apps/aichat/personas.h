/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Callable AIcoveSX personas for AIchatSX (reads ~/AIcoveSX/personas, zero hardcoded names). */
#ifndef AICHAT_PERSONAS_H
#define AICHAT_PERSONAS_H
#include "slynx.h"

#define MOST_PERSONAS 100

typedef struct {
    char id[64], name[64];
} ChatPersona;

/* the ones "@name" and "@name@machine" in text call on this machine (here) */
int personas_called(const char *text, const char *user_name, const char *here, ChatPersona *out, int max);
/* 1: "@name@machine" in text is for a persona of another one, linked. has: is there one that name (k long) calls
 * on that machine (pc, len long)? */
int personas_elsewhere(const char *text, const char *here, int (*has)(const char *name, size_t k, const char *pc, size_t len));
/* 1: name (k long) calls one of these */
int persona_among(const ChatPersona *all, int n, const char *name, size_t k);
/* all that can be called, in AIcoveSX's order; id: what follows the @ */
int personas_list(const char *user_name, ChatPersona *out, int max);
int persona_call_ok(const char *call);      /* another machine says so: nothing in there but a name */
int persona_ask(SxApp *app, const ChatPersona *p, const char *chat,
                void (*done)(const ChatPersona *p, const char *answer, const char *why));
int persona_asked(void);     /* 1: one is answering */
void persona_picture(const ChatPersona *p, char *lora, size_t ln, char *trigger, size_t tn,
                     char *looks, size_t kn);
const char *persona_words(const char *text);
#endif
