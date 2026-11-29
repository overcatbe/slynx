/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The tray's watcher: where programs put their tray icon (StatusNotifierItem).
 *
 * A program with a tray icon (Signal, Discord, Chromium, Steam, KDE's …) offers an object on the
 * session D-Bus with its icon, title and menu, and tells the watcher it is there. The watcher's
 * name is org.kde.StatusNotifierWatcher: the specification started at KDE and programs call that
 * name, but there is no KDE code here, just the protocol. We keep the list; slynxcontrol (the
 * "host") asks for it when it opens and draws the icons in its own way. The tray stays invisible
 * otherwise: slynx has no panel.
 *
 *   RegisterStatusNotifierItem(s)   a program: "here I am" (a bus name, or an object path on it)
 *   RegisterStatusNotifierHost(s)   a host: "I show them"
 *   RegisteredStatusNotifierItems   the list, as "busname/objectpath"
 *   IsStatusNotifierHostRegistered  true: we always show them (in slynxcontrol)
 *   ProtocolVersion                 0
 *   ItemRegistered / ItemUnregistered / HostRegistered: signals
 * A program that leaves the bus is taken off the list (NameOwnerChanged). */
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WATCHER "org.kde.StatusNotifierWatcher"
#define WPATH "/StatusNotifierWatcher"
#define MAX_ITEMS 32

static DBusConnection *BUS;
static char ITEMS[MAX_ITEMS][512];         /* "busname/path" */
static int N_ITEMS;

static void emit(const char *signal, const char *arg)
{
    DBusMessage *m = dbus_message_new_signal(WPATH, WATCHER, signal);
    if (arg)
        dbus_message_append_args(m, DBUS_TYPE_STRING, &arg, DBUS_TYPE_INVALID);
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
}

static void add_item(const char *sender, const char *what)
{
    char entry[512];
    /* "what" is a bus name (then the object is /StatusNotifierItem) or an object path (on the sender).
     * Anything else is no item: libdbus aborts the host on a bad name or path (security review:
     * RegisterStatusNotifierItem("x y") crashed slynxbar at every start until slynxnote restarted) */
    if (what[0] == '/' ? !dbus_validate_path(what, NULL) : !dbus_validate_bus_name(what, NULL))
        return;
    if (what[0] == '/')
        snprintf(entry, sizeof entry, "%s%s", sender, what);
    else
        snprintf(entry, sizeof entry, "%s/StatusNotifierItem", what);
    for (int i = 0; i < N_ITEMS; i++)
        if (!strcmp(ITEMS[i], entry))
            return;
    if (N_ITEMS == MAX_ITEMS)
        return;
    snprintf(ITEMS[N_ITEMS++], sizeof ITEMS[0], "%s", entry);
    emit("StatusNotifierItemRegistered", entry);
}

/* a program left the bus: its icons go */
static void owner_gone(const char *name)
{
    size_t n = strlen(name);
    for (int i = 0; i < N_ITEMS;) {
        if (!strncmp(ITEMS[i], name, n) && ITEMS[i][n] == '/') {
            char gone[512];
            snprintf(gone, sizeof gone, "%s", ITEMS[i]);
            memmove(&ITEMS[i], &ITEMS[i + 1], (size_t) (N_ITEMS - i - 1) * sizeof ITEMS[0]);
            N_ITEMS--;
            emit("StatusNotifierItemUnregistered", gone);
            continue;
        }
        i++;
    }
}

/* the properties, the D-Bus way (org.freedesktop.DBus.Properties) */
static void put_variant_property(DBusMessageIter *it, const char *name)
{
    DBusMessageIter var, arr;
    if (!strcmp(name, "RegisteredStatusNotifierItems")) {
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "as", &var);
        dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "s", &arr);
        for (int i = 0; i < N_ITEMS; i++) {
            const char *s = ITEMS[i];
            dbus_message_iter_append_basic(&arr, DBUS_TYPE_STRING, &s);
        }
        dbus_message_iter_close_container(&var, &arr);
        dbus_message_iter_close_container(it, &var);
    } else if (!strcmp(name, "IsStatusNotifierHostRegistered")) {
        dbus_bool_t yes = TRUE;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "b", &var);
        dbus_message_iter_append_basic(&var, DBUS_TYPE_BOOLEAN, &yes);
        dbus_message_iter_close_container(it, &var);
    } else {                        /* ProtocolVersion */
        dbus_int32_t v = 0;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "i", &var);
        dbus_message_iter_append_basic(&var, DBUS_TYPE_INT32, &v);
        dbus_message_iter_close_container(it, &var);
    }
}

