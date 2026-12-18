/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Bluetooth: BlueZ (bluetoothd) on the system bus, spoken to directly. No blueman, no GNOME.
 *
 *   reading   ObjectManager.GetManagedObjects: the adapter (Adapter1: Powered, Discovering), the
 *             devices (Device1: Address, Alias, Icon, Paired, Connected, Trusted, RSSI) and their
 *             battery (Battery1: Percentage)
 *   live      the bus is watched in the app's own loop; InterfacesAdded / Removed and
 *             PropertiesChanged from org.bluez tell the page to read again, and bluetoothd starting or
 *             stopping (NameOwnerChanged)
 *   acting    Powered (Properties.Set), StartDiscovery / StopDiscovery, Device1.Connect /
 *             Disconnect / Pair, Trusted, Adapter1.RemoveDevice: all asynchronous, the answer comes
 *             back through the loop
 *   pairing   slynxsys only: an agent of our own (org.bluez.Agent1, "KeyboardDisplay"), the default:
 *             BlueZ asks it "does this code match", "the PIN?", "may it connect?"; the page shows a
 *             window and answers (bt_answer). BlueZ allows only who its policy allows (the console
 *             user, the netdev or bluetooth group): no root here. */
#define _GNU_SOURCE
#include "bt.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AGENT_PATH "/org/slynx/btagent"

static DBusConnection *C;
static void (*CHANGED)(void);
static BtAsk ASK;
static DBusMessage *PENDING;        /* the agent's question waiting for bt_answer */
static int PENDING_KIND;

/* ---- the bus in the app's loop ---- */
static char ADAPTER[64];

static DBusHandlerResult on_signal(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_SIGNAL && CHANGED) {
        const char *i = dbus_message_get_interface(m);
        if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged")) {
            ADAPTER[0] = 0;             /* bluetoothd started or stopped: its adapter read anew */
            CHANGED();
        } else if (i && (!strcmp(i, "org.freedesktop.DBus.ObjectManager") || !strcmp(i, "org.freedesktop.DBus.Properties"))) {
            CHANGED();
        }
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* ---- the agent ---- */
static void reply_error(DBusMessage *m, const char *name, const char *text)
{
    DBusMessage *r = dbus_message_new_error(m, name, text);
    dbus_connection_send(C, r, NULL);
    dbus_message_unref(r);
}

static void ask(int kind, DBusMessage *m, const char *device, const char *code)
{
    if (PENDING) {                  /* one at a time: the older one is refused */
        reply_error(PENDING, "org.bluez.Error.Canceled", "Another request came");
        dbus_message_unref(PENDING);
    }
    PENDING = dbus_message_ref(m);
    PENDING_KIND = kind;
    if (ASK)
        ASK(kind, device, code);
}

