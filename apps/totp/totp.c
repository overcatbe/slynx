/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The phone code: TOTP (RFC 6238 on HOTP, RFC 4226), HMAC-SHA1, 6 digits, a new one every 30 s;
 * what Google Authenticator, Aegis, FreeOTP and 2FAS make from the same secret.
 *
 *   /etc/slynx/totp/            root's: no one else may write in it (0711: whether a user has a
 *                               code may be seen, nothing more)
 *   /etc/slynx/totp/USER        root's alone (0600), never in the user's home (PAM reads it as
 *                               root, a home is the user's to fill with links; and an encrypted
 *                               home isn't there yet when the code is asked):
 *
 *       slynx-totp 1
 *       secret BASE32           the shared secret, 20 random bytes
 *       last STEP               the 30 s step the last good code was for: it and older ones are
 *                               never taken again (a code someone saw you type is spent)
 *       fails STEP N            N wrong codes in that step: TOTP_TRIES and the rest of the step
 *                               isn't looked at (no lockout: a stranger can't lock you out)
 *       rescue SALT SHA256      a one-time rescue code (8 digits), only its salted hash; gone
 *                               once used
 *
 * Anything odd about the folder or the file (a link, someone else's, readable by others, a line
 * that isn't one of these) and it isn't trusted: the login fails, it never lets one through.
 * Codes are compared in constant time, all of the window, never stopping at the first. */
#define _GNU_SOURCE
#include "totp.h"
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/random.h>
#include <sys/stat.h>
#include <unistd.h>

/* a login name: what useradd takes, nothing that could be a path */
int totp_name_ok(const char *u)
{
    size_t n = u ? strlen(u) : 0;
    if (n == 0 || n > 32 || !(islower((unsigned char) u[0]) || u[0] == '_'))
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!(islower((unsigned char) u[i]) || isdigit((unsigned char) u[i]) || u[i] == '_' || u[i] == '-' ||
              u[i] == '.'))
            return 0;
    return 1;
}

/* HOTP (RFC 4226): HMAC-SHA1 of the 8-byte step, dynamic truncation, 6 digits */
int totp_code(const unsigned char *key, size_t klen, long long step)
{
    unsigned char msg[8], md[EVP_MAX_MD_SIZE];
    unsigned int mdlen = 0;
    for (int i = 7; i >= 0; i--, step >>= 8)
        msg[i] = (unsigned char) (step & 0xff);
    if (!HMAC(EVP_sha1(), key, (int) klen, msg, sizeof msg, md, &mdlen) || mdlen != 20)
        return -1;
    int o = md[19] & 0x0f;
    unsigned long bin = ((unsigned long) (md[o] & 0x7f) << 24) | ((unsigned long) md[o + 1] << 16) |
                        ((unsigned long) md[o + 2] << 8) | md[o + 3];
    OPENSSL_cleanse(md, sizeof md);
    return (int) (bin % 1000000);
}

