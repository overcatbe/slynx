/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The network through NetworkManager's D-Bus interface, spoken directly with libdbus (libnm, its
 * own client library, is GLib: not for us).
 *
 *   org.freedesktop.NetworkManager            GetDevices, WirelessEnabled, ActivateConnection,
 *                                             AddAndActivateConnection
 *   ….Device            Interface, DeviceType, State, ActiveConnection, Ip4Config, Disconnect
 *   ….Device.Wireless   GetAllAccessPoints, ActiveAccessPoint, RequestScan
 *   ….AccessPoint       Ssid, Strength, Flags, WpaFlags, RsnFlags
 *   ….Settings          ListConnections; ….Settings.Connection GetSettings (the saved networks)
 *
 * Connecting to a saved network activates its connection; a new one gets a connection made with
 * the password (WPA-PSK) and NetworkManager keeps it. Whether you may is NetworkManager's and
 * polkit's decision; when it says no, its reason is shown.
 *
 * VPN: the saved connections of type vpn or wireguard, up or down (ActivateConnection on no
 * device, DeactivateConnection); an .ovpn file comes in through nmcli, NetworkManager's own tool
 * (we only run it). Where slynx-net runs the network, all of it goes there instead (netsx.c). Their passwords: slynx-keyring is NetworkManager's agent (nmagent.c). */
#include "net.h"
#include "netsx.h"
#include "slynx.h"
#include <dbus/dbus.h>
#include <stdarg.h>
#include <stdint.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define NM "org.freedesktop.NetworkManager"
#define NM_PATH "/org/freedesktop/NetworkManager"
#define PROPS "org.freedesktop.DBus.Properties"
#define TIMEOUT 3000

static DBusConnection *bus(void)
{
    static DBusConnection *c;
    if (!c) {
        c = dbus_bus_get(DBUS_BUS_SYSTEM, NULL);
        if (c)
            dbus_connection_set_exit_on_disconnect(c, FALSE);
    }
    return c;
}

static DBusMessage *call(const char *path, const char *iface, const char *method, DBusError *err, int first_type, ...)
{
    DBusConnection *c = bus();
    if (!c)
        return NULL;
    DBusMessage *m = dbus_message_new_method_call(NM, path, iface, method);
    va_list ap;
    va_start(ap, first_type);
    if (first_type != DBUS_TYPE_INVALID)
        dbus_message_append_args_valist(m, first_type, ap);
    va_end(ap);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, TIMEOUT, err);
    dbus_message_unref(m);
    return r;
}

/* ---- reading properties: GetAll, then pick what we need from the a{sv} ---- */
typedef struct {
    DBusMessage *msg;
    DBusMessageIter dict;
} Props;

static int props(Props *p, const char *path, const char *iface)
{
    p->msg = call(path, PROPS, "GetAll", NULL, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID);
    DBusMessageIter it;
    if (!p->msg || !dbus_message_iter_init(p->msg, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY) {
        if (p->msg)
            dbus_message_unref(p->msg);
        p->msg = NULL;
        return 0;
    }
    dbus_message_iter_recurse(&it, &p->dict);
    return 1;
}

/* the value of `key` (inside its variant), or 0 */
static int prop(Props *p, const char *key, DBusMessageIter *val)
{
    DBusMessageIter d = p->dict, e;
    while (dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY) {
        const char *k;
        dbus_message_iter_recurse(&d, &e);
        dbus_message_iter_get_basic(&e, &k);
        if (!strcmp(k, key)) {
            dbus_message_iter_next(&e);
            dbus_message_iter_recurse(&e, val);
            return 1;
        }
        dbus_message_iter_next(&d);
    }
    return 0;
}

static void prop_str(Props *p, const char *key, char *out, size_t n)
{
    DBusMessageIter v;
    *out = 0;
    if (prop(p, key, &v)) {
        int t = dbus_message_iter_get_arg_type(&v);
        if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH) {
            const char *s;
            dbus_message_iter_get_basic(&v, &s);
            snprintf(out, n, "%s", s);
        }
    }
}

static unsigned prop_uint(Props *p, const char *key)
{
    DBusMessageIter v;
    if (!prop(p, key, &v))
        return 0;
    int t = dbus_message_iter_get_arg_type(&v);
    if (t == DBUS_TYPE_UINT32) {
        dbus_uint32_t u;
        dbus_message_iter_get_basic(&v, &u);
        return u;
    }
    if (t == DBUS_TYPE_BYTE) {
        unsigned char b;
        dbus_message_iter_get_basic(&v, &b);
        return b;
    }
    if (t == DBUS_TYPE_BOOLEAN) {
        dbus_bool_t b;
        dbus_message_iter_get_basic(&v, &b);
        return b;
    }
    return 0;
}

/* ay → text (an SSID: bytes, usually UTF-8) */
static void bytes_of(DBusMessageIter *v, char *out, size_t n)
{
    *out = 0;
    if (dbus_message_iter_get_arg_type(v) != DBUS_TYPE_ARRAY)
        return;
    DBusMessageIter a;
    const char *data;
    int len;
    dbus_message_iter_recurse(v, &a);
    dbus_message_iter_get_fixed_array(&a, &data, &len);
    snprintf(out, n, "%.*s", len, data);
}

