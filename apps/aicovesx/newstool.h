/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxnews for a persona, with its switch on in the chat or the job (newstool.c) */
#ifndef AICOVESX_NEWSTOOL_H
#define AICOVESX_NEWSTOOL_H
#include "slynx.h"

SxJson *news_tools(int on);                     /* its tool (a new array); 0: NULL */
int news_is_tool(const char *name);
/* one call, in the background: done(the answer, malloc'd; the chat's line) */
/* n_ctx, used: the model's context and what's in it already: all entries found, as many as there's room for */
void news_run(SxApp *app, const char *args, int n_ctx, int used, void (*done)(char *result, const char *note, void *data), void *data);
char *news_run_now(const char *args, int n_ctx);          /* the same, waiting (jobs) */

#endif
