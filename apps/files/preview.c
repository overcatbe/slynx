/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's preview, the rest of the window right of the columns (millerX's way):
 *
 *   the name       a title across the top
 *   a picture      fitted into the pane (never blown up past twice its size), read for the pane's
 *                  size (pic.c)
 *   a PDF, video,  page 1, a frame, the cover, other pictures (AVIF, HEIC…): made by pdftoppm or
 *   music          ffmpeg in the background; the type's icon until it's there
 *   an archive     what's in it (libarchive, in the background): zip, tar.*, 7z, rar, iso, txz…
 *   a text file    its start (256 KB) in the monospace font (a file with a 0 byte isn't text)
 *                  Both in a read-only text box over the pane (SCerovec): dragged over, it's
 *                  selected, Ctrl+C copies it, a middle click elsewhere pastes it. Nothing is
 *                  ever written: the box can't be typed or pasted into.
 *   anything else  its type's icon, big (the type from `file`, in the background)
 *   a folder       a gallery of its files, a moment after it was picked: thumbnails of what has a
 *                  picture (from the shared cache, made in the background when missing), the
 *                  type's icon for the rest, the name under each. The wheel scrolls it, Ctrl+wheel
 *                  makes the pictures larger or smaller (kept for all folders), a click
 *                  marks one, a double click opens it as in its column. A folder whose view is
 *                  Details (Show "…" → View) lists its files instead, one row each: name, size,
 *                  type, modified, permissions, owner; a click on a header sorts the folder.
 *   the details    at the bottom: size, modified, permissions, owner, type, where a link points
 *
 * Everything slow runs in one child process at a time (a "job"): it writes lines into a pipe and
 * the window reads them as they come, so it never waits. A new pick kills the old job. */
#define _GNU_SOURCE
#include "files.h"
#include <sys/vfs.h>
#include "ops.h"
#include <archive.h>
#include <archive_entry.h>
#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <unistd.h>
#include <ftw.h>
#include <math.h>
#include <pthread.h>

#define DETAILS 10
#define ARCHIVE_LINES 1000          /* an archive's list shows that many names */
#define TILE SET.tile               /* a gallery tile's wish size (pt, slynxsys); 3 across at least */
#define ZOOM_MOST 256               /* px: Ctrl+wheel makes pictures this large at most, the size the thumbnails are kept in */
#define ZOOM_LEAST 48               /* pt: and this small (slynxsys' Tiny) */
#define GALLERY_DELAY 150           /* ms: stepping through folders with the keys loads nothing */
#define MEDIA_TIMEOUT 8000

enum { JOB_NONE, JOB_MEDIA, JOB_ARCHIVE, JOB_TYPE, JOB_GALLERY };
enum { T_WAIT, T_READY, T_NONE };   /* a tile: thumbnail coming, there, none (the icon) */

typedef struct {
    char *name;
    int kind;                       /* PIC_* */
    int state;                      /* T_* */
    char *thumb;                    /* its thumbnail's file */
    int temp;                       /* thumb is a temporary file (not the cache's) */
    int made;                       /* the size it was asked for */
    SxImage *img;
    int img_box;                    /* the size it was read for */
    SxImage *icon;                  /* the type's (owned by the icon cache) */
    /* for the Details list (read only for a folder shown that way) */
    long long size;
    time_t mtime;
    mode_t mode;
    int link;
    char *owner;
    char *desc;                     /* its type in words, found when the row is first shown */
    int was;                        /* marked before a drag-selection started */
} Tile;

typedef struct {
    SxWidget base;
    char path[PATH_MAX];
    int has, is_dir;
    ino_t ino;                      /* what it was when shown: the same again changes nothing */
    time_t mtime;
    off_t size;
    SxImage *img;
    int img_box;                    /* the size it was read for */
    int picture;                    /* the file is a picture we read (read when painted) */
    char *text;                     /* a text file's start or an archive's list, lines split by \n */
    size_t text_len;
    SxImage *icon;                  /* the type's icon (owned by the icon cache) */
    char detail[DETAILS][2][300];   /* label, value */
    int n_detail;
    XftFont *mono;
    int mono_own;                   /* opened here, not the theme's normal one */
    unsigned fonts_seen;            /* the fonts_serial it was opened at */
    /* the job */
    int job;
    pid_t pid;
    int fd;
    char buf[PATH_MAX * 2];
    size_t got;
    /* the gallery */
    Tile *tile;
    int n_tile, sel, top;           /* top: pixels scrolled */
    int gallery_timer, restart_timer;
    int next;                       /* the tile the gallery job does next */
    int cols, tw, rows_h;           /* as last painted: columns, tile width, a row's height */
    int pw;                         /* a picture's box: the tile's width, less when Ctrl+wheel's limit is */
    int job_size;                   /* the thumbnails being made: this large */
    int zoom_timer, zoom_i, zoom_x, zoom_y;     /* Ctrl+wheel: the tile that stays under the mouse, and where that is */
    int details;                    /* the folder's view is Details: a list, not tiles */
    FolderSort fsort;               /* the folder's order, as it was read */
    int bar[3][4];                  /* a folder's bar on top: Gallery, Details, ✕ (x, y, w, h; w 0: none) */
    int hx[6], hw[6], hby[6], nh, head_h;   /* the Details list's headers as last painted */
    int gx, gy, gw, gh;             /* the gallery's area as last painted */
    struct timeval last_click;
    int last_tile;
    int press_tile, press_x, press_y, dragged;  /* button 1 down on a tile: a drag may start */
    int sel_mode;                   /* 1: rubber-band from empty space; 2: Shift+drag range */
    int sel_active;                 /* 1: past the 6 pt threshold */
    int sel_add;                    /* 1: Ctrl held at press (add to previous marks) */
    int sel_x0, sel_y0, sel_x1, sel_y1; /* rubber-band corners in content coordinates relative to (gx, gy) */
    SxWidget *box;                  /* text, an archive's list: shown in it (read-only, monospace) */
    int box_new;                    /* the text changed: into the box at the next paint */
    int box_wanted;                 /* this paint showed the box */
    struct Count *count;            /* a folder's (or several items') size, counted in a thread */
    int count_timer;
    int count_want;                 /* a button beside the size: 0 none, 1 Count, 2 Count all, 3 Stop */
    int count_btn[4];               /* it, as last painted (x, y, w, h; w 0: not shown) */
    char **count_paths;             /* what it counts */
    int count_n;
    char keep[NAME_MAX + 1];        /* the gallery is being read again: this one was selected */
    int many;                       /* several items picked: their count and size, nothing else */
    int sizing;                     /* its left edge is being dragged: the preview's width */
    struct timeval edge_click;
} Prev;

/* ---- sizes counted in the background: a folder with everything in it, several items together ---- */
typedef struct Count {
    int refs, stop, done;
    char **paths;
    int n;
    long long bytes;
    long files, dirs;
    int limited;                    /* counted by itself: stops at the limits, stays on its disk */
    dev_t disk;
    long long began;                /* µs, monotonic */
    int cut;                        /* stopped at a limit: a huge folder */
    long other_disks;               /* disks mounted inside, left out */
    int stopped;                    /* Stop pressed: what's counted so far stays */
} Count;

#define HUGE_SECONDS 2
#define HUGE_ENTRIES 100000

static long long now_us(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long) ts.tv_sec * 1000000 + ts.tv_nsec / 1000;
}

static __thread Count *COUNTING;

static int count_one(const char *path, const struct stat *st, int flag, struct FTW *f)
{
    (void) path; (void) f;
    Count *c = COUNTING;
    if (__atomic_load_n(&c->stop, __ATOMIC_RELAXED))
        return FTW_STOP;            /* not wanted any more */
    if (c->limited) {
        if (flag == FTW_D && f->level > 0 && st->st_dev != c->disk) {
            c->other_disks++;       /* another disk mounted here: only with Count all */
            return FTW_SKIP_SUBTREE;
        }
        if (__atomic_load_n(&c->files, __ATOMIC_RELAXED) + __atomic_load_n(&c->dirs, __ATOMIC_RELAXED) > HUGE_ENTRIES ||
            now_us() - c->began > HUGE_SECONDS * 1000000LL) {
            c->cut = 1;             /* a huge one: what we have so far, and Count all */
            return FTW_STOP;
        }
    }
    if (flag == FTW_F) {
        __atomic_add_fetch(&c->bytes, st->st_size, __ATOMIC_RELAXED);
        __atomic_add_fetch(&c->files, 1, __ATOMIC_RELAXED);
    } else if (flag == FTW_D) {
        __atomic_add_fetch(&c->dirs, 1, __ATOMIC_RELAXED);
    }
    return FTW_CONTINUE;
}

static void count_unref(Count *c)
{
    if (__atomic_sub_fetch(&c->refs, 1, __ATOMIC_ACQ_REL))
        return;
    for (int i = 0; i < c->n; i++)
        free(c->paths[i]);
    free(c->paths);
    free(c);
}

static void *count_thread(void *d)
{
    Count *c = d;
    COUNTING = c;
    c->began = now_us();
    struct stat st;
    if (c->n && lstat(c->paths[0], &st) == 0)
        c->disk = st.st_dev;
    for (int i = 0; i < c->n && !c->stop && !c->cut; i++)
        nftw(c->paths[i], count_one, 32, FTW_PHYS | FTW_ACTIONRETVAL);
    __atomic_store_n(&c->done, 1, __ATOMIC_RELEASE);
    count_unref(c);
    return NULL;
}

static void add_detail(Prev *p, const char *label, const char *value);

static void count_show(Prev *p)
{
    Count *c = p->count;
    char s[64], v[200];
    human_size(s, sizeof s, __atomic_load_n(&c->bytes, __ATOMIC_RELAXED));
    long files = __atomic_load_n(&c->files, __ATOMIC_RELAXED), dirs = __atomic_load_n(&c->dirs, __ATOMIC_RELAXED);
    if (!p->many)
        dirs--;                     /* the folder itself */
    snprintf(v, sizeof v, ngettext("%s · %ld file", "%s · %ld files", (unsigned long) files), s, files);
    if (dirs > 0)
        snprintf(v + strlen(v), sizeof v - strlen(v), ngettext(", %ld folder", ", %ld folders", (unsigned long) dirs), dirs);
    int done = __atomic_load_n(&c->done, __ATOMIC_ACQUIRE);
    if (!done)
        snprintf(v + strlen(v), sizeof v - strlen(v), "%s", _(" … counting"));
    else if (c->stopped)            /* Stop: as far as it got */
        snprintf(v, sizeof v, ngettext("Stopped: %s, %ld file so far", "Stopped: %s, %ld files so far",
                                       (unsigned long) files), s, files);
    else if (c->cut) {              /* a huge one */
        snprintf(v, sizeof v, ngettext("Huge folder: %s, %ld+ file", "Huge folder: %s, %ld+ files",
                                       (unsigned long) files), s, files);
    } else if (c->other_disks)
        snprintf(v + strlen(v), sizeof v - strlen(v), "%s", _(" (this disk only)"));
    if (done)                       /* Count all beside it for the rest; Stop is over */
        p->count_want = c->cut || c->other_disks || c->stopped ? 2 : 0;
    add_detail(p, p->many ? _("Size") : _("In all"), v);
}

static void count_tick(SxApp *a, void *d)
{
    Prev *p = d;
    p->count_timer = 0;
    if (!p->count)
        return;
    count_show(p);
    sx_widget_redraw(&p->base);
    if (!__atomic_load_n(&p->count->done, __ATOMIC_ACQUIRE))
        p->count_timer = sx_after(a, 300, count_tick, p);
}

static void count_stop(Prev *p)
{
    if (p->count_timer)
        sx_after_cancel(p->base.win->app, p->count_timer);
    p->count_timer = 0;
    if (p->count) {
        __atomic_store_n(&p->count->stop, 1, __ATOMIC_RELEASE);
        count_unref(p->count);
        p->count = NULL;
    }
}

/* what Count (all) counts when it's pressed */
static void count_remember(Prev *p, char *const *paths, int n)
{
    for (int i = 0; i < p->count_n; i++)
        free(p->count_paths[i]);
    free(p->count_paths);
    p->count_paths = n > 0 ? calloc((size_t) n, sizeof *p->count_paths) : NULL;
    p->count_n = 0;
    for (int i = 0; p->count_paths && i < n; i++)
        p->count_paths[p->count_n++] = strdup(paths[i]);
}

/* counted by itself here? slynxsys → Programs → millerSX → Folder sizes */
static int on_network(const char *path);
static int counts_itself(const char *path)
{
    return SET.sizes == 0 || (SET.sizes == 1 && !on_network(path));
}

