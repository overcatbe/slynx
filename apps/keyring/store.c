/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The store: what slynx-keyring keeps, on disk, encrypted.
 *
 *   ~/.local/share/slynx/keyring/      (0700)
 *     master.key      the master key, locked with the login password
 *     <name>.kr       one collection ("login"): its items, encrypted with the master key
 *
 * master.key:  "SLYNXKR1"  u32 t_cost  u32 m_cost (KiB)  u32 lanes  salt[16]  nonce[12]
 *              master[32] encrypted (AES-256-GCM, key = Argon2id(password, salt))  tag[16]
 * <name>.kr:   "SLYNXKC1"  nonce[12]  contents encrypted with the master key  tag[16]
 *              (the name is authenticated too: a file renamed to another collection fails)
 * contents:    label, created, modified, next id, the items: id, label, content type,
 *              created, modified, the attributes, the secret; numbers little-endian,
 *              strings and bytes as u32 length + bytes.
 *
 * A wrong password or a changed file: AES-GCM's tag doesn't match, nothing is read. The master
 * key lives in locked memory (never swapped out) and is wiped when we lock or quit. Files are
 * written to a new file first and then renamed over the old one: never half a file. */
#include "store.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/core_names.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

#define MAGIC_KEY "SLYNXKR1"
#define MAGIC_COL "SLYNXKC1"
#define T_COST 3
#define M_COST (64 * 1024)          /* KiB: 64 MiB */
#define LANES 4

static unsigned char *MASTER;       /* 32 bytes in locked memory, or NULL: locked */

void kr_wipe(void *p, size_t n)
{
    if (p)
        OPENSSL_cleanse(p, n);
}

const char *kr_dir(void)
{
    static char dir[1024];
    const char *t = getenv("SLYNX_KEYRING_DIR"), *d = getenv("XDG_DATA_HOME"), *h = getenv("HOME");
    if (t && *t)
        snprintf(dir, sizeof dir, "%s", t);
    else if (d && *d)
        snprintf(dir, sizeof dir, "%s/slynx/keyring", d);
    else
        snprintf(dir, sizeof dir, "%s/.local/share/slynx/keyring", h ? h : "");
    return dir;
}

const char *kr_kernel_name(const char *what)
{
    static char name[2][1200];
    static int k;
    k ^= 1;
    snprintf(name[k], sizeof name[k], "slynx-keyring:%s:%s", what, kr_dir());
    return name[k];
}

static void make_dirs(void)
{
    char p[1024];
    snprintf(p, sizeof p, "%s", kr_dir());
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0700);
            *s = '/';
        }
    mkdir(p, 0700);
    chmod(p, 0700);
}

static void file_path(const char *name, char *out, size_t n)
{
    snprintf(out, n, "%s/%s", kr_dir(), name);
}

/* write it whole: a new file (only we may read it), then over the old one */
static int write_file(const char *name, const unsigned char *data, size_t len)
{
    char p[1100], tmp[1200];
    make_dirs();
    file_path(name, p, sizeof p);
    snprintf(tmp, sizeof tmp, "%s.new", p);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);
    if (fd < 0)
        return 0;
    size_t done = 0;
    while (done < len) {
        ssize_t w = write(fd, data + done, len - done);
        if (w < 0) {
            if (errno == EINTR)
                continue;
            close(fd);
            unlink(tmp);
            return 0;
        }
        done += (size_t) w;
    }
    if (fsync(fd) != 0 || close(fd) != 0) {
        unlink(tmp);
        return 0;
    }
    return rename(tmp, p) == 0;
}

static unsigned char *read_file(const char *name, size_t *len)
{
    char p[1100];
    file_path(name, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64L * 1024 * 1024) {
        fclose(f);
        return NULL;
    }
    unsigned char *b = malloc((size_t) n + 1);
    if (b && fread(b, 1, (size_t) n, f) != (size_t) n) {
        free(b);
        b = NULL;
    }
    fclose(f);
    *len = (size_t) n;
    return b;
}

