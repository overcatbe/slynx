/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Passwords from elsewhere (passio.c): from a CSV export (Chromium, Firefox, Bitwarden …) or straight from Chromium's
 * own database. */
#ifndef SYS_PASSIO_H
#define SYS_PASSIO_H

#include "pass.h"

#define PASSIO_MAX 2000

typedef struct {
    char name[256];                 /* "web/example.com/me@mail": type/site/user */
    PassEntry e;
    int exists;                     /* the store has that name already */
    int take;                       /* ticked: goes in */
} PassItem;

/* what's found, *n of them; 0 with why in msg */
int passio_read_csv(const char *path, PassItem *out, int max, int *n, char *msg, int len);
int passio_read_chromium(PassItem *out, int max, int *n, char *msg, int len);
void passio_wipe(PassItem *items, int n);

#endif
