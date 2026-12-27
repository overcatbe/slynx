/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxdroid: its parts */
#ifndef SLYNX_DROID_H
#define SLYNX_DROID_H
#include <openssl/ssl.h>
#include <stddef.h>

#define DROID_PORT 7870
#define KEY_HEX 64                  /* a phone's key and a pairing code: 32 random bytes, in hex */
#define PAIR_S 300                  /* a pairing code is good that long */

/* keys.c: the paired phones, the pairing code, the certificate */
int keys_dir(char *out, size_t n, const char *file);        /* ~/.config/slynx/slynxdroid/FILE, the folder made; 0 no */
int keys_code_new(char code[KEY_HEX + 1]);                  /* a new pairing code; the one before is void */
void keys_code_void(void);                                  /* the window with it was closed */
int keys_pair(const char *code, const char *name, char key[KEY_HEX + 1]);   /* 1: the phone's key; the code is used up */
int keys_ok(const char *key);                               /* is it a paired phone's */
void keys_seen(const char *key);                            /* that phone is connected now */
void keys_serving(void);                                    /* the server runs, as long as this process lives */
int keys_served(void);                                      /* does one */
int keys_changed(void);                                     /* a phone more or less since the last call */
int keys_list(int json);                                    /* --phones, to stdout */
int keys_remove(const char *id);                            /* by the id --phones shows */
int keys_cert(SSL_CTX *ctx, const char *const *addr, int n);    /* made the first time, for these addresses */

/* http.c: one request out of what came */
typedef struct {
    char method[8], path[256], host[80], origin[96], type[64], key[KEY_HEX + 1];
    size_t body, len;               /* where the body starts, its length */
} Request;
int http_parse(const char *in, size_t n, Request *r);       /* 1 whole, 0 more to come, -400 … a refusal */
#endif
