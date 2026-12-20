/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The user's mails for a persona that may read them (mailtool.c) */
#ifndef AICOVESX_MAILTOOL_H
#define AICOVESX_MAILTOOL_H
#include "slynx.h"

SxJson *mail_tools(int newest);                 /* its tools (a new array); newest 0: NULL */
int mail_is_tool(const char *name);
/* one call, in the background: done(the answer, malloc'd; the chat's line); newest: how many mails it may see */
void mail_run(SxApp *app, int newest, const char *name, const char *args, void (*done)(char *result, const char *note, void *data),
              void *data);
char *mail_run_now(int newest, const char *name, const char *args);     /* the same, waiting (jobs) */

#endif
