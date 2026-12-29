/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* NetworkManager's secret agent: the passwords it needs (a VPN key, a Wi-Fi password) come from
 * slynx-keyring, or are asked for once in a slynx window.
 *
 * NetworkManager keeps a connection's settings; a secret marked "agent-owned" (flags 1) or "not
 * saved" (flags 2) it asks a secret agent for, over the system bus: this is ours (in XFCE it's
 * nm-applet, which kept them in gnome-keyring). We register with its AgentManager as
 * "org.slynx.keyring" and answer org.freedesktop.NetworkManager.SecretAgent:
 *
 *   GetSecrets(connection, path, setting, hints, flags)   the secrets of one setting ("vpn",
 *                       "802-11-wireless-security"): from the keyring, else asked for (if
 *                       NetworkManager allows asking), then kept unless they're "not saved"
 *   SaveSecrets         NetworkManager hands secrets to keep (an edited connection)
 *   DeleteSecrets       the connection is gone: so are its secrets
 *   CancelGetSecrets    it doesn't need them any more: the window closes
 *
 * Kept as libsecret does, so they'd be found by anyone else too: attributes connection-uuid,
 * setting-name, setting-key (schema org.freedesktop.NetworkManager.Connection). Only
 * NetworkManager may call us: a call from anyone but root is refused. */
#include "slynx.h"
#include "service.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define AGENT_PATH "/org/freedesktop/NetworkManager/SecretAgent"
#define I_AGENT "org.freedesktop.NetworkManager.SecretAgent"
#define NM "org.freedesktop.NetworkManager"
#define SCHEMA "org.freedesktop.NetworkManager.Connection"
#define FLAG_INTERACT 0x1
#define FLAG_NEW 0x2
#define MAX_KEYS 4

static DBusConnection *SYS;
static SxApp *A;

/* ---- reading the connection (a{sa{sv}}): the few things we need ---- */
typedef struct {
    char uuid[64], id[128], type[64];       /* connection.* */
    char service[128];                      /* vpn.service-type */
    char vpn_data[32][2][128];              /* vpn.data a{ss} */
    int n_vpn;
    char key_mgmt[32];                      /* 802-11-wireless-security.key-mgmt */
} Conn;

/* an entry of a{ss}; 0 another type */
static int two_strings(DBusMessageIter *e, const char **k, const char **v)
{
    if (dbus_message_iter_get_arg_type(e) != DBUS_TYPE_STRING)
        return 0;
    dbus_message_iter_get_basic(e, k);
    dbus_message_iter_next(e);
    if (dbus_message_iter_get_arg_type(e) != DBUS_TYPE_STRING)
        return 0;
    dbus_message_iter_get_basic(e, v);
    return 1;
}

