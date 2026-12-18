/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A part of the screen chosen by hand (pick.c): slynxshot and slynxmedia */
#ifndef SLYNX_PICK_H
#define SLYNX_PICK_H

#include "slynx.h"
#include <stdint.h>

uint32_t *pick_screen_grab(SxApp *app, int *sw, int *sh);   /* the whole screen now, 0xAARRGGBB; free() */
/* 1 with the part chosen in x, y, w, h; 0 cancelled. px: the frozen screen (pick_screen_grab) */
int pick_area(SxApp *app, const uint32_t *px, int sw, int sh, const char *title, const char *hint, int *x, int *y,
              int *w, int *h);

#endif
