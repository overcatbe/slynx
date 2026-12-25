/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: doing things with files (ops.c) and what main.c offers it */
#pragma once
#include "slynx.h"
#include <stddef.h>
#include <sys/types.h>

void ops_init(SxApp *app);
int ops_key(KeySym ks, unsigned state);     /* 1: it was one of ours */
/* jobs running: how many (0 none); the newest's text and how far (0…1, -1 unknown) */
int ops_jobs(char *label, size_t n, double *frac);
void ops_job_cancel(void);                  /* the newest stops */
void files_jobs_changed(void);              /* main.c: show how far they are */
void ops_new_file(void);
SxMenu *openwith_menu(SxApp *app, const char *path);   /* openwith.c: the programs for this file */
SxMenu *setdefault_menu(SxApp *app, const char *path); /* openwith.c: which one a double click uses */
void sums_open(SxApp *app, const char *path);           /* sums.c: Checksums… of one file */

/* udisks.c: sticks, disks, cards and discs straight from udisks2 (plain libdbus, no GLib) */
enum { UD_SKIP, UD_LOCKED, UD_UNMOUNTED, UD_MOUNTED };
typedef struct {
    char obj[192];                  /* udisks2's object path: what the calls act on */
    int state;                      /* UD_LOCKED, UD_UNMOUNTED, UD_MOUNTED */
    int system, removable, automount;  /* the computer's own; can be taken away; udisks2: mount it by itself */
    char name[128], dev[128], real_dev[128], fs[64], size[32];
    char mount[1024];
} UdRow;
/* done: mount is where it was mounted (mounting); err NULL = it worked, "" = cancelled */
typedef void (*UdDone)(const char *mount, const char *err, void *data);
int ud_start(SxApp *app, void (*on_change)(void), void (*on_arrival)(const UdRow *r));  /* 0: no system bus */
int ud_ready(void);                                     /* udisks2 is there: it lists the devices */
int ud_rows(UdRow **out);                               /* the devices to show, by device name */
int ud_row(const char *obj, UdRow *r);                  /* one of them, now; 0: gone */
void ud_mount(SxWindow *parent, const char *obj, UdDone done, void *data);   /* unlocks first */
void ud_unmount(const char *obj, int remove, UdDone done, void *data);       /* remove: switch off too */
int ud_mounts_on_drive(const char *obj, int remove, char (*out)[1024], int n);
int ud_devices_ours(void);                              /* this program reacts to a stick (a lock) */

/* git.c: Git ▸ in the menu and Git colours (slynxsys → Programs → millerSX → Git, both off) */
int git_actions_on(void);
int git_colours_on(void);
void git_menu_add(SxMenu *m, char **paths, int n, const char *folder);
int git_status_start(const char *dir, pid_t *pid);     /* the child's pipe: "N\0name\0" … records; -1 none */

/* computer.c: the Computer column's disks */
enum { DISK_FIXED, DISK_REMOVABLE, DISK_UNMOUNTED, DISK_NET, DISK_LOCKED, DISK_SERVER };   /* SERVER: ~/.ssh/config, not connected */
typedef struct {
    char path[4096];                /* where it's mounted ("mount:/dev/sdb1" until it is) */
    char label[128], dev[128], parent[128];
    char obj[192];                  /* udisks2's object ("" without udisks2) */
    int kind;
    int safe_remove;                /* Safe to remove offered (never for the system's own disk) */
    long long total, avail;         /* bytes; 0 unknown (a network share isn't asked) */
} Disk;
int computer_list(Disk **out);
unsigned long computer_signature(void);                 /* changes when a disk comes, goes, mounts */
void computer_mount(const Disk *k);                     /* mounted: computer_reload(where), it opens */
void computer_unmount(const Disk *k, int remove);       /* remove: unmount all of it, then switch it off */
void computer_reload(const char *go_to);                /* main.c: read again (then open go_to) */
void files_connect(const char *url);
int net_url(const char *s);                               /* places.c: sftp://, smb://, rsh:// */
int net_address(const char *local, char *out, size_t n);   /* places.c: a slynx-mount folder → sftp://server/path */                    /* main.c: slynx-mount, then the server's folder opens */
int root_offered(void);                        /* root.c: Open as root… on the menu? */
void root_open(SxApp *app, const char *folder); /* through pkexec */
void cache_auto_clean(void);                   /* cache.c: the thumbnail cache tidied, once a day */
void compare_open(SxApp *app, const char *a, const char *b);   /* compare.c: two files or folders */
void props_open(SxApp *app, char **paths, int n);       /* props.c: Properties; takes the paths */                    /* asks the name, makes it empty in the current folder */

void ops_ask(const char *title, const char *text, const char *entry, int select_to, const char *const *buttons,
             int n, void (*cb)(int button, const char *text, void *data), void *data);  /* -1: closed */
void ops_ask_danger(const char *title, const char *text, const char *const *buttons, int n,
                    void (*cb)(int button, const char *text, void *data), void *data);   /* for good: Cancel focused */