/* limited: by itself (the limits, its own disk); else everything (Count all) */
static void count_start(Prev *p, char *const *paths, int n, int limited)
{
    count_stop(p);
    p->count_want = 0;
    Count *c = calloc(1, sizeof *c);
    c->limited = limited;
    c->refs = 2;
    c->paths = calloc((size_t) n, sizeof *c->paths);
    for (int i = 0; i < n; i++)
        c->paths[c->n++] = strdup(paths[i]);
    p->count = c;
    pthread_t th;
    if (pthread_create(&th, NULL, count_thread, c) == 0) {
        pthread_detach(th);
    } else {
        c->done = 1;
        count_unref(c);
    }
    p->count_timer = sx_after(p->base.win->app, 200, count_tick, p);
}


/* ---- icons by name, kept: the same few are asked for again and again ---- */
typedef struct {
    char name[96];
    int size;
    SxImage *img;
} Icon;
static Icon ICONS[64];
static int N_ICONS;

static SxImage *icon_get(SxApp *a, const char *name, int size)
{
    for (int i = 0; i < N_ICONS; i++)
        if (ICONS[i].size == size && !strcmp(ICONS[i].name, name))
            return ICONS[i].img;
    SxImage *im = sx_icon_load(a, name, size);
    if (N_ICONS == 64) {            /* full: the oldest goes */
        if (ICONS[0].img)
            sx_image_free(ICONS[0].img);
        memmove(ICONS, ICONS + 1, sizeof ICONS[0] * 63);
        N_ICONS--;
    }
    snprintf(ICONS[N_ICONS].name, sizeof ICONS[0].name, "%s", name);
    ICONS[N_ICONS].size = size;
    ICONS[N_ICONS].img = im;
    N_ICONS++;
    return im;
}

/* ---- types: by the name's ending, and what `file` says ---- */
static const char *const ARCHIVES[] = { "zip", "jar", "apk", "xpi", "cbz", "epub", "tar", "tgz", "tbz", "tbz2",
                                        "txz", "tzst", "tlz", "7z", "rar", "cbr", "iso", "cpio", "deb", "rpm",
                                        "xar", "pkg", "lha", "lzh", "cab", "ar", NULL };
static const char *const COMPRESSED_TAR[] = { ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tar.lz", ".tar.lzma",
                                              ".tar.Z", NULL };

static int is_archive(const char *path)
{
    const char *e = sx_pic_ext(path);
    for (int i = 0; ARCHIVES[i]; i++)
        if (!strcasecmp(e, ARCHIVES[i]))
            return 1;
    size_t n = strlen(path);
    for (int i = 0; COMPRESSED_TAR[i]; i++) {
        size_t k = strlen(COMPRESSED_TAR[i]);
        if (n > k && !strcasecmp(path + n - k, COMPRESSED_TAR[i]))
            return 1;
    }
    return 0;
}

/* an icon name for a file by its ending (the gallery's tiles; the preview asks `file` too) */
const char *icon_by_name(const char *path)
{
    return sx_icon_for_file(path, 0);   /* libslynx: the same as slynxcontrol's desktop */
}

/* the first icon there is of: the type (image/png → image-png), its family's (image-x-generic),
 * the fallbacks */
static SxImage *icon_for(SxApp *a, const char *mime, const char *byname, int size)
{
    char n[96];
    SxImage *im = NULL;
    if (byname)
        im = icon_get(a, byname, size);
    if (!im && mime && *mime) {
        snprintf(n, sizeof n, "%s", mime);
        for (char *s = n; *s; s++)
            if (*s == '/')
                *s = '-';
        im = icon_get(a, n, size);
        if (!im) {
            const char *slash = strchr(mime, '/');
            snprintf(n, sizeof n, "%.*s-x-generic", slash ? (int) (slash - mime) : (int) strlen(mime), mime);
            im = icon_get(a, n, size);
        }
        if (!im && !strcmp(mime, "application/x-executable"))
            im = icon_get(a, "application-x-executable", size);
    }
    if (!im)
        im = icon_get(a, "unknown", size);
    if (!im)
        im = icon_get(a, "text-x-generic", size);
    return im;
}

/* ---- jobs: one child process, lines down a pipe ---- */
static void job_stop(Prev *p)
{
    if (p->fd >= 0) {
        sx_unwatch(p->base.win->app, p->fd);
        close(p->fd);
        p->fd = -1;
    }
    if (p->pid > 0) {
        kill(-p->pid, SIGKILL);     /* it and what it started (ffmpeg…) */
        kill(p->pid, SIGKILL);
        p->pid = 0;                 /* SIGCHLD is ignored: it's reaped by itself */
    }
    p->job = JOB_NONE;
    p->got = 0;
}

static void job_line(Prev *p, char *l);

static void on_job(SxApp *a, void *d)
{
    (void) a;
    Prev *p = d;
    ssize_t k = read(p->fd, p->buf + p->got, sizeof p->buf - p->got - 1);
    if (k <= 0) {
        int was = p->job;
        job_stop(p);
        if (was == JOB_GALLERY)     /* what never came has no picture */
            for (int i = 0; i < p->n_tile; i++)
                if (p->tile[i].state == T_WAIT)
                    p->tile[i].state = p->tile[i].thumb ? T_READY : T_NONE;
        sx_widget_redraw(&p->base);
        return;
    }
    p->got += (size_t) k;
    char *s = p->buf, *nl;
    while ((nl = memchr(s, '\n', p->got - (size_t) (s - p->buf)))) {
        *nl = 0;
        job_line(p, s);
        if (p->fd < 0)              /* the line ended the job */
            return;
        s = nl + 1;
    }
    p->got -= (size_t) (s - p->buf);
    memmove(p->buf, s, p->got);
    if (p->got >= sizeof p->buf - 1)
        p->got = 0;
    sx_widget_redraw(&p->base);
}

/* starts a child that runs work(p, out): it may not touch X (it only reads files and runs programs) */
static int tile_size(Prev *p);

static void job_start(Prev *p, int kind, void (*work)(Prev *p, FILE *out))
{
    job_stop(p);
    int fds[2];
    if (pipe2(fds, O_CLOEXEC) != 0)
        return;
    pid_t pid = fork();
    if (pid == 0) {
        setpgid(0, 0);
        signal(SIGCHLD, SIG_DFL);   /* it waits for its own programs */
        signal(SIGPIPE, SIG_DFL);   /* the window stopped listening: gone */
        close(fds[0]);
        close(ConnectionNumber(p->base.win->app->dpy));
        FILE *out = fdopen(fds[1], "w");
        if (out) {
            setvbuf(out, NULL, _IOLBF, 0);
            work(p, out);
            fclose(out);
        }
        _exit(0);
    }
    close(fds[1]);
    if (pid < 0) {
        close(fds[0]);
        return;
    }
    setpgid(pid, pid);
    p->pid = pid;
    p->fd = fds[0];
    p->job = kind;
    p->job_size = kind == JOB_GALLERY ? tile_size(p) : 0;
    p->got = 0;
    sx_watch(p->base.win->app, p->fd, on_job, p);
}

/* -- the workers (in the child) -- */
static int media_box(Prev *p)
{
    int b = p->base.w > p->base.h ? p->base.w : p->base.h;
    return b < 256 ? 256 : b > 1600 ? 1600 : b;
}

static void work_media(Prev *p, FILE *out)
{
    int w, h;
    uint32_t *px = sx_pic_media(p->path, sx_pic_kind(p->path), media_box(p), MEDIA_TIMEOUT, &w, &h);
    if (!px)
        return;
    char png[PATH_MAX];
    if (sx_pic_tmp_png(png, sizeof png)) {
        if (sx_pic_save_png(png, px, w, h, NULL, NULL, 0))
            fprintf(out, "P%s\n", png);
        else
            unlink(png);
    }
    free(px);
}

/* one line to the window: its kind, then the text. A name from outside (an archive's entries, its
 * error text) may hold line breaks, and the next "line" would be one the window obeys ("P…": a
 * file deleted): they become '?' */
static void put_line(FILE *out, char kind, const char *text)
{
    fputc(kind, out);
    for (const char *c = text; *c; c++)
        fputc(*c == '\n' || *c == '\r' ? '?' : *c, out);
    fputc('\n', out);
}

static void work_archive(Prev *p, FILE *out)
{
    struct archive *ar = archive_read_new();
    archive_read_support_filter_all(ar);
    archive_read_support_format_all(ar);
    if (archive_read_open_filename(ar, p->path, 65536) != ARCHIVE_OK) {
        char m[1024];
        snprintf(m, sizeof m, _("Can't be read: %s"), archive_error_string(ar) ? archive_error_string(ar) : _("unknown format"));
        put_line(out, 'E', m);
        archive_read_free(ar);
        return;
    }
    struct archive_entry *e;
    long n = 0, files = 0;
    long long total = 0;
    struct timeval t0, now;
    gettimeofday(&t0, NULL);
    while (archive_read_next_header(ar, &e) == ARCHIVE_OK) {
        const char *name = archive_entry_pathname(e);
        int dir = archive_entry_filetype(e) == AE_IFDIR;
        long long sz = archive_entry_size_is_set(e) ? (long long) archive_entry_size(e) : 0;
        if (!dir) {
            files++;
            total += sz;
        }
        if (n < ARCHIVE_LINES) {
            char s[32] = "";
            if (!dir)
                human_size(s, sizeof s, sz);
            char l[PATH_MAX + 64];
            snprintf(l, sizeof l, "%s%s%s", name ? name : "?", *s ? "   " : "", s);
            put_line(out, 'L', l);
        }
        n++;
        archive_read_data_skip(ar);
        gettimeofday(&now, NULL);
        if (now.tv_sec - t0.tv_sec > 10)    /* a huge compressed one: enough counted */
            break;
    }
    char ts[32];
    human_size(ts, sizeof ts, total);
    fputc('N', out);                    /* the line's kind, then its text */
    fprintf(out, _("%ld files, %s unpacked%s"), files, ts, n > ARCHIVE_LINES ? _(" (the first names shown)") : "");
    fputc('\n', out);
    archive_read_free(ar);
}

static void work_type(Prev *p, FILE *out)
{
    char *argv[] = { "file", "--mime-type", "-b", "-L", p->path, NULL }, *said = NULL;
    if (sx_run(argv, NULL, NULL, 0, &said) == 0 && *said)
        fprintf(out, "M%.*s\n", (int) strcspn(said, "\n"), said);
    sx_run_free(said);
}

static int tile_size(Prev *p)
{
    int s = p->tw > 0 ? p->tw : sx_pt(p->base.win->app, TILE);
    return SET.tile_zoomed && s > ZOOM_MOST ? ZOOM_MOST : s;
}

/* the gallery's thumbnails, from p->next on, round to the start; what's done is left */
/* folder + name into one path; 0 when it doesn't fit (a cut path is another file: not used) */
static int join(char *out, size_t n, const char *dir, const char *name)
{
    return sx_fitsn(out, n, "%s/%s", strcmp(dir, "/") ? dir : "", name);
}

static void work_gallery(Prev *p, FILE *out)
{
    int size = tile_size(p);
    for (int k = 0; k < p->n_tile; k++) {
        int i = (p->next + k) % p->n_tile;
        Tile *t = &p->tile[i];
        if (t->state != T_WAIT)
            continue;
        char full[PATH_MAX], th[PATH_MAX];
        if (!join(full, sizeof full, p->path, t->name))
            continue;
        int temp = 0;
        if (thumb_make(full, size, th, sizeof th, &temp))
            fprintf(out, "T%d\t%d\t%s\n", i, temp, th);
        else
            fprintf(out, "F%d\n", i);
    }
}

/* -- the lines (in the window) -- */
static void text_add(Prev *p, const char *l)
{
    size_t k = strlen(l);
    char *t = realloc(p->text, p->text_len + k + 2);
    if (!t)
        return;
    p->text = t;
    memcpy(p->text + p->text_len, l, k);
    p->text_len += k;
    p->text[p->text_len++] = '\n';
    p->text[p->text_len] = 0;
    p->box_new = 1;
}

static void add_detail(Prev *p, const char *label, const char *value);