static DBusHandlerResult agent(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    const char *mem = dbus_message_get_member(m), *dev = "";
    char code[16] = "";
    if (!mem || dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    DBusMessageIter it;
    if (dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_OBJECT_PATH)
        dbus_message_iter_get_basic(&it, &dev);
    if (!strcmp(mem, "RequestConfirmation") || !strcmp(mem, "DisplayPasskey")) {
        dbus_uint32_t pk = 0;
        if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_UINT32)
            dbus_message_iter_get_basic(&it, &pk);
        snprintf(code, sizeof code, "%06u", pk);
    } else if (!strcmp(mem, "DisplayPinCode")) {
        const char *pin = "";
        if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
            dbus_message_iter_get_basic(&it, &pin);
        snprintf(code, sizeof code, "%.15s", pin);
    }
    if (!strcmp(mem, "RequestConfirmation"))
        ask(BT_ASK_CONFIRM, m, dev, code);
    else if (!strcmp(mem, "RequestPinCode"))
        ask(BT_ASK_PIN, m, dev, "");
    else if (!strcmp(mem, "RequestPasskey"))
        ask(BT_ASK_PASSKEY, m, dev, "");
    else if (!strcmp(mem, "RequestAuthorization") || !strcmp(mem, "AuthorizeService"))
        ask(BT_ASK_AUTHORIZE, m, dev, "");
    else if (!strcmp(mem, "DisplayPasskey") || !strcmp(mem, "DisplayPinCode")) {
        if (ASK)
            ASK(!strcmp(mem, "DisplayPasskey") ? BT_SHOW_PASSKEY : BT_SHOW_PIN, dev, code);
        DBusMessage *r = dbus_message_new_method_return(m);
        dbus_connection_send(C, r, NULL);
        dbus_message_unref(r);
    } else if (!strcmp(mem, "Cancel") || !strcmp(mem, "Release")) {
        if (PENDING) {
            dbus_message_unref(PENDING);
            PENDING = NULL;
        }
        DBusMessage *r = dbus_message_new_method_return(m);
        dbus_connection_send(C, r, NULL);
        dbus_message_unref(r);
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    return DBUS_HANDLER_RESULT_HANDLED;
}

void bt_answer(int yes, const char *text)
{
    if (!PENDING)
        return;
    if (!yes) {
        reply_error(PENDING, "org.bluez.Error.Rejected", "Rejected");
    } else {
        DBusMessage *r = dbus_message_new_method_return(PENDING);
        if (PENDING_KIND == BT_ASK_PIN) {
            const char *pin = text ? text : "";
            dbus_message_append_args(r, DBUS_TYPE_STRING, &pin, DBUS_TYPE_INVALID);
        } else if (PENDING_KIND == BT_ASK_PASSKEY) {
            dbus_uint32_t pk = (dbus_uint32_t) strtoul(text ? text : "0", NULL, 10);
            dbus_message_append_args(r, DBUS_TYPE_UINT32, &pk, DBUS_TYPE_INVALID);
        }
        dbus_connection_send(C, r, NULL);
        dbus_message_unref(r);
    }
    dbus_message_unref(PENDING);
    PENDING = NULL;
    dbus_connection_flush(C);
}

void bt_on_ask(BtAsk a)
{
    ASK = a;
}

static void register_agent(void)
{
    static const DBusObjectPathVTable VT = { .message_function = agent };
    dbus_connection_register_object_path(C, AGENT_PATH, &VT, NULL);
    const char *path = AGENT_PATH, *cap = "KeyboardDisplay";
    DBusMessage *m = dbus_message_new_method_call("org.bluez", "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_STRING, &cap, DBUS_TYPE_INVALID);
    dbus_connection_send(C, m, NULL);
    dbus_message_unref(m);
    m = dbus_message_new_method_call("org.bluez", "/org/bluez", "org.bluez.AgentManager1", "RequestDefaultAgent");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
    dbus_connection_send(C, m, NULL);
    dbus_message_unref(m);
}

int bt_init(SxApp *app, void (*changed)(void), int agent)
{
    CHANGED = changed;
    if (C)
        return 1;
    C = dbus_bus_get_private(DBUS_BUS_SYSTEM, NULL);
    if (!C)
        return 0;
    dbus_connection_set_exit_on_disconnect(C, FALSE);
    if (changed) {                  /* nobody to tell: nothing heard, nothing to wake up for */
        dbus_bus_add_match(C, "type='signal',sender='org.bluez'", NULL);
        dbus_bus_add_match(C, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='org.bluez'", NULL);
        dbus_connection_add_filter(C, on_signal, NULL, NULL);
    }
    if (agent)
        register_agent();
    dbus_connection_flush(C);
    sx_dbus_watch(app, C, NULL);
    return 1;
}

/* ---- reading ---- */
static void read_props(DBusMessageIter *props, const char *iface, BtAdapter *a, BtDev *d)
{
    DBusMessageIter pi;
    dbus_message_iter_recurse(props, &pi);
    while (dbus_message_iter_get_arg_type(&pi) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter e, v;
        const char *key;
        dbus_message_iter_recurse(&pi, &e);
        dbus_message_iter_get_basic(&e, &key);
        dbus_message_iter_next(&e);
        dbus_message_iter_recurse(&e, &v);
        int t = dbus_message_iter_get_arg_type(&v);
        if (t == DBUS_TYPE_BOOLEAN) {
            dbus_bool_t b;
            dbus_message_iter_get_basic(&v, &b);
            if (a && !strcmp(key, "Powered"))
                a->powered = b;
            else if (a && !strcmp(key, "Discovering"))
                a->discovering = b;
            else if (a && !strcmp(key, "Discoverable"))
                a->visible = b;
            else if (d && !strcmp(key, "Paired"))
                d->paired = b;
            else if (d && !strcmp(key, "Connected"))
                d->connected = b;
            else if (d && !strcmp(key, "Trusted"))
                d->trusted = b;
            else if (d && !strcmp(key, "Blocked"))
                d->blocked = b;
        } else if (t == DBUS_TYPE_STRING && d) {
            const char *s;
            dbus_message_iter_get_basic(&v, &s);
            if (!strcmp(key, "Address"))
                snprintf(d->addr, sizeof d->addr, "%s", s);
            else if (!strcmp(key, "Alias"))
                snprintf(d->name, sizeof d->name, "%s", s);
            else if (!strcmp(key, "Icon"))
                snprintf(d->icon, sizeof d->icon, "%s", s);
        } else if (t == DBUS_TYPE_INT16 && d && !strcmp(key, "RSSI")) {
            dbus_int16_t r;
            dbus_message_iter_get_basic(&v, &r);
            d->rssi = r;
        } else if (t == DBUS_TYPE_BYTE && d && !strcmp(iface, "org.bluez.Battery1") && !strcmp(key, "Percentage")) {
            unsigned char p;
            dbus_message_iter_get_basic(&v, &p);
            d->battery = p;
        }
        dbus_message_iter_next(&pi);
    }
}

static int by_kind(const void *x, const void *y)
{
    const BtDev *a = x, *b = y;
    if (a->paired != b->paired)
        return b->paired - a->paired;
    if (a->connected != b->connected)
        return b->connected - a->connected;
    return strcasecmp(a->name, b->name);
}

/* GetManagedObjects' answer: the first adapter, the devices */
static int parse(DBusMessage *r, BtAdapter *a, BtDev *out, int max)
{
    memset(a, 0, sizeof *a);
    if (!r || dbus_message_get_type(r) != DBUS_MESSAGE_TYPE_METHOD_RETURN)
        return 0;
    int n = 0;
    DBusMessageIter it, objs;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&it, &objs);
        while (dbus_message_iter_get_arg_type(&objs) == DBUS_TYPE_DICT_ENTRY) {
            DBusMessageIter oe, ifaces;
            const char *path;
            dbus_message_iter_recurse(&objs, &oe);
            dbus_message_iter_get_basic(&oe, &path);
            dbus_message_iter_next(&oe);
            dbus_message_iter_recurse(&oe, &ifaces);
            BtDev d;
            memset(&d, 0, sizeof d);
            d.battery = -1;
            int is_dev = 0, is_ad = 0;
            BtAdapter ad;
            memset(&ad, 0, sizeof ad);
            while (dbus_message_iter_get_arg_type(&ifaces) == DBUS_TYPE_DICT_ENTRY) {
                DBusMessageIter ie;
                const char *iface;
                dbus_message_iter_recurse(&ifaces, &ie);
                dbus_message_iter_get_basic(&ie, &iface);
                dbus_message_iter_next(&ie);
                if (!strcmp(iface, "org.bluez.Adapter1")) {
                    is_ad = 1;
                    read_props(&ie, iface, &ad, NULL);
                } else if (!strcmp(iface, "org.bluez.Device1") || !strcmp(iface, "org.bluez.Battery1")) {
                    is_dev |= !strcmp(iface, "org.bluez.Device1");
                    read_props(&ie, iface, NULL, &d);
                }
                dbus_message_iter_next(&ifaces);
            }
            if (is_ad && !a->present) {
                *a = ad;
                a->present = 1;
                snprintf(a->path, sizeof a->path, "%s", path);
            }
            if (is_dev && n < max) {
                snprintf(d.path, sizeof d.path, "%s", path);
                if (!*d.name)
                    snprintf(d.name, sizeof d.name, "%s", d.addr);
                out[n++] = d;
            }
            dbus_message_iter_next(&objs);
        }
    }
    qsort(out, (size_t) n, sizeof *out, by_kind);
    return n;
}

static DBusMessage *objects_call(void)
{
    return dbus_message_new_method_call("org.bluez", "/", "org.freedesktop.DBus.ObjectManager", "GetManagedObjects");
}

int bt_read(BtAdapter *a, BtDev *out, int max)
{
    memset(a, 0, sizeof *a);
    if (!C)
        return 0;
    DBusMessage *m = objects_call();
    DBusMessage *r = dbus_connection_send_with_reply_and_block(C, m, 2000, NULL);
    dbus_message_unref(m);
    int n = parse(r, a, out, max);
    if (r)
        dbus_message_unref(r);
    return n;
}

static void objects_came(DBusPendingCall *pc, void *data)
{
    BtGot got = (BtGot) data;
    DBusMessage *r = dbus_pending_call_steal_reply(pc);
    BtAdapter a;
    static BtDev dev[BT_MAX];
    int n = parse(r, &a, dev, BT_MAX);
    if (r)
        dbus_message_unref(r);
    dbus_pending_call_unref(pc);
    if (a.present)
        snprintf(ADAPTER, sizeof ADAPTER, "%s", a.path);
    got(&a, dev, n);
}

void bt_read_async(BtGot got)
{
    DBusPendingCall *pc = NULL;
    DBusMessage *m = C ? objects_call() : NULL;
    if (!m || !dbus_connection_send_with_reply(C, m, &pc, 5000) || !pc) {
        if (m)
            dbus_message_unref(m);
        BtAdapter none;
        memset(&none, 0, sizeof none);
        got(&none, NULL, 0);
        return;
    }
    dbus_message_unref(m);
    dbus_pending_call_set_notify(pc, objects_came, (void *) got, NULL);
    dbus_connection_flush(C);
}

/* ---- acting ---- */
static void answered(DBusPendingCall *pc, void *data)
{
    BtDone done = (BtDone) data;
    DBusMessage *r = dbus_pending_call_steal_reply(pc);
    int ok = r && dbus_message_get_type(r) != DBUS_MESSAGE_TYPE_ERROR;
    const char *why = "";
    if (r && !ok)
        dbus_message_get_args(r, NULL, DBUS_TYPE_STRING, &why, DBUS_TYPE_INVALID);
    if (done)
        done(ok, why ? why : "");
    if (r)
        dbus_message_unref(r);
    dbus_pending_call_unref(pc);
}

static void call(DBusMessage *m, int timeout_ms, BtDone done)
{
    DBusPendingCall *pc = NULL;
    if (!C || !dbus_connection_send_with_reply(C, m, &pc, timeout_ms) || !pc) {
        if (done)
            done(0, _("Bluetooth isn't there (bluetoothd not running?)"));
        dbus_message_unref(m);
        return;
    }
    dbus_pending_call_set_notify(pc, answered, (void *) done, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(C);
}

static const char *adapter(void)
{
    BtAdapter a;
    static BtDev tmp[BT_MAX];
    if (!*ADAPTER) {
        bt_read(&a, tmp, BT_MAX);
        snprintf(ADAPTER, sizeof ADAPTER, "%s", a.present ? a.path : "/org/bluez/hci0");
    }
    return ADAPTER;
}

static void set_bool(const char *path, const char *iface, const char *prop, int on, BtDone done)
{
    DBusMessage *m = dbus_message_new_method_call("org.bluez", path, "org.freedesktop.DBus.Properties", "Set");
    DBusMessageIter it, v;
    dbus_bool_t b = on ? TRUE : FALSE;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &iface);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &prop);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "b", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_BOOLEAN, &b);
    dbus_message_iter_close_container(&it, &v);
    call(m, 5000, done);
}

