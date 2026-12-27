/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxdroid: AIchatSX on the phone, as a web page.
 *
 *   slynxdroid --serve [--on IFACE]… [--page FILE]   started by AIchatSX, never by hand: fd 3 is its connection
 *   slynxdroid --pair       a code for one new phone, as QR code and address, good for 5 minutes
 *   slynxdroid --phones, --remove ID, --fingerprint, --cancel (the code)
 *   --json with --pair and --phones: for slynxsys (AI → AIchatSX), which draws the QR code itself
 *
 * A program of its own, because it listens on a network: a mistake here isn't in the process that types into
 * terminals. It listens on the addresses of the WireGuard interfaces (of all, or the ones --on names), never on
 * another kind of interface, and only takes what comes in through that interface.
 *
 * fd 3 is a socketpair, JSON lines. AIchatSX says {"rooms":[…]}, {"people":[…]}, {"theme":{…}}, {"line":{…}}, {"note":{…}},
 * {"picture":{"n","room","name","file"}}, {"face":{"who","dots"}}, {"cleared":ROOM}, {"paused":ROOM,"on":…}, {"reset":true}; from the phone comes
 * {"say":TEXT,"room":ROOM}, {"tick":NAME,"pc","room","persona","on"}, {"new_room":NAME}. It closes: slynxdroid ends. Nothing of the chat is on disk here.
 *
 * To the phone: HTTPS with a certificate of its own (the WireGuard server in the middle decrypts the tunnel).
 *   GET /  the page     POST /pair  code → key, as a cookie the page's script can't read
 *   GET /events  everything so far, then each new line, as server-sent events
 *   POST /say, /tick, /room   GET /picture/N, /face/ID
 * Without a paired phone's key there is only the page and /pair. */
#define _GNU_SOURCE
#include "droid.h"
#include "json.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/evp.h>
#include <poll.h>
#include <qrencode.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define UP 3                        /* AIchatSX */
#define MOST_CONN 32
#define MOST_LISTEN 8
#define MOST_KEPT 300               /* lines, notes and pictures for a phone that comes later */
#define MOST_LINE (1024 * 1024)     /* one line from AIchatSX */
#define MOST_WAITING (4 * 1024 * 1024)  /* not taken by a phone: it is gone */
#define MOST_PICTURE (24L * 1024 * 1024)
#define MOST_TEXT 8000
#define SLOW_MS 15000               /* a request has to be there, an answer taken a step further */
#define BEAT_MS 20000               /* a sign of life for the events; is the phone still paired */
#define LOOK_MS 5000                /* the interfaces: a tunnel may come later */
#define SAY_A_MINUTE 30
#define SET_A_MINUTE 60             /* ticks and new rooms */
#define MOST_FACES 64
#define DOTS 64                     /* a face: dots wide and high */
#define FACE_LEN (54 + DOTS * DOTS * 3)

typedef struct {
    int fd;
    unsigned index;                 /* the interface's number: a tunnel taken down and up again has a new one */
    char addr[INET_ADDRSTRLEN], iface[IF_NAMESIZE];
} Listen;

typedef struct {
    int fd, state, known;           /* HELLO, ASK, ANSWER, EVENTS; known: it showed a paired phone's key */
    short want;
    SSL *ssl;
    char host[INET_ADDRSTRLEN + 8]; /* the address it came to, with the port: Host and Origin must say so */
    char in[48 * 1024], key[KEY_HEX + 1];
    char *out;
    size_t got, n_out, done, cap;
    long long since, beat;
} Conn;
enum { HELLO, ASK, ANSWER, EVENTS };

typedef struct {
    enum { K_LINE, K_PICTURE } kind;
    char room[96], *json, *file;
    long long n;
} Kept;

static Listen L[MOST_LISTEN];
static int N_L;
static Conn *C[MOST_CONN];
static Kept K[MOST_KEPT];
static int N_K;
static struct { char who[96], id[33]; unsigned char *bmp; } F[MOST_FACES];     /* id: of its picture, "" a letter */
static int N_F;
static const char *const STATE[] = { "theme", "rooms", "people" };     /* the last one of each counts */
#define N_STATE 3
static char *LAST[N_STATE];
static struct { char room[96]; int on; } PAUSED[32];
static int N_PAUSED;
static const char *ON[MOST_LISTEN];
static int N_ON;
static char *PAGE, CSP[600];
static size_t PAGE_LEN;
static SSL_CTX *TLS;

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec * 1000LL + t.tv_nsec / 1000000;
}

/* ---- where it listens ---- */
static int is_wireguard(const char *iface)
{
    char path[100], l[100];
    int is = 0;
    snprintf(path, sizeof path, "/sys/class/net/%s/uevent", iface);
    FILE *f = strchr(iface, '/') ? NULL : fopen(path, "re");
    while (f && fgets(l, sizeof l, f))
        is |= !strcmp(l, "DEVTYPE=wireguard\n");
    if (f)
        fclose(f);
    return is;
}

static int wanted(const char *iface)
{
    int named = !N_ON;
    for (int i = 0; i < N_ON; i++)
        named |= !strcmp(ON[i], iface);
    return named && is_wireguard(iface);        /* also when it's named: the Wi-Fi never */
}

