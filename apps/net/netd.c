/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-net: slynx's network manager.
 *
 * The daemon (root) watches the network cards over rtnetlink and gives every cable card to a dhcpcd of
 * its own, which waits for the cable and gets the address. A Wi-Fi card gets a wpa_supplicant too (wifi.c). A card somebody else runs (NetworkManager,
 * a dhcpcd of rc.inet1, an address set by hand, a bridge it belongs to) is left alone.
 *
 * dhcpcd is on its own once started: slynx-net stopped, crashed or updated leaves the network up, and
 * the next start finds it running (its pid file, /run/CARD.pid).
 *
 * /run/slynx-net.sock, one JSON line each way:
 *   {"do":"status"}               every local user
 *   {"do":"up","card":"eth0"}     root and the group netdev
 *   {"do":"down","card":"eth0"}
 *   {"do":"scan","card":"wlan0"}  {"do":"networks","card":"wlan0"}
 *   {"do":"join","card":"wlan0","ssid":"…","key":"…","hidden":false}  {"do":"forget",…}
 *   {"do":"vpns"}  {"do":"vpn-up","name":"…"}  vpn-down  vpn-forget
 *   {"do":"vpn-save","name":"…","type":"openvpn" or "wireguard","text":"…","domains":["…"],"all":false,
 *    "user":"…","password":"…"}
 *                                 "id" (hex, from networks) in place of "ssid": exact, for any name
 *
 * /etc/slynx/net.conf: "cards = NAME, NAME" also takes cards without hardware (bridges, tests). */
#define _GNU_SOURCE
#include "netd.h"
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <linux/if_arp.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <linux/if.h>
#include <arpa/inet.h>
#include <poll.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/un.h>
#include <termios.h>
#include <time.h>
#include <unistd.h>

#define SOCK "/run/slynx-net.sock"
#define CONF "/etc/slynx/net.conf"
#define MAX_CARDS 32
#define MAX_ADDR 8
#define LOOK_MS 5000                        /* who runs a card is looked at again */
#define SOON_MS 300                         /* a dhcpcd is on its way out */
#ifndef AGAIN_S
#define AGAIN_S 30                          /* a dhcpcd that ended at once: the next try */
#endif

enum { CABLE = 1, WIFI };

typedef struct {
    int index, kind;
    unsigned flags;
    char name[IFNAMSIZ], mac[18];
    char addr[MAX_ADDR][INET6_ADDRSTRLEN + 4];
    int n_addr;
    int master;                 /* part of a bridge or bond */
    int fixed, leased;          /* an address set by hand; one with a lifetime (DHCPv4) */
} Card;

static Card CARD[MAX_CARDS];
static int N_CARD;
static union { struct nlmsghdr h; char room[256]; } OLD[MAX_ADDR];     /* addresses to be taken away */
static int N_OLD, OLD_OF;
static struct { char name[IFNAMSIZ]; time_t at; } TRIED[MAX_CARDS];
static volatile sig_atomic_t STOP;
static int GOING;                           /* how often to look soon for a dhcpcd on its way out */
static int CHANGED;                         /* the user changed something: look again soon */

void say(const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    fputs("slynx-net: ", stderr);
    vfprintf(stderr, f, ap);
    fputc('\n', stderr);
    va_end(ap);
}

/* ---- who runs a card ---- */
/* the program whose pid is in that file is alive and is called name */
int pid_file(const char *path, const char *name)
{
    char buf[32] = "", comm[64] = "", at[64];
    FILE *f = fopen(path, "re");
    if (!f)
        return 0;
    if (!fgets(buf, sizeof buf, f))
        *buf = 0;
    fclose(f);
    int pid = atoi(buf);
    if (pid <= 1)
        return 0;
    snprintf(at, sizeof at, "/proc/%d/comm", pid);
    f = fopen(at, "re");
    if (!f)
        return 0;
    if (!fgets(comm, sizeof comm, f))
        *comm = 0;
    fclose(f);
    comm[strcspn(comm, "\n")] = 0;
    return !strcmp(comm, name) ? pid : 0;
}

static int pid_file_runs(const char *path, const char *name)
{
    return pid_file(path, name) != 0;
}

/* the card's own dhcpcds: 1 plain, 2 with -4, 4 with -6 (added up) */
static int dhcpcd_own(const char *card)
{
    static const char *const DIR[] = { "/run", "/run/dhcpcd" }, *const END[] = { "", "-4", "-6" };
    char p[96];
    int has = 0;
    for (int d = 0; d < 2; d++)
        for (int e = 0; e < 3; e++) {
            snprintf(p, sizeof p, "%s/%s%s.pid", DIR[d], card, END[e]);
            if (pid_file_runs(p, "dhcpcd"))
                has |= 1 << e;
        }
    return has;
}

/* one dhcpcd for all cards */
static int dhcpcd_all(void)
{
    return pid_file_runs("/run/pid", "dhcpcd") || pid_file_runs("/run/dhcpcd/pid", "dhcpcd");
}

/* /run/slynx-net/CARD.off: switched off by the user; CARD.ours: its dhcpcd was started here */
static int mark(const char *card, const char *what)
{
    char p[96];
    snprintf(p, sizeof p, DIR_RUN "/%s.%s", card, what);
    return access(p, F_OK) == 0;
}

static int mark_set(const char *card, const char *what, int on)
{
    char p[96];
    snprintf(p, sizeof p, DIR_RUN "/%s.%s", card, what);
    if (!on)
        return unlink(p) == 0 || errno == ENOENT;
    int fd = open(p, O_WRONLY | O_CREAT | O_CLOEXEC, 0644);
    if (fd >= 0)
        close(fd);
    return fd >= 0;
}

/* "networkmanager", "bridge", "dhcpcd", "off", "other" (an address, and none of these), "" nobody.
 * A leased address without its dhcpcd is somebody else's, unless ours died and left it. */
static const char *owner(const Card *c)
{
    if (pid_file_runs("/run/NetworkManager/NetworkManager.pid", "NetworkManager"))
        return "networkmanager";
    if (c->master)
        return "bridge";
    if (c->kind == WIFI && wifi_foreign(c->name))
        return "other";
    if (dhcpcd_own(c->name))
        return "dhcpcd";
    if (mark(c->name, "off"))
        return "off";
    if (dhcpcd_all())
        return "dhcpcd";
    return c->fixed || (c->leased && !mark(c->name, "ours")) ? "other" : "";
}

