/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Callable AIcoveSX personas for AIchatSX (reads ~/AIcoveSX/personas, zero hardcoded names). */
#ifndef AICHAT_PERSONAS_H
#define AICHAT_PERSONAS_H
#include "slynx.h"

typedef struct {
    char id[64], name[64];
} ChatPersona;

int personas_called(const char *text, const char *user_name, ChatPersona *out, int max);
int persona_ask(SxApp *app, const ChatPersona *p, const char *chat,
                void (*done)(const ChatPersona *p, const char *answer, const char *why));
void persona_picture(const ChatPersona *p, char *lora, size_t ln, char *trigger, size_t tn,
                     char *looks, size_t kn);
const char *persona_words(const char *text);
char *persona_no_commands(const char *text);
#endif
