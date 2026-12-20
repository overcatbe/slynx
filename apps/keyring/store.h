/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-keyring's store: the secrets on disk, encrypted (store.c). */
#ifndef KR_STORE_H
#define KR_STORE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    char *key, *value;
} KrAttr;

typedef struct {
    char *label;
    KrAttr *attrs;
    int n_attrs;
    unsigned char *secret;          /* the secret itself, as the program gave it */
    size_t secret_len;
    char *content_type;             /* "text/plain", "application/octet-stream" … */
    uint64_t created, modified;     /* seconds since 1970 */
    unsigned id;                    /* its number in the collection (its object path), kept */
} KrItem;

typedef struct {
    char name[64];                  /* the file and the object path: "login" */
    char *label;                    /* for people: "Login" */
    KrItem *items;
    int n_items;
    uint64_t created, modified;
    unsigned next_id;
} KrCollection;

/* the folder: ~/.local/share/slynx/keyring (or $SLYNX_KEYRING_DIR, for tests) */
const char *kr_dir(void);
/* the name of what waits in the user's kernel keyring for this store ("login": the password from
 * the login, "master": the open master key): "slynx-keyring:<what>:<the store's folder>", so two
 * stores (a test's and the real one) never take each other's */
const char *kr_kernel_name(const char *what);
int kr_exists(void);                                    /* a master key is there */
int kr_create(const char *password);                    /* a new master key, locked with it */
int kr_unlock(const char *password);                    /* 1: the master key is open (in memory) */
int kr_unlocked(void);
void kr_lock(void);                                     /* forget the master key */
int kr_change_password(const char *old_pw, const char *new_pw);
/* the open master key itself (32 bytes), to keep in the kernel keyring for the login; and back */
int kr_master_copy(unsigned char out[32]);
int kr_unlock_master(const unsigned char key[32]);   /* 1: it opens this store's collections */

int kr_collections(char names[][64], int max);          /* the collections there are */
int kr_load(const char *name, KrCollection *out);       /* 1 ok; 0 none or can't decrypt */
int kr_save(const KrCollection *c);                     /* encrypted, written whole, atomically */
int kr_there(const char *name);                          /* its file is there (readable or not): never made anew over it */
int kr_remove(const char *name);
void kr_free(KrCollection *c);

/* building items */
KrItem *kr_add_item(KrCollection *c);                   /* a new, empty one at the end */
void kr_item_free(KrItem *it);
void kr_set_attr(KrItem *it, const char *key, const char *value);
const char *kr_get_attr(const KrItem *it, const char *key);
void kr_wipe(void *p, size_t n);                        /* zeroes, so the compiler keeps it */

#endif