/* ---- the cards ---- */
static int in_conf(const char *card, const char *key)
{
    char line[512];
    int yes = 0;
    FILE *f = fopen(CONF, "re");
    while (f && !yes && fgets(line, sizeof line, f)) {
        char *eq = strchr(line, '=');
        if (*line == '#' || !eq)
            continue;
        *eq = 0;
        if (strcmp(strtok(line, " \t") ? line : "", key))
            continue;
        for (char *save = NULL, *n = strtok_r(eq + 1, ", \t\n", &save); n; n = strtok_r(NULL, ", \t\n", &save))
            yes |= !strcmp(n, card);
    }
    if (f)
        fclose(f);
    return yes;
}

static int kind_of(const char *card)
{
    char p[96];
    snprintf(p, sizeof p, "/sys/class/net/%s/phy80211", card);
    if (access(p, F_OK) == 0)
        return WIFI;
#ifdef NET_TEST                         /* a sealed box has no radio */
    if (in_conf(card, "wifi"))
        return WIFI;
#endif
    snprintf(p, sizeof p, "/sys/class/net/%s/device", card);
    return access(p, F_OK) == 0 || in_conf(card, "cards") ? CABLE : 0;
}

static void got_link(const struct nlmsghdr *h)
{
    const struct ifinfomsg *m = NLMSG_DATA(h);
    if (m->ifi_type != ARPHRD_ETHER || (m->ifi_flags & IFF_LOOPBACK) || N_CARD == MAX_CARDS)
        return;
    Card c = { .index = m->ifi_index, .flags = m->ifi_flags };
    int n = (int) IFLA_PAYLOAD(h);
    for (const struct rtattr *a = IFLA_RTA(m); RTA_OK(a, n); a = RTA_NEXT(a, n)) {
        const unsigned char *d = RTA_DATA(a);
        if (a->rta_type == IFLA_IFNAME)
            snprintf(c.name, sizeof c.name, "%.*s", (int) RTA_PAYLOAD(a), (const char *) d);
        else if (a->rta_type == IFLA_MASTER)
            c.master = *(const int *) d;
        else if (a->rta_type == IFLA_ADDRESS && RTA_PAYLOAD(a) == 6)
            snprintf(c.mac, sizeof c.mac, "%02x:%02x:%02x:%02x:%02x:%02x", d[0], d[1], d[2], d[3], d[4], d[5]);
    }
    c.kind = *c.name ? kind_of(c.name) : 0;
    if (c.kind)
        CARD[N_CARD++] = c;
}

static void got_addr(const struct nlmsghdr *h)
{
    const struct ifaddrmsg *m = NLMSG_DATA(h);
    Card *c = NULL;
    for (int i = 0; i < N_CARD; i++)
        if (CARD[i].index == (int) m->ifa_index)
            c = &CARD[i];
    if (!c || m->ifa_scope >= RT_SCOPE_LINK || c->n_addr == MAX_ADDR)
        return;
    const void *at = NULL;
    unsigned fl = m->ifa_flags;
    int n = (int) IFA_PAYLOAD(h);
    for (const struct rtattr *a = IFA_RTA(m); RTA_OK(a, n); a = RTA_NEXT(a, n))
        if (a->rta_type == IFA_LOCAL || (a->rta_type == IFA_ADDRESS && !at))
            at = RTA_DATA(a);
        else if (a->rta_type == IFA_FLAGS)
            fl = *(const unsigned *) RTA_DATA(a);
    char t[INET6_ADDRSTRLEN];
    if (!at || !inet_ntop(m->ifa_family, at, t, sizeof t))
        return;
    snprintf(c->addr[c->n_addr++], sizeof c->addr[0], "%s/%d", t, m->ifa_prefixlen);
    const unsigned char *b = at;        /* 169.254: made up for want of a DHCP server, not a network */
    if (m->ifa_family == AF_INET && b[0] == 169 && b[1] == 254)
        return;
    if (fl & IFA_F_PERMANENT)
        c->fixed = 1;
    else if (m->ifa_family == AF_INET)  /* (IPv6 with a lifetime: the router's, the kernel makes it) */
        c->leased = 1;
}

/* one request to the kernel; its answers go to got. 1 done */
static int ask(struct nlmsghdr *req, void (*got)(const struct nlmsghdr *))
{
    static unsigned seq;
    int fd = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC, NETLINK_ROUTE), ok = 0, torn = 0;
    struct timeval tv = { 2, 0 };
    if (fd < 0)
        return 0;
    setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    req->nlmsg_seq = ++seq;
    static char buf[65536] __attribute__((aligned(NLMSG_ALIGNTO)));
    int more = send(fd, req, req->nlmsg_len, 0) == (ssize_t) req->nlmsg_len;
    while (more) {
        ssize_t k = recv(fd, buf, sizeof buf, 0);
        if (k < 0 && errno == EINTR)
            continue;
        if (k <= 0)
            break;
        int n = (int) k;
        for (struct nlmsghdr *h = (struct nlmsghdr *) buf; NLMSG_OK(h, n); h = NLMSG_NEXT(h, n)) {
            if (h->nlmsg_seq != req->nlmsg_seq)
                continue;
            torn |= (h->nlmsg_flags & NLM_F_DUMP_INTR) != 0;    /* changed meanwhile: not to be trusted */
            if (h->nlmsg_type == NLMSG_DONE || h->nlmsg_type == NLMSG_ERROR) {
                ok = h->nlmsg_type == NLMSG_DONE || ((struct nlmsgerr *) NLMSG_DATA(h))->error == 0;
                more = 0;
                break;
            }
            if (got)
                got(h);
        }
    }
    close(fd);
    return ok && !torn;
}

