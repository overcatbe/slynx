/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX, the slynx file manager: what its parts share */
#pragma once
#include "slynx.h"
#include <limits.h>
#include <stdint.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

/* the settings (~/.config/slynx/miller, slynxsys → Programs → millerSX), read on the main
 * thread at start and at every Apply (main.c), only read elsewhere: the workers use them too */
typedef struct {
    int column_width;               /* pt */
    int thumbs;                     /* 0 always, 1 local disks only, 2 never */
    int sizes;                      /* a folder's size counted by itself: the same three (else a Count button) */
    int tile;                       /* a gallery tile's wish size, pt */
    int tile_zoomed;                /* set with Ctrl+wheel in the gallery: up to ZOOM_MOST px, one across at least */
    int names;                      /* names under thumbnails */
    int ffmpeg, pdftoppm;           /* may use them */
    int folder_details;             /* folders show their files as a list with details, not a gallery (the
                                     * bar on top of a folder's preview, slynxsys → Programs → millerSX) */
    int trash_button, trash_bookmark;   /* the trash in the toolbar, in the bookmarks (both on by default) */
    int trash_cat;                  /* the trash's icon: a cat (asleep: empty, being sick: full) or the bin */
} MillerSettings;
extern MillerSettings SET;
void files_tile_save(void);         /* SET.tile as Ctrl+wheel left it: kept (main.c) */

/* pictures: libslynx (lib/pic.c, sx_pic_*) */

/* thumb.c: the shared thumbnail cache (~/.cache/thumbnails) */
int thumb_uri(const char *path, char *out, size_t n);
int thumb_bucket(int size);          /* the size it is kept in: 128, 256 … */
int thumb_cached(const char *path, int size, char *out, size_t n);
int thumb_make(const char *path, int size, char *out, size_t n, int *temp);   /* workers only */

/* preview.c: the right side */
const char *icon_by_name(const char *path);         /* the icon for a file by its name, NULL: none */
SxWidget *preview_new(SxWindow *win);
void preview_raise(SxWidget *w);    /* over the columns (its text box with it) */
void preview_show(SxWidget *w, const char *path);  /* NULL: empty */
void preview_many(SxWidget *w, char *const *paths, int n);   /* several picked: how many, how big */
void files_preview_width(int real_px);       /* main.c: the preview this wide (0: as it was) */
int files_window_width(void);
int files_choosing(void);                   /* main.c: a file or folder for another program (--choose): one, no marks */
int preview_is_folder(SxWidget *w, const char *path);   /* it shows this folder's gallery or list */
int preview_tile(SxWidget *w, char *out, size_t n);     /* the gallery's selected one, its path; 0: none */
void preview_zoomed(SxWidget *w);                      /* SET.tile is another now: the gallery follows */
void preview_tile_clear(SxWidget *w);                  /* none selected in the gallery */
int preview_how_many(SxWidget *w);                     /* it says "n items selected": n, else 0 */
void preview_detail(SxWidget *w, const char *label, const char *value);   /* one more row */
int preview_cancel_drag(SxWidget *w);                                     /* Escape mid-drag: restore marks */

/* sort.c: folders sorted (and shown) their own way (~/.config/slynx/miller-sorting.conf) */
enum { SORT_NAME, SORT_DATE, SORT_SIZE, SORT_TYPE };
typedef struct {
    int by, reverse;
    int details;                                    /* the preview shows folders as a list (all: SET.folder_details) */
} FolderSort;
FolderSort sort_get(const char *path);              /* by name, gallery, unless the folder has its own */
void sort_set(const char *path, FolderSort s);
void preview_redo(SxWidget *w);                     /* preview.c: the shown folder again (its order or view changed) */
int preview_resort(SxWidget *w);                   /* preview.c: only a folder's gallery or list again (its order changed) */
const char *sort_describe(FolderSort s);            /* "date, newest first" */

/* util.c */
int nat_cmp(const char *a, const char *b);          /* file2 before file10, case alike */
void mime_describe(const char *mime, char *out, size_t n);
int fm1_serve(const char *self);                    /* fm1.c: millerSX --dbus (FileManager1) */   /* "PNG image" (shared-mime-info), else mime */
void human_size(char *out, size_t n, long long bytes);