/* the addresses there are now: into a (each iface's first IPv4) */
static int addresses(Listen *a)
{
    struct ifaddrs *all = NULL;
    int n = 0;
    if (getifaddrs(&all) != 0)
        return -1;
    for (struct ifaddrs *i = all; i && n < MOST_LISTEN; i = i->ifa_next) {
        if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !(i->ifa_flags & IFF_UP) || !wanted(i->ifa_name))
            continue;
        a[n].fd = -1;
        if (!(a[n].index = if_nametoindex(i->ifa_name)))     /* gone meanwhile */
            continue;
        snprintf(a[n].iface, sizeof a[n].iface, "%s", i->ifa_name);
        if (inet_ntop(AF_INET, &((struct sockaddr_in *) (void *) i->ifa_addr)->sin_addr, a[n].addr, sizeof a[n].addr))
            n++;
    }
    freeifaddrs(all);
    return n;
}

static int same(const Listen *a, const Listen *b)
{
    return a->index == b->index && !strcmp(a->addr, b->addr) && !strcmp(a->iface, b->iface);
}

static int listen_on(const Listen *a)
{
    struct sockaddr_in at = { .sin_family = AF_INET, .sin_port = htons(DROID_PORT) };
    int one = 1, fd = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
    if (fd < 0)
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    /* the interface too: else somebody on the Wi-Fi reaches the tunnel's address through it */
    if (inet_pton(AF_INET, a->addr, &at.sin_addr) == 1 &&
        setsockopt(fd, SOL_SOCKET, SO_BINDTODEVICE, a->iface, (socklen_t) strlen(a->iface)) == 0 &&
        bind(fd, (struct sockaddr *) &at, sizeof at) == 0 && listen(fd, 16) == 0)
        return fd;
    fprintf(stderr, "slynxdroid: %s (%s): %s\n", a->addr, a->iface, strerror(errno));
    close(fd);
    return -1;
}

static void look(void)
{
    Listen a[MOST_LISTEN];
    int n = addresses(a);
    if (n < 0)
        return;
    for (int i = N_L - 1; i >= 0; i--) {
        int there = 0;
        for (int k = 0; k < n; k++)
            there |= same(&a[k], &L[i]);
        if (!there) {
            close(L[i].fd);
            L[i] = L[--N_L];
        }
    }
    for (int k = 0; k < n && N_L < MOST_LISTEN; k++) {
        int there = 0;
        for (int i = 0; i < N_L; i++)
            there |= same(&a[k], &L[i]);
        if (!there && (a[k].fd = listen_on(&a[k])) >= 0) {
            L[N_L++] = a[k];
            fprintf(stderr, "slynxdroid: https://%s:%d (%s)\n", a[k].addr, DROID_PORT, a[k].iface);
        }
    }
}

/* ---- the page ---- */
static int page_hash(const char *from, const char *open, const char *close, char out[64])
{
    const char *a = strstr(from, open), *b = a ? strstr(a, close) : NULL;
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned n = 0;
    if (!b)
        return 0;
    a += strlen(open);
    return EVP_Digest(a, (size_t) (b - a), d, &n, EVP_sha256(), NULL) && EVP_EncodeBlock((unsigned char *) out, d, (int) n) > 0;
}

/* only the page's own script and style run: known by their sum, so nothing said in the chat can become one */
static int page_read(const char *path)
{
    struct stat st;
    char js[64], css[64];
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0 || fstat(fd, &st) != 0 || st.st_size <= 0 || st.st_size > 1024 * 1024 || !(PAGE = calloc(1, (size_t) st.st_size + 1)) ||
        read(fd, PAGE, (size_t) st.st_size) != st.st_size) {
        if (fd >= 0)
            close(fd);
        return 0;
    }
    close(fd);
    PAGE_LEN = (size_t) st.st_size;
    if (!page_hash(PAGE, "<script>", "</script>", js) || !page_hash(PAGE, "<style>", "</style>", css))
        return 0;
    snprintf(CSP, sizeof CSP, "default-src 'none'; script-src 'sha256-%s'; style-src 'sha256-%s'; img-src 'self' data:; "
             "connect-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'", js, css);
    return 1;
}

/* ---- answers ---- */
static int out_add(Conn *c, const void *s, size_t n)
{
    if (c->done && c->done == c->n_out)
        c->done = c->n_out = 0;
    if (c->n_out + n > c->cap) {
        size_t cap = (c->n_out + n) * 3 / 2 + 1024;
        char *more = realloc(c->out, cap);
        if (!more)
            return 0;
        c->out = more;
        c->cap = cap;
    }
    if (n)
        memcpy(c->out + c->n_out, s, n);
    c->n_out += n;
    return 1;
}

