/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs' own saved passwords, read only (savedpw.c): the Chromium family (Chromium, Chrome,
 * Brave, Vivaldi, Opera, Edge), the Mozilla family (Firefox, LibreWolf, Waterfox, Thunderbird) and
 * the keyring. Nothing is written into the programs. */
#ifndef SYS_SAVEDPW_H
#define SYS_SAVEDPW_H

#include <stddef.h>
#include <time.h>

#define SAVED_MAX 4000
#define SAVED_SOURCES 32

enum { SAVED_CHROMIUM, SAVED_MOZILLA, SAVED_KEYRING };

typedef struct {
    int kind;                       /* SAVED_* */
    char name[96];                  /* "Thunderbird · default", "Brave", "Keyring" */
    char dir[1000];                 /* the program's folder (a profile's for Mozilla) */
    char brand[32];                 /* Chromium family: its key's name in the keyring ("Brave") */
} SavedSource;

typedef struct {
    char site[300], user[256], password[512];
    time_t used;                    /* last used, 0 unknown */
} SavedLogin;

/* the sources on this system, the ones with saved passwords; how many */
int saved_sources(SavedSource *out, int max);

/* one source's logins into out, *n of them; primary: Mozilla's primary password ("" none).
 * 1 read; 0 not, with why in msg; -1 Mozilla wants its primary password */
int saved_read(const SavedSource *s, const char *primary, SavedLogin *out, int max, int *n, char *msg, size_t len);

/* as a CSV Chromium and Firefox import (name,url,username,password,note); 1 written */
int saved_write_csv(const char *path, const SavedLogin *l, int n);

void saved_wipe(SavedLogin *l, int n);

/* the window (savedwin.c): one at a time, to the front when it's open already */
void saved_window_open(void);

#endif
