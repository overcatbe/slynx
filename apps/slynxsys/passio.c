/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Passwords in and out of the store:
 *
 *   a CSV export     the first line names the columns (Chromium's name,url,username,password,note;
 *                    Firefox's url,username,password,…; Bitwarden's login_uri,login_username, …)
 *   Chromium itself  its "Login Data" (SQLite), read-only and from a copy (it may be running):
 *                    origin_url, username_value, password_value. The passwords are AES-128-CBC
 *                    with a key made from Chromium's own secret (PBKDF2, "saltysalt", once):
 *                    "v11" the secret slynx-keyring holds for it (asked over the Secret Service
 *                    as any program would), "v10" the fixed one Chromium uses without a keyring
 *   names            <type>/<site>/<user>: the type guessed from the site (mail, social, finance …),
 *                    a name taken twice gets " 2"; one the store has already is marked, not ticked
 *
 * Into the store: encrypted for its key one by one (gpg needs no passphrase for that), then one git
 * commit. Out: every entry decrypted (gpg asks for the passphrase once), into a CSV Chromium and
 * Firefox can read; the page offers to shred it. Passwords live in memory only as long
 * as needed and are wiped. */
#define _GNU_SOURCE
#include "slynx.h"
#include "passio.h"
#include <ctype.h>
#include <dbus/dbus.h>
#include <fcntl.h>
#include <openssl/evp.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

/* ---- the type a site belongs to ---- */
static const struct { const char *type; const char *marks; } TYPES[] = {
    { "mail", "mail. gmail. accounts.google.com outlook. hotmail. live.com proton.me protonmail. gmx. web.de "
              "yahoo. icloud.com zoho. tutanota. tuta. posteo." },
    { "social", "facebook. instagram. twitter. x.com reddit. linkedin. tiktok. discord. mastodon threads. bsky. "
                "pinterest. tumblr. snapchat. whatsapp. telegram. signal. vk.com archiveofourown. deviantart." },
    { "shopping", "amazon. ebay. aliexpress. temu. etsy. skroutz. public.gr plaisio. kotsovolos. e-shop.gr "
                  "willhaben. zalando. ikea. shein. otto. mediamarkt. geizhals. wish.com" },
    { "finance", "paypal. revolut. wise.com n26. bank eurobank. piraeus alpha.gr nbg.gr erste raiffeisen bawag "
                 "klarna. stripe. visa. mastercard. sparkasse george." },
    { "gov", "gov. gsis.gr efka.gr gv.at finanzonline id-austria europa.eu" },
    { "games", "steam gog.com epicgames. ea.com ubisoft. battle.net blizzard. cdprojekt nexusmods. xbox. "
               "playstation. nintendo. itch.io rockstargames. riotgames. mod.io humblebundle." },
    { "media", "netflix. spotify. disneyplus. primevideo. youtube. twitch. hbomax. max.com deezer. tidal. "
               "crunchyroll. soundcloud. audible. plex." },
    { "crypto", "binance. coinbase. kraken. bitpanda. metamask. ledger. trezor. bybit. kucoin. crypto.com "
                "nicehash. 2miners. f2pool." },
};

/* "amazon.de" fits "amazon."; "x.com" fits x.com and its subdomains; a word fits anywhere */
static int fits(const char *site, const char *mark)
{
    size_t m = strlen(mark), s = strlen(site);
    if (mark[m - 1] == '.') {
        const char *p = strstr(site, mark);
        return p && (p == site || p[-1] == '.');
    }
    if (strchr(mark, '.'))
        return !strcmp(site, mark) || (s > m && site[s - m - 1] == '.' && !strcmp(site + s - m, mark));
    return strstr(site, mark) != NULL;
}

static const char *guess_type(const char *site)
{
    for (size_t i = 0; i < sizeof TYPES / sizeof TYPES[0]; i++) {
        char marks[600];
        snprintf(marks, sizeof marks, "%s", TYPES[i].marks);
        for (char *m = strtok(marks, " "); m; m = strtok(NULL, " "))
            if (fits(site, m))
                return TYPES[i].type;
    }
    return "web";
}