static void answer(Conn *c, int code, const char *type, const char *more, const void *body, size_t n)
{
    static const struct { int code; const char *s; } WORDS[] = { { 200, "OK" }, { 204, "No Content" }, { 400, "Bad Request" },
        { 401, "Unauthorized" }, { 403, "Forbidden" }, { 404, "Not Found" }, { 405, "Method Not Allowed" }, { 411, "Length Required" },
        { 413, "Content Too Large" }, { 414, "URI Too Long" }, { 429, "Too Many Requests" }, { 431, "Request Header Fields Too Large" },
        { 503, "Service Unavailable" } };
    const char *s = "Error";
    char h[1400];
    for (size_t i = 0; i < sizeof WORDS / sizeof WORDS[0]; i++)
        if (WORDS[i].code == code)
            s = WORDS[i].s;
    int k = snprintf(h, sizeof h, "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nConnection: close\r\n"
                     "Cache-Control: no-store\r\nX-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\n"
                     "Cross-Origin-Resource-Policy: same-origin\r\nContent-Security-Policy: %s\r\n%s\r\n",
                     code, s, type, n, CSP, more ? more : "");
    c->state = ANSWER;
    c->want = POLLOUT;
    if (k <= 0 || k >= (int) sizeof h || !out_add(c, h, (size_t) k) || !out_add(c, body, n))
        c->state = -1;
}

static void answer_word(Conn *c, int code) { answer(c, code, "text/plain", NULL, "", 0); }

static int event(Conn *c, const char *json)
{
    return out_add(c, "data: ", 6) && out_add(c, json, strlen(json)) && out_add(c, "\n\n", 2);
}

static void everybody(const char *json)
{
    for (int i = 0; i < MOST_CONN; i++)
        if (C[i] && C[i]->state == EVENTS) {
            if (C[i]->n_out - C[i]->done > MOST_WAITING || !event(C[i], json))
                C[i]->state = -1;
            else
                C[i]->want = POLLIN | POLLOUT;
        }
}

static char *paused_json(int i)
{
    SxJson *j = sx_json_new_object();
    sx_json_set(j, "paused", sx_json_new_string(PAUSED[i].room));
    sx_json_set(j, "on", sx_json_new_bool(PAUSED[i].on));
    char *s = sx_json_write(j, 0);
    sx_json_free(j);
    return s;
}

static char *face_json(int i)
{
    SxJson *j = sx_json_new_object(), *o = sx_json_new_object();
    sx_json_set(o, "who", sx_json_new_string(F[i].who));
    sx_json_set(o, "id", sx_json_new_string(F[i].id));
    sx_json_set(j, "face", o);
    char *s = sx_json_write(j, 0);
    sx_json_free(j);
    return s;
}

static void events(Conn *c, const char *key)
{
    static const char H[] = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nCache-Control: no-store\r\nConnection: close\r\n"
                            "X-Content-Type-Options: nosniff\r\n\r\n";
    int ok = out_add(c, H, sizeof H - 1) && event(c, "{\"hello\":1}");
    for (int i = 0; ok && i < N_STATE; i++)
        ok = !LAST[i] || event(c, LAST[i]);
    for (int i = 0; ok && i < N_PAUSED; i++) {
        char *s = paused_json(i);
        ok = s && event(c, s);
        free(s);
    }
    for (int i = 0; ok && i < N_F; i++) {
        char *s = *F[i].id ? face_json(i) : NULL;
        ok = !*F[i].id || (s && event(c, s));
        free(s);
    }
    for (int i = 0; ok && i < N_K; i++)
        ok = event(c, K[i].json);
    memcpy(c->key, key, sizeof c->key);
    keys_seen(key);
    c->state = ok ? EVENTS : -1;
    c->want = POLLIN | POLLOUT;
    c->beat = now_ms();
}

static const char *picture_type(const unsigned char *b, size_t n)
{
    if (n > 8 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8))
        return "image/png";
    if (n > 3 && !memcmp(b, "\xff\xd8\xff", 3))
        return "image/jpeg";
    if (n > 12 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WEBP", 4))
        return "image/webp";
    if (n > 6 && (!memcmp(b, "GIF87a", 6) || !memcmp(b, "GIF89a", 6)))
        return "image/gif";
    return NULL;                    /* a BMP or anything else: not sent */
}

/* only what AIchatSX named, by its number: a path never comes from the phone */
static void picture(Conn *c, const char *number)
{
    char *end = NULL;
    long long n = strtoll(number, &end, 10);
    const char *file = NULL;
    for (int i = 0; *number >= '0' && *number <= '9' && !*end && i < N_K; i++)
        if (K[i].kind == K_PICTURE && K[i].n == n)
            file = K[i].file;
    struct stat st;
    int fd = file ? open(file, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK) : -1;
    unsigned char *b = NULL;
    const char *type = NULL;
    if (fd >= 0 && fstat(fd, &st) == 0 && S_ISREG(st.st_mode) && st.st_size > 0 && st.st_size <= MOST_PICTURE &&
        (b = malloc((size_t) st.st_size)) && read(fd, b, (size_t) st.st_size) == st.st_size)
        type = picture_type(b, (size_t) st.st_size);
    if (type)
        answer(c, 200, type, NULL, b, (size_t) st.st_size);
    else
        answer_word(c, 404);
    if (fd >= 0)
        close(fd);
    free(b);
}

/* by the id the page was told, looked up here. Another picture has another id: the phone may keep it */
static void face(Conn *c, const char *id)
{
    for (int i = 0; *id && i < N_F; i++)
        if (!strcmp(F[i].id, id)) {
            answer(c, 200, "image/bmp", NULL, F[i].bmp, FACE_LEN);
            return;
        }
    answer_word(c, 404);
}

