/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxart's two picture widgets: one big, and the earlier ones in a row (pics.c) */
#ifndef SLYNXART_PICS_H
#define SLYNXART_PICS_H
#include "slynx.h"

SxWidget *pic_view_new(SxWindow *win);          /* as big as it fits; on_change: clicked */
void pic_view_set(SxWidget *w, const char *path);       /* "" none */

/* the pictures in dir, newest first; on_change: one was picked (pic_strip_path) */
SxWidget *pic_strip_new(SxWindow *win);
void pic_strip_load(SxWidget *w, const char *dir, const char *pick);    /* read (again); pick: a path, "" none */
const char *pic_strip_path(SxWidget *w);        /* the one picked, "" none */
void pic_strip_on_menu(SxWidget *w, SxCallback cb, void *data);     /* a right click (it's picked first) */

#endif
