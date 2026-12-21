/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's own actions (actions.c): commands of yours in its right-click menu, for the files they
 * fit. Made in slynxsys → Programs → millerSX → Actions, read by millerSX. */
#ifndef FILES_ACTIONS_H
#define FILES_ACTIONS_H
#include <stddef.h>

#define ACTION_MAX 64

typedef struct {
    char id[64];                        /* its file: ~/.config/slynx/actions/<id>.txt */
    char name[128];                     /* in the menu */
    char files[256];                    /* which files: "*.dae, *.obj" (any case); "" every one */
    char command[1024];                 /* %f the chosen files, %p their folder; neither: the files at the end */
    int terminal;                       /* in a terminal window that stays until Enter */
} FileAction;

const char *actions_dir(void);
int actions_load(FileAction *a, int max);                   /* by name; how many */
int action_save(FileAction *a);                             /* a new one (id ""): its id from its name; 1 done */
int action_delete(const FileAction *a);                     /* its file; 1 done */
int action_fits(const FileAction *a, char *const *paths, int n);   /* every one of them fits its files */
void action_folder(const char *path, char *dir, size_t dn);  /* the folder a file is in */
/* the script for sh -c, run as: sh -c script sh <folder> <files…>. The files are its arguments, never
 * its text; in a terminal it waits for Enter at the end. 0: too long (out of 12 KB never) */
int action_script(const FileAction *a, char *out, size_t on);

#endif
