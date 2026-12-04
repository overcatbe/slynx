/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What may be started on demand over D-Bus (guard.c). */
#ifndef SYS_GUARD_H
#define SYS_GUARD_H

#define GUARD_MAX 400

enum { G_ALLOW, G_BLOCK, G_NEW };       /* new: came since the last login, blocked until you say */

typedef struct {
    char name[160];                     /* the bus name: org.kde.kdeconnect */
    char exec[300];                     /* what it would start */
    int state, running, theirs;         /* theirs: an override of your own (not ours): left alone */
} DSvc;

int guard_list(DSvc *out, int max);     /* every service, by name; state from your file */
/* your choices into the file and the overrides; the bus told. Newly blocked ones that run are
 * ended (*ended of them). 1 done */
int guard_save(DSvc *s, int n, int *ended);
/* at login (slynxsys --guard): the first time everything there counts as allowed; after that what
 * a package added is blocked as new. The overrides made to match the file. How many new */
int guard_login(void);
int guard_enabled(void);                /* the switch; off until switched on */
int guard_switch(int on);

#endif