static void props_free(Props *p)
{
    if (p->msg)
        dbus_message_unref(p->msg);
    p->msg = NULL;
}

/* an "ao" reply → paths */
static int paths(DBusMessage *r, char out[][128], int max)
{
    DBusMessageIter it, a;
    int n = 0;
    if (!r || !dbus_message_iter_init(r, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return 0;
    dbus_message_iter_recurse(&it, &a);
    while (n < max && dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_OBJECT_PATH) {
        const char *s;
        dbus_message_iter_get_basic(&a, &s);
        snprintf(out[n++], 128, "%s", s);
        dbus_message_iter_next(&a);
    }
    return n;
}

/* the first IPv4 address of a device, "a.b.c.d/prefix" */
static void address_of(const char *ip4, char *out, size_t n)
{
    *out = 0;
    if (!*ip4 || !strcmp(ip4, "/"))
        return;
    Props p;
    if (!props(&p, ip4, NM ".IP4Config"))
        return;
    DBusMessageIter v, arr, dict, e, var;
    if (prop(&p, "AddressData", &v) && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&v, &arr);
        if (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_ARRAY) {
            char addr[48] = "";
            unsigned prefix = 0;
            dbus_message_iter_recurse(&arr, &dict);
            while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
                const char *k;
                dbus_message_iter_recurse(&dict, &e);
                dbus_message_iter_get_basic(&e, &k);
                dbus_message_iter_next(&e);
                dbus_message_iter_recurse(&e, &var);
                if (!strcmp(k, "address") && dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_STRING) {
                    const char *s;
                    dbus_message_iter_get_basic(&var, &s);
                    snprintf(addr, sizeof addr, "%s", s);
                } else if (!strcmp(k, "prefix") && dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_UINT32) {
                    dbus_uint32_t u;
                    dbus_message_iter_get_basic(&var, &u);
                    prefix = u;
                }
                dbus_message_iter_next(&dict);
            }
            if (*addr)
                snprintf(out, n, "%s/%u", addr, prefix);
        }
    }
    props_free(&p);
}

/* the saved Wi-Fi connections: name of the network → its connection's object */
static int saved_wifi(char ssid[][64], char conn[][128], int max)
{
    char list[64][128];
    DBusMessage *r = call(NM_PATH "/Settings", NM ".Settings", "ListConnections", NULL, DBUS_TYPE_INVALID);
    int n = paths(r, list, 64), k = 0;
    if (r)
        dbus_message_unref(r);
    for (int i = 0; i < n && k < max; i++) {
        DBusMessage *s = call(list[i], NM ".Settings.Connection", "GetSettings", NULL, DBUS_TYPE_INVALID);
        DBusMessageIter it, groups, g, inner, e, var;
        if (!s)
            continue;
        if (dbus_message_iter_init(s, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&it, &groups);
            while (dbus_message_iter_get_arg_type(&groups) == DBUS_TYPE_DICT_ENTRY) {
                const char *gname;
                dbus_message_iter_recurse(&groups, &g);
                dbus_message_iter_get_basic(&g, &gname);
                dbus_message_iter_next(&g);
                if (!strcmp(gname, "802-11-wireless")) {
                    dbus_message_iter_recurse(&g, &inner);
                    while (dbus_message_iter_get_arg_type(&inner) == DBUS_TYPE_DICT_ENTRY) {
                        const char *key;
                        dbus_message_iter_recurse(&inner, &e);
                        dbus_message_iter_get_basic(&e, &key);
                        dbus_message_iter_next(&e);
                        dbus_message_iter_recurse(&e, &var);
                        if (!strcmp(key, "ssid")) {
                            bytes_of(&var, ssid[k], 64);
                            if (sx_fitsn(conn[k], 128, "%s", list[i]))  /* a cut address is another one */
                                k++;
                        }
                        dbus_message_iter_next(&inner);
                    }
                }
                dbus_message_iter_next(&groups);
            }
        }
        dbus_message_unref(s);
    }
    return k;
}

static int done(DBusMessage *r, DBusError *e, char *err, int len);   /* further down */

/* one saved connection's connection.type, id, uuid (and vpn.service-type) */
static int conn_info(const char *path, char *type, char *id, char *uuid, char *service)
{
    *type = *id = *uuid = *service = 0;
    DBusMessage *s = call(path, NM ".Settings.Connection", "GetSettings", NULL, DBUS_TYPE_INVALID);
    DBusMessageIter it, groups, g, inner, e, var;
    if (!s)
        return 0;
    if (dbus_message_iter_init(s, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&it, &groups);
        while (dbus_message_iter_get_arg_type(&groups) == DBUS_TYPE_DICT_ENTRY) {
            const char *gname;
            dbus_message_iter_recurse(&groups, &g);
            dbus_message_iter_get_basic(&g, &gname);
            dbus_message_iter_next(&g);
            dbus_message_iter_recurse(&g, &inner);
            while (dbus_message_iter_get_arg_type(&inner) == DBUS_TYPE_DICT_ENTRY) {
                const char *key, *str = NULL;
                dbus_message_iter_recurse(&inner, &e);
                dbus_message_iter_get_basic(&e, &key);
                dbus_message_iter_next(&e);
                dbus_message_iter_recurse(&e, &var);
                if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_STRING)
                    dbus_message_iter_get_basic(&var, &str);
                if (str && !strcmp(gname, "connection")) {
                    if (!strcmp(key, "type"))
                        snprintf(type, 32, "%s", str);
                    else if (!strcmp(key, "id"))
                        snprintf(id, 128, "%s", str);
                    else if (!strcmp(key, "uuid"))
                        snprintf(uuid, 64, "%s", str);
                } else if (str && !strcmp(gname, "vpn") && !strcmp(key, "service-type")) {
                    snprintf(service, 128, "%s", str);
                }
                dbus_message_iter_next(&inner);
            }
            dbus_message_iter_next(&groups);
        }
    }
    dbus_message_unref(s);
    return 1;
}