static void job_line(Prev *p, char *l)
{
    SxApp *a = p->base.win->app;
    /* each kind of line only from the job that makes it: a picture to load and delete (P) only
     * from the media job, tiles (T, F: a temp thumbnail is deleted later) only from the gallery's,
     * so a line slipped into another job's output can't delete a file */
    int ok = l[0] == 'P' ? p->job == JOB_MEDIA
           : l[0] == 'T' || l[0] == 'F' ? p->job == JOB_GALLERY
           : l[0] == 'L' || l[0] == 'N' || l[0] == 'E' ? p->job == JOB_ARCHIVE
           : l[0] == 'M' ? p->job == JOB_TYPE : 0;
    if (!ok)
        return;
    switch (l[0]) {
    case 'P':                       /* the media picture: read, the file goes */
        if (p->img)
            sx_image_free(p->img);
        p->img = sx_pic_load(a, l + 1, 0);
        unlink(l + 1);
        break;
    case 'L':
        text_add(p, l + 1);
        break;
    case 'N':
    case 'E':
        add_detail(p, _("Contents"), l + 1);
        break;
    case 'M':
        add_detail(p, _("Type"), l + 1);
        if (!p->text)
            p->icon = icon_for(a, l + 1, icon_by_name(p->path), sx_pt(a, 96));
        break;
    case 'T': {
        int i = atoi(l + 1), temp = 0;
        char *tab = strchr(l, '\t'), *tab2 = tab ? strchr(tab + 1, '\t') : NULL;
        if (i < 0 || i >= p->n_tile || !tab2)
            break;
        temp = atoi(tab + 1);
        Tile *t = &p->tile[i];
        if (t->temp && t->thumb && strcmp(t->thumb, tab2 + 1))
            unlink(t->thumb);
        free(t->thumb);
        if (t->img)                 /* the smaller one it had until now */
            sx_image_free(t->img);
        t->img = NULL;
        t->thumb = strdup(tab2 + 1);
        t->temp = temp;
        t->made = p->job_size;
        t->state = T_READY;
        p->next = i + 1;
        break;
    }
    case 'F': {
        int i = atoi(l + 1);
        if (i >= 0 && i < p->n_tile) {
            p->tile[i].state = p->tile[i].thumb ? T_READY : T_NONE;
            p->next = i + 1;
        }
        break;
    }
    }
}

/* ---- the gallery ---- */
static void gallery_clear(Prev *p)
{
    for (int i = 0; i < p->n_tile; i++) {
        Tile *t = &p->tile[i];
        if (t->img)
            sx_image_free(t->img);
        if (t->temp && t->thumb)
            unlink(t->thumb);
        free(t->thumb);
        free(t->name);
        free(t->owner);
        free(t->desc);
    }
    free(p->tile);
    p->tile = NULL;
    p->n_tile = 0;
    p->sel = -1;
    *p->keep = 0;
    p->top = 0;
    p->next = 0;
}

/* the Details list & the gallery: the folder's own order, as its column has it (main.c, ent_cmp) */
static FolderSort LIST_SORT;

static const char *ext_of(const char *name)
{
    const char *d = strrchr(name, '.');
    return d && d != name ? d + 1 : "";
}

static int list_cmp(const void *a, const void *b)
{
    const Tile *x = a, *y = b;
    int r = 0;
    switch (LIST_SORT.by) {
    case SORT_DATE: r = x->mtime > y->mtime ? -1 : x->mtime < y->mtime; break;
    case SORT_SIZE: r = x->size > y->size ? -1 : x->size < y->size; break;
    case SORT_TYPE: r = strcasecmp(ext_of(x->name), ext_of(y->name)); break;
    default: r = nat_cmp(x->name, y->name); break;
    }
    if (LIST_SORT.reverse)
        r = -r;
    return r ? r : nat_cmp(x->name, y->name);
}

/* the folder's files (not its folders: a tile of the same folder icon only pushes the files
 * you're looking for further down), sorted, then the job that makes the thumbnails */
/* thumbnails in this folder? the setting: always, never, or not on a network disk (there making
 * them means reading every file over the wire) */
/* a folder on a network disk: reading all of it goes over the wire, and while it does, everything
 * else waits for the same connection (the window too) */
static int on_network(const char *path)
{
    struct statfs fs;
    if (statfs(path, &fs) != 0)
        return 0;
    switch ((unsigned long) fs.f_type) {
    case 0x6969UL:                      /* NFS */
    case 0x517BUL:                      /* SMB */
    case 0xFF534D42UL:                  /* CIFS */
    case 0xFE534D42UL:                  /* SMB2 */
    case 0x65735546UL:                  /* FUSE: sshfs, rclone … */
    case 0x73757245UL:                  /* Coda */
    case 0x5346414FUL:                  /* AFS */
        return 1;
    }
    return 0;
}

static int thumbs_allowed(const char *path)
{
    if (SET.thumbs == 0)
        return 1;
    if (SET.thumbs == 2)
        return 0;
    return !on_network(path);
}

/* choosing for a program: the folder is read again (a download running there), the selected file stays selected */
static void keep_note(Prev *p, char *out, size_t n)
{
    snprintf(out, n, "%s", !files_choosing() ? "" : p->sel >= 0 && p->sel < p->n_tile ? p->tile[p->sel].name : p->keep);
}

static void keep_select(Prev *p)
{
    for (int i = 0; *p->keep && i < p->n_tile; i++)
        if (!strcmp(p->tile[i].name, p->keep))
            p->sel = i;
    *p->keep = 0;
}

