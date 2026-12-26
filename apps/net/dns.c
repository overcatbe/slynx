/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Names for slynx-net: a dnsmasq on 127.0.0.1 asks the right server for each domain. A VPN's names go to
 * the VPN's servers, everything else to the router's. glibc alone only knows one list for all.
 *
 * Who knows what is in /run/slynx-net, a file each: dns-CARD.v4, .v6, .ra from dhcpcd (slynx-net is its
 * hook, dns_hook), dns-NAME.vpn from a VPN. Lines "server ADDRESS", "domain NAME", "all 1".
 * dnsmasq reads its servers again on SIGHUP, and goes on without slynx-net. /etc/resolv.conf has the
 * router second: glibc asks it when no dnsmasq answers. Not while a VPN has names of its own: glibc also
 * asks the second one when the VPN's server is slow, and the router would see them. */
#define _GNU_SOURCE
#include "netd.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <net/if.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CONF DIR_RUN "/dnsmasq.conf"
#define SERVERS DIR_RUN "/dnsmasq.servers"
#define PID DIR_RUN "/dnsmasq.pid"
#define RESOLV "/etc/resolv.conf"
#define MAX_FROM 32
#ifndef DNS_USER
#define DNS_USER "nobody"
#endif
#define MAX_EACH 8

typedef struct {
    int vpn, all, ns, nd;               /* all: a VPN that carries everything, so its servers get every name */
    char server[MAX_EACH][INET6_ADDRSTRLEN + IF_NAMESIZE + 2];
    char domain[MAX_EACH][256];
} From;

/* ---- what may go into a config: these come from the network ---- */
/* an address, IPv6 also with %CARD */
static int address_ok(const char *a)
{
    unsigned char b[16];
    char t[INET6_ADDRSTRLEN + IF_NAMESIZE + 2];
    if (inet_pton(AF_INET, a, b) == 1)
        return 1;
    if (snprintf(t, sizeof t, "%s", a) >= (int) sizeof t)
        return 0;
    char *card = strchr(t, '%');
    if (card) {
        *card++ = 0;
        if (!*card || strlen(card) >= IF_NAMESIZE)
            return 0;
        for (const char *c = card; *c; c++)
            if (!isalnum((unsigned char) *c) && !strchr(".-_", *c))
                return 0;
    }
    return inet_pton(AF_INET6, t, b) == 1;
}

int domain_ok(const char *d)
{
    size_t n = strlen(d), label = 0;
    if (!n || n > 253 || *d == '.' || *d == '-')
        return 0;
    for (const char *c = d; *c; c++) {
        if (*c == '.' ? label == 0 : !isalnum((unsigned char) *c) && *c != '-' && *c != '_')
            return 0;
        label = *c == '.' ? 0 : label + 1;
        if (label > 63)
            return 0;
    }
    return 1;
}

void dns_line(FILE *f, const char *what)
{
    if (address_ok(what))
        fprintf(f, "server %s\n", what);
    else if (domain_ok(what))
        fprintf(f, "domain %s\n", what);
}

/* whole or not at all; only if it differs. 1 changed, 0 the same, -1 failed */
static int put(const char *path, const char *text, int mode)
{
    char tmp[256], *was = NULL;
    size_t n = strlen(text);
    struct stat st;
    int fd = open(path, O_RDONLY | O_NOFOLLOW | O_CLOEXEC), same = 0;
    if (fd >= 0) {
        if (fstat(fd, &st) == 0 && st.st_size == (off_t) n && (was = malloc(n + 1)))
            same = read(fd, was, n + 1) == (ssize_t) n && !memcmp(was, text, n);
        free(was);
        close(fd);
    }
    if (same)
        return 0;
    snprintf(tmp, sizeof tmp, "%s.slynx-net", path);
    unlink(tmp);
    fd = open(tmp, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd < 0)
        return -1;
    int ok = write(fd, text, n) == (ssize_t) n && fchmod(fd, (mode_t) mode) == 0 && fsync(fd) == 0;
    close(fd);
    if (ok && rename(tmp, path) == 0)
        return 1;
    unlink(tmp);
    return -1;
}

