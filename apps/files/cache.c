/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Keeping ~/.cache/thumbnails (shared with millerX, Thunar and every file dialog) from growing
 * forever, as millerX does it (its thumbcache.c, without GLib): thumbnails of files that are gone
 * (not of ones on an unplugged drive), ones unused for too long, then the least used ones above a
 * size. Only .png files directly inside the cache's size folders (and fail/<program>/) are ever
 * touched; our own half-written ones left by a crash go after an hour.
 *
 * At start, at most once a day, in a thread of its own, quietly. The settings: ~/.config/slynx/miller
 * cache-max-mb (1024), cache-max-days (180), cache-clean (on); slynxsys → Programs → millerSX. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <dirent.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

typedef struct {
    char *path;
    uint64_t size;
    time_t used;                    /* last access or change, whichever is later */
} Thumb;

typedef struct {
    Thumb *t;
    size_t n, cap;
    uint64_t total;
} List;

static void add(List *l, const char *path, uint64_t size, time_t used)
{
    if (l->n == l->cap) {
        size_t cap = l->cap ? l->cap * 2 : 1024;
        Thumb *t = realloc(l->t, cap * sizeof *t);
        if (!t)
            return;
        l->t = t, l->cap = cap;
    }
    l->t[l->n++] = (Thumb) { strdup(path), size, used };
    l->total += size;
}

static void list_dir(List *l, const char *dir, time_t now)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    while (d && (e = readdir(d))) {
        char p[PATH_MAX];
        if (snprintf(p, sizeof p, "%s/%s", dir, e->d_name) >= (int) sizeof p)
            continue;
        struct stat st;
        if (lstat(p, &st) || !S_ISREG(st.st_mode))
            continue;
        if (!strncmp(e->d_name, ".millersx-", 13)) {      /* ours, half written (thumb.c) */
            if (now - st.st_mtime > 3600)
                unlink(p);
            continue;
        }
        size_t n = strlen(e->d_name);
        if (n < 5 || strcmp(e->d_name + n - 4, ".png"))
            continue;
        add(l, p, (uint64_t) st.st_size, st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime);
    }
    if (d)
        closedir(d);
}

static void cache_root(char *out, size_t n)
{
    const char *c = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (c && *c)
        snprintf(out, n, "%s/thumbnails", c);
    else
        snprintf(out, n, "%s/.cache/thumbnails", h ? h : "/tmp");
}

static void list_all(List *l)
{
    static const char *const DIRS[] = { "normal", "large", "x-large", "xx-large" };
    char root[PATH_MAX - 64], p[PATH_MAX];
    cache_root(root, sizeof root);
    time_t now = time(NULL);
    for (int i = 0; i < 4; i++) {
        snprintf(p, sizeof p, "%s/%s", root, DIRS[i]);
        list_dir(l, p, now);
    }
    snprintf(p, sizeof p, "%s/fail", root);
    DIR *d = opendir(p);
    struct dirent *e;
    while (d && (e = readdir(d)))
        if (e->d_name[0] != '.') {
            char q[PATH_MAX];
            if (snprintf(q, sizeof q, "%s/%s", p, e->d_name) < (int) sizeof q)
                list_dir(l, q, now);
        }
    if (d)
        closedir(d);
}