/* 1: CARD is what the kernel says; 0: it couldn't be read, nothing may be decided on it */
static int cards_read(void)
{
    struct { struct nlmsghdr h; struct ifinfomsg m; } l = {
        { .nlmsg_len = NLMSG_LENGTH(sizeof l.m), .nlmsg_type = RTM_GETLINK, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP },
        { .ifi_family = AF_UNSPEC } };
    struct { struct nlmsghdr h; struct ifaddrmsg m; } a = {
        { .nlmsg_len = NLMSG_LENGTH(sizeof a.m), .nlmsg_type = RTM_GETADDR, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP },
        { .ifa_family = AF_UNSPEC } };
    for (int tries = 0; tries < 3; tries++) {
        N_CARD = 0;
        if (ask(&l.h, got_link) && ask(&a.h, got_addr))
            return 1;
    }
    N_CARD = 0;
    say("the kernel didn't tell the cards");
    return 0;
}

static int link_set(const Card *c, int up)
{
    struct { struct nlmsghdr h; struct ifinfomsg m; } r = {
        { .nlmsg_len = NLMSG_LENGTH(sizeof r.m), .nlmsg_type = RTM_NEWLINK, .nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK },
        { .ifi_family = AF_UNSPEC, .ifi_index = c->index, .ifi_flags = up ? IFF_UP : 0, .ifi_change = IFF_UP } };
    return ask(&r.h, NULL);
}

/* the addresses it has are taken away (IPv6 of the router and fe80:: come and go by themselves) */
static void got_old(const struct nlmsghdr *h)
{
    const struct ifaddrmsg *m = NLMSG_DATA(h);
    if ((int) m->ifa_index == OLD_OF && m->ifa_scope < RT_SCOPE_LINK && N_OLD < MAX_ADDR &&
        (m->ifa_family == AF_INET || (m->ifa_flags & IFA_F_PERMANENT)) && h->nlmsg_len <= sizeof OLD[0])
        memcpy(&OLD[N_OLD++], h, h->nlmsg_len);
}

static void addresses_off(const Card *c)
{
    struct { struct nlmsghdr h; struct ifaddrmsg m; } a = {
        { .nlmsg_len = NLMSG_LENGTH(sizeof a.m), .nlmsg_type = RTM_GETADDR, .nlmsg_flags = NLM_F_REQUEST | NLM_F_DUMP },
        { .ifa_family = AF_UNSPEC } };
    OLD_OF = c->index;
    N_OLD = 0;
    ask(&a.h, got_old);
    for (int i = 0; i < N_OLD; i++) {
        OLD[i].h.nlmsg_type = RTM_DELADDR;
        OLD[i].h.nlmsg_flags = NLM_F_REQUEST | NLM_F_ACK;
        ask(&OLD[i].h, NULL);
    }
}

/* ---- dhcpcd ---- */
int SPAWN_QUIET;

void spawn(char *const argv[])
{
    static const char *const DIR[] = { "/usr/sbin", "/sbin", "/usr/bin" };
    pid_t p = fork();
    if (p != 0) {
        if (p < 0)
            say("fork: %s", strerror(errno));
        return;
    }
    signal(SIGCHLD, SIG_DFL);
    signal(SIGPIPE, SIG_DFL);
    setsid();
    int no = SPAWN_QUIET ? open("/dev/null", O_RDWR | O_CLOEXEC) : -1;
    if (no >= 0)
        dup2(no, 0), dup2(no, 1), dup2(no, 2);
    char *env[] = { "PATH=/usr/sbin:/usr/bin:/sbin:/bin", NULL }, path[64];
    for (int i = 0; i < 3; i++) {
        snprintf(path, sizeof path, "%s/%s", DIR[i], argv[0]);
        execve(path, argv, env);
    }
    say("%s isn't installed", argv[0]);
    _exit(127);
}

char *self_path(void)
{
    static char self[256];
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    self[k > 0 ? k : 0] = 0;
    char *gone = strstr(self, " (deleted)");        /* updated meanwhile: the new one is at the same place */
    if (gone)
        *gone = 0;
    return self;
}

/* how: "-4", "-6" or NULL. Its hook is slynx-net itself (dns.c), not dhcpcd-run-hooks: those would start a
 * wpa_supplicant and write resolv.conf */
static void run_dhcpcd(const char *how, const char *opt, const char *card)
{
    char *argv[8] = { "dhcpcd", "-c", self_path(), (char *) opt };
    int n = 4;
    if (!strcmp(opt, "-b"))             /* no answer is no network: not an address of its own (169.254 …) */
        argv[n++] = "-L";
    if (how)
        argv[n++] = (char *) how;
    argv[n] = (char *) card;
    spawn(argv);
}

int tried_just_now(const char *card)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    int free_one = -1;
    for (int i = 0; i < MAX_CARDS; i++) {
        if (!strcmp(TRIED[i].name, card)) {
            if (t.tv_sec - TRIED[i].at < AGAIN_S)
                return 1;
            free_one = i;
            break;
        }
        if (free_one < 0 && (!*TRIED[i].name || t.tv_sec - TRIED[i].at >= AGAIN_S))
            free_one = i;
    }
    if (free_one < 0)
        return 1;
    snprintf(TRIED[free_one].name, sizeof TRIED[free_one].name, "%s", card);
    TRIED[free_one].at = t.tv_sec;
    return 0;
}

/* every card nobody runs gets its dhcpcd, a Wi-Fi card its wpa_supplicant; one switched off goes down once its dhcpcd is gone.
 * Returns when to look again, in ms */
static int look(void)
{
    int again = LOOK_MS;
    if (!cards_read())
        return again;
    for (int i = 0; i < N_CARD; i++) {
        Card *c = &CARD[i];
        if ((c->flags & IFF_UP) && !strcmp(owner(c), "off")) {
            if (c->kind == WIFI && wifi_runs(c->name))
                wifi_stop(c->name);
            link_set(c, 0);
        }
        if (mark(c->name, "off") && !strcmp(owner(c), "dhcpcd") && GOING-- > 0)
            again = SOON_MS;
        if (!strcmp(owner(c), "networkmanager") || !strcmp(owner(c), "bridge"))
            mark_set(c->name, "ours", 0);
        /* beside a dhcpcd only if that one is ours: else somebody else brought the card up */
        int need_wpa = c->kind == WIFI && !dhcpcd_all() && !wifi_runs(c->name) &&
                       (!*owner(c) || (!strcmp(owner(c), "dhcpcd") && mark(c->name, "ours")));
        if ((*owner(c) && !need_wpa) || tried_just_now(c->name))
            continue;
        if (!(c->flags & IFF_UP) && !link_set(c, 1)) {
            say("%s can't be switched on", c->name);
            continue;
        }
        if (need_wpa) {
            say("%s: wpa_supplicant", c->name);
            wifi_start(c->name);
        }
        if (*owner(c))
            continue;
        say("%s: dhcpcd", c->name);
        mark_set(c->name, "ours", 1);
        run_dhcpcd(NULL, "-b", c->name);
    }
    if (!pid_file_runs("/run/NetworkManager/NetworkManager.pid", "NetworkManager")) {
        gone_begin();
        for (int i = 0; i < N_CARD; i++)
            for (int k = 0; k < CARD[i].n_addr; k++)
                gone_here(CARD[i].addr[k]);
        if (gone_end() && again > 1000)
            again = 1000;
        vpn_look();
        dns_look();
    }
    return again;
}