static int known_property(const char *p)
{
    return !strcmp(p, "RegisteredStatusNotifierItems") || !strcmp(p, "IsStatusNotifierHostRegistered") ||
           !strcmp(p, "ProtocolVersion");
}

static DBusHandlerResult handle(DBusConnection *c, DBusMessage *msg, void *data)
{
    (void) data;
    if (dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *iface = dbus_message_get_interface(msg), *m = dbus_message_get_member(msg);
    DBusMessage *reply = NULL;
    if (iface && !strcmp(iface, "org.freedesktop.DBus.Properties")) {
        const char *in_iface = "", *prop = "";
        if (!strcmp(m, "Get")) {
            dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &in_iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
            if (!known_property(prop))
                reply = dbus_message_new_error(msg, DBUS_ERROR_UNKNOWN_PROPERTY, prop);
            else {
                reply = dbus_message_new_method_return(msg);
                DBusMessageIter it;
                dbus_message_iter_init_append(reply, &it);
                put_variant_property(&it, prop);
            }
        } else if (!strcmp(m, "GetAll")) {
            reply = dbus_message_new_method_return(msg);
            DBusMessageIter it, dict, entry;
            dbus_message_iter_init_append(reply, &it);
            dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
            static const char *props[] = { "RegisteredStatusNotifierItems", "IsStatusNotifierHostRegistered",
                                           "ProtocolVersion" };
            for (int i = 0; i < 3; i++) {
                dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &entry);
                dbus_message_iter_append_basic(&entry, DBUS_TYPE_STRING, &props[i]);
                put_variant_property(&entry, props[i]);
                dbus_message_iter_close_container(&dict, &entry);
            }
            dbus_message_iter_close_container(&it, &dict);
        } else {
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
        }
    } else if (!strcmp(m, "RegisterStatusNotifierItem")) {
        const char *what = "";
        dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &what, DBUS_TYPE_INVALID);
        add_item(dbus_message_get_sender(msg), what);
        reply = dbus_message_new_method_return(msg);
    } else if (!strcmp(m, "RegisterStatusNotifierHost")) {
        reply = dbus_message_new_method_return(msg);
        emit("StatusNotifierHostRegistered", NULL);
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
    dbus_connection_flush(c);
    return DBUS_HANDLER_RESULT_HANDLED;
}

/* NameOwnerChanged from the bus: a program went away. From the bus itself only: anyone can send a
 * signal with this name, only the sender can't be made up (a fake made an app's icon vanish) */
static DBusHandlerResult filter(DBusConnection *c, DBusMessage *msg, void *data)
{
    (void) c; (void) data;
    if (dbus_message_is_signal(msg, "org.freedesktop.DBus", "NameOwnerChanged") && dbus_message_get_sender(msg) && !strcmp(dbus_message_get_sender(msg), "org.freedesktop.DBus")) {
        const char *name, *old_owner, *new_owner;
        if (dbus_message_get_args(msg, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner, DBUS_TYPE_STRING,
                                  &new_owner, DBUS_TYPE_INVALID) && !*new_owner) {
            owner_gone(name);
            if (*old_owner && strcmp(old_owner, name))
                owner_gone(old_owner);
        }
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* on the bus slynxnote already has; 0: another watcher runs (then that one keeps the icons) */
int tray_start(DBusConnection *bus)
{
    BUS = bus;
    DBusError err;
    dbus_error_init(&err);
    int r = dbus_bus_request_name(bus, WATCHER, DBUS_NAME_FLAG_DO_NOT_QUEUE, &err);
    if (r != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER) {
        fprintf(stderr, "slynxnote: another tray watcher runs already\n");
        dbus_error_free(&err);
        return 0;
    }
    static const DBusObjectPathVTable vt = { .message_function = handle };
    dbus_connection_register_object_path(bus, WPATH, &vt, NULL);
    dbus_bus_add_match(bus, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged'", NULL);
    dbus_connection_add_filter(bus, filter, NULL, NULL);
    return 1;
}

/* icons this process offers itself (the XEmbed bridge, xembed.c): on our own bus name */
void tray_add_local(const char *path)
{
    add_item(dbus_bus_get_unique_name(BUS), path);
}

void tray_remove_local(const char *path)
{
    char entry[512];
    snprintf(entry, sizeof entry, "%s%s", dbus_bus_get_unique_name(BUS), path);
    for (int i = 0; i < N_ITEMS; i++)
        if (!strcmp(ITEMS[i], entry)) {
            memmove(&ITEMS[i], &ITEMS[i + 1], (size_t) (N_ITEMS - i - 1) * sizeof ITEMS[0]);
            N_ITEMS--;
            emit("StatusNotifierItemUnregistered", entry);
            return;
        }
}
