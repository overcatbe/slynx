/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvault's file: your passwords in one file, opened by one master password.
 *
 *   ~/.local/share/slynx/vault/       (0700)
 *     vault                           (0600)
 *
 *   "SLYNXVT1"  u32 t_cost  u32 m_cost (KiB)  u32 lanes  salt[16]  nonce[12]     the header, 48 bytes
 *   the entries, sealed with AES-256-GCM (key = Argon2id(master password, salt)), header as AAD
 *   tag[16]
 *
 *   entries:  u32 count, then each: u64 created, u64 modified, u32 fields, then each field:
 *             its key and its value, as u32 length + bytes. Numbers little-endian.
 *
 * Everything is sealed, the names too: without the master password the file says nothing, not
 * even which accounts there are. The header is authenticated (AAD): changed settings, a changed
 * byte anywhere, and it doesn't open. A new nonce every time it's written; a new salt (so a new
 * key) when the master password changes. Argon2id here is harder than the keyring's: 256 MiB a
 * guess (the keyring's opens at every login and takes 64), since a person waits for it once and
 * whoever stole the file pays it on every try. The numbers are in the header: raised later, old
 * vaults still open. Written whole into a new file, then renamed over the old one: never half a
 * vault. The cryptography is libslynx's (lib/crypt.c), the keyring's. */
#define _GNU_SOURCE
#include "vault.h"
#include "crypt.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MAGIC "SLYNXVT1"
#define HEADER 48                       /* magic 8, three u32, salt 16, nonce 12 */
#define T_COST 3
#define M_COST (256 * 1024)             /* KiB */
#define LANES 4
#define MAX_ENTRIES 100000
#define MAX_FIELDS 64
#define MAX_TEXT VAULT_MAX_TEXT         /* one field's value, 1 MiB: notes can be long, not longer */

static void put32(unsigned char *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (unsigned char) (v >> (8 * i));
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

const char *vault_default_path(void)
{
    static char p[1024];
    const char *t = getenv("SLYNX_VAULT"), *d = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (t && *t)
        snprintf(p, sizeof p, "%s", t);
    else if (d && *d == '/')
        snprintf(p, sizeof p, "%s/slynx/vault/vault", d);
    else
        snprintf(p, sizeof p, "%s/.local/share/slynx/vault/vault", h ? h : "");
    return p;
}

int vault_exists(const char *path)
{
    return access(path, F_OK) == 0;
}

/* ---- memory: wiped when it goes ---- */
static char *dup_text(const char *s, size_t n)
{
    char *d = malloc(n + 1);
    if (d) {
        memcpy(d, s, n);
        d[n] = 0;
    }
    return d;
}

static void free_text(char *s)
{
    if (s) {
        sx_wipe(s, strlen(s));
        free(s);
    }
}

static void free_entry(VaultEntry *e)
{
    for (int i = 0; i < e->n; i++) {
        free_text(e->f[i].key);
        free_text(e->f[i].value);
    }
    free(e->f);
    memset(e, 0, sizeof *e);
}

static void free_entries(Vault *v)
{
    for (int i = 0; i < v->n; i++)
        free_entry(&v->e[i]);
    free(v->e);
    v->e = NULL;
    v->n = 0;
}

void vault_close(Vault *v)
{
    free_entries(v);
    sx_wipe(v->key, sizeof v->key);
    munlock(v->key, sizeof v->key);
    memset(v, 0, sizeof *v);
}

/* ---- the entries as bytes, and back ---- */
typedef struct {
    unsigned char *b;
    size_t len, cap;
    int bad;
} Buf;

static void grow(Buf *o, size_t more)
{
    if (o->bad || o->len + more <= o->cap)
        return;
    size_t cap = o->cap ? o->cap : 4096;
    while (cap < o->len + more)
        cap *= 2;
    unsigned char *n = malloc(cap);     /* not realloc: the old copy is wiped, not left behind */
    if (!n) {
        o->bad = 1;
        return;
    }
    if (o->b) {
        memcpy(n, o->b, o->len);
        sx_wipe(o->b, o->cap);
        free(o->b);
    }
    o->b = n;
    o->cap = cap;
}

static void put_bytes(Buf *o, const void *p, size_t n)
{
    grow(o, n);
    if (!o->bad) {
        memcpy(o->b + o->len, p, n);
        o->len += n;
    }
}

static void put_u32(Buf *o, uint32_t v)
{
    unsigned char b[4];
    put32(b, v);
    put_bytes(o, b, 4);
}

static void put_u64(Buf *o, uint64_t v)
{
    put_u32(o, (uint32_t) v);
    put_u32(o, (uint32_t) (v >> 32));
}

static void put_text(Buf *o, const char *s)
{
    size_t n = s ? strlen(s) : 0;
    put_u32(o, (uint32_t) n);
    put_bytes(o, s, n);
}

static void buf_free(Buf *o)
{
    if (o->b) {
        sx_wipe(o->b, o->cap);
        free(o->b);
    }
    memset(o, 0, sizeof *o);
}

static void entries_out(const Vault *v, Buf *o)
{
    put_u32(o, (uint32_t) v->n);
    for (int i = 0; i < v->n; i++) {
        const VaultEntry *e = &v->e[i];
        put_u64(o, e->created);
        put_u64(o, e->modified);
        put_u32(o, (uint32_t) e->n);
        for (int k = 0; k < e->n; k++) {
            put_text(o, e->f[k].key);
            put_text(o, e->f[k].value);
        }
    }
}

typedef struct {
    const unsigned char *p;
    size_t len, at;
} In;

static int get_u32(In *in, uint32_t *v)
{
    if (in->len - in->at < 4)
        return 0;
    *v = get32(in->p + in->at);
    in->at += 4;
    return 1;
}

static int get_u64(In *in, uint64_t *v)
{
    uint32_t lo, hi;
    if (!get_u32(in, &lo) || !get_u32(in, &hi))
        return 0;
    *v = (uint64_t) hi << 32 | lo;
    return 1;
}

static int get_text(In *in, char **out)
{
    uint32_t n;
    if (!get_u32(in, &n) || n > MAX_TEXT || in->len - in->at < n)
        return 0;
    *out = dup_text((const char *) in->p + in->at, n);
    in->at += n;
    return *out != NULL;
}

static int entries_in(Vault *v, const unsigned char *p, size_t len)
{
    In in = { p, len, 0 };
    uint32_t count;
    if (!get_u32(&in, &count) || count > MAX_ENTRIES)
        return 0;
    v->e = calloc(count ? count : 1, sizeof *v->e);
    if (!v->e)
        return 0;
    for (uint32_t i = 0; i < count; i++) {
        VaultEntry *e = &v->e[v->n++];
        uint32_t fields;
        if (!get_u64(&in, &e->created) || !get_u64(&in, &e->modified) || !get_u32(&in, &fields) ||
            fields > MAX_FIELDS)
            return 0;
        e->f = calloc(fields ? fields : 1, sizeof *e->f);
        if (!e->f)
            return 0;
        for (uint32_t k = 0; k < fields; k++) {
            if (!get_text(&in, &e->f[k].key))
                return 0;
            e->n++;
            if (!get_text(&in, &e->f[k].value))
                return 0;
        }
    }
    return in.at == len;                /* nothing left over */
}

/* ---- the file ---- */
static int make_dirs(const char *path)
{
    char d[1024];
    snprintf(d, sizeof d, "%s", path);
    char *slash = strrchr(d, '/');
    if (!slash)
        return 1;
    *slash = 0;
    for (char *s = d + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(d, 0700);
            *s = '/';
        }
    if (mkdir(d, 0700) != 0 && errno != EEXIST)
        return 0;
    return 1;
}

static int write_all(int fd, const unsigned char *p, size_t n)
{
    while (n) {
        ssize_t w = write(fd, p, n);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            return 0;
        }
        p += w;
        n -= (size_t) w;
    }
    return 1;
}

static void stamp_of(const char *path, long long st[3]);

/* what entries_in would take back: a file with more in it could never be opened again */
static int readable_again(const Vault *v)
{
    if (v->n > MAX_ENTRIES)
        return 0;
    for (int i = 0; i < v->n; i++) {
        if (v->e[i].n > MAX_FIELDS)
            return 0;
        for (int k = 0; k < v->e[i].n; k++) {
            const VaultField *f = &v->e[i].f[k];
            if (!f->key || !f->value || strlen(f->key) > MAX_TEXT || strlen(f->value) > MAX_TEXT)
                return 0;
        }
    }
    return 1;
}

int vault_save(Vault *v)
{
    if (!v->open || !readable_again(v))
        return -1;
    Buf plain = { 0 };
    entries_out(v, &plain);
    if (plain.bad) {
        buf_free(&plain);
        return -1;
    }
    unsigned char head[HEADER], tag[16];
    memcpy(head, MAGIC, 8);
    put32(head + 8, v->t_cost);
    put32(head + 12, v->m_cost);
    put32(head + 16, v->lanes);
    memcpy(head + 20, v->salt, 16);
    size_t len = plain.len;
    unsigned char *sealed = malloc(len ? len : 1);
    int ok = sealed && sx_random(head + 36, 12) &&      /* a new nonce, every time */
             sx_seal(v->key, head + 36, head, HEADER, plain.b, len, sealed, tag);
    buf_free(&plain);
    char tmp[1100];
    snprintf(tmp, sizeof tmp, "%s.new", v->path);
    int fd = ok && make_dirs(v->path) ? open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600) : -1;
    ok = fd >= 0 && write_all(fd, head, HEADER) && write_all(fd, sealed, len) && write_all(fd, tag, 16) &&
         fsync(fd) == 0;
    free(sealed);
    if (fd >= 0)
        close(fd);
    if (!ok || rename(tmp, v->path) != 0) {
        if (fd >= 0)
            unlink(tmp);
        return -1;
    }
    stamp_of(v->path, v->stamp);        /* this is ours now: not "changed elsewhere" */
    return 1;
}