static const char *kind_of(const char *type, const char *service);

/* the saved connections (the kinds people use), and which are up */
static void read_conns(Net *n)
{
    char list[64][128];
    DBusMessage *r = call(NM_PATH "/Settings", NM ".Settings", "ListConnections", NULL, DBUS_TYPE_INVALID);
    int nc = paths(r, list, 64);
    if (r)
        dbus_message_unref(r);
    for (int i = 0; i < nc && n->n_conn < NET_MAX_CONN; i++) {
        char type[32], id[128], uuid[64], service[128];
        if (!conn_info(list[i], type, id, uuid, service) || !kind_of(type, service))
            continue;
        NetConn *c = &n->conn[n->n_conn];
        memset(c, 0, sizeof *c);
        if (!sx_fits(c->path, "%s", list[i]))   /* a cut address is another one: left out */
            continue;
        n->n_conn++;
        snprintf(c->id, sizeof c->id, "%s", id);
        snprintf(c->uuid, sizeof c->uuid, "%s", uuid);
        snprintf(c->kind, sizeof c->kind, "%s", kind_of(type, service));
        c->vpn = !strcmp(type, "vpn") || !strcmp(type, "wireguard");
    }
    /* the active ones: NetworkManager's ActiveConnections, each with its Uuid and State */
    Props nm;
    char act[32][128];
    int na = 0;
    if (props(&nm, NM_PATH, NM)) {
        DBusMessageIter v;
        if (prop(&nm, "ActiveConnections", &v) && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_ARRAY) {
            DBusMessageIter a;
            dbus_message_iter_recurse(&v, &a);
            while (na < 32 && dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_OBJECT_PATH) {
                const char *p;
                dbus_message_iter_get_basic(&a, &p);
                snprintf(act[na++], 128, "%s", p);
                dbus_message_iter_next(&a);
            }
        }
        props_free(&nm);
    }
    for (int i = 0; i < na; i++) {
        Props p;
        char uuid[64];
        if (!props(&p, act[i], NM ".Connection.Active"))
            continue;
        prop_str(&p, "Uuid", uuid, sizeof uuid);
        unsigned st = prop_uint(&p, "State");
        props_free(&p);
        for (int k = 0; k < n->n_conn; k++)
            if (!strcmp(n->conn[k].uuid, uuid)) {
                if (!sx_fits(n->conn[k].active, "%s", act[i]))
                    *n->conn[k].active = 0;
                n->conn[k].state = (int) st;
            }
    }
}

int net_conn_up(const NetConn *v, char *err, int len)
{
    if (netsx_mine(v->path))
        return netsx_conn("up", v, err, len);
    DBusError e;
    dbus_error_init(&e);
    const char *conn = v->path, *none = "/";
    DBusMessage *r = call(NM_PATH, NM, "ActivateConnection", &e, DBUS_TYPE_OBJECT_PATH, &conn,
                          DBUS_TYPE_OBJECT_PATH, &none, DBUS_TYPE_OBJECT_PATH, &none, DBUS_TYPE_INVALID);
    return done(r, &e, err, len);
}

int net_conn_down(const NetConn *v, char *err, int len)
{
    if (netsx_mine(v->path))
        return netsx_conn("down", v, err, len);
    if (!*v->active)
        return 1;
    DBusError e;
    dbus_error_init(&e);
    const char *act = v->active;
    DBusMessage *r = call(NM_PATH, NM, "DeactivateConnection", &e, DBUS_TYPE_OBJECT_PATH, &act, DBUS_TYPE_INVALID);
    return done(r, &e, err, len);
}

int net_conn_forget(const NetConn *c, char *err, int len)
{
    if (netsx_mine(c->path))
        return netsx_conn("forget", c, err, len);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = call(c->path, NM ".Settings.Connection", "Delete", &e, DBUS_TYPE_INVALID);
    return done(r, &e, err, len);
}

/* nmcli with these arguments (no shell); what it says, first line, into msg; 1 when it did it */
static int nmcli(char *const argv[], char *msg, int len, const char *fallback_ok, const char *fallback_no)
{
    char *said = NULL;
    int code = sx_run(argv, NULL, NULL, SX_RUN_STDERR, &said);
    int ok = code == 0;
    if (code == 127)
        snprintf(msg, (size_t) len, "%s", _("nmcli isn't installed (it comes with NetworkManager)."));
    else if (said && *said)
        snprintf(msg, (size_t) len, "%.*s", (int) strcspn(said, "\n"), said);
    else
        snprintf(msg, (size_t) len, "%s", ok ? fallback_ok : fallback_no);
    sx_run_free(said);
    return ok;
}

