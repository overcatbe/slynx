/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The network through slynx-net's socket. net.c asks here first; what was read here has paths that
 * begin with "slynx:", so every change goes back the same way. */
#ifndef SYS_NETSX_H
#define SYS_NETSX_H
#include "net.h"

int netsx_on(void);                             /* slynx-net runs the network */
int netsx_mine(const char *path);               /* read from slynx-net */
int netsx_read(Net *n);                         /* 0: slynx-net doesn't run the network */
int netsx_wifi_enable(int on, char *err, int len);
int netsx_scan(const char *dev, char *err, int len);
int netsx_join(const char *dev, const char *path, const char *ssid, const char *password, char *err, int len);  /* path NULL: a hidden one */
int netsx_disconnect(const NetDev *d, char *err, int len);
int netsx_card_up(const NetDev *d, char *err, int len);
int netsx_conn(const char *what, const NetConn *c, char *err, int len);  /* "up", "down", "forget" */
/* a VPN's settings. The password never comes back: has_password says there is one */
typedef struct {
    char user[128], password[256];              /* password: a new one, "" leaves it */
    char domains[600];                          /* "example.com, example.net" */
    int login, has_password, own_only;
} NetSxVpn;
int netsx_vpn_read(const NetConn *c, NetSxVpn *v);
int netsx_vpn_save(const NetConn *c, const NetSxVpn *v, char *msg, int len);
/* OpenVPN's whole settings (ovpndlg.c): text, parts, all, domains, user …, as slynx-net's vpn-get gives them;
 * the caller frees it; NULL: none. put takes q (text, all, domains, user, password …) */
struct SxJson *netsx_vpn_get(const NetConn *c);
int netsx_vpn_put(const NetConn *c, struct SxJson *q, char *msg, int len);
int netsx_import(const char *file, char *msg, int len);
int netsx_watch(void);                          /* a socket that gets a byte at every change; -1: none */

#endif
