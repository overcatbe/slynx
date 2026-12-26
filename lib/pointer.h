/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The mouse pointer: its theme (a folder of icon themes with cursors/ in it) and its size
 * (slynxsys → System → Input → Mouse; ~/.config/slynx/input: pointer-theme, pointer-size). */
#ifndef SX_POINTER_H
#define SX_POINTER_H
#include <X11/Xlib.h>
#include <stddef.h>

#define SX_POINTER_SIZE 24                      /* a theme chosen, no size */

/* as chosen: the theme's folder ("" none) and the size (0 none) */
void sx_pointer_get(char *theme, size_t n, int *size);
/* what counts then: a size alone needs a theme too, X's built-in pointers have only one */
void sx_pointer_fill(char *theme, size_t n, int *size);
/* for this connection: XCreateFontCursor gives these from now on. theme "": as X has it */
void sx_pointer_use(Display *d, const char *theme, int size);
/* for every program that starts from now on (X resources Xcursor.theme, Xcursor.size) */
void sx_pointer_tell(Display *d, const char *theme, int size);
/* the themes there are, by folder, sorted; name: what it calls itself */
typedef struct { char folder[80], name[80]; } SxPointerTheme;
int sx_pointer_themes(SxPointerTheme *t, int max);
#endif