static void read_conn(DBusMessageIter *arr, Conn *c)
{
    memset(c, 0, sizeof *c);
    DBusMessageIter g, gi, s, si, v;
    if (dbus_message_iter_get_arg_type(arr) != DBUS_TYPE_ARRAY)
        return;
    dbus_message_iter_recurse(arr, &g);
    while (dbus_message_iter_get_arg_type(&g) == DBUS_TYPE_DICT_ENTRY) {
        const char *setting;
        dbus_message_iter_recurse(&g, &gi);
        dbus_message_iter_get_basic(&gi, &setting);
        dbus_message_iter_next(&gi);
        dbus_message_iter_recurse(&gi, &s);
        while (dbus_message_iter_get_arg_type(&s) == DBUS_TYPE_DICT_ENTRY) {
            const char *key;
            dbus_message_iter_recurse(&s, &si);
            dbus_message_iter_get_basic(&si, &key);
            dbus_message_iter_next(&si);
            dbus_message_iter_recurse(&si, &v);
            int t = dbus_message_iter_get_arg_type(&v);
            const char *str = NULL;
            if (t == DBUS_TYPE_STRING)
                dbus_message_iter_get_basic(&v, &str);
            if (!strcmp(setting, "connection") && str) {
                if (!strcmp(key, "uuid"))
                    snprintf(c->uuid, sizeof c->uuid, "%s", str);
                else if (!strcmp(key, "id"))
                    snprintf(c->id, sizeof c->id, "%s", str);
                else if (!strcmp(key, "type"))
                    snprintf(c->type, sizeof c->type, "%s", str);
            } else if (!strcmp(setting, "vpn") && !strcmp(key, "service-type") && str) {
                snprintf(c->service, sizeof c->service, "%s", str);
            } else if (!strcmp(setting, "vpn") && !strcmp(key, "data") && t == DBUS_TYPE_ARRAY) {
                DBusMessageIter d, de;
                dbus_message_iter_recurse(&v, &d);
                while (c->n_vpn < 32 && dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY) {
                    const char *k, *val;
                    dbus_message_iter_recurse(&d, &de);
                    if (!two_strings(&de, &k, &val))
                        break;
                    snprintf(c->vpn_data[c->n_vpn][0], 128, "%s", k);
                    snprintf(c->vpn_data[c->n_vpn][1], 128, "%s", val);
                    c->n_vpn++;
                    dbus_message_iter_next(&d);
                }
            } else if (!strcmp(setting, "802-11-wireless-security") && !strcmp(key, "key-mgmt") && str) {
                snprintf(c->key_mgmt, sizeof c->key_mgmt, "%s", str);
            }
            dbus_message_iter_next(&s);
        }
        dbus_message_iter_next(&g);
    }
}

static const char *vpn_data(const Conn *c, const char *key)
{
    for (int i = 0; i < c->n_vpn; i++)
        if (!strcmp(c->vpn_data[i][0], key))
            return c->vpn_data[i][1];
    return NULL;
}

/* which secrets this setting needs, with words for people; flags: 1 kept by us, 2 asked each time */
typedef struct {
    char key[64], words[64];
    int flags;
} Need;

static int needs(const Conn *c, const char *setting, Need *out)
{
    int n = 0;
    if (!strcmp(setting, "vpn")) {
        const char *ct = vpn_data(c, "connection-type");
        struct { const char *key, *flags, *words; } K[] = {
            { "password", "password-flags", _("Password") },
            { "cert-pass", "cert-pass-flags", _("Password of the certificate's key") },
            { "http-proxy-password", "http-proxy-password-flags", _("Proxy password") },
        };
        for (int i = 0; i < 3 && n < MAX_KEYS; i++) {
            const char *f = vpn_data(c, K[i].flags);
            int flags = f ? atoi(f) : 0;
            int wanted = i == 0 ? ct && (!strcmp(ct, "password") || !strcmp(ct, "password-tls"))
                       : i == 1 ? ct && (!strcmp(ct, "tls") || !strcmp(ct, "password-tls")) && f
                       : f != NULL;
            if (wanted && (flags & 3) && !(flags & 4)) {    /* 4: not required at all */
                snprintf(out[n].key, sizeof out[n].key, "%s", K[i].key);
                snprintf(out[n].words, sizeof out[n].words, "%s", K[i].words);
                out[n++].flags = flags;
            }
        }
    } else if (!strcmp(setting, "802-11-wireless-security")) {
        const char *key = !strcmp(c->key_mgmt, "none") ? "wep-key0" : "psk";
        snprintf(out[0].key, sizeof out[0].key, "%s", key);
        snprintf(out[0].words, sizeof out[0].words, _("Wi-Fi password"));
        out[0].flags = 1;
        n = 1;
    }
    return n;
}

/* ---- the keyring ---- */
static const char *kept(const Conn *c, const char *setting, const char *key)
{
    const char *pairs[] = { "connection-uuid", c->uuid, "setting-name", setting, "setting-key", key };
    const KrItem *it = kr_find(pairs, 3);
    return it && it->secret ? (const char *) it->secret : NULL;
}