/* ---- dhcpcd's hook: slynx-net started by it, everything in the environment ---- */
static void words(FILE *f, const char *what, const char *var, const char *card)
{
    const char *v = getenv(var);
    char copy[2048], t[300];
    if (!v || snprintf(copy, sizeof copy, "%s", v) >= (int) sizeof copy)
        return;
    for (char *save = NULL, *w = strtok_r(copy, " ,\t\n", &save); w; w = strtok_r(NULL, " ,\t\n", &save)) {
        /* a router's own address only means something on that card */
        int near = *what == 's' && !strncasecmp(w, "fe80:", 5) && !strchr(w, '%');
        if (snprintf(t, sizeof t, near ? "%s%%%s" : "%s", w, card) < (int) sizeof t &&
            (*what == 's' ? address_ok(t) : domain_ok(t)))
            fprintf(f, "%s %s\n", what, t);
    }
}

int dns_hook(void)
{
    const char *why = getenv("reason"), *card = getenv("interface");
    if (!why || !card || !*card || strlen(card) >= IF_NAMESIZE || strchr(card, '/'))
        return 0;
    static const char *const HAVE[] = { "BOUND", "RENEW", "REBIND", "REBOOT", "INFORM", "STATIC", NULL };
    static const char *const HAVE6[] = { "BOUND6", "RENEW6", "REBIND6", "REBOOT6", "INFORM6", NULL };
    static const char *const GONE[] = { "EXPIRE", "NAK", "RELEASE", "STOP", "FAIL", "TIMEOUT", "IPV4LL", NULL };
    static const char *const GONE6[] = { "EXPIRE6", "RELEASE6", "STOP6", NULL };
    static const char *const ALL[] = { "NOCARRIER", "DEPARTED", "STOPPED", NULL };
    const char *kind = NULL;
    int have = 0;
    for (int i = 0; HAVE[i]; i++)
        if (!strcmp(why, HAVE[i]))
            kind = "v4", have = 1;
    for (int i = 0; HAVE6[i]; i++)
        if (!strcmp(why, HAVE6[i]))
            kind = "v6", have = 1;
    for (int i = 0; GONE[i]; i++)
        if (!strcmp(why, GONE[i]))
            kind = "v4";
    for (int i = 0; GONE6[i]; i++)
        if (!strcmp(why, GONE6[i]))
            kind = "v6";
    if (!strcmp(why, "ROUTERADVERT"))
        kind = "ra", have = 1;
    char p[160], var[64];
    for (int i = 0; ALL[i]; i++)
        if (!strcmp(why, ALL[i])) {
            static const char *const K[] = { "v4", "v6", "ra" };
            for (int k = 0; k < 3; k++) {
                snprintf(p, sizeof p, DIR_RUN "/dns-%s.%s", card, K[k]);
                unlink(p);
            }
            return 1;
        }
    if (!kind)
        return 0;
    snprintf(p, sizeof p, DIR_RUN "/dns-%s.%s", card, kind);
    if (!have) {
        unlink(p);
        return 1;
    }
    char *t = NULL;
    size_t n = 0;
    FILE *f = open_memstream(&t, &n);
    if (!f)
        return 0;
    if (!strcmp(kind, "v4")) {
        words(f, "server", "new_domain_name_servers", card);
        words(f, "domain", "new_domain_name", card);
        words(f, "domain", "new_domain_search", card);
    } else if (!strcmp(kind, "v6")) {
        words(f, "server", "new_dhcp6_name_servers", card);
        words(f, "domain", "new_dhcp6_domain_search", card);
    } else
        for (int r = 1; r <= 4; r++)
            for (int k = 1; k <= 4; k++) {
                snprintf(var, sizeof var, "nd%d_rdnss%d_servers", r, k);
                words(f, "server", var, card);
                snprintf(var, sizeof var, "nd%d_dnssl%d_search", r, k);
                words(f, "domain", var, card);
            }
    fclose(f);
    int ok = t && put(p, t, 0644) >= 0;
    free(t);
    return ok;
}

