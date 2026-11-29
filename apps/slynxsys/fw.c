/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The firewall: what may come in from the network.
 *
 *   /etc/slynx/firewall.conf     on = yes          ping = yes
 *                                net = 192.168.1.0/24   (one per line: "your network")
 *                                allow = tcp 22 lan     (lan: your network only; all: everyone)
 *
 * It becomes one nftables table of its own, "slynx_fw" (nothing else is touched): on the input hook,
 * everything is dropped except what belongs to a connection this machine started (browsing and
 * everything else outgoing keeps working), this machine talking to itself, what IPv4 and IPv6
 * need to work at all (errors, too-big, IPv6 neighbour and router discovery, DHCP answers), pings
 * if allowed, and the allowed ports. Written here, checked and loaded by slynx-roothelper. */
#define _GNU_SOURCE
#include "fw.h"
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void fw_defaults(Fw *f)
{
    memset(f, 0, sizeof *f);
    f->ping = 1;
}

/* "192.168.1.0/24", "fe80::/10": an address and a prefix that fits; v6: 1 for IPv6 */
static int valid_net(const char *s, int *v6)
{
    char a[64];
    const char *slash = strchr(s, '/');
    if (!slash || (size_t) (slash - s) >= sizeof a)
        return 0;
    snprintf(a, sizeof a, "%.*s", (int) (slash - s), s);
    char *end;
    long p = strtol(slash + 1, &end, 10);
    if (*end || end == slash + 1)
        return 0;
    unsigned char buf[16];
    if (inet_pton(AF_INET, a, buf) == 1 && p >= 0 && p <= 32) {
        *v6 = 0;
        return 1;
    }
    if (inet_pton(AF_INET6, a, buf) == 1 && p >= 0 && p <= 128) {
        *v6 = 1;
        return 1;
    }
    return 0;
}

static void add_net(Fw *f, const char *s)
{
    int v6;
    if (!valid_net(s, &v6))
        return;
    if (v6) {
        for (int i = 0; i < f->n6; i++)
            if (!strcmp(f->nets6[i], s))
                return;
        if (f->n6 < FW_NETS)
            snprintf(f->nets6[f->n6++], sizeof f->nets6[0], "%s", s);
    } else {
        for (int i = 0; i < f->n4; i++)
            if (!strcmp(f->nets4[i], s))
                return;
        if (f->n4 < FW_NETS)
            snprintf(f->nets4[f->n4++], sizeof f->nets4[0], "%s", s);
    }
}

int fw_who(const Fw *f, int tcp, int port)
{
    for (int i = 0; i < f->n; i++)
        if (f->allow[i].tcp == tcp && f->allow[i].port == port)
            return f->allow[i].who;
    return FW_BLOCK;
}

void fw_set(Fw *f, int tcp, int port, int who)
{
    for (int i = 0; i < f->n; i++)
        if (f->allow[i].tcp == tcp && f->allow[i].port == port) {
            if (who == FW_BLOCK) {
                memmove(&f->allow[i], &f->allow[i + 1], sizeof f->allow[0] * (size_t) (f->n - i - 1));
                f->n--;
            } else {
                f->allow[i].who = who;
            }
            return;
        }
    if (who != FW_BLOCK && f->n < FW_MAX)
        f->allow[f->n++] = (FwAllow) { tcp, port, who };
}

int fw_parse(Fw *f, const char *text)
{
    fw_defaults(f);
    char *t = strdup(text), *save = NULL;
    int ok = 1;
    for (char *l = strtok_r(t, "\n", &save); l; l = strtok_r(NULL, "\n", &save)) {
        while (*l == ' ' || *l == '\t')
            l++;
        if (!*l || *l == '#')
            continue;
        char key[16], a[64], b[16], c[16];
        int k = sscanf(l, "%15s = %63s %15s %15s", key, a, b, c);
        if (k >= 2 && !strcmp(key, "on"))
            f->on = !strcmp(a, "yes");
        else if (k >= 2 && !strcmp(key, "ping"))
            f->ping = !strcmp(a, "yes");
        else if (k >= 2 && !strcmp(key, "net")) {
            int v6;
            if (valid_net(a, &v6))
                add_net(f, a);
            else
                ok = 0;
        } else if (k == 4 && !strcmp(key, "allow")) {
            char *end;
            long port = strtol(b, &end, 10);
            int tcp = !strcmp(a, "tcp"), udp = !strcmp(a, "udp");
            int who = !strcmp(c, "lan") ? FW_LAN : !strcmp(c, "all") ? FW_ALL : -1;
            if ((tcp || udp) && !*end && port > 0 && port < 65536 && who >= 0)
                fw_set(f, tcp, (int) port, who);
            else
                ok = 0;
        } else {
            ok = 0;
        }
    }
    free(t);
    return ok;
}

int fw_read(Fw *f, const char *path)
{
    fw_defaults(f);
    FILE *fp = fopen(path, "r");
    if (!fp)
        return 0;
    static char buf[16384];
    size_t n = fread(buf, 1, sizeof buf - 1, fp);
    buf[n] = 0;
    fclose(fp);
    fw_parse(f, buf);
    return 1;
}

