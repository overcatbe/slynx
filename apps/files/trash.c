/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX's trash: everything in the freedesktop trashes (the home's, and every disk's own
 * .Trash-UID / .Trash/UID at its top), so what Thunar and millerX put there shows too. Shown in a
 * window of its own (millersx --trash, as millerX does it: close it and you are where you were),
 * its order chosen along the top (name, deleted, original place, size): what's in a trashed folder opens to the right like
 * any folder, the preview shows a trashed file; Put back, Delete permanently, Empty trash on the
 * right click (and Delete), several at once.
 *
 *   trash_list     what's in the trashes, sorted (newest, oldest, name, size)
 *   trash_put_back where each came from (its folder made again if it's gone; something new in its
 *                  place is asked about, each: Keep both, or Replace, which moves that one to the
 *                  trash)
 *   trash_delete   for good, after asking          trash_empty   all of it, after asking */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <mntent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* where an item says it came from, when it can be believed: no . or .. folder in it, and in a
 * disk's trash on that disk (relative to its top, or absolute under it); in the home's, absolute.
 * A .trashinfo on a stick could say anything (~/.config/autostart/…, ../../), and Put back would
 * write it there (security review) */
static int from_ok(const char *p, const char *top)
{
    for (const char *s = p; *s;) {
        while (*s == '/')
            s++;
        const char *e = strchr(s, '/');
        size_t n = e ? (size_t) (e - s) : strlen(s);
        if ((n == 1 && s[0] == '.') || (n == 2 && s[0] == '.' && s[1] == '.'))
            return 0;
        s += n;
    }
    if (!*p || strpbrk(p, "\n\r"))
        return 0;
    if (!*top)
        return p[0] == '/';
    if (p[0] != '/' || !strcmp(top, "/"))
        return 1;
    size_t tl = strlen(top);
    return !strncmp(p, top, tl) && p[tl] == '/';
}

/* one trash folder; top: the disk's top its Path= lines are relative to ("" for the home's) */
static void read_trash(const char *trash, const char *top, TrashItem **items, int *n, int *cap)
{
    if (!sx_trash_dir_ok(trash, *top != 0))
        return;                         /* a link, or someone else's: not ours to show or put back */
    char info[PATH_MAX + 8];
    snprintf(info, sizeof info, "%s/info", trash);
    DIR *d = opendir(info);
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l <= 10 || strcmp(e->d_name + l - 10, ".trashinfo"))
            continue;
        char ip[PATH_MAX * 2], fp[PATH_MAX * 2];
        snprintf(ip, sizeof ip, "%s/%s", info, e->d_name);
        snprintf(fp, sizeof fp, "%s/files/%.*s", trash, (int) (l - 10), e->d_name);
        struct stat st;
        if (lstat(fp, &st) != 0)
            continue;                   /* an info file without its item: nothing to show */
        FILE *f = fopen(ip, "r");
        if (!f)
            continue;
        if (*n == *cap) {
            *cap = *cap ? *cap * 2 : 64;
            *items = realloc(*items, sizeof **items * (size_t) *cap);
        }
        TrashItem *it = &(*items)[*n];
        memset(it, 0, sizeof *it);
        snprintf(it->trash, sizeof it->trash, "%s", trash);
        snprintf(it->name, sizeof it->name, "%.*s", (int) (l - 10), e->d_name);
        char line[PATH_MAX * 3], p[PATH_MAX];
        while (fgets(line, sizeof line, f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "Path=", 5)) {
                sx_pct_decode(line + 5, p, sizeof p);
                if (!from_ok(p, top))
                    continue;           /* not believed: no place to put it back */
                if (p[0] == '/' || !*top)
                    snprintf(it->from, sizeof it->from, "%s", p);
                else
                    snprintf(it->from, sizeof it->from, "%.2000s/%.2000s", strcmp(top, "/") ? top : "", p);
            } else if (!strncmp(line, "DeletionDate=", 13)) {
                snprintf(it->when, sizeof it->when, "%.*s", (int) sizeof it->when - 1, line + 13);   /* a date, shown */
            }
        }
        fclose(f);
        if (*it->from)
            (*n)++;
    }
    closedir(d);
}

static int newest_first(const void *a, const void *b)
{
    return strcmp(((const TrashItem *) b)->when, ((const TrashItem *) a)->when);
}