int net_import_ovpn(const char *file, char *msg, int len)
{
    char path[1100];
    if (file[0] == '~' && getenv("HOME"))
        snprintf(path, sizeof path, "%s%s", getenv("HOME"), file + 1);
    else
        snprintf(path, sizeof path, "%s", file);
    if (access(path, R_OK) != 0) {
        snprintf(msg, (size_t) len, _("Can't read %s."), path);
        return 0;
    }
    if (netsx_on())
        return netsx_import(path, msg, len);
    char *argv[] = { "nmcli", "connection", "import", "type", "openvpn", "file", path, NULL };
    return nmcli(argv, msg, len, _("Imported."), _("nmcli couldn't import it."));
}

static int by_strength(const void *a, const void *b)
{
    return ((const NetAp *) b)->strength - ((const NetAp *) a)->strength;
}

int net_read(Net *n)
{
    if (netsx_read(n))
        return 1;
    memset(n, 0, sizeof *n);
    Props nm;
    if (!props(&nm, NM_PATH, NM))
        return 0;
    n->running = 1;
    n->wifi_on = (int) prop_uint(&nm, "WirelessEnabled");
    n->wifi_hw = (int) prop_uint(&nm, "WirelessHardwareEnabled");
    props_free(&nm);

    char devs[16][128];
    DBusMessage *r = call(NM_PATH, NM, "GetDevices", NULL, DBUS_TYPE_INVALID);
    int nd = paths(r, devs, 16);
    if (r)
        dbus_message_unref(r);
    char active_ap[128] = "";
    for (int i = 0; i < nd && n->n_dev < NET_MAX_DEV; i++) {
        Props p;
        if (!props(&p, devs[i], NM ".Device"))
            continue;
        NetDev *d = &n->dev[n->n_dev];
        if (!sx_fits(d->path, "%s", devs[i])) {
            props_free(&p);
            continue;
        }
        prop_str(&p, "Interface", d->iface, sizeof d->iface);
        d->type = (int) prop_uint(&p, "DeviceType");
        d->state = (int) prop_uint(&p, "State");
        char ac[128], ip4[128];
        prop_str(&p, "ActiveConnection", ac, sizeof ac);
        prop_str(&p, "Ip4Config", ip4, sizeof ip4);
        props_free(&p);
        if (d->type != 1 && d->type != 2)   /* cable and Wi-Fi; not the loopback, bridges, tunnels */
            continue;
        if (*ac && strcmp(ac, "/") && props(&p, ac, NM ".Connection.Active")) {
            prop_str(&p, "Id", d->connection, sizeof d->connection);
            props_free(&p);
        }
        address_of(ip4, d->address, sizeof d->address);
        if (d->type == 2 && !*n->wifi_dev) {
            snprintf(n->wifi_dev, sizeof n->wifi_dev, "%s", d->path);
            if (props(&p, d->path, NM ".Device.Wireless")) {
                prop_str(&p, "ActiveAccessPoint", active_ap, sizeof active_ap);
                props_free(&p);
            }
        }
        n->n_dev++;
    }

    if (*n->wifi_dev) {
        char aps[64][128], ssid[32][64], conn[32][128];
        r = call(n->wifi_dev, NM ".Device.Wireless", "GetAllAccessPoints", NULL, DBUS_TYPE_INVALID);
        int na = paths(r, aps, 64);
        if (r)
            dbus_message_unref(r);
        int ns = saved_wifi(ssid, conn, 32);
        for (int i = 0; i < na; i++) {
            Props p;
            if (!props(&p, aps[i], NM ".AccessPoint"))
                continue;
            NetAp a = { 0 };
            DBusMessageIter v;
            if (prop(&p, "Ssid", &v))
                bytes_of(&v, a.ssid, sizeof a.ssid);
            a.strength = (int) prop_uint(&p, "Strength");
            a.secured = (prop_uint(&p, "Flags") & 1) || prop_uint(&p, "WpaFlags") || prop_uint(&p, "RsnFlags");
            props_free(&p);
            if (!sx_fits(a.path, "%s", aps[i]))
                continue;
            a.active = !strcmp(aps[i], active_ap);
            if (!*a.ssid)                   /* a hidden network: no name to show */
                continue;
            for (int k = 0; k < ns; k++)
                if (!strcmp(ssid[k], a.ssid))
                    if (!sx_fits(a.known, "%s", conn[k]))
                        *a.known = 0;
            int j;                          /* one line per name: the strongest (or the one we're on) */
            for (j = 0; j < n->n_ap; j++)
                if (!strcmp(n->ap[j].ssid, a.ssid))
                    break;
            if (j < n->n_ap) {
                if (a.active || (!n->ap[j].active && a.strength > n->ap[j].strength))
                    n->ap[j] = a;
            } else if (n->n_ap < NET_MAX_AP) {
                n->ap[n->n_ap++] = a;
            }
        }
        qsort(n->ap, (size_t) n->n_ap, sizeof n->ap[0], by_strength);
    }
    read_conns(n);
    return 1;
}