static void keep(const Conn *c, const char *setting, const char *key, const char *value)
{
    const char *pairs[] = { "connection-uuid", c->uuid, "setting-name", setting, "setting-key", key,
                            "xdg:schema", SCHEMA };
    char label[300];
    snprintf(label, sizeof label, "Network secret for %s/%s/%s", c->id, setting, key);
    kr_keep(label, pairs, 4, value);
}

/* ---- answering ---- */
static void add_sv(DBusMessageIter *dict, const char *key, const char *value)
{
    DBusMessageIter e, v;
    dbus_message_iter_open_container(dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &key);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "s", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &value);
    dbus_message_iter_close_container(&e, &v);
    dbus_message_iter_close_container(dict, &e);
}

/* {setting: {key: value}}; a VPN's go as {"vpn": {"secrets": {key: value}}} */
static DBusMessage *secrets_reply(DBusMessage *m, const char *setting, Need *need, const char *const *values, int n)
{
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o, outer, e, inner;
    dbus_message_iter_init_append(r, &o);
    dbus_message_iter_open_container(&o, DBUS_TYPE_ARRAY, "{sa{sv}}", &outer);
    dbus_message_iter_open_container(&outer, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &setting);
    dbus_message_iter_open_container(&e, DBUS_TYPE_ARRAY, "{sv}", &inner);
    if (!strcmp(setting, "vpn")) {
        DBusMessageIter se, sv, d, de;
        const char *k = "secrets";
        dbus_message_iter_open_container(&inner, DBUS_TYPE_DICT_ENTRY, NULL, &se);
        dbus_message_iter_append_basic(&se, DBUS_TYPE_STRING, &k);
        dbus_message_iter_open_container(&se, DBUS_TYPE_VARIANT, "a{ss}", &sv);
        dbus_message_iter_open_container(&sv, DBUS_TYPE_ARRAY, "{ss}", &d);
        for (int i = 0; i < n; i++) {
            const char *key = need[i].key;
            dbus_message_iter_open_container(&d, DBUS_TYPE_DICT_ENTRY, NULL, &de);
            dbus_message_iter_append_basic(&de, DBUS_TYPE_STRING, &key);
            dbus_message_iter_append_basic(&de, DBUS_TYPE_STRING, &values[i]);
            dbus_message_iter_close_container(&d, &de);
        }
        dbus_message_iter_close_container(&sv, &d);
        dbus_message_iter_close_container(&se, &sv);
        dbus_message_iter_close_container(&inner, &se);
    } else {
        for (int i = 0; i < n; i++)
            add_sv(&inner, need[i].key, values[i]);
    }
    dbus_message_iter_close_container(&e, &inner);
    dbus_message_iter_close_container(&outer, &e);
    dbus_message_iter_close_container(&o, &outer);
    return r;
}

/* ---- the window that asks ---- */
static struct {
    SxWindow *win;
    SxWidget *text, *field[MAX_KEYS], *label[MAX_KEYS], *remember, *cancel, *go;
    DBusMessage *msg;                       /* NetworkManager's question, answered when it closes */
    Conn conn;
    char setting[64], path[256];
    Need need[MAX_KEYS];
    int n, answered;
} W;

static void send_and_drop(DBusMessage *r)
{
    dbus_connection_send(SYS, r, NULL);
    dbus_message_unref(r);
    dbus_connection_flush(SYS);
}

static void ask_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    if (W.msg && !W.answered)               /* closed without an answer: the user said no */
        send_and_drop(dbus_message_new_error(W.msg, I_AGENT ".UserCanceled", "closed"));
    if (W.msg)
        dbus_message_unref(W.msg);
    memset(&W, 0, sizeof W);
}

