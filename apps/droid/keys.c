/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxdroid's keys, in ~/.config/slynx/slynxdroid (0700):
 *
 *   phones            one line for each paired phone: SHA-256 of its key, when, its name. The key is only on the phone
 *   seen              when each was last connected: the same SHA-256, the time
 *   cert.pem key.pem  the certificate the page is served with, its own, made the first time
 *
 * The pairing code: $XDG_RUNTIME_DIR/slynxdroid.code, as SHA-256 with its end. Good once, PAIR_S seconds, MOST_WRONG
 * wrong ones void it. */
#define _GNU_SOURCE
#include "droid.h"
#include "json.h"
#include <errno.h>
#include <fcntl.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/rand.h>
#include <openssl/x509v3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define MOST_PHONES 16
#define MOST_WRONG 5
#define SEEN_S 300                      /* not written more often */

typedef struct { char hash[KEY_HEX + 1], name[64]; long long at, seen; } Phone;     /* seen: 0 never */

int keys_dir(char *out, size_t n, const char *file)
{
    const char *x = getenv("XDG_CONFIG_HOME"), *h = getenv("HOME");
    char base[900], dir[1000];
    if (x && *x == '/')
        snprintf(base, sizeof base, "%s", x);
    else if (h && *h == '/')
        snprintf(base, sizeof base, "%s/.config", h);
    else
        return 0;
    mkdir(base, 0700);
    snprintf(dir, sizeof dir, "%s/slynx", base);
    mkdir(dir, 0755);
    snprintf(dir, sizeof dir, "%s/slynx/slynxdroid", base);
    struct stat st;
    if ((mkdir(dir, 0700) != 0 && errno != EEXIST) || lstat(dir, &st) != 0 || !S_ISDIR(st.st_mode) || st.st_uid != getuid() ||
        ((st.st_mode & 077) && chmod(dir, 0700) != 0))
        return 0;
    return (size_t) snprintf(out, n, "%s/%s", dir, file) < n;
}

static int run_path(char *out, size_t n, const char *file)
{
    const char *r = getenv("XDG_RUNTIME_DIR");
    return r && *r == '/' && (size_t) snprintf(out, n, "%s/%s", r, file) < n;
}

static int code_path(char *out, size_t n) { return run_path(out, n, "slynxdroid.code"); }

static int is_hex(const char *s)
{
    return strlen(s) == KEY_HEX && strspn(s, "0123456789abcdef") == KEY_HEX;
}

static void hex(const unsigned char *b, char out[KEY_HEX + 1])
{
    for (int i = 0; i < KEY_HEX / 2; i++)
        snprintf(out + 2 * i, 3, "%02x", b[i]);
}

static int hash(const char *key, char out[KEY_HEX + 1])
{
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned n = 0;
    if (!EVP_Digest(key, strlen(key), d, &n, EVP_sha256(), NULL) || n != KEY_HEX / 2)
        return 0;
    hex(d, out);
    return 1;
}

static int fresh(char out[KEY_HEX + 1])
{
    unsigned char b[KEY_HEX / 2];
    if (RAND_bytes(b, sizeof b) != 1)
        return 0;
    hex(b, out);
    OPENSSL_cleanse(b, sizeof b);
    return 1;
}

static int same(const char *a, const char *b) { return CRYPTO_memcmp(a, b, KEY_HEX) == 0; }

/* beside the file, then renamed over: never half */
static int write_file(const char *path, const char *text)
{
    char tmp[1200];
    size_t n = strlen(text);
    if ((size_t) snprintf(tmp, sizeof tmp, "%s.%d", path, (int) getpid()) >= sizeof tmp)
        return 0;
    unlink(tmp);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    int ok = fd >= 0 && write(fd, text, n) == (ssize_t) n && fsync(fd) == 0;
    if (fd >= 0)
        ok &= close(fd) == 0;
    if (ok && rename(tmp, path) == 0)
        return 1;
    unlink(tmp);
    return 0;
}

static int phones_read(Phone *p)
{
    char path[1100], l[256];
    int n = 0;
    FILE *f = keys_dir(path, sizeof path, "phones") ? fopen(path, "re") : NULL;
    while (f && n < MOST_PHONES && fgets(l, sizeof l, f)) {
        int at = 0;
        l[strcspn(l, "\n")] = 0;
        if (sscanf(l, "%64s %lld %n", p[n].hash, &p[n].at, &at) == 2 && at && is_hex(p[n].hash))
            snprintf(p[n].name, sizeof p[n].name, "%.63s", l + at), n++;
    }
    if (f)
        fclose(f);
    return n;
}

