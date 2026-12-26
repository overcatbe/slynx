/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A saved connection's settings, in a window of its own (opened from System → Network, one per
 * connection, several at once).
 *
 *   cable, Wi-Fi  its address on the network (automatic or fixed), gateway, name servers
 *   a VPN         its own settings (NetworkManager's vpn.data: for OpenVPN the server, the login,
 *                 the security, the connection) in plain sections, top to bottom; and all of them
 *                 as text ("All options"), for anything without a field. Fields and text follow
 *                 each other both ways. "Only for its own network" (ipv4.never-default).
 *
 * Save writes through nmcli (net.c), which keeps the stored passwords where they are.
 * A VPN of slynx-net has its certificates and options in its file: here its login, its domains, its routing. */
#include "sys.h"
#include "conndlg.h"
#include "netsx.h"
#include "ovpndlg.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define MAX_OPEN 8

/* ---- OpenVPN's settings: the field for each of the plugin's keys ---- */
enum { F_ENTRY, F_FILE, F_CHECK, F_CHOICE, F_NUMBER };
/* sections shown for some kinds of login only (connection-type) */
enum { G_FIXED = 1, G_CA, G_CERT, G_USER, G_STATIC };

typedef struct {
    const char *key, *label, *hint;
    int type;
    const char *const *vals, *const *names;   /* F_CHOICE: the values and what they're called */
    int n_vals;
    const char *on;                 /* F_CHECK: the value when ticked */
    int group;
    const char *section;            /* a heading before it */
} Field;

static const char *const KIND_V[] = { "tls", "password", "password-tls", "static-key" };
static const char *const KIND_N[] = { N_("Certificates"), N_("User name and password"), N_("Password and certificates"),
                                      N_("Static key") };
static const char *const DIR_V[] = { "", "0", "1" };
static const char *const DIR_N[] = { N_("none"), "0", "1" };
static const char *const CIPHER_V[] = { "", "AES-256-GCM", "AES-128-GCM", "CHACHA20-POLY1305", "AES-256-CBC",
                                        "AES-128-CBC" };
static const char *const CIPHER_N[] = { N_("the server's (default)"), "AES-256-GCM", "AES-128-GCM",
                                        "CHACHA20-POLY1305", "AES-256-CBC", "AES-128-CBC" };
static const char *const AUTH_V[] = { "", "SHA256", "SHA384", "SHA512", "SHA1" };
static const char *const AUTH_N[] = { N_("the default"), "SHA256", "SHA384", "SHA512", "SHA1" };
static const char *const COMP_V[] = { "", "lzo", "lz4", "lz4-v2", "stub-v2" };
static const char *const COMP_N[] = { N_("none"), "LZO", "LZ4", "LZ4 v2", N_("none, but the server may") };
static const char *const DEV_V[] = { "", "tun", "tap" };
static const char *const DEV_N[] = { N_("tun (the usual)"), "tun", "tap" };

