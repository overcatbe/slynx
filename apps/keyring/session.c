/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Sessions, as the Secret Service specification has them.
 *
 *   plain                                 the secret as it is (the bus is the user's own anyway)
 *   dh-ietf1024-sha256-aes128-cbc-pkcs7   what libsecret asks for first: Diffie-Hellman over the
 *                                         1024-bit MODP group of RFC 2409 (Oakley group 2, g = 2);
 *                                         the shared secret, padded to the prime's 128 bytes,
 *                                         through HKDF-SHA256 (no salt, no info) gives an AES-128
 *                                         key; each secret then goes AES-128-CBC with PKCS#7
 *                                         padding, its random IV sent as "parameters".
 * OpenSSL's libcrypto does the arithmetic: 3.0's calls, or with OpenSSL 1.1.1 (SLYNX_OPENSSL11,
 * Slackware 15.0) its own DH_ and EVP_PKEY_HKDF ones, the same steps and the same result. */
#include "session.h"
#include "store.h"
#include <openssl/dh.h>
#include <openssl/evp.h>
#include <openssl/kdf.h>
#include <openssl/rand.h>
#ifndef SLYNX_OPENSSL11
#include <openssl/core_names.h>
#include <openssl/param_build.h>
#endif
#include <stdlib.h>
#include <string.h>

static const char *PRIME =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DD"
    "EF9519B3CD3A431B302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7ED"
    "EE386BFB5A899FA5AE9F24117C4B1FE649286651ECE65381FFFFFFFFFFFFFFFF";

#ifdef SLYNX_OPENSSL11
/* OpenSSL 1.1.1: the group set by hand, our key made, theirs checked by DH_compute_key_padded (out
 * of range: refused), the shared secret padded to 128 bytes; HKDF through EVP_PKEY_HKDF */
int kr_session_dh(KrSession *s, const unsigned char *their, size_t their_len, unsigned char **out, size_t *out_len)
{
    *out = NULL;
    if (!their_len || their_len > 128)
        return 0;
    DH *dh = DH_new();
    BIGNUM *p = NULL, *g = BN_new(), *peer = BN_bin2bn(their, (int) their_len, NULL);
    BN_hex2bn(&p, PRIME);
    if (g)
        BN_set_word(g, 2);
    int ok = dh && p && g && peer && DH_set0_pqg(dh, p, NULL, g) == 1;
    if (ok)
        p = g = NULL;                   /* the DH has them now */
    ok = ok && DH_generate_key(dh) == 1;
    unsigned char shared[128], key[16];
    ok = ok && DH_compute_key_padded(shared, peer, dh) == (int) sizeof shared;
    if (ok) {                           /* HKDF-SHA256, no salt, no info: 16 bytes */
        EVP_PKEY_CTX *kc = EVP_PKEY_CTX_new_id(EVP_PKEY_HKDF, NULL);
        size_t kl = sizeof key;
        ok = kc && EVP_PKEY_derive_init(kc) == 1 && EVP_PKEY_CTX_set_hkdf_md(kc, EVP_sha256()) == 1 &&
             EVP_PKEY_CTX_set1_hkdf_key(kc, shared, (int) sizeof shared) == 1 && EVP_PKEY_derive(kc, key, &kl) == 1 &&
             kl == sizeof key;
        EVP_PKEY_CTX_free(kc);
    }
    if (ok) {                           /* ours, as plain big-endian bytes */
        const BIGNUM *y = NULL;
        DH_get0_key(dh, &y, NULL);
        ok = y != NULL;
        if (ok) {
            *out_len = (size_t) BN_num_bytes(y);
            *out = malloc(*out_len);
            ok = *out && BN_bn2bin(y, *out) > 0;
        }
    }
    if (ok) {
        s->encrypted = 1;
        memcpy(s->key, key, sizeof key);
    }
    kr_wipe(shared, sizeof shared);
    kr_wipe(key, sizeof key);
    BN_free(p);
    BN_free(g);
    BN_free(peer);
    DH_free(dh);
    return ok;
}
#else
/* a DH key over the group: params only, or with a public key (theirs) */
static EVP_PKEY *dh_key(const unsigned char *pub, size_t pub_len)
{
    BIGNUM *p = NULL, *g = BN_new(), *y = NULL;
    BN_hex2bn(&p, PRIME);
    BN_set_word(g, 2);
    OSSL_PARAM_BLD *b = OSSL_PARAM_BLD_new();
    OSSL_PARAM_BLD_push_BN(b, OSSL_PKEY_PARAM_FFC_P, p);
    OSSL_PARAM_BLD_push_BN(b, OSSL_PKEY_PARAM_FFC_G, g);
    if (pub) {
        y = BN_bin2bn(pub, (int) pub_len, NULL);
        OSSL_PARAM_BLD_push_BN(b, OSSL_PKEY_PARAM_PUB_KEY, y);
    }
    OSSL_PARAM *params = OSSL_PARAM_BLD_to_param(b);
    EVP_PKEY_CTX *ctx = EVP_PKEY_CTX_new_from_name(NULL, "DH", NULL);
    EVP_PKEY *key = NULL;
    if (ctx && params && EVP_PKEY_fromdata_init(ctx) == 1)
        EVP_PKEY_fromdata(ctx, &key, pub ? EVP_PKEY_PUBLIC_KEY : EVP_PKEY_KEY_PARAMETERS, params);
    EVP_PKEY_CTX_free(ctx);
    OSSL_PARAM_free(params);
    OSSL_PARAM_BLD_free(b);
    BN_free(p);
    BN_free(g);
    BN_free(y);
    return key;
}

int kr_session_dh(KrSession *s, const unsigned char *their, size_t their_len, unsigned char **out, size_t *out_len)
{
    *out = NULL;
    if (!their_len || their_len > 128)
        return 0;
    EVP_PKEY *params = dh_key(NULL, 0), *mine = NULL, *peer = dh_key(their, their_len);
    EVP_PKEY_CTX *kg = params ? EVP_PKEY_CTX_new_from_pkey(NULL, params, NULL) : NULL;
    int ok = kg && peer && EVP_PKEY_keygen_init(kg) == 1 && EVP_PKEY_keygen(kg, &mine) == 1;
    EVP_PKEY_CTX_free(kg);
    unsigned char shared[128], key[16];
    size_t shared_len = sizeof shared;
    if (ok) {
        EVP_PKEY_CTX *d = EVP_PKEY_CTX_new_from_pkey(NULL, mine, NULL);
        ok = d && EVP_PKEY_derive_init(d) == 1 && EVP_PKEY_CTX_set_dh_pad(d, 1) == 1 &&
             EVP_PKEY_derive_set_peer(d, peer) == 1 && EVP_PKEY_derive(d, shared, &shared_len) == 1 &&
             shared_len == 128;
        EVP_PKEY_CTX_free(d);
    }
    if (ok) {                           /* HKDF-SHA256, no salt, no info: 16 bytes */
        EVP_KDF *kdf = EVP_KDF_fetch(NULL, "HKDF", NULL);
        EVP_KDF_CTX *kc = kdf ? EVP_KDF_CTX_new(kdf) : NULL;
        EVP_KDF_free(kdf);
        OSSL_PARAM p[] = {
            OSSL_PARAM_construct_utf8_string(OSSL_KDF_PARAM_DIGEST, "SHA256", 0),
            OSSL_PARAM_construct_octet_string(OSSL_KDF_PARAM_KEY, shared, shared_len),
            OSSL_PARAM_construct_end(),
        };
        ok = kc && EVP_KDF_derive(kc, key, sizeof key, p) == 1;
        EVP_KDF_CTX_free(kc);
    }
    if (ok) {                           /* ours, as plain big-endian bytes */
        BIGNUM *y = NULL;
        ok = EVP_PKEY_get_bn_param(mine, OSSL_PKEY_PARAM_PUB_KEY, &y) == 1;
        if (ok) {
            *out_len = (size_t) BN_num_bytes(y);
            *out = malloc(*out_len);
            ok = *out && BN_bn2bin(y, *out) > 0;
        }
        BN_free(y);
    }
    if (ok) {
        s->encrypted = 1;
        memcpy(s->key, key, sizeof key);
    }
    kr_wipe(shared, sizeof shared);
    kr_wipe(key, sizeof key);
    EVP_PKEY_free(params);
    EVP_PKEY_free(mine);
    EVP_PKEY_free(peer);
    return ok;
}
#endif

int kr_session_encode(const KrSession *s, const unsigned char *secret, size_t len, unsigned char **params,
                      size_t *params_len, unsigned char **value, size_t *value_len)
{
    *params = NULL, *params_len = 0;
    if (!s->encrypted) {
        *value = malloc(len ? len : 1);
        if (!*value)
            return 0;
        memcpy(*value, secret, len);
        *value_len = len;
        return 1;
    }
    unsigned char *iv = malloc(16), *out = malloc(len + 16);
    int n1 = 0, n2 = 0;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int ok = iv && out && c && RAND_bytes(iv, 16) == 1 &&
             EVP_EncryptInit_ex(c, EVP_aes_128_cbc(), NULL, s->key, iv) == 1 &&   /* PKCS#7 is OpenSSL's default */
             EVP_EncryptUpdate(c, out, &n1, secret, (int) len) == 1 && EVP_EncryptFinal_ex(c, out + n1, &n2) == 1;
    EVP_CIPHER_CTX_free(c);
    if (!ok) {
        free(iv);
        free(out);
        return 0;
    }
    *params = iv, *params_len = 16;
    *value = out, *value_len = (size_t) (n1 + n2);
    return 1;
}

int kr_session_decode(const KrSession *s, const unsigned char *params, size_t params_len, const unsigned char *value,
                      size_t value_len, unsigned char **secret, size_t *len)
{
    /* one byte more than the secret, a 0: the NetworkManager agent hands secrets on as strings, and
     * one stored over D-Bus would run on into whatever lies behind it (items read from disk have it
     * already) */
    if (!s->encrypted) {
        *secret = malloc(value_len + 1);
        if (!*secret)
            return 0;
        memcpy(*secret, value, value_len);
        (*secret)[value_len] = 0;
        *len = value_len;
        return 1;
    }
    if (params_len != 16 || value_len == 0 || value_len % 16)
        return 0;
    unsigned char *out = malloc(value_len + 1);
    int n1 = 0, n2 = 0;
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int ok = out && c && EVP_DecryptInit_ex(c, EVP_aes_128_cbc(), NULL, s->key, params) == 1 &&
             EVP_DecryptUpdate(c, out, &n1, value, (int) value_len) == 1 && EVP_DecryptFinal_ex(c, out + n1, &n2) == 1;
    EVP_CIPHER_CTX_free(c);
    if (!ok) {
        if (out)
            kr_wipe(out, value_len);
        free(out);
        return 0;
    }
    out[n1 + n2] = 0;
    *secret = out;
    *len = (size_t) (n1 + n2);
    return 1;
}
