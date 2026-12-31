/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Programs' own saved passwords, read only, from copies (a program may be running and hold its own):
 *
 *   Chromium family  ~/.config/<its folder>/<profile>/Login Data (SQLite; Opera's without a profile
 *                    folder): origin_url, username_value, password_value, date_last_used. "v11"
 *                    passwords: AES-128-CBC, key PBKDF2-SHA1(the secret it keeps in the keyring,
 *                    "saltysalt", 1), IV 16 spaces; "v10": the same with "peanuts". The secret:
 *                    Chromium's by its attributes (application = chromium / chrome), the others by
 *                    their item's label ("Brave Safe Storage" …)
 *   Mozilla family   a profile's key4.db (SQLite) and logins.json, as NSS keeps them: metaData's
 *                    'password' row (item1 the global salt, item2 the encrypted "password-check"),
 *                    nssPrivate's a11 (the key, encrypted) whose a102 is f8000000…01. Both are PBES2
 *                    (PBKDF2-HMAC-SHA256 of SHA1(salt + primary password), AES-256-CBC, the IV 04 0e +
 *                    its 14 bytes) or, in old profiles, pbeWithSha1AndTripleDES-CBC. The key comes out
 *                    as 3DES (24 bytes) or AES-256 (32); each login's user and password are base64
 *                    DER: key id, cipher (des-ede3-cbc or aes-256-cbc) and IV, the encrypted bytes
 *   keyring          every item the Secret Service gives: its label, a user if it names one, the secret
 *
 * Every secret lives in memory only as long as the window shows it; saved_wipe zeroes it. */
#define _GNU_SOURCE
#include "savedpw.h"
#include "slynx.h"
#include "json.h"
#include <dirent.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

static void add(SavedLogin *out, int max, int *n, const char *site, const char *user, const char *pw, time_t used)
{
    if (*n >= max)
        return;
    SavedLogin *l = &out[(*n)++];
    snprintf(l->site, sizeof l->site, "%s", site ? site : "");
    snprintf(l->user, sizeof l->user, "%s", user ? user : "");
    snprintf(l->password, sizeof l->password, "%s", pw ? pw : "");
    l->used = used;
}

/* a file copied where only we read it (the program may hold the original locked) */
static int copy_of(const char *from, char *tmpl)
{
    int in = open(from, O_RDONLY);
    if (in < 0)
        return 0;
    int fd = mkstemp(tmpl);
    if (fd < 0) {
        close(in);
        return 0;
    }
    char buf[65536];
    ssize_t k;
    int ok = 1;
    while ((k = read(in, buf, sizeof buf)) > 0)
        if (write(fd, buf, (size_t) k) != k)
            ok = 0;
    close(in);
    close(fd);
    if (!ok)
        unlink(tmpl);
    return ok;
}

static int is_file(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISREG(st.st_mode);
}

/* ---- the Chromium family ---- */
static const struct {
    const char *name, *folder, *brand;
} CHROMIUMS[] = {
    { "Chromium", "chromium", "Chromium" },
    { "Google Chrome", "google-chrome", "Chrome" },
    { "Brave", "BraveSoftware/Brave-Browser", "Brave" },
    { "Vivaldi", "vivaldi", "Vivaldi" },
    { "Opera", "opera", "Opera" },
    { "Microsoft Edge", "microsoft-edge", "Edge" },
};

/* its profiles' Login Data files: Default, Profile N; Opera keeps its in the folder itself */
static int login_files(const char *dir, char files[][700], int max)
{
    int n = 0;
    char p[700];
    snprintf(p, sizeof p, "%s/Login Data", dir);
    if (is_file(p))
        snprintf(files[n++], 700, "%s", p);
    DIR *d = opendir(dir);
    if (!d)
        return n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (strcmp(e->d_name, "Default") && strncmp(e->d_name, "Profile ", 8))
            continue;
        if (snprintf(p, sizeof p, "%s/%s/Login Data", dir, e->d_name) < (int) sizeof p && is_file(p))
            snprintf(files[n++], 700, "%s", p);
    }
    closedir(d);
    return n;
}