#define CHOICE(v, n) F_CHOICE, v, n, sizeof v / sizeof v[0]
static const Field OVPN[] = {
    { "remote", N_("Server"), N_("vpn.example.com (several: a, b)"), F_ENTRY, 0, 0, 0, 0, 0, N_("Server") },
    { "port", N_("Port"), "1194", F_NUMBER, 0, 0, 0, 0, 0, 0 },
    { "proto-tcp", NULL, N_("Use TCP (instead of UDP)"), F_CHECK, 0, 0, 0, "yes", 0, 0 },
    { "connection-type", N_("Login with"), NULL, CHOICE(KIND_V, KIND_N), 0, 0, N_("Login") },
    { "ca", N_("CA certificate"), N_("the server's CA: ca.crt"), F_FILE, 0, 0, 0, 0, G_CA, 0 },
    { "cert", N_("Your certificate"), "you.crt", F_FILE, 0, 0, 0, 0, G_CERT, 0 },
    { "key", N_("Your key"), "you.key", F_FILE, 0, 0, 0, 0, G_CERT, 0 },
    { "username", N_("User name"), NULL, F_ENTRY, 0, 0, 0, 0, G_USER, 0 },
    { "static-key", N_("Static key"), "static.key", F_FILE, 0, 0, 0, 0, G_STATIC, 0 },
    { "static-key-direction", N_("Its direction"), NULL, CHOICE(DIR_V, DIR_N), 0, G_STATIC, 0 },
    { "cipher", N_("Cipher"), NULL, CHOICE(CIPHER_V, CIPHER_N), 0, 0, N_("Security") },
    { "auth", "HMAC", NULL, CHOICE(AUTH_V, AUTH_N), 0, 0, 0 },
    { "ta", N_("TLS auth key"), "ta.key", F_FILE, 0, 0, 0, 0, 0, 0 },
    { "ta-dir", N_("Its direction"), NULL, CHOICE(DIR_V, DIR_N), 0, 0, 0 },
    { "tls-crypt", N_("TLS crypt key"), "tls-crypt.key", F_FILE, 0, 0, 0, 0, 0, 0 },
    { "remote-cert-tls", NULL, N_("Make sure it is the server (its certificate says so)"), F_CHECK, 0, 0, 0, "server", 0, 0 },
    { "compress", N_("Compression"), NULL, CHOICE(COMP_V, COMP_N), 0, 0, N_("Connection") },
    { "dev-type", N_("Device"), NULL, CHOICE(DEV_V, DEV_N), 0, 0, 0 },
    { "tunnel-mtu", "MTU", "1500", F_NUMBER, 0, 0, 0, 0, 0, 0 },
};
#define N_OVPN ((int) (sizeof OVPN / sizeof OVPN[0]))
#define MAX_CHOICE 8

typedef struct {
    SysDialog *d;
    NetConn c;
    /* cable, Wi-Fi */
    SxWidget *method, *addr, *gw, *dns;
    /* a VPN */
    int vpn, ovpn;
    NetVpnData v;
    SxWidget *w[N_OVPN], *mark[N_OVPN], *own, *all;
    /* one of slynx-net's */
    int sx, read;                   /* read: the fields show what slynx-net has */
    SxWidget *user, *pass, *domains;
    const char *items[N_OVPN][MAX_CHOICE];
    char extra[N_OVPN][64];         /* a value the list doesn't know: shown as it is */
    int syncing;                    /* fields and text are being made to match: no echo */
} ConnDlg;

static ConnDlg *OPEN[MAX_OPEN];

static void gone(SysDialog *d, void *data)
{
    (void) d;
    ConnDlg *cd = data;
    for (int i = 0; i < MAX_OPEN; i++)
        if (OPEN[i] == cd)
            OPEN[i] = NULL;
    free(cd);
}

static void on_close(SxWidget *w, void *data)
{
    (void) w;
    sys_dialog_leave(data);
}

/* ---- cable, Wi-Fi: the address ---- */
static void ip4_load(ConnDlg *cd)
{
    NetIp4 ip;
    if (!net_ip4_read(&cd->c, &ip))
        memset(&ip, 0, sizeof ip);
    sx_dropdown_set(cd->method, ip.manual);
    sx_entry_set(cd->addr, ip.address);
    sx_entry_set(cd->gw, ip.gateway);
    sx_entry_set(cd->dns, ip.dns);
    form_show_group(sys_dialog_form(cd->d), G_FIXED, ip.manual);
    sys_dialog_asks(cd->d, NULL);       /* as it is now: what comes is a change */
}

static void on_method(SxWidget *w, void *data)
{
    ConnDlg *cd = data;
    form_show_group(sys_dialog_form(cd->d), G_FIXED, sx_dropdown_get(w) == 1);
}

