/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The firewall (fw.c): what may come in, as slynx keeps it. Shared by the page and slynx-roothelper. */
#ifndef SYS_FW_H
#define SYS_FW_H

#include <stddef.h>

#define FW_CONF "/etc/slynx/firewall.conf"
#define FW_STATE "/run/slynx-firewall.state"
#define FW_MAX 64
#define FW_NETS 16

enum { FW_BLOCK, FW_LAN, FW_ALL };          /* a port: nobody, your network, everyone */

typedef struct {
    int tcp, port, who;
} FwAllow;

typedef struct {
    int on, ping;
    char nets4[FW_NETS][48], nets6[FW_NETS][64];   /* "your network": 192.168.1.0/24, fe80::/10 … */
    int n4, n6;
    FwAllow allow[FW_MAX];
    int n;
} Fw;

void fw_defaults(Fw *f);
int fw_read(Fw *f, const char *path);            /* 0: no file (f has the defaults) */
int fw_parse(Fw *f, const char *text);           /* 0: something in it isn't valid */
void fw_text(const Fw *f, char *out, size_t n);  /* as the file has it */
void fw_nft(const Fw *f, char *out, size_t n);   /* the nftables table it means */
void fw_local_nets(Fw *f);                       /* this machine's networks, as they are now */
int fw_who(const Fw *f, int tcp, int port);      /* FW_BLOCK when not listed */
void fw_set(Fw *f, int tcp, int port, int who);

#endif
