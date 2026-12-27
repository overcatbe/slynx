/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* An address went (the cable is out, another Wi-Fi): what still hangs on it.
 * TCP connections from it are closed, so their programs connect again at once; without that they
 * wait for minutes. A VPN that was built over it goes down and up (vpn_moved()).
 * Not at once: a loose plug, or the same address again after a moment, breaks nothing. */
#define _GNU_SOURCE
#include "netd.h"
#include <arpa/inet.h>
#include <errno.h>
#include <linux/inet_diag.h>
#include <linux/netlink.h>
#include <linux/sock_diag.h>
#include <netinet/in.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef GONE_S
#define GONE_S 8
#endif
#define MAX_SEEN 64
#define MAX_CLOSE 512
#define TCP_LIVE 0xffe                          /* every state from 1 on */
#define NOT_THESE ((1 << 6) | (1 << 7) | (1 << 10))     /* TIME_WAIT, CLOSE, LISTEN */

static struct { char ip[INET6_ADDRSTRLEN]; time_t since; } SEEN[MAX_SEEN];    /* since: gone since, 0: there */
static int N_SEEN;
static struct inet_diag_sockid ID[MAX_CLOSE];
static int FAMILY[MAX_CLOSE], N_ID;

static time_t now(void)
{
    struct timespec t;
    clock_gettime(CLOCK_BOOTTIME, &t);
    return t.tv_sec + 1;
}

static unsigned SEQ;

static ssize_t hear(int fd, void *buf, size_t n)
{
    ssize_t k;
    do
        k = recv(fd, buf, n, 0);
    while (k < 0 && errno == EINTR);
    return k;
}

/* the sockets that have this address as their own, into ID */
static void find(int fd, int family, const struct in6_addr *a, int six)
{
    struct { struct nlmsghdr h; struct inet_diag_req_v2 r; } q = {
        { .nlmsg_len = sizeof q, .nlmsg_type = SOCK_DIAG_BY_FAMILY, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP },
        { .sdiag_family = (unsigned char) family, .sdiag_protocol = IPPROTO_TCP, .idiag_states = TCP_LIVE & ~NOT_THESE } };
    static char buf[32768] __attribute__((aligned(NLMSG_ALIGNTO)));
    q.h.nlmsg_seq = ++SEQ;
    if (send(fd, &q, sizeof q, 0) < 0)
        return;
    for (int more = 1; more;) {
        ssize_t k = hear(fd, buf, sizeof buf);
        if (k <= 0)
            return;
        int n = (int) k;
        for (struct nlmsghdr *h = (struct nlmsghdr *) buf; NLMSG_OK(h, n); h = NLMSG_NEXT(h, n)) {
            if (h->nlmsg_seq != SEQ)    /* an answer to an earlier question */
                continue;
            if (h->nlmsg_type == NLMSG_DONE || h->nlmsg_type == NLMSG_ERROR) {
                more = 0;
                break;
            }
            const struct inet_diag_msg *m = NLMSG_DATA(h);
            const struct in6_addr *src = (const struct in6_addr *) m->id.idiag_src;
            int same = family == AF_INET ? !six && m->id.idiag_src[0] == a->s6_addr32[3]
                                         : !memcmp(src, a, sizeof *a);     /* (an IPv4 one in an IPv6 socket: ::ffff:…) */
            if (same && N_ID < MAX_CLOSE) {
                FAMILY[N_ID] = family;
                ID[N_ID++] = m->id;
            }
        }
    }
}

int net_close_from(const char *ip)
{
    struct in6_addr a = { 0 };
    struct in_addr four;
    int six = inet_pton(AF_INET, ip, &four) != 1, closed = 0;
    if (six && inet_pton(AF_INET6, ip, &a) != 1)
        return 0;
    if (!six) {
        a.s6_addr[10] = a.s6_addr[11] = 0xff;
        a.s6_addr32[3] = four.s_addr;
    }
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_SOCK_DIAG);
    if (fd < 0)
        return 0;
    struct timeval tv = { 2, 0 };
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    N_ID = 0;
    if (!six)
        find(fd, AF_INET, &a, six);
    find(fd, AF_INET6, &a, six);
    for (int i = 0; i < N_ID; i++) {
        struct { struct nlmsghdr h; struct inet_diag_req_v2 r; } q = {
            { .nlmsg_len = sizeof q, .nlmsg_type = SOCK_DESTROY, .nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK },
            { .sdiag_family = (unsigned char) FAMILY[i], .sdiag_protocol = IPPROTO_TCP, .idiag_states = TCP_LIVE, .id = ID[i] } };
        struct { struct nlmsghdr h; struct nlmsgerr e; char rest[256]; } r;
        q.h.nlmsg_seq = ++SEQ;
        if (send(fd, &q, sizeof q, 0) < 0)
            continue;
        ssize_t k;
        while ((k = hear(fd, &r, sizeof r)) > 0 && r.h.nlmsg_seq != SEQ)
            ;
        closed += k > 0 && r.h.nlmsg_type == NLMSG_ERROR && !r.e.error;
    }
    close(fd);
    return closed;
}

/* the addresses there are now, all of them, each time: seen_begin, seen for each, seen_end */
static char HERE[MAX_SEEN][INET6_ADDRSTRLEN];
static int N_HERE;

void gone_begin(void) { N_HERE = 0; }

void gone_here(const char *addr)
{
    if (N_HERE < MAX_SEEN)
        snprintf(HERE[N_HERE++], sizeof HERE[0], "%.*s", (int) strcspn(addr, "/"), addr);
}

/* 1: one is gone and its time isn't up yet: look again soon */
int gone_end(void)
{
    int waits = 0;
    for (int i = N_SEEN - 1; i >= 0; i--) {
        int there = 0;
        for (int k = 0; k < N_HERE; k++)
            there |= !strcmp(HERE[k], SEEN[i].ip);
        if (there) {
            SEEN[i].since = 0;
            continue;
        }
        if (!SEEN[i].since)
            SEEN[i].since = now();
        if (now() - SEEN[i].since < GONE_S) {
            waits = 1;
            continue;
        }
        int n = net_close_from(SEEN[i].ip);
        say("%s is gone, %d connections from it closed", SEEN[i].ip, n);
        vpn_moved(SEEN[i].ip);
        SEEN[i] = SEEN[--N_SEEN];
    }
    for (int k = 0; k < N_HERE; k++) {
        int known = 0;
        for (int i = 0; i < N_SEEN; i++)
            known |= !strcmp(HERE[k], SEEN[i].ip);
        if (!known && N_SEEN < MAX_SEEN) {
            snprintf(SEEN[N_SEEN].ip, sizeof SEEN[0].ip, "%.45s", HERE[k]);
            SEEN[N_SEEN++].since = 0;
        }
    }
    return waits;
}