/* ---- changing ---- */
static int done(DBusMessage *r, DBusError *e, char *err, int len)
{
    if (r) {
        dbus_message_unref(r);
        return 1;
    }
    snprintf(err, (size_t) len, "%s", dbus_error_is_set(e) ? e->message : _("NetworkManager doesn't answer."));
    dbus_error_free(e);
    return 0;
}

int net_wifi_enable(int on, char *err, int len)
{
    if (netsx_on())
        return netsx_wifi_enable(on, err, len);
    DBusConnection *c = bus();
    if (!c)
        return snprintf(err, (size_t) len, "%s", _("No system bus.")), 0;
    DBusMessage *m = dbus_message_new_method_call(NM, NM_PATH, PROPS, "Set");
    const char *iface = NM, *key = "WirelessEnabled";
    dbus_bool_t b = on ? TRUE : FALSE;
    DBusMessageIter it, var;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &iface);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "b", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &b);
    dbus_message_iter_close_container(&it, &var);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, TIMEOUT, &e);
    dbus_message_unref(m);
    return done(r, &e, err, len);
}

static void empty_dict(DBusMessageIter *it)
{
    DBusMessageIter d;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "{sv}", &d);
    dbus_message_iter_close_container(it, &d);
}

int net_scan(const Net *n, char *err, int len)
{
    if (netsx_mine(n->wifi_dev))
        return netsx_scan(n->wifi_dev, err, len);
    if (!*n->wifi_dev)
        return snprintf(err, (size_t) len, "%s", _("No Wi-Fi here.")), 0;
    DBusMessage *m = dbus_message_new_method_call(NM, n->wifi_dev, NM ".Device.Wireless", "RequestScan");
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    empty_dict(&it);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(bus(), m, TIMEOUT, &e);
    dbus_message_unref(m);
    return done(r, &e, err, len);
}

/* {"802-11-wireless-security": {"key-mgmt": "wpa-psk", "psk": password}}, and for a hidden network
 * {"802-11-wireless": {"ssid": its name as bytes, "hidden": true}} */
static void psk_settings(DBusMessageIter *it, const char *password, const char *hidden_ssid)
{
    DBusMessageIter groups, g, inner, e, var;
    const char *gname = "802-11-wireless-security", *k1 = "key-mgmt", *v1 = "wpa-psk", *k2 = "psk";
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "{sa{sv}}", &groups);
    if (hidden_ssid) {
        const char *wname = "802-11-wireless", *kssid = "ssid", *khid = "hidden";
        DBusMessageIter arr;
        dbus_bool_t yes = TRUE;
        int n = (int) strlen(hidden_ssid);
        dbus_message_iter_open_container(&groups, DBUS_TYPE_DICT_ENTRY, NULL, &g);
        dbus_message_iter_append_basic(&g, DBUS_TYPE_STRING, &wname);
        dbus_message_iter_open_container(&g, DBUS_TYPE_ARRAY, "{sv}", &inner);
        dbus_message_iter_open_container(&inner, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &kssid);
        dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "ay", &var);
        dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "y", &arr);
        dbus_message_iter_append_fixed_array(&arr, DBUS_TYPE_BYTE, &hidden_ssid, n);
        dbus_message_iter_close_container(&var, &arr);
        dbus_message_iter_close_container(&e, &var);
        dbus_message_iter_close_container(&inner, &e);
        dbus_message_iter_open_container(&inner, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &khid);
        dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "b", &var);
        dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &yes);
        dbus_message_iter_close_container(&e, &var);
        dbus_message_iter_close_container(&inner, &e);
        dbus_message_iter_close_container(&g, &inner);
        dbus_message_iter_close_container(&groups, &g);
    }
    if (password && *password) {
        dbus_message_iter_open_container(&groups, DBUS_TYPE_DICT_ENTRY, NULL, &g);
        dbus_message_iter_append_basic(&g, DBUS_TYPE_STRING, &gname);
        dbus_message_iter_open_container(&g, DBUS_TYPE_ARRAY, "{sv}", &inner);
        const char *keys[2] = { k1, k2 }, *vals[2] = { v1, password };
        for (int i = 0; i < 2; i++) {
            dbus_message_iter_open_container(&inner, DBUS_TYPE_DICT_ENTRY, NULL, &e);
            dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &keys[i]);
            dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "s", &var);
            dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &vals[i]);
            dbus_message_iter_close_container(&e, &var);
            dbus_message_iter_close_container(&inner, &e);
        }
        dbus_message_iter_close_container(&g, &inner);
        dbus_message_iter_close_container(&groups, &g);
    }
    dbus_message_iter_close_container(it, &groups);
}