/* ---- the cryptography: Argon2id and AES-256-GCM, through OpenSSL's libcrypto ---- */
static int argon2id(const char *pw, const unsigned char *salt, uint32_t t, uint32_t m, uint32_t lanes,
                    unsigned char key[32])
{
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "ARGON2ID", NULL);
    if (!kdf)
        return 0;
    EVP_KDF_CTX *ctx = EVP_KDF_CTX_new(kdf);
    EVP_KDF_free(kdf);
    if (!ctx)
        return 0;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, (void *) pw, strlen(pw)),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *) salt, 16),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &t),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &m),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_end(),
    };
    int ok = EVP_KDF_derive(ctx, key, 32, params) == 1;
    EVP_KDF_CTX_free(ctx);
    return ok;
}

/* AES-256-GCM: out gets len bytes, tag 16; aad authenticated, not encrypted */
static int seal(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t aad_len,
                const unsigned char *in, size_t len, unsigned char *out, unsigned char tag[16])
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int n, ok = c && EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, key, nonce) == 1 &&
                EVP_EncryptUpdate(c, NULL, &n, aad, (int) aad_len) == 1 &&
                (len == 0 || EVP_EncryptUpdate(c, out, &n, in, (int) len) == 1) &&
                EVP_EncryptFinal_ex(c, out + len, &n) == 1 &&
                EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    EVP_CIPHER_CTX_free(c);
    return ok;
}

static int open_sealed(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad,
                       size_t aad_len, const unsigned char *in, size_t len, const unsigned char tag[16],
                       unsigned char *out)
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int n, ok = c && EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), NULL, key, nonce) == 1 &&
                EVP_DecryptUpdate(c, NULL, &n, aad, (int) aad_len) == 1 &&
                (len == 0 || EVP_DecryptUpdate(c, out, &n, in, (int) len) == 1) &&
                EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, (void *) tag) == 1 &&
                EVP_DecryptFinal_ex(c, out + len, &n) == 1;    /* the tag: right password, untouched file */
    EVP_CIPHER_CTX_free(c);
    return ok;
}

static void put32(unsigned char *p, uint32_t v)
{
    for (int i = 0; i < 4; i++)
        p[i] = (unsigned char) (v >> (8 * i));
}

static uint32_t get32(const unsigned char *p)
{
    return (uint32_t) p[0] | (uint32_t) p[1] << 8 | (uint32_t) p[2] << 16 | (uint32_t) p[3] << 24;
}

/* ---- the master key ---- */
#define KEYFILE_LEN (8 + 12 + 16 + 12 + 32 + 16)

int kr_exists(void)
{
    char p[1100];
    file_path("master.key", p, sizeof p);
    return access(p, F_OK) == 0;
}

int kr_unlocked(void)
{
    return MASTER != NULL;
}

/* 32 bytes the kernel never writes to swap */
static unsigned char *secure_alloc(void)
{
    unsigned char *m = malloc(32);
    if (m)
        mlock(m, 32);
    return m;
}

static void secure_free(unsigned char *m)
{
    if (!m)
        return;
    kr_wipe(m, 32);
    munlock(m, 32);
    free(m);
}

void kr_lock(void)
{
    secure_free(MASTER);
    MASTER = NULL;
}

/* the master key, locked with this password, into master.key */
static int write_master(const unsigned char master[32], const char *password)
{
    unsigned char buf[KEYFILE_LEN], kek[32];
    memcpy(buf, MAGIC_KEY, 8);
    put32(buf + 8, T_COST);
    put32(buf + 12, M_COST);
    put32(buf + 16, LANES);
    unsigned char *salt = buf + 20, *nonce = buf + 36, *enc = buf + 48, *tag = buf + 80;
    if (RAND_bytes(salt, 16) != 1 || RAND_bytes(nonce, 12) != 1 || !argon2id(password, salt, T_COST, M_COST, LANES, kek))
        return 0;
    int ok = seal(kek, nonce, buf, 20, master, 32, enc, tag) && write_file("master.key", buf, sizeof buf);
    kr_wipe(kek, sizeof kek);
    return ok;
}

