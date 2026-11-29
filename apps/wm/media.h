/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The sound keys (volume up/down, mute, microphone) and the box that shows them. See media.c. */
#ifndef SLYNX_WM_MEDIA_H
#define SLYNX_WM_MEDIA_H

#include "slynx.h"

void media_start(SxApp *app);       /* grabs the keys */
int media_key(KeySym ks);           /* 1: it was one of them (handled) */
int media_fd(void);                 /* to wait on with X; media_ready when it can be read */
void media_ready(void);
int media_timeout_ms(void);         /* -1: nothing to wait for */
void media_tick(void);              /* hides the box when its time is up */
void media_theme_changed(void);
int media_message(const XClientMessageEvent *e);   /* 1: _SLYNX_OSD, shown */

#endif