static void gallery_start(SxApp *a, void *d)
{
    (void) a;
    Prev *p = d;
    p->gallery_timer = 0;
    int thumbs_here = thumbs_allowed(p->path);
    DIR *dir = opendir(p->path);
    if (!dir)
        return;
    int cap = 0, hidden = files_hidden_shown();
    struct dirent *e;
    while ((e = readdir(dir))) {
        if (e->d_name[0] == '.' && (!hidden || !strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")))
            continue;
        int isdir = e->d_type == DT_DIR;
        if (e->d_type == DT_LNK || e->d_type == DT_UNKNOWN) {
            char full[PATH_MAX];
            struct stat st;
            isdir = join(full, sizeof full, p->path, e->d_name) && stat(full, &st) == 0 && S_ISDIR(st.st_mode);
        }
        if (isdir)
            continue;
        if (p->n_tile == cap) {
            cap = cap ? cap * 2 : 64;
            p->tile = realloc(p->tile, sizeof *p->tile * (size_t) cap);
        }
        Tile *t = &p->tile[p->n_tile++];
        memset(t, 0, sizeof *t);
        t->name = strdup(e->d_name);
    }
    closedir(dir);
    p->fsort = sort_get(p->path);
    p->details = p->fsort.details;
    if (p->details) {               /* the list: size, date, permissions, owner of each, its own order */
        char who[64][2][64];        /* the owners seen, by number (a folder has few) */
        int nwho = 0;
        for (int i = 0; i < p->n_tile; i++) {
            Tile *t = &p->tile[i];
            char full[PATH_MAX];
            struct stat st, ls;
            memset(&ls, 0, sizeof ls);  /* gone, or a path too long: nothing known about it */
            if (!join(full, sizeof full, p->path, t->name))
                *full = 0;
            t->link = lstat(full, &ls) == 0 && S_ISLNK(ls.st_mode);
            if (stat(full, &st) != 0)
                st = ls;
            t->size = st.st_size, t->mtime = st.st_mtime, t->mode = st.st_mode;
            char num[24];
            snprintf(num, sizeof num, "%u", (unsigned) st.st_uid);
            const char *name = NULL;
            for (int k = 0; k < nwho && !name; k++)
                if (!strcmp(who[k][0], num))
                    name = who[k][1];
            if (!name) {
                struct passwd *pw = getpwuid(st.st_uid);
                if (nwho < 64) {
                    snprintf(who[nwho][0], sizeof who[0][0], "%s", num);
                    snprintf(who[nwho][1], sizeof who[0][1], "%s", pw ? pw->pw_name : num);
                    name = who[nwho++][1];
                } else {
                    name = pw ? pw->pw_name : num;
                }
            }
            t->owner = strdup(name);
        }
        LIST_SORT = p->fsort;
        if (p->n_tile > 1)
            qsort(p->tile, (size_t) p->n_tile, sizeof *p->tile, list_cmp);
        thumbs_here = 0;            /* rows have small icons: no thumbnails to make */
    } else if (p->n_tile > 1) {     /* an empty folder has no list at all (NULL) */
        /* the gallery: dates & sizes only for that; on a network disk only with Thumbnails Always (it reads
         * every file over the wire, as thumbnails do), else by name there */
        int read = (p->fsort.by == SORT_DATE || p->fsort.by == SORT_SIZE) && (SET.thumbs == 0 || !on_network(p->path));
        FolderSort order = read || p->fsort.by == SORT_NAME || p->fsort.by == SORT_TYPE ? p->fsort
                                                                                        : (FolderSort) { SORT_NAME, 0, 0 };
        if (read)
            for (int i = 0; i < p->n_tile; i++) {
                Tile *t = &p->tile[i];
                char full[PATH_MAX];
                struct stat st;
                if (join(full, sizeof full, p->path, t->name) && stat(full, &st) == 0)
                    t->size = st.st_size, t->mtime = st.st_mtime;
            }
        LIST_SORT = order;              /* all of them: only what's in view is drawn and kept */
        qsort(p->tile, (size_t) p->n_tile, sizeof *p->tile, list_cmp);
    }
    keep_select(p);
    int any = 0;
    for (int i = 0; i < p->n_tile; i++) {
        Tile *t = &p->tile[i];
        t->kind = sx_pic_kind(t->name);
        t->state = t->kind != SX_PIC_NONE && thumbs_here ? T_WAIT : T_NONE;
        any |= t->state == T_WAIT;
    }
    p->next = 0;
    if (any)
        job_start(p, JOB_GALLERY, work_gallery);
    sx_widget_redraw(&p->base);
}

/* scrolled to tiles still waiting while the job is busy elsewhere: it starts again from there */
static void gallery_restart(SxApp *a, void *d)
{
    (void) a;
    Prev *p = d;
    p->restart_timer = 0;
    if (!p->is_dir || !p->n_tile || !p->cols)
        return;
    int first = p->top / (p->rows_h ? p->rows_h : 1) * p->cols;
    int last = first + (p->gh / (p->rows_h ? p->rows_h : 1) + 2) * p->cols;
    int wait = -1;
    for (int i = first; i < last && i < p->n_tile; i++)
        if (p->tile[i].state == T_WAIT) {
            wait = i;
            break;
        }
    if (wait < 0)
        return;
    if (p->job == JOB_GALLERY && p->next <= wait && wait < p->next + (last - first))
        return;                     /* it's coming */
    p->next = wait;
    job_start(p, JOB_GALLERY, work_gallery);
}

static int cmp_tile_str(const void *a, const void *b)
{
    return strcmp(*(const char *const *) a, *(const char *const *) b);
}

static void draw_sel_frame(Prev *p, SxCanvas *c, int x, int y, int bw, int bh)
{
    if (p->sel_mode != 1 || !p->sel_active)
        return;
    SxApp *a = p->base.win->app;
    SxTheme *t = &a->theme;
    int rx0 = x + (p->sel_x0 < p->sel_x1 ? p->sel_x0 : p->sel_x1);
    int rx1 = x + (p->sel_x0 > p->sel_x1 ? p->sel_x0 : p->sel_x1);
    int cy0 = p->sel_y0 < p->sel_y1 ? p->sel_y0 : p->sel_y1;
    int cy1 = p->sel_y0 > p->sel_y1 ? p->sel_y0 : p->sel_y1;
    int ry0 = y + cy0 - p->top;
    int ry1 = y + cy1 - p->top;
    if (rx0 < x) rx0 = x;
    if (rx1 > x + bw - 1) rx1 = x + bw - 1;
    if (ry0 < y) ry0 = y;
    if (ry1 > y + bh - 1) ry1 = y + bh - 1;
    int rw = rx1 - rx0 + 1, rh_box = ry1 - ry0 + 1, bpx = sx_pt(a, 1) > 1 ? sx_pt(a, 1) : 1;
    if (rw > 1 && rh_box > 1) {
        sx_fill(c, &t->accent, rx0, ry0, rw, bpx);
        sx_fill(c, &t->accent, rx0, ry1 - bpx + 1, rw, bpx);
        sx_fill(c, &t->accent, rx0, ry0, bpx, rh_box);
        sx_fill(c, &t->accent, rx1 - bpx + 1, ry0, bpx, rh_box);
    }
}

/* how many across in a width of bw, with pictures of this size (pt) */
static int gallery_cols(SxApp *a, int bw, int pt)
{
    int gap = sx_pt(a, 4.5), want = sx_pt(a, pt);
    if (SET.tile_zoomed && want > ZOOM_MOST)
        want = ZOOM_MOST;
    int cols = (bw + gap) / (want + gap), least = SET.tile_zoomed ? 1 : 3;
    return cols < least ? least : cols;
}

/* a tile's width, its picture's box and a row's height, then */
static void gallery_measure(SxApp *a, int bw, int cols, int *tw, int *pw, int *rh)
{
    int gap = sx_pt(a, 4.5);
    XftFont *f = a->font_small ? a->font_small : a->font;
    *tw = (bw - (cols - 1) * gap) / cols;
    *pw = SET.tile_zoomed && *tw > ZOOM_MOST ? ZOOM_MOST : *tw;
    *rh = *pw + (SET.names ? sx_font_height(f) + sx_pt(a, 3) : 0) + gap;
}

static void gallery_paint(Prev *p, SxCanvas *c, int x, int y, int bw, int bh)
{
    SxApp *a = p->base.win->app;
    SxTheme *t = &a->theme;
    int gap = sx_pt(a, 4.5), cols = gallery_cols(a, bw, TILE), tw, pw, rh;
    gallery_measure(a, bw, cols, &tw, &pw, &rh);
    if (tw < sx_pt(a, 12))
        return;
    XftFont *f = a->font_small ? a->font_small : a->font;
    int nh = rh - pw - gap;
    p->cols = cols, p->tw = tw, p->pw = pw, p->rows_h = rh;
    p->gx = x, p->gy = y, p->gw = bw, p->gh = bh;
    int rows = (p->n_tile + cols - 1) / cols, content = rows * rh - gap;
    if (p->top > content - bh)
        p->top = content - bh;
    if (p->top < 0)
        p->top = 0;
    sx_canvas_clip(c, x, y, bw, bh);
    int first_row = p->top / rh, last_row = (p->top + bh) / rh;
    char **marked_names;                /* the marked ones: sorted once per paint for O(log M) lookup */
    int n_marked = files_marked_names(p->path, &marked_names);
    if (n_marked > 1)
        qsort(marked_names, (size_t) n_marked, sizeof *marked_names, cmp_tile_str);
    for (int i = 0; i < p->n_tile; i++) {
        int r = i / cols, col = i % cols;
        Tile *tl = &p->tile[i];
        if (r < first_row - 2 || r > last_row + 2) {   /* far off: its picture can go */
            if (tl->img && !tl->temp) {
                sx_image_free(tl->img);
                tl->img = NULL;
            }
            continue;
        }
        if (r < first_row || r > last_row)
            continue;
        int tx = x + col * (tw + gap), ty = y + r * rh - p->top;
        int marked = n_marked > 0 &&
                     bsearch(&tl->name, marked_names, (size_t) n_marked, sizeof *marked_names, cmp_tile_str) != NULL;
        if (i == p->sel || marked) {    /* marked: stronger, as in the columns */
            XftColor m;
            sx_color_mix(a, &t->bg, &t->accent, marked ? 60 : 35, &m);
            sx_fill(c, &m, tx - sx_pt(a, 1.5), ty - sx_pt(a, 1.5), tw + sx_pt(a, 3), pw + nh + sx_pt(a, 1.5));
        }
        if (!tl->img && tl->thumb) {    /* (waiting for a larger one: this one so long) */
            tl->img = sx_pic_load(a, tl->thumb, pw);
            tl->img_box = pw;
        }
        SxImage *im = tl->img;
        if (im) {
            /* fitted into the tile, never blown up; but read for a smaller tile (Ctrl+wheel still turning) it was
             * made smaller for that: then up to this one's size, until it's read again (zoom_done) */
            int iw = im->w, ih = im->h, side = iw > ih ? iw : ih;
            if (side > pw || (tl->img_box < pw && side >= tl->img_box))
                iw = iw * pw / side, ih = ih * pw / side;
            iw = iw < 1 ? 1 : iw, ih = ih < 1 ? 1 : ih;
            sx_image_draw(c, im, tx + (tw - iw) / 2, ty + (pw - ih) / 2, iw, ih);
        } else {
            if (!tl->icon)              /* the type's icon, filling most of the tile (millerX 0.8.4) */
                tl->icon = icon_for(a, NULL, icon_by_name(tl->name), pw * 3 / 4);
            if (tl->icon) {
                int is = pw * 3 / 4;
                sx_image_draw(c, tl->icon, tx + (tw - is) / 2, ty + (pw - is) / 2, is, is);
            }
        }
        if (SET.names) {
            char fit[NAME_MAX + 8];
            sx_text_fit_middle(a, f, tl->name, tw, fit, sizeof fit);   /* the ending stays */
            int lw = sx_text_width(a, f, fit);
            sx_text(c, f, i == p->sel || marked ? &t->fg : &t->dim, tx + (tw - lw) / 2, ty + pw + sx_pt(a, 1.5), fit);
        }
    }
    for (int k = 0; k < n_marked; k++)
        free(marked_names[k]);
    free(marked_names);
    draw_sel_frame(p, c, x, y, bw, bh);
    sx_canvas_unclip(c);
    /* a thin bar on the right when there's more */
    if (content > bh) {
        int th = bh * bh / content, ty = y + (bh - th) * p->top / (content - bh);
        sx_fill(c, &t->border, x + bw + sx_pt(a, 3), ty, sx_pt(a, 2.25), th);
    }
}

/* ---- the Details list: one row per file, headers on top (millerX 0.9.5, random_guy) ---- */
static void perm_text(mode_t m, int link, char out[11])
{
    static const char rwx[] = "rwxrwxrwx";
    out[0] = link ? 'l' : '-';
    for (int i = 0; i < 9; i++)
        out[i + 1] = m & (1u << (8 - i)) ? rwx[i] : '-';
    out[10] = 0;
}

/* a type in words ("JPEG image"), the few seen kept: a folder has few kinds */
static const char *type_words(const char *full)
{
    static char mime[32][96], words[32][96];
    static int n, next;
    char m[96];
    sx_mime_type(full, m, sizeof m);
    for (int i = 0; i < n; i++)
        if (!strcmp(mime[i], m))
            return words[i];
    int k = n < 32 ? n++ : next++ % 32;
    snprintf(mime[k], sizeof mime[k], "%s", m);
    mime_describe(m, words[k], sizeof words[k]);
    return words[k];
}

static void list_paint(Prev *p, SxCanvas *c, int x, int y, int bw, int bh)
{
    SxApp *a = p->base.win->app;
    SxTheme *t = &a->theme;
    XftFont *f = a->font;
    int pad = sx_pt(a, 6), rh = sx_font_height(f) + 2 * sx_pt(a, 3), is = sx_pt(a, 12);
    /* the columns: Name takes what's left; when the pane is narrow, Owner goes first, then
     * Permissions, Type, Modified and Size (from the right) */
    /* TRANSLATORS: the headers of the Details list in the preview */
    const char *title[6] = { _("Name"), _("Size"), _("Type"), _("Modified"), _("Permissions"), _("Owner") };
    int by[6] = { SORT_NAME, SORT_SIZE, SORT_TYPE, SORT_DATE, -1, -1 };
    int want[6] = { 0 };
    want[1] = sx_text_width(a, f, "999.9 MB");
    want[2] = sx_pt(a, 105);
    want[3] = sx_text_width(a, f, "2026-12-31 23:59");
    want[4] = sx_text_width(a, f, "-rwxrwxrwx");
    want[5] = sx_text_width(a, f, "user");
    for (int i = 0; i < p->n_tile; i++)
        if (p->tile[i].owner) {
            int k = sx_text_width(a, f, p->tile[i].owner);
            if (k > want[5])
                want[5] = k;
        }
    for (int k = 1; k < 6; k++) {
        int hwid = sx_text_width(a, f, title[k]) + sx_text_width(a, f, " ▲");
        if (hwid > want[k])
            want[k] = hwid;
        want[k] += pad;
    }
    /* a narrow pane: Owner gives way first, then Permissions, Type, Modified, Size */
    static const int give_way[5] = { 5, 4, 2, 3, 1 };
    int shown[6] = { 1, 1, 1, 1, 1, 1 }, name_min = sx_pt(a, 105);
    for (int g = 0;; g++) {
        int used = 0;
        for (int k = 1; k < 6; k++)
            used += shown[k] ? want[k] : 0;
        if (bw - used >= name_min || g == 5) {
            want[0] = bw - used;
            break;
        }
        shown[give_way[g]] = 0;
    }
    int col[6], n = 0;                  /* the shown ones, in their order */
    for (int k = 0; k < 6; k++)
        if (shown[k])
            col[n++] = k;
    p->nh = n;
    for (int j = 0, cx = x; j < n; j++) {
        p->hx[j] = cx, p->hw[j] = want[col[j]], p->hby[j] = by[col[j]];
        cx += want[col[j]];
    }
    /* the header row: a click sorts the folder by it; the one it's sorted by has its arrow (up: A to
     * Z, oldest, smallest first) */
    p->head_h = rh;
    XftColor band;
    sx_color_mix(a, &t->bg, &t->fg, 8, &band);
    sx_fill(c, &band, x, y, bw, rh);
    int down = (p->fsort.by == SORT_DATE || p->fsort.by == SORT_SIZE) != p->fsort.reverse;
    for (int j = 0; j < n; j++) {
        int k = col[j];
        char h[96], fit[96];
        snprintf(h, sizeof h, "%s%s", title[k], by[k] == p->fsort.by ? (down ? " ▼" : " ▲") : "");
        sx_text_fit(a, f, h, p->hw[j] - pad, fit, sizeof fit);
        sx_text(c, f, by[k] == p->fsort.by ? &t->fg : &t->dim, p->hx[j] + pad / 2, y + sx_pt(a, 3), fit);
    }
    sx_fill(c, &t->border, x, y + rh - 1, bw, 1);
    int ly = y + rh, lh = bh - rh;
    p->cols = 1, p->tw = bw, p->rows_h = rh;
    p->gx = x, p->gy = ly, p->gw = bw, p->gh = lh;
    int content = p->n_tile * rh;
    if (p->top > content - lh)
        p->top = content - lh;
    if (p->top < 0)
        p->top = 0;
    sx_canvas_clip(c, x, ly, bw, lh);
    char **marked_names;
    int n_marked = files_marked_names(p->path, &marked_names);
    if (n_marked > 1)
        qsort(marked_names, (size_t) n_marked, sizeof *marked_names, cmp_tile_str);
    for (int i = p->top / rh; i < p->n_tile && i * rh - p->top < lh; i++) {
        Tile *tl = &p->tile[i];
        int ry = ly + i * rh - p->top, ty = ry + sx_pt(a, 3);
        int marked = n_marked > 0 &&
                     bsearch(&tl->name, marked_names, (size_t) n_marked, sizeof *marked_names, cmp_tile_str) != NULL;
        if (i == p->sel || marked) {
            XftColor m;
            sx_color_mix(a, &t->bg, &t->accent, marked ? 60 : 35, &m);
            sx_fill(c, &m, x, ry, bw, rh);
        }
        const XftColor *fg = i == p->sel || marked ? &t->fg : &t->fg, *dim = i == p->sel || marked ? &t->fg : &t->dim;
        char full[PATH_MAX], v[128], fit[NAME_MAX + 8];
        if (!join(full, sizeof full, p->path, tl->name))
            *full = 0;
        SxImage *ic = icon_for(a, NULL, icon_by_name(tl->name), is);
        if (ic)
            sx_image_draw(c, ic, p->hx[0] + pad / 2, ry + (rh - is) / 2, is, is);
        sx_text_fit_middle(a, f, tl->name, p->hw[0] - is - pad * 2, fit, sizeof fit);   /* the ending stays */
        sx_text(c, f, tl->link ? dim : fg, p->hx[0] + is + pad, ty, fit);
        for (int j = 1; j < n; j++) {
            int k = col[j];
            switch (k) {
            case 1: human_size(v, sizeof v, tl->size); break;
            case 2:
                if (!tl->desc)
                    tl->desc = strdup(type_words(full));
                snprintf(v, sizeof v, "%s", tl->desc);
                break;
            case 3: {
                struct tm tm;
                localtime_r(&tl->mtime, &tm);
                strftime(v, sizeof v, "%Y-%m-%d %H:%M", &tm);
                break;
            }
            case 4: perm_text(tl->mode, tl->link, v); break;
            default: snprintf(v, sizeof v, "%s", tl->owner ? tl->owner : ""); break;
            }
            sx_text_fit(a, f, v, p->hw[j] - pad, fit, sizeof fit);
            int tx = p->hx[j] + pad / 2;
            if (k == 1)                 /* sizes line up on the right */
                tx = p->hx[j] + p->hw[j] - pad / 2 - sx_text_width(a, f, fit);
            sx_text(c, f, k == 1 || k == 3 ? fg : dim, tx, ty, fit);
        }
    }
    for (int k = 0; k < n_marked; k++)
        free(marked_names[k]);
    free(marked_names);
    draw_sel_frame(p, c, x, ly, bw, lh);
    sx_canvas_unclip(c);
    if (content > lh) {                 /* a thin bar on the right when there's more */
        int th = lh * lh / content, by2 = ly + (lh - th) * p->top / (content - lh);
        sx_fill(c, &t->border, x + bw + sx_pt(a, 3), by2, sx_pt(a, 2.25), th);
    }
}

/* a click on a header of the Details list (window coordinates): the folder sorted by it, the same
 * one again turns it round. 1: it was on the headers */
static int list_header_click(Prev *p, int wx, int wy)
{
    if (!p->details || !p->head_h || wy < p->gy - p->head_h || wy >= p->gy)
        return 0;
    for (int k = 0; k < p->nh; k++)
        if (wx >= p->hx[k] && wx < p->hx[k] + p->hw[k]) {
            if (p->hby[k] < 0)
                return 1;               /* Permissions, Owner: only shown */
            char path[PATH_MAX];
            snprintf(path, sizeof path, "%s", p->path);
            FolderSort s = sort_get(path);
            s.reverse = s.by == p->hby[k] ? !s.reverse : 0;
            s.by = p->hby[k];
            sort_set(path, s);
            files_sorting_changed(path);
            return 1;
        }
    return 1;
}

static int gallery_at(Prev *p, int wx, int wy)
{
    if (!p->cols || !p->rows_h || wx < p->gx || wy < p->gy || wx >= p->gx + p->gw || wy >= p->gy + p->gh)
        return -1;
    int gap = sx_pt(p->base.win->app, 4.5);
    int col = (wx - p->gx) / (p->tw + gap), r = (wy - p->gy + p->top) / p->rows_h;
    if (col >= p->cols || (wx - p->gx) % (p->tw + gap) > p->tw)
        return -1;
    int i = r * p->cols + col;
    return i < p->n_tile ? i : -1;
}

/* ---- showing something ---- */
static void clear(Prev *p)
{
    job_stop(p);
    count_stop(p);
    count_remember(p, NULL, 0);
    p->count_want = 0;
    p->box_new = 1;
    p->many = 0;
    if (p->gallery_timer)
        sx_after_cancel(p->base.win->app, p->gallery_timer);
    if (p->restart_timer)
        sx_after_cancel(p->base.win->app, p->restart_timer);
    p->gallery_timer = p->restart_timer = 0;
    p->sel_mode = p->sel_active = 0;
    p->press_tile = -1;
    sx_drag_repeat_stop(&p->base);
    gallery_clear(p);
    if (p->img)
        sx_image_free(p->img);
    p->img = NULL;
    p->img_box = 0;
    free(p->text);
    p->text = NULL;
    p->text_len = 0;
    p->icon = NULL;
    p->n_detail = 0;
    p->picture = 0;
    p->has = 0;
    p->is_dir = 0;
    p->cols = 0;
}

static void add_detail(Prev *p, const char *label, const char *value)
{
    for (int i = 0; i < p->n_detail; i++)
        if (!strcmp(p->detail[i][0], label)) {      /* again: the newer value */
            snprintf(p->detail[i][1], sizeof p->detail[0][1], "%.299s", value);
            return;
        }
    if (p->n_detail >= DETAILS)
        return;
    snprintf(p->detail[p->n_detail][0], sizeof p->detail[0][0], "%s", label);
    snprintf(p->detail[p->n_detail][1], sizeof p->detail[0][1], "%.299s", value);
    p->n_detail++;
}

static char *read_text(const char *path, off_t size)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    size_t want = size < 256 * 1024 ? (size_t) size : 256 * 1024;
    char *b = malloc(want + 1);
    size_t got = b ? fread(b, 1, want, f) : 0;
    fclose(f);
    if (!b)
        return NULL;
    b[got] = 0;
    if (memchr(b, 0, got)) {        /* a 0 byte: not text */
        free(b);
        return NULL;
    }
    return b;
}

void preview_show(SxWidget *w, const char *path)
{
    Prev *p = (Prev *) w;
    SxApp *a = w->win->app;
    struct stat now;
    if (path && p->has && !strcmp(path, p->path) && stat(path, &now) == 0 && now.st_ino == p->ino &&
        now.st_mtime == p->mtime && now.st_size == p->size)
        return;                     /* the same, unchanged (the columns were read again): as it is */
    char keep[NAME_MAX + 1] = "";
    if (path && p->has && p->is_dir && !strcmp(path, p->path))
        keep_note(p, keep, sizeof keep);
    clear(p);
    sx_widget_redraw(w);
    if (!path)
        return;
    snprintf(p->keep, sizeof p->keep, "%s", keep);
    snprintf(p->path, sizeof p->path, "%s", path);
    struct stat ls, st;
    if (lstat(path, &ls) != 0)
        return;
    p->has = 1;
    int ok = stat(path, &st) == 0;
    if (!ok)
        st = ls;
    p->ino = st.st_ino, p->mtime = st.st_mtime, p->size = st.st_size;
    char v[300];
    if (S_ISDIR(st.st_mode)) {
        p->is_dir = 1;
        int n = 0, hidden = 0;
        DIR *d = opendir(path);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)))
                if (strcmp(e->d_name, ".") && strcmp(e->d_name, ".."))
                    e->d_name[0] == '.' ? hidden++ : n++;
            closedir(d);
            snprintf(v, sizeof v, ngettext("%d item", "%d items", (unsigned long) n), n);
            if (hidden)
                snprintf(v + strlen(v), sizeof v - strlen(v), _(" (and %d hidden)"), hidden);
            p->gallery_timer = sx_after(a, GALLERY_DELAY, gallery_start, p);  /* as root too: lib/pic.c reads as root never */
        } else {
            snprintf(v, sizeof v, "%s", _("can't be opened (no permission)"));
        }
        add_detail(p, _("Folder"), v);
        char *one[] = { (char *) path };
        if (d)
            count_remember(p, one, 1);
        if (d && !counts_itself(path)) {    /* not by itself (a network folder, or the setting): Count */
            add_detail(p, _("In all"), "");
            p->count_want = 1;
        } else if (d) {                 /* how big with everything in it: counted meanwhile */
            count_start(p, one, 1, 1);
            add_detail(p, _("In all"), _("… counting"));
        }
    } else {
        human_size(v, sizeof v, (long long) st.st_size);
        /* TRANSLATORS: a row name in the preview: how big it is */
        add_detail(p, _("Size"), v);
        if (S_ISREG(st.st_mode)) {      /* "PNG image", as people say it */
            char mime[128];
            sx_mime_type(path, mime, sizeof mime);
            if (*mime && strcmp(mime, "application/octet-stream")) {
                mime_describe(mime, v, sizeof v);
                add_detail(p, _("Type"), v);
            }
        }
        int kind = S_ISREG(st.st_mode) ? sx_pic_kind(path) : SX_PIC_NONE;
        const char *byname = icon_by_name(path);
        /* As root, an archive listing would be read with uid 0 by libarchive, a parser of outside
         * data: only the details and the type icon (millerX 0.8.6, rizitis, #5). Pictures, video
         * and PDFs are shown: libslynx reads them as root never (lib/pic.c, not_as_root: the
         * file's owner or nobody does it). Text stays: our own code reads it. */
        int root_guard = geteuid() == 0 && S_ISREG(st.st_mode) && kind == SX_PIC_NONE && is_archive(path);
        if (root_guard) {
            p->icon = icon_for(a, NULL, byname, sx_pt(a, 96));
        } else if (kind == SX_PIC_OWN) {
            p->picture = 1;
        } else if (kind != SX_PIC_NONE) {
            p->icon = icon_for(a, NULL, byname, sx_pt(a, 96));    /* until the picture's there */
            job_start(p, JOB_MEDIA, work_media);
        } else if (S_ISREG(st.st_mode) && is_archive(path)) {
            p->icon = icon_for(a, NULL, "package-x-generic", sx_pt(a, 96));
            job_start(p, JOB_ARCHIVE, work_archive);
        } else if (S_ISREG(st.st_mode) && st.st_size > 0 && (p->text = read_text(path, st.st_size))) {
            p->text_len = strlen(p->text);
            p->box_new = 1;
        } else {
            p->icon = icon_for(a, NULL, byname, sx_pt(a, 96));
            if (S_ISREG(st.st_mode))
                job_start(p, JOB_TYPE, work_type);
        }
    }
    struct tm tm;
    localtime_r(&st.st_mtime, &tm);
    strftime(v, sizeof v, "%Y-%m-%d %H:%M", &tm);
    add_detail(p, _("Modified"), v);
    {                                   /* where it is: its folder (~ for your home) */
        char dir[PATH_MAX];
        snprintf(dir, sizeof dir, "%s", path);
        char *sl = strrchr(dir, '/');
        if (sl)
            *(sl == dir ? sl + 1 : sl) = 0;
        const char *home = getenv("HOME");
        size_t hl = home ? strlen(home) : 0;
        char addr[PATH_MAX];
        if (net_address(dir, addr, sizeof addr))      /* on a server: sftp://biz/var, not /run/… */
            snprintf(v, sizeof v, "%.*s", (int) sizeof v - 1, addr);     /* shown: a cut is fine */
        else if (hl > 1 && !strncmp(dir, home, hl) && (dir[hl] == '/' || !dir[hl]))
            snprintf(v, sizeof v, "~%s", dir + hl);
        else
            snprintf(v, sizeof v, "%.*s", (int) sizeof v - 1, dir);
        if (strcmp(path, "/"))
            add_detail(p, _("Where"), v);
    }
    char perm[11] = "----------";
    mode_t m = st.st_mode;
    perm[0] = S_ISDIR(m) ? 'd' : S_ISLNK(ls.st_mode) ? 'l' : '-';
    const char *rwx = "rwxrwxrwx";
    for (int i = 0; i < 9; i++)
        if (m & (1 << (8 - i)))
            perm[1 + i] = rwx[i];
    if (m & S_ISUID)                    /* setuid, setgid, sticky: as ls shows them */
        perm[3] = perm[3] == 'x' ? 's' : 'S';
    if (m & S_ISGID)
        perm[6] = perm[6] == 'x' ? 's' : 'S';
    if (m & S_ISVTX)
        perm[9] = perm[9] == 'x' ? 't' : 'T';
    /* The number as ls and chmod say it: 755, four digits only with setuid, setgid or sticky */
    snprintf(v, sizeof v, (m & 07000) ? "%s   %04o" : "%s   %03o", perm, (unsigned) (m & 07777));
    add_detail(p, _("Permissions"), v);
    /* No name for an id (NFS, a stick from another machine): its number, as ls does */
    struct passwd *pw = getpwuid(st.st_uid);
    struct group *gr = getgrgid(st.st_gid);
    char uid[24], gid[24];
    snprintf(uid, sizeof uid, "%u", (unsigned) st.st_uid);
    snprintf(gid, sizeof gid, "%u", (unsigned) st.st_gid);
    snprintf(v, sizeof v, _("%s, group %s"), pw ? pw->pw_name : uid, gr ? gr->gr_name : gid);
    add_detail(p, _("Owner"), v);
    if (S_ISLNK(ls.st_mode)) {
        char to[PATH_MAX];
        ssize_t k = readlink(path, to, sizeof to - 1);
        if (k >= 0) {
            to[k] = 0;
            snprintf(v, sizeof v, "%.280s%s", to, ok ? "" : _(" (missing)"));
            add_detail(p, _("Points to"), v);
        }
    }
}