/* every trash there is: the home's, then each disk's */
static int read_all(TrashItem **items)
{
    int n = 0, cap = 0;
    *items = NULL;
    char home[PATH_MAX];
    const char *x = getenv("XDG_DATA_HOME");
    if (x && *x)
        snprintf(home, sizeof home, "%s/Trash", x);
    else
        snprintf(home, sizeof home, "%s/.local/share/Trash", getenv("HOME") ? getenv("HOME") : "");
    read_trash(home, "", items, &n, &cap);
    FILE *m = setmntent("/proc/self/mounts", "r");
    struct mntent *e;
    unsigned uid = (unsigned) getuid();
    while (m && (e = getmntent(m))) {
        if (strncmp(e->mnt_dir, "/proc", 5) == 0 || strncmp(e->mnt_dir, "/sys", 4) == 0 ||
            strncmp(e->mnt_dir, "/dev", 4) == 0 || strncmp(e->mnt_dir, "/run", 4) == 0)
            continue;
        char t[PATH_MAX];
        const char *top = strcmp(e->mnt_dir, "/") ? e->mnt_dir : "";
        snprintf(t, sizeof t, "%s/.Trash-%u", top, uid);
        read_trash(t, e->mnt_dir, items, &n, &cap);
        /* the shared one: .Trash must be sticky and no link (the spec), UID in it ours (read_trash) */
        struct stat sh;
        snprintf(t, sizeof t, "%s/.Trash", top);
        if (lstat(t, &sh) == 0 && S_ISDIR(sh.st_mode) && (sh.st_mode & S_ISVTX)) {
            snprintf(t, sizeof t, "%s/.Trash/%u", top, uid);
            read_trash(t, e->mnt_dir, items, &n, &cap);
        }
    }
    if (m)
        endmntent(m);
    if (n > 1)
        qsort(*items, (size_t) n, sizeof **items, newest_first);
    return n;
}


static int by_name(const void *a, const void *b)
{
    const TrashItem *x = a, *y = b;
    const char *bx = strrchr(x->from, '/'), *by = strrchr(y->from, '/');
    return nat_cmp(bx ? bx + 1 : x->from, by ? by + 1 : y->from);
}

static int oldest_first(const void *a, const void *b)
{
    return -newest_first(a, b);
}

static int by_size(const void *a, const void *b)
{
    const TrashItem *x = a, *y = b;
    return x->size < y->size ? 1 : x->size > y->size ? -1 : 0;     /* the biggest first */
}

/* by where it was: its folder, then its name */
static int by_place(const void *a, const void *b)
{
    const TrashItem *x = a, *y = b;
    return nat_cmp(x->from, y->from);
}

int trash_list(TrashItem **out, int sort)
{
    int n = read_all(out);
    for (int i = 0; i < n; i++) {
        char file[PATH_MAX * 2];
        snprintf(file, sizeof file, "%s/files/%s", (*out)[i].trash, (*out)[i].name);
        struct stat st;
        (*out)[i].size = lstat(file, &st) == 0 ? st.st_size : 0;
    }
    if (sort == TRASH_OLDEST)
        qsort(*out, (size_t) n, sizeof **out, oldest_first);
    else if (sort == TRASH_NAME)
        qsort(*out, (size_t) n, sizeof **out, by_name);
    else if (sort == TRASH_SIZE)
        qsort(*out, (size_t) n, sizeof **out, by_size);
    else if (sort == TRASH_PLACE)
        qsort(*out, (size_t) n, sizeof **out, by_place);
    return n;                           /* read_all: newest first */
}

int trash_count(void)
{
    TrashItem *it;
    int n = read_all(&it);
    free(it);
    return n;
}

void trash_paths(const TrashItem *it, char *file, size_t fn, char *info, size_t in)
{
    snprintf(file, fn, "%s/files/%s", it->trash, it->name);
    snprintf(info, in, "%s/info/%s.trashinfo", it->trash, it->name);
}

/* ---- put back ---- */
static int put_back_to(const TrashItem *it, const char *to)
{
    char file[PATH_MAX * 2], info[PATH_MAX * 2], m[PATH_MAX + 100];
    trash_paths(it, file, sizeof file, info, sizeof info);
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", to);
    char *s = strrchr(dir, '/');
    if (s && s != dir) {
        *s = 0;
        ops_mkdirs(dir);                /* its folder, made again if it went */
    }
    if (renameat2(AT_FDCWD, file, AT_FDCWD, to, RENAME_NOREPLACE) != 0 &&
        (errno != EINVAL || rename(file, to) != 0)) {
        snprintf(m, sizeof m, _("Couldn't put it back: %s."), strerror(errno));
        files_message(m);
        return 0;
    }
    unlink(info);
    return 1;
}

typedef struct {
    TrashItem *it;
    int n, at, back;
} Back;

static void next_back(Back *b);

