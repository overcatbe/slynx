/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's voices around its window: who's told of changes, the voice cues (voicewin.c) */
#ifndef AICOVESX_VOICEWIN_H
#define AICOVESX_VOICEWIN_H
#include "slynx.h"

/* told when a voice of a persona was added (was ""), renamed (persona.txt follows by itself) or went
 * into the trash (now ""): up to four listeners (main.c, the persona window) */
void voices_on_change(void (*changed)(const char *pdir, const char *was, const char *now));
void voices_tell(const char *pdir, const char *was, const char *now);   /* they're told */
void voice_cues_window(SxApp *app);             /* the how-to for S2 Pro voices, for every persona */

#endif
