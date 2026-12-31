/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Slackware: a rc.slynx-* script started by rc.local (rclocal.c) */
#ifndef SLYNX_RCLOCAL_H
#define SLYNX_RCLOCAL_H
int rc_local_line(const char *script);  /* 1: its lines are there, or there's nothing of slynx's to start; 0: they aren't, stderr says why */
#endif
