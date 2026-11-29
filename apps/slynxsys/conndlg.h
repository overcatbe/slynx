/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* One saved network connection's settings in a window of its own (conndlg.c). */
#ifndef SYS_CONNDLG_H
#define SYS_CONNDLG_H

#include "net.h"

/* its window; already open: brought to the front */
void conn_dialog_open(const NetConn *c);

#endif
