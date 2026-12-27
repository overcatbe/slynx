/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Linking AIchatSX windows across the machines set in slynxsys → AI → Machines. */
#ifndef AICHAT_LINK_H
#define AICHAT_LINK_H
#include "slynx.h"

const char *link_here(void);                /* local short hostname */
void link_start(SxApp *app, void (*changed)(void), void (*got)(const char *peer, const char *json),
                void (*subscribed)(void));
void link_reload(void);                     /* re-read slynxsys → AI → Machines */
int link_subscribe(int fd);                 /* incoming aichatsx --stream subscriber */
void link_send(SxJson *line);               /* takes ownership of line */
int link_heard(void);                   /* how many linked windows listen */
int link_up(char *out, size_t n);           /* connected machines, comma-separated; count */
void link_stop(void);
int link_stream(void);                      /* aichatsx --stream (over ssh, read-only) */
#endif