static void seen_read(Phone *p, int n)
{
    char path[1100], l[128], h[KEY_HEX + 1];
    long long at;
    for (int i = 0; i < n; i++)
        p[i].seen = 0;
    FILE *f = keys_dir(path, sizeof path, "seen") ? fopen(path, "re") : NULL;
    while (f && fgets(l, sizeof l, f))
        if (sscanf(l, "%64s %lld", h, &at) == 2)
            for (int i = 0; i < n; i++)
                if (!strcmp(p[i].hash, h))
                    p[i].seen = at;
    if (f)
        fclose(f);
}

static int phones_write(const Phone *p, int n)
{
    char path[1100], all[MOST_PHONES * 200] = "";
    size_t k = 0;
    for (int i = 0; i < n; i++)
        k += (size_t) snprintf(all + k, sizeof all - k, "%s %lld %s\n", p[i].hash, p[i].at, p[i].name);
    return keys_dir(path, sizeof path, "phones") && write_file(path, all);
}

/* --pair and the server both write: one at a time */
static int lock(void)
{
    char path[1100];
    int fd = keys_dir(path, sizeof path, "lock") ? open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (fd >= 0 && flock(fd, LOCK_EX) != 0)
        close(fd), fd = -1;
    return fd;
}

/* the phones' file is another one since the last call (written beside it and renamed: a new inode) */
int keys_changed(void)
{
    static struct stat was;
    struct stat now = { 0 };
    char path[1100];
    if (!keys_dir(path, sizeof path, "phones") || stat(path, &now) != 0)
        memset(&now, 0, sizeof now);
    int other = now.st_ino != was.st_ino || now.st_size != was.st_size || now.st_mtim.tv_sec != was.st_mtim.tv_sec ||
                now.st_mtim.tv_nsec != was.st_mtim.tv_nsec;
    was = now;
    return other;
}

int keys_ok(const char *key)
{
    Phone p[MOST_PHONES];
    char h[KEY_HEX + 1];
    int ok = 0;
    if (!is_hex(key) || !hash(key, h))
        return 0;
    for (int i = 0, n = phones_read(p); i < n; i++)
        ok |= same(p[i].hash, h);
    return ok;
}

/* it is connected now; only the server writes this file */
void keys_seen(const char *key)
{
    Phone p[MOST_PHONES];
    char h[KEY_HEX + 1], path[1100], all[MOST_PHONES * 90] = "";
    long long now = (long long) time(NULL);
    size_t k = 0;
    int mine = 0;
    if (!is_hex(key) || !hash(key, h))
        return;
    int n = phones_read(p);
    seen_read(p, n);
    for (int i = 0; i < n; i++) {
        if (!strcmp(p[i].hash, h)) {
            if (p[i].seen <= now && now - p[i].seen < SEEN_S)
                return;
            p[i].seen = now, mine = 1;
        }
        if (p[i].seen)
            k += (size_t) snprintf(all + k, sizeof all - k, "%s %lld\n", p[i].hash, p[i].seen);
    }
    if (mine && keys_dir(path, sizeof path, "seen"))
        write_file(path, all);
}