#define LINE_BYTES 1000             /* a line is shown that long at most (a minified file: one huge line) */

/* the text as the box shows it: a tab to the next fourth column, no \r, each line cut at
 * LINE_BYTES, never inside a character (malloc'd) */
static char *box_text(const char *s)
{
    size_t n = strlen(s), tabs = 0;
    for (size_t i = 0; i < n; i++)
        tabs += s[i] == '\t';
    char *o = malloc(n + tabs * 3 + 1);
    if (!o)
        return NULL;
    size_t k = 0, line = 0;             /* line: where this line starts in o */
    int col = 0, cut = 0;
    for (size_t i = 0; i < n; i++) {
        unsigned char ch = (unsigned char) s[i];
        if (ch == '\n') {
            o[k++] = '\n';
            line = k;
            col = cut = 0;
            continue;
        }
        if ((ch & 0xC0) != 0x80 && k - line >= LINE_BYTES)
            cut = 1;                    /* the rest of a long line: left out */
        if (cut)
            continue;
        if (ch == '\t') {
            do
                o[k++] = ' ';
            while (++col % 4);
        } else if (ch != '\r') {
            o[k++] = s[i];
            col += (ch & 0xC0) != 0x80; /* columns count characters, not bytes */
        }
    }
    o[k] = 0;
    return o;
}

/* the box over (x, y, bw, bh): its text when it changed, moved only when it moved (a paint that
 * moves it would paint again, and again) */
static void box_show(Prev *p, int x, int y, int bw, int bh)
{
    p->box_wanted = 1;
    if (p->box_new) {
        char *t = box_text(p->text);
        sx_textbox_wrap(p->box, !is_archive(p->path));    /* paragraphs go on in the next row; an archive has a name per row */
        sx_textbox_set(p->box, t ? t : "");
        free(t);
        p->box_new = 0;
    }
    SxWidget *b = p->box;
    if (b->x != x || b->y != y || b->w != bw || b->h != bh)
        sx_widget_place(b, x, y, bw, bh);
    if (!b->visible)
        sx_widget_show(b, 1);
}

