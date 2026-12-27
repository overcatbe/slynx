/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A keyboard, mouse or touchpad plugged in while slynx runs. See devices.c. */
#ifndef SLYNX_WM_DEVICES_H
#define SLYNX_WM_DEVICES_H

#include "slynx.h"

void devices_start(SxApp *a);               /* asks X for word when a device comes */
int devices_event(XEvent *ev);              /* 1: it was that word (handled) */
int devices_timeout_ms(void);               /* -1: nothing to wait for */
void devices_tick(void);                    /* sets the new ones when their time comes */

#endif