int net_connect(const Net *n, const NetAp *ap, const char *password, char *err, int len)
{
    if (netsx_mine(n->wifi_dev))
        return netsx_join(n->wifi_dev, ap->path, ap->ssid, password, err, len);
    if (!*n->wifi_dev)
        return snprintf(err, (size_t) len, "%s", _("No Wi-Fi here.")), 0;
    DBusError e;
    dbus_error_init(&e);
    const char *dev = n->wifi_dev, *specific = ap->path;
    DBusMessage *r;
    if (*ap->known) {                   /* saved: just switch it on */
        const char *conn = ap->known;
        r = call(NM_PATH, NM, "ActivateConnection", &e, DBUS_TYPE_OBJECT_PATH, &conn, DBUS_TYPE_OBJECT_PATH, &dev,
                 DBUS_TYPE_OBJECT_PATH, &specific, DBUS_TYPE_INVALID);
    } else {                            /* new: NetworkManager makes the connection, with the password */
        DBusMessage *m = dbus_message_new_method_call(NM, NM_PATH, NM, "AddAndActivateConnection");
        DBusMessageIter it;
        dbus_message_iter_init_append(m, &it);
        psk_settings(&it, ap->secured ? password : NULL, NULL);
        dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &dev);
        dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &specific);
        r = dbus_connection_send_with_reply_and_block(bus(), m, TIMEOUT, &e);
        dbus_message_unref(m);
    }
    return done(r, &e, err, len);
}

int net_disconnect(const NetDev *d, char *err, int len)
{
    if (netsx_mine(d->path))
        return netsx_disconnect(d, err, len);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = call(d->path, NM ".Device", "Disconnect", &e, DBUS_TYPE_INVALID);
    return done(r, &e, err, len);
}

const char *net_state_text(int s)
{
    if (s == 100) return _("connected");
    if (s >= 40 && s < 100) return _("connecting…");
    if (s == 110) return _("disconnecting…");
    if (s == 120) return _("failed");
    if (s == 30) return _("not connected");
    if (s == 20) return _("unavailable");        /* no cable, or switched off */
    if (s == 10) return _("not managed");
    return _("unknown");
}

int net_connect_hidden(const Net *n, const char *ssid, const char *password, char *err, int len)
{
    if (!*n->wifi_dev)
        return snprintf(err, (size_t) len, "%s", _("No Wi-Fi here.")), 0;
    if (!ssid || !*ssid || strlen(ssid) > 32)
        return snprintf(err, (size_t) len, "%s", _("A network's name has 1 to 32 characters.")), 0;
    if (netsx_mine(n->wifi_dev))
        return netsx_join(n->wifi_dev, NULL, ssid, password, err, len);
    DBusError e;
    dbus_error_init(&e);
    const char *dev = n->wifi_dev, *specific = "/";
    DBusMessage *m = dbus_message_new_method_call(NM, NM_PATH, NM, "AddAndActivateConnection");
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    psk_settings(&it, password, ssid);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &dev);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_OBJECT_PATH, &specific);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(bus(), m, TIMEOUT, &e);
    dbus_message_unref(m);
    return done(r, &e, err, len);
}

/* ---- a connection's settings ---- */
static const char *kind_of(const char *type, const char *service)
{
    static const struct { const char *t, *k; } K[] = {
        { "802-3-ethernet", "Cable" }, { "802-11-wireless", "Wi-Fi" }, { "wireguard", "WireGuard" },
        { "gsm", "Mobile" }, { "bluetooth", "Bluetooth" },
    };
    if (!strcmp(type, "vpn")) {         /* org.freedesktop.NetworkManager.openvpn → OpenVPN */
        static char k[32];
        const char *dot = strrchr(service, '.');
        snprintf(k, sizeof k, "%s", dot && !strcmp(dot + 1, "openvpn") ? "OpenVPN" : dot ? dot + 1 : "VPN");
        return k;
    }
    for (size_t i = 0; i < sizeof K / sizeof K[0]; i++)
        if (!strcmp(type, K[i].t))
            return K[i].k;
    return NULL;                        /* loopback, bridges, tun … : not offered */
}

