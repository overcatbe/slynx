/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Trusted programs, as millerX 0.9.0 has them (SCerovec's wish), in plain C: a program, script or
 * launcher you trusted runs without the question, as long as it is the same file.
 * ~/.config/slynx/miller-trusted (0600), one per line: size TAB sha256 TAB path, millerX's format.
 * The fingerprint is the file's SHA-256, so a file swapped in under the same name (or updated) is
 * asked about again. slynxsys → Programs → millerSX lists them, ✕ forgets one.
 * Root's own programs (what your distro installed) need no list: trust_is_system.
 * With the holes millerX's 0.8.8 and 0.9.0 reviews closed: links judged as links, only Linux's own
 * disk file systems, only the system's own disk (an ext4 stick made by root has root's files too),
 * and a trusted file asks again where someone else could swap it between the check and the start. */
#define _GNU_SOURCE
#include "trust.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/vfs.h>
#include <unistd.h>

typedef struct {
    char *path;
    char sum[65];
    long long size;
} Trusted;

static void trust_file(char *out, size_t n)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    if (x && *x)
        snprintf(out, n, "%s/slynx/miller-trusted", x);
    else
        snprintf(out, n, "%s/.config/slynx/miller-trusted", h ? h : "");
}

static int is_sum(const char *s)
{
    if (strlen(s) != 64)
        return 0;
    for (; *s; s++)
        if (!isxdigit((unsigned char) *s))
            return 0;
    return 1;
}

static void list_free(Trusted *v, int n)
{
    for (int i = 0; i < n; i++)
        free(v[i].path);
    free(v);
}

/* read every time: another millerSX may have changed it; odd lines are skipped */
static int load(Trusted **out)
{
    *out = NULL;
    char file[PATH_MAX];
    trust_file(file, sizeof file);
    FILE *f = fopen(file, "r");
    if (!f)
        return 0;
    int n = 0;
    char *line = NULL;
    size_t cap = 0;
    ssize_t len;
    while ((len = getline(&line, &cap, f)) > 0) {
        if (line[len - 1] == '\n')
            line[--len] = 0;
        char *t1 = strchr(line, '\t'), *t2 = t1 ? strchr(t1 + 1, '\t') : NULL;
        if (!t2 || t2[1] != '/')
            continue;
        *t1 = *t2 = 0;
        if (!is_sum(t1 + 1))
            continue;
        Trusted *v = realloc(*out, sizeof **out * (size_t) (n + 1));
        if (!v)
            break;
        *out = v;
        v[n].size = atoll(line);
        for (int i = 0; i < 64; i++)
            v[n].sum[i] = (char) tolower((unsigned char) t1[1 + i]);
        v[n].sum[64] = 0;
        v[n].path = strdup(t2 + 1);
        n++;
    }
    free(line);
    fclose(f);
    return n;
}

/* written whole under another name, then renamed over: never half a list */
static int save(const Trusted *v, int n)
{
    char file[PATH_MAX], tmp[PATH_MAX + 16], dir[PATH_MAX];
    trust_file(file, sizeof file);
    snprintf(dir, sizeof dir, "%s", file);
    char *sl = strrchr(dir, '/');
    if (sl)
        *sl = 0;
    mkdir(dir, 0755);
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", file);
    int fd = mkostemp(tmp, O_CLOEXEC);          /* 0600 */
    if (fd < 0)
        return 0;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        unlink(tmp);
        return 0;
    }
    fprintf(f, "# millerSX: trusted programs (size, SHA-256, path). slynxsys → Programs → millerSX.\n");
    for (int i = 0; i < n; i++)
        fprintf(f, "%lld\t%s\t%s\n", v[i].size, v[i].sum, v[i].path);
    int ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    if (!ok || rename(tmp, file) != 0) {
        unlink(tmp);
        return 0;
    }
    return 1;
}

static int find(const Trusted *v, int n, const char *path)
{
    for (int i = 0; i < n; i++)
        if (!strcmp(v[i].path, path))
            return i;
    return -1;
}