/* the server holds a lock as long as it runs: --pair can say whether somebody answers the phone */
void keys_serving(void)
{
    char path[300];
    int fd = run_path(path, sizeof path, "slynxdroid.on") ? open(path, O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    if (fd >= 0 && flock(fd, LOCK_EX | LOCK_NB) != 0)
        close(fd);                          /* another one has it: just as good */
}

int keys_served(void)
{
    char path[300];
    int fd = run_path(path, sizeof path, "slynxdroid.on") ? open(path, O_RDWR | O_NOFOLLOW | O_CLOEXEC) : -1;
    int held = fd >= 0 && flock(fd, LOCK_SH | LOCK_NB) != 0 && errno == EWOULDBLOCK;
    if (fd >= 0)
        close(fd);
    return held;
}

static int code_write(const char *h, long long until, int wrong)
{
    char path[300], l[128];
    snprintf(l, sizeof l, "%s %lld %d\n", h, until, wrong);
    return code_path(path, sizeof path) && write_file(path, l);
}

int keys_code_new(char code[KEY_HEX + 1])
{
    char h[KEY_HEX + 1];
    int fd = lock();
    int ok = fd >= 0 && fresh(code) && hash(code, h) && code_write(h, (long long) time(NULL) + PAIR_S, 0);
    if (fd >= 0)
        close(fd);
    return ok;
}

void keys_code_void(void)
{
    char path[300];
    int fd = lock();
    if (code_path(path, sizeof path))
        unlink(path);
    if (fd >= 0)
        close(fd);
}

int keys_pair(const char *code, const char *name, char key[KEY_HEX + 1])
{
    char path[300], want[KEY_HEX + 1] = "", h[KEY_HEX + 1];
    long long until = 0, now = (long long) time(NULL);
    int wrong = 0, ok = 0, fd = lock();
    if (fd < 0)
        return 0;
    FILE *f = code_path(path, sizeof path) ? fopen(path, "re") : NULL;
    int there = f && fscanf(f, "%64s %lld %d", want, &until, &wrong) == 3 && is_hex(want);
    if (f)
        fclose(f);
    if (there && (now > until || until > now + PAIR_S))
        unlink(path), there = 0;
    if (there && is_hex(code) && hash(code, h) && same(h, want)) {
        Phone p[MOST_PHONES + 1];
        int n = phones_read(p);
        unlink(path);                       /* used up, also if the rest fails */
        if (n < MOST_PHONES && fresh(key) && hash(key, p[n].hash)) {
            size_t k = 0;
            for (const char *c = name; *c && k < 40; c++)
                if ((unsigned char) *c >= ' ' && *c != 127)
                    p[n].name[k++] = *c;
            size_t lead = k;                /* a letter cut in half at the end goes whole */
            while (lead && ((unsigned char) p[n].name[lead - 1] & 0xc0) == 0x80)
                lead--;
            if (lead && (unsigned char) p[n].name[lead - 1] >= 0xc0) {
                unsigned char c = (unsigned char) p[n].name[lead - 1];
                if (k - lead != (c >= 0xf0 ? 3u : c >= 0xe0 ? 2u : 1u))
                    k = lead - 1;
            }
            p[n].name[k] = 0;
            if (!k)
                snprintf(p[n].name, sizeof p[n].name, "phone");
            p[n].at = now;
            ok = phones_write(p, n + 1);
        }
    } else if (there) {
        if (++wrong >= MOST_WRONG)
            unlink(path);
        else
            code_write(want, until, wrong);
    }
    close(fd);
    return ok;
}

static const char *day(long long at, char out[20])
{
    time_t t = (time_t) at;
    struct tm tm;
    if (!at || !localtime_r(&t, &tm) || !strftime(out, 20, "%Y-%m-%d %H:%M", &tm))
        snprintf(out, 20, "%-16s", "-");
    return out;
}

int keys_list(int json)
{
    Phone p[MOST_PHONES];
    int n = phones_read(p);
    seen_read(p, n);
    SxJson *all = json ? sx_json_new_array() : NULL;
    if (!json && n)
        printf("%-8s  %-16s  %-16s  %s\n", "ID", "PAIRED", "LAST SEEN", "NAME");
    for (int i = 0; i < n; i++) {
        char id[9], a[20], b[20];
        snprintf(id, sizeof id, "%.8s", p[i].hash);
        if (!json) {
            printf("%s  %s  %s  %s\n", id, day(p[i].at, a), day(p[i].seen, b), p[i].name);
            continue;
        }
        SxJson *o = sx_json_new_object();
        sx_json_set(o, "id", sx_json_new_string(id));
        sx_json_set(o, "name", sx_json_new_string(p[i].name));
        sx_json_set(o, "paired", sx_json_new_int(p[i].at));
        sx_json_set(o, "seen", sx_json_new_int(p[i].seen));
        sx_json_push(all, o);
    }
    char *text = json ? sx_json_write(all, 0) : NULL;
    if (text)
        puts(text);
    free(text);
    sx_json_free(all);
    return 0;
}

int keys_remove(const char *id)
{
    Phone p[MOST_PHONES];
    int fd = lock(), n = fd >= 0 ? phones_read(p) : 0, k = 0;
    if (strlen(id) == 8)
        for (int i = 0; i < n; i++)
            if (strncmp(p[i].hash, id, 8))
                p[k++] = p[i];
    int ok = strlen(id) == 8 && k < n && phones_write(p, k);
    if (fd >= 0)
        close(fd);
    return ok;
}

/* ---- the certificate ---- */
static int cert_make(const char *cp, const char *kp, const char *const *addr, int n)
{
    char san[600] = "", host[65] = "localhost", cn[80];
    size_t k = 0;
    for (int i = 0; i < n && k < sizeof san - 40; i++)
        k += (size_t) snprintf(san + k, sizeof san - k, "%sIP:%s", k ? "," : "", addr[i]);
    gethostname(host, sizeof host - 1);
    snprintf(cn, sizeof cn, "slynxdroid %.40s", host);
    EVP_PKEY *key = NULL;           /* (EVP_EC_gen came with OpenSSL 3; Slackware 15.0 has 1.1.1) */
    EVP_PKEY_CTX *kc = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, NULL);
    if (!kc || EVP_PKEY_keygen_init(kc) != 1 || EVP_PKEY_CTX_set_ec_paramgen_curve_nid(kc, NID_X9_62_prime256v1) != 1 ||
        EVP_PKEY_keygen(kc, &key) != 1)
        key = NULL;
    EVP_PKEY_CTX_free(kc);
    X509 *x = X509_new();
    unsigned char serial[16];
    BIGNUM *sn = NULL;
    int ok = key && x && RAND_bytes(serial, sizeof serial) == 1;
    if (ok) {
        serial[0] &= 0x7f;
        sn = BN_bin2bn(serial, sizeof serial, NULL);
        X509_set_version(x, 2);
        ok = sn && BN_to_ASN1_INTEGER(sn, X509_get_serialNumber(x)) && X509_gmtime_adj(X509_getm_notBefore(x), -3600) &&
             X509_time_adj_ex(X509_getm_notAfter(x), 3650, 0, NULL) && X509_set_pubkey(x, key);
        X509_NAME *nm = X509_NAME_new();
        ok = ok && nm && X509_NAME_add_entry_by_txt(nm, "CN", MBSTRING_ASC, (const unsigned char *) cn, -1, -1, 0) &&
             X509_set_subject_name(x, nm) && X509_set_issuer_name(x, nm);
        X509_NAME_free(nm);
        const struct { int nid; const char *v; } EXT[] = { { NID_basic_constraints, "critical,CA:FALSE" },
            { NID_ext_key_usage, "serverAuth" }, { NID_subject_alt_name, san } };
        for (size_t i = 0; ok && i < 3; i++) {
            X509_EXTENSION *e = *EXT[i].v ? X509V3_EXT_conf_nid(NULL, NULL, EXT[i].nid, EXT[i].v) : NULL;
            ok = !*EXT[i].v || (e && X509_add_ext(x, e, -1));
            X509_EXTENSION_free(e);
        }
        ok = ok && X509_sign(x, key, EVP_sha256());
    }
    unlink(kp);
    int fd = ok ? open(kp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600) : -1;
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    ok = f && PEM_write_PrivateKey(f, key, NULL, NULL, 0, NULL, NULL);
    if (f)
        ok &= fclose(f) == 0;
    f = ok ? fopen(cp, "we") : NULL;
    ok = f && PEM_write_X509(f, x);
    if (f)
        ok &= fclose(f) == 0;
    BN_free(sn);
    X509_free(x);
    EVP_PKEY_free(key);
    return ok;
}

int keys_cert(SSL_CTX *ctx, const char *const *addr, int n)
{
    char cp[1100], kp[1100];
    if (!keys_dir(cp, sizeof cp, "cert.pem") || !keys_dir(kp, sizeof kp, "key.pem"))
        return 0;
    int fd = lock(), there = access(cp, R_OK) == 0 && access(kp, R_OK) == 0;     /* the server and --pair: one makes it */
    if (!there)
        there = fd >= 0 && cert_make(cp, kp, addr, n);
    if (fd >= 0)
        close(fd);
    if (!there)
        return 0;
    return SSL_CTX_use_certificate_file(ctx, cp, SSL_FILETYPE_PEM) == 1 && SSL_CTX_use_PrivateKey_file(ctx, kp, SSL_FILETYPE_PEM) == 1 &&
           SSL_CTX_check_private_key(ctx) == 1;
}
