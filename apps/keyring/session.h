/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* How a secret travels between a program and slynx-keyring (session.c). */
#ifndef KR_SESSION_H
#define KR_SESSION_H

#include <stddef.h>

typedef struct {
    int encrypted;                  /* 0 plain, 1 dh-ietf1024-sha256-aes128-cbc-pkcs7 */
    unsigned char key[16];          /* AES-128, agreed through Diffie-Hellman */
} KrSession;

/* the DH half: their public key in, ours out (*out malloc'ed, *out_len); 1 ok */
int kr_session_dh(KrSession *s, const unsigned char *their, size_t their_len, unsigned char **out, size_t *out_len);
/* a secret for sending: params (the IV, 16 bytes, or none) and the value; malloc'ed */
int kr_session_encode(const KrSession *s, const unsigned char *secret, size_t len, unsigned char **params,
                      size_t *params_len, unsigned char **value, size_t *value_len);
/* a secret that came: its value with params; *secret malloc'ed */
int kr_session_decode(const KrSession *s, const unsigned char *params, size_t params_len, const unsigned char *value,
                      size_t value_len, unsigned char **secret, size_t *len);

#endif
