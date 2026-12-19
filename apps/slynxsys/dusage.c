/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What is on a disk: System → Disks counts with this.
 *
 * One thread goes through the disk once, at the lowest priority (the disk's idle class, nice 10): each
 * folder a node, each file from BIG on too, the smaller ones of a folder together as one. Sizes are
 * what lies on the disk (st_blocks: a sparse file counts what it has), a file with several names once.
 * Other disks, /proc and the like, mounted somewhere in it, are left out; links are never followed. Only
 * stat, nothing is opened but the folders, so counting doesn't make a file look used.
 *
 * A folder under SMALL keeps only its sum, or a home with a million files would fill the memory.
 *
 * By kind (du_kinds): games (Steam's libraries, a Games folder in a home or at a disk's top), AI models
 * (everything in the models folder; .gguf, .safetensors … from MODEL on, anywhere), homes, programs and
 * the system (the rest of /), other (the rest of any other disk). */
#define _GNU_SOURCE
#include "dusage.h"
#include "sysinfo.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <unistd.h>

#define BIG (32LL * 1024 * 1024)
#define SMALL (1024LL * 1024)
#define MODEL (100LL * 1024 * 1024)
#define DEPTH_MAX 256
#define MOUNTS_MAX 256

struct Du {
    pthread_mutex_t lock;
    int refs, stop, done;
    long long files;
    time_t when;
    DuNode *root, *keep;
    char dir[PATH_MAX];
    /* only the thread's */
    char path[PATH_MAX];
    struct { char *dir; int same; } mount[MOUNTS_MAX];   /* same: another part of this very disk (btrfs) */
    int n_mounts;
    struct { uint64_t dev, ino; } *seen;    /* files with several names, counted already */
    size_t n_seen, cap_seen;
};

static DuNode *node_new(const char *name)
{
    size_t l = strlen(name) + 1;
    DuNode *n = calloc(1, sizeof *n + l);
    if (n)
        memcpy(n->name, name, l);
    return n;
}

static void kids_free(DuNode *n)
{
    for (DuNode *k = n->kids, *next; k; k = next) {
        next = k->next;
        kids_free(k);
        free(k);
    }
    n->kids = NULL;
}

/* ---- the thread ---- */
static void mounts_read(Du *d)
{
    char mine[PATH_MAX] = "";
    for (int pass = 0; pass < 2; pass++) {      /* this disk's device first, then who else is there */
        FILE *f = fopen("/proc/mounts", "re");
        if (!f)
            return;
        char *line = NULL;
        size_t cap = 0;
        while (getline(&line, &cap, f) > 0) {
            char *save = NULL, *dev = strtok_r(line, " ", &save), *dir = strtok_r(NULL, " ", &save);
            char *type = strtok_r(NULL, " ", &save), real[PATH_MAX];
            if (!dev || !dir || !type)
                continue;
            hw_mount_name(dir, real, sizeof real);
            if (!pass) {
                if (!strcmp(real, d->dir))
                    snprintf(mine, sizeof mine, "%s", dev);     /* the last one is the one on top */
            } else if (strcmp(real, d->dir) && d->n_mounts < MOUNTS_MAX) {
                d->mount[d->n_mounts].same = !strcmp(type, "btrfs") && !strcmp(dev, mine);
                d->mount[d->n_mounts].dir = strdup(real);
                d->n_mounts += d->mount[d->n_mounts].dir != NULL;
            }
        }
        free(line);
        fclose(f);
    }
}

static int other_disk(const Du *d)
{
    for (int i = 0; i < d->n_mounts; i++)
        if (!strcmp(d->mount[i].dir, d->path))
            return !d->mount[i].same;
    return 0;
}

static size_t seen_slot(const Du *d, uint64_t dev, uint64_t ino)
{
    size_t i = (size_t) ((ino * 0x9E3779B97F4A7C15ull) ^ dev) & (d->cap_seen - 1);
    while (d->seen[i].ino && (d->seen[i].ino != ino || d->seen[i].dev != dev))
        i = (i + 1) & (d->cap_seen - 1);
    return i;
}

static int seen_before(Du *d, uint64_t dev, uint64_t ino)
{
    if (2 * (d->n_seen + 1) > d->cap_seen) {
        Du bigger = { .cap_seen = d->cap_seen ? 2 * d->cap_seen : 4096 };
        bigger.seen = calloc(bigger.cap_seen, sizeof *bigger.seen);
        if (!bigger.seen)
            return 0;
        for (size_t i = 0; i < d->cap_seen; i++)
            if (d->seen[i].ino)
                bigger.seen[seen_slot(&bigger, d->seen[i].dev, d->seen[i].ino)] = d->seen[i];
        free(d->seen);
        d->seen = bigger.seen;
        d->cap_seen = bigger.cap_seen;
    }
    size_t i = seen_slot(d, dev, ino);
    if (d->seen[i].ino)
        return 1;
    d->seen[i].dev = dev;
    d->seen[i].ino = ino;
    d->n_seen++;
    return 0;
}

static int stopped(Du *d)
{
    return __atomic_load_n(&d->stop, __ATOMIC_RELAXED);
}

/* Steam's library: when each game in common/ was played last (its appmanifest_*.acf); a game's files
 * look used after every update and check */
static void steam_played(Du *d, DuNode *apps, int fd)
{
    DuNode *common = NULL;
    for (DuNode *k = apps->kids; k; k = k->next)
        if (k->dir && !strcmp(k->name, "common"))
            common = k;
    int fd2 = common ? openat(fd, ".", O_RDONLY | O_DIRECTORY | O_CLOEXEC) : -1;
    DIR *dir = fd2 >= 0 ? fdopendir(fd2) : NULL;
    if (!dir) {
        if (fd2 >= 0)
            close(fd2);
        return;
    }
    struct dirent *e;
    while ((e = readdir(dir))) {
        size_t l = strlen(e->d_name);
        if (strncmp(e->d_name, "appmanifest_", 12) || l < 5 || strcmp(e->d_name + l - 4, ".acf"))
            continue;
        int mf = openat(fd, e->d_name, O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
        FILE *f = mf >= 0 ? fdopen(mf, "r") : NULL;
        if (!f) {
            if (mf >= 0)
                close(mf);
            continue;
        }
        char line[1024], where[512] = "";
        long long played = 0;
        for (int i = 0; i < 200 && fgets(line, sizeof line, f); i++) {
            sscanf(line, " \"installdir\" \"%511[^\"]\"", where);
            sscanf(line, " \"LastPlayed\" \"%lld\"", &played);
        }
        fclose(f);
        if (!*where || played <= 0)
            continue;
        pthread_mutex_lock(&d->lock);
        for (DuNode *k = common->kids; k; k = k->next)
            if (k->dir && !strcmp(k->name, where))
                k->used = (time_t) played, k->by_steam = 1;
        pthread_mutex_unlock(&d->lock);
    }
    closedir(dir);
}

static void add_up(DuNode *n, long long bytes, long long files, time_t used)
{
    for (; n; n = n->parent) {
        n->bytes += bytes;
        n->files += files;
        if (used > n->used)
            n->used = used;
    }
}

static int on_screen(const Du *d, const DuNode *n)
{
    for (const DuNode *k = d->keep; k; k = k->parent)
        if (k == n)
            return 1;
    return 0;
}

static void walk(Du *d, int fd, DuNode *n, int depth)
{
    DIR *dir = fdopendir(fd);
    if (!dir) {
        close(fd);
        return;
    }
    size_t pl = strlen(d->path);
    DuNode *kids = NULL, *rest = NULL;
    long long bytes = 0, files = 0;
    time_t used = 0, now = time(NULL);
    struct dirent *e;
    while (!stopped(d) && (e = readdir(dir))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
            continue;
        struct stat st;
        if (fstatat(dirfd(dir), e->d_name, &st, AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT) != 0)
            continue;
        DuNode *k = NULL;
        if (S_ISDIR(st.st_mode)) {
            if (snprintf(d->path + pl, sizeof d->path - pl, "%s%s", pl && d->path[pl - 1] == '/' ? "" : "/", e->d_name) >=
                (int) (sizeof d->path - pl) || other_disk(d)) {
                d->path[pl] = 0;
                continue;
            }
            d->path[pl] = 0;
            if (!(k = node_new(e->d_name)))
                continue;
            k->dir = 1;
            k->bytes = (long long) st.st_blocks * 512;      /* the list of names itself */
            bytes += k->bytes;
        } else {
            long long b = (long long) st.st_blocks * 512;
            if (st.st_nlink > 1 && seen_before(d, st.st_dev, st.st_ino))
                continue;
            time_t t = st.st_atime > st.st_mtime ? st.st_atime : st.st_mtime;
            if (t > now)                    /* a clock that was wrong once */
                t = 0;
            bytes += b;
            files++;
            if (t > used)
                used = t;
            if (b < BIG) {
                if (!rest && !(rest = node_new("")))
                    continue;
                rest->rest = 1;
                rest->bytes += b;
                rest->files++;
                if (t > rest->used)
                    rest->used = t;
                continue;
            }
            if (!(k = node_new(e->d_name)))
                continue;
            k->bytes = b;
            k->files = 1;
            k->used = t;
        }
        k->parent = n;
        k->next = kids;
        kids = k;
    }
    if (rest) {
        rest->parent = n;
        rest->next = kids;
        kids = rest;
    }
    pthread_mutex_lock(&d->lock);
    n->kids = kids;
    add_up(n, bytes, files, used);
    d->files += files;
    pthread_mutex_unlock(&d->lock);
    /* the folders, each in its turn; the list itself doesn't change any more, only what hangs on it */
    for (DuNode *k = kids; k && !stopped(d); k = k->next) {
        if (!k->dir)
            continue;
        int f2 = depth < DEPTH_MAX ? openat(dirfd(dir), k->name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC) : -1;
        if (f2 < 0) {
            k->closed = 1;
            continue;
        }
        snprintf(d->path + pl, sizeof d->path - pl, "%s%s", pl && d->path[pl - 1] == '/' ? "" : "/", k->name);
        walk(d, f2, k, depth + 1);
        d->path[pl] = 0;
    }
    if (!stopped(d)) {
        if (!strcmp(n->name, "steamapps"))
            steam_played(d, n, dirfd(dir));
        pthread_mutex_lock(&d->lock);
        n->counted = 1;
        if (n->bytes < SMALL && n->parent && !on_screen(d, n))
            kids_free(n);
        pthread_mutex_unlock(&d->lock);
    }
    closedir(dir);
}

static void unref(Du *d)
{
    if (__atomic_sub_fetch(&d->refs, 1, __ATOMIC_ACQ_REL) > 0)
        return;
    kids_free(d->root);
    free(d->root);
    for (int i = 0; i < d->n_mounts; i++)
        free(d->mount[i].dir);
    free(d->seen);
    pthread_mutex_destroy(&d->lock);
    free(d);
}

static void *thread(void *data)
{
    Du *d = data;
    pid_t me = (pid_t) syscall(SYS_gettid);
    syscall(SYS_ioprio_set, 1, me, 3 << 13);    /* this thread only: the disk when nobody else wants it */
    setpriority(PRIO_PROCESS, (id_t) me, 10);
    mounts_read(d);
    snprintf(d->path, sizeof d->path, "%s", d->dir);
    int fd = open(d->dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd >= 0)
        walk(d, fd, d->root, 0);
    else
        d->root->closed = 1;
    free(d->seen);
    d->seen = NULL;
    pthread_mutex_lock(&d->lock);
    d->when = time(NULL);
    d->done = !stopped(d);
    pthread_mutex_unlock(&d->lock);
    unref(d);
    return NULL;
}

/* ---- for the page ---- */
Du *du_start(const char *dir)
{
    Du *d = calloc(1, sizeof *d);
    if (!d || !(d->root = node_new(""))) {
        free(d);
        return NULL;
    }
    pthread_mutex_init(&d->lock, NULL);
    snprintf(d->dir, sizeof d->dir, "%s", dir);
    d->root->dir = 1;
    d->keep = d->root;
    d->refs = 2;
    pthread_attr_t at;
    pthread_attr_init(&at);
    pthread_attr_setdetachstate(&at, PTHREAD_CREATE_DETACHED);
    pthread_t th;
    int bad = pthread_create(&th, &at, thread, d);
    pthread_attr_destroy(&at);
    if (bad) {
        d->refs = 1;
        unref(d);
        return NULL;
    }
    return d;
}

void du_stop(Du *d)
{
    if (!d)
        return;
    __atomic_store_n(&d->stop, 1, __ATOMIC_RELAXED);
    unref(d);
}

void du_lock(Du *d) { pthread_mutex_lock(&d->lock); }
void du_unlock(Du *d) { pthread_mutex_unlock(&d->lock); }
DuNode *du_root(Du *d) { return d->root; }
int du_done(Du *d) { return d->done; }
long long du_files(Du *d) { return d->files; }
time_t du_when(Du *d) { return d->when; }
void du_keep(Du *d, DuNode *n) { d->keep = n ? n : d->root; }

void du_path(Du *d, const DuNode *n, char *out, size_t size)
{
    const DuNode *up[DEPTH_MAX + 2];
    int k = 0;
    for (; n && n->parent && k < DEPTH_MAX + 2; n = n->parent)
        if (!n->rest)
            up[k++] = n;
    size_t l = (size_t) snprintf(out, size, "%s", d->dir);
    while (k-- > 0 && l < size)
        l += (size_t) snprintf(out + l, size - l, "%s%s", l && out[l - 1] == '/' ? "" : "/", up[k]->name);
}

static int below(const DuNode *n, const DuNode *what)
{
    if (n == what)
        return 1;
    for (const DuNode *k = n->kids; k; k = k->next)
        if (below(k, what))
            return 1;
    return 0;
}

int du_has(Du *d, const DuNode *n)
{
    return n && below(d->root, n);
}

DuNode *du_find(Du *d, const char *path)
{
    DuNode *n = d->root;
    size_t l = strlen(d->dir);
    if (strncmp(path, d->dir, l))
        return n;
    char part[PATH_MAX], *save = NULL;
    snprintf(part, sizeof part, "%s", path + l);
    for (char *p = strtok_r(part, "/", &save); p; p = strtok_r(NULL, "/", &save)) {
        DuNode *k = n->kids;
        while (k && (!k->dir || strcmp(k->name, p)))
            k = k->next;
        if (!k)
            break;
        n = k;
    }
    return n;
}

/* ---- by kind ---- */
typedef struct {
    Du *d;
    DuItem *v;
    int n, cap;
    const DuNode *home, *models;    /* those two folders, when they're on this disk */
} Kinds;

static void item(Kinds *s, int kind, DuNode *node, long long bytes)
{
    if (bytes <= 0)
        return;
    if (s->n == s->cap) {
        int cap = s->cap ? 2 * s->cap : 256;
        DuItem *v = realloc(s->v, (size_t) cap * sizeof *v);
        if (!v)
            return;
        s->v = v;
        s->cap = cap;
    }
    s->v[s->n++] = (DuItem) { kind, node, bytes };
}

static int is_model(const DuNode *k)
{
    static const char *const END[] = { ".gguf", ".safetensors", ".ckpt", ".pth", ".pt", ".onnx", NULL };
    if (k->dir || k->rest || k->bytes < MODEL)
        return 0;
    const char *dot = strrchr(k->name, '.');
    for (int i = 0; dot && END[i]; i++)
        if (!strcasecmp(dot, END[i]))
            return 1;
    return 0;
}

/* what in this folder is a game or a model, as items of their own; returns their bytes together. top: a
 * home, or a disk's first level (a folder called Games there is one) */
static long long claim(Kinds *s, DuNode *n, int top, int depth)
{
    if (!n->dir || depth > DEPTH_MAX || n->bytes < SMALL)
        return 0;
    long long sum = 0;
    if (n == s->models) {               /* each thing in it is a model, or a folder of them */
        for (DuNode *k = n->kids; k; k = k->next)
            item(s, DU_MODELS, k->rest ? n : k, k->bytes);
        return n->bytes;
    }
    if (!strcmp(n->name, "steamapps") || (top && !strcasecmp(n->name, "games"))) {
        for (DuNode *k = n->kids; k; k = k->next) {
            if (k->dir && !strcmp(k->name, "common") && !strcmp(n->name, "steamapps"))
                for (DuNode *g = k->kids; g; g = g->next)
                    item(s, DU_GAMES, g->rest ? k : g, g->bytes);
            else
                item(s, DU_GAMES, k->rest ? n : k, k->bytes);
        }
        return n->bytes;
    }
    /* Hugging Face's cache and Ollama keep theirs under names that say nothing */
    if (!strncmp(n->name, "models--", 8) || (!strcmp(n->name, "models") && n->parent && !strcmp(n->parent->name, ".ollama"))) {
        item(s, DU_MODELS, n, n->bytes);
        return n->bytes;
    }
    int parts = 0;
    for (DuNode *k = n->kids; k; k = k->next)
        parts += is_model(k) && strstr(k->name, "-of-");
    if (parts > 1) {                    /* one model in several files: its folder */
        item(s, DU_MODELS, n, n->bytes);
        return n->bytes;
    }
    for (DuNode *k = n->kids; k; k = k->next) {
        if (is_model(k)) {
            item(s, DU_MODELS, k, k->bytes);
            sum += k->bytes;
        } else {
            sum += claim(s, k, n == s->home, depth + 1);
        }
    }
    return sum;
}

static void homes(Kinds *s, DuNode *n)      /* a folder with people's homes in it, or one home */
{
    for (DuNode *u = n->kids; u; u = u->next) {
        if (!u->dir || !u->kids) {
            item(s, DU_HOME, u->rest ? n : u, u->bytes);
            continue;
        }
        for (DuNode *k = u->kids; k; k = k->next)
            item(s, is_model(k) ? DU_MODELS : DU_HOME, k->rest ? u : k, k->bytes - claim(s, k, 1, 0));
    }
}

static int by_bytes(const void *a, const void *b)
{
    const DuItem *x = a, *y = b;
    if (x->bytes != y->bytes)
        return x->bytes < y->bytes ? 1 : -1;
    return x->node < y->node ? -1 : x->node > y->node;
}

static const DuNode *exactly(Du *d, const char *path)
{
    if (!*path)
        return NULL;
    char is[PATH_MAX];
    const DuNode *n = du_find(d, path);
    du_path(d, n, is, sizeof is);
    return n != d->root && !strcmp(is, path) ? n : NULL;
}

DuItem *du_kinds(Du *d, const char *home, const char *models, int *n)
{
    Kinds s = { .d = d, .home = exactly(d, home), .models = exactly(d, models) };
    int system = !strcmp(d->dir, "/"), people = !strcmp(d->dir, "/home");
    if (people) {
        homes(&s, d->root);
    } else {
        for (DuNode *k = d->root->kids; k; k = k->next) {
            if (system && k->dir && !strcmp(k->name, "home")) {
                homes(&s, k);
                continue;
            }
            long long taken = claim(&s, k, !system, 0);
            item(&s, is_model(k) ? DU_MODELS : k == s.home ? DU_HOME : system ? DU_PROGRAMS : DU_OTHER,
                 k->rest ? d->root : k, k->bytes - taken);
        }
    }
    if (s.n)
        qsort(s.v, (size_t) s.n, sizeof *s.v, by_bytes);
    *n = s.n;
    return s.v;
}
