/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* What listens on this machine, from the kernel's own tables (Linux):
 *
 *   /proc/net/tcp, tcp6     the TCP sockets; "0A" in the state column is one that listens
 *   /proc/net/udp, udp6     the UDP ones: bound, so they take what comes
 *
 * Each has its address (127.0.0.1 or ::1: this machine only; 0.0.0.0 or ::: every network; else that
 * one address), its port, its owner's uid and its inode. The program behind it: the process whose
 * /proc/<pid>/fd has "socket:[inode]" — readable for your own; root's we can't see as you, so those
 * are named by what the port is known for (/etc/services: 22 ssh, 631 ipp …). */
#define _GNU_SOURCE
#include "ports.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <netdb.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* the kernel's hex address: 4 bytes (or 16) in the machine's order */
static int reach(const char *hex)
{
    size_t n = strlen(hex);
    int zero = 1;
    for (size_t i = 0; i < n; i++)
        zero &= hex[i] == '0';
    if (zero)
        return REACH_ALL;
    if (n == 8)                                 /* 0100007F: 127.0.0.1 */
        return !strcasecmp(hex + 6, "7F") ? REACH_LOCAL : REACH_ADDR;
    if (!strcmp(hex, "00000000000000000000000001000000"))   /* ::1 */
        return REACH_LOCAL;
    if (!strncmp(hex, "0000000000000000FFFF0000", 24))     /* ::ffff:a.b.c.d */
        return !strcasecmp(hex + 30, "7F") ? REACH_LOCAL : REACH_ADDR;
    return REACH_ADDR;
}

static void addr_text(const char *hex, char *out, size_t n)
{
    if (strlen(hex) == 8) {
        unsigned b[4];
        for (int i = 0; i < 4; i++)
            sscanf(hex + 2 * (3 - i), "%2x", &b[i]);
        snprintf(out, n, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
    } else if (strlen(hex) == 32) {     /* four 32-bit words, each in the machine's order */
        unsigned char b[16];
        for (int w = 0; w < 4; w++)
            for (int i = 0; i < 4; i++) {
                unsigned x;
                sscanf(hex + w * 8 + 2 * (3 - i), "%2x", &x);
                b[w * 4 + i] = (unsigned char) x;
            }
        if (!inet_ntop(AF_INET6, b, out, (socklen_t) n))
            snprintf(out, n, "IPv6");
    } else {
        snprintf(out, n, "?");
    }
}

/* socket inode → the program (only processes we may look into) */
typedef struct {
    unsigned long inode;
    int pid;
} Owner;
static Owner OWNERS[4096];
static int N_OWNERS;

static void read_owners(void)
{
    N_OWNERS = 0;
    DIR *d = opendir("/proc");
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d)) && N_OWNERS < 4096) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char fdd[300];
        snprintf(fdd, sizeof fdd, "/proc/%s/fd", e->d_name);
        DIR *f = opendir(fdd);
        if (!f)
            continue;                   /* not ours: root's, another user's */
        struct dirent *g;
        while ((g = readdir(f)) && N_OWNERS < 4096) {
            char link[600], to[128];
            snprintf(link, sizeof link, "%s/%s", fdd, g->d_name);
            ssize_t k = readlink(link, to, sizeof to - 1);
            if (k <= 0)
                continue;
            to[k] = 0;
            unsigned long ino;
            if (sscanf(to, "socket:[%lu]", &ino) == 1)
                OWNERS[N_OWNERS++] = (Owner) { ino, atoi(e->d_name) };
        }
        closedir(f);
    }
    closedir(d);
}

