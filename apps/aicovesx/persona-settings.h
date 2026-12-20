/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* ~/AIcoveSX/persona-settings.txt: what every persona reads besides its own prompt (persona-settings.c) */
#ifndef AICOVESX_PERSONA_SETTINGS_H
#define AICOVESX_PERSONA_SETTINGS_H
#include <stddef.h>

enum {
    PS_MEMORIES, PS_ABOUT_ME, PS_WORLD, PS_STYLE,       /* the line above the memories, then a title each (MEMORY_FILES' order) */
    PS_NO_EYES, PS_FILES, PS_KNOWLEDGE, PS_KNOWLEDGE_LONG, PS_STORY, PS_JOB,
    PS_WRITING, N_PS
};

const char *persona_setting(int which);               /* as the file has it now ("" emptied there); its line is missing: slynx's own */
void persona_settings_path(char *out, size_t n);
void persona_settings_ensure(void);                    /* the file made when there's none; lines it hasn't got yet added to it */

#endif