/* ---- the bar on top of a folder's preview (random_guy, LQ; as millerX's):
 *   Gallery | Details   how every folder shows its files (slynxsys → Programs → millerSX too)
 *   then, when the folder is sorted its own way, how, as its column's bar says
 *   ✕                   that folder by name again ---- */
static void rect_line(SxCanvas *c, const XftColor *col, int x, int y, int w, int h)
{
    sx_fill(c, col, x, y, w, 1);
    sx_fill(c, col, x, y + h - 1, w, 1);
    sx_fill(c, col, x, y, 1, h);
    sx_fill(c, col, x + w - 1, y, 1, h);
}

static int folder_bar(Prev *p, SxCanvas *c, int x, int y, int room)
{
    SxApp *a = p->base.win->app;
    SxTheme *t = &a->theme;
    int bh = sx_control_height(a), in = sx_pt(a, 9), fh = sx_font_height(a->font), bx = x;
    /* TRANSLATORS: the bar on top of a folder's preview: its files as thumbnails, or as a list */
    const char *lab[2] = { _("Gallery"), _("Details") };
    for (int k = 0; k < 2; k++) {
        int tw = sx_text_width(a, a->font, lab[k]) + 2 * in, on = (k == 1) == (SET.folder_details != 0);
        XftColor fill;
        sx_color_mix(a, &t->bg, on ? &t->accent : &t->fg, on ? 30 : 6, &fill);
        sx_fill(c, &fill, bx, y, tw, bh);
        rect_line(c, &t->border, bx, y, tw, bh);
        sx_text(c, a->font, on ? &t->fg : &t->dim, bx + in, y + (bh - fh) / 2, lab[k]);
        p->bar[k][0] = bx, p->bar[k][1] = y, p->bar[k][2] = tw, p->bar[k][3] = bh;
        bx += tw - 1;
    }
    p->bar[2][2] = 0;
    FolderSort fs = p->fsort;
    if (fs.by != SORT_NAME || fs.reverse) {     /* "sorted by date, newest first   ✕" */
        XftFont *sf = a->font_small ? a->font_small : a->font;
        int xw = sx_text_width(a, a->font, "✕"), tx = bx + in, xx = x + room - xw;
        char s[200], fit[200];
        snprintf(s, sizeof s, _("sorted by %s"), sort_describe(fs));
        if (xx - in > tx) {
            sx_text_fit(a, sf, s, xx - in - tx, fit, sizeof fit);
            sx_text(c, sf, &t->dim, tx, y + (bh - sx_font_height(sf)) / 2, fit);
        }
        sx_text(c, a->font, &t->fg, xx, y + (bh - fh) / 2, "✕");
        p->bar[2][0] = xx - in / 2, p->bar[2][1] = y, p->bar[2][2] = xw + in, p->bar[2][3] = bh;
    }
    return y + bh;
}

/* a click on the bar: 0 Gallery, 1 Details, 2 ✕; -1 not on it */
static int bar_at(Prev *p, int ax, int ay)
{
    for (int k = 0; k < 3; k++)
        if (p->bar[k][2] && ax >= p->bar[k][0] && ax < p->bar[k][0] + p->bar[k][2] && ay >= p->bar[k][1] &&
            ay < p->bar[k][1] + p->bar[k][3])
            return k;
    return -1;
}

static void bar_pick(Prev *p, int k)
{
    SxApp *a = p->base.win->app;
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s", p->path);
    if (k == 2) {                   /* this folder by name again */
        sort_set(path, (FolderSort) { SORT_NAME, 0, SET.folder_details });
        files_sorting_changed(path);
        return;
    }
    if (k == SET.folder_details)
        return;
    SET.folder_details = k;         /* every folder: kept, and every millerSX hears it (settings_saved) */
    sx_setting_put("miller", "folder-details", k ? "on" : "off");
    sx_settings_save(a, "miller");
    files_sorting_changed(path);
}

static void paint_pane(Prev *p, SxCanvas *c);

/* the pane; the text box hidden when it showed no text */
/* the theme's font-mono, at the size it is now */
static void mono_open(Prev *p, SxApp *a)
{
    const char *mono = sx_theme_get("font-mono");
    XftFont *was = p->mono_own ? p->mono : NULL;
    p->fonts_seen = a->fonts_serial;
    p->mono = sx_font_open(a, mono && *mono ? mono : "monospace:size=10");
    p->mono_own = p->mono != NULL;
    if (!p->mono)
        p->mono = a->font;
    if (p->box)
        sx_textbox_font(p->box, p->mono);
    if (was)
        XftFontClose(a->dpy, was);
}

static void paint(SxWidget *w, SxCanvas *c)
{
    Prev *p = (Prev *) w;
    if (p->fonts_seen != w->win->app->fonts_serial)
        mono_open(p, w->win->app);      /* the fonts changed (slynxsys) */
    p->box_wanted = 0;
    paint_pane(p, c);
    if (!p->box_wanted && p->box->visible)
        sx_widget_show(p->box, 0);
}

static void paint_pane(Prev *p, SxCanvas *c)
{
    SxWidget *w = &p->base;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->bg, w->x, w->y, w->w, w->h);
    sx_fill(c, p->sizing ? &t->accent : &t->border, w->x, w->y, 1, w->h);   /* the edge to drag */
    if (!p->has)
        return;
    int pad = sx_pt(a, 12), x = w->x + pad, room = w->w - 2 * pad, y = w->y + pad;
    if (p->is_dir)                  /* Gallery | Details for all folders, its own order, ✕ (as millerX) */
        y = folder_bar(p, c, x, y, room) + pad;
    /* the name */
    const char *name = strrchr(p->path, '/') ? strrchr(p->path, '/') + 1 : p->path;
    char fit[600];
    sx_text_fit(a, a->font_heading, *name ? name : "/", room, fit, sizeof fit);
    sx_text(c, a->font_heading, &t->fg, x, y, fit);
    y += sx_font_height(a->font_heading) + pad;
    /* the details at the bottom; in a short panel right under the name instead, never over it (the
     * Gallery | Details bar and the name were drawn over in a small window: brobr), and the lines
     * that don't fit below are left out */
    int lh = sx_font_height(a->font) + sx_pt(a, 3);
    int dy = w->y + w->h - pad - p->n_detail * lh, lw = 0;
    if (dy < y + pad / 2)
        dy = y + pad / 2;
    for (int i = 0; i < p->n_detail; i++) {
        int k = sx_text_width(a, a->font, p->detail[i][0]);
        if (k > lw)
            lw = k;
    }
    sx_fill(c, &t->border, x, dy - pad / 2, room, 1);
    p->count_btn[2] = 0;
    const char *count_row = p->many ? _("Size") : _("In all");
    for (int i = 0; i < p->n_detail && dy + (i + 1) * lh <= w->y + w->h; i++) {
        sx_text(c, a->font, &t->dim, x, dy + i * lh, p->detail[i][0]);
        int vroom = room - lw - pad, btn = p->count_want && !strcmp(p->detail[i][0], count_row);
        /* TRANSLATORS: a button beside a folder's size: count it (not counted by itself), or all of it
         * (a huge folder stopped at the limit, or disks mounted inside left out) */
        const char *bl = p->count_want == 3 ? _("Stop") : p->count_want == 2 ? _("Count all") : _("Count");
        int in = sx_pt(a, 6), bw = btn ? sx_text_width(a, a->font, bl) + 2 * in : 0;
        if (btn)
            vroom -= bw + pad / 2;
        sx_text_fit(a, a->font, p->detail[i][1], vroom, fit, sizeof fit);
        sx_text(c, a->font, &t->fg, x + lw + pad, dy + i * lh, fit);
        if (btn && vroom > 0) {     /* the button at the row's right end: it stays put while the
                                     * count grows (Stop would run away from the mouse) */
            int bx = x + room - bw, by = dy + i * lh - sx_pt(a, 1.5);
            int bh = sx_font_height(a->font) + sx_pt(a, 3);
            XftColor fill;
            sx_color_mix(a, &t->bg, &t->accent, 22, &fill);
            sx_fill(c, &fill, bx, by, bw, bh);
            rect_line(c, &t->border, bx, by, bw, bh);
            sx_text(c, a->font, &t->fg, bx + in, by + sx_pt(a, 1.5), bl);
            p->count_btn[0] = bx, p->count_btn[1] = by, p->count_btn[2] = bw, p->count_btn[3] = bh;
        }
    }
    int bottom = dy - pad;
    int bw = room, bh = bottom - y;
    if (bh < sx_pt(a, 15))
        return;
    /* a folder: its gallery */
    if (p->is_dir) {
        if (p->n_tile && p->details)
            list_paint(p, c, x, y, bw - sx_pt(a, 7.5), bh);
        else if (p->n_tile)
            gallery_paint(p, c, x, y, bw - sx_pt(a, 7.5), bh);
        else if (!p->gallery_timer) {
            SxImage *fi = icon_for(a, NULL, "folder", sx_pt(a, 96));
            int is = sx_pt(a, 96) < bh ? sx_pt(a, 96) : bh;
            if (fi)
                sx_image_draw(c, fi, x + (bw - is) / 2, y + (bh - is) / 2, is, is);
        }
        return;
    }
    /* a picture we read ourselves: for this size (again when the pane got much bigger) */
    if (p->picture) {
        int box = bw > bh ? bw : bh;
        if (!p->img || box > p->img_box * 5 / 4) {
            if (p->img)
                sx_image_free(p->img);
            p->img = sx_pic_load(a, p->path, box);
            p->img_box = box;
            if (!p->img) {          /* unreadable: the icon and the details */
                p->picture = 0;
                p->icon = icon_for(a, NULL, "image-x-generic", sx_pt(a, 96));
            }
        }
    }
    if (p->img) {
        int iw = p->img->w * 2, ih = p->img->h * 2;   /* small ones: at most twice their size */
        if (iw > bw)
            ih = ih * bw / iw, iw = bw;
        if (ih > bh)
            iw = iw * bh / ih, ih = bh;
        sx_image_draw(c, p->img, x + (bw - iw) / 2, y + (bh - ih) / 2, iw, ih);
        return;
    }
    /* text, or an archive's list (its icon small above it) */
    if (p->text) {
        if (p->job == JOB_ARCHIVE || (p->icon && !p->picture)) {
            int is = sx_pt(a, 36);
            if (p->icon)
                sx_image_draw(c, p->icon, x, y, is, is);
            y += is + pad / 2;
            bh -= is + pad / 2;
        }
        if (bh > 0)
            box_show(p, x, y, bw, bh);
        return;
    }
    /* the type's icon, big */
    if (p->icon) {
        int is = sx_pt(a, 96) < bh ? sx_pt(a, 96) : bh;
        sx_image_draw(c, p->icon, x + (bw - is) / 2, y + (bh - is) / 2, is, is);
    }
}

static int gallery_at_clamped(Prev *p, int wx, int wy);

/* the wheel has stopped: what's in sight read again for its size (a stored thumbnail too small for that is
 * made once in the next size) */
static void zoom_read(SxApp *a, void *d)
{
    Prev *p = d;
    if (!p->is_dir || p->details || !p->cols)
        return;
    int size = tile_size(p), wait = 0;
    for (int i = 0; i < p->n_tile; i++) {
        Tile *t = &p->tile[i];
        t->icon = NULL;                 /* the icon cache's: asked for in the new size */
        if (t->img && t->img_box != p->pw) {
            sx_image_free(t->img);
            t->img = NULL;
        }
        if (t->state == T_READY && size > thumb_bucket(t->made)) {
            t->state = T_WAIT;
            wait = 1;
        }
    }
    if (wait || p->job == JOB_GALLERY) {
        job_stop(p);                    /* it makes them for the size before */
        gallery_restart(a, p);
    }
    sx_widget_redraw(&p->base);
}

static void zoom_done(SxApp *a, void *d)
{
    ((Prev *) d)->zoom_timer = 0;
    files_tile_save();
    zoom_read(a, d);
}

void preview_zoomed(SxWidget *w)
{
    Prev *p = (Prev *) w;
    if (p->is_dir && !p->details && p->cols) {
        p->cols = gallery_cols(w->win->app, p->gw, TILE);
        gallery_measure(w->win->app, p->gw, p->cols, &p->tw, &p->pw, &p->rows_h);
        zoom_read(w->win->app, p);
    }
    sx_widget_redraw(w);
}