/* the file's SHA-256 (hex) and size; 0 if it can't be read */
static int file_sum(const char *path, char sum[65], long long *size)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC | O_NONBLOCK);    /* a FIFO put there can't hang us */
    if (fd < 0)
        return 0;
    struct stat st;
    if (fstat(fd, &st) || !S_ISREG(st.st_mode)) {
        close(fd);
        return 0;
    }
    EVP_MD_CTX *ctx = EVP_MD_CTX_new();
    int ok = ctx && EVP_DigestInit_ex(ctx, EVP_sha256(), NULL);
    unsigned char buf[65536];
    ssize_t n = 0;
    while (ok && (n = read(fd, buf, sizeof buf)) > 0)
        ok = EVP_DigestUpdate(ctx, buf, (size_t) n);
    if (n < 0)
        ok = 0;
    close(fd);
    unsigned char md[32];
    unsigned int mdl = 0;
    if (ok)
        ok = EVP_DigestFinal_ex(ctx, md, &mdl) && mdl == 32;
    EVP_MD_CTX_free(ctx);
    if (!ok)
        return 0;
    for (int i = 0; i < 32; i++)
        snprintf(sum + 2 * i, 3, "%02x", md[i]);
    *size = st.st_size;
    return 1;
}

/* only you (or root) can change it: owned by you or root, nobody else may write */
static int only_us(const struct stat *st)
{
    return (st->st_uid == getuid() || st->st_uid == 0) && !(st->st_mode & (S_IWGRP | S_IWOTH));
}

static void dirname_of(const char *p, char *out, size_t n)
{
    snprintf(out, n, "%s", p);
    char *sl = strrchr(out, '/');
    if (sl == out)
        out[1] = 0;
    else if (sl)
        *sl = 0;
}

/* between the fingerprint and the start someone else could swap the file, wherever someone else
 * may write: the file, its folder (unless sticky, like /tmp, where only the owner may replace it)
 * and the folder of a link that leads to it. There a trusted program asks again. */
static int nobody_else_can_swap(const char *path)
{
    struct stat st, lst, dst;
    char *real = realpath(path, NULL);
    int ok = real && !stat(real, &st) && only_us(&st) && !lstat(path, &lst);
    const char *dirs[2] = { real, path };
    uid_t owners[2] = { ok ? st.st_uid : 0, ok ? lst.st_uid : 0 };   /* the file's, the link's */
    for (int i = 0; ok && i < 2; i++) {
        char d[PATH_MAX];
        dirname_of(dirs[i], d, sizeof d);
        ok = !stat(d, &dst) && (only_us(&dst) || ((dst.st_mode & S_ISVTX) && (owners[i] == getuid() || owners[i] == 0)));
    }
    free(real);
    return ok;
}

int trust_check(const char *path)
{
    Trusted *v;
    int n = load(&v), i = find(v, n, path), r = TRUST_NO;
    if (i >= 0) {
        struct stat st;
        char sum[65];
        long long size = 0;
        if (stat(path, &st) || st.st_size != v[i].size)     /* a different size: no need to read it */
            r = TRUST_CHANGED;
        else if (!file_sum(path, sum, &size) || strcmp(sum, v[i].sum))
            r = TRUST_CHANGED;
        else
            r = nobody_else_can_swap(path) ? TRUST_YES : TRUST_NO;
    }
    list_free(v, n);
    return r;
}

int trust_add(const char *path)
{
    if (!path || path[0] != '/' || strpbrk(path, "\n\t"))
        return 0;
    char sum[65];
    long long size = 0;
    if (!file_sum(path, sum, &size))
        return 0;
    Trusted *v;
    int n = load(&v), i = find(v, n, path);
    if (i >= 0) {
        free(v[i].path);
        v[i] = v[--n];
    }
    Trusted *w = realloc(v, sizeof *v * (size_t) (n + 1));
    if (!w) {
        list_free(v, n);
        return 0;
    }
    v = w;
    v[n].path = strdup(path);
    memcpy(v[n].sum, sum, sizeof sum);
    v[n].size = size;
    n++;
    int ok = save(v, n);
    list_free(v, n);
    return ok;
}

void trust_remove(const char *path)
{
    Trusted *v;
    int n = load(&v), i = find(v, n, path);
    if (i >= 0) {
        free(v[i].path);
        v[i] = v[--n];
        save(v, n);
    }
    list_free(v, n);
}

