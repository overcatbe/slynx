/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* "Show in folder" for browsers and other programs (millerX's way): org.freedesktop.FileManager1 on
 * the session bus. `millerSX --dbus` (D-Bus starts it through its service file: yours, once you choose
 * millerSX for folders, lib/apps.c, or the slynx session's own, tools/slynx-session) owns
 * the name and, for each call, opens a millerSX window:
 *
 *   ShowFolders(uris)         each folder
 *   ShowItems(uris)           each item's folder, the item picked
 *   ShowItemProperties(uris)  the same (Alt+Return there shows them)
 *
 * No window of its own; after two quiet minutes it ends (D-Bus starts it again when asked). */
#define _GNU_SOURCE
#include "files.h"
#include <dbus/dbus.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static const char *const INTROSPECT =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">"
    "<node><interface name='org.freedesktop.FileManager1'>"
    "<method name='ShowFolders'><arg type='as' name='URIs' direction='in'/>"
    "<arg type='s' name='StartupId' direction='in'/></method>"
    "<method name='ShowItems'><arg type='as' name='URIs' direction='in'/>"
    "<arg type='s' name='StartupId' direction='in'/></method>"
    "<method name='ShowItemProperties'><arg type='as' name='URIs' direction='in'/>"
    "<arg type='s' name='StartupId' direction='in'/></method>"
    "</interface><interface name='org.freedesktop.DBus.Introspectable'>"
    "<method name='Introspect'><arg type='s' name='xml' direction='out'/></method></interface></node>";

static const char *SELF;
static time_t LAST;

static void open_window(const char *path)
{
    char *argv[] = { (char *) SELF, (char *) path, NULL };
    sx_spawn(argv, NULL);
}

static DBusHandlerResult on_message(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) data;
    const char *iface = dbus_message_get_interface(m), *member = dbus_message_get_member(m);
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL || !member)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    LAST = time(NULL);
    DBusMessage *reply = NULL;
    if (iface && !strcmp(iface, "org.freedesktop.DBus.Introspectable") && !strcmp(member, "Introspect")) {
        reply = dbus_message_new_method_return(m);
        dbus_message_append_args(reply, DBUS_TYPE_STRING, &INTROSPECT, DBUS_TYPE_INVALID);
    } else if (!strcmp(member, "ShowFolders") || !strcmp(member, "ShowItems") || !strcmp(member, "ShowItemProperties")) {
        DBusMessageIter it, arr;
        if (dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&it, &arr);
            int shown = 0;
            while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING && shown < 16) {
                const char *uri;
                dbus_message_iter_get_basic(&arr, &uri);
                char p[PATH_MAX];
                if (sx_uri_path(uri, p, sizeof p)) {
                    open_window(p);     /* a folder: it; an item: picked in its folder (files_go) */
                    shown++;
                }
                dbus_message_iter_next(&arr);
            }
        }
        reply = dbus_message_new_method_return(m);
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
    return DBUS_HANDLER_RESULT_HANDLED;
}

int fm1_serve(const char *self)
{
    SELF = self;
    DBusError err;
    dbus_error_init(&err);
    DBusConnection *c = dbus_bus_get(DBUS_BUS_SESSION, &err);
    if (!c) {
        fprintf(stderr, "millersx --dbus: no session bus: %s\n", err.message ? err.message : "?");
        return 1;
    }
    int r = dbus_bus_request_name(c, "org.freedesktop.FileManager1",
                                  DBUS_NAME_FLAG_REPLACE_EXISTING | DBUS_NAME_FLAG_ALLOW_REPLACEMENT, &err);
    if (r != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER && r != DBUS_REQUEST_NAME_REPLY_ALREADY_OWNER) {
        fprintf(stderr, "millersx --dbus: another file manager keeps org.freedesktop.FileManager1\n");
        return 1;
    }
    static const DBusObjectPathVTable VT = { .message_function = on_message };
    dbus_connection_register_object_path(c, "/org/freedesktop/FileManager1", &VT, NULL);
    LAST = time(NULL);
    while (dbus_connection_read_write_dispatch(c, 5000)) {
        if (time(NULL) - LAST > 120)
            break;                      /* quiet for two minutes: D-Bus starts us again when asked */
    }
    return 0;
}