static int read_file(const char *path, unsigned char **out, size_t *len)
{
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return 0;
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size < HEADER + 16 || st.st_size > (off_t) 512 * 1024 * 1024) {
        close(fd);
        return 0;
    }
    unsigned char *b = malloc((size_t) st.st_size);
    size_t got = 0;
    while (b && got < (size_t) st.st_size) {
        ssize_t r = read(fd, b + got, (size_t) st.st_size - got);
        if (r <= 0) {
            if (r < 0 && errno == EINTR)
                continue;
            break;
        }
        got += (size_t) r;
    }
    close(fd);
    if (!b || got != (size_t) st.st_size) {
        free(b);
        return 0;
    }
    *out = b;
    *len = got;
    return 1;
}

static void stamp_of(const char *path, long long st[3])
{
    struct stat b;
    if (stat(path, &b) != 0) {
        st[0] = st[1] = st[2] = -1;
        return;
    }
    st[0] = (long long) b.st_ino;
    st[1] = (long long) b.st_size;
    st[2] = (long long) b.st_mtim.tv_sec * 1000000000LL + b.st_mtim.tv_nsec;
}

int vault_changed(const Vault *v)
{
    long long now[3];
    stamp_of(v->path, now);
    return v->open && memcmp(now, v->stamp, sizeof now) != 0;
}