/* the secret it keeps in the keyring: Chromium's by its attributes, the others' by their label */
static int brand_secret(const char *brand, char *out, size_t n)
{
    *out = 0;
    if (!strcmp(brand, "Chromium") || !strcmp(brand, "Chrome")) {
        const char *const a[] = { "application", !strcmp(brand, "Chromium") ? "chromium" : "chrome", NULL };
        if (sx_secret_get(a, out, n))
            return 1;
    }
    SxSecretItem *it = calloc(512, sizeof *it);
    int k = it ? sx_secret_list(it, 512) : 0, found = 0;
    for (int i = 0; i < k && !found; i++)
        if (it[i].secret && it[i].text && strstr(it[i].label, "Safe Storage") && strcasestr(it[i].label, brand)) {
            snprintf(out, n, "%.*s", (int) it[i].len, it[i].secret);
            found = 1;
        }
    if (it)
        sx_secret_list_free(it, k);
    free(it);
    return found;
}

static int chromium_plain(const unsigned char *in, int n, const unsigned char k10[16], const unsigned char k11[16],
                          int has11, char *out, size_t on)
{
    *out = 0;
    if (n < 3 + 16 || in[0] != 'v' || in[1] != '1' || (in[2] != '0' && in[2] != '1') || (in[2] == '1' && !has11))
        return 0;
    unsigned char iv[16], buf[2048];
    memset(iv, ' ', 16);
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int l1 = 0, l2 = 0;
    int ok = n - 3 <= (int) sizeof buf - 32 &&
             EVP_DecryptInit_ex(c, EVP_aes_128_cbc(), NULL, in[2] == '1' ? k11 : k10, iv) == 1 &&
             EVP_DecryptUpdate(c, buf, &l1, in + 3, n - 3) == 1 && EVP_DecryptFinal_ex(c, buf + l1, &l2) == 1;
    EVP_CIPHER_CTX_free(c);
    if (!ok)
        return 0;
    int len = l1 + l2, start = 0;
    if (len > 32) {                     /* newer ones put a 32-byte hash in front: not text, it goes */
        int odd = 0;
        for (int i = 0; i < 32; i++)
            odd += buf[i] < 0x20 || buf[i] >= 0x7f;
        if (odd > 4)
            start = 32;
    }
    snprintf(out, on, "%.*s", len - start, (char *) buf + start);
    explicit_bzero(buf, sizeof buf);
    return 1;
}