static void ip4_save(ConnDlg *cd)
{
    NetIp4 ip = { .manual = sx_dropdown_get(cd->method) == 1 };
    snprintf(ip.address, sizeof ip.address, "%s", sx_entry_get(cd->addr));
    snprintf(ip.gateway, sizeof ip.gateway, "%s", sx_entry_get(cd->gw));
    snprintf(ip.dns, sizeof ip.dns, "%s", sx_entry_get(cd->dns));
    char msg[400];
    if (net_ip4_save(&cd->c, &ip, msg, sizeof msg))
        ip4_load(cd);                   /* as NetworkManager has it now */
    sys_dialog_status(cd->d, msg);
}

static void ip4_build(ConnDlg *cd, SysForm *f, SxWindow *win)
{
    form_heading(f, N_("Address"));
    static const char *const METHODS[] = { N_("Automatic (DHCP)"), N_("Fixed address") };
    cd->method = sx_dropdown_new(win, METHODS, 2, 0);
    sx_widget_on_change(cd->method, on_method, cd);
    form_row(f, N_("Address"), cd->method);
    form_group(f, G_FIXED);
    cd->addr = sx_entry_new(win, "", _("192.168.1.20/24"));
    sx_entry_chars(cd->addr, 28);
    form_row(f, N_("IP address"), cd->addr);
    cd->gw = sx_entry_new(win, "", _("192.168.1.1 (the router)"));
    sx_entry_chars(cd->gw, 28);
    form_row(f, N_("Gateway"), cd->gw);
    form_group(f, 0);
    cd->dns = sx_entry_new(win, "", _("e.g. 1.1.1.1, 9.9.9.9 (empty: the router's)"));
    sx_entry_chars(cd->dns, 40);
    form_row(f, N_("DNS"), cd->dns);
    form_gap(f);
    form_text(f, N_("Saving reconnects"));
}

/* ---- a VPN ---- */
static void vpn_text(ConnDlg *cd)       /* the settings as "key = value" lines */
{
    static char text[NET_MAX_KV * 600];
    size_t at = 0;
    text[0] = 0;
    for (int i = 0; i < cd->v.n && at < sizeof text - 4; i++)
        at += (size_t) snprintf(text + at, sizeof text - at, "%s = %s\n", cd->v.kv[i].key, cd->v.kv[i].value);
    sx_textbox_set(cd->all, text);
}

static void vpn_parse(ConnDlg *cd)      /* the text back into the settings */
{
    NetVpnData v = { .own_only = cd->v.own_only };
    const char *p = sx_textbox_get(cd->all);
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t) (e - p) : strlen(p);
        char line[600];
        snprintf(line, sizeof line, "%.*s", (int) (n < sizeof line ? n : sizeof line - 1), p);
        char *eq = strchr(line, '=');
        if (eq && line[0] != '#') {
            *eq = 0;
            sx_trim(line);
            sx_trim(eq + 1);
            if (*line)
                net_kv_set(&v, line, eq + 1);
        }
        p += n + (e ? 1 : 0);
    }
    cd->v = v;
}

static int file_ok(const char *path)
{
    char full[1100];
    if (path[0] == '~' && getenv("HOME"))
        snprintf(full, sizeof full, "%s%s", getenv("HOME"), path + 1);
    else
        snprintf(full, sizeof full, "%s", path);
    return access(full, R_OK) == 0;
}