static int by_str(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

int trust_paths(char ***out)
{
    Trusted *v;
    int n = load(&v);
    *out = n ? malloc(sizeof **out * (size_t) n) : NULL;
    for (int i = 0; i < n && *out; i++)
        (*out)[i] = v[i].path, v[i].path = NULL;
    list_free(v, n);
    if (*out)
        qsort(*out, (size_t) n, sizeof **out, by_str);
    return *out ? n : 0;
}

/* ---- root's own programs --------------------------------------------------------------------------
 * The file and every folder up to / belong to root, and nobody else may write to them (a
 * group-writable one only when the group is root's too). That is what your package tool installed;
 * whoever can change those already owns the machine, so asking protects nothing, and updates don't
 * ask again. A link is judged as a link too (its own folder root's as well), only Linux's own disk
 * file systems count (a FAT stick shows every file as root's), and only the system's own disk. */
static int root_only(const struct stat *st)
{
    return st->st_uid == 0 && !(st->st_mode & S_IWOTH) && (!(st->st_mode & S_IWGRP) || st->st_gid == 0);
}

static int system_fs(const char *path)
{
    struct statfs fs;
    if (statfs(path, &fs))
        return 0;
    switch ((unsigned long) fs.f_type) {
    case 0xEF53UL:          /* ext2, ext3, ext4 */
    case 0x58465342UL:      /* XFS */
    case 0x9123683EUL:      /* Btrfs */
    case 0xF2F52010UL:      /* F2FS */
    case 0x3153464AUL:      /* JFS */
    case 0x52654973UL:      /* ReiserFS */
    case 0xCA451A4EUL:      /* bcachefs */
    case 0x2FC12FC1UL:      /* ZFS */
    case 0x794C7630UL:      /* overlay (live systems) */
        return 1;
    default:
        return 0;
    }
}

/* dir (a real path) and every folder above it are root's alone */
static int dirs_root_only(const char *real_dir)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", real_dir);
    struct stat st;
    for (;;) {
        if (stat(dir, &st) || !S_ISDIR(st.st_mode) || !root_only(&st))
            return 0;
        if (!strcmp(dir, "/"))
            return 1;
        char up[PATH_MAX];
        dirname_of(dir, up, sizeof up);
        snprintf(dir, sizeof dir, "%s", up);
    }
}

static int under_home(const char *real)
{
    const char *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    return hl > 1 && !strncmp(real, home, hl) && (real[hl] == '/' || !real[hl]);
}

/* on the system's own disk: the device of /, /usr, /opt … never a stick, disc or share */
static int on_system_disk(const char *real, const struct stat *st)
{
    static const char *const AWAY[] = { "/run/", "/media/", "/mnt/", NULL };
    for (int i = 0; AWAY[i]; i++)
        if (!strncmp(real, AWAY[i], strlen(AWAY[i])))
            return 0;
    static const char *const SYS[] = { "/", "/usr", "/usr/local", "/opt", "/bin", "/sbin", "/lib", "/lib64", NULL };
    for (int i = 0; SYS[i]; i++) {
        struct stat s;
        if (!stat(SYS[i], &s) && s.st_dev == st->st_dev)
            return 1;
    }
    return 0;
}

int trust_is_system(const char *path)
{
    int ok = 0;
    struct stat st;
    char parent[PATH_MAX];
    dirname_of(path, parent, sizeof parent);
    char *real = realpath(path, NULL), *real_parent = realpath(parent, NULL);
    if (!real || !real_parent || under_home(real) || under_home(real_parent))
        goto out;
    /* the clicked path itself: a link must be root's, in a folder of root's */
    if (lstat(path, &st) || (S_ISLNK(st.st_mode) && st.st_uid != 0) || !dirs_root_only(real_parent))
        goto out;
    /* where it really is */
    if (stat(real, &st) || !S_ISREG(st.st_mode) || !root_only(&st) || !system_fs(real) || !on_system_disk(real, &st))
        goto out;
    char rdir[PATH_MAX];
    dirname_of(real, rdir, sizeof rdir);
    ok = dirs_root_only(rdir);
out:
    free(real);
    free(real_parent);
    return ok;
}