/* Ctrl+wheel over the gallery: one more or one fewer across, with the pictures as they are */
static void zoom(Prev *p, int wx, int wy, int dir)
{
    SxApp *a = p->base.win->app;
    int was = SET.tile, was_zoomed = SET.tile_zoomed, cols = p->cols;
    int most = (int) ceil(sx_to_pt(a, ZOOM_MOST)), to, tw, pw, rh;
    if (dir < 0 && p->tw >= ZOOM_MOST)
        return;
    SET.tile_zoomed = 1;                /* the limits are Ctrl+wheel's from here */
    int want = cols + (dir < 0 ? -1 : 1);
    if (want < 1)
        want = 1;
    gallery_measure(a, p->gw, want, &tw, &pw, &rh);
    to = (int) sx_to_pt(a, tw);
    while (dir < 0 && to < most && gallery_cols(a, p->gw, to) >= cols)
        to++;
    while (dir > 0 && to > ZOOM_LEAST && gallery_cols(a, p->gw, to) <= cols)
        to--;
    to = to > most ? most : to < ZOOM_LEAST ? ZOOM_LEAST : to;
    int now = gallery_cols(a, p->gw, to);
    if (dir < 0 ? now >= cols : now <= cols) {  /* as far as it goes */
        SET.tile = was, SET.tile_zoomed = was_zoomed;
        return;
    }
    SET.tile = to;
    if (!p->zoom_timer || abs(wx - p->zoom_x) > 4 || abs(wy - p->zoom_y) > 4) {     /* the same one while it turns */
        p->zoom_i = gallery_at_clamped(p, wx, wy);
        p->zoom_x = wx, p->zoom_y = wy;
    }
    int row = p->zoom_i / cols, in = wy - p->gy + p->top - row * p->rows_h;
    in = in < 0 ? 0 : in > p->rows_h ? p->rows_h : in;
    gallery_measure(a, p->gw, now, &tw, &pw, &rh);
    p->top = p->zoom_i / now * rh + (int) ((long) in * rh / p->rows_h) - (wy - p->gy);
    p->cols = now, p->tw = tw, p->pw = pw, p->rows_h = rh;     /* the next notch may come before it's painted */
    if (p->top < 0)
        p->top = 0;
    if (p->zoom_timer)
        sx_after_cancel(a, p->zoom_timer);
    p->zoom_timer = sx_after(a, 300, zoom_done, p);
    sx_widget_redraw(&p->base);
}

static int scroll(SxWidget *w, int x, int y, int dir)
{
    Prev *p = (Prev *) w;
    if (!p->is_dir || !p->n_tile || !p->rows_h)
        return 0;
    if (!p->details && sx_pointer_mods(w->win) & ControlMask) {
        if (!p->sel_mode)               /* (not while a frame is drawn) */
            zoom(p, w->x + x, w->y + y, dir);
        return 1;
    }
    int was = p->top;
    p->top += p->details ? dir * p->rows_h * 3 : dir * p->rows_h / 2;   /* the list: three rows a notch */
    if (p->top < 0)
        p->top = 0;
    sx_widget_redraw(w);            /* paint keeps it inside the content */
    if (p->restart_timer)
        sx_after_cancel(w->win->app, p->restart_timer);
    p->restart_timer = sx_after(w->win->app, 120, gallery_restart, p);
    return p->top != was || dir > 0;
}

/* a tile's double click (or Enter), as in its column: a folder is gone to, a file opens in its
 * program (questions included); a single click already marks it in its column */
static void open_tile(Prev *p, int i)
{
    char full[PATH_MAX];
    struct stat st;
    if (!join(full, sizeof full, p->path, p->tile[i].name))
        return;
    if (!stat(full, &st) && S_ISDIR(st.st_mode))
        files_go(full);
    else
        files_open_path(full);
}

static void snapshot_marks(Prev *p)
{
    char **mv;
    int n = files_marked_names(p->path, &mv);
    if (n > 1)
        qsort(mv, (size_t) n, sizeof *mv, cmp_tile_str);
    for (int k = 0; k < p->n_tile; k++)
        p->tile[k].was = n > 0 && bsearch(&p->tile[k].name, mv, (size_t) n, sizeof *mv, cmp_tile_str) != NULL;
    for (int k = 0; k < n; k++)
        free(mv[k]);
    free(mv);
}

static void apply_was_marks(Prev *p)
{
    char **names = p->n_tile ? malloc(sizeof *names * (size_t) p->n_tile) : NULL;
    int n = 0;
    for (int k = 0; names && k < p->n_tile; k++)
        if (p->tile[k].was)
            names[n++] = p->tile[k].name;
    files_mark_set(p->path, names, n);
    free(names);
}

int preview_cancel_drag(SxWidget *w)
{
    Prev *p = (Prev *) w;
    if (!p->sel_mode)
        return 0;
    p->sel_mode = p->sel_active = 0;
    p->press_tile = -1;
    sx_drag_repeat_stop(w);
    apply_was_marks(p);
    sx_widget_redraw(w);
    return 1;
}

static int gallery_at_clamped(Prev *p, int wx, int wy)
{
    if (!p->cols || !p->rows_h || !p->n_tile)
        return -1;
    int gap = p->details ? 0 : sx_pt(p->base.win->app, 4.5);
    int cx = wx - p->gx;
    if (cx < 0)
        cx = 0;
    if (cx >= p->gw)
        cx = p->gw > 0 ? p->gw - 1 : 0;
    int cy = wy - p->gy + p->top;
    if (cy < 0)
        cy = 0;
    int col = p->details ? 0 : cx / (p->tw + gap > 0 ? p->tw + gap : 1);
    if (col >= p->cols)
        col = p->cols - 1;
    int r = cy / p->rows_h;
    int i = r * p->cols + col;
    if (i < 0)
        i = 0;
    if (i >= p->n_tile)
        i = p->n_tile - 1;
    return i;
}

static void press(SxWidget *w, int x, int y, int button)
{
    Prev *p = (Prev *) w;
    int ax = w->x + x, ay = w->y + y;
    if (button == 1 && p->count_btn[2] && p->count_n && ax >= p->count_btn[0] &&
        ax < p->count_btn[0] + p->count_btn[2] && ay >= p->count_btn[1] && ay < p->count_btn[1] + p->count_btn[3]) {
        if (p->count_want == 3 && p->count) {           /* Stop (random_guy): it ends, the result stays */
            p->count->stopped = 1;
            __atomic_store_n(&p->count->stop, 1, __ATOMIC_RELEASE);
            return;
        }
        count_start(p, p->count_paths, p->count_n, 0);     /* Count (all): everything, no limits */
        p->count_want = 3;                                  /* while it counts: Stop */
        add_detail(p, p->many ? _("Size") : _("In all"), _("… counting"));
        sx_widget_redraw(w);
        return;
    }
    if (button == 1 && x < sx_pt(w->win->app, 4.5)) {    /* its left edge: drag it; twice: as it was */
        struct timeval now;
        gettimeofday(&now, NULL);
        long ms = (now.tv_sec - p->edge_click.tv_sec) * 1000 + (now.tv_usec - p->edge_click.tv_usec) / 1000;
        p->edge_click = now;
        if (ms < 400) {
            files_preview_width(0);
            return;
        }
        p->sizing = 1;
        return;
    }
    if (!p->is_dir && button == 1 && p->img) {     /* a picture (a frame, a cover, a page): twice opens it */
        struct timeval now;
        gettimeofday(&now, NULL);
        long ms = (now.tv_sec - p->last_click.tv_sec) * 1000 + (now.tv_usec - p->last_click.tv_usec) / 1000;
        int twice = ms < 400 && p->last_tile == -2;
        p->last_click = now;
        p->last_tile = twice ? -1 : -2;
        if (twice)
            files_open_path(p->path);
        return;
    }
    if (!p->is_dir || (button != 1 && button != 3))
        return;
    int on_bar = bar_at(p, w->x + x, w->y + y);
    if (on_bar >= 0) {
        if (button == 1)
            bar_pick(p, on_bar);
        return;
    }
    if (button == 1 && list_header_click(p, w->x + x, w->y + y))
        return;
    int i = gallery_at(p, w->x + x, w->y + y);
    if (button == 3) {              /* the same menu as in the columns (main.c) */
        if (i >= 0) {
            p->sel = i;
            sx_widget_redraw(w);
        }
        files_gallery_menu(p->path, i >= 0 ? p->tile[i].name : NULL);
        return;
    }
    unsigned mods = 0;
    {
        Window r, ch;
        int rx, ry, wx, wy;
        XQueryPointer(w->win->app->dpy, w->win->win, &r, &ch, &rx, &ry, &wx, &wy, &mods);
    }
    if (files_choosing()) {         /* one is chosen there: no marks, no frame */
        mods = 0;
        if (i < 0) {
            p->sel = -1;
            files_gallery_pick(p->path, "");
            sx_widget_redraw(w);
            return;
        }
    }
    if (i < 0) {                    /* empty space inside gallery/Details: click clears, drag draws frame */
        int ax2 = w->x + x, ay2 = w->y + y;
        if (p->cols && p->rows_h && ax2 >= p->gx && ax2 < p->gx + p->gw && ay2 >= p->gy && ay2 < p->gy + p->gh) {
            snapshot_marks(p);
            p->sel_mode = 1;
            p->sel_active = 0;
            p->sel_add = (mods & ControlMask) != 0;
            p->press_tile = -1;
            p->press_x = x;
            p->press_y = y;
            p->sel_x0 = p->sel_x1 = ax2 - p->gx;
            p->sel_y0 = p->sel_y1 = ay2 - p->gy + p->top;
            sx_window_focus(w->win, w);
        }
        return;
    }
    if (mods & ShiftMask) {         /* Shift+click acts on release; Shift+drag marks range from pressed tile */
        snapshot_marks(p);
        p->sel_mode = 2;
        p->sel_active = 0;
        p->sel_add = (mods & ControlMask) != 0;
        p->press_tile = i;
        p->press_x = x;
        p->press_y = y;
        sx_window_focus(w->win, w);
        return;
    }
    if (mods & ControlMask) {       /* Ctrl+click: toggle this one; previous joins the first time */
        char **v;
        int n = files_marked_names(p->path, &v);
        for (int k = 0; k < n; k++)
            free(v[k]);
        free(v);
        if (!n && p->sel >= 0 && p->sel != i)
            files_mark_name(p->path, p->tile[p->sel].name, 1);
        files_mark_name(p->path, p->tile[i].name, -1);
        p->sel = i;
        p->last_tile = -1;
        sx_widget_redraw(w);
        return;
    }
    p->press_tile = i, p->press_x = x, p->press_y = y, p->dragged = 0;
    sx_window_focus(w->win, w);         /* the keys come here now: arrows, Enter, Delete … */
    char **mv;                          /* on a marked one: they stay (a drag of all of them may start) */
    int nmk = files_marked_names(p->path, &mv), on_marked = 0;
    for (int k = 0; k < nmk; k++) {
        on_marked |= !strcmp(mv[k], p->tile[i].name);
        free(mv[k]);
    }
    free(mv);
    if (!on_marked)
        files_clear_marks_in(p->path);  /* a plain click: just this one */
    files_gallery_pick(p->path, p->tile[i].name);
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (now.tv_sec - p->last_click.tv_sec) * 1000 + (now.tv_usec - p->last_click.tv_usec) / 1000;
    int twice = ms < 400 && i == p->last_tile;
    p->last_click = now;
    p->last_tile = twice ? -1 : i;
    p->sel = i;
    sx_widget_redraw(w);
    if (twice)
        open_tile(p, i);
}

/* the tiles a drag or a key acts on: the marked ones if this is among them, else this one */
static int tile_paths(Prev *p, int i, char ***out)
{
    char **mv;
    int n = files_marked_names(p->path, &mv), on = 0;
    for (int k = 0; k < n; k++)
        on |= !strcmp(mv[k], p->tile[i].name);
    if (!on) {
        for (int k = 0; k < n; k++)
            free(mv[k]);
        free(mv);
        mv = malloc(sizeof *mv);
        mv[0] = strdup(p->tile[i].name);
        n = 1;
    }
    int kept = 0;
    for (int k = 0; k < n; k++) {       /* names into full paths; one too long to be a path stays out */
        char full[PATH_MAX];
        int ok = join(full, sizeof full, p->path, mv[k]);
        free(mv[k]);
        if (ok)
            mv[kept++] = strdup(full);
    }
    n = kept;
    *out = mv;
    return n;
}