static void exists_answer(int button, const char *text, void *data)
{
    (void) text;
    Back *b = data;
    TrashItem *it = &b->it[b->at];
    if (button < 0) {                   /* Escape: the rest stays in the trash */
        b->at = b->n;
    } else if (button == 1) {           /* Keep both: "name (2).ext" */
        char dir[PATH_MAX], to[PATH_MAX * 2];
        snprintf(dir, sizeof dir, "%s", it->from);
        char *s = strrchr(dir, '/');
        const char *name = s ? s + 1 : dir;
        char nm[NAME_MAX + 1];
        snprintf(nm, sizeof nm, "%.255s", name);
        if (s)
            *s = 0;
        const char *dot = strrchr(nm, '.');
        if (!dot || dot == nm)
            dot = nm + strlen(nm);
        for (int k = 2; k < 10000; k++) {
            snprintf(to, sizeof to, "%s/%.*s (%d)%s", dir, (int) (dot - nm), nm, k, dot);
            if (access(to, F_OK) != 0)
                break;
        }
        b->back += put_back_to(it, to);
        b->at++;
    } else if (button == 2) {           /* Replace: the one there goes to the trash */
        if (ops_to_trash(it->from) != 0)
            files_message(_("Couldn't move the one that's there to the trash."));
        else
            b->back += put_back_to(it, it->from);
        b->at++;
    } else {                            /* Skip */
        b->at++;
    }
    next_back(b);
}

static void next_back(Back *b)
{
    for (; b->at < b->n; b->at++) {
        TrashItem *it = &b->it[b->at];
        struct stat st;
        if (lstat(it->from, &st) == 0) {   /* something in its place: asked */
            char q[PATH_MAX + 200];
            snprintf(q, sizeof q, _("There's something called \u201c%s\u201d in its place already. Keep both, or "
                     "replace it (the one there goes to the trash)?"),
                     strrchr(it->from, '/') ? strrchr(it->from, '/') + 1 : it->from);
            static const char *const B[] = { N_("Skip"), N_("Keep both"), N_("Replace") };
            ops_ask(_("Put back"), q, NULL, 0, B, 3, exists_answer, b);
            return;
        }
        b->back += put_back_to(it, it->from);
    }
    char m[120];
    snprintf(m, sizeof m, b->back == 1 ? _("Put back where it was.") : _("%d put back where they were."), b->back);
    if (b->back)
        files_message(m);
    files_reload_all();
    files_trash_changed();
    free(b->it);
    free(b);
}

void trash_put_back(const TrashItem *its, int n)
{
    if (n <= 0)
        return;
    Back *b = calloc(1, sizeof *b);
    b->it = malloc(sizeof *b->it * (size_t) n);
    memcpy(b->it, its, sizeof *its * (size_t) n);
    b->n = n;
    next_back(b);
}

/* ---- delete, empty ---- */
typedef struct {
    char **paths;
    int n, items;
} Del;

static void delete_answer(int button, const char *text, void *data)
{
    (void) text;
    Del *d = data;
    if (button == 1)
        ops_delete_paths(d->items == 1 ? _("Deleting 1 item") : _("Deleting from the trash"), d->paths, d->n);
    for (int i = 0; i < d->n; i++)
        free(d->paths[i]);
    free(d->paths);
    free(d);
}

static Del *del_of(const TrashItem *its, int n)
{
    Del *d = calloc(1, sizeof *d);
    d->paths = calloc((size_t) n * 2 + 1, sizeof *d->paths);
    d->items = n;
    for (int i = 0; i < n; i++) {
        char file[PATH_MAX * 2], info[PATH_MAX * 2];
        trash_paths(&its[i], file, sizeof file, info, sizeof info);
        d->paths[d->n++] = strdup(file);
        d->paths[d->n++] = strdup(info);
    }
    return d;
}

void trash_delete(const TrashItem *its, int n)
{
    if (n <= 0)
        return;
    char q[PATH_MAX + 100];
    if (n == 1)
        snprintf(q, sizeof q, _("Delete \u201c%s\u201d for good? It can't be put back then."),
                 strrchr(its[0].from, '/') ? strrchr(its[0].from, '/') + 1 : its[0].from);
    else
        snprintf(q, sizeof q, _("Delete these %d for good? They can't be put back then."), n);
    static const char *const B[] = { N_("Cancel"), N_("Delete") };
    ops_ask_danger(_("Delete permanently"), q, B, 2, delete_answer, del_of(its, n));
}

void trash_empty(void)
{
    TrashItem *its;
    int n = read_all(&its);
    if (!n) {
        files_message(_("The trash is empty."));
        free(its);
        return;
    }
    char q[200];
    snprintf(q, sizeof q, ngettext("Delete all %d item in the trash for good?", "Delete all %d items in the trash for good?",
                               (unsigned long) n), n);
    static const char *const B[] = { N_("Cancel"), N_("Empty trash") };
    ops_ask_danger(_("Empty trash"), q, B, 2, delete_answer, del_of(its, n));
    free(its);
}

void trash_refresh(void)
{
    files_trash_changed();
}

/* Places → Trash: a window of its own (millerX's way: close it and you are where you were) */
void trash_open(SxApp *app)
{
    (void) app;
    files_trash_window();
}

/* the home's trash folder (for watching it) */
void trash_home(char *out, size_t n)
{
    const char *x = getenv("XDG_DATA_HOME");
    if (x && *x)
        snprintf(out, n, "%s/Trash", x);
    else
        snprintf(out, n, "%s/.local/share/Trash", getenv("HOME") ? getenv("HOME") : "");
}
