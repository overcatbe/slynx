/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The network, through NetworkManager on the system D-Bus (net.c). */
#ifndef SYS_NET_H
#define SYS_NET_H

#define NET_MAX_DEV 8
#define NET_MAX_AP 16
#define NET_MAX_CONN 20

typedef struct {
    char path[128];                 /* its object on the bus */
    char iface[32];                 /* wlan0, eth0 */
    int type;                       /* NetworkManager's: 1 cable, 2 Wi-Fi */
    int state;                      /* 100 connected, 30 disconnected, 20 unavailable … */
    char connection[128];           /* the connection it has now ("" none) */
    char address[64];               /* its IPv4 address with the prefix, "" none */
} NetDev;

typedef struct {
    char path[128];                 /* the access point's object */
    char ssid[64];
    int strength;                   /* 0 … 100 */
    int secured;                    /* needs a password */
    int active;                     /* the one we're on */
    char known[128];                /* a saved connection for it (its object path), "" none */
} NetAp;

/* a saved connection: a cable's, a Wi-Fi network's, a VPN */
typedef struct {
    char path[128];                 /* the saved connection */
    char id[128], uuid[64];
    char kind[32];                  /* "Cable", "Wi-Fi", "OpenVPN", "WireGuard" … */
    int vpn;                        /* a VPN (or WireGuard) */
    char active[128];               /* its active connection's object, "" if not up */
    int state;                      /* 1 connecting, 2 up, 3 going down; 0 off */
} NetConn;

typedef struct {
    int running;                    /* NetworkManager answers */
    int wifi_on, wifi_hw;           /* Wi-Fi switched on (here, and by the switch/airplane key) */
    NetDev dev[NET_MAX_DEV];
    int n_dev;
    NetAp ap[NET_MAX_AP];           /* strongest first, one per network name */
    int n_ap;
    char wifi_dev[128];             /* the Wi-Fi device's object, "" none */
    NetConn conn[NET_MAX_CONN];     /* the saved connections, VPNs too */
    int n_conn;
} Net;

/* its IPv4 settings */
typedef struct {
    int manual;                     /* 0 automatic (DHCP), 1 fixed */
    char address[64];               /* "192.168.1.20/24" (fixed only) */
    char gateway[64];
    char dns[200];                  /* "1.1.1.1, 9.9.9.9" (with automatic: added to what DHCP gives) */
} NetIp4;

int net_read(Net *n);
/* changes: 1 sent; 0 with the reason in err (NetworkManager's own words, e.g. not allowed) */
int net_wifi_enable(int on, char *err, int len);
int net_scan(const Net *n, char *err, int len);
int net_connect(const Net *n, const NetAp *ap, const char *password, char *err, int len);
int net_disconnect(const NetDev *d, char *err, int len);
const char *net_state_text(int state);
int net_conn_up(const NetConn *c, char *err, int len);      /* NetworkManager picks the device */
int net_conn_down(const NetConn *c, char *err, int len);
int net_conn_forget(const NetConn *c, char *err, int len);  /* deleted, with its saved password */
/* an OpenVPN file (.ovpn) becomes a NetworkManager connection: through nmcli, NetworkManager's
 * own tool, which knows every OpenVPN option; 1 done, msg says which */
int net_import_ovpn(const char *file, char *msg, int len);
/* a network that doesn't show its name: joined by name, with its password ("" open) */
int net_connect_hidden(const Net *n, const char *ssid, const char *password, char *err, int len);
int net_ip4_read(const NetConn *c, NetIp4 *ip);

/* a VPN's own settings: NetworkManager's vpn.data, "key = value" (for OpenVPN: remote, port, ca,
 * cert, key, cipher …; the plugin's names), and whether it carries only its own network's traffic */
#define NET_MAX_KV 64
typedef struct {
    char key[64], value[512];
} NetKV;
typedef struct {
    NetKV kv[NET_MAX_KV];
    int n;
    int own_only;                   /* ipv4.never-default: not the way to the rest of the internet */
} NetVpnData;
int net_vpn_read(const NetConn *c, NetVpnData *v);
const char *net_kv_get(const NetVpnData *v, const char *key);   /* "" when not there */
void net_kv_set(NetVpnData *v, const char *key, const char *value);   /* "" removes it */
/* saved through nmcli (the passwords stay where they are); 1 done, msg says what happened */
int net_vpn_save(const NetConn *c, const NetVpnData *v, char *msg, int len);
/* saved through nmcli (it keeps the stored passwords); up again at once if it is up; 1 done */
int net_ip4_save(const NetConn *c, const NetIp4 *ip, char *msg, int len);

#endif
