/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Who it is, and what the address is called.
 *
 *   the program   the kernel's tables (/proc/net/tcp, tcp6, udp, udp6) have the socket: for TCP
 *                 the one with this local port going to this address and port (it's sending its
 *                 first packet, SYN_SENT), for UDP the one on this local port. Its inode leads to
 *                 the process that holds it (a link "socket:[inode]" in /proc/<pid>/fd): a table of
 *                 those is kept and read again only when an inode isn't in it.
 *   the name      DNS answers that pass by: every A and AAAA record → the name that was asked
 *                 for. A program that asks over encrypted DNS (DNS over HTTPS) is shown by its
 *                 address only. */
#define _GNU_SOURCE
#include "guard.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

/* ---- the process ---- */
typedef struct {
    unsigned long inode;
    pid_t pid;
} Owner;

static Owner *OWN;
static int N_OWN, CAP_OWN;

static void read_owners(void)
{
    N_OWN = 0;
    DIR *d = opendir("/proc");
    if (!d)
        return;
    struct dirent *e;
    while ((e = readdir(d))) {
        if (!isdigit((unsigned char) e->d_name[0]))
            continue;
        char fdd[300];
        snprintf(fdd, sizeof fdd, "/proc/%s/fd", e->d_name);
        DIR *f = opendir(fdd);
        if (!f)
            continue;
        struct dirent *g;
        while ((g = readdir(f))) {
            char link[600], to[64];
            snprintf(link, sizeof link, "%s/%s", fdd, g->d_name);
            ssize_t k = readlink(link, to, sizeof to - 1);
            if (k <= 8)
                continue;
            to[k] = 0;
            unsigned long ino;
            if (strncmp(to, "socket:[", 8) || sscanf(to + 8, "%lu", &ino) != 1)
                continue;
            if (N_OWN == CAP_OWN) {
                CAP_OWN = CAP_OWN ? CAP_OWN * 2 : 4096;
                Owner *n = realloc(OWN, sizeof *OWN * (size_t) CAP_OWN);
                if (!n)
                    break;
                OWN = n;
            }
            OWN[N_OWN++] = (Owner) { ino, (pid_t) atoi(e->d_name) };
        }
        closedir(f);
    }
    closedir(d);
}

static pid_t owner_of(unsigned long inode)
{
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < N_OWN; i++)
            if (OWN[i].inode == inode) {
                char p[64];
                snprintf(p, sizeof p, "/proc/%d", OWN[i].pid);
                if (access(p, F_OK) == 0)
                    return OWN[i].pid;
            }
        if (pass == 0)
            read_owners();              /* new since the last time: once more, fresh */
    }
    return 0;
}

/* the kernel's hex: 4 bytes, or 4 words of 4, each in the machine's order */
static void hex_addr(const char *hex, int v6, unsigned char *out)
{
    int words = v6 ? 4 : 1;
    for (int w = 0; w < words; w++) {
        unsigned x = 0;
        sscanf(hex + w * 8, "%8x", &x);
        memcpy(out + w * 4, &x, 4);
    }
}

static int find_socket(int tcp, int v6, int sport, const unsigned char *dst, int dport, unsigned long *inode,
                       uid_t *uid)
{
    char path[32];
    snprintf(path, sizeof path, "/proc/net/%s%s", tcp ? "tcp" : "udp", v6 ? "6" : "");
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    char line[512];
    int found = 0, alen = v6 ? 16 : 4;
    if (!fgets(line, sizeof line, f)) {
        fclose(f);
        return 0;
    }
    while (!found && fgets(line, sizeof line, f)) {
        char local[64], remote[64];
        unsigned u;
        unsigned long ino;
        if (sscanf(line, " %*d: %63s %63s %*s %*s %*s %*s %u %*d %lu", local, remote, &u, &ino) != 4)
            continue;
        char *lc = strchr(local, ':'), *rc = strchr(remote, ':');
        if (!lc || !rc)
            continue;
        unsigned lp, rp;
        sscanf(lc + 1, "%x", &lp);
        sscanf(rc + 1, "%x", &rp);
        if ((int) lp != sport)
            continue;
        if (tcp) {                      /* this very connection: its far end too */
            *rc = 0;
            unsigned char ra[16];
            hex_addr(remote, v6, ra);
            if ((int) rp != dport || memcmp(ra, dst, (size_t) alen))
                continue;
        }
        *inode = ino;
        *uid = u;
        found = ino != 0;
    }
    fclose(f);
    return found;
}

