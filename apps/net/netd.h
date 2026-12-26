/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-net's parts: netd.c (cards, dhcpcd, the socket), wifi.c (wpa_supplicant), dns.c (dnsmasq),
 * vpn.c (OpenVPN, WireGuard) */
#ifndef SLYNX_NETD_H
#define SLYNX_NETD_H
#include "json.h"
#include <stdio.h>

#define DIR_RUN "/run/slynx-net"
#define DIR_SAVED "/etc/slynx/net"          /* the saved networks: root only, the passwords are in there */

void say(const char *f, ...) __attribute__((format(printf, 1, 2)));
int put_private(const char *path, const char *text);     /* 0600, whole or not at all; 1 done */
int pid_file(const char *path, const char *name);        /* the pid in there if it runs under that name, 0 */
char *self_path(void);                      /* where this program is */
extern int SPAWN_QUIET;                     /* what is spawned says nothing (switch.c: its own words only) */
void spawn(char *const argv[]);             /* PATH only, not waited for; argv[0] from /usr/sbin or /sbin */
int tried_just_now(const char *what);       /* started less than half a minute ago: wait */

int net_reach(void);                        /* a socket to the slynx-net that runs, -1: none, or it hangs */
int net_pid(void);                          /* the one that runs, hanging or not; 0 */
SxJson *net_ask(SxJson *q);                 /* takes q; its answer, NULL: nobody there */
/* switch.c: from NetworkManager and back; the exit code, what happened is said */
int net_import(void);
void net_all_away(void);                    /* netd.c: all that slynx-net started ends */
int net_take_over(int boot);
int net_give_back(void);

/* gone.c: the addresses that are there, at every look; what hung on one that went is closed */
void gone_begin(void);
void gone_here(const char *addr);
int gone_end(void);                         /* 1: look again soon */
int net_close_from(const char *ip);         /* TCP connections from it; how many */

/* names: dns_hook as dhcpcd's hook (1: something changed), dns_look puts it all in place */
int dns_hook(void);
int dns_look(void);
SxJson *dns_status(void);
int dns_runs(void);
void dns_stop(void);
int domain_ok(const char *d);
void dns_line(FILE *f, const char *what);   /* "server WHAT" or "domain WHAT", if it is one */

/* VPNs. What comes back: NULL done, else why not */
const char *vpn_save(const SxJson *q);      /* name, type, text, domains, all, user, password */
const char *vpn_up(const char *name);
const char *vpn_down(const char *name);
const char *vpn_forget(const char *name);
SxJson *vpn_list(void);
void vpn_look(void);
void vpn_moved(const char *ip);             /* this address is gone: the VPNs built over it down and up */
/* vpnedit.c: a config for the editor and back */
#define VPN_KEPT "(kept by slynx-net)"
char *vpn_blank(const char *text);              /* certificates and keys as VPN_KEPT */
char *vpn_unblank(const char *text, const char *was, int login, char *why, size_t wn);  /* the saved ones back in; NULL and why */
char *vpn_certs(const char *part);              /* only its certificates; NULL: none */
char *vpn_part(const char *text, const char *tag);      /* what's inside <tag>, malloc'd; NULL: none */
int vpn_line(const char *text, const char **at, const char *word, char *out, size_t n);
int vpn_same_server(const char *was, const char *now);
SxJson *vpn_get(const char *name);              /* its settings, no key and no password in them; NULL: none */
int vpn_all_down(void);                     /* how many still end */
int vpn_from(const char *uuid);             /* saved, from NetworkManager's connection with this uuid */
void vpn_free_name(char name[16]);          /* taken: another one like it */
void vpn_name_of(const char *file, char out[16]);   /* a name for it: letters, digits, - and _ */
int vpn_hook(void);                         /* OpenVPN's up and down script; 1: something changed */

/* Wi-Fi: one wpa_supplicant for each card, on its own once started, as dhcpcd */
int wifi_runs(const char *card);            /* ours answers */
int wifi_foreign(const char *card);         /* somebody else's answers */
void wifi_start(const char *card);
void wifi_stop(const char *card);
const char *wifi_leave(const char *card);                   /* off its network, until one is chosen; the card stays on */
void wifi_status(const char *card, SxJson *into);           /* "state", "ssid", "signal" */
const char *wifi_scan(const char *card);                    /* NULL: started */
SxJson *wifi_networks(const char *card);                    /* in the air and saved, strongest first */
/* a request's network into ssid[32]: its "id" (hex, exact), else its "ssid"; its length, 0: none */
int wifi_name(const SxJson *q, unsigned char *ssid);
/* NULL done, else why not. key "": the saved one, or an open network */
const char *wifi_join(const char *card, const unsigned char *ssid, int len, const char *key, int hidden);
/* one of NetworkManager's, into the saved ones: 1 done, 0 ours is newer, -1 it can't be */
int wifi_keep(const unsigned char *ssid, int len, const char *key, int hidden, long long used, long long changed);
const char *wifi_forget(const char *card, const unsigned char *ssid, int len);
#endif
