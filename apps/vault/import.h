/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvault's Import… and Export… (import.c). */
#ifndef SLYNX_VAULT_IMPORT_H
#define SLYNX_VAULT_IMPORT_H

#include "slynx.h"
#include "vault.h"

typedef struct {
    SxApp *app;
    SxWindow *win;                      /* the page's window */
    Vault *v;                           /* open */
    void (*status)(const char *text);   /* its status line */
    void (*changed)(void);              /* entries came in: the list anew */
    void (*done)(void);                 /* the import or export is over, however it ended (NULL: nothing) */
    /* the page's own place for what an import found: a tick list, its line, its two buttons; shown
     * instead of the vault's list while it's there (show_import 1), the list again after (0) */
    SxWidget *fold, *say, *go, *cancel;
    void (*show_import)(int on);
} VaultUi;

void import_menu(const VaultUi *ui);    /* where from: a menu at the pointer */
void export_start(const VaultUi *ui);   /* a file and its own password */
void import_forget(void);               /* whatever an import holds goes (wiped); done is called */

#endif