/* "https://www.amazon.de/x" → "amazon.de"; android://…@com.app/ → "com.app" (an app) */
static void site_of(const char *url, char *out, size_t n, int *app)
{
    *app = 0;
    *out = 0;
    if (!strncmp(url, "android://", 10)) {
        const char *at = strrchr(url, '@');
        snprintf(out, n, "%s", at ? at + 1 : url + 10);
        out[strcspn(out, "/")] = 0;
        *app = 1;
    } else {
        const char *h = strstr(url, "://");
        h = h ? h + 3 : url;
        if (strchr(h, '@') && strchr(h, '@') < h + strcspn(h, "/"))
            h = strchr(h, '@') + 1;
        snprintf(out, n, "%.*s", (int) strcspn(h, "/:?#"), h);
        if (!strncmp(out, "www.", 4))
            memmove(out, out + 4, strlen(out + 4) + 1);
    }
    for (char *p = out; *p; p++)
        *p = (char) tolower((unsigned char) *p);
}

/* a piece of a name with only what the store takes; never empty */
static void clean_part(const char *in, char *out, size_t n)
{
    size_t k = 0;
    int under = 0;
    for (const char *p = in; *p && k < n - 1; p++) {
        if (isalnum((unsigned char) *p) || strchr("._@ +-", *p)) {
            out[k++] = *p;
            under = 0;
        } else if (!under) {
            out[k++] = '_';
            under = 1;
        }
    }
    out[k] = 0;
    char *s = out;
    while (*s && !isalnum((unsigned char) *s) && *s != '@')
        s++;
    memmove(out, s, strlen(s) + 1);
    k = strlen(out);
    while (k && out[k - 1] == ' ')
        out[--k] = 0;
    if (!*out)
        snprintf(out, n, "unnamed");
}

static char (*HAVE)[256];
static int N_HAVE;

static int in_store(const char *name)
{
    for (int i = 0; i < N_HAVE; i++)
        if (!strcasecmp(HAVE[i], name))
            return 1;
    return 0;
}

/* one login found: named, typed, marked when the store has it */
static void add(PassItem *out, int max, int *n, const char *title, const char *url, const char *user,
                const char *password, const char *notes)
{
    if (*n >= max || !*password || strchr(password, '\n'))
        return;
    char site[256];
    int app;
    site_of(url, site, sizeof site, &app);
    if (!*site && title) {
        snprintf(site, sizeof site, "%s", title);
        for (char *p = site; *p; p++)
            *p = (char) tolower((unsigned char) *p);
    }
    const char *type = guess_type(site);
    if (app && !strcmp(type, "web"))
        type = "app";
    char a[200], b[200], base[420], name[460];
    clean_part(site, a, sizeof a);
    clean_part(user, b, sizeof b);
    snprintf(base, sizeof base, "%s%s%s", a, *user ? "/" : "", *user ? b : "");
    snprintf(name, sizeof name, "%s/%s", type, base);
    for (int k = 2; ; k++) {                /* a name only once */
        int taken = 0;
        for (int i = 0; i < *n; i++)
            taken |= !strcasecmp(out[i].name, name);
        if (!taken)
            break;
        snprintf(name, sizeof name, "%s/%s %d", type, base, k);
    }
    PassItem *it = &out[(*n)++];
    memset(it, 0, sizeof *it);
    snprintf(it->name, sizeof it->name, "%.255s", name);
    it->e.password = strdup(password), it->e.user = strdup(user), it->e.url = strdup(url);
    it->e.notes = strdup(notes ? notes : "");
    if (!it->e.password || !it->e.user || !it->e.url || !it->e.notes) {
        pass_free(&it->e);
        (*n)--;
        return;
    }
    it->exists = in_store(it->name);
    it->take = !it->exists;
}

static void load_store_names(void)
{
    if (!HAVE)
        HAVE = calloc(PASS_MAX, sizeof *HAVE);
    N_HAVE = pass_list(HAVE, PASS_MAX);
}

/* ---- CSV ---- */
/* a record's fields, as long as they are (wiped and freed by csv_free) */
typedef struct {
    char *f[32];
    size_t len[32], cap[32];
} Csv;

