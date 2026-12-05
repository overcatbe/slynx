/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvault's Import… and Export… (import.c). */
#ifndef SLYNX_VAULT_IMPORT_H
#define SLYNX_VAULT_IMPORT_H

#include "slynx.h"
#include "vault.h"

typedef struct {
    SxApp *app;
    SxWindow *win;                      /* slynxvault's window */
    Vault *v;                           /* open */
    void (*status)(const char *text);   /* its line at the bottom */
    void (*changed)(void);              /* entries came in: the list anew */
    void (*done)(void);                 /* the import or export is over, however it ended (NULL: nothing) */
} VaultUi;

void import_menu(const VaultUi *ui);    /* where from: a menu at the pointer */
void export_start(const VaultUi *ui);   /* a file and its own password */
void import_forget(void);               /* whatever an import holds goes (wiped); done is called */

#endif