int kr_create(const char *password)
{
    if (kr_exists())
        return 0;                       /* never over an existing one: its secrets would be lost */
    unsigned char *m = secure_alloc();
    if (!m || RAND_bytes(m, 32) != 1) {
        secure_free(m);
        return 0;
    }
    kr_lock();
    MASTER = m;
    return write_master(MASTER, password);
}

int kr_unlock(const char *password)
{
    size_t len = 0;
    unsigned char *buf = read_file("master.key", &len), kek[32];
    if (!buf || len != KEYFILE_LEN || memcmp(buf, MAGIC_KEY, 8)) {
        free(buf);
        return 0;
    }
    uint32_t t = get32(buf + 8), m = get32(buf + 12), lanes = get32(buf + 16);
    unsigned char *salt = buf + 20, *nonce = buf + 36, *enc = buf + 48, *tag = buf + 80;
    unsigned char *master = secure_alloc();
    int ok = master && t && t < 64 && m >= 8 * lanes && m <= 4u * 1024 * 1024 && lanes && lanes < 64 &&
             argon2id(password, salt, t, m, lanes, kek) && open_sealed(kek, nonce, buf, 20, enc, 32, tag, master);
    kr_wipe(kek, sizeof kek);
    free(buf);
    if (!ok) {
        secure_free(master);
        return 0;
    }
    kr_lock();
    MASTER = master;
    return 1;
}

int kr_master_copy(unsigned char out[32])
{
    if (!MASTER)
        return 0;
    memcpy(out, MASTER, 32);
    return 1;
}

int kr_unlock_master(const unsigned char key[32])
{
    unsigned char *m = secure_alloc();
    if (!m)
        return 0;
    memcpy(m, key, 32);
    unsigned char *old = MASTER;
    MASTER = m;
    /* is it this store's? a collection must open with it (AES-GCM says so). With no collection
     * there is nothing to check it against: not taken (the password is asked once instead). A key
     * left over from another store would otherwise lock the new secrets with the wrong key, and
     * they couldn't be read after the next login, which opens the store with its own. */
    char names[4][64];
    int n = kr_collections(names, 4), ok = 0;
    KrCollection c;
    if (n && kr_load(names[0], &c)) {
        kr_free(&c);
        ok = 1;
    }
    if (!ok) {
        MASTER = old;
        secure_free(m);
        return 0;
    }
    secure_free(old);
    return 1;
}

int kr_change_password(const char *old_pw, const char *new_pw)
{
    if (!kr_unlock(old_pw))
        return 0;
    return write_master(MASTER, new_pw);   /* the same master key: every collection stays as it is */
}

/* ---- the contents of a collection, as bytes ---- */
typedef struct {
    unsigned char *b;
    size_t len, cap;
    int bad;
} Buf;

static void put(Buf *o, const void *p, size_t n)
{
    if (o->len + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 4096;
        while (cap < o->len + n)
            cap *= 2;
        unsigned char *nb = malloc(cap);   /* not realloc: the old buffer is wiped, secrets stay nowhere */
        if (!nb) {
            o->bad = 1;
            return;
        }
        if (o->b) {
            memcpy(nb, o->b, o->len);
            kr_wipe(o->b, o->cap);
            free(o->b);
        }
        o->b = nb;
        o->cap = cap;
    }
    memcpy(o->b + o->len, p, n);
    o->len += n;
}

static void put_u32(Buf *o, uint32_t v)
{
    unsigned char b[4];
    put32(b, v);
    put(o, b, 4);
}

static void put_u64(Buf *o, uint64_t v)
{
    put_u32(o, (uint32_t) v);
    put_u32(o, (uint32_t) (v >> 32));
}

static void put_bytes(Buf *o, const void *p, size_t n)
{
    put_u32(o, (uint32_t) n);
    if (n)
        put(o, p, n);
}