static void ask_layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sx_pt(A, 13.5), ch = sx_control_height(A), gap = sx_pt(A, 7.5), bw, bh, y = pad;
    int th = sx_para_height(W.text, w->w - 2 * pad);
    sx_widget_place(W.text, pad, y, w->w - 2 * pad, th);
    y += th + gap;
    for (int i = 0; i < W.n; i++) {
        sx_widget_place(W.label[i], pad, y, w->w - 2 * pad, sx_font_height(A->font_small) + sx_pt(A, 1.5));
        y += sx_font_height(A->font_small) + sx_pt(A, 3);
        sx_widget_place(W.field[i], pad, y, w->w - 2 * pad, ch);
        y += ch + gap;
    }
    sx_widget_size(W.remember, &bw, &bh);
    sx_widget_place(W.remember, pad, y, w->w - 2 * pad, ch);
    int by = w->h - pad - ch, gw, cw;
    sx_widget_size(W.go, &gw, &bh);
    sx_widget_size(W.cancel, &cw, &bh);
    sx_widget_place(W.go, w->w - pad - gw, by, gw, ch);
    sx_widget_place(W.cancel, w->w - pad - gw - gap - cw, by, cw, ch);
}

static void on_go(SxWidget *wd, void *data)
{
    (void) wd; (void) data;
    const char *values[MAX_KEYS];
    for (int i = 0; i < W.n; i++) {
        values[i] = sx_entry_get(W.field[i]);
        if (!*values[i]) {
            sx_window_focus(W.win, W.field[i]);
            return;
        }
    }
    int remember = sx_check_get(W.remember);
    for (int i = 0; i < W.n; i++)
        if (remember && !(W.need[i].flags & 2))     /* "not saved" ones never are */
            keep(&W.conn, W.setting, W.need[i].key, values[i]);
    send_and_drop(secrets_reply(W.msg, W.setting, W.need, values, W.n));
    W.answered = 1;
    for (int i = 0; i < W.n; i++)
        sx_entry_set(W.field[i], "");               /* they don't stay in the fields */
    sx_window_close(W.win);
}

static void on_cancel(SxWidget *wd, void *data)
{
    (void) wd; (void) data;
    sx_window_close(W.win);
}

static void ask(DBusMessage *m, const Conn *c, const char *setting, const char *path, Need *need, int n)
{
    if (W.win) {                            /* one question at a time: the newer one waits for nothing */
        send_and_drop(dbus_message_new_error(m, I_AGENT ".Failed", "already asking"));
        return;
    }
    W.msg = dbus_message_ref(m);
    W.conn = *c;
    snprintf(W.setting, sizeof W.setting, "%s", setting);
    snprintf(W.path, sizeof W.path, "%s", path);
    memcpy(W.need, need, sizeof W.need);
    W.n = n;
    double h = 112.5 + n * 52.5;
    W.win = sx_window_new(A, _("Network password"), 330, h, 285, h, NULL, NULL, NULL);
    char text[400];
    snprintf(text, sizeof text, ngettext("\"%s\" needs a password to connect.", "\"%s\" needs its passwords to connect.",
                                         (unsigned long) n), *c->id ? c->id : _("A connection"));
    W.text = sx_para_new(W.win, text, SX_LABEL_NORMAL);
    for (int i = 0; i < n; i++) {
        W.label[i] = sx_label_new(W.win, need[i].words, SX_LABEL_DIM);
        W.field[i] = sx_entry_new(W.win, "", "");
        sx_entry_secret(W.field[i], 1);
        sx_widget_on_change(W.field[i], on_go, NULL);
    }
    int always_ask = 1;
    for (int i = 0; i < n; i++)
        always_ask &= (need[i].flags & 2) != 0;
    W.remember = sx_check_new(W.win, always_ask ? _("Asked each time (set so for this connection)")
                                                : _("Remember it in slynx-keyring"), !always_ask);
    sx_widget_disable(W.remember, always_ask);
    W.cancel = sx_button_new(W.win, _("Cancel"), SX_BUTTON_NORMAL);
    W.go = sx_button_new(W.win, _("Connect"), SX_BUTTON_ACCENT);
    sx_widget_on_change(W.cancel, on_cancel, NULL);
    sx_widget_on_change(W.go, on_go, NULL);
    W.win->on_destroy = ask_gone;
    W.win->layout = ask_layout;
    sx_window_relayout(W.win);
    sx_window_focus(W.win, W.field[0]);
}

