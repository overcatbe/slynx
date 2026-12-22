/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A monitor plugged in or out while slynx runs. See plug.c. */
#ifndef SLYNX_WM_PLUG_H
#define SLYNX_WM_PLUG_H

#include <X11/Xlib.h>

void plug_start(Display *d, int rr_event);  /* asks X for word when a monitor comes or goes */
int plug_event(const XEvent *ev);           /* 1: it was that word (handled) */
int plug_timeout_ms(void);                  /* -1: nothing to wait for */
void plug_tick(void);                       /* sets the monitors when their time comes */

#endif