static int derive(Vault *v, const char *password)
{
    mlock(v->key, sizeof v->key);       /* never swapped out (best effort) */
    return sx_argon2id(password, strlen(password), v->salt, v->t_cost, v->m_cost, v->lanes, v->key);
}

/* the file's sealed part opened with v's key, into v's entries: 1 ok, 0 not this key or changed */
static int unseal_entries(Vault *v, const unsigned char *f, size_t len)
{
    size_t sealed_len = len - HEADER - 16;
    unsigned char *plain = malloc(sealed_len ? sealed_len : 1);
    int r = 0;
    if (plain && sx_unseal(v->key, f + 36, f, HEADER, f + HEADER, sealed_len, f + len - 16, plain)) {
        r = entries_in(v, plain, sealed_len) ? 1 : 0;
        sx_wipe(plain, sealed_len);
    }
    free(plain);
    return r;
}

int vault_create(Vault *v, const char *path, const char *password)
{
    memset(v, 0, sizeof *v);
    snprintf(v->path, sizeof v->path, "%s", path);
    v->t_cost = T_COST;
    v->m_cost = M_COST;
    v->lanes = LANES;
    if (!sx_random(v->salt, sizeof v->salt) || !derive(v, password))
        return -1;
    v->open = 1;
    int r = vault_save(v);
    if (r != 1)
        vault_close(v);
    return r;
}

int vault_open(Vault *v, const char *path, const char *password)
{
    memset(v, 0, sizeof *v);
    snprintf(v->path, sizeof v->path, "%s", path);
    unsigned char *f;
    size_t len;
    if (!read_file(path, &f, &len))
        return -1;
    if (memcmp(f, MAGIC, 8) != 0) {
        free(f);
        return -1;
    }
    v->t_cost = get32(f + 8);
    v->m_cost = get32(f + 12);
    v->lanes = get32(f + 16);
    /* sane settings only: a changed header asking for 1 TiB of memory gets no chance */
    if (v->t_cost < 1 || v->t_cost > 64 || v->m_cost < 8 * 1024 || v->m_cost > 4u * 1024 * 1024 || v->lanes < 1 ||
        v->lanes > 64) {
        free(f);
        return 0;
    }
    memcpy(v->salt, f + 20, 16);
    int r = derive(v, password) ? unseal_entries(v, f, len) : 0;
    free(f);
    if (r != 1) {
        vault_close(v);
        return r;
    }
    v->open = 1;
    stamp_of(path, v->stamp);
    return 1;
}

int vault_reload(Vault *v)
{
    if (!v->open)
        return 0;
    unsigned char *f;
    size_t len;
    long long st[3];
    stamp_of(v->path, st);
    if (!read_file(v->path, &f, &len))
        return 0;
    /* the same salt and settings: the key it has opens it; else it's another password's */
    int same = memcmp(f, MAGIC, 8) == 0 && get32(f + 8) == v->t_cost && get32(f + 12) == v->m_cost &&
               get32(f + 16) == v->lanes && memcmp(f + 20, v->salt, 16) == 0;
    Vault fresh = *v;                   /* the key and the settings; the entries read anew */
    fresh.e = NULL;
    fresh.n = 0;
    int r = same ? unseal_entries(&fresh, f, len) : 0;
    free(f);
    if (r != 1) {
        free_entries(&fresh);
        sx_wipe(fresh.key, sizeof fresh.key);
        return 0;
    }
    free_entries(v);
    v->e = fresh.e;
    v->n = fresh.n;
    memcpy(v->stamp, st, sizeof st);
    sx_wipe(fresh.key, sizeof fresh.key);
    return 1;
}