static int read_chromium(const SavedSource *s, SavedLogin *out, int max, int *n, char *msg, size_t len)
{
    char secret[512];
    int has11 = brand_secret(s->brand, secret, sizeof secret);
    unsigned char k10[16], k11[16];
    PKCS5_PBKDF2_HMAC_SHA1("peanuts", 7, (const unsigned char *) "saltysalt", 9, 1, 16, k10);
    if (has11)
        PKCS5_PBKDF2_HMAC_SHA1(secret, (int) strlen(secret), (const unsigned char *) "saltysalt", 9, 1, 16, k11);
    explicit_bzero(secret, sizeof secret);
    char files[8][700];
    int nf = login_files(s->dir, files, 8), closed = 0;
    for (int f = 0; f < nf; f++) {
        char copy[] = "/tmp/slynx-logins-XXXXXX";
        if (!copy_of(files[f], copy))
            continue;
        sqlite3 *db = NULL;
        if (sqlite3_open_v2(copy, &db, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
            sqlite3_stmt *st = NULL;
            int with_date = sqlite3_prepare_v2(db, "SELECT origin_url, username_value, password_value, date_last_used "
                                                   "FROM logins WHERE blacklisted_by_user = 0", -1, &st, NULL) == SQLITE_OK;
            if (!with_date)                 /* an older one: no date */
                sqlite3_prepare_v2(db, "SELECT origin_url, username_value, password_value FROM logins "
                                       "WHERE blacklisted_by_user = 0", -1, &st, NULL);
            while (st && sqlite3_step(st) == SQLITE_ROW) {
                const unsigned char *pw = sqlite3_column_blob(st, 2);
                char plain[1024];
                if (!pw || !chromium_plain(pw, sqlite3_column_bytes(st, 2), k10, k11, has11, plain, sizeof plain)) {
                    closed++;
                    continue;
                }
                /* microseconds since 1601 */
                long long us = with_date ? sqlite3_column_int64(st, 3) : 0;
                time_t used = us > 11644473600LL * 1000000 ? (time_t) (us / 1000000 - 11644473600LL) : 0;
                add(out, max, n, (const char *) sqlite3_column_text(st, 0), (const char *) sqlite3_column_text(st, 1),
                    plain, used);
                explicit_bzero(plain, sizeof plain);
            }
            sqlite3_finalize(st);
            sqlite3_close(db);
        }
        unlink(copy);
    }
    explicit_bzero(k10, sizeof k10);
    explicit_bzero(k11, sizeof k11);
    if (closed)
        snprintf(msg, len, _("%d logins; %d couldn't be opened (no key for them in the keyring)."), *n, closed);
    else
        snprintf(msg, len, ngettext("%d login.", "%d logins.", (unsigned long) *n), *n);
    return 1;
}

/* ---- DER, as much as NSS's blobs need ---- */
typedef struct {
    const unsigned char *p;
    size_t n;
} Der;

/* the next element in d: its tag and contents; 0 at the end or broken */
static int der_next(Der *d, int *tag, Der *val)
{
    if (d->n < 2)
        return 0;
    *tag = d->p[0];
    size_t len = d->p[1], hdr = 2;
    if (len & 0x80) {
        int k = len & 0x7f;
        if (k < 1 || k > 4 || d->n < 2 + (size_t) k)
            return 0;
        len = 0;
        for (int i = 0; i < k; i++)
            len = len << 8 | d->p[2 + i];
        hdr = 2 + (size_t) k;
    }
    if (d->n < hdr + len)
        return 0;
    val->p = d->p + hdr;
    val->n = len;
    d->p += hdr + len;
    d->n -= hdr + len;
    return 1;
}

/* the element of type tag, inside a sequence (d moves past it) */
static int der_take(Der *d, int want, Der *val)
{
    int tag;
    return der_next(d, &tag, val) && tag == want;
}

static int oid_is(const Der *o, const char *hex)
{
    size_t n = strlen(hex) / 2;
    if (o->n != n)
        return 0;
    for (size_t i = 0; i < n; i++) {
        unsigned v;
        if (sscanf(hex + 2 * i, "%2x", &v) != 1 || o->p[i] != v)
            return 0;
    }
    return 1;
}

static long long der_int(const Der *v)
{
    long long x = 0;
    for (size_t i = 0; i < v->n && i < 8; i++)
        x = x << 8 | v->p[i];
    return x;
}

#define OID_PBES2 "2a864886f70d01050d"                  /* 1.2.840.113549.1.5.13 */
#define OID_PBKDF2 "2a864886f70d01050c"                 /* 1.2.840.113549.1.5.12 */
#define OID_PBE_SHA1_3DES "2a864886f70d010c050103"      /* 1.2.840.113549.1.12.5.1.3 */
#define OID_DES3_CBC "2a864886f70d0307"                 /* 1.2.840.113549.3.7 */
#define OID_AES256_CBC "60864801650304012a"             /* 2.16.840.1.101.3.4.1.42 */

static int raw_decrypt(const EVP_CIPHER *ciph, const unsigned char *key, const unsigned char *iv, const Der *ct,
                       int pad, unsigned char *out, int *ol)
{
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    int l1 = 0, l2 = 0;
    int ok = EVP_DecryptInit_ex(c, ciph, NULL, key, iv) == 1 && EVP_CIPHER_CTX_set_padding(c, pad) == 1 &&
             EVP_DecryptUpdate(c, out, &l1, ct->p, (int) ct->n) == 1 && EVP_DecryptFinal_ex(c, out + l1, &l2) == 1;
    EVP_CIPHER_CTX_free(c);
    *ol = l1 + l2;
    return ok;
}

/* an NSS-encrypted blob (item2, a11) with the global salt and the primary password: its plaintext
 * (no padding taken off); *aes: it was PBES2 */
static int nss_pbe(const Der *blob, const Der *gsalt, const char *pw, unsigned char *out, int *ol, int *aes)
{
    Der top = *blob, seq, alg, oid, params, ct;
    if (!der_take(&top, 0x30, &seq) || !der_take(&seq, 0x30, &alg) || !der_take(&alg, 0x06, &oid) ||
        !der_take(&alg, 0x30, &params) || !der_take(&seq, 0x04, &ct) || ct.n > 512)
        return 0;
    unsigned char hp[SHA_DIGEST_LENGTH], cat[600];
    size_t pl0 = strlen(pw);
    if (gsalt->n + pl0 > sizeof cat)
        return 0;
    memcpy(cat, gsalt->p, gsalt->n);
    memcpy(cat + gsalt->n, pw, pl0);
    SHA1(cat, gsalt->n + pl0, hp);      /* SHA1(global salt + primary password) */
    explicit_bzero(cat, sizeof cat);
    int ok = 0;
    if (oid_is(&oid, OID_PBES2)) {
        /* PBES2 */
        Der kdf, kdfoid, kp, salt, iter, klen, ciph, ciphoid, iv;
        if (!der_take(&params, 0x30, &kdf) || !der_take(&kdf, 0x06, &kdfoid) || !oid_is(&kdfoid, OID_PBKDF2) ||
            !der_take(&kdf, 0x30, &kp) || !der_take(&kp, 0x04, &salt) || !der_take(&kp, 0x02, &iter) ||
            !der_take(&kp, 0x02, &klen) || !der_take(&params, 0x30, &ciph) || !der_take(&ciph, 0x06, &ciphoid) ||
            !der_take(&ciph, 0x04, &iv) || der_int(&klen) != 32 || (iv.n != 14 && iv.n != 16))
            goto done;
        unsigned char key[32], ivb[16];
        long long it = der_int(&iter);
        if (it < 1 || it > 10000000 ||
            !PKCS5_PBKDF2_HMAC((const char *) hp, sizeof hp, salt.p, (int) salt.n, (int) it, EVP_sha256(), 32, key))
            goto done;
        if (iv.n == 14) {               /* the IV as NSS stores it: its own tag and length in front */
            ivb[0] = 0x04, ivb[1] = 0x0e;
            memcpy(ivb + 2, iv.p, 14);
        } else {
            memcpy(ivb, iv.p, 16);
        }
        ok = raw_decrypt(EVP_aes_256_cbc(), key, ivb, &ct, 0, out, ol);
        explicit_bzero(key, sizeof key);
        *aes = 1;
    } else if (oid_is(&oid, OID_PBE_SHA1_3DES)) {   /* the old way */
        Der es;
        if (!der_take(&params, 0x04, &es) || es.n > 20)
            goto done;
        unsigned char pes[20] = { 0 }, chp[SHA_DIGEST_LENGTH], k1[20], tk[20], k2[20], k[40], buf[64];
        memcpy(pes, es.p, es.n);
        unsigned char hs[40];
        memcpy(hs, hp, sizeof hp), memcpy(hs + sizeof hp, es.p, es.n);
        SHA1(hs, sizeof hp + es.n, chp);
        unsigned int l;
        memcpy(buf, pes, 20), memcpy(buf + 20, es.p, es.n);
        HMAC(EVP_sha1(), chp, sizeof chp, buf, 20 + es.n, k1, &l);
        HMAC(EVP_sha1(), chp, sizeof chp, pes, 20, tk, &l);
        memcpy(buf, tk, 20), memcpy(buf + 20, es.p, es.n);
        HMAC(EVP_sha1(), chp, sizeof chp, buf, 20 + es.n, k2, &l);
        memcpy(k, k1, 20), memcpy(k + 20, k2, 20);
        ok = raw_decrypt(EVP_des_ede3_cbc(), k, k + 32, &ct, 0, out, ol);
        explicit_bzero(k, sizeof k);
        *aes = 0;
    }
done:
    explicit_bzero(hp, sizeof hp);
    return ok;
}

/* the profile's key: 3DES (24 bytes) or AES-256 (32); 1 found, -1 the primary password is wrong
 * (or wanted), 0 none */
static int nss_key(const char *dir, const char *pw, unsigned char key[32], int *klen, char *msg, size_t len)
{
    char p[700], copy[] = "/tmp/slynx-key4-XXXXXX";
    snprintf(p, sizeof p, "%.680s/key4.db", dir);
    if (!copy_of(p, copy)) {
        snprintf(msg, len, "%s", _("No key4.db: an old profile, or none."));
        return 0;
    }
    sqlite3 *db = NULL;
    int r = 0;
    if (sqlite3_open_v2(copy, &db, SQLITE_OPEN_READONLY, NULL) != SQLITE_OK)
        goto out;
    sqlite3_stmt *st = NULL;
    unsigned char plain[600];
    int pl = 0, aes = 0;
    if (sqlite3_prepare_v2(db, "SELECT item1, item2 FROM metaData WHERE id = 'password'", -1, &st, NULL) != SQLITE_OK ||
        sqlite3_step(st) != SQLITE_ROW) {
        sqlite3_finalize(st);
        goto out;
    }
    Der gsalt = { sqlite3_column_blob(st, 0), (size_t) sqlite3_column_bytes(st, 0) };
    unsigned char gs[256];
    if (gsalt.n > sizeof gs) {
        sqlite3_finalize(st);
        goto out;
    }
    memcpy(gs, gsalt.p, gsalt.n);
    gsalt.p = gs;
    Der item2 = { sqlite3_column_blob(st, 1), (size_t) sqlite3_column_bytes(st, 1) };
    int checked = nss_pbe(&item2, &gsalt, pw, plain, &pl, &aes) && pl >= 14 && !memcmp(plain, "password-check", 14);
    sqlite3_finalize(st);
    if (!checked) {
        r = -1;                         /* a primary password: this one isn't it */
        goto out;
    }
    if (sqlite3_prepare_v2(db, "SELECT a11, a102 FROM nssPrivate", -1, &st, NULL) == SQLITE_OK) {
        static const unsigned char CKA_ID[16] = { 0xf8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1 };
        while (sqlite3_step(st) == SQLITE_ROW && r == 0) {
            const void *a11 = sqlite3_column_blob(st, 0), *a102 = sqlite3_column_blob(st, 1);
            if (!a11 || !a102 || sqlite3_column_bytes(st, 1) != 16 || memcmp(a102, CKA_ID, 16))
                continue;
            Der k = { a11, (size_t) sqlite3_column_bytes(st, 0) };
            if (!nss_pbe(&k, &gsalt, pw, plain, &pl, &aes))
                continue;
            /* PBES2: the key with its padding (24 + 8: 3DES; 32 + 16: AES-256); the old way: 3DES */
            *klen = aes ? (pl == 48 ? 32 : pl == 32 ? 24 : 0) : (pl >= 24 ? 24 : 0);
            if (*klen) {
                memcpy(key, plain, (size_t) *klen);
                r = 1;
            }
        }
        sqlite3_finalize(st);
    }
    explicit_bzero(plain, sizeof plain);
out:
    if (db)
        sqlite3_close(db);
    unlink(copy);
    if (r == 0)
        snprintf(msg, len, "%s", _("Its key couldn't be read from key4.db."));
    return r;
}

/* a login's field: base64 of DER (key id; cipher and IV; the bytes) */
static int nss_field(const char *b64, const unsigned char *key, int klen, char *out, size_t on)
{
    *out = 0;
    size_t bl = strlen(b64);
    if (!bl || bl > 4000)
        return 0;
    unsigned char raw[3000], plain[3000];
    int rl = EVP_DecodeBlock(raw, (const unsigned char *) b64, (int) bl);
    if (rl < 0)
        return 0;
    for (size_t i = bl; i > 0 && b64[i - 1] == '='; i--)
        rl--;                           /* the padding EVP_DecodeBlock counts in */
    Der top = { raw, (size_t) rl }, seq, kid, alg, oid, iv, ct;
    if (!der_take(&top, 0x30, &seq) || !der_take(&seq, 0x04, &kid) || !der_take(&seq, 0x30, &alg) ||
        !der_take(&alg, 0x06, &oid) || !der_take(&alg, 0x04, &iv) || !der_take(&seq, 0x04, &ct))
        return 0;
    const EVP_CIPHER *c = oid_is(&oid, OID_DES3_CBC) && klen == 24 && iv.n == 8 ? EVP_des_ede3_cbc()
                        : oid_is(&oid, OID_AES256_CBC) && klen == 32 && iv.n == 16 ? EVP_aes_256_cbc() : NULL;
    int pl = 0;
    if (!c || !raw_decrypt(c, key, iv.p, &ct, 1, plain, &pl))
        return 0;
    snprintf(out, on, "%.*s", pl, (char *) plain);
    explicit_bzero(plain, sizeof plain);
    return 1;
}

static int read_mozilla(const SavedSource *s, const char *primary, SavedLogin *out, int max, int *n, char *msg,
                        size_t len)
{
    unsigned char key[32];
    int klen = 0, r = nss_key(s->dir, primary ? primary : "", key, &klen, msg, len);
    if (r <= 0) {
        if (r < 0)
            snprintf(msg, len, "%s", primary && *primary ? _("That isn't its primary password.") : _("It has a primary password."));
        return r;
    }
    char p[700];
    snprintf(p, sizeof p, "%.680s/logins.json", s->dir);
    SxJson *j = sx_json_read_file(p, NULL);
    SxJson *logins = sx_json_get(j, "logins");
    int closed = 0;
    for (size_t i = 0; i < sx_json_len(logins); i++) {
        SxJson *e = sx_json_at(logins, i);
        char user[256], pw[512];
        if (!nss_field(sx_json_str_or(sx_json_get(e, "encryptedUsername"), ""), key, klen, user, sizeof user) ||
            !nss_field(sx_json_str_or(sx_json_get(e, "encryptedPassword"), ""), key, klen, pw, sizeof pw)) {
            closed++;
            continue;
        }
        long long ms = sx_json_int(sx_json_get(e, "timeLastUsed"), 0);
        add(out, max, n, sx_json_str_or(sx_json_get(e, "hostname"), ""), user, pw, (time_t) (ms / 1000));
        explicit_bzero(pw, sizeof pw);
    }
    sx_json_free(j);
    explicit_bzero(key, sizeof key);
    if (closed)
        snprintf(msg, len, _("%d logins; %d couldn't be opened."), *n, closed);
    else
        snprintf(msg, len, ngettext("%d login.", "%d logins.", (unsigned long) *n), *n);
    return 1;
}

/* ---- the keyring ---- */
static int read_keyring(SavedLogin *out, int max, int *n, char *msg, size_t len)
{
    SxSecretItem *it = calloc(1024, sizeof *it);
    int k = it ? sx_secret_list(it, 1024) : 0;
    static const char *const USER[] = { "username", "user", "login", "account", "email", NULL };
    for (int i = 0; i < k; i++) {
        char user[256] = "", pw[512] = "";
        for (int u = 0; USER[u] && !*user; u++)
            sx_secret_attr(&it[i], USER[u], user, sizeof user);
        if (it[i].secret && it[i].text)
            snprintf(pw, sizeof pw, "%.*s", (int) it[i].len, it[i].secret);
        else
            snprintf(pw, sizeof pw, "%s", _("(not text: a program's key)"));
        add(out, max, n, it[i].label, user, pw, 0);
        explicit_bzero(pw, sizeof pw);
    }
    if (it)
        sx_secret_list_free(it, k);
    free(it);
    snprintf(msg, len, ngettext("%d item.", "%d items.", (unsigned long) *n), *n);
    return 1;
}

/* ---- the sources ---- */
static int mozilla_profiles(const char *base, const char *prog, SavedSource *out, int n, int max)
{
    DIR *d = opendir(base);
    if (!d)
        return n;
    struct dirent *e;
    while ((e = readdir(d)) && n < max) {
        if (e->d_name[0] == '.')
            continue;
        char p[1000];
        snprintf(p, sizeof p, "%.600s/%.255s/logins.json", base, e->d_name);
        if (!is_file(p))
            continue;
        SavedSource *s = &out[n++];
        memset(s, 0, sizeof *s);
        s->kind = SAVED_MOZILLA;
        snprintf(s->dir, sizeof s->dir, "%.600s/%.255s", base, e->d_name);
        /* "7snfqgrl.default-default": the part after the dot names it */
        const char *dot = strchr(e->d_name, '.');
        snprintf(s->name, sizeof s->name, "%.40s · %.48s", prog, dot ? dot + 1 : e->d_name);
    }
    closedir(d);
    return n;
}

int saved_sources(SavedSource *out, int max)
{
    int n = 0;
    const char *h = getenv("HOME");
    char base[600], p[700];
    sx_config_path("", base, sizeof base);
    size_t bl = strlen(base);
    if (bl && base[bl - 1] == '/')
        base[bl - 1] = 0;
    for (size_t i = 0; i < sizeof CHROMIUMS / sizeof CHROMIUMS[0] && n < max; i++) {
        char files[2][700];
        snprintf(p, sizeof p, "%s/%s", base, CHROMIUMS[i].folder);
        if (!login_files(p, files, 1))
            continue;
        SavedSource *s = &out[n++];
        memset(s, 0, sizeof *s);
        s->kind = SAVED_CHROMIUM;
        snprintf(s->name, sizeof s->name, "%s", CHROMIUMS[i].name);
        snprintf(s->dir, sizeof s->dir, "%s", p);
        snprintf(s->brand, sizeof s->brand, "%s", CHROMIUMS[i].brand);
    }
    static const struct { const char *dir, *name; } MOZ[] = {
        { ".mozilla/firefox", "Firefox" }, { ".librewolf", "LibreWolf" }, { ".waterfox", "Waterfox" },
        { ".thunderbird", "Thunderbird" },
    };
    for (size_t i = 0; i < sizeof MOZ / sizeof MOZ[0]; i++) {
        snprintf(p, sizeof p, "%s/%s", h ? h : ".", MOZ[i].dir);
        n = mozilla_profiles(p, MOZ[i].name, out, n, max);
    }
    char old[700];
    struct stat x, y;
    snprintf(old, sizeof old, "%s/.mozilla/firefox", h ? h : ".");
    snprintf(p, sizeof p, "%s/mozilla/firefox", base);      /* a new one's place since Firefox 147; a link to the old one: once */
    if (stat(old, &x) != 0 || stat(p, &y) != 0 || x.st_dev != y.st_dev || x.st_ino != y.st_ino)
        n = mozilla_profiles(p, "Firefox", out, n, max);
    if (n < max) {
        SavedSource *s = &out[n++];
        memset(s, 0, sizeof *s);
        s->kind = SAVED_KEYRING;
        snprintf(s->name, sizeof s->name, "%s", _("Keyring"));
    }
    return n;
}

int saved_read(const SavedSource *s, const char *primary, SavedLogin *out, int max, int *n, char *msg, size_t len)
{
    *n = 0;
    *msg = 0;
    if (s->kind == SAVED_CHROMIUM)
        return read_chromium(s, out, max, n, msg, len);
    if (s->kind == SAVED_MOZILLA)
        return read_mozilla(s, primary, out, max, n, msg, len);
    return read_keyring(out, max, n, msg, len);
}

/* ---- out ---- */
static void csv_field(FILE *f, const char *s)
{
    fputc('"', f);
    for (; *s; s++) {
        if (*s == '"')
            fputc('"', f);
        fputc(*s, f);
    }
    fputc('"', f);
}

int saved_write_csv(const char *path, const SavedLogin *l, int n)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL, 0600);   /* yours alone, never over another file */
    if (fd < 0)
        return 0;
    FILE *f = fdopen(fd, "w");
    if (!f) {
        close(fd);
        return 0;
    }
    fputs("name,url,username,password,note\n", f);
    for (int i = 0; i < n; i++) {
        const char *site = l[i].site, *host = strstr(site, "://");
        char name[300];
        snprintf(name, sizeof name, "%.*s", (int) strcspn(host ? host + 3 : site, "/"), host ? host + 3 : site);
        csv_field(f, name), fputc(',', f);
        csv_field(f, site), fputc(',', f);
        csv_field(f, l[i].user), fputc(',', f);
        csv_field(f, l[i].password), fputs(",\n", f);
    }
    return fclose(f) == 0;
}

void saved_wipe(SavedLogin *l, int n)
{
    if (l)
        explicit_bzero(l, sizeof *l * (size_t) n);
}