static int up_send(const char *s, size_t n)
{
    while (n) {
        ssize_t k = send(UP, s, n, MSG_NOSIGNAL);
        if (k < 0 && errno == EINTR)
            continue;
        if (k < 0 && errno == EAGAIN) {
            struct pollfd p = { UP, POLLOUT, 0 };
            if (poll(&p, 1, 2000) > 0)
                continue;
        }
        if (k <= 0)
            return 0;
        s += k;
        n -= (size_t) k;
    }
    return 1;
}

static void up_json(Conn *c, SxJson *o)     /* takes o */
{
    char *s = sx_json_write(o, 0);          /* a newline in the text is \n in here: one line stays one */
    int ok = s && up_send(s, strlen(s)) && up_send("\n", 1);
    free(s);
    sx_json_free(o);
    answer_word(c, ok ? 204 : 503);
}

/* 1: the n-th within a minute already; else this one counts. at: the last n */
static int too_often(long long *at, int *next, int n)
{
    long long now = now_ms();
    if (at[*next] && now - at[*next] < 60000)
        return 1;
    at[*next] = now;
    *next = (*next + 1) % n;
    return 0;
}

static void say(Conn *c, const SxJson *j)
{
    static long long at[SAY_A_MINUTE];
    static int next;
    const char *text = sx_json_str(sx_json_get(j, "text")), *room = sx_json_str(sx_json_get(j, "room"));
    if (!text || !room || !text[strspn(text, " \t\r\n")] || strlen(text) > MOST_TEXT || strlen(room) >= sizeof K[0].room) {
        answer_word(c, 400);
        return;
    }
    if (too_often(at, &next, SAY_A_MINUTE)) {
        answer_word(c, 429);
        return;
    }
    SxJson *o = sx_json_new_object();
    sx_json_set(o, "say", sx_json_new_string(text));
    sx_json_set(o, "room", sx_json_new_string(room));
    up_json(c, o);
}

/* a session's or persona's tick, or a new room: AIchatSX looks whether there is such a one */
static void set(Conn *c, const SxJson *j, int is_room)
{
    static long long at[SET_A_MINUTE];
    static int next;
    const char *name = sx_json_str(sx_json_get(j, "name")), *pc = sx_json_str(sx_json_get(j, "pc")),
               *room = sx_json_str(sx_json_get(j, "room"));
    if (!name || !name[strspn(name, " \t\r\n")] || strlen(name) >= sizeof K[0].room ||
        (!is_room && (!pc || !room || strlen(pc) >= sizeof K[0].room || strlen(room) >= sizeof K[0].room ||
                      !sx_json_is(sx_json_get(j, "on"), SX_JSON_BOOL)))) {
        answer_word(c, 400);
        return;
    }
    if (too_often(at, &next, SET_A_MINUTE)) {
        answer_word(c, 429);
        return;
    }
    SxJson *o = sx_json_new_object();
    sx_json_set(o, is_room ? "new_room" : "tick", sx_json_new_string(name));
    if (!is_room) {
        sx_json_set(o, "pc", sx_json_new_string(pc));
        sx_json_set(o, "room", sx_json_new_string(room));
        sx_json_set(o, "persona", sx_json_new_bool(sx_json_bool(sx_json_get(j, "persona"), 0)));
        sx_json_set(o, "on", sx_json_new_bool(sx_json_bool(sx_json_get(j, "on"), 0)));
    }
    up_json(c, o);
}

static void pair(Conn *c, const SxJson *j)
{
    char key[KEY_HEX + 1] = "", h[200];
    if (!keys_pair(sx_json_str_or(sx_json_get(j, "code"), ""), sx_json_str_or(sx_json_get(j, "name"), ""), key)) {
        answer_word(c, 403);
        return;
    }
    snprintf(h, sizeof h, "Set-Cookie: __Host-slynxdroid=%s; Path=/; Secure; HttpOnly; SameSite=Strict; Max-Age=34560000\r\n", key);
    answer(c, 204, "text/plain", h, "", 0);
    OPENSSL_cleanse(key, sizeof key);
    OPENSSL_cleanse(h, sizeof h);
}

static void request(Conn *c, const Request *r)
{
    char origin[sizeof c->host + 16];
    int post = !strcmp(r->method, "POST"), get = !strcmp(r->method, "GET");
    snprintf(origin, sizeof origin, "https://%s", c->host);
    /* another name for this address (DNS rebinding) or another site's page: no */
    if (strcmp(r->host, c->host) || (*r->origin && strcmp(r->origin, origin)) || (post && !*r->origin)) {
        answer_word(c, 403);
        return;
    }
    if (!get && !post) {
        answer_word(c, 405);
        return;
    }
    if (get && !strcmp(r->path, "/")) {
        answer(c, 200, "text/html; charset=utf-8", NULL, PAGE, PAGE_LEN);
        return;
    }
    int is_pair = post && !strcmp(r->path, "/pair");
    if (!is_pair && !keys_ok(r->key)) {
        answer_word(c, 401);
        return;
    }
    c->known = !is_pair;
    if (get && !strcmp(r->path, "/events")) {
        events(c, r->key);
        return;
    }
    if (get && !strncmp(r->path, "/picture/", 9)) {
        picture(c, r->path + 9);
        return;
    }
    if (get && !strncmp(r->path, "/face/", 6)) {
        face(c, r->path + 6);
        return;
    }
    int is_tick = !strcmp(r->path, "/tick"), is_room = !strcmp(r->path, "/room");
    if (!post || (!is_pair && !is_tick && !is_room && strcmp(r->path, "/say"))) {
        answer_word(c, 404);
        return;
    }
    SxJson *j = strncasecmp(r->type, "application/json", 16) ? NULL : sx_json_parse(c->in + r->body, r->len, NULL);
    if (!sx_json_is(j, SX_JSON_OBJECT))
        answer_word(c, 400);
    else if (is_pair)
        pair(c, j);
    else if (is_tick || is_room)
        set(c, j, is_room);
    else
        say(c, j);
    sx_json_free(j);
}

