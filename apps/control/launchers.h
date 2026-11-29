/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The programs pinned to slynxcontrol: ~/.config/slynx/control.conf (launchers.c). slynxcontrol
 * reads it, slynxsys → Desktop → slynxcontrol writes it. Its own list: slynxnav's pins are slynxnav's. */
#ifndef SLYNX_LAUNCHERS_H
#define SLYNX_LAUNCHERS_H

#define MAX_LAUNCHERS 64

int launchers_load(char ids[][256], int max);         /* desktop file ids, in their order */
int launchers_save(char ids[][256], int n);            /* 1 = written */

#endif
