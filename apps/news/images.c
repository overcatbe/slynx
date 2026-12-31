/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The cards' pictures: fetched with the news, so no site sees when somebody reads. Only for the newest PICTURED of each
 * category, in img/ beside the list, <hash of the article's address>.jpg|png|webp by what's in the file, not by what it's
 * called; .no: there's none to be had. Gone from the list or too old: the file goes too. */
#define _GNU_SOURCE
#include "news.h"
#include "../aicovesx/buf.h"
#include "../../lib/slynx.h"
#include <arpa/inet.h>
#include <netdb.h>
#include <netinet/in.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define PICTURED 120
#define PICTURE_MOST "2000000"          /* bytes */
#define SIDE_MOST 5000                  /* pixels; and all of them: */
#define PIXELS_MOST 12000000L
#define PASSES_MOST 100

static const char *const EXT[] = { "jpg", "png", "webp", "no" };

static void base_of(const char *url, char *out, size_t n)
{
    uint64_t h = 14695981039346656037u;
    char dir[1000];
    for (const char *p = url; *p; p++)
        h = (h ^ (unsigned char) *p) * 1099511628211u;
    news_dir(dir, sizeof dir);
    snprintf(out, n, "%s/img/%016llx", dir, (unsigned long long) h);
}

int news_picture(const SxJson *o, char *out, size_t n)
{
    char base[1100];
    base_of(sx_json_str_or(sx_json_get(o, "url"), ""), base, sizeof base);
    for (int i = 0; i < 3; i++) {
        snprintf(out, n, "%s.%s", base, EXT[i]);
        if (access(out, R_OK) == 0)
            return 1;
    }
    *out = 0;
    return 0;
}

/* the host of an address, and its port ("" where there's none to be had) */
static void host_of(const char *url, char *host, size_t n, int *port)
{
    const char *h = strstr(url, "://");
    *host = 0;
    *port = !strncasecmp(url, "https", 5) ? 443 : 80;
    if (!h)
        return;
    h += 3;
    size_t l = strcspn(h, "/?#");
    const char *user = memrchr(h, '@', l), *colon;
    if (user)
        l -= (size_t) (user + 1 - h), h = user + 1;
    colon = memchr(h, ':', l);
    if (colon && colon + 1 < h + l && colon[1] >= '0' && colon[1] <= '9')      /* "x.com:/": the usual one, as curl has it */
        *port = atoi(colon + 1);
    snprintf(host, n, "%.*s", (int) (colon ? (size_t) (colon - h) : l), h);
}

static int own_v4(uint32_t a)                   /* host order */
{
    return a >> 24 == 0 || a >> 24 == 10 || a >> 24 == 127 || a >> 22 == (100u << 2 | 1) || a >> 16 == (169u << 8 | 254) ||
           a >> 20 == (172u << 4 | 1) || a >> 16 == (192u << 8 | 168) || a >> 8 == 192u << 16 || a >> 17 == (198u << 7 | 9) || a >> 28 >= 14;
}

static int own_address(const struct sockaddr *s)
{
    if (s->sa_family == AF_INET)
        return own_v4(ntohl(((const struct sockaddr_in *) (const void *) s)->sin_addr.s_addr));
    if (s->sa_family != AF_INET6)
        return 1;
    const unsigned char *b = ((const struct sockaddr_in6 *) (const void *) s)->sin6_addr.s6_addr;
    static const unsigned char MAPPED[12] = { [10] = 0xff, [11] = 0xff }, NAT64[12] = { 0, 0x64, 0xff, 0x9b };
    if (!memcmp(b, MAPPED, 12) || !memcmp(b, NAT64, 12))
        return own_v4((uint32_t) b[12] << 24 | (uint32_t) b[13] << 16 | (uint32_t) b[14] << 8 | b[15]);
    return (b[0] & 0xe0) != 0x20;               /* 2000::/3 is the internet, the rest isn't */
}

typedef struct { char host[300]; int port, bad; } Host;     /* bad: 1 no such name, 2 into the own network */

/* curl goes through a proxy there, and that looks the name up: its own rules (an empty variable is none, HTTP_PROXY isn't
 * read). socks4 & socks5 look up here, socks4a & socks5h there. A name that may be in no_proxy: directly */
