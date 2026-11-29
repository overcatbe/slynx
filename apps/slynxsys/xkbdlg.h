/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Your own keyboard layouts in windows of their own (xkbdlg.c). */
#ifndef SYS_XKBDLG_H
#define SYS_XKBDLG_H

void xkb_new_open(void);                /* a name and the layout it starts from */
void xkb_edit_open(const char *name);   /* the file, to change, check and save */

#endif