/* ---- connections ---- */
static void drop(int i)
{
    Conn *c = C[i];
    C[i] = NULL;
    SSL_free(c->ssl);
    close(c->fd);
    free(c->out);
    OPENSSL_cleanse(c, sizeof *c);
    free(c);
}

static void come(const Listen *l)
{
    int fd = accept4(l->fd, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK), at = -1;
    if (fd < 0)
        return;
    for (int i = 0; i < MOST_CONN && at < 0; i++)
        if (!C[i])
            at = i;
    if (at < 0) {                   /* all taken: the oldest without a key makes room, a phone always gets in */
        for (int i = 0; i < MOST_CONN; i++)
            if (!C[i]->known && (at < 0 || C[i]->since < C[at]->since))
                at = i;
        if (at >= 0)
            drop(at);
    }
    Conn *c = at >= 0 ? calloc(1, sizeof *c) : NULL;
    if (!c || !(c->ssl = SSL_new(TLS)) || SSL_set_fd(c->ssl, fd) != 1) {
        if (c)
            SSL_free(c->ssl);
        free(c);
        close(fd);
        return;
    }
    SSL_set_accept_state(c->ssl);
    c->fd = fd;
    c->want = POLLIN;
    c->since = now_ms();
    snprintf(c->host, sizeof c->host, "%s:%d", l->addr, DROID_PORT);
    C[at] = c;
}

/* 1: go on now, 0: wait for the socket, -1: over */
static int step(Conn *c, int r)
{
    if (r > 0)
        return 1;
    int e = SSL_get_error(c->ssl, r);
    if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE)
        return -1;
    c->want = e == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT;
    return 0;
}

static int serve(Conn *c)           /* 0: over */
{
    ERR_clear_error();
    if (c->state == HELLO) {
        int k = step(c, SSL_do_handshake(c->ssl));
        if (k <= 0)
            return k == 0;
        c->state = ASK;
    }
    while (c->state == ASK) {
        if (c->got == sizeof c->in)
            return 0;
        int r = SSL_read(c->ssl, c->in + c->got, (int) (sizeof c->in - c->got)), k = step(c, r);
        if (k <= 0)
            return k == 0;
        c->got += (size_t) r;
        Request q;
        int ok = http_parse(c->in, c->got, &q);
        if (ok < 0)
            answer_word(c, -ok);
        else if (ok)
            request(c, &q);
        if (ok) {
            c->since = now_ms();
            OPENSSL_cleanse(&q, sizeof q);
            OPENSSL_cleanse(c->in, sizeof c->in);
        }
    }
    if (c->state == EVENTS) {       /* nothing more is asked here: only whether it is still there */
        char b[256];
        int r = SSL_read(c->ssl, b, sizeof b);
        if (step(c, r) < 0)
            return 0;
        ERR_clear_error();
        c->want = POLLIN;
    }
    while ((c->state == ANSWER || c->state == EVENTS) && c->done < c->n_out) {
        size_t n = c->n_out - c->done;
        int r = SSL_write(c->ssl, c->out + c->done, (int) (n > 65536 ? 65536 : n)), k = step(c, r);
        if (k < 0)
            return 0;
        if (!k) {
            if (c->state == EVENTS)
                c->want |= POLLIN;
            return 1;
        }
        c->done += (size_t) r;
        c->since = now_ms();
    }
    if (c->state == ANSWER) {
        SSL_shutdown(c->ssl);
        return 0;
    }
    if (c->state == EVENTS)
        c->since = now_ms();
    return c->state >= 0;
}

/* ---- from AIchatSX ---- */
static void kept_drop(int i)
{
    free(K[i].json);
    free(K[i].file);
    memmove(K + i, K + i + 1, (size_t) (--N_K - i) * sizeof *K);
}

static void keep(int kind, const SxJson *one, const char *json)
{
    if (N_K == MOST_KEPT)
        kept_drop(0);
    Kept *k = &K[N_K];
    memset(k, 0, sizeof *k);
    k->kind = kind;
    k->n = sx_json_int(sx_json_get(one, "n"), 0);
    snprintf(k->room, sizeof k->room, "%s", sx_json_str_or(sx_json_get(one, "room"), ""));
    k->json = strdup(json);
    k->file = kind == K_PICTURE ? strdup(sx_json_str_or(sx_json_get(one, "file"), "")) : NULL;
    if (k->json)
        N_K++;
    else
        free(k->file);
}