static void put_str(Buf *o, const char *s)
{
    put_bytes(o, s ? s : "", s ? strlen(s) : 0);
}

typedef struct {
    const unsigned char *p, *end;
    int bad;
} In;

static uint32_t get_u32(In *in)
{
    if (in->end - in->p < 4) {
        in->bad = 1;
        return 0;
    }
    uint32_t v = get32(in->p);
    in->p += 4;
    return v;
}

static uint64_t get_u64(In *in)
{
    uint64_t lo = get_u32(in), hi = get_u32(in);
    return lo | hi << 32;
}

static unsigned char *get_bytes(In *in, size_t *n)
{
    uint32_t len = get_u32(in);
    if (in->bad || (size_t) (in->end - in->p) < len) {
        in->bad = 1;
        return NULL;
    }
    unsigned char *b = malloc((size_t) len + 1);    /* one more: a 0, so strings are strings */
    if (!b) {
        in->bad = 1;
        return NULL;
    }
    memcpy(b, in->p, len);
    b[len] = 0;
    in->p += len;
    *n = len;
    return b;
}

static char *get_str(In *in)
{
    size_t n;
    return (char *) get_bytes(in, &n);
}

/* ---- collections ---- */
int kr_collections(char names[][64], int max)
{
    DIR *d = opendir(kr_dir());
    struct dirent *e;
    int n = 0;
    while (d && n < max && (e = readdir(d))) {
        size_t l = strlen(e->d_name);
        if (l > 3 && l - 3 < 64 && !strcmp(e->d_name + l - 3, ".kr")) {
            memcpy(names[n], e->d_name, l - 3);
            names[n++][l - 3] = 0;
        }
    }
    if (d)
        closedir(d);
    return n;
}