static void program_of(unsigned long inode, char *out, size_t n, char *exe, size_t en)
{
    *out = *exe = 0;
    for (int i = 0; i < N_OWNERS; i++)
        if (OWNERS[i].inode == inode) {
            char p[64];
            snprintf(p, sizeof p, "/proc/%d/comm", OWNERS[i].pid);
            FILE *f = fopen(p, "r");
            if (f) {
                if (fgets(out, (int) n, f))
                    out[strcspn(out, "\n")] = 0;
                fclose(f);
            }
            snprintf(p, sizeof p, "/proc/%d/exe", OWNERS[i].pid);
            ssize_t k = readlink(p, exe, en - 1);
            exe[k > 0 ? k : 0] = 0;
            return;
        }
}

static void read_table(const char *path, int tcp, int six, Port *out, int max, int *n)
{
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    char line[512];
    if (!fgets(line, sizeof line, f)) {             /* the heading */
        fclose(f);
        return;
    }
    while (fgets(line, sizeof line, f) && *n < max) {
        char local[64], remote[64], st[8];
        unsigned uid;
        unsigned long inode;
        if (sscanf(line, " %*d: %63s %63s %7s %*s %*s %*s %u %*d %lu", local, remote, st, &uid, &inode) != 5)
            continue;
        if (tcp ? strcmp(st, "0A") != 0 : strcmp(st, "07") != 0)
            continue;                   /* TCP: only the ones that listen; UDP: not the ones talking to one peer */
        char *colon = strchr(local, ':');
        if (!colon)
            continue;
        *colon = 0;
        unsigned port;
        if (sscanf(colon + 1, "%x", &port) != 1 || !port)
            continue;
        /* the same port on v4 and v6: one line */
        int dup = 0;
        for (int i = 0; i < *n; i++)
            if (out[i].port == (int) port && out[i].tcp == tcp && out[i].inode != inode &&
                out[i].reach == reach(local) && out[i].reach != REACH_ADDR) {
                out[i].six |= six;
                dup = 1;
            }
        if (dup)
            continue;
        Port *p = &out[(*n)++];
        memset(p, 0, sizeof *p);
        p->port = (int) port;
        p->tcp = tcp;
        p->six = six;
        p->reach = reach(local);
        p->inode = inode;
        p->uid = (int) uid;
        addr_text(local, p->addr, sizeof p->addr);
        struct passwd *pw = getpwuid(uid);
        snprintf(p->user, sizeof p->user, "%s", pw ? pw->pw_name : "?");
        program_of(inode, p->program, sizeof p->program, p->exe, sizeof p->exe);
        struct servent *se = getservbyport(htons((unsigned short) port), tcp ? "tcp" : "udp");
        snprintf(p->known, sizeof p->known, "%s", se ? se->s_name : "");
    }
    fclose(f);
}

static int by_port(const void *a, const void *b)
{
    const Port *x = a, *y = b;
    if (x->reach != y->reach)
        return y->reach - x->reach;     /* the open ones first */
    return x->port - y->port;
}

int ports_read(Port *out, int max)
{
    read_owners();
    int n = 0;
    read_table("/proc/net/tcp", 1, 0, out, max, &n);
    read_table("/proc/net/tcp6", 1, 1, out, max, &n);
    read_table("/proc/net/udp", 0, 0, out, max, &n);
    read_table("/proc/net/udp6", 0, 1, out, max, &n);
    qsort(out, (size_t) n, sizeof *out, by_port);
    return n;
}

/* ---- what it's for ---- */
/* /etc/services' note for a port: "ssh 22/tcp #Secure Shell Login" gives "Secure Shell Login" */
static void services_note(int port, int tcp, char *out, size_t n)
{
    out[0] = 0;
    FILE *f = fopen("/etc/services", "r");
    char l[400], want[24];
    snprintf(want, sizeof want, "%d/%s", port, tcp ? "tcp" : "udp");
    while (f && fgets(l, sizeof l, f)) {
        char name[64], pp[32];
        if (l[0] == '#' || sscanf(l, "%63s %31s", name, pp) != 2 || strcmp(pp, want))
            continue;
        char *h = strchr(l, '#');
        if (h) {
            h++;
            while (*h == ' ')
                h++;
            h[strcspn(h, "\r\n")] = 0;
            snprintf(out, n, "%s", h);
        }
        break;
    }
    if (f)
        fclose(f);
}

