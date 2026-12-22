/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The password store of "pass" (pass.c), only read. */
#ifndef SYS_PASS_H
#define SYS_PASS_H

#include "slynx.h"

#define PASS_MAX 2048

typedef struct {                    /* as long as they are, nothing is cut (malloc'd, never NULL; pass_free) */
    char *password, *user, *url, *notes;
} PassEntry;

const char *pass_dir(void);                     /* $PASSWORD_STORE_DIR or ~/.password-store */
int pass_list(char names[][256], int max);      /* "web/example.com", sorted */
void pass_parse(const char *text, PassEntry *e);
void pass_free(PassEntry *e);                   /* wiped, then freed */

/* GnuPG runs in the background (it may ask for the passphrase in its own window): done gets ok & the decrypted text */
typedef void (*PassDone)(int ok, const char *out, void *data);
int pass_decrypt(SxApp *app, const char *name, PassDone done, void *data);

#endif