static int by_proxy(const char *url, const char *host)
{
    const char *safe = !strncasecmp(url, "https", 5) ? "https_proxy" : "http_proxy", *p = getenv(safe), *no = getenv("no_proxy");
    if ((!p || !*p) && safe[4] == 's')
        p = getenv("HTTPS_PROXY");
    if (!p || !*p)
        p = getenv("all_proxy");
    if (!p || !*p)
        p = getenv("ALL_PROXY");
    if (!p || !*p || !strncasecmp(p, "socks4:", 7) || !strncasecmp(p, "socks5:", 7))
        return 0;
    if (!no || !*no)
        no = getenv("NO_PROXY");
    size_t h = strlen(host);
    while (h && host[h - 1] == '.')
        h--;
    for (const char *s = no ? no : ""; *s;) {
        s += strspn(s, ", \t");
        size_t l = strcspn(s, ", \t"), name = strcspn(s, ":, \t");     /* "a.com:8080": the port is left out */
        const char *t = s;
        s += l;
        l = name;
        while (l && *t == '.')
            t++, l--;
        while (l && t[l - 1] == '.')
            l--;
        if (l && (*t == '*' || (l <= h && !strncasecmp(host + h - l, t, l))))
            return 0;
    }
    return 1;
}

/* the name looked up once and held on to: curl goes where it was looked at, a name can't point elsewhere a moment later.
 * 0: into the own network, or nowhere. Behind a proxy the proxy looks names up */
static int name_ok(const char *url, Host **hosts, int *n, Buf *ask)
{
    char host[300];
    int port;
    host_of(url, host, sizeof host, &port);
    for (int i = 0; i < *n; i++)
        if ((*hosts)[i].port == port && !strcasecmp((*hosts)[i].host, host))
            return !(*hosts)[i].bad;
    Host *more = realloc(*hosts, (size_t) (*n + 1) * sizeof *more), *o;
    if (!more)
        return 0;
    *hosts = more;
    o = &more[(*n)++];
    snprintf(o->host, sizeof o->host, "%s", host);
    o->port = port;
    o->bad = 0;
    if (by_proxy(url, host))
        return 1;
    struct addrinfo want = { .ai_socktype = SOCK_STREAM }, *all = NULL;
    Buf to = { 0 };
    if (getaddrinfo(host, NULL, &want, &all) != 0)
        all = NULL;
    for (struct addrinfo *a = all; a; a = a->ai_next) {
        char num[80];
        if (own_address(a->ai_addr) || getnameinfo(a->ai_addr, a->ai_addrlen, num, sizeof num, NULL, 0, NI_NUMERICHOST) != 0)
            continue;
        buf_putf(&to, a->ai_family == AF_INET6 ? "%s[%s]" : "%s%s", to.len ? "," : "", num);
    }
    o->bad = to.len ? 0 : all ? 2 : 1;
    if (all)
        freeaddrinfo(all);
    if (to.len)
        buf_putf(ask, "resolve = \"%s:%d:%s\"\n", host, port, to.s);
    free(to.s);
    return !o->bad;
}