/* the fields show cd->v */
static void vpn_fields(ConnDlg *cd)
{
    SysForm *f = sys_dialog_form(cd->d);
    for (int i = 0; i < N_OVPN; i++) {
        const Field *fd = &OVPN[i];
        const char *val = net_kv_get(&cd->v, fd->key);
        switch (fd->type) {
        case F_ENTRY: case F_NUMBER:
            sx_entry_set(cd->w[i], val);
            break;
        case F_FILE:
            sx_entry_set(cd->w[i], val);
            sx_label_set(cd->mark[i], !*val ? "" : file_ok(val) ? "✓" : _("not found"));
            break;
        case F_CHECK:
            sx_check_set(cd->w[i], !strcmp(val, fd->on));
            break;
        case F_CHOICE: {
            int at = -1, n = fd->n_vals;
            for (int k = 0; k < fd->n_vals; k++) {
                cd->items[i][k] = fd->names[k];
                if (!strcmp(val, fd->vals[k]))
                    at = k;
            }
            if (at < 0 && *val && n < MAX_CHOICE) {    /* a value we have no name for: as it is */
                snprintf(cd->extra[i], sizeof cd->extra[i], "%s", val);
                cd->items[i][n] = cd->extra[i];
                at = n++;
            }
            sx_dropdown_set_items(cd->w[i], cd->items[i], n, at < 0 ? 0 : at);
            break;
        }
        }
    }
    /* what the login needs (connection-type; tls when nothing is said) */
    const char *kind = net_kv_get(&cd->v, "connection-type");
    int tls = !*kind || !strcmp(kind, "tls"), pw = !strcmp(kind, "password"), both = !strcmp(kind, "password-tls"),
        st = !strcmp(kind, "static-key");
    form_show_group(f, G_CA, tls || pw || both);
    form_show_group(f, G_CERT, tls || both);
    form_show_group(f, G_USER, pw || both);
    form_show_group(f, G_STATIC, st);
    sx_check_set(cd->own, cd->v.own_only);
}

/* a field changed: into the settings, and the text */
static void on_field(SxWidget *w, void *data)
{
    ConnDlg *cd = data;
    if (cd->syncing)
        return;
    for (int i = 0; i < N_OVPN; i++) {
        if (cd->w[i] != w)
            continue;
        const Field *fd = &OVPN[i];
        const char *val = "";
        switch (fd->type) {
        case F_ENTRY: case F_NUMBER: case F_FILE: val = sx_entry_get(w); break;
        case F_CHECK: val = sx_check_get(w) ? fd->on : ""; break;
        case F_CHOICE: {
            int k = sx_dropdown_get(w);
            val = k < fd->n_vals ? fd->vals[k] : cd->extra[i];
            break;
        }
        }
        net_kv_set(&cd->v, fd->key, val);
    }
    cd->syncing = 1;
    vpn_text(cd);
    vpn_fields(cd);                     /* the login's fields may come or go; ✓ for a file */
    cd->syncing = 0;
}

/* the text changed: into the settings, and the fields */
static void on_all(SxWidget *w, void *data)
{
    (void) w;
    ConnDlg *cd = data;
    if (cd->syncing)
        return;
    vpn_parse(cd);
    cd->syncing = 1;
    vpn_fields(cd);
    cd->syncing = 0;
}

static void on_own(SxWidget *w, void *data)
{
    ((ConnDlg *) data)->v.own_only = sx_check_get(w);
}

static void vpn_load(ConnDlg *cd)
{
    if (!net_vpn_read(&cd->c, &cd->v))
        memset(&cd->v, 0, sizeof cd->v);
    cd->syncing = 1;
    if (cd->ovpn)
        vpn_fields(cd);
    sx_check_set(cd->own, cd->v.own_only);
    vpn_text(cd);
    cd->syncing = 0;
    sys_dialog_asks(cd->d, NULL);
}

static void vpn_save(ConnDlg *cd)
{
    vpn_parse(cd);                      /* the text has everything the fields have */
    cd->v.own_only = sx_check_get(cd->own);
    char msg[400];
    if (net_vpn_save(&cd->c, &cd->v, msg, sizeof msg))
        vpn_load(cd);
    sys_dialog_status(cd->d, msg);
}

