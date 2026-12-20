/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvault's file: your passwords, in one file, opened by one master password (vault.c says how
 * it's made). Nothing here draws: slynxvault's window (main.c) and the imports use it. */
#ifndef SLYNX_VAULT_H
#define SLYNX_VAULT_H

#include <stddef.h>
#include <stdint.h>

#define VAULT_MAX_TEXT (1 << 20)        /* one field, in bytes: vault_save refuses longer ones */
#define VAULT_MIN_PASSWORD 12           /* characters, for a new master password (Argon2id or not) */

typedef struct {
    char *key;                          /* "name", "user", "password", "url", "notes", or any other */
    char *value;
} VaultField;

typedef struct {
    VaultField *f;
    int n;
    uint64_t created, modified;         /* seconds since 1970 */
} VaultEntry;

typedef struct {
    char path[1024];
    int open;
    unsigned char key[32];              /* from the master password: only while it's open */
    unsigned char salt[16];
    uint32_t t_cost, m_cost, lanes;     /* the Argon2id it was made with (kept in its header) */
    VaultEntry *e;
    int n;
    long long stamp[3];                 /* the file as it was read or written: inode, size, mtime (ns) */
} Vault;

const char *vault_default_path(void);  /* $SLYNX_VAULT, or ~/.local/share/slynx/vault/vault */
int vault_exists(const char *path);
/* 1: done; 0: the password didn't open it, or the file was changed; -1: it can't be read/written */
int vault_create(Vault *v, const char *path, const char *password);   /* new and empty, saved */
int vault_open(Vault *v, const char *path, const char *password);
int vault_save(Vault *v);
int vault_change_password(Vault *v, const char *password);            /* a new salt, saved */
void vault_close(Vault *v);            /* everything wiped from memory */
int vault_export(const Vault *v, const char *path, const char *password);   /* a copy under its own password */
/* written by someone else since (slynxsys imported into it)? Then read it anew with the key it has:
 * vault_reload 1 ok, 0 it no longer opens with that key (a new master password: lock, open again) */
int vault_changed(const Vault *v);
int vault_reload(Vault *v);

VaultEntry *vault_add(Vault *v);       /* a new, empty entry at the end (created = now) */
void vault_remove(Vault *v, int i);
int vault_find(const Vault *v, const char *name);       /* by "name"; -1 none */
const char *vault_get(const VaultEntry *e, const char *key);   /* NULL: no such field */
void vault_set(VaultEntry *e, const char *key, const char *value);   /* NULL or "": the field goes */
void vault_sort(Vault *v);             /* by name, upper and lower case alike */

#endif
