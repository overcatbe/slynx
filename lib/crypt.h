/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* libslynx's cryptography (crypt.c), on its own: slynx.h includes it, and the PAM module, which
 * never links libslynx (it runs inside login and sshd), builds crypt.c with just this. */
#ifndef SLYNX_CRYPT_H
#define SLYNX_CRYPT_H

#include <stddef.h>
#include <stdint.h>

/* cryptography (crypt.c, through libcrypto): Argon2id makes a 32-byte key from a password (t_cost
 * passes over m_cost_kib KiB, lanes); AES-256-GCM seals len bytes into out (as long) + a 16-byte tag,
 * aad authenticated but not encrypted, and opens them again only with the right key and nothing
 * changed (else 0, out wiped). A nonce is never used twice with one key: take 12 random bytes. */
int sx_argon2id(const char *pw, size_t pw_len, const unsigned char salt[16], uint32_t t_cost, uint32_t m_cost_kib,
                uint32_t lanes, unsigned char key[32]);
int sx_seal(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t aad_len,
            const unsigned char *in, size_t len, unsigned char *out, unsigned char tag[16]);
int sx_unseal(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t aad_len,
              const unsigned char *in, size_t len, const unsigned char tag[16], unsigned char *out);
int sx_random(void *buf, size_t n);             /* 1: filled from the system's random source */
void sx_wipe(void *p, size_t n);
int sx_password(char *out, int len);           /* len random characters (out: len + 1), none favoured */                /* zeroed, and the compiler can't skip it */

#endif