/* a host's name as names are: curl reads 127.0.0%2e1 as 127.0.0.1, and some signs of other scripts as dots and digits */
static int odd_name(const char *url)
{
    char host[300];
    int port;
    host_of(url, host, sizeof host, &port);
    return !*host || host[strspn(host, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._")];
}

/* an address in this computer or its own network: a stranger's feed has no business there */
static int at_home(const char *url)
{
    const char *h = strstr(url, "://");
    char host[300];
    struct in_addr a;
    if (!h)
        return 1;
    h += 3;
    size_t l = strcspn(h, "/?#");
    const char *user = memrchr(h, '@', l);
    if (user)
        l -= (size_t) (user + 1 - h), h = user + 1;
    if (*h == '[')                              /* IPv6 by number: no news site does that */
        return 1;
    snprintf(host, sizeof host, "%.*s", (int) (l < strcspn(h, ":") ? l : strcspn(h, ":")), h);
    size_t n = strlen(host);
    while (n && host[n - 1] == '.')
        host[--n] = 0;
    if (!strchr(host, '.') || (n > 6 && !strcasecmp(host + n - 6, ".local")) || (n > 9 && !strcasecmp(host + n - 9, ".internal")) ||
        (n > 10 && !strcasecmp(host + n - 10, ".localhost")) || (n > 5 && !strcasecmp(host + n - 5, ".home")) ||
        (n > 4 && !strcasecmp(host + n - 4, ".lan")))
        return 1;
    return inet_aton(host, &a) != 0;            /* any bare number, 0x7f.1 too */
}

/* EXT's index, by the file's first bytes; a preview only: how big it is stands there too, so a giant is refused before
 * anything of it is unpacked */
static int kind_of(const char *path)
{
    size_t n = 0;
    unsigned char *b = (unsigned char *) file_bytes(path, &n);
    long w = 0, h = 0;
    int kind = 3;
    if (b && n > 30 && b[0] == 0xff && b[1] == 0xd8) {
        kind = 0;
        int passes = 0;                         /* a picture in 30000 passes takes a minute to unpack */
        for (size_t i = 2; i + 1 < n; i++)
            passes += b[i] == 0xff && b[i + 1] == 0xda;
        for (size_t i = 2; passes <= PASSES_MOST && i + 9 < n && b[i] == 0xff;) {
            int m = b[i + 1];
            if (m == 0xff) {
                i++;
                continue;
            }
            if (m >= 0xc0 && m <= 0xcf && m != 0xc4 && m != 0xc8 && m != 0xcc) {
                h = b[i + 5] << 8 | b[i + 6], w = b[i + 7] << 8 | b[i + 8];
                break;
            }
            i += 2 + (size_t) (b[i + 2] << 8 | b[i + 3]);
        }
    } else if (b && n > 30 && !memcmp(b, "\x89PNG\r\n\x1a\n", 8)) {
        kind = 1;
        w = (long) b[16] << 24 | b[17] << 16 | b[18] << 8 | b[19];
        h = (long) b[20] << 24 | b[21] << 16 | b[22] << 8 | b[23];
    } else if (b && n > 30 && !memcmp(b, "RIFF", 4) && !memcmp(b + 8, "WEBP", 4)) {
        kind = 2;
        if (!memcmp(b + 12, "VP8X", 4))
            w = 1 + (b[24] | b[25] << 8 | b[26] << 16), h = 1 + (b[27] | b[28] << 8 | b[29] << 16);
        else if (!memcmp(b + 12, "VP8L", 4))
            w = 1 + (b[21] | (b[22] & 63) << 8), h = 1 + (b[22] >> 6 | b[23] << 2 | (b[24] & 15) << 10);
        else if (!memcmp(b + 12, "VP8 ", 4) && !memcmp(b + 23, "\x9d\x01\x2a", 3))
            w = (b[26] | b[27] << 8) & 0x3fff, h = (b[28] | b[29] << 8) & 0x3fff;
    }
    free(b);
    return w < 2 || h < 2 || w > SIDE_MOST || h > SIDE_MOST || w * h > PIXELS_MOST ? 3 : kind;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(*(char *const *) a, *(char *const *) b);
}

/* may a stranger send us to this address? pin: what curl's --resolve wants, so it goes where was looked ("" behind a
 * proxy) */
int news_outside(const char *url, char *pin, size_t n)
{
    Host *hosts = NULL;
    Buf line = { 0 };
    int nh = 0, ok = !odd_name(url) && !at_home(url) && name_ok(url, &hosts, &nh, &line), nowhere = nh && hosts[0].bad == 1;
    *pin = 0;
    if (ok && line.s)                           /* resolve = "host:port:address" */
        snprintf(pin, n, "%.*s", (int) strcspn(strchr(line.s, '"') + 1, "\""), strchr(line.s, '"') + 1);
    free(hosts);
    free(line.s);
    return ok ? 1 : nowhere ? -1 : !at_home(url) && odd_name(url) ? -2 : 0;
}

int news_pictures_fetch(const SxJson *list)
{
    int bad;
    SxJson *archive = news_archive_load(&bad);  /* theirs stay, too */
    size_t all = sx_json_len(list), n = all + sx_json_len(archive), nk = 0, nw = 0;
    char dir[1000], img[1100], **keep = calloc(n + 1, sizeof *keep), **want = calloc(n + 1, sizeof *want), **from = calloc(n + 1, sizeof *from);
    struct { char name[80]; int n; } cat[64] = { 0 };
    int nc = 0, got = 0;
    news_dir(dir, sizeof dir);
    snprintf(img, sizeof img, "%s/img", dir);
    if (!keep || !want || !from || sx_mkdirs(img, 0700) != 0) {
        free(keep);
        free(want);
        free(from);
        sx_json_free(archive);
        return 0;
    }
    for (size_t i = 0; i < n; i++) {            /* the list is newest first */
        const SxJson *o = i < all ? sx_json_at(list, i) : sx_json_at(archive, i - all), *c = sx_json_get(o, "cats");
        const char *u = sx_json_str_or(sx_json_get(o, "image"), "");
        int room = i >= all;
        for (size_t x = 0; i < all && x < sx_json_len(c); x++) {
            const char *name = sx_json_str_or(sx_json_at(c, x), "");
            int k = 0;
            while (k < nc && strcasecmp(cat[k].name, name))
                k++;
            if (k == nc && nc < 64)
                snprintf(cat[nc++].name, sizeof cat[0].name, "%s", name);
            room |= k < nc && cat[k].n++ < PICTURED;
        }
        if (!*u || !room)
            continue;
        char base[1100], path[1120];
        base_of(sx_json_str_or(sx_json_get(o, "url"), ""), base, sizeof base);
        keep[nk++] = strdup(strrchr(base, '/') + 1);
        int have = 0;
        for (int e = 0; e < 4 && !have; e++) {
            snprintf(path, sizeof path, "%s.%s", base, EXT[e]);
            have = access(path, F_OK) == 0;
        }
        for (size_t k = 0; k < nw && !have; k++)    /* in the list and in the archive: once */
            have = !strcmp(want[k], base);
        if (have || odd_name(u) || at_home(u) || strpbrk(u, "\"\\\r\n"))
            continue;
        from[nw] = strdup(u);
        want[nw++] = strdup(base);
    }
    Host *hosts = NULL;
    int nh = 0;
    for (int hop = 0, left = nw > 0; hop < 4 && left; hop++) {     /* a site that sends us on: looked at anew, each time */
        Buf ask = { 0 }, names = { 0 };
        char *out = NULL, line[4000];
        free(hosts);
        hosts = NULL, nh = 0, left = 0;
        for (size_t i = 0; i < nw; i++)
            if (from[i] && !odd_name(from[i]) && !at_home(from[i]) && !strpbrk(from[i], "\"\\\r\n") && name_ok(from[i], &hosts, &nh, &names)) {
                buf_putf(&ask, "url = \"%s\"\noutput = \"%s.part\"\n", from[i], want[i]);
                left = 1;
            }
        for (size_t i = 0; i < nw; i++) {
            free(from[i]);
            from[i] = NULL;
        }
        if (!left) {
            free(ask.s);
            free(names.s);
            break;
        }
        if (names.s)
            buf_puts(&ask, names.s);
        left = 0;
        char *argv[] = { "curl", "-sgf", "-Z", "--parallel-max", "8", "--proto", "=http,https",
                         "-w", "%{filename_effective}\t%{redirect_url}\n", "--connect-timeout", "10", "--max-time", "30", "--max-filesize", PICTURE_MOST, "-A",
                         "slynxnews (RSS reader)", "-K", "-", NULL };
        sx_run(argv, ask.s, NULL, SX_RUN_QUIET, &out);
        const char *p = out;
        while (p && sx_next_line(&p, line, sizeof line)) {
            char *to = strchr(line, '\t');
            if (!to || !to[1])
                continue;
            *to++ = 0;
            for (size_t i = 0; i < nw; i++)
                if (!from[i] && !strncmp(line, want[i], strlen(want[i])) && !strcmp(line + strlen(want[i]), ".part")) {
                    from[i] = strdup(to);
                    left = 1;
                }
        }
        sx_run_free(out);
        free(ask.s);
        free(names.s);
    }
    free(hosts);
    for (size_t i = 0; i < nw; i++)
        free(from[i]);
    free(from);
    for (size_t i = 0; i < nw; i++) {
        char part[1120], path[1120];
        snprintf(part, sizeof part, "%s.part", want[i]);
        int k = kind_of(part);
        snprintf(path, sizeof path, "%s.%s", want[i], EXT[k]);
        if (k < 3)
            got += rename(part, path) == 0;
        else {                                  /* asked for once */
            unlink(part);
            FILE *f = fopen(path, "we");
            if (f)
                fclose(f);
        }
        free(want[i]);
    }
    qsort(keep, nk, sizeof *keep, by_name);
    sx_json_free(archive);
    DIR *d = bad ? NULL : opendir(img);         /* the archive can't be read: nobody knows which are its */
    for (struct dirent *e; d && (e = readdir(d));) {
        char name[300], *p = name, path[1400];
        snprintf(name, sizeof name, "%.*s", (int) strcspn(e->d_name, "."), e->d_name);
        if (strlen(name) != 16 || strspn(name, "0123456789abcdef") != 16 || bsearch(&p, keep, nk, sizeof *keep, by_name))
            continue;                           /* only what this program made */
        snprintf(path, sizeof path, "%s/%s", img, e->d_name);
        unlink(path);
    }
    if (d)
        closedir(d);
    for (size_t i = 0; i < nk; i++)
        free(keep[i]);
    free(keep);
    free(want);
    return got;
}
