/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The phone: slynxdroid (apps/droid) serves the page, this window is its chat. Started as a child with one end of a
 * socketpair as fd 3, a line of JSON each way, so nothing else can get at it. Off by default (aichat: droid). */
#ifndef AICHAT_DROID_H
#define AICHAT_DROID_H
#include "slynx.h"

/* hello: it was started, everything there is to be sent. got: a line from it */
void droid_start(SxApp *app, const char *self, void (*hello)(void), void (*got)(const SxJson *j));
void droid_reload(void);        /* the setting changed */
void droid_stop(void);
int droid_on(void);             /* 1: it runs */
void droid_send(SxJson *j);     /* takes j */
#endif
