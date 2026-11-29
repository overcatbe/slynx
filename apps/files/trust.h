/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Trusted programs (trust.c): millerSX and slynxsys's millerSX page share it. */
#ifndef MILLERSX_TRUST_H
#define MILLERSX_TRUST_H

enum { TRUST_NO, TRUST_YES, TRUST_CHANGED };
int trust_check(const char *path);          /* TRUST_CHANGED: trusted, but it isn't the same file now */
int trust_add(const char *path);            /* 1: done */
void trust_remove(const char *path);
int trust_paths(char ***out);               /* sorted, malloc'd; free each and the array */
int trust_is_system(const char *path);      /* root's: owned by root, only root can change it or its folders */

#endif