/* its dots, 6 hex digits each, as a BMP: every browser takes one, and no library is needed. 1: another one now */
static int face_kept(const char *who, const char *dots, int *at)
{
    int i = 0;
    size_t n = strlen(dots);
    if (!*who || strlen(who) >= sizeof F[0].who || (n && (n != DOTS * DOTS * 6 || strspn(dots, "0123456789abcdef") != n)))
        return 0;
    while (i < N_F && strcmp(F[i].who, who))
        i++;
    if (i == MOST_FACES)
        return 0;
    unsigned char *b = n ? calloc(1, FACE_LEN) : NULL, d[EVP_MAX_MD_SIZE];
    char id[sizeof F[0].id] = "";
    if (n && !b)
        return 0;
    if (b) {
        static const unsigned char H[] = { 'B', 'M', FACE_LEN & 255, FACE_LEN >> 8, 0, 0, 0, 0, 0, 0, 54, 0, 0, 0,
            40, 0, 0, 0, DOTS, 0, 0, 0, DOTS, 0, 0, 0, 1, 0, 24 };
        memcpy(b, H, sizeof H);
        for (int y = 0; y < DOTS; y++)          /* from the lowest row up, blue first */
            for (int x = 0; x < DOTS; x++) {
                char one[7];
                memcpy(one, dots + (y * DOTS + x) * 6, 6);
                one[6] = 0;
                unsigned long v = strtoul(one, NULL, 16);
                unsigned char *p = b + 54 + ((DOTS - 1 - y) * DOTS + x) * 3;
                p[0] = v & 255, p[1] = v >> 8 & 255, p[2] = v >> 16 & 255;
            }
        if (!EVP_Digest(b, FACE_LEN, d, NULL, EVP_sha256(), NULL)) {
            free(b);
            return 0;
        }
        for (int k = 0; k < 16; k++)
            snprintf(id + k * 2, 3, "%02x", d[k]);
    }
    if (i == N_F) {
        snprintf(F[i].who, sizeof F[i].who, "%s", who);
        N_F++;
    }
    free(F[i].bmp);
    F[i].bmp = b;
    int other = strcmp(F[i].id, id) != 0;
    memcpy(F[i].id, id, sizeof id);
    *at = i;
    return other;
}

static void told(const char *line)
{
    SxJson *j = sx_json_parse(line, (size_t) -1, NULL), *one;
    if (!sx_json_is(j, SX_JSON_OBJECT)) {
        sx_json_free(j);
        return;
    }
    const char *room;
    char *s = NULL;
    int is = 0;
    while (is < N_STATE && !sx_json_get(j, STATE[is]))
        is++;
    if (is < N_STATE) {
        if ((s = sx_json_write(j, 0))) {
            free(LAST[is]);
            LAST[is] = strdup(s);
        }
    } else if (sx_json_get(j, "reset")) {   /* all of it follows anew */
        while (N_K)
            kept_drop(N_K - 1);
        while (N_F) {                       /* the slot empty: the same face counts as a new one again */
            free(F[--N_F].bmp);
            memset(&F[N_F], 0, sizeof F[0]);
        }
        N_PAUSED = 0;
        s = strdup("{\"hello\":1}");
    } else if ((one = sx_json_get(j, "line")) || (one = sx_json_get(j, "note"))) {
        if ((s = sx_json_write(j, 0)))
            keep(K_LINE, one, s);
    } else if ((one = sx_json_get(j, "picture"))) {
        SxJson *o = sx_json_new_object(), *p = sx_json_new_object();        /* all but the path */
        for (size_t i = 0; i < sx_json_len(one); i++)
            if (strcmp(sx_json_key_at(one, i), "file"))
                sx_json_set(p, sx_json_key_at(one, i), sx_json_copy(sx_json_at(one, i)));
        sx_json_set(o, "picture", p);
        if ((s = sx_json_write(o, 0)))
            keep(K_PICTURE, one, s);
        sx_json_free(o);
    } else if ((one = sx_json_get(j, "face"))) {
        int i;
        if (face_kept(sx_json_str_or(sx_json_get(one, "who"), ""), sx_json_str_or(sx_json_get(one, "dots"), ""), &i))
            s = face_json(i);
    } else if ((room = sx_json_str(sx_json_get(j, "cleared")))) {
        for (int i = N_K - 1; i >= 0; i--)
            if (!strcmp(K[i].room, room))
                kept_drop(i);
        s = sx_json_write(j, 0);
    } else if ((room = sx_json_str(sx_json_get(j, "paused")))) {
        int i = 0;
        while (i < N_PAUSED && strcmp(PAUSED[i].room, room))
            i++;
        if (i < (int) (sizeof PAUSED / sizeof PAUSED[0])) {
            if (i == N_PAUSED)
                N_PAUSED++;
            snprintf(PAUSED[i].room, sizeof PAUSED[i].room, "%s", room);
            PAUSED[i].on = sx_json_bool(sx_json_get(j, "on"), 0);
            s = paused_json(i);
        }
    }
    if (s)
        everybody(s);
    free(s);
    sx_json_free(j);
}

