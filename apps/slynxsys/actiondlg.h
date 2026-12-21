/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's actions: the window that makes one or changes one (actiondlg.c). */
#ifndef SLYNXSYS_ACTIONDLG_H
#define SLYNXSYS_ACTIONDLG_H
#include "../files/actions.h"

/* a NULL: a new one; else that one to change (or delete). done: saved or deleted (the page anew) */
void action_window_open(const FileAction *a, void (*done)(void));

#endif
