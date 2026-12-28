/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The socket slynxedit answers the chat beside it on (aichatsx --code), only while AI mode was on: a JSON line in,
 * "1" or "0" and a text out. Only this user's programs reach it */
#ifndef SLYNXEDIT_SERVE_H
#define SLYNXEDIT_SERVE_H
#include "slynx.h"

/* the answer (malloc'd or NULL); *ok: 1 done */
typedef char *(*ServeAsked)(const SxJson *ask, int *ok);

int serve_start(SxApp *app, ServeAsked asked);      /* slynxedit-<pid>.sock; again: nothing. 0: it can't be */
void serve_stop(void);
#endif