/* the Thumb::URI text chunk, read without decoding the picture; malloc'd, NULL if none */
static char *png_uri(const char *png)
{
    FILE *fh = fopen(png, "rb");
    if (!fh)
        return NULL;
    char *uri = NULL;
    unsigned char sig[8], hd[8];
    if (fread(sig, 1, 8, fh) == 8 && !memcmp(sig, "\x89PNG\r\n\x1a\n", 8)) {
        while (!uri && fread(hd, 1, 8, fh) == 8) {
            uint32_t len = (uint32_t) hd[0] << 24 | (uint32_t) hd[1] << 16 | (uint32_t) hd[2] << 8 | hd[3];
            if (!memcmp(hd + 4, "IDAT", 4) || !memcmp(hd + 4, "IEND", 4) || len > (1u << 24))
                break;
            if (!memcmp(hd + 4, "tEXt", 4) && len < 65536) {
                char *buf = malloc(len + 1);
                if (!buf || fread(buf, 1, len, fh) != len) {
                    free(buf);
                    break;
                }
                buf[len] = 0;
                size_t kl = strlen(buf);
                if (kl < len && !strcmp(buf, "Thumb::URI"))
                    uri = strdup(buf + kl + 1);
                free(buf);
                if (fseek(fh, 4, SEEK_CUR))
                    break;
            } else if (fseek(fh, (long) len + 4, SEEK_CUR)) {
                break;
            }
        }
    }
    fclose(fh);
    return uri;
}

/* the original is gone for good: missing, and not just on an unplugged drive */
static int original_gone(const char *png)
{
    char *uri = png_uri(png), path[PATH_MAX];
    int gone = 0;
    if (uri && sx_uri_path(uri, path, sizeof path) && access(path, F_OK) != 0) {
        int removable = !strncmp(path, "/media/", 7) || !strncmp(path, "/mnt/", 5) || !strncmp(path, "/run/media/", 11);
        char parent[PATH_MAX];
        snprintf(parent, sizeof parent, "%s", path);
        char *sl = strrchr(parent, '/');
        if (sl)
            *sl = 0;
        struct stat st;
        gone = !removable || (stat(*parent ? parent : "/", &st) == 0 && S_ISDIR(st.st_mode));   /* drive there, file not */
    }
    free(uri);
    return gone;
}

static int by_used(const void *a, const void *b)
{
    const Thumb *x = a, *y = b;
    return x->used < y->used ? -1 : x->used > y->used;
}

static void *clean_thread(void *data)
{
    (void) data;
    uint64_t max = (uint64_t) sx_setting_int("miller", "cache-max-mb", 1024, 50, 100000) * 1000000;
    int days = sx_setting_int("miller", "cache-max-days", 180, 7, 3650);
    List l = { 0 };
    list_all(&l);
    time_t now = time(NULL);
    size_t kept = 0;
    for (size_t i = 0; i < l.n; i++) {
        Thumb *t = &l.t[i];
        int drop = (days > 0 && now - t->used > (time_t) days * 86400) || original_gone(t->path);
        if (drop && unlink(t->path) == 0) {
            l.total -= t->size;
            free(t->path);
        } else {
            l.t[kept++] = *t;
        }
    }
    if (max && l.total > max) {             /* still too big: the least used go first */
        qsort(l.t, kept, sizeof *l.t, by_used);
        for (size_t i = 0; i < kept && l.total > max; i++)
            if (unlink(l.t[i].path) == 0)
                l.total -= l.t[i].size;
    }
    for (size_t i = 0; i < kept; i++)
        free(l.t[i].path);
    free(l.t);
    return NULL;
}

/* at start: at most once a day (a stamp in ~/.cache/slynx), quietly, in a thread of its own */
void cache_auto_clean(void)
{
    if (!sx_setting_bool("miller", "cache-clean", 1))
        return;
    const char *c = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    char dir[PATH_MAX - 32], stamp[PATH_MAX];
    if (c && *c)
        snprintf(dir, sizeof dir, "%s/slynx", c);
    else
        snprintf(dir, sizeof dir, "%s/.cache/slynx", h ? h : "/tmp");
    snprintf(stamp, sizeof stamp, "%s/thumbnails-cleaned", dir);
    struct stat st;
    if (stat(stamp, &st) == 0 && time(NULL) - st.st_mtime < 86400)
        return;
    sx_mkdirs(dir, 0700);
    FILE *f = fopen(stamp, "w");            /* also marks the time */
    if (f)
        fclose(f);
    pthread_t th;
    if (pthread_create(&th, NULL, clean_thread, NULL) == 0)
        pthread_detach(th);
}
