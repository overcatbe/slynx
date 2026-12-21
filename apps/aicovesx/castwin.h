/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Cast…: who is in the open chapter, beside the Writing window (castwin.c) */
#ifndef AICOVESX_CASTWIN_H
#define AICOVESX_CASTWIN_H
#include "writing.h"

/* made at the right of beside (else at its left), shown by the first cast_show; open already: to the front.
 * answer: the ticked ones after each tick (a line each), "" back to by names */
void cast_window(SxWindow *beside, void (*answer)(const char *labels, void *data), void *data);
int cast_is_open(void);
/* the chapter it shows, again at every chapter: its title; people: the cast page's labels; picked: those ticked;
 * named: whose name comes up in it (By names); by_names: nothing picked yet (a line each) */
void cast_show(const char *title, const char *people, const char *picked, const char *named, int by_names);
void cast_close(void);

#endif