int ops_to_trash(const char *path);                 /* 0: done */
int ops_mkdirs(const char *path);
void ops_delete_paths(const char *what, char *const *paths, int n);   /* rm -rf, in the background */
void ops_start_fn(const char *what, int (*fn)(void *data), void *data);  /* fn in a child: returns failures */
void ops_start_fn_why(const char *what, const char *why, int (*fn)(void *data), void *data);  /* why: a static text */
/* for fn, in the child: this one didn't work (shown in "Some didn't work"); how far (the bar) */
void ops_child_fail(const char *path);
void ops_child_cancelled(void);                     /* from a signal handler too: stopped by Cancel */
void ops_child_step(long i, long n);
void ops_transfer(char *const *paths, int n, const char *dest, int move);   /* a drop: as a paste */
void ops_link_into(char *const *paths, int n, const char *dest);           /* Ctrl+Shift drop: links */
int ops_free_name(char *out, size_t n, const char *dir, const char *name);    /* "name (2).ext" when taken; 0: none fits */
int ops_taken(const char *path);       /* something has that name, a dead link too (lstat, not access) */

/* archive.c: archives with libarchive (no programs), as millerX */
int arc_is(const char *path);                       /* by its ending */
void arc_extract(char **paths, int n, int own_folder);   /* here, or each into a folder of its name */
void arc_extract_into(char **paths, int n, const char *folder);   /* all into that folder */
void arc_compress(char **paths, int n);             /* asks the name and the kind */

/* places.c: bookmarks (the GTK file, shared with millerX, Thunar and the file dialogs) */
void places_menu(SxWidget *button);                 /* the Bookmarks button's menu, under it */
void places_add_here(void);                         /* Ctrl+D */

/* trash.c: the trash window */
typedef struct {
    char trash[4096];               /* the trash folder it's in */
    char name[256];                 /* its name in files/ (and info/NAME.trashinfo) */
    char from[4096];                /* where it was */
    char when[32];                  /* 2026-11-25T06:29:01 */
    long long size;
} TrashItem;
enum { TRASH_NEWEST, TRASH_OLDEST, TRASH_NAME, TRASH_SIZE, TRASH_PLACE };
int trash_list(TrashItem **out, int sort);
void trash_paths(const TrashItem *it, char *file, size_t fn, char *info, size_t in);
void trash_put_back(const TrashItem *its, int n);
void trash_delete(const TrashItem *its, int n);      /* asks first */
void trash_empty(void);                              /* asks first */
void trash_home(char *out, size_t n);
void files_open_trash(void);                         /* main.c: the trash as a column */
void files_trash_changed(void);                      /* main.c: a network look, and read it again if it's shown */
void files_trash_shown(void);                        /* main.c: read it again if it's shown */
void trash_net_init(SxApp *a);                       /* the network disks' trash: a look now, every 30 s */
void trash_net_look(void);                           /* … and now, in the background */
void trash_open(SxApp *app);                        /* the trash in a window of its own */
void files_trash_window(void);                      /* main.c: a millerSX --trash */
void trash_refresh(void);                           /* after a job (nothing if it isn't open) */
int trash_count(void);                              /* items in all trashes */

/* main.c */
void files_selected_path(char *out, size_t n);     /* what's picked (else the folder) */
int files_selected_paths(char ***out);             /* the marked ones, else the picked one, else the folder */
void files_free_paths(char **v, int n);
void files_current_folder(char *out, size_t n);    /* the keyboard's column's folder */
int files_selected_is_dir(void);
void files_reload_all(void);
void files_pick_name(const char *name);            /* in the keyboard's column */
void files_message(const char *text);              /* in the line at the bottom, for a while */
SxWindow *files_window(void);
void files_go(const char *path);                   /* columns from / to there (a file: picked) */
/* a right click in the gallery of folder: on name (picked in its column, the gallery stays) or on
 * the empty space (name NULL: the folder's menu) */
void files_gallery_menu(const char *folder, const char *name);
int files_gallery_key(const char *folder, const char *name, KeySym ks, unsigned state);   /* 1: done */
void files_gallery_pick(const char *folder, const char *name);   /* shown picked in its column */
/* the gallery marks several (Ctrl, Shift click): the same marks the folder's column has.
 * how: 1 marked, 0 not, -1 the other way round; files_marked_names: the marked ones (malloc'd) */
void files_mark_name(const char *folder, const char *name, int how);
void files_mark_set(const char *folder, char *const *names, int n);
void files_clear_marks_in(const char *folder);
int files_marked_names(const char *folder, char ***out);
void files_preview(const char *path);              /* show this on the right (NULL: nothing) */
void files_open_path(const char *path);            /* open it as a double click in a column does */
void files_sorting_changed(const char *folder);    /* its order or view changed: columns, preview */
int files_hidden_shown(void);
void files_search_closed(void);                    /* the columns are back */

/* search.c: Ctrl+F */
void search_init(SxWindow *win);
void search_open(const char *folder);
void search_close(void);
int search_is_open(void);
int search_key(KeySym ks, unsigned state);         /* 1: it was one of ours */
int search_place_bar(int x, int y, int w);         /* returns its height */
void search_place_list(int x, int y, int w, int h);