/* ---- the agent's methods ---- */
static DBusMessage *get_secrets(DBusMessage *m)
{
    DBusMessageIter it;
    Conn c;
    const char *path = "/", *setting = "";
    dbus_uint32_t flags = 0;
    if (!dbus_message_iter_init(m, &it))
        return dbus_message_new_error(m, I_AGENT ".InvalidConnection", "no connection");
    read_conn(&it, &c);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &path);
    dbus_message_iter_next(&it);
    dbus_message_iter_get_basic(&it, &setting);
    dbus_message_iter_next(&it);                    /* the hints */
    dbus_message_iter_next(&it);
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_UINT32)
        dbus_message_iter_get_basic(&it, &flags);
    Need need[MAX_KEYS];
    int n = needs(&c, setting, need);
    if (!n)
        return dbus_message_new_error(m, I_AGENT ".NoSecrets", "nothing this agent knows to give");
    const char *values[MAX_KEYS];
    int all = kr_is_open() && !(flags & FLAG_NEW);
    for (int i = 0; i < n && all; i++) {
        values[i] = (need[i].flags & 2) ? NULL : kept(&c, setting, need[i].key);
        all = values[i] != NULL;
    }
    if (all)
        return secrets_reply(m, setting, need, values, n);
    if ((flags & FLAG_INTERACT) && A) {
        ask(m, &c, setting, path, need, n);
        return NULL;                                /* answered when the window closes */
    }
    return dbus_message_new_error(m, I_AGENT ".NoSecrets", "not kept, and asking isn't allowed");
}

/* secrets the connection carries (SaveSecrets): kept */
static void save_secrets(DBusMessage *m)
{
    DBusMessageIter it, g, gi, s, si, v;
    Conn c;
    if (!dbus_message_iter_init(m, &it) || !kr_is_open())
        return;
    read_conn(&it, &c);
    dbus_message_iter_recurse(&it, &g);
    while (dbus_message_iter_get_arg_type(&g) == DBUS_TYPE_DICT_ENTRY) {
        const char *setting;
        dbus_message_iter_recurse(&g, &gi);
        dbus_message_iter_get_basic(&gi, &setting);
        dbus_message_iter_next(&gi);
        dbus_message_iter_recurse(&gi, &s);
        while (dbus_message_iter_get_arg_type(&s) == DBUS_TYPE_DICT_ENTRY) {
            const char *key;
            dbus_message_iter_recurse(&s, &si);
            dbus_message_iter_get_basic(&si, &key);
            dbus_message_iter_next(&si);
            dbus_message_iter_recurse(&si, &v);
            if (!strcmp(setting, "vpn") && !strcmp(key, "secrets") && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_ARRAY) {
                DBusMessageIter d, de;
                dbus_message_iter_recurse(&v, &d);
                while (dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY) {
                    const char *k, *val;
                    dbus_message_iter_recurse(&d, &de);
                    if (!two_strings(&de, &k, &val))
                        break;
                    keep(&c, "vpn", k, val);
                    dbus_message_iter_next(&d);
                }
            } else if (!strcmp(setting, "802-11-wireless-security") &&
                       (!strcmp(key, "psk") || !strncmp(key, "wep-key", 7)) &&
                       dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING) {
                const char *val;
                dbus_message_iter_get_basic(&v, &val);
                keep(&c, setting, key, val);
            }
            dbus_message_iter_next(&s);
        }
        dbus_message_iter_next(&g);
    }
}