/* ---- the socket ---- */
static int may_change(uid_t uid)
{
    if (uid == 0)
        return 1;
    struct passwd *pw = getpwuid(uid);
    struct group *gr = getgrnam("netdev");
    if (!pw || !gr)
        return 0;
    gid_t want = gr->gr_gid, g[256];
    int n = 256;
    if (getgrouplist(pw->pw_name, pw->pw_gid, g, &n) < 0)
        return 0;
    for (int i = 0; i < n; i++)
        if (g[i] == want)
            return 1;
    return 0;
}

static SxJson *status(void)
{
    if (!cards_read())
        return NULL;
    SxJson *o = sx_json_new_object(), *all = sx_json_new_array();
    for (int i = 0; i < N_CARD; i++) {
        const Card *c = &CARD[i];
        SxJson *j = sx_json_new_object(), *ad = sx_json_new_array();
        sx_json_set(j, "card", sx_json_new_string(c->name));
        sx_json_set(j, "kind", sx_json_new_string(c->kind == WIFI ? "wifi" : "cable"));
        sx_json_set(j, "mac", sx_json_new_string(c->mac));
        sx_json_set(j, "on", sx_json_new_bool((c->flags & IFF_UP) != 0));
        sx_json_set(j, "carrier", sx_json_new_bool((c->flags & IFF_LOWER_UP) != 0));
        sx_json_set(j, "by", sx_json_new_string(owner(c)));
        if (c->kind == WIFI)
            wifi_status(c->name, j);
        for (int k = 0; k < c->n_addr; k++)
            sx_json_push(ad, sx_json_new_string(c->addr[k]));
        sx_json_set(j, "addresses", ad);
        sx_json_push(all, j);
    }
    sx_json_set(o, "ok", sx_json_new_bool(1));
    sx_json_set(o, "manages", sx_json_new_bool(!pid_file_runs("/run/NetworkManager/NetworkManager.pid", "NetworkManager")));
    sx_json_set(o, "cards", all);
    sx_json_set(o, "dns", dns_status());
    sx_json_set(o, "resolver", sx_json_new_bool(dns_runs()));
    return o;
}

static const char *change(const char *what, const char *name, const SxJson *q)
{
    Card *c = NULL;
    if (!cards_read())
        return "the cards can't be read";
    for (int i = 0; i < N_CARD; i++)
        if (!strcmp(CARD[i].name, name))
            c = &CARD[i];
    if (!c)
        return "no such card";
    const char *by = owner(c);
    if (!strcmp(by, "networkmanager") || !strcmp(by, "bridge"))
        return "another program runs this card";
    CHANGED = 1;
    if (!strcmp(what, "join") || !strcmp(what, "forget")) {
        unsigned char ssid[32];
        int len = wifi_name(q, ssid);
        if (c->kind != WIFI)
            return "not a Wi-Fi card";
        if (!strcmp(by, "off") || !strcmp(by, "other"))
            return !strcmp(by, "off") ? "the card is switched off" : "another program runs this card";
        return *what == 'j' ? wifi_join(name, ssid, len, sx_json_str_or(sx_json_get(q, "key"), ""), sx_json_bool(sx_json_get(q, "hidden"), 0))
                            : wifi_forget(name, ssid, len);
    }
    if (!strcmp(what, "leave"))
        return c->kind != WIFI ? "not a Wi-Fi card" : !strcmp(by, "off") ? "the card is switched off" : wifi_leave(name);
    if (!strcmp(what, "down")) {
        if (!mark_set(c->name, "off", 1))
            return strerror(errno);
        int own = dhcpcd_own(c->name);  /* gives the address back; look() switches the card off after that */
        GOING = 40;
        if ((own & 1) || (!own && dhcpcd_all()))
            run_dhcpcd(NULL, "-k", c->name);
        if (own & 2)
            run_dhcpcd("-4", "-k", c->name);
        if (own & 4)
            run_dhcpcd("-6", "-k", c->name);
        return NULL;
    }
    mark_set(c->name, "off", 0);
    if (!strcmp(by, "other"))           /* only an old address is there: the user wants the card up, so it's ours */
        addresses_off(c);
    for (int i = 0; i < MAX_CARDS; i++)
        if (!strcmp(TRIED[i].name, c->name))
            *TRIED[i].name = 0;
    look();
    return NULL;
}