static int up_heard(void)           /* 0: AIchatSX is gone */
{
    static char *b;
    static size_t n, cap;
    if (cap - n < 65536) {
        if (cap >= MOST_LINE)
            return 0;
        char *more = realloc(b, cap + 65536 * 2);
        if (!more)
            return 0;
        b = more;
        cap += 65536 * 2;
    }
    ssize_t k = recv(UP, b + n, cap - n - 1, MSG_DONTWAIT);
    if (k < 0 && (errno == EINTR || errno == EAGAIN))
        return 1;
    if (k <= 0)
        return 0;
    n += (size_t) k;
    size_t at = 0;
    for (char *e; (e = memchr(b + at, '\n', n - at)); at = (size_t) (e - b) + 1) {
        *e = 0;
        told(b + at);
    }
    memmove(b, b + at, n -= at);
    return 1;
}

static int run(const char *page)
{
    struct stat st;
    if (fstat(UP, &st) != 0 || !S_ISSOCK(st.st_mode)) {
        fprintf(stderr, "slynxdroid: AIchatSX starts it (slynxsys → AI → AIchatSX)\n");
        return 2;
    }
    if (!page_read(page)) {
        fprintf(stderr, "slynxdroid: no page (%s)\n", page);
        return 1;
    }
    signal(SIGPIPE, SIG_IGN);
    struct rlimit none = { 0, 0 };
    setrlimit(RLIMIT_CORE, &none);
    prctl(PR_SET_DUMPABLE, 0);
    prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    keys_serving();
    TLS = SSL_CTX_new(TLS_server_method());
    if (!TLS || !SSL_CTX_set_min_proto_version(TLS, TLS1_3_VERSION))
        return 1;
    SSL_CTX_set_mode(TLS, SSL_MODE_ENABLE_PARTIAL_WRITE | SSL_MODE_ACCEPT_MOVING_WRITE_BUFFER);
#ifdef SSL_OP_IGNORE_UNEXPECTED_EOF         /* OpenSSL 3 */
    SSL_CTX_set_options(TLS, SSL_OP_IGNORE_UNEXPECTED_EOF);
#endif
    int cert = 0;
    long long looked = -LOOK_MS;
    for (;;) {
        long long now = now_ms();
        if (now - looked >= LOOK_MS) {
            looked = now;
            Listen a[MOST_LISTEN];
            int n = cert ? 1 : addresses(a);
            if (!cert && n > 0) {           /* not before there is an address: it goes into the certificate */
                const char *at[MOST_LISTEN];
                for (int i = 0; i < n; i++)
                    at[i] = a[i].addr;
                if (!(cert = keys_cert(TLS, at, n))) {
                    fprintf(stderr, "slynxdroid: no certificate\n");
                    return 1;
                }
            }
            if (cert)
                look();
        }
        struct pollfd p[1 + MOST_LISTEN + MOST_CONN];
        int who[MOST_CONN], n = 0, nl = N_L;
        p[0] = (struct pollfd) { UP, POLLIN, 0 };
        for (int i = 0; i < nl; i++)
            p[1 + i] = (struct pollfd) { L[i].fd, POLLIN, 0 };
        for (int i = 0; i < MOST_CONN; i++)
            if (C[i]) {
                p[1 + nl + n] = (struct pollfd) { C[i]->fd, C[i]->want, 0 };
                who[n++] = i;
            }
        if (poll(p, (nfds_t) (1 + nl + n), 1000) < 0 && errno != EINTR)
            return 1;
        now = now_ms();
        if (keys_changed())                 /* a phone was removed: its open page ends now */
            for (int i = 0; i < MOST_CONN; i++)
                if (C[i] && C[i]->state == EVENTS && !keys_ok(C[i]->key))
                    C[i]->state = -1;
        for (int i = 0; i < n; i++)
            if (p[1 + nl + i].revents && !serve(C[who[i]]))
                drop(who[i]);
        for (int i = 0; i < nl; i++)
            if (p[1 + i].revents & POLLIN)
                come(&L[i]);
        if (p[0].revents && !up_heard())
            return 0;
        for (int i = 0; i < MOST_CONN; i++) {
            Conn *c = C[i];
            if (!c)
                continue;
            int over = c->state < 0;
            if (c->state == EVENTS && now - c->beat >= BEAT_MS) {
                c->beat = now;
                over |= !keys_ok(c->key) || !out_add(c, ":\n\n", 3);
                if (!over)
                    keys_seen(c->key);
                c->want = POLLIN | POLLOUT;
            }
            over |= (c->state != EVENTS || c->done < c->n_out) && now - c->since > (c->state == EVENTS ? 3 * SLOW_MS : SLOW_MS);
            if (over)
                drop(i);
        }
    }
}

/* ---- by hand, and for slynxsys ---- */
static int fingerprint(char out[3 * EVP_MAX_MD_SIZE + 1])      /* the certificate's; "" and 0: none yet */
{
    char path[1100];
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned n = 0;
    *out = 0;
    FILE *f = keys_dir(path, sizeof path, "cert.pem") ? fopen(path, "re") : NULL;
    X509 *x = f ? PEM_read_X509(f, NULL, NULL, NULL) : NULL;
    if (f)
        fclose(f);
    int ok = x && X509_digest(x, EVP_sha256(), d, &n);
    X509_free(x);
    for (unsigned i = 0; ok && i < n; i++)
        snprintf(out + 3 * i, 4, "%02X%s", d[i], i + 1 < n ? ":" : "");
    return ok;
}

