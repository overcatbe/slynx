/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What slackpkg would update (upd.c). */
#ifndef SYS_UPD_H
#define SYS_UPD_H

#include <time.h>

#define UPD_MAX 4000

typedef struct {
    char name[96];
    char have[256];                 /* installed: name-version-arch-build */
    char get[160];                  /* would become */
    char repo[48];                  /* where from: slackware64, extra, alienbob … */
    int security;                   /* the ChangeLog says "Security fix" */
    int held;                       /* on your blacklist: slackpkg leaves it */
    char desc[160];                 /* its description's first line, from the installed package's record */
    int isnew;                      /* not installed: what slackpkg install-new would bring */
} Upd;

/* 0: slackpkg isn't set up here (not Slackware, or never updated) */
int upd_list(Upd *out, int max, int *n, time_t *list_time);
/* the ChangeLog's words about a package file ("" none) */
void upd_changelog(const char *full, char *out, size_t n);

#endif