/* that Wi-Fi card's name as the kernel has it, NULL: none */
static const char *wifi_card(const char *name)
{
    if (cards_read())
        for (int i = 0; i < N_CARD; i++)
            if (CARD[i].kind == WIFI && !strcmp(CARD[i].name, name))
                return CARD[i].name;
    return NULL;
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* NetworkManager is to have it all: nothing of ours goes on */
static int QUIT;

void net_all_away(void)
{
    for (int i = 0; i < 40 && vpn_all_down(); i++)
        nanosleep(&(struct timespec) { 0, 100000000 }, NULL);
    int any = cards_read() != 0;
    for (int i = 0; any && i < N_CARD; i++)
        if (mark(CARD[i].name, "ours")) {
            if (dhcpcd_own(CARD[i].name))
                change("down", CARD[i].name, NULL);
            if (CARD[i].kind == WIFI)
                wifi_stop(CARD[i].name);
        }
    for (int k = 0, left = 1; any && left && k < 60; k++) {     /* each gives its address back */
        left = 0;
        for (int i = 0; i < N_CARD; i++)
            left |= mark(CARD[i].name, "ours") && (dhcpcd_own(CARD[i].name) || (CARD[i].kind == WIFI && wifi_runs(CARD[i].name)));
        nanosleep(&(struct timespec) { 0, 100000000 }, NULL);
    }
    for (int i = 0; any && i < N_CARD; i++) {
        mark_set(CARD[i].name, "ours", 0);
        mark_set(CARD[i].name, "off", 0);
    }
    dns_stop();
}

/* who wants to know when something changes: a byte for each change, they ask what themselves */
#define MAX_WATCH 32
#define WATCH_EACH 8                        /* for one user: nobody takes all the places */
static int WATCH[MAX_WATCH], N_WATCH;
static uid_t WATCH_UID[MAX_WATCH];

static void watch_tell(const char *byte)
{
    for (int i = N_WATCH - 1; i >= 0; i--) {
        char c;
        ssize_t in = recv(WATCH[i], &c, 1, MSG_DONTWAIT);
        int gone = in == 0 || (in < 0 && errno != EAGAIN && errno != EINTR);
        if (!gone && byte)              /* full: it hasn't read the last ones yet, that will do */
            gone = send(WATCH[i], byte, 1, MSG_NOSIGNAL | MSG_DONTWAIT) < 0 && errno != EAGAIN;
        if (gone) {
            close(WATCH[i]);
            WATCH[i] = WATCH[--N_WATCH];
            WATCH_UID[i] = WATCH_UID[N_WATCH];
        }
    }
}

static void watch_look(void)
{
    static char *was;
    if (!N_WATCH)
        return;
    SxJson *o = status(), *v = vpn_list();
    if (o)
        sx_json_set(o, "vpns", v);
    else
        sx_json_free(v);
    char *now = o ? sx_json_write(o, 0) : NULL;
    sx_json_free(o);
    if (!now)
        return;
    if (!was || strcmp(was, now))
        watch_tell("\n");
    free(was);
    was = now;
}

/* one request; a second in all, however slowly it comes in */
static int answer(int fd)         /* 1: the socket stays open */
{
    struct ucred who;
    socklen_t wl = sizeof who;
    struct timeval tv = { 1, 0 };
    static char line[262144];           /* (a VPN with its certificates) */
    size_t n = 0;
    setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
    if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &wl) != 0)
        return 0;
    for (long long end = now_ms() + 1000; n < sizeof line - 1;) {
        long long left = end - now_ms();
        struct pollfd p = { fd, POLLIN, 0 };
        if (left <= 0 || poll(&p, 1, (int) left) <= 0) {
            explicit_bzero(line, n);
            return 0;
        }
        ssize_t k = recv(fd, line + n, sizeof line - 1 - n, MSG_DONTWAIT);
        if (k <= 0)
            break;
        n += (size_t) k;
        if (memchr(line, '\n', n))
            break;
    }
    line[n] = 0;
    SxJson *q = sx_json_parse(line, (size_t) -1, NULL), *a = NULL;
    const char *what = sx_json_str_or(sx_json_get(q, "do"), ""), *err = "unknown request";
    if (!strcmp(what, "watch")) {
        sx_json_free(q);
        int his = 0;
        watch_tell(NULL);               /* the ones that left make room */
        for (int i = 0; i < N_WATCH; i++)
            his += WATCH_UID[i] == who.uid;
        if (N_WATCH == MAX_WATCH || his >= WATCH_EACH)
            return 0;
        WATCH_UID[N_WATCH] = who.uid;
        WATCH[N_WATCH++] = fd;
        return 1;
    }
    if (!strcmp(what, "quit")) {
        err = who.uid == 0 ? NULL : "only root";
        QUIT |= who.uid == 0;
    } else if (!strcmp(what, "dns")) {         /* the hook, or a VPN: name servers came or went */
        err = who.uid == 0 ? NULL : "only root";
        CHANGED = CHANGED || who.uid == 0;
    } else if (!strcmp(what, "vpns")) {
        a = sx_json_new_object();
        sx_json_set(a, "ok", sx_json_new_bool(1));
        sx_json_set(a, "vpns", vpn_list());
    } else if (!strcmp(what, "vpn-get")) {
        if (!may_change(who.uid))
            err = "only root and the group netdev may change the network";
        else if (!(a = vpn_get(sx_json_str_or(sx_json_get(q, "name"), ""))))
            err = "no such VPN";
    } else if (!strncmp(what, "vpn-", 4)) {
        const char *name = sx_json_str_or(sx_json_get(q, "name"), "");
        if (!may_change(who.uid))
            err = "only root and the group netdev may change the network";
        else if (pid_file_runs("/run/NetworkManager/NetworkManager.pid", "NetworkManager") && !strcmp(what, "vpn-up"))
            err = "NetworkManager runs the network";
        else
            err = !strcmp(what, "vpn-save") ? vpn_save(q) : !strcmp(what, "vpn-up") ? vpn_up(name) :
                  !strcmp(what, "vpn-down") ? vpn_down(name) : !strcmp(what, "vpn-forget") ? vpn_forget(name) : err;
        CHANGED = 1;
    } else if (!strcmp(what, "status")) {
        a = status();
        err = "the cards can't be read";
    }
    else if (!strcmp(what, "scan") || !strcmp(what, "networks")) {
        const char *card = wifi_card(sx_json_str_or(sx_json_get(q, "card"), ""));
        err = !card ? "no such Wi-Fi card" : *what == 's' ? wifi_scan(card) : NULL;
        if (card && *what == 'n') {
            a = sx_json_new_object();
            sx_json_set(a, "ok", sx_json_new_bool(1));
            sx_json_set(a, "networks", wifi_networks(card));
        }
    } else if (!strcmp(what, "up") || !strcmp(what, "down") || !strcmp(what, "join") || !strcmp(what, "leave") || !strcmp(what, "forget"))
        err = may_change(who.uid) ? change(what, sx_json_str_or(sx_json_get(q, "card"), ""), q)
                                  : "only root and the group netdev may change the network";
    if (!a) {
        a = sx_json_new_object();
        sx_json_set(a, "ok", sx_json_new_bool(err == NULL));
        if (err)
            sx_json_set(a, "error", sx_json_new_string(err));
    }
    char *t = sx_json_write(a, 0);
    if (t && send(fd, t, strlen(t), MSG_NOSIGNAL) > 0)
        send(fd, "\n", 1, MSG_NOSIGNAL);
    free(t);
    sx_json_free(a);
    sx_json_free(q);
    explicit_bzero(line, n);            /* passwords, keys */
    return 0;
}