static int valid_name(const char *name)
{
    if (!*name || strlen(name) >= 64)
        return 0;
    for (const char *s = name; *s; s++)
        if (!((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == '_'))
            return 0;
    return 1;
}

int kr_save(const KrCollection *c)
{
    if (!MASTER || !valid_name(c->name))
        return 0;
    Buf o = { 0 };
    put_str(&o, c->label);
    put_u64(&o, c->created);
    put_u64(&o, c->modified);
    put_u32(&o, c->next_id);
    put_u32(&o, (uint32_t) c->n_items);
    for (int i = 0; i < c->n_items; i++) {
        const KrItem *it = &c->items[i];
        put_u32(&o, it->id);
        put_str(&o, it->label);
        put_str(&o, it->content_type);
        put_u64(&o, it->created);
        put_u64(&o, it->modified);
        put_u32(&o, (uint32_t) it->n_attrs);
        for (int k = 0; k < it->n_attrs; k++) {
            put_str(&o, it->attrs[k].key);
            put_str(&o, it->attrs[k].value);
        }
        put_bytes(&o, it->secret, it->secret_len);
    }
    if (o.bad) {
        kr_wipe(o.b, o.cap);
        free(o.b);
        return 0;
    }
    size_t total = 8 + 12 + o.len + 16;
    unsigned char *file = malloc(total), aad[8 + 64];
    memcpy(aad, MAGIC_COL, 8);
    size_t nl = strlen(c->name);
    memcpy(aad + 8, c->name, nl);
    int ok = file != NULL;
    if (ok) {
        memcpy(file, MAGIC_COL, 8);
        ok = RAND_bytes(file + 8, 12) == 1 &&
             seal(MASTER, file + 8, aad, 8 + nl, o.b, o.len, file + 20, file + 20 + o.len);
    }
    kr_wipe(o.b, o.cap);
    free(o.b);
    char name[80];
    snprintf(name, sizeof name, "%s.kr", c->name);
    ok = ok && write_file(name, file, total);
    free(file);
    return ok;
}

int kr_load(const char *name, KrCollection *out)
{
    memset(out, 0, sizeof *out);
    if (!MASTER || !valid_name(name))
        return 0;
    char fname[80];
    snprintf(fname, sizeof fname, "%s.kr", name);
    size_t len = 0;
    unsigned char *file = read_file(fname, &len);
    if (!file || len < 36 || memcmp(file, MAGIC_COL, 8)) {
        free(file);
        return 0;
    }
    size_t plen = len - 36;
    unsigned char *plain = malloc(plen + 1), aad[8 + 64];
    memcpy(aad, MAGIC_COL, 8);
    size_t nl = strlen(name);
    memcpy(aad + 8, name, nl);
    int ok = plain && open_sealed(MASTER, file + 8, aad, 8 + nl, file + 20, plen, file + 20 + plen, plain);
    free(file);
    if (!ok) {
        free(plain);
        return 0;
    }
    In in = { plain, plain + plen, 0 };
    snprintf(out->name, sizeof out->name, "%s", name);
    out->label = get_str(&in);
    out->created = get_u64(&in);
    out->modified = get_u64(&in);
    out->next_id = get_u32(&in);
    uint32_t n = get_u32(&in);
    for (uint32_t i = 0; i < n && !in.bad; i++) {
        KrItem *it = kr_add_item(out);
        if (!it) {
            in.bad = 1;
            break;
        }
        it->id = get_u32(&in);
        it->label = get_str(&in);
        it->content_type = get_str(&in);
        it->created = get_u64(&in);
        it->modified = get_u64(&in);
        uint32_t na = get_u32(&in);
        for (uint32_t k = 0; k < na && !in.bad; k++) {
            char *key = get_str(&in), *value = get_str(&in);
            if (key && value)
                kr_set_attr(it, key, value);
            free(key);
            free(value);
        }
        it->secret = get_bytes(&in, &it->secret_len);
    }
    kr_wipe(plain, plen);
    free(plain);
    if (in.bad) {
        kr_free(out);
        return 0;
    }
    return 1;
}

int kr_remove(const char *name)
{
    if (!valid_name(name))
        return 0;
    char fname[80], p[1200];
    snprintf(fname, sizeof fname, "%s.kr", name);
    file_path(fname, p, sizeof p);
    return unlink(p) == 0;
}

/* ---- items ---- */
KrItem *kr_add_item(KrCollection *c)
{
    KrItem *n = realloc(c->items, (size_t) (c->n_items + 1) * sizeof *n);
    if (!n)
        return NULL;
    c->items = n;
    KrItem *it = &c->items[c->n_items++];
    memset(it, 0, sizeof *it);
    return it;
}

void kr_set_attr(KrItem *it, const char *key, const char *value)
{
    for (int i = 0; i < it->n_attrs; i++)
        if (!strcmp(it->attrs[i].key, key)) {
            free(it->attrs[i].value);
            it->attrs[i].value = strdup(value);
            return;
        }
    KrAttr *n = realloc(it->attrs, (size_t) (it->n_attrs + 1) * sizeof *n);
    if (!n)
        return;
    it->attrs = n;
    it->attrs[it->n_attrs].key = strdup(key);
    it->attrs[it->n_attrs].value = strdup(value);
    it->n_attrs++;
}

const char *kr_get_attr(const KrItem *it, const char *key)
{
    for (int i = 0; i < it->n_attrs; i++)
        if (!strcmp(it->attrs[i].key, key))
            return it->attrs[i].value;
    return NULL;
}

void kr_item_free(KrItem *it)
{
    free(it->label);
    free(it->content_type);
    for (int i = 0; i < it->n_attrs; i++) {
        free(it->attrs[i].key);
        free(it->attrs[i].value);
    }
    free(it->attrs);
    if (it->secret) {
        kr_wipe(it->secret, it->secret_len);
        free(it->secret);
    }
    memset(it, 0, sizeof *it);
}

void kr_free(KrCollection *c)
{
    for (int i = 0; i < c->n_items; i++)
        kr_item_free(&c->items[i]);
    free(c->items);
    free(c->label);
    memset(c, 0, sizeof *c);
}