static void vpn_build(ConnDlg *cd, SysForm *f, SxWindow *win)
{
    if (cd->ovpn) {
        for (int i = 0; i < N_OVPN; i++) {
            const Field *fd = &OVPN[i];
            if (fd->section) {
                form_group(f, 0);
                form_heading(f, fd->section);
            }
            form_group(f, fd->group);
            switch (fd->type) {
            case F_ENTRY: case F_NUMBER:
                cd->w[i] = sx_entry_new(win, "", fd->hint ? sx_tr(fd->hint) : NULL);
                sx_entry_chars(cd->w[i], fd->type == F_NUMBER ? 8 : 36);
                if (fd->type == F_NUMBER)
                    sx_entry_digits(cd->w[i], 1);
                sx_entry_live(cd->w[i], 1);
                form_row(f, fd->label, cd->w[i]);
                break;
            case F_FILE: {
                cd->w[i] = sx_entry_new(win, "", fd->hint ? sx_tr(fd->hint) : NULL);
                sx_entry_chars(cd->w[i], 36);
                sx_entry_live(cd->w[i], 1);
                cd->mark[i] = sx_label_new(win, "", SX_LABEL_DIM);
                SxWidget *l[] = { cd->w[i], cd->mark[i] };
                form_line(f, fd->label, l, 2);
                break;
            }
            case F_CHECK:
                cd->w[i] = sx_check_new(win, sx_tr(fd->hint), 0);
                form_row(f, fd->label, cd->w[i]);
                break;
            case F_CHOICE:
                cd->w[i] = sx_dropdown_new(win, fd->names, fd->n_vals, 0);
                form_row(f, fd->label, cd->w[i]);
                break;
            }
            sx_widget_on_change(cd->w[i], on_field, cd);
        }
        form_group(f, 0);
    }
    form_heading(f, N_("Routing"));
    cd->own = sx_check_new(win, _("Split tunnel"), 0);
    sx_widget_on_change(cd->own, on_own, cd);
    form_row(f, NULL, cd->own);
    form_text(f, N_("On: only the VPN's network. Off: everything"));
    form_heading(f, N_("All options"));
    form_text(f, N_("key = value, one per line"));
    cd->all = sx_textbox_new(win, "", 10);
    sx_widget_on_change(cd->all, on_all, cd);
    form_wide(f, cd->all);
    form_text(f, N_("Passwords aren't here: slynx-keyring keeps them, and asks when the VPN connects."));
}

/* ---- a VPN of slynx-net ---- */
static void sx_load(ConnDlg *cd)
{
    NetSxVpn v;
    cd->read = netsx_vpn_read(&cd->c, &v);
    if (!cd->read) {
        sys_dialog_status(cd->d, _("slynx-net doesn't have this VPN, or doesn't answer."));
        return;
    }
    sx_entry_set(cd->user, v.user);
    sx_entry_set(cd->pass, "");
    sx_entry_set(cd->domains, v.domains);
    sx_check_set(cd->own, v.own_only);
    form_show_group(sys_dialog_form(cd->d), G_USER, v.login);
    sys_dialog_asks(cd->d, NULL);
}

static void sx_save(ConnDlg *cd)
{
    NetSxVpn v;
    char msg[400];
    if (!cd->read) {                    /* empty fields aren't settings: never saved */
        sx_load(cd);
        if (cd->read)
            sys_dialog_status(cd->d, _("Not saved: its settings were only read now."));
        return;
    }
    if (!netsx_vpn_read(&cd->c, &v)) {  /* (whether it wants a login) */
        sys_dialog_status(cd->d, _("Not saved: slynx-net doesn't have this VPN, or doesn't answer."));
        return;
    }
    snprintf(v.user, sizeof v.user, "%s", sx_entry_get(cd->user));
    snprintf(v.password, sizeof v.password, "%s", sx_entry_get(cd->pass));
    snprintf(v.domains, sizeof v.domains, "%s", sx_entry_get(cd->domains));
    v.own_only = sx_check_get(cd->own);
    if (netsx_vpn_save(&cd->c, &v, msg, sizeof msg))
        sx_load(cd);
    explicit_bzero(&v, sizeof v);
    sys_dialog_status(cd->d, msg);
}