/* program files → their package's description, kept while slynxsys runs (the records are read
 * once for the ones not looked up yet) */
static struct {
    char exe[256], desc[160];
} KNOWN[128];
static int N_KNOWN;

static const char *known_desc(const char *exe)
{
    for (int i = 0; i < N_KNOWN; i++)
        if (!strcmp(KNOWN[i].exe, exe))
            return KNOWN[i].desc;
    return NULL;
}

static void look_up(const char *const *exes, int n)
{
    const char *db = "/var/lib/pkgtools/packages";
    DIR *d = opendir(db);
    if (!d)
        d = opendir(db = "/var/log/packages");
    int left = n;
    char found[64][160] = { { 0 } };
    int done[64] = { 0 };
    while (d && left > 0) {
        struct dirent *e = readdir(d);
        if (!e)
            break;
        if (e->d_name[0] == '.')
            continue;
        char p[600], l[600], name[160] = "", desc[160] = "";
        snprintf(p, sizeof p, "%s/%s", db, e->d_name);
        FILE *f = fopen(p, "r");
        if (!f)
            continue;
        int part = 0;               /* 0 the head, 1 the description's first line next, 2 the files */
        while (fgets(l, sizeof l, f)) {
            l[strcspn(l, "\n")] = 0;
            if (part == 0 && !strncmp(l, "PACKAGE DESCRIPTION:", 20)) {
                part = 1;
            } else if (part == 1) {
                /* "cups: cups (Common UNIX Printing System)": the words in brackets, else after ": " */
                char *c = strchr(l, ':'), *o, *cl;
                snprintf(name, sizeof name, "%.*s", c ? (int) (c - l) : 0, l);
                char *t = c ? c + 1 : l;
                while (*t == ' ')
                    t++;
                if ((o = strchr(t, '(')) && (cl = strrchr(o, ')'))) {
                    *cl = 0;
                    t = o + 1;
                }
                snprintf(desc, sizeof desc, "%.60s: %.90s", name, t);
                part = 3;
            } else if (part == 3 && !strcmp(l, "FILE LIST:")) {
                part = 2;
            } else if (part == 2) {
                for (int i = 0; i < n; i++)
                    if (!done[i] && !strcmp(l, exes[i] + 1)) {     /* the list has no leading / */
                        snprintf(found[i], sizeof found[i], "%s", desc);
                        done[i] = 1;
                        left--;
                    }
            }
        }
        fclose(f);
    }
    if (d)
        closedir(d);
    for (int i = 0; i < n && N_KNOWN < 128; i++) {          /* not found is kept too: not looked for again */
        snprintf(KNOWN[N_KNOWN].exe, sizeof KNOWN[0].exe, "%s", exes[i]);
        snprintf(KNOWN[N_KNOWN++].desc, sizeof KNOWN[0].desc, "%.159s", found[i]);
    }
}

void ports_used_for(Port *p, int n)
{
    const char *want[64];
    int nw = 0;
    for (int i = 0; i < n && nw < 64; i++) {
        if (p[i].exe[0] != '/' || known_desc(p[i].exe))
            continue;
        int dup = 0;
        for (int k = 0; k < nw; k++)
            dup |= !strcmp(want[k], p[i].exe);
        if (!dup)
            want[nw++] = p[i].exe;
    }
    if (nw)
        look_up(want, nw);
    for (int i = 0; i < n; i++) {
        const char *d = p[i].exe[0] == '/' ? known_desc(p[i].exe) : NULL;
        if (d && *d)
            snprintf(p[i].used, sizeof p[i].used, "%s", d);
        else
            services_note(p[i].port, p[i].tcp, p[i].used, sizeof p[i].used);
    }
}