#define PID_FILE DIR_RUN "/slynx-net.pid"
#define NAME "slynx-net"                    /* it gives itself, whatever file or link it was started by */

int net_pid(void)
{
    int pid = pid_file(PID_FILE, NAME);
    return pid != getpid() ? pid : 0;
}

int net_reach(void)
{
    struct sockaddr_un at = { .sun_family = AF_UNIX, .sun_path = SOCK };
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    /* one that hangs: its queue fills up and connect() waits (the send limit counts there), or no answer comes */
    struct timeval tv = { 3, 0 }, answer = { 10, 0 };
    if (fd >= 0) {
        setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &answer, sizeof answer);
    }
    if (fd >= 0 && connect(fd, (struct sockaddr *) &at, sizeof at) == 0)
        return fd;
    if (fd >= 0)
        close(fd);
    return -1;
}

static void stop(int sig)
{
    (void) sig;
    STOP = 1;
}

static int serve(void)
{
    int there = net_reach();
    if (there >= 0) {
        close(there);
        say("runs already");
        return 1;
    }
    mkdir(DIR_RUN, 0755);               /* (its files with passwords are 0600 each) */
    unlink(SOCK);
    struct sockaddr_un at = { .sun_family = AF_UNIX, .sun_path = SOCK };
    struct sockaddr_nl nl = { .nl_family = AF_NETLINK, .nl_groups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR };
    int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    int k = socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (s < 0 || k < 0 || bind(s, (struct sockaddr *) &at, sizeof at) != 0 || chmod(SOCK, 0666) != 0 ||
        listen(s, 8) != 0 || bind(k, (struct sockaddr *) &nl, sizeof nl) != 0) {
        say("can't start: %s", strerror(errno));
        return 1;
    }
    prctl(PR_SET_NAME, NAME);
    char me[16];
    snprintf(me, sizeof me, "%d\n", (int) getpid());
    put_private(PID_FILE, me);
    struct sigaction sa = { .sa_handler = stop };
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);           /* nobody to wait for: no zombies */
    long long next = 0;                 /* the next look(), whoever asks meanwhile */
    while (!STOP && !QUIT) {
        struct pollfd p[2] = { { s, POLLIN, 0 }, { k, POLLIN, 0 } };
        long long left = next - now_ms();
        int r = left > 0 ? poll(p, 2, (int) left) : 0;
        if (r < 0)
            continue;
        if (p[1].revents) {             /* something changed: which card, look() finds out */
            char buf[16384];
            while (recv(k, buf, sizeof buf, 0) > 0 || errno == ENOBUFS)
                errno = 0;
        }
        if (r == 0 || p[1].revents) {
            int again = look();
            watch_look();
            next = now_ms() + again;
        }
        if (p[0].revents) {
            int fd = accept4(s, NULL, NULL, SOCK_CLOEXEC);
            if (fd >= 0) {
                if (!answer(fd))
                    close(fd);
                if (next > now_ms() + SOON_MS && CHANGED)
                    next = now_ms() + SOON_MS;
                CHANGED = 0;
            }
        }
    }
    if (QUIT)
        say("ending, with everything"), net_all_away();
    unlink(PID_FILE);
    unlink(SOCK);                       /* (stopped any other way, the dhcpcds go on) */
    return 0;
}

/* sends the request; takes q. NULL: nobody there, said so */
static SxJson *answer_to(SxJson *q)
{
    SxJson *a = net_ask(q);
    if (!a)
        fprintf(stderr, "slynx-net isn't running\n");
    return a;
}

SxJson *net_ask(SxJson *q)
{
    int fd = net_reach();
    if (fd < 0) {
        sx_json_free(q);
        return NULL;
    }
    char *t = sx_json_write(q, 0);
    static char buf[262144];
    size_t n = 0;
    if (t && send(fd, t, strlen(t), MSG_NOSIGNAL) > 0)
        send(fd, "\n", 1, MSG_NOSIGNAL);
    for (ssize_t k; n < sizeof buf - 1 && (k = recv(fd, buf + n, sizeof buf - 1 - n, 0)) > 0;)
        n += (size_t) k;
    buf[n] = 0;
    close(fd);
    free(t);
    sx_json_free(q);
    SxJson *a = sx_json_parse(buf, (size_t) -1, NULL);
    return a ? a : sx_json_new_object();
}