static void csv_free(Csv *r)
{
    for (int i = 0; i < 32; i++) {
        if (r->f[i])
            explicit_bzero(r->f[i], r->cap[i]);
        free(r->f[i]);
    }
    memset(r, 0, sizeof *r);
}

/* 0: no memory */
static int csv_put(Csv *r, int n, int c)
{
    if (r->len[n] + 2 > r->cap[n]) {
        size_t cap = r->cap[n] ? r->cap[n] * 2 : 64;
        char *m = malloc(cap);          /* not realloc: what it leaves behind is wiped */
        if (!m)
            return 0;
        if (r->f[n]) {
            memcpy(m, r->f[n], r->len[n]);
            explicit_bzero(r->f[n], r->cap[n]);
            free(r->f[n]);
        }
        r->f[n] = m, r->cap[n] = cap;
    }
    if (c)
        r->f[n][r->len[n]++] = (char) c;
    r->f[n][r->len[n]] = 0;
    return 1;
}

/* the fields of one record (quotes, doubled quotes, newlines inside quotes): how many, -1 at the end (or no memory) */
static int csv_record(FILE *f, Csv *r)
{
    int n = 0, c, q = 0, ok = 1;
    csv_free(r);
    if ((c = fgetc(f)) == EOF)
        return -1;
    ungetc(c, f);
    ok = csv_put(r, 0, 0);
    while (ok && (c = fgetc(f)) != EOF) {
        if (q) {
            if (c == '"') {
                int d = fgetc(f);
                if (d == '"') {
                    ok = csv_put(r, n, '"');
                } else {
                    q = 0;
                    if (d != EOF)
                        ungetc(d, f);
                }
            } else if (c) {
                ok = csv_put(r, n, c);
            }
            continue;
        }
        if (c == '"') {
            q = 1;
        } else if (c == ',') {
            if (n < 31)
                n++;
            else
                r->len[n] = 0;
            ok = csv_put(r, n, 0);
        } else if (c == '\n') {
            break;
        } else if (c != '\r' && c) {
            ok = csv_put(r, n, c);
        }
    }
    return ok ? n + 1 : -1;
}

static int col(char *const *head, int nh, const char *names)
{
    char list[300];
    snprintf(list, sizeof list, "%s", names);
    for (char *w = strtok(list, "|"); w; w = strtok(NULL, "|"))
        for (int i = 0; i < nh; i++)
            if (!strcasecmp(head[i], w))
                return i;
    return -1;
}

int passio_read_csv(const char *path, PassItem *out, int max, int *n, char *msg, int len)
{
    *n = 0;
    char full[1100];
    if (path[0] == '~' && getenv("HOME"))
        snprintf(full, sizeof full, "%s%s", getenv("HOME"), path + 1);
    else
        snprintf(full, sizeof full, "%s", path);
    FILE *f = fopen(full, "r");
    if (!f)
        return snprintf(msg, (size_t) len, _("Can't read %s."), full), 0;
    Csv first = { 0 }, row = { 0 };
    int nh = csv_record(f, &first);
    char **head = first.f;
    if (nh > 0 && !strncmp(head[0], "\xEF\xBB\xBF", 3))          /* a UTF-8 mark at the start */
        memmove(head[0], head[0] + 3, strlen(head[0] + 3) + 1);
    for (int i = 0; i < nh; i++)
        for (char *p = head[i]; *p; p++)
            *p = (char) tolower((unsigned char) *p);
    int c_title = col(head, nh, "name|title"),
        c_url = col(head, nh, "url|login_uri|website|web site|address|uri|hostname|origin_url"),
        c_user = col(head, nh, "username|login_username|user|login|email|user name|username_value"),
        c_pw = col(head, nh, "password|login_password|password_value|pass"),
        c_notes = col(head, nh, "note|notes|comment|comments|extra");
    csv_free(&first);
    if (c_pw < 0 || (c_url < 0 && c_title < 0)) {
        fclose(f);
        return snprintf(msg, (size_t) len, "%s", _("This doesn't look like a password export: it needs a password "
                                           "column and an address or name column (the first line names them).")), 0;
    }
    load_store_names();
    int nr;
    while ((nr = csv_record(f, &row)) > 0) {
#define F(c) ((c) >= 0 && (c) < nr && row.f[c] ? row.f[c] : "")
        add(out, max, n, F(c_title), F(c_url), F(c_user), F(c_pw), F(c_notes));
#undef F
    }
    csv_free(&row);
    fclose(f);
    snprintf(msg, (size_t) len, ngettext("%d logins in it.", "%d logins in it.", (unsigned long) *n), *n);
    return 1;
}