static void sx_build(ConnDlg *cd, SysForm *f, SxWindow *win)
{
    NetSxVpn v;
    netsx_vpn_read(&cd->c, &v);
    form_group(f, G_USER);
    form_heading(f, N_("Login"));
    cd->user = sx_entry_new(win, "", NULL);
    sx_entry_chars(cd->user, 36);
    form_row(f, N_("User name"), cd->user);
    cd->pass = sx_entry_new(win, "", v.has_password ? _("saved (empty: stays)") : NULL);
    sx_entry_secret(cd->pass, 1);
    sx_entry_chars(cd->pass, 36);
    form_row(f, N_("Password"), cd->pass);
    form_group(f, 0);
    form_heading(f, N_("DNS"));
    cd->domains = sx_entry_new(win, "", "example.com, example.net");
    sx_entry_chars(cd->domains, 36);
    form_row(f, N_("Domains"), cd->domains);
    form_text(f, N_("Names in these domains are asked for through the VPN"));
    form_heading(f, N_("Routing"));
    cd->own = sx_check_new(win, _("Split tunnel"), 0);
    form_row(f, NULL, cd->own);
    form_text(f, N_("On: only the VPN's network. Off: everything"));
}

/* ---- the window ---- */
static void on_save(SxWidget *w, void *data)
{
    (void) w;
    ConnDlg *cd = sys_dialog_data(data);
    if (cd->sx)
        sx_save(cd);
    else if (cd->vpn)
        vpn_save(cd);
    else
        ip4_save(cd);
}

void conn_dialog_open(const NetConn *c)
{
    if (c->vpn && netsx_mine(c->path) && !strcmp(c->kind, "OpenVPN")) {
        ovpn_dialog_open(c);
        return;
    }
    int slot = -1;
    for (int i = 0; i < MAX_OPEN; i++) {
        if (OPEN[i] && !strcmp(OPEN[i]->c.uuid, c->uuid)) {
            sys_dialog_raise(OPEN[i]->d);
            return;
        }
        if (!OPEN[i] && slot < 0)
            slot = i;
    }
    if (slot < 0) {
        sys_status(_("Eight settings windows are open: close one first."));
        return;
    }
    ConnDlg *cd = calloc(1, sizeof *cd);
    cd->c = *c;
    cd->vpn = c->vpn;
    cd->sx = c->vpn && netsx_mine(c->path);
    cd->ovpn = c->vpn && !cd->sx && !strcmp(c->kind, "OpenVPN");
    char title[200];
    snprintf(title, sizeof title, "%s  (%s)", c->id, c->kind);
    const char *about = cd->sx ? N_("This VPN's login, domains and routing. Certificates and options come from its file.")
                                : cd->vpn ? N_("This VPN's settings. NetworkManager keeps them; Save hands them over.")
                                : N_("Its address on the network (IPv4): given by the router (automatic), or a "
                                     "fixed one you choose. Extra name servers (DNS) go with either.");
    cd->d = sys_dialog_new(title, about, cd->vpn ? 570 : 480, cd->sx ? 450 : cd->vpn ? 615 : 345, gone, cd);
    if (!cd->d) {
        free(cd);
        return;
    }
    OPEN[slot] = cd;
    SysForm *f = sys_dialog_form(cd->d);
    SxWindow *win = form_window(f);
    form_text(f, about);
    if (cd->sx)
        sx_build(cd, f, win);
    else if (cd->vpn)
        vpn_build(cd, f, win);
    else
        ip4_build(cd, f, win);
    sys_dialog_button(cd->d, _("Close"), SX_BUTTON_NORMAL, on_close);
    sys_dialog_button(cd->d, _("Save"), SX_BUTTON_ACCENT, on_save);
    if (cd->sx)
        sx_load(cd);
    else if (cd->vpn)
        vpn_load(cd);
    else
        ip4_load(cd);
    sys_dialog_ready(cd->d);
}