static void ip_text(uint32_t be, char *out, size_t n)  /* NetworkManager's u: the address, network order */
{
    const unsigned char *b = (const unsigned char *) &be;
    snprintf(out, n, "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
}

int net_ip4_read(const NetConn *c, NetIp4 *ip)
{
    memset(ip, 0, sizeof *ip);
    if (netsx_mine(c->path))            /* no D-Bus path: libdbus would end the program */
        return 0;
    DBusMessage *s = call(c->path, NM ".Settings.Connection", "GetSettings", NULL, DBUS_TYPE_INVALID);
    DBusMessageIter it, groups, g, inner, e, var;
    if (!s)
        return 0;
    if (dbus_message_iter_init(s, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&it, &groups);
        for (; dbus_message_iter_get_arg_type(&groups) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&groups)) {
            const char *gname;
            dbus_message_iter_recurse(&groups, &g);
            dbus_message_iter_get_basic(&g, &gname);
            if (strcmp(gname, "ipv4"))
                continue;
            dbus_message_iter_next(&g);
            dbus_message_iter_recurse(&g, &inner);
            for (; dbus_message_iter_get_arg_type(&inner) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&inner)) {
                const char *key;
                dbus_message_iter_recurse(&inner, &e);
                dbus_message_iter_get_basic(&e, &key);
                dbus_message_iter_next(&e);
                dbus_message_iter_recurse(&e, &var);
                int t = dbus_message_iter_get_arg_type(&var);
                if (!strcmp(key, "method") && t == DBUS_TYPE_STRING) {
                    const char *m;
                    dbus_message_iter_get_basic(&var, &m);
                    ip->manual = !strcmp(m, "manual");
                } else if (!strcmp(key, "gateway") && t == DBUS_TYPE_STRING) {
                    const char *gw;
                    dbus_message_iter_get_basic(&var, &gw);
                    snprintf(ip->gateway, sizeof ip->gateway, "%s", gw);
                } else if (!strcmp(key, "address-data") && t == DBUS_TYPE_ARRAY && !*ip->address) {
                    DBusMessageIter arr, d, de, dv;     /* aa{sv}: the first one */
                    dbus_message_iter_recurse(&var, &arr);
                    if (dbus_message_iter_get_arg_type(&arr) != DBUS_TYPE_ARRAY)
                        continue;
                    dbus_message_iter_recurse(&arr, &d);
                    const char *addr = NULL;
                    unsigned prefix = 0;
                    for (; dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&d)) {
                        const char *k2;
                        dbus_message_iter_recurse(&d, &de);
                        dbus_message_iter_get_basic(&de, &k2);
                        dbus_message_iter_next(&de);
                        dbus_message_iter_recurse(&de, &dv);
                        if (!strcmp(k2, "address") && dbus_message_iter_get_arg_type(&dv) == DBUS_TYPE_STRING)
                            dbus_message_iter_get_basic(&dv, &addr);
                        else if (!strcmp(k2, "prefix") && dbus_message_iter_get_arg_type(&dv) == DBUS_TYPE_UINT32)
                            dbus_message_iter_get_basic(&dv, &prefix);
                    }
                    if (addr)
                        snprintf(ip->address, sizeof ip->address, "%s/%u", addr, prefix);
                } else if (!strcmp(key, "dns") && t == DBUS_TYPE_ARRAY && !*ip->dns) {
                    DBusMessageIter arr;
                    dbus_message_iter_recurse(&var, &arr);
                    size_t at = 0;
                    for (; dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_UINT32; dbus_message_iter_next(&arr)) {
                        uint32_t v;
                        char one[20];
                        dbus_message_iter_get_basic(&arr, &v);
                        ip_text(v, one, sizeof one);
                        at += (size_t) snprintf(ip->dns + at, sizeof ip->dns - at, "%s%s", at ? ", " : "", one);
                        if (at >= sizeof ip->dns)
                            break;
                    }
                }
            }
        }
    }
    dbus_message_unref(s);
    return 1;
}

static int valid_ip(const char *s)
{
    unsigned a, b, c, d;
    char rest;
    return sscanf(s, "%u.%u.%u.%u%c", &a, &b, &c, &d, &rest) == 4 && a < 256 && b < 256 && c < 256 && d < 256;
}

int net_ip4_save(const NetConn *c, const NetIp4 *ip, char *msg, int len)
{
    if (netsx_mine(c->path))
        return snprintf(msg, (size_t) len, "%s", _("Not with slynx-net yet.")), 0;
    char addr[64] = "", dns[220] = "";
    /* the DNS list as nmcli wants it: "1.1.1.1 9.9.9.9" (we let people type commas too) */
    size_t at = 0;
    for (const char *p = ip->dns; *p && at < sizeof dns - 1; p++)
        dns[at++] = *p == ',' || *p == ';' ? ' ' : *p;
    dns[at] = 0;
    char copy[220];
    snprintf(copy, sizeof copy, "%s", dns);
    for (char *t = strtok(copy, " "); t; t = strtok(NULL, " "))
        if (!valid_ip(t))
            return snprintf(msg, (size_t) len, _("\"%s\" is no IPv4 address (DNS)."), t), 0;
    if (ip->manual) {
        snprintf(addr, sizeof addr, "%s", ip->address);
        char *slash = strchr(addr, '/');
        if (slash)
            *slash = 0;
        if (!valid_ip(addr))
            return snprintf(msg, (size_t) len, "%s", _("The address should look like 192.168.1.20/24.")), 0;
        int prefix = slash ? atoi(slash + 1) : 24;     /* no /: the usual home network's */
        if (prefix < 1 || prefix > 32)
            return snprintf(msg, (size_t) len, "%s", _("The part after / is 1 … 32 (24 at home, mostly).")), 0;
        snprintf(addr + strlen(addr), sizeof addr - strlen(addr), "/%d", prefix);
        if (*ip->gateway && !valid_ip(ip->gateway))
            return snprintf(msg, (size_t) len, "%s", _("The gateway should look like 192.168.1.1.")), 0;
    }
    char uuid[64];
    snprintf(uuid, sizeof uuid, "%s", c->uuid);
    char *argv[] = { "nmcli", "connection", "modify", uuid,
                     "ipv4.method", ip->manual ? "manual" : "auto",
                     "ipv4.addresses", ip->manual ? addr : "",
                     "ipv4.gateway", ip->manual ? (char *) ip->gateway : "",
                     "ipv4.dns", dns, NULL };
    if (!nmcli(argv, msg, len, _("Saved."), _("nmcli couldn't save it.")))
        return 0;
    /* up now? then up again, so it takes effect (a moment without network) */
    char *active[] = { "nmcli", "-g", "GENERAL.STATE", "connection", "show", uuid, NULL };
    char state[200];
    nmcli(active, state, sizeof state, "", "");
    if (strstr(state, "activated")) {
        char *up[] = { "nmcli", "connection", "up", uuid, NULL };
        if (!nmcli(up, msg, len, _("Saved, and connected again with it."), _("Saved; connecting again failed.")))
            return 0;
        snprintf(msg, (size_t) len, "%s", _("Saved, and connected again with it."));
    } else {
        snprintf(msg, (size_t) len, "%s", _("Saved: it takes effect the next time it connects."));
    }
    return 1;
}