void fw_text(const Fw *f, char *out, size_t n)
{
    size_t k = (size_t) snprintf(out, n,
                                 "# slynx firewall: what may come in from the network (slynxsys → security → firewall).\n"
                                 "on = %s\nping = %s\n", f->on ? "yes" : "no", f->ping ? "yes" : "no");
    for (int i = 0; i < f->n4 && k < n; i++)
        k += (size_t) snprintf(out + k, n - k, "net = %s\n", f->nets4[i]);
    for (int i = 0; i < f->n6 && k < n; i++)
        k += (size_t) snprintf(out + k, n - k, "net = %s\n", f->nets6[i]);
    for (int i = 0; i < f->n && k < n; i++)
        k += (size_t) snprintf(out + k, n - k, "allow = %s %d %s\n", f->allow[i].tcp ? "tcp" : "udp", f->allow[i].port,
                               f->allow[i].who == FW_ALL ? "all" : "lan");
}

/* "a, b, c" from a table of strings, each `width` bytes */
static void list(char *out, size_t n, const char *base, int count, size_t width)
{
    size_t k = 0;
    out[0] = 0;
    for (int i = 0; i < count && k < n; i++)
        k += (size_t) snprintf(out + k, n - k, "%s%s", i ? ", " : "", base + (size_t) i * width);
}

void fw_nft(const Fw *f, char *out, size_t n)
{
    size_t k = (size_t) snprintf(out, n,
        "table inet slynx_fw {\n"
        "  chain in {\n"
        "    type filter hook input priority 0; policy drop;\n"
        "    iif \"lo\" accept\n"
        "    ct state established,related accept\n"
        "    ct state invalid drop\n"
        "    icmp type { destination-unreachable, time-exceeded, parameter-problem } accept\n"
        "    icmpv6 type { destination-unreachable, packet-too-big, time-exceeded, parameter-problem, "
        "nd-router-solicit, nd-router-advert, nd-neighbor-solicit, nd-neighbor-advert, mld-listener-query } accept\n"
        "    udp sport 67 udp dport 68 accept\n"
        "    udp sport 547 udp dport 546 accept\n");
    if (f->ping && k < n)
        k += (size_t) snprintf(out + k, n - k, "    icmp type echo-request accept\n"
                                               "    icmpv6 type echo-request accept\n");
    char n4[1024] = "", n6[1400] = "";
    list(n4, sizeof n4, f->nets4[0], f->n4, sizeof f->nets4[0]);
    list(n6, sizeof n6, f->nets6[0], f->n6, sizeof f->nets6[0]);
    for (int i = 0; i < f->n && k < n; i++) {
        const char *p = f->allow[i].tcp ? "tcp" : "udp";
        int port = f->allow[i].port;
        if (f->allow[i].who == FW_ALL) {
            k += (size_t) snprintf(out + k, n - k, "    %s dport %d accept\n", p, port);
            continue;
        }
        if (f->n4 && k < n)
            k += (size_t) snprintf(out + k, n - k, "    ip saddr { %s } %s dport %d accept\n", n4, p, port);
        if (f->n6 && k < n)
            k += (size_t) snprintf(out + k, n - k, "    ip6 saddr { %s } %s dport %d accept\n", n6, p, port);
    }
    if (k < n)
        snprintf(out + k, n - k, "  }\n}\n");
}

/* "your network": every network this machine is on now (IPv6 link-local always) */
void fw_local_nets(Fw *f)
{
    struct ifaddrs *ifa, *i;
    if (getifaddrs(&ifa) != 0)
        return;
    for (i = ifa; i; i = i->ifa_next) {
        if (!i->ifa_addr || !i->ifa_netmask || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_UP))
            continue;
        char a[64], s[80];
        if (i->ifa_addr->sa_family == AF_INET) {
            struct in_addr ad = ((struct sockaddr_in *) i->ifa_addr)->sin_addr,
                           m = ((struct sockaddr_in *) i->ifa_netmask)->sin_addr;
            ad.s_addr &= m.s_addr;
            int bits = __builtin_popcount(ntohl(m.s_addr));
            if (bits < 8)               /* a silly mask from someone's DHCP (/1 …): not "your network" */
                continue;
            inet_ntop(AF_INET, &ad, a, sizeof a);
            snprintf(s, sizeof s, "%s/%d", a, bits);
            add_net(f, s);
        } else if (i->ifa_addr->sa_family == AF_INET6) {
            struct in6_addr ad = ((struct sockaddr_in6 *) i->ifa_addr)->sin6_addr,
                            m = ((struct sockaddr_in6 *) i->ifa_netmask)->sin6_addr;
            int bits = 0;
            for (int b = 0; b < 16; b++) {
                ad.s6_addr[b] &= m.s6_addr[b];
                bits += __builtin_popcount(m.s6_addr[b]);
            }
            if (ad.s6_addr[0] == 0xfe && (ad.s6_addr[1] & 0xc0) == 0x80) {
                add_net(f, "fe80::/10");
                continue;
            }
            if (bits < 48)              /* the same for IPv6 (link-local is taken above) */
                continue;
            inet_ntop(AF_INET6, &ad, a, sizeof a);
            snprintf(s, sizeof s, "%s/%d", a, bits);
            add_net(f, s);
        }
    }
    freeifaddrs(ifa);
}
