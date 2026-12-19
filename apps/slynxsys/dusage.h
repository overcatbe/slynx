/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What is on a disk: its folders counted into a tree, and the tree sorted by kind (dusage.c) */
#ifndef SYS_DUSAGE_H
#define SYS_DUSAGE_H
#include <stddef.h>
#include <time.h>

typedef struct DuNode DuNode;
struct DuNode {
    DuNode *parent, *kids, *next;
    long long bytes;                /* with everything in it, as it lies on the disk */
    long long files;
    time_t used;                    /* the newest in it was read or written then */
    unsigned char dir;
    unsigned char rest;             /* not a file: all the small ones of its folder together */
    unsigned char closed;           /* a folder we may not read */
    unsigned char counted;          /* a folder: everything in it is counted */
    unsigned char by_steam;         /* used: what Steam says (last played) */
    char name[];
};

typedef struct Du Du;
Du *du_start(const char *dir);      /* a disk's folder (where it's mounted); counts in the background */
void du_stop(Du *d);                /* forget it (it may still be counting: it stops) */
/* every look at the tree between these two */
void du_lock(Du *d);
void du_unlock(Du *d);
DuNode *du_root(Du *d);
int du_done(Du *d);
long long du_files(Du *d);          /* counted so far */
time_t du_when(Du *d);              /* when it was done */
void du_keep(Du *d, DuNode *n);     /* on screen: this folder's things are kept, small as they may be */
int du_has(Du *d, const DuNode *n); /* still in the tree? (small folders drop theirs once they're counted) */
void du_path(Du *d, const DuNode *n, char *out, size_t size);
DuNode *du_find(Du *d, const char *path);       /* the folder, or the nearest above it that's there */

/* ---- by kind ---- */
enum { DU_HOME, DU_MODELS, DU_GAMES, DU_PROGRAMS, DU_OTHER, DU_KINDS };
typedef struct {
    int kind;
    DuNode *node;                   /* where a click goes */
    long long bytes;                /* without what's in it but of another kind */
} DuItem;
/* the things on the disk, biggest first; home: yours, models: the models folder (both may be ""). Under
 * the lock; malloc'd, *n of them */
DuItem *du_kinds(Du *d, const char *home, const char *models, int *n);

#endif
