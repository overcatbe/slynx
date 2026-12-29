/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A notification (org.freedesktop.Notifications: slynxnote, or any other notification server).
 * Before, the same Notify call was written out four times (slynx-power, slynxbar, slynxshot,
 * AIcoveSX), each a little different:
 *
 *   sx_notify(app, icon, summary, body, timeout_ms)   sent and forgotten
 *   sx_notify_full(&n)                                 also: urgent (urgency critical), a click
 *                                                      (the "default" action, with a label) waited
 *                                                      for, another session bus (a background job's)
 *
 * Each one on a private connection of its own, closed again: no program depends on a shared one,
 * none ends when the bus goes (dbus_bus_get's exit-on-disconnect). */
#include "slynx.h"
#include <dbus/dbus.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static DBusConnection *connect_to(const char *bus)
{
    DBusError err;
    dbus_error_init(&err);
    DBusConnection *c;
    if (bus && *bus) {
        c = dbus_connection_open_private(bus, &err);
        if (c && !dbus_bus_register(c, &err)) {
            dbus_connection_close(c);
            dbus_connection_unref(c);
            c = NULL;
        }
    } else {
        c = dbus_bus_get_private(DBUS_BUS_SESSION, &err);
    }
    dbus_error_free(&err);
    if (c)
        dbus_connection_set_exit_on_disconnect(c, FALSE);
    return c;
}

static void done_with(DBusConnection *c)
{
    dbus_connection_close(c);
    dbus_connection_unref(c);
}

int sx_notify_full(const SxNotify *n)
{
    DBusConnection *c = connect_to(n->bus);
    if (!c)
        return 0;
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                                  "org.freedesktop.Notifications", "Notify");
    const char *app = n->app ? n->app : "slynx", *icon = n->icon ? n->icon : "";
    const char *summary = n->summary ? n->summary : "", *body = n->body ? n->body : "";
    dbus_uint32_t replaces = 0;
    dbus_int32_t timeout = n->timeout_ms;
    DBusMessageIter it, arr, d, e, v;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &app);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &replaces);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &icon);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &summary);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &body);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &arr);
    if (n->click) {                     /* a click on it: the "default" action */
        const char *k = "default", *label = n->click;
        dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &k);
        dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &label);
    }
    dbus_message_iter_close_container(&it, &arr);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &d);
    if (n->urgent) {
        const char *k = "urgency";
        unsigned char u = 2;            /* critical */
        dbus_message_iter_open_container(&d, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &k);
        dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "y", &v);
        dbus_message_iter_append_basic(&v, DBUS_TYPE_BYTE, &u);
        dbus_message_iter_close_container(&e, &v);
        dbus_message_iter_close_container(&d, &e);
    }
    dbus_message_iter_close_container(&it, &d);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &timeout);

    if (n->wait <= 0) {    /* sent and forgotten */
        dbus_message_set_no_reply(m, TRUE);
        dbus_connection_send(c, m, NULL);
        dbus_connection_flush(c);
        dbus_message_unref(m);
        done_with(c);
        return 1;
    }
    /* its number, then its click (or its end) waited for, at most n->wait seconds */
    DBusError err;
    dbus_error_init(&err);
    dbus_bus_add_match(c, "type='signal',interface='org.freedesktop.Notifications'", NULL);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, &err);
    dbus_message_unref(m);
    dbus_uint32_t id = 0;
    if (!r || !dbus_message_get_args(r, &err, DBUS_TYPE_UINT32, &id, DBUS_TYPE_INVALID))
        id = 0;
    if (r)
        dbus_message_unref(r);
    dbus_error_free(&err);
    int result = id ? 1 : 0;
    if (!n->click)                      /* only: did somebody show it */
        id = 0;
    time_t until = time(NULL) + n->wait;
    while (id && time(NULL) < until && dbus_connection_read_write(c, 1000)) {
        DBusMessage *s;
        while (id && (s = dbus_connection_pop_message(c))) {
            dbus_uint32_t sid = 0;
            const char *key = NULL;
            if (dbus_message_is_signal(s, "org.freedesktop.Notifications", "ActionInvoked") &&
                dbus_message_get_args(s, NULL, DBUS_TYPE_UINT32, &sid, DBUS_TYPE_STRING, &key, DBUS_TYPE_INVALID) &&
                sid == id) {
                if (key && !strcmp(key, "default"))
                    result = 2;
                id = 0;
            } else if (dbus_message_is_signal(s, "org.freedesktop.Notifications", "NotificationClosed") &&
                       dbus_message_get_args(s, NULL, DBUS_TYPE_UINT32, &sid, DBUS_TYPE_INVALID) && sid == id) {
                id = 0;
            }
            dbus_message_unref(s);
        }
    }
    done_with(c);
    return result;
}

int sx_notify(const char *app, const char *icon, const char *summary, const char *body, int timeout_ms)
{
    SxNotify n = { .app = app, .icon = icon, .summary = summary, .body = body, .timeout_ms = timeout_ms };
    return sx_notify_full(&n);
}
