/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Passwords: the Import and Export windows (passdlg.c). */
#ifndef SYS_PASSDLG_H
#define SYS_PASSDLG_H

void pass_import_open(void (*done)(void));  /* done: something came in (the page reads the store again) */
void pass_export_open(void);

#endif