static DBusHandlerResult handle(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) data;
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    /* NetworkManager runs as root; nobody else may ask us for secrets */
    DBusError e;
    dbus_error_init(&e);
    unsigned long uid = dbus_bus_get_unix_user(bus, dbus_message_get_sender(m), &e);
    dbus_error_free(&e);
    DBusMessage *r = NULL;
    const char *member = dbus_message_get_member(m);
    if (uid != 0) {
        r = dbus_message_new_error(m, DBUS_ERROR_ACCESS_DENIED, "only NetworkManager may ask");
    } else if ((!strcmp(member, "GetSecrets") && !dbus_message_has_signature(m, "a{sa{sv}}osasu")) ||
               ((!strcmp(member, "SaveSecrets") || !strcmp(member, "DeleteSecrets")) &&
                !dbus_message_has_signature(m, "a{sa{sv}}o"))) {
        r = dbus_message_new_error(m, DBUS_ERROR_INVALID_ARGS, member);
    } else if (!strcmp(member, "GetSecrets")) {
        r = get_secrets(m);
    } else if (!strcmp(member, "SaveSecrets")) {
        save_secrets(m);
        r = dbus_message_new_method_return(m);
    } else if (!strcmp(member, "DeleteSecrets")) {
        DBusMessageIter it;
        Conn c;
        if (dbus_message_iter_init(m, &it)) {
            read_conn(&it, &c);
            const char *pairs[] = { "connection-uuid", c.uuid };
            if (*c.uuid)
                kr_forget(pairs, 1);
        }
        r = dbus_message_new_method_return(m);
    } else if (!strcmp(member, "CancelGetSecrets")) {
        if (W.win && W.msg) {               /* it doesn't need them any more: the error goes now */
            send_and_drop(dbus_message_new_error(W.msg, I_AGENT ".AgentCanceled", "canceled"));
            W.answered = 1;
            sx_window_close(W.win);
        }
        r = dbus_message_new_method_return(m);
    } else {
        r = dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_METHOD, member);
    }
    if (r)
        send_and_drop(r);
    return DBUS_HANDLER_RESULT_HANDLED;
}

static void do_register(void)
{
    DBusMessage *m = dbus_message_new_method_call(NM, "/org/freedesktop/NetworkManager/AgentManager",
                                                  NM ".AgentManager", "RegisterWithCapabilities");
    const char *id = "org.slynx.keyring";
    dbus_uint32_t caps = 0;
    dbus_message_append_args(m, DBUS_TYPE_STRING, &id, DBUS_TYPE_UINT32, &caps, DBUS_TYPE_INVALID);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 3000, &e);
    dbus_message_unref(m);
    if (r)
        dbus_message_unref(r);
    else {
        fprintf(stderr, "slynx-keyring: NetworkManager didn't take us as its agent: %s\n", e.message);
        dbus_error_free(&e);
    }
}

/* NetworkManager started again: register again. Only when the bus itself says so (the sender can't
 * be made up; the interface and name can, by anyone on the system bus) */
static DBusHandlerResult filter(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) bus; (void) data;
    const char *name, *old_owner, *new_owner, *from = dbus_message_get_sender(m);
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") && from &&
        !strcmp(from, "org.freedesktop.DBus") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner, DBUS_TYPE_STRING,
                              &new_owner, DBUS_TYPE_INVALID) &&
        !strcmp(name, NM) && *new_owner)
        do_register();
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* on the system bus, as NetworkManager's agent; 0: no system bus (then no agent) */
int nm_agent_start(SxApp *app)
{
    A = app;
    DBusError e;
    dbus_error_init(&e);
    SYS = dbus_bus_get_private(DBUS_BUS_SYSTEM, &e);
    if (!SYS) {
        dbus_error_free(&e);
        return 0;
    }
    dbus_connection_set_exit_on_disconnect(SYS, FALSE);
    static const DBusObjectPathVTable vt = { .message_function = handle };
    dbus_connection_register_object_path(SYS, AGENT_PATH, &vt, NULL);
    dbus_bus_add_match(SYS, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',arg0='"
                            NM "'", NULL);
    dbus_connection_add_filter(SYS, filter, NULL, NULL);
    do_register();
    sx_dbus_watch(A, SYS, NULL);
    return 1;
}