/* ---- all together ---- */
static int by_name(const struct dirent **a, const struct dirent **b)
{
    return strcmp((*a)->d_name, (*b)->d_name);
}

static int is_dns(const struct dirent *e)
{
    const char *dot = strrchr(e->d_name, '.');
    return !strncmp(e->d_name, "dns-", 4) && dot && (!strcmp(dot, ".v4") || !strcmp(dot, ".v6") || !strcmp(dot, ".ra") ||
                                                     !strcmp(dot, ".vpn"));
}

static int from_read(From *v)
{
    struct dirent **e = NULL;
    int all = scandir(DIR_RUN, &e, is_dns, by_name), n = 0;
    for (int i = 0; i < all; i++) {
        char p[400], line[400];
        snprintf(p, sizeof p, DIR_RUN "/%s", e[i]->d_name);
        FILE *f = n < MAX_FROM ? fopen(p, "re") : NULL;
        if (f) {
            From *o = &v[n];
            memset(o, 0, sizeof *o);
            o->vpn = strcmp(strrchr(e[i]->d_name, '.'), ".vpn") == 0;
            while (fgets(line, sizeof line, f)) {
                line[strcspn(line, "\n")] = 0;
                if (!strncmp(line, "server ", 7) && address_ok(line + 7) && o->ns < MAX_EACH)
                    snprintf(o->server[o->ns++], sizeof o->server[0], "%.63s", line + 7);
                else if (o->vpn && !strcmp(line, "all 1"))
                    o->all = 1;
                else if (!strncmp(line, "domain ", 7) && domain_ok(line + 7) && o->nd < MAX_EACH)
                    snprintf(o->domain[o->nd++], sizeof o->domain[0], "%.255s", line + 7);
            }
            fclose(f);
            n += o->ns > 0;
        }
        free(e[i]);
    }
    free(e);
    return n;
}

static int dnsmasq_pid(void)
{
    char t[64] = "", p[64];
    FILE *f = fopen(PID, "re");
    if (f) {
        if (!fgets(t, sizeof t, f))
            *t = 0;
        fclose(f);
    }
    int pid = atoi(t);
    if (pid <= 1)
        return 0;
    snprintf(p, sizeof p, "/proc/%d/comm", pid);
    f = fopen(p, "re");
    if (!f)
        return 0;
    if (!fgets(t, sizeof t, f))
        *t = 0;
    fclose(f);
    return !strcmp(t, "dnsmasq\n") ? pid : 0;
}

/* the same server or domain only once */
static int first(char seen[][256], int *n, const char *what)
{
    for (int i = 0; i < *n; i++)
        if (!strcasecmp(seen[i], what))
            return 0;
    if (*n < 128)
        snprintf(seen[(*n)++], 256, "%s", what);
    return 1;
}

/* d is that domain or below it */
static int below(const char *d, const char *that)
{
    size_t n = strlen(d), t = strlen(that);
    return n >= t && !strcasecmp(d + n - t, that) && (n == t || d[n - t - 1] == '.');
}

/* Any network can call itself anything: a café's router saying "firm.at" must not get the firm's names. So
 * a VPN's domains win, except over the names only a home has, and those only if the router has them */
static int at_home(const char *d)
{
    static const char *const HOME[] = { "lan", "home", "internal", "localdomain", "home.arpa", "fritz.box", NULL };
    for (int i = 0; HOME[i]; i++)
        if (below(d, HOME[i]))
            return 1;
    return 0;
}

/* whether v[i]'s domain goes to its own servers, or somebody else has it */
static int wins(const From *v, int n, int i, const char *d)
{
    for (int k = 0; k < n; k++)
        for (int j = 0; v[k].vpn != v[i].vpn && j < v[k].nd; j++) {
            const char *o = v[k].domain[j];
            if (v[i].vpn ? at_home(o) && below(d, o) : below(d, o) && !at_home(d))
                return 0;
        }
    return 1;
}