/* takes a */
static int show_it(SxJson *a)
{
    SxJson *all = sx_json_get(a, "cards"), *air = sx_json_get(a, "networks");
    int ok = sx_json_bool(sx_json_get(a, "ok"), 0);
    if (!ok)
        fprintf(stderr, "slynx-net: %s\n", sx_json_str_or(sx_json_get(a, "error"), "no answer"));
    for (size_t i = 0; i < sx_json_len(all); i++) {
        SxJson *c = sx_json_at(all, i), *ad = sx_json_get(c, "addresses");
        const char *by = sx_json_str_or(sx_json_get(c, "by"), "");
        printf("%-10s %-6s %-9s %-15s", sx_json_str_or(sx_json_get(c, "card"), ""), sx_json_str_or(sx_json_get(c, "kind"), ""),
               !sx_json_bool(sx_json_get(c, "on"), 0) ? "off" : sx_json_bool(sx_json_get(c, "carrier"), 0) ? "connected" : "no link",
               *by ? by : "-");
        if (sx_json_get(c, "ssid"))
            printf(" \"%s\" %lld%%", sx_json_str_or(sx_json_get(c, "ssid"), ""), sx_json_int(sx_json_get(c, "signal"), 0));
        for (size_t k = 0; k < sx_json_len(ad); k++)
            printf(" %s", sx_json_str_or(sx_json_at(ad, k), ""));
        putchar('\n');
    }
    for (size_t i = 0; i < sx_json_len(air); i++) {
        SxJson *w = sx_json_at(air, i);
        printf("%3lld%% %s%s%s%s  %s\n", sx_json_int(sx_json_get(w, "signal"), 0), sx_json_bool(sx_json_get(w, "active"), 0) ? "*" : " ",
               sx_json_bool(sx_json_get(w, "secured"), 0) ? " key " : " open", sx_json_bool(sx_json_get(w, "saved"), 0) ? " saved" : "      ",
               sx_json_bool(sx_json_get(w, "refused"), 0) ? " refused" : !sx_json_bool(sx_json_get(w, "usable"), 0) ? " can't" : "",
               sx_json_str_or(sx_json_get(w, "ssid"), ""));
    }
    for (size_t i = 0; i < sx_json_len(sx_json_get(a, "vpns")); i++) {
        SxJson *v = sx_json_at(sx_json_get(a, "vpns"), i), *d = sx_json_get(v, "domains");
        const char *no = sx_json_str_or(sx_json_get(v, "trouble"), "");
        printf("%-16s %-10s %s", sx_json_str_or(sx_json_get(v, "name"), ""), sx_json_str_or(sx_json_get(v, "type"), ""),
               sx_json_str_or(sx_json_get(v, "state"), ""));
        for (size_t k = 0; k < sx_json_len(d); k++)
            printf("%s%s", k ? ", " : "  for ", sx_json_str_or(sx_json_at(d, k), ""));
        printf("%s%s%s\n", sx_json_bool(sx_json_get(v, "all"), 0) ? "  everything" : "", *no ? "  " : "", no);
    }
    for (size_t i = 0, n = sx_json_len(sx_json_get(a, "dns")); i < n; i++) {
        SxJson *d = sx_json_at(sx_json_get(a, "dns"), i), *s = sx_json_get(d, "servers"), *o = sx_json_get(d, "domains");
        printf("names%s:", sx_json_bool(sx_json_get(d, "vpn"), 0) ? " (VPN)" : "");
        for (size_t k = 0; k < sx_json_len(s); k++)
            printf(" %s", sx_json_str_or(sx_json_at(s, k), ""));
        for (size_t k = 0; k < sx_json_len(o); k++)
            printf("%s%s", k ? ", " : "  for ", sx_json_str_or(sx_json_at(o, k), ""));
        putchar('\n');
    }
    if (sx_json_len(sx_json_get(a, "dns")) && !sx_json_bool(sx_json_get(a, "resolver"), 0))
        printf("names: dnsmasq isn't running, only the router is asked\n");
    sx_json_free(a);
    return !ok;
}

/* sends the request, shows the answer; takes q */
static int send_it(SxJson *q)
{
    SxJson *a = answer_to(q);
    return a ? show_it(a) : 1;
}

/* a line from stdin, not shown while it is typed */
static void password(const char *ask, char *key, size_t n)
{
    struct termios was, quiet;
    int tty = isatty(0) && tcgetattr(0, &was) == 0;
    if (tty) {
        fputs(ask, stderr);
        quiet = was;
        quiet.c_lflag &= ~(tcflag_t) ECHO;
        tcsetattr(0, TCSAFLUSH, &quiet);
    }
    if (!fgets(key, (int) n, stdin))
        *key = 0;
    if (tty) {
        tcsetattr(0, TCSAFLUSH, &was);
        fputc('\n', stderr);
    }
    key[strcspn(key, "\n")] = 0;
}

static int client(const char *what, const char *card, const char *ssid, const char *key)
{
    SxJson *q = sx_json_new_object();
    sx_json_set(q, "do", sx_json_new_string(what));
    if (card)
        sx_json_set(q, !strncmp(what, "vpn", 3) ? "name" : "card", sx_json_new_string(card));
    if (ssid)
        sx_json_set(q, "ssid", sx_json_new_string(ssid));
    if (key)
        sx_json_set(q, "key", sx_json_new_string(key));
    return send_it(q);
}

/* the text of a file, as the user who asks; NULL: can't */
static char *file_text(const char *path)
{
    FILE *f = fopen(path, "re");
    char *t = calloc(1, 200001);
    size_t n = f && t ? fread(t, 1, 200000, f) : 0;
    if (f)
        fclose(f);
    if (!n) {
        free(t);
        return NULL;
    }
    return t;
}

/* a VPN's name from its file's: "company client.ovpn" is "company-client", at most 15 characters (a
 * network card's name). Taken: "company-clien-2", unless it is to replace that one */
static void vpn_name(const char *base, int replace, char out[16])
{
    vpn_name_of(base, out);
    if (replace)
        return;
    SxJson *q = sx_json_new_object();
    sx_json_set(q, "do", sx_json_new_string("vpns"));
    SxJson *a = answer_to(q), *all = sx_json_get(a, "vpns");
    char first[16], end[8];
    snprintf(first, sizeof first, "%.15s", out);
    for (int no = 2, taken = 1; taken && no < 100; no++) {
        taken = 0;
        for (size_t i = 0; i < sx_json_len(all); i++)
            taken |= !strcmp(sx_json_str_or(sx_json_get(sx_json_at(all, i), "name"), ""), out);
        if (taken) {
            snprintf(end, sizeof end, "-%d", no);
            snprintf(out, 16, "%.*s%s", (int) (15 - strlen(end)), first, end);
        }
    }
    sx_json_free(a);
}