static const char B32[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";

/* base32 without padding (what otpauth:// links carry); 1 when it fit */
int totp_b32(const unsigned char *in, size_t n, char *out, size_t on)
{
    size_t k = 0;
    unsigned int buf = 0;
    int bits = 0;
    for (size_t i = 0; i < n; i++) {
        buf = (buf << 8) | in[i];
        bits += 8;
        while (bits >= 5) {
            if (k + 1 >= on)
                return 0;
            out[k++] = B32[(buf >> (bits - 5)) & 31];
            bits -= 5;
        }
    }
    if (bits > 0) {
        if (k + 1 >= on)
            return 0;
        out[k++] = B32[(buf << (5 - bits)) & 31];
    }
    out[k] = 0;
    return 1;
}

int totp_b32_decode(const char *in, unsigned char *out, size_t max)
{
    size_t k = 0;
    unsigned int buf = 0;
    int bits = 0;
    for (const char *p = in; *p; p++) {
        const char *c = strchr(B32, toupper((unsigned char) *p));
        if (!c || !*p)
            return -1;
        buf = (buf << 5) | (unsigned int) (c - B32);
        bits += 5;
        if (bits >= 8) {
            if (k >= max)
                return -1;
            out[k++] = (unsigned char) (buf >> (bits - 8));
            bits -= 8;
        }
    }
    return (int) k;
}

/* the folder: a real one, root's, nobody else may write in it; held locked (one login at a time
 * reads and writes "last" and "fails", so two at once can't both spend the same code) */
int totp_dir_open(const char *dir)
{
    int fd = open(dir, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    struct stat st;
    if (fd < 0)
        return -1;
    if (fstat(fd, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != 0 || (st.st_mode & 022) || flock(fd, LOCK_EX) != 0) {
        close(fd);
        return -1;
    }
    return fd;
}

static int hexok(const char *s, size_t n)
{
    if (strlen(s) != n)
        return 0;
    for (size_t i = 0; i < n; i++)
        if (!isxdigit((unsigned char) s[i]) || isupper((unsigned char) s[i]))
            return 0;
    return 1;
}

int totp_load(int dfd, const char *name, Totp *t)
{
    memset(t, 0, sizeof *t);
    if (!totp_name_ok(name))
        return -1;
    int fd = openat(dfd, name, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0)
        return errno == ENOENT ? 0 : -1;
    struct stat st;
    char buf[4097];
    ssize_t n = -1;
    if (fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_uid == 0 && !(st.st_mode & 077) && st.st_size < 4096)
        n = read(fd, buf, sizeof buf - 1);
    close(fd);
    if (n <= 0)
        return -1;
    buf[n] = 0;
    int ok = 1, first = 1;
    char *save = NULL;
    for (char *l = strtok_r(buf, "\n", &save); l && ok; l = strtok_r(NULL, "\n", &save)) {
        char a[80], b[80], c[80], extra[2];
        int k = sscanf(l, "%79s %79s %79s %1s", a, b, c, extra);
        if (first) {
            ok = k == 2 && !strcmp(a, "slynx-totp") && !strcmp(b, "1");
            first = 0;
        } else if (k == 2 && !strcmp(a, "secret")) {
            int len = totp_b32_decode(b, t->key, sizeof t->key);
            ok = len >= 10 && !t->klen;
            t->klen = len > 0 ? (size_t) len : 0;
        } else if (k == 2 && !strcmp(a, "last")) {
            ok = strspn(b, "0123456789") == strlen(b) && strlen(b) <= 15;
            t->last = atoll(b);
        } else if (k == 3 && !strcmp(a, "fails")) {
            ok = strspn(b, "0123456789") == strlen(b) && strlen(b) <= 15 && strspn(c, "0123456789") == strlen(c) &&
                 strlen(c) <= 3;
            t->fail_step = atoll(b);
            t->fails = atoi(c);
        } else if (k == 3 && !strcmp(a, "rescue") && t->n_rescue < TOTP_RESCUE && hexok(b, 32) && hexok(c, 64)) {
            snprintf(t->salt[t->n_rescue], sizeof t->salt[0], "%.32s", b);
            snprintf(t->hash[t->n_rescue], sizeof t->hash[0], "%.64s", c);
            t->n_rescue++;
        } else {
            ok = 0;
        }
    }
    OPENSSL_cleanse(buf, sizeof buf);
    if (!ok || first || !t->klen) {
        totp_wipe(t);
        return -1;
    }
    return 1;
}

int totp_save(int dfd, const char *name, const Totp *t)
{
    if (!totp_name_ok(name))
        return 0;
    char sec[128], tmp[64], out[1024];
    if (!totp_b32(t->key, t->klen, sec, sizeof sec))
        return 0;
    int k = snprintf(out, sizeof out, "slynx-totp 1\nsecret %s\nlast %lld\nfails %lld %d\n", sec, t->last, t->fail_step,
                     t->fails);
    for (int i = 0; i < t->n_rescue && k > 0 && (size_t) k < sizeof out; i++)
        k += snprintf(out + k, sizeof out - (size_t) k, "rescue %s %s\n", t->salt[i], t->hash[i]);
    OPENSSL_cleanse(sec, sizeof sec);
    if (k <= 0 || (size_t) k >= sizeof out)
        return 0;
    snprintf(tmp, sizeof tmp, ".new-%s", name);
    unlinkat(dfd, tmp, 0);
    int fd = openat(dfd, tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    int ok = fd >= 0 && fchmod(fd, 0600) == 0 && write(fd, out, (size_t) k) == k && fsync(fd) == 0;
    if (fd >= 0)
        close(fd);
    OPENSSL_cleanse(out, sizeof out);
    if (!ok || renameat(dfd, tmp, dfd, name) != 0) {
        unlinkat(dfd, tmp, 0);
        return 0;
    }
    fsync(dfd);
    return 1;
}

static void sha256_hex(const unsigned char *salt, size_t sn, const char *code, char out[65])
{
    unsigned char md[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_MD_CTX *c = EVP_MD_CTX_new();
    *out = 0;
    if (c && EVP_DigestInit_ex(c, EVP_sha256(), NULL) && EVP_DigestUpdate(c, salt, sn) &&
        EVP_DigestUpdate(c, code, strlen(code)) && EVP_DigestFinal_ex(c, md, &len) && len == 32)
        for (int i = 0; i < 32; i++)
            sprintf(out + 2 * i, "%02x", md[i]);
    EVP_MD_CTX_free(c);
}

static int unhex(const char *s, unsigned char *out, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned int v;
        if (sscanf(s + 2 * i, "%2x", &v) != 1)
            return 0;
        out[i] = (unsigned char) v;
    }
    return 1;
}

static void failed(Totp *t, long long step)
{
    if (t->fail_step != step) {
        t->fail_step = step;
        t->fails = 0;
    }
    if (t->fails < 999)
        t->fails++;
}

int totp_check(Totp *t, const char *input, long long now)
{
    char in[32];
    size_t n = 0;
    for (const char *p = input ? input : ""; *p && n < sizeof in - 1; p++)
        if (*p != ' ' && *p != '-')
            in[n++] = *p;
    in[n] = 0;
    long long step = now / TOTP_STEP;
    if (t->fail_step == step && t->fails >= TOTP_TRIES)
        return TOTP_SLOW;
    int digits = n > 0 && strspn(in, "0123456789") == n;
    int result = TOTP_WRONG;
    if (digits && n == 6) {
        long long good = 0;
        int seen_old = 0;
        for (long long s = step - TOTP_BACK; s <= step + TOTP_AHEAD; s++) {   /* all of them, always */
            char c[8];
            snprintf(c, sizeof c, "%06d", totp_code(t->key, t->klen, s));
            int same = CRYPTO_memcmp(c, in, 6) == 0;
            if (same && s > t->last && s > good)
                good = s;
            else if (same)
                seen_old = 1;
        }
        if (good) {
            t->last = good;
            result = TOTP_OK;
        } else if (seen_old) {
            result = TOTP_REPLAY;
        }
    } else if (digits && n == 8) {
        int hit = -1;
        for (int i = 0; i < t->n_rescue; i++) {
            unsigned char salt[16];
            char h[65];
            if (!unhex(t->salt[i], salt, sizeof salt))
                continue;
            sha256_hex(salt, sizeof salt, in, h);
            if (*h && CRYPTO_memcmp(h, t->hash[i], 64) == 0 && hit < 0)
                hit = i;
        }
        if (hit >= 0) {
            for (int i = hit; i + 1 < t->n_rescue; i++) {
                memcpy(t->salt[i], t->salt[i + 1], sizeof t->salt[0]);
                memcpy(t->hash[i], t->hash[i + 1], sizeof t->hash[0]);
            }
            t->n_rescue--;
            result = TOTP_OK;
        }
    }
    OPENSSL_cleanse(in, sizeof in);
    if (result == TOTP_OK)
        t->fails = 0;
    else
        failed(t, step);
    return result;
}

/* a uniform number below 10^8 from the kernel's randomness (rejection: no bias) */
static int rand8(unsigned long *v)
{
    for (int tries = 0; tries < 100; tries++) {
        unsigned int r;
        if (getrandom(&r, sizeof r, 0) != sizeof r)
            return 0;
        if (r < 4200000000u) {
            *v = r % 100000000u;
            return 1;
        }
    }
    return 0;
}

int totp_new(Totp *t, char *secret, size_t sn, char codes[TOTP_RESCUE][10])
{
    memset(t, 0, sizeof *t);
    if (getrandom(t->key, TOTP_KEY, 0) != TOTP_KEY)
        return 0;
    t->klen = TOTP_KEY;
    if (!totp_b32(t->key, t->klen, secret, sn))
        return 0;
    for (int i = 0; i < TOTP_RESCUE; i++) {
        unsigned long v;
        unsigned char salt[16];
        if (!rand8(&v) || getrandom(salt, sizeof salt, 0) != sizeof salt)
            return 0;
        snprintf(codes[i], 10, "%08lu", v);
        for (int k = 0; k < 16; k++)
            sprintf(t->salt[i] + 2 * k, "%02x", salt[k]);
        sha256_hex(salt, sizeof salt, codes[i], t->hash[i]);
        if (!*t->hash[i])
            return 0;
    }
    t->n_rescue = TOTP_RESCUE;
    return 1;
}

void totp_wipe(Totp *t)
{
    OPENSSL_cleanse(t, sizeof *t);
}