/* ---- Chromium ---- */
/* Chromium's secret, from the keyring, as any program asks the Secret Service; "" none */
static int chromium_secret(char *out, size_t n)
{
    /* the items Chromium keeps: application = chromium (and chrome, for Google's build); asked over
     * the Secret Service as any program would (libslynx's client, lib/secret.c) */
    const char *const chromium[] = { "application", "chromium", NULL }, *const chrome[] = { "application", "chrome", NULL };
    return sx_secret_get(chromium, out, n) || sx_secret_get(chrome, out, n);
}

/* "v10"/"v11" + AES-128-CBC (IV: 16 spaces, PKCS#7), the key PBKDF2-SHA1(secret, "saltysalt", 1) */
static int chromium_decrypt(const unsigned char *in, int n, const unsigned char key10[16],
                            const unsigned char key11[16], int has11, char *out, size_t on)
{
    *out = 0;
    if (n < 3 + 16 || in[0] != 'v' || in[1] != '1' || (in[2] != '0' && in[2] != '1'))
        return 0;
    const unsigned char *key = in[2] == '1' ? key11 : key10;
    if (in[2] == '1' && !has11)
        return 0;
    unsigned char iv[16];
    memset(iv, ' ', 16);
    EVP_CIPHER_CTX *c = EVP_CIPHER_CTX_new();
    unsigned char buf[2048];
    int l1 = 0, l2 = 0, ok = n - 3 <= (int) sizeof buf - 32 &&
                              EVP_DecryptInit_ex(c, EVP_aes_128_cbc(), NULL, key, iv) == 1 &&
                              EVP_DecryptUpdate(c, buf, &l1, in + 3, n - 3) == 1 &&
                              EVP_DecryptFinal_ex(c, buf + l1, &l2) == 1;
    EVP_CIPHER_CTX_free(c);
    if (!ok)
        return 0;
    int len = l1 + l2, start = 0;
    /* newer Chromium puts a 32-byte hash in front of the value: not text, so it goes */
    if (len > 32) {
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

int passio_read_chromium(PassItem *out, int max, int *n, char *msg, int len)
{
    *n = 0;
    char base[1024];
    sx_config_path("chromium", base, sizeof base);
    char secret[512];
    int has11 = chromium_secret(secret, sizeof secret);
    unsigned char k10[16], k11[16];
    PKCS5_PBKDF2_HMAC_SHA1("peanuts", 7, (const unsigned char *) "saltysalt", 9, 1, 16, k10);
    if (has11)
        PKCS5_PBKDF2_HMAC_SHA1(secret, (int) strlen(secret), (const unsigned char *) "saltysalt", 9, 1, 16, k11);
    explicit_bzero(secret, sizeof secret);
    load_store_names();
    /* every profile: Default, Profile 1 … */
    const char *profiles[] = { "Default", "Profile 1", "Profile 2", "Profile 3", "Profile 4", "Profile 5" };
    int found_db = 0, undecryptable = 0;
    for (size_t p = 0; p < sizeof profiles / sizeof profiles[0]; p++) {
        char db[1200], copy[] = "/tmp/slynx-logins-XXXXXX";
        snprintf(db, sizeof db, "%s/%s/Login Data", base, profiles[p]);
        int in = open(db, O_RDONLY);
        if (in < 0)
            continue;
        found_db = 1;
        /* a copy, read only by us: Chromium may be running and hold its own locked */
        int fd = mkstemp(copy);
        if (fd < 0) {
            close(in);
            continue;
        }
        char buf[65536];
        ssize_t k;
        while ((k = read(in, buf, sizeof buf)) > 0)
            if (write(fd, buf, (size_t) k) != k)
                break;
        close(in);
        close(fd);
        sqlite3 *s = NULL;
        if (sqlite3_open_v2(copy, &s, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
            sqlite3_stmt *st = NULL;
            if (sqlite3_prepare_v2(s, "SELECT origin_url, username_value, password_value FROM logins "
                                      "WHERE blacklisted_by_user = 0", -1, &st, NULL) == SQLITE_OK) {
                while (sqlite3_step(st) == SQLITE_ROW) {
                    const char *url = (const char *) sqlite3_column_text(st, 0),
                               *user = (const char *) sqlite3_column_text(st, 1);
                    const unsigned char *pw = sqlite3_column_blob(st, 2);
                    int pl = sqlite3_column_bytes(st, 2);
                    char plain[2048];
                    if (!pw || !chromium_decrypt(pw, pl, k10, k11, has11, plain, sizeof plain)) {
                        undecryptable++;
                        continue;
                    }
                    add(out, max, n, NULL, url ? url : "", user ? user : "", plain, "");
                    explicit_bzero(plain, sizeof plain);
                }
                sqlite3_finalize(st);
            }
            sqlite3_close(s);
        }
        unlink(copy);
    }
    explicit_bzero(k10, sizeof k10);
    explicit_bzero(k11, sizeof k11);
    if (!found_db)
        return snprintf(msg, (size_t) len, _("No Chromium passwords here (%s/…/Login Data)."), base), 0;
    if (undecryptable)
        snprintf(msg, (size_t) len, ngettext("%d logins; %d couldn't be opened (%s).", "%d logins; %d couldn't be opened (%s).",
                                      (unsigned long) *n), *n, undecryptable,
                 has11 ? _("made with another key") : _("the keyring has no key for Chromium"));
    else
        snprintf(msg, (size_t) len, ngettext("%d logins in Chromium.", "%d logins in Chromium.", (unsigned long) *n), *n);
    return 1;
}

/* ---- in and out ---- */
static int gpg_encrypt(const char *key, const char *path, const char *text)
{
    char *argv[] = { "gpg", "--quiet", "--batch", "--yes", "--trust-model", "always", "--no-encrypt-to", "--encrypt",
                     "-r", (char *) key, "-o", (char *) path, NULL };
    return sx_run(argv, text, NULL, SX_RUN_QUIET, NULL) == 0;
}

static void store_key(char *out, size_t n)
{
    char p[1100];
    snprintf(p, sizeof p, "%s/.gpg-id", pass_dir());
    FILE *f = fopen(p, "r");
    *out = 0;
    if (f) {
        if (fgets(out, (int) n, f))
            out[strcspn(out, "\r\n")] = 0;
        fclose(f);
    }
}

int passio_import(PassItem *items, int n, char *msg, int len)
{
    char key[256];
    store_key(key, sizeof key);
    if (!*key)
        return snprintf(msg, (size_t) len, "%s", _("The store has no key (.gpg-id).")), 0;
    int done = 0, failed = 0;
    for (int i = 0; i < n; i++) {
        if (!items[i].take || !pass_valid_name(items[i].name))
            continue;
        char path[1400];
        snprintf(path, sizeof path, "%s/%s.gpg", pass_dir(), items[i].name);
        for (char *s = path + strlen(pass_dir()) + 1; (s = strchr(s, '/')); s++) {  /* its folders */
            *s = 0;
            mkdir(path, 0700);
            *s = '/';
        }
        static char text[4096];
        PassEntry *e = &items[i].e;
        size_t k = (size_t) snprintf(text, sizeof text, "%s\n", e->password);
        if (*e->user)
            k += (size_t) snprintf(text + k, sizeof text - k, "user: %s\n", e->user);
        if (*e->url)
            k += (size_t) snprintf(text + k, sizeof text - k, "url: %s\n", e->url);
        if (*e->notes)
            snprintf(text + k, sizeof text - k, "%s\n", e->notes);
        if (gpg_encrypt(key, path, text))
            done++;
        else
            failed++;
        explicit_bzero(text, sizeof text);
    }
    if (done) {                         /* one commit for all of them */
        char gd[1100], m[64];
        snprintf(gd, sizeof gd, "%s/.git", pass_dir());
        snprintf(m, sizeof m, "Imported %d logins", done);
        char *add[] = { "git", "add", "-A", NULL };
        char *commit[] = { "git", "-c", "user.name=slynx", "-c", "user.email=slynx@localhost", "commit", "-q", "-m", m, NULL };
        if (access(gd, F_OK) == 0 && sx_run(add, NULL, pass_dir(), SX_RUN_QUIET, NULL) == 0)
            sx_run(commit, NULL, pass_dir(), SX_RUN_QUIET, NULL);
    }
    snprintf(msg, (size_t) len, failed ? _("%d imported, %d failed (gpg).") : _("%d imported."), done, failed);
    return done;
}

static void csv_field(FILE *f, const char *s, int last)
{
    fputc('"', f);
    for (const char *p = s; *p; p++) {
        if (*p == '"')
            fputc('"', f);
        fputc(*p, f);
    }
    fputc('"', f);
    fputc(last ? '\n' : ',', f);
}

int passio_write_csv(const char *path, PassItem *items, int n, char *msg, int len)
{
    char full[1100];
    if (path[0] == '~' && getenv("HOME"))
        snprintf(full, sizeof full, "%s%s", getenv("HOME"), path + 1);
    else
        snprintf(full, sizeof full, "%s", path);
    /* a new file of our own beside it (mkostemp: 0600, a name nobody could have made or linked
     * before), renamed onto the name at the end: an existing file or a planted link there is
     * replaced, never written through (security review: O_TRUNC kept a file's old owner and
     * mode, and followed a link someone else put in a shared folder) */
    char tmp[1200];
    snprintf(tmp, sizeof tmp, "%s.XXXXXX", full);
    int fd = mkostemp(tmp, O_CLOEXEC);
    FILE *f = fd >= 0 ? fdopen(fd, "w") : NULL;
    if (!f) {
        if (fd >= 0) {
            close(fd);
            unlink(tmp);
        }
        return snprintf(msg, (size_t) len, _("Can't write %s."), full), 0;
    }
    fputs("name,url,username,password,note\n", f);
    for (int i = 0; i < n; i++) {
        csv_field(f, items[i].name, 0);
        csv_field(f, items[i].e.url, 0);
        csv_field(f, items[i].e.user, 0);
        csv_field(f, items[i].e.password, 0);
        csv_field(f, items[i].e.notes, 1);
    }
    int ok = fflush(f) == 0 && fsync(fileno(f)) == 0;
    ok &= fclose(f) == 0;
    ok = ok && rename(tmp, full) == 0;
    if (!ok)
        unlink(tmp);
    if (ok)
        snprintf(msg, (size_t) len, ngettext("%d logins written to %s (readable by you only).",
                                             "%d logins written to %s (readable by you only).", (unsigned long) n), n, full);
    else
        snprintf(msg, (size_t) len, _("Writing %s failed."), full);
    return ok;
}

void passio_wipe(PassItem *items, int n)
{
    for (int i = 0; i < n; i++)
        pass_free(&items[i].e);
    explicit_bzero(items, sizeof *items * (size_t) n);
}

int passio_shred(const char *path)
{
    char full[1100];
    if (path[0] == '~' && getenv("HOME"))
        snprintf(full, sizeof full, "%s%s", getenv("HOME"), path + 1);
    else
        snprintf(full, sizeof full, "%s", path);
    struct stat st;
    /* only a plain file of yours, not through a link (it would zero the file it points to) */
    int fd = open(full, O_WRONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_uid != getuid()) {
        if (fd >= 0)
            close(fd);
        return 0;
    }
    char zero[4096] = { 0 };
    for (off_t left = st.st_size; left > 0; left -= (off_t) sizeof zero)
        if (write(fd, zero, left < (off_t) sizeof zero ? (size_t) left : sizeof zero) < 0)
            break;
    fsync(fd);
    close(fd);
    return unlink(full) == 0;
}