/* {"seconds":300,"served":true,"fingerprint":"AB:…","at":[{"iface","address","url"}]}; "at" empty: no tunnel, no code */
static int pair_json(const Listen *a, int n, const char *code)
{
    char url[200], fp[3 * EVP_MAX_MD_SIZE + 1];
    SxJson *o = sx_json_new_object(), *at = sx_json_new_array();
    for (int i = 0; i < n; i++) {
        SxJson *one = sx_json_new_object();
        snprintf(url, sizeof url, "https://%s:%d", a[i].addr, DROID_PORT);
        sx_json_set(one, "iface", sx_json_new_string(a[i].iface));
        sx_json_set(one, "address", sx_json_new_string(url));
        snprintf(url, sizeof url, "https://%s:%d/#%s", a[i].addr, DROID_PORT, code);
        sx_json_set(one, "url", sx_json_new_string(url));
        sx_json_push(at, one);
    }
    if (n && !fingerprint(fp)) {        /* the server never ran yet: made now, so the window can show it */
        const char *at4[MOST_LISTEN];
        SSL_CTX *ctx = SSL_CTX_new(TLS_server_method());
        for (int i = 0; i < n; i++)
            at4[i] = a[i].addr;
        if (ctx && keys_cert(ctx, at4, n))
            fingerprint(fp);
        SSL_CTX_free(ctx);
    } else if (!n) {
        fingerprint(fp);
    }
    sx_json_set(o, "seconds", sx_json_new_int(PAIR_S));
    sx_json_set(o, "served", sx_json_new_bool(keys_served()));
    sx_json_set(o, "fingerprint", sx_json_new_string(fp));
    sx_json_set(o, "at", at);
    char *text = sx_json_write(o, 0);
    int bad = !text;
    if (text) {
        puts(text);
        OPENSSL_cleanse(text, strlen(text));
    }
    free(text);
    sx_json_free(o);
    OPENSSL_cleanse(url, sizeof url);
    return bad;
}

static int show_pair(int json)
{
    Listen a[MOST_LISTEN];
    char code[KEY_HEX + 1] = "", url[200];
    int n = addresses(a);
    if (n <= 0 && json)
        return pair_json(a, 0, "");
    if (n <= 0) {
        fprintf(stderr, "slynxdroid: no WireGuard tunnel is up\n");
        return 1;
    }
    if (!keys_code_new(code)) {
        fprintf(stderr, "slynxdroid: no code (XDG_RUNTIME_DIR, ~/.config/slynx)\n");
        return 1;
    }
    if (json) {
        int r = pair_json(a, n, code);
        OPENSSL_cleanse(code, sizeof code);
        return r;
    }
    for (int i = 0; i < n; i++) {
        snprintf(url, sizeof url, "https://%s:%d/#%s", a[i].addr, DROID_PORT, code);
        QRcode *q = QRcode_encodeString8bit(url, 0, QR_ECLEVEL_L);
        printf("%s\n%s\n", a[i].iface, url);
        for (int y = -2; q && y < q->width + 2; y += 2) {
            for (int x = -2; x < q->width + 2; x++) {
#define DARK(X, Y) ((X) >= 0 && (Y) >= 0 && (X) < q->width && (Y) < q->width && (q->data[(Y) * q->width + (X)] & 1))
                int up = DARK(x, y), down = DARK(x, y + 1);
#undef DARK
                fputs(up ? down ? " " : "▄" : down ? "▀" : "█", stdout);
            }
            putchar('\n');
        }
        QRcode_free(q);
    }
    OPENSSL_cleanse(code, sizeof code);
    OPENSSL_cleanse(url, sizeof url);
    return 0;
}

static int show_fingerprint(void)
{
    char fp[3 * EVP_MAX_MD_SIZE + 1];
    if (!fingerprint(fp)) {
        fprintf(stderr, "slynxdroid: no certificate yet\n");
        return 1;
    }
    puts(fp);
    return 0;
}

int main(int argc, char **argv)
{
    const char *what = argc > 1 ? argv[1] : "", *page = SLYNX_DATADIR "/slynxdroid/page.html";
    int bad = 0, json = 0;
    if (!strcmp(what, "--remove") && argc == 3) {
        if (keys_remove(argv[2]))
            return 0;
        fprintf(stderr, "slynxdroid: no such phone (slynxdroid --phones)\n");
        return 1;
    }
    for (int i = 2; i < argc; i++)
        if (!strcmp(argv[i], "--on") && i + 1 < argc && N_ON < MOST_LISTEN)
            ON[N_ON++] = argv[++i];
        else if (!strcmp(argv[i], "--page") && i + 1 < argc)
            page = argv[++i];
        else if (!strcmp(argv[i], "--json"))
            json = 1;
        else
            bad = 1;
    if (!bad && !strcmp(what, "--serve"))
        return run(page);
    if (!bad && !strcmp(what, "--pair"))
        return show_pair(json);
    if (!bad && !strcmp(what, "--phones"))
        return keys_list(json);
    if (!bad && !strcmp(what, "--fingerprint"))
        return show_fingerprint();
    if (!bad && !strcmp(what, "--cancel")) {
        keys_code_void();
        return 0;
    }
    fprintf(stderr, "use: slynxdroid --pair [--on IFACE] | --cancel | --phones | --remove ID | --fingerprint\n"
                    "     --serve is for AIchatSX\n");
    return 2;
}