void bt_power(int on, BtDone done)
{
    set_bool(adapter(), "org.bluez.Adapter1", "Powered", on, done);
}

void bt_scan(int on, BtDone done)
{
    call(dbus_message_new_method_call("org.bluez", adapter(), "org.bluez.Adapter1", on ? "StartDiscovery" : "StopDiscovery"),
         5000, done);
}

static void device_call(const char *path, const char *method, int timeout, BtDone done)
{
    call(dbus_message_new_method_call("org.bluez", path, "org.bluez.Device1", method), timeout, done);
}

void bt_connect(const char *path, BtDone done)
{
    device_call(path, "Connect", 30000, done);
}

void bt_disconnect(const char *path, BtDone done)
{
    device_call(path, "Disconnect", 15000, done);
}

void bt_pair(const char *path, BtDone done)
{
    device_call(path, "Pair", 60000, done);     /* a person may have to confirm a code */
}

void bt_trust(const char *path, int on, BtDone done)
{
    set_bool(path, "org.bluez.Device1", "Trusted", on, done);
}

void bt_block(const char *path, int on, BtDone done)
{
    set_bool(path, "org.bluez.Device1", "Blocked", on, done);
}

static void set_u32(const char *prop, unsigned v)
{
    DBusMessage *m = dbus_message_new_method_call("org.bluez", adapter(), "org.freedesktop.DBus.Properties", "Set");
    DBusMessageIter it, var;
    const char *iface = "org.bluez.Adapter1";
    dbus_uint32_t u = v;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &iface);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &prop);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "u", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_UINT32, &u);
    dbus_message_iter_close_container(&it, &var);
    call(m, 5000, NULL);
}

void bt_visible(int on, BtDone done)
{
    /* the time limits first, so "on" never means "forever" (BlueZ switches it off by itself) */
    set_u32("DiscoverableTimeout", 180);
    set_u32("PairableTimeout", 180);
    set_bool(adapter(), "org.bluez.Adapter1", "Pairable", on, NULL);
    set_bool(adapter(), "org.bluez.Adapter1", "Discoverable", on, done);
}

void bt_forget(const char *path, BtDone done)
{
    DBusMessage *m = dbus_message_new_method_call("org.bluez", adapter(), "org.bluez.Adapter1", "RemoveDevice");
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
    call(m, 10000, done);
}