/* FILE [DOMAIN …]: the files it names (ca, cert, key …) are put inside, the name is the file's */
static int vpn_import(int argc, char **argv)
{
    static const char *const FILES[] = { "ca", "cert", "key", "extra-certs", "tls-auth", "tls-crypt", "tls-crypt-v2", "crl-verify", NULL };
    char *t = file_text(argv[0]), name[64], *out = NULL, dir[4096];
    if (!t) {
        fprintf(stderr, "slynx-net: %s can't be read\n", argv[0]);
        return 1;
    }
    const char *base = strrchr(argv[0], '/');
    snprintf(dir, sizeof dir, "%.*s", base ? (int) (base - argv[0] + 1) : 0, argv[0]);
    int replace = 0;
    for (int i = 1; i < argc; i++)
        replace |= !strcmp(argv[i], "--replace");
    vpn_name(base ? base + 1 : argv[0], replace, name);
    int wg = strcasestr(t, "[Interface]") != NULL, asks = 0;
    size_t n = 0;
    FILE *f = open_memstream(&out, &n);
    for (char *save = NULL, *l = strtok_r(t, "\r\n", &save); f && l; l = strtok_r(NULL, "\r\n", &save)) {
        char w[32] = "", arg[2048] = "", dirn[8] = "", p[8192];
        int got = 0;
        if (!wg && sscanf(l, " %31s %2047s %7s", w, arg, dirn) >= 2 && *arg != '[')
            for (int i = 0; FILES[i]; i++)
                if (!strcmp(w, FILES[i])) {
                    snprintf(p, sizeof p, "%s%s", *arg == '/' ? "" : dir, arg);
                    char *in = file_text(p);
                    if (!in) {
                        fprintf(stderr, "slynx-net: %s can't be read\n", p);
                        return 1;
                    }
                    fprintf(f, "<%s>\n%s\n</%s>\n", w, in, w);
                    if (!strcmp(w, "tls-auth") && (*dirn == '0' || *dirn == '1'))
                        fprintf(f, "key-direction %c\n", *dirn);
                    explicit_bzero(in, strlen(in));
                    free(in);
                    got = 1;
                }
        asks |= !strcmp(w, "auth-user-pass") || !strncmp(l + strspn(l, " \t"), "auth-user-pass", 14);
        if (!got)
            fprintf(f, "%s\n", l);
    }
    fclose(f);
    SxJson *q = sx_json_new_object(), *d = sx_json_new_array();
    sx_json_set(q, "do", sx_json_new_string("vpn-save"));
    sx_json_set(q, "name", sx_json_new_string(name));
    sx_json_set(q, "type", sx_json_new_string(wg ? "wireguard" : "openvpn"));
    sx_json_set(q, "text", sx_json_new_string(out));
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--all"))
            sx_json_set(q, "all", sx_json_new_bool(1));
        else if (!strcmp(argv[i], "--replace"))
            sx_json_set(q, "replace", sx_json_new_bool(1));
        else
            sx_json_push(d, sx_json_new_string(argv[i]));
    if (sx_json_len(d))
        sx_json_set(q, "domains", d);   /* none given: those it has stay */
    else
        sx_json_free(d);
    if (asks) {
        char user[128] = "", key[256] = "";
        if (isatty(0))
            fprintf(stderr, "User: ");
        if (fgets(user, sizeof user, stdin))
            user[strcspn(user, "\n")] = 0;
        if (*user) {                    /* nobody there to say (slynxsys): later, in its settings */
            password("Password: ", key, sizeof key);
            sx_json_set(q, "user", sx_json_new_string(user));
            sx_json_set(q, "password", sx_json_new_string(key));
        }
        explicit_bzero(key, sizeof key);
    }
    explicit_bzero(out, n);
    free(out);
    free(t);
    int r = send_it(q);
    if (!r)
        printf("saved: %s\n", name);
    return r;
}
int main(int argc, char **argv)
{
    int vpn = getenv("slynx_vpn") && getenv("script_type") && argc > 1 && *argv[1] != '-';
    if (vpn || (argc == 1 && getenv("reason") && getenv("interface"))) {    /* OpenVPN or dhcpcd calls */
        int fd = (vpn ? vpn_hook() : dns_hook()) ? net_reach() : -1;
        if (fd >= 0) {
            send(fd, "{\"do\":\"dns\"}\n", 13, MSG_NOSIGNAL);
            char a[64];
            struct timeval tv = { 2, 0 };
            setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
            if (recv(fd, a, sizeof a, 0) < 0)
                errno = 0;
            close(fd);
        }
        return 0;
    }
    if (argc == 2 && !strcmp(argv[1], "--daemon"))
        return serve();
    if (argc >= 2 && (!strcmp(argv[1], "--take-over") || !strcmp(argv[1], "--give-back") || !strcmp(argv[1], "--import"))) {
        if (geteuid() != 0) {
            fprintf(stderr, "slynx-net: only root\n");
            return 1;
        }
        return argv[1][2] == 'i' ? net_import() : argv[1][2] == 'g' ? net_give_back() : net_take_over(argc == 3 && !strcmp(argv[2], "--boot"));
    }
    if (argc == 2 && !strcmp(argv[1], "--status"))
        return client("status", NULL, NULL, NULL);
    if (argc == 3 && (!strcmp(argv[1], "--up") || !strcmp(argv[1], "--down")))
        return client(argv[1] + 2, argv[2], NULL, NULL);
    if (argc == 3 && (!strcmp(argv[1], "--scan") || !strcmp(argv[1], "--networks") || !strcmp(argv[1], "--leave")))
        return client(argv[1] + 2, argv[2], NULL, NULL);
    if (argc == 4 && !strcmp(argv[1], "--forget"))
        return client("forget", argv[2], argv[3], NULL);
    if (argc == 4 && !strcmp(argv[1], "--join")) {      /* the password from stdin: in the arguments ps would show it */
        char key[128] = "";
        password("Password (empty: open or saved): ", key, sizeof key);
        return client("join", argv[2], argv[3], key);
    }
    if (argc == 2 && !strcmp(argv[1], "--vpns"))
        return client("vpns", NULL, NULL, NULL);
    if (argc == 3 && (!strcmp(argv[1], "--vpn-up") || !strcmp(argv[1], "--vpn-down") || !strcmp(argv[1], "--vpn-forget")))
        return client(argv[1] + 2, argv[2], NULL, NULL);
    if (argc >= 3 && !strcmp(argv[1], "--vpn-import"))
        return vpn_import(argc - 2, argv + 2);
    fprintf(stderr, "usage: slynx-net --daemon         run in the foreground (root)\n"
                    "       slynx-net --take-over      from NetworkManager, until the restart (root)\n"
                    "       slynx-net --give-back      to NetworkManager (root)\n"
                    "       slynx-net --status         the cards\n"
                    "       slynx-net --up CARD        --down CARD\n"
                    "       slynx-net --scan CARD      search for Wi-Fi networks\n"
                    "       slynx-net --networks CARD  the ones found and the saved ones\n"
                    "       slynx-net --join CARD NAME (password from stdin)\n"
                    "       slynx-net --leave CARD     off its network, the card stays on\n"
                    "       slynx-net --forget CARD NAME\n"
                    "       slynx-net --vpns           --vpn-up NAME  --vpn-down NAME  --vpn-forget NAME\n"
                    "       slynx-net --vpn-import FILE [--replace] [--all] [DOMAIN ...]  its names; --all: everything goes through it\n");
    return 2;
}