int look_process(int tcp, int v6, const unsigned char *src, int sport, const unsigned char *dst, int dport,
                 GuardProc *out)
{
    (void) src;
    memset(out, 0, sizeof *out);
    out->uid = (uid_t) -1;
    unsigned long inode = 0;
    uid_t uid = 0;
    /* an IPv4 connection from an IPv6 socket sits in the "6" table */
    if (!find_socket(tcp, v6, sport, dst, dport, &inode, &uid) && !v6) {
        unsigned char m[16] = { 0 };
        m[10] = m[11] = 0xff;
        memcpy(m + 12, dst, 4);
        if (!find_socket(tcp, 1, sport, m, dport, &inode, &uid))
            return 0;
    } else if (!inode) {
        return 0;
    }
    out->uid = uid;
    out->pid = owner_of(inode);
    if (!out->pid)
        return 1;
    char p[64];
    snprintf(p, sizeof p, "/proc/%d/exe", out->pid);
    ssize_t k = readlink(p, out->exe, sizeof out->exe - 1);
    out->exe[k > 0 ? k : 0] = 0;
    snprintf(p, sizeof p, "/proc/%d/comm", out->pid);
    FILE *f = fopen(p, "r");
    if (f) {
        if (fgets(out->comm, sizeof out->comm, f))
            out->comm[strcspn(out->comm, "\n")] = 0;
        fclose(f);
    }
    return 1;
}

/* ---- names ---- */
#define N_NAMES 4096
static struct {
    char ip[48];
    char name[256];
} NAMES[N_NAMES];
static int NEXT_NAME;

static void remember(const char *ip, const char *name)
{
    for (int i = 0; i < N_NAMES; i++)
        if (!strcmp(NAMES[i].ip, ip)) {
            snprintf(NAMES[i].name, sizeof NAMES[i].name, "%s", name);
            return;
        }
    snprintf(NAMES[NEXT_NAME].ip, sizeof NAMES[0].ip, "%s", ip);
    snprintf(NAMES[NEXT_NAME].name, sizeof NAMES[0].name, "%s", name);
    NEXT_NAME = (NEXT_NAME + 1) % N_NAMES;
}

const char *names_find(const char *ip)
{
    for (int i = 0; i < N_NAMES; i++)
        if (NAMES[i].ip[0] && !strcmp(NAMES[i].ip, ip))
            return NAMES[i].name;
    return NULL;
}

/* a name in a DNS message (labels, maybe a pointer to an earlier one); the offset after it */
static size_t dns_name(const unsigned char *m, size_t len, size_t at, char *out, size_t on)
{
    size_t k = 0, after = 0;
    int jumps = 0;
    if (on)
        out[0] = 0;
    while (at < len) {
        unsigned c = m[at];
        if (c == 0) {
            at++;
            break;
        }
        if ((c & 0xc0) == 0xc0) {
            if (at + 1 >= len || ++jumps > 16)
                return 0;
            if (!after)
                after = at + 2;
            at = ((c & 0x3f) << 8) | m[at + 1];
            continue;
        }
        at++;
        if (at + c > len)
            return 0;
        if (out && k + c + 2 < on) {
            if (k)
                out[k++] = '.';
            memcpy(out + k, m + at, c);
            k += c;
            out[k] = 0;
        }
        at += c;
    }
    return after ? after : at;
}

void names_from_dns(const unsigned char *m, size_t len)
{
    if (len < 12 || !(m[2] & 0x80))
        return;                         /* not an answer */
    int qd = m[4] << 8 | m[5], an = m[6] << 8 | m[7];
    size_t at = 12;
    char asked[256] = "";
    for (int i = 0; i < qd; i++) {
        at = dns_name(m, len, at, i == 0 ? asked : NULL, i == 0 ? sizeof asked : 0);
        if (!at || at + 4 > len)
            return;
        at += 4;
    }
    for (int i = 0; i < an && *asked; i++) {
        at = dns_name(m, len, at, NULL, 0);
        if (!at || at + 10 > len)
            return;
        int type = m[at] << 8 | m[at + 1], rdlen = m[at + 8] << 8 | m[at + 9];
        at += 10;
        if (at + (size_t) rdlen > len)
            return;
        char ip[48];
        if (type == 1 && rdlen == 4 && inet_ntop(AF_INET, m + at, ip, sizeof ip))
            remember(ip, asked);
        else if (type == 28 && rdlen == 16 && inet_ntop(AF_INET6, m + at, ip, sizeof ip))
            remember(ip, asked);
        at += (size_t) rdlen;
    }
}
