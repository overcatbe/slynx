/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The phone code (TOTP, RFC 6238) for SSH logins with a password: shared by the PAM module
 * (pam_slynx_totp.c, at login) and slynx-roothelper (sshd.c, setting it up). See totp.c. */
#ifndef SLYNX_TOTP_H
#define SLYNX_TOTP_H
#include <stddef.h>

#define TOTP_DIR "/etc/slynx/totp"
#define TOTP_STEP 30                /* a new code every 30 s: what every app makes */
#define TOTP_BACK 3                 /* codes up to 3 steps old count too: about two minutes to type */
#define TOTP_AHEAD 1                /* and the next one (a phone clock a little ahead) */
#define TOTP_TRIES 3                /* wrong codes per 30 s, per user; then none is even looked at */
#define TOTP_RESCUE 5               /* one-time rescue codes (a lost phone abroad) */
#define TOTP_KEY 20                 /* the secret: 160 bits, as RFC 4226 recommends */

typedef struct {
    unsigned char key[64];
    size_t klen;
    long long last;                 /* the last step a code was used for: older ones never again */
    long long fail_step;            /* the step of the wrong tries counted in fails */
    int fails;
    int n_rescue;
    char salt[TOTP_RESCUE][33], hash[TOTP_RESCUE][65];   /* a rescue code: only its salted SHA-256 */
} Totp;

enum { TOTP_OK, TOTP_WRONG, TOTP_REPLAY, TOTP_SLOW };

int totp_name_ok(const char *user);
int totp_code(const unsigned char *key, size_t klen, long long step);  /* 0 … 999999, -1 on error */
int totp_b32(const unsigned char *in, size_t n, char *out, size_t on);
int totp_b32_decode(const char *in, unsigned char *out, size_t max);  /* bytes, -1: not base32 */
int totp_dir_open(const char *dir);                 /* the checked folder, locked; -1 */
int totp_load(int dfd, const char *name, Totp *t);  /* 1 read, 0 none there, -1 not one to trust */
int totp_save(int dfd, const char *name, const Totp *t);   /* 1 written */
int totp_check(Totp *t, const char *input, long long now); /* TOTP_*; t changed: save it */
int totp_new(Totp *t, char *secret, size_t sn, char codes[TOTP_RESCUE][10]);   /* 1 made */
void totp_wipe(Totp *t);
#endif