/* ---- a VPN's own settings ---- */
const char *net_kv_get(const NetVpnData *v, const char *key)
{
    for (int i = 0; i < v->n; i++)
        if (!strcmp(v->kv[i].key, key))
            return v->kv[i].value;
    return "";
}

void net_kv_set(NetVpnData *v, const char *key, const char *value)
{
    for (int i = 0; i < v->n; i++)
        if (!strcmp(v->kv[i].key, key)) {
            if (!value || !*value) {
                memmove(&v->kv[i], &v->kv[i + 1], sizeof v->kv[0] * (size_t) (v->n - i - 1));
                v->n--;
            } else {
                snprintf(v->kv[i].value, sizeof v->kv[i].value, "%s", value);
            }
            return;
        }
    if (!value || !*value || v->n == NET_MAX_KV)
        return;
    snprintf(v->kv[v->n].key, sizeof v->kv[0].key, "%s", key);
    snprintf(v->kv[v->n].value, sizeof v->kv[0].value, "%s", value);
    v->n++;
}

int net_vpn_read(const NetConn *c, NetVpnData *v)
{
    memset(v, 0, sizeof *v);
    if (netsx_mine(c->path))
        return 0;
    DBusMessage *s = call(c->path, NM ".Settings.Connection", "GetSettings", NULL, DBUS_TYPE_INVALID);
    DBusMessageIter it, groups, g, inner, e, var;
    if (!s)
        return 0;
    if (dbus_message_iter_init(s, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&it, &groups);
        for (; dbus_message_iter_get_arg_type(&groups) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&groups)) {
            const char *gname;
            dbus_message_iter_recurse(&groups, &g);
            dbus_message_iter_get_basic(&g, &gname);
            int vpn = !strcmp(gname, "vpn"), ip4 = !strcmp(gname, "ipv4");
            if (!vpn && !ip4)
                continue;
            dbus_message_iter_next(&g);
            dbus_message_iter_recurse(&g, &inner);
            for (; dbus_message_iter_get_arg_type(&inner) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&inner)) {
                const char *key;
                dbus_message_iter_recurse(&inner, &e);
                dbus_message_iter_get_basic(&e, &key);
                dbus_message_iter_next(&e);
                dbus_message_iter_recurse(&e, &var);
                if (ip4 && !strcmp(key, "never-default") && dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_BOOLEAN) {
                    dbus_bool_t b;
                    dbus_message_iter_get_basic(&var, &b);
                    v->own_only = b;
                } else if (vpn && !strcmp(key, "data") && dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_ARRAY) {
                    DBusMessageIter d, de;      /* a{ss} */
                    dbus_message_iter_recurse(&var, &d);
                    for (; dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&d)) {
                        const char *k, *val;
                        dbus_message_iter_recurse(&d, &de);
                        dbus_message_iter_get_basic(&de, &k);
                        dbus_message_iter_next(&de);
                        dbus_message_iter_get_basic(&de, &val);
                        net_kv_set(v, k, val);
                    }
                }
            }
        }
    }
    dbus_message_unref(s);
    return 1;
}

int net_vpn_save(const NetConn *c, const NetVpnData *v, char *msg, int len)
{
    if (netsx_mine(c->path))
        return snprintf(msg, (size_t) len, "%s", _("Not with slynx-net yet.")), 0;
    /* nmcli's form: "key1 = value1, key2 = value2"; a comma or backslash in a value escaped */
    static char data[NET_MAX_KV * (sizeof(NetKV) + sizeof v->kv[0].value + 8)];   /* every character escaped */
    size_t at = 0;
    for (int i = 0; i < v->n && at < sizeof data - 8; i++) {
        at += (size_t) snprintf(data + at, sizeof data - at, "%s%s = ", i ? ", " : "", v->kv[i].key);
        if (at >= sizeof data)
            at = sizeof data - 1;
        for (const char *p = v->kv[i].value; *p && at < sizeof data - 4; p++) {
            if (*p == ',' || *p == '\\')
                data[at++] = '\\';
            data[at++] = *p;
        }
        data[at] = 0;
    }
    char uuid[64];
    snprintf(uuid, sizeof uuid, "%s", c->uuid);
    char *argv[] = { "nmcli", "connection", "modify", uuid, "vpn.data", data,
                     "ipv4.never-default", v->own_only ? "yes" : "no", NULL };
    if (!nmcli(argv, msg, len, _("Saved."), _("nmcli couldn't save it.")))
        return 0;
    snprintf(msg, (size_t) len, "%s", c->state == 2 ? _("Saved: it takes effect when it connects again.")
                                                    : _("Saved."));
    return 1;
}