int vault_change_password(Vault *v, const char *password)
{
    if (!v->open)
        return -1;
    unsigned char old_key[32], old_salt[16];
    memcpy(old_key, v->key, 32);
    memcpy(old_salt, v->salt, 16);
    v->t_cost = T_COST;                 /* today's settings, also for an older vault */
    v->m_cost = M_COST;
    v->lanes = LANES;
    int r = sx_random(v->salt, sizeof v->salt) && derive(v, password) ? vault_save(v) : -1;
    if (r != 1) {                       /* not saved: the old password still opens it */
        memcpy(v->key, old_key, 32);
        memcpy(v->salt, old_salt, 16);
    }
    sx_wipe(old_key, sizeof old_key);
    return r;
}

/* a copy of every entry into another file, under its own password (a new salt, today's Argon2id):
 * the same format, so vault_open reads it back (Import from a slynxvault export) */
int vault_export(const Vault *src, const char *path, const char *password)
{
    if (!src->open)
        return -1;
    Vault x;
    memset(&x, 0, sizeof x);
    snprintf(x.path, sizeof x.path, "%s", path);
    x.t_cost = T_COST;
    x.m_cost = M_COST;
    x.lanes = LANES;
    int r = -1;
    if (sx_random(x.salt, sizeof x.salt) && derive(&x, password)) {
        x.e = src->e;                   /* lent, not copied: never freed here */
        x.n = src->n;
        x.open = 1;
        r = vault_save(&x);
    }
    sx_wipe(x.key, sizeof x.key);
    munlock(x.key, sizeof x.key);
    return r;
}

/* ---- entries ---- */
VaultEntry *vault_add(Vault *v)
{
    VaultEntry *n = malloc((size_t) (v->n + 1) * sizeof *n);
    if (!n)
        return NULL;
    if (v->n)
        memcpy(n, v->e, (size_t) v->n * sizeof *n);
    free(v->e);                         /* only pointers in it: nothing secret to wipe */
    v->e = n;
    VaultEntry *e = &v->e[v->n++];
    memset(e, 0, sizeof *e);
    e->created = e->modified = (uint64_t) time(NULL);
    return e;
}

void vault_remove(Vault *v, int i)
{
    if (i < 0 || i >= v->n)
        return;
    free_entry(&v->e[i]);
    memmove(&v->e[i], &v->e[i + 1], (size_t) (v->n - i - 1) * sizeof *v->e);
    v->n--;
}

const char *vault_get(const VaultEntry *e, const char *key)
{
    for (int i = 0; i < e->n; i++)
        if (!strcmp(e->f[i].key, key))
            return e->f[i].value;
    return NULL;
}

int vault_find(const Vault *v, const char *name)
{
    for (int i = 0; i < v->n; i++) {
        const char *n = vault_get(&v->e[i], "name");
        if (n && !strcmp(n, name))
            return i;
    }
    return -1;
}

void vault_set(VaultEntry *e, const char *key, const char *value)
{
    e->modified = (uint64_t) time(NULL);
    for (int i = 0; i < e->n; i++)
        if (!strcmp(e->f[i].key, key)) {
            free_text(e->f[i].value);
            if (value && *value) {
                e->f[i].value = dup_text(value, strlen(value));
                return;
            }
            free_text(e->f[i].key);     /* emptied: the field goes */
            memmove(&e->f[i], &e->f[i + 1], (size_t) (e->n - i - 1) * sizeof *e->f);
            e->n--;
            return;
        }
    if (!value || !*value || e->n >= MAX_FIELDS)
        return;
    VaultField *n = malloc((size_t) (e->n + 1) * sizeof *n);
    if (!n)
        return;
    if (e->n)
        memcpy(n, e->f, (size_t) e->n * sizeof *n);
    free(e->f);
    e->f = n;
    e->f[e->n].key = dup_text(key, strlen(key));
    e->f[e->n].value = dup_text(value, strlen(value));
    e->n++;
}

static int by_name(const void *a, const void *b)
{
    const char *x = vault_get(a, "name"), *y = vault_get(b, "name");
    return strcasecmp(x ? x : "", y ? y : "");
}

void vault_sort(Vault *v)
{
    if (v->n > 1)
        qsort(v->e, (size_t) v->n, sizeof *v->e, by_name);
}