/* tiles dragged out: to another folder, another program (as from the columns) */
static void drag(SxWidget *w, int x, int y)
{
    Prev *p = (Prev *) w;
    if (p->sizing) {                    /* the preview as wide as from here to the window's right */
        files_preview_width(files_window_width() - (w->x + x));
        return;
    }
    if (p->is_dir && p->sel_mode && p->n_tile > 0 && p->cols > 0 && p->rows_h > 0) {
        if (!p->sel_active) {
            if (abs(x - p->press_x) + abs(y - p->press_y) < sx_pt(w->win->app, 6))
                return;
            p->sel_active = 1;
            sx_drag_repeat(w, p->gy - w->y, p->gy + p->gh - w->y);
        }
        int ax = w->x + x, ay = w->y + y;
        int gap = p->details ? 0 : sx_pt(w->win->app, 4.5);
        int rows = (p->n_tile + p->cols - 1) / p->cols;
        int content = rows * p->rows_h - gap;
        int max_top = content > p->gh ? content - p->gh : 0;
        if (ay < p->gy && p->top > 0) {
            int step = sx_pt(w->win->app, 12) + (p->gy - ay) / 2;
            p->top = p->top > step ? p->top - step : 0;
        } else if (ay >= p->gy + p->gh && p->top < max_top) {
            int step = sx_pt(w->win->app, 12) + (ay - (p->gy + p->gh)) / 2;
            p->top = p->top + step < max_top ? p->top + step : max_top;
        }
        int cx = ax, cy = ay;
        if (cx < p->gx)
            cx = p->gx;
        if (p->gw > 0 && cx >= p->gx + p->gw)
            cx = p->gx + p->gw - 1;
        if (cy < p->gy)
            cy = p->gy;
        if (p->gh > 0 && cy >= p->gy + p->gh)
            cy = p->gy + p->gh - 1;
        char **names = malloc(sizeof *names * (size_t) p->n_tile);
        int n = 0;
        if (p->sel_mode == 1) {
            p->sel_x1 = cx - p->gx;
            p->sel_y1 = cy - p->gy + p->top;
            int x0 = p->sel_x0 < p->sel_x1 ? p->sel_x0 : p->sel_x1;
            int x1 = p->sel_x0 > p->sel_x1 ? p->sel_x0 : p->sel_x1;
            int y0 = p->sel_y0 < p->sel_y1 ? p->sel_y0 : p->sel_y1;
            int y1 = p->sel_y0 > p->sel_y1 ? p->sel_y0 : p->sel_y1;
            for (int k = 0; names && k < p->n_tile; k++) {
                int r = k / p->cols, col = k % p->cols;
                int tx0 = p->details ? 0 : col * (p->tw + gap);
                int tx1 = p->details ? p->gw : tx0 + p->tw;
                int ty0 = r * p->rows_h;
                int ty1 = ty0 + p->rows_h - gap;
                int in = tx1 > x0 && tx0 < x1 && ty1 > y0 && ty0 < y1;
                if (in || (p->sel_add && p->tile[k].was))
                    names[n++] = p->tile[k].name;
            }
        } else {
            int cur = gallery_at_clamped(p, cx, cy);
            int pt = p->press_tile >= 0 && p->press_tile < p->n_tile ? p->press_tile : cur;
            int a = pt < cur ? pt : cur, b = pt < cur ? cur : pt;
            for (int k = 0; names && k < p->n_tile; k++) {
                int in = k >= a && k <= b;
                if (in || (p->sel_add && p->tile[k].was))
                    names[n++] = p->tile[k].name;
            }
        }
        if (names) {
            files_mark_set(p->path, names, n);
            free(names);
        }
        sx_widget_redraw(w);
        return;
    }
    if (!p->is_dir || p->press_tile < 0 || p->press_tile >= p->n_tile || p->dragged)
        return;
    if (abs(x - p->press_x) + abs(y - p->press_y) < sx_pt(w->win->app, 6))
        return;
    p->dragged = 1;
    char **v;
    int n = tile_paths(p, p->press_tile, &v);
    sx_drag_files(w->win, v, n);
    for (int k = 0; k < n; k++)
        free(v[k]);
    free(v);
    p->press_tile = -1;
}

static void release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    Prev *p = (Prev *) w;
    sx_drag_repeat_stop(w);
    if (p->sel_mode) {
        int mode = p->sel_mode, active = p->sel_active, add = p->sel_add, pt = p->press_tile;
        p->sel_mode = p->sel_active = 0;
        p->press_tile = -1;
        if (!active) {
            if (mode == 1) {
                if (!add) {
                    files_clear_marks_in(p->path);
                    p->sel = -1;
                }
            } else if (mode == 2 && inside && pt >= 0 && pt < p->n_tile) {
                int from = p->sel >= 0 ? p->sel : pt;
                int a = from < pt ? from : pt, b = from < pt ? pt : from;
                char **names = malloc(sizeof *names * (size_t) p->n_tile);
                int n = 0;
                for (int k = 0; names && k < p->n_tile; k++)
                    if (p->tile[k].was || (k >= a && k <= b))
                        names[n++] = p->tile[k].name;
                if (names) {
                    files_mark_set(p->path, names, n);
                    free(names);
                }
                p->sel = pt;
                p->last_tile = -1;
            }
        }
        sx_widget_redraw(w);
        return;
    }
    p->press_tile = -1;
    p->sizing = 0;
}

/* the gallery's tile in view (after the keys moved to it) */
static void tile_in_view(Prev *p)
{
    if (p->sel < 0 || !p->cols || !p->rows_h)
        return;
    int r = p->sel / p->cols, y = r * p->rows_h;
    if (y < p->top)
        p->top = y;
    else if (y + p->rows_h > p->top + p->gh)
        p->top = y + p->rows_h - p->gh;
    if (p->top < 0)
        p->top = 0;
}

/* the keys in the gallery (it has them after a click): arrows move, Enter shows it in its column,
 * Ctrl+A marks them all; Delete, F2, Ctrl+C/X, Menu, Alt+Enter … act as in the columns */
static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text;
    Prev *p = (Prev *) w;
    if (!p->is_dir || !p->n_tile)
        return 0;
    int i = p->sel < 0 ? 0 : p->sel, to = -1;
    switch (ks) {
    case XK_Left: to = i - 1; break;
    case XK_Right: to = i + 1; break;
    case XK_Up: to = i - (p->cols ? p->cols : 1); break;
    case XK_Down: to = i + (p->cols ? p->cols : 1); break;
    case XK_Home: to = 0; break;
    case XK_End: to = p->n_tile - 1; break;
    case XK_Escape:                     /* cancel drag-select, else back to the columns */
        if (preview_cancel_drag(w))
            return 1;
        files_clear_marks_in(p->path);
        p->sel = -1;
        sx_widget_redraw(w);
        return 0;
    }
    if (to >= 0 || ks == XK_Left || ks == XK_Up) {
        to = to < 0 ? 0 : to >= p->n_tile ? p->n_tile - 1 : to;
        if ((state & ShiftMask) && !files_choosing()) {     /* a range, from where it was */
            int a = i < to ? i : to, b = i < to ? to : i;
            for (int k = a; k <= b; k++)
                files_mark_name(p->path, p->tile[k].name, 1);
        } else {
            files_clear_marks_in(p->path);
        }
        p->sel = to;
        tile_in_view(p);
        files_gallery_pick(p->path, p->tile[to].name);
        sx_widget_redraw(w);
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_a || ks == XK_A)) {
        for (int k = 0; k < p->n_tile && !files_choosing(); k++)
            files_mark_name(p->path, p->tile[k].name, 1);
        sx_widget_redraw(w);
        return 1;
    }
    if ((ks == XK_Return || ks == XK_KP_Enter) && !(state & Mod1Mask) && p->sel >= 0) {
        open_tile(p, p->sel);
        return 1;
    }
    if (p->sel >= 0 && p->sel < p->n_tile) {
        int r = files_gallery_key(p->path, p->tile[p->sel].name, ks, state);
        sx_widget_redraw(w);
        return r;
    }
    return 0;
}

/* the folder shown again, read anew (its order or view changed) */
/* the folder shown got another order: only its gallery or list again; the title, the details and
 * the size count stay as they are (a header click or Sort no longer reloads the whole pane, as
 * millerX 0.9.6). 0: nothing of a folder's shown, the caller shows it all */
int preview_resort(SxWidget *w)
{
    Prev *p = (Prev *) w;
    if (!p->has || !p->is_dir)
        return 0;
    SxApp *a = w->win->app;
    job_stop(p);                        /* the thumbnails being made: for the old order */
    if (p->gallery_timer)
        sx_after_cancel(a, p->gallery_timer);
    if (p->restart_timer)
        sx_after_cancel(a, p->restart_timer);
    p->gallery_timer = p->restart_timer = 0;
    p->sel_mode = p->sel_active = 0;
    p->press_tile = -1;
    sx_drag_repeat_stop(&p->base);
    char keep[NAME_MAX + 1];
    keep_note(p, keep, sizeof keep);
    gallery_clear(p);
    snprintf(p->keep, sizeof p->keep, "%s", keep);
    p->top = 0;
    gallery_start(a, p);
    return 1;
}

void preview_redo(SxWidget *w)
{
    Prev *p = (Prev *) w;
    if (!p->has)
        return;
    char path[PATH_MAX];
    snprintf(path, sizeof path, "%s", p->path);
    p->has = 0;                         /* not "the same, unchanged" */
    preview_show(w, path);
}

static void destroy(SxWidget *w)
{
    if (((Prev *) w)->zoom_timer)       /* closed right after Ctrl+wheel: kept all the same */
        files_tile_save();
    clear((Prev *) w);
    sx_pic_tmp_done();
}

static const SxClass PREVIEW = { .name = "preview", .paint = paint, .press = press, .scroll = scroll,
                                 .drag = drag, .release = release, .key = key, .destroy = destroy };

SxWidget *preview_new(SxWindow *win)
{
    Prev *p = calloc(1, sizeof *p);
    p->base.cls = &PREVIEW;
    p->base.visible = 1;
    p->fd = -1;
    p->sel = -1;
    p->last_tile = -1;
    p->press_tile = -1;
    p->base.focusable = 1;              /* the gallery takes the keys after a click */
    sx_pic_tmp_init();
    mono_open(p, win->app);
    sx_window_add(win, &p->base);
    p->box = sx_textbox_new(win, "", 1);   /* after the pane: drawn over it, gets the mouse first */
    sx_textbox_readonly(p->box, 1);
    sx_textbox_font(p->box, p->mono);
    sx_widget_show(p->box, 0);
    return &p->base;
}

/* the pane over the columns again (a new column came), its text box over the pane */
void preview_raise(SxWidget *w)
{
    sx_widget_raise(w);
    sx_widget_raise(((Prev *) w)->box);
}

/* several items picked: how many, of which kind, how big together (millerX) */
void preview_many(SxWidget *w, char *const *paths, int n)
{
    Prev *p = (Prev *) w;
    clear(p);
    p->has = 1;
    p->many = n;
    snprintf(p->path, sizeof p->path, _("%d items selected"), n);
    p->ino = 0;
    int files = 0, dirs = 0;
    for (int i = 0; i < n; i++) {
        struct stat st;
        if (stat(paths[i], &st) == 0 && S_ISDIR(st.st_mode))
            dirs++;
        else
            files++;
    }
    char v[120];
    char fs[60], ds[60];               /* each its own plural (ngettext): "3 Dateien, 1 Ordner" */
    snprintf(fs, sizeof fs, ngettext("%d file", "%d files", (unsigned long) files), files);
    snprintf(ds, sizeof ds, ngettext("%d folder", "%d folders", (unsigned long) dirs), dirs);
    /* TRANSLATORS: "3 files, 2 folders": the two counts, each already in its plural */
    snprintf(v, sizeof v, _("%s, %s"), fs, ds);
    add_detail(p, _("Selected"), v);
    int far = n > 0 && !counts_itself(paths[0]);
    count_remember(p, paths, n);
    add_detail(p, _("Size"), far ? "" : _("… counting"));
    p->count_want = far;
    p->icon = icon_for(w->win->app, NULL, "edit-select-all", sx_pt(w->win->app, 96));
    if (!p->icon)
        p->icon = icon_for(w->win->app, NULL, "folder", sx_pt(w->win->app, 96));
    if (!far)
        count_start(p, paths, n, 1);
    sx_widget_redraw(w);
}

/* what it shows: this folder (its gallery or list)? how many picked ones (0: not several)? */
int preview_is_folder(SxWidget *w, const char *path)
{
    Prev *p = (Prev *) w;
    return p->has && p->is_dir && !p->many && !strcmp(p->path, path);
}

/* the one selected in the gallery or list, for the program that asked (--choose) */
int preview_tile(SxWidget *w, char *out, size_t n)
{
    Prev *p = (Prev *) w;
    struct stat st;
    const char *name = p->sel >= 0 && p->sel < p->n_tile ? p->tile[p->sel].name : p->keep;
    if (!p->has || !p->is_dir || p->many || !*name)
        return 0;
    return sx_fitsn(out, n, "%s%s%s", p->path, strcmp(p->path, "/") ? "/" : "", name) &&
           lstat(out, &st) == 0;
}

void preview_tile_clear(SxWidget *w)
{
    Prev *p = (Prev *) w;
    p->sel = -1;
    *p->keep = 0;
    sx_widget_redraw(w);
}

int preview_how_many(SxWidget *w)
{
    return ((Prev *) w)->many;
}

void preview_detail(SxWidget *w, const char *label, const char *value)
{
    add_detail((Prev *) w, label, value);
    sx_widget_redraw(w);
}
