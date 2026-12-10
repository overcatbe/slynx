/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The cryptography slynx's stores share (slynx-keyring's store, slynxvault): Argon2id to make a
 * key from a password (slow and memory-hard on purpose: every guess costs as much), AES-256-GCM
 * to seal and open (a wrong key or one changed byte and nothing opens), and random bytes. All of
 * it through OpenSSL's libcrypto (3.2 or newer: Argon2 came with it). With OpenSSL 1.1.1
 * (SLYNX_OPENSSL11, Slackware 15.0) Argon2id comes from libargon2, the reference code: the same
 * password and settings give the same key, byte for byte, so a keyring or vault made there opens
 * after an upgrade and the other way round. Nothing here is our own cryptography: only the calls,
 * in one place. Built with -Dkeyring=disabled: no Argon2id, sx_argon2id says no, and nothing that
 * needs it is there. */
#include "crypt.h"

#if defined(SLYNX_OPENSSL11)
#include <argon2.h>
#elif !defined(SLYNX_NO_KEYRING)
#include <openssl/core_names.h>
#include <openssl/kdf.h>
#include <openssl/params.h>
#endif
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <string.h>

int sx_argon2id(const char *pw, size_t pw_len, const unsigned char salt[16], uint32_t t_cost, uint32_t m_cost_kib,
                uint32_t lanes, unsigned char key[32])
{
#ifdef SLYNX_NO_KEYRING
    (void) pw, (void) pw_len, (void) salt, (void) t_cost, (void) m_cost_kib, (void) lanes, (void) key;
    return 0;                           /* built without the keyring: no Argon2id */
#elif defined(SLYNX_OPENSSL11)
    /* the reference code; version 0x13 as OpenSSL's, lanes as given (threads don't change the key) */
    return argon2id_hash_raw(t_cost, m_cost_kib, lanes, pw, pw_len, salt, 16, key, 32) == ARGON2_OK;
#else
    EVP_KDF *kdf = EVP_KDF_fetch(NULL, "ARGON2ID", NULL);
    if (!kdf)
        return 0;
    EVP_KDF_CTX *ctx = EVP_KDF_CTX_new(kdf);
    EVP_KDF_free(kdf);
    if (!ctx)
        return 0;
    OSSL_PARAM params[] = {
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_PASSWORD, (void *) pw, pw_len),
        OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_SALT, (void *) salt, 16),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ITER, &t_cost),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_MEMCOST, &m_cost_kib),
        OSSL_PARAM_construct_uint32(OSSL_KDF_PARAM_ARGON2_LANES, &lanes),
        OSSL_PARAM_construct_end(),
    };
    int ok = EVP_KDF_derive(ctx, key, 32, params) == 1;
    EVP_KDF_CTX_free(ctx);
    return ok;
#endif
}

int sx_seal(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t aad_len,
            const unsigned char *in, size_t len, unsigned char *out, unsigned char tag[16])
{
    if (len > 0x7fffffff || aad_len > 0x7fffffff)
        return 0;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int n, ok = c && EVP_EncryptInit_ex(c, EVP_aes_256_gcm(), NULL, key, nonce) == 1 &&
                EVP_EncryptUpdate(c, NULL, &n, aad, (int) aad_len) == 1 &&
                (len == 0 || EVP_EncryptUpdate(c, out, &n, in, (int) len) == 1) &&
                EVP_EncryptFinal_ex(c, out + len, &n) == 1 &&
                EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_GET_TAG, 16, tag) == 1;
    EVP_CIPHER_CTX_free(c);
    return ok;
}

int sx_unseal(const unsigned char key[32], const unsigned char nonce[12], const unsigned char *aad, size_t aad_len,
              const unsigned char *in, size_t len, const unsigned char tag[16], unsigned char *out)
{
    if (len > 0x7fffffff || aad_len > 0x7fffffff)
        return 0;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int n, ok = c && EVP_DecryptInit_ex(c, EVP_aes_256_gcm(), NULL, key, nonce) == 1 &&
                EVP_DecryptUpdate(c, NULL, &n, aad, (int) aad_len) == 1 &&
                (len == 0 || EVP_DecryptUpdate(c, out, &n, in, (int) len) == 1) &&
                EVP_CIPHER_CTX_ctrl(c, EVP_CTRL_GCM_SET_TAG, 16, (void *) tag) == 1 &&
                EVP_DecryptFinal_ex(c, out + len, &n) == 1;    /* the tag: right key, untouched data */
    EVP_CIPHER_CTX_free(c);
    if (!ok && len)
        OPENSSL_cleanse(out, len);      /* half-opened garbage never stays around */
    return ok;
}

int sx_random(void *buf, size_t n)
{
    return n <= 0x7fffffff && RAND_bytes(buf, (int) n) == 1;
}

void sx_wipe(void *p, size_t n)
{
    if (p && n)
        OPENSSL_cleanse(p, n);
}

/* a password of len characters (out has len + 1): letters, digits and - _ . ! + = (the ones every
 * site takes), each one as likely as any other: random bytes that would favour some are thrown
 * away, not folded in (a plain % would). 68 characters: about 6 bits each, 20 of them ~120 bits */
int sx_password(char *out, int len)
{
    static const char ABC[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.!+=";
    const unsigned n = sizeof ABC - 1, limit = 256 - 256 % n;   /* 256 - 52 = 204: below it, even */
    int got = 0;
    unsigned char r[64];
    while (got < len) {
        if (!sx_random(r, sizeof r)) {
            sx_wipe(out, (size_t) got);
            out[0] = 0;
            return 0;
        }
        for (size_t i = 0; i < sizeof r && got < len; i++)
            if (r[i] < limit)
                out[got++] = ABC[r[i] % n];
    }
    out[len] = 0;
    sx_wipe(r, sizeof r);
    return 1;
}