int dns_look(void)
{
    static From v[MAX_FROM];
    static char seen[128][256];
    int n = from_read(v), usual = 0, ns = 0, vpn_names = 0, all = 0;
    for (int i = 0; i < n; i++)
        usual += !v[i].vpn, vpn_names |= v[i].vpn && (v[i].nd || v[i].all), all |= v[i].all;
    if (!usual)
        return 0;                       /* no card of ours has a server: whoever wrote resolv.conf keeps it */
    char *sv = NULL, *rc = NULL;
    size_t sl = 0, rl = 0;
    FILE *f = open_memstream(&sv, &sl), *r = open_memstream(&rc, &rl);
    if (!f || !r) {
        if (f)
            fclose(f);
        if (r)
            fclose(r);
        free(sv), free(rc);
        return 0;
    }
    for (int i = 0; i < n; i++)         /* the usual ones, for everything */
        for (int k = 0; (all ? v[i].all : !v[i].vpn) && k < v[i].ns; k++)
            if (first(seen, &ns, v[i].server[k]))
                fprintf(f, "server=%s\n", v[i].server[k]);
    /* a domain: its own servers and no others */
    ns = 0;
    for (int vpn = 0; vpn < 2; vpn++)
        for (int i = 0; i < n; i++)
            for (int d = 0; v[i].vpn == vpn && d < v[i].nd; d++)
                if (wins(v, n, i, v[i].domain[d]) && first(seen, &ns, v[i].domain[d]))
                    for (int k = 0; k < v[i].ns; k++)
                        fprintf(f, "server=/%s/%s\n", v[i].domain[d], v[i].server[k]);
    fclose(f);
    int run = dnsmasq_pid();
    fprintf(r, "# Written by slynx-net\n");
    int nd = 0, count = 0;
    ns = 0;
    for (int i = 0; i < n; i++)
        for (int d = 0; !v[i].vpn && d < v[i].nd && nd < 6; d++)
            if (first(seen, &ns, v[i].domain[d]))
                fprintf(r, "%s%s", nd++ ? " " : "search ", v[i].domain[d]);
    fprintf(r, "%snameserver 127.0.0.1\n", nd ? "\n" : "");
    ns = 0;
    for (int i = 0; i < n; i++)
        for (int k = 0; !v[i].vpn && !vpn_names && k < v[i].ns && count < 2; k++)
            if (first(seen, &ns, v[i].server[k]))
                fprintf(r, "nameserver %s\n", v[i].server[k]), count++;
    fclose(r);
    int changed = sv ? put(SERVERS, sv, 0644) : -1;
    if (changed > 0)
        say("name servers changed");
    if (!run) {
        put(CONF, "listen-address=127.0.0.1\nbind-interfaces\nno-resolv\nno-poll\nservers-file=" SERVERS "\npid-file=" PID
                  "\ncache-size=1000\nuser=" DNS_USER "\n", 0644);
        if (!tried_just_now("dnsmasq"))
            spawn((char *[]) { "dnsmasq", "--conf-file=" CONF, NULL });
    } else if (changed > 0)
        kill(run, SIGHUP);
    if (rc && put(RESOLV, rc, 0644) < 0)
        say(RESOLV ": %s", strerror(errno));
    free(sv);
    free(rc);
    return 1;
}

/* NetworkManager writes /etc/resolv.conf anew when it starts */
void dns_stop(void)
{
    int pid = dnsmasq_pid();
    if (pid)
        kill(pid, SIGTERM);
}

int dns_runs(void)
{
    return dnsmasq_pid() != 0;
}

SxJson *dns_status(void)
{
    static From v[MAX_FROM];
    int n = from_read(v);
    SxJson *all = sx_json_new_array();
    for (int i = 0; i < n; i++) {
        SxJson *o = sx_json_new_object(), *s = sx_json_new_array(), *d = sx_json_new_array();
        for (int k = 0; k < v[i].ns; k++)
            sx_json_push(s, sx_json_new_string(v[i].server[k]));
        for (int k = 0; k < v[i].nd; k++)
            sx_json_push(d, sx_json_new_string(v[i].domain[k]));
        sx_json_set(o, "vpn", sx_json_new_bool(v[i].vpn));
        sx_json_set(o, "servers", s);
        sx_json_set(o, "domains", d);
        sx_json_push(all, o);
    }
    return all;
}
