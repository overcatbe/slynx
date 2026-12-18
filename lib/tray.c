/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A program's icon in the tray (slynxmail's, slynxmedia's), the tray's way: StatusNotifierItem, the
 * protocol KDE started; slynxnote is slynx's watcher, slynxbar and slynxcontrol draw the icons, other
 * desktops' trays too. An object on the session bus, /StatusNotifierItem under the name
 * org.kde.StatusNotifierItem-<pid>-1, told to the watcher, and told again when a watcher starts later
 * (slynxnote started anew). Gone: the name is given back, so the watcher drops the icon.
 *
 *   IconPixmap   the picture, drawn by the program (22, 32, 48 pixels); no IconName, so a tray shows these
 *                pixels and not a plain logo by name. slynx's own tray keeps the pixels of an item whose
 *                Id starts with "slynx" (apps/control/tray.c)
 *   Activate, SecondaryActivate   a click, the middle button
 *   NewIcon, NewTitle, NewToolTip  sent when it changed */
#define _GNU_SOURCE
#include "slynx.h"
#include <dbus/dbus.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ITEM_IFACE "org.kde.StatusNotifierItem"
#define ITEM_PATH "/StatusNotifierItem"
#define WATCHER "org.kde.StatusNotifierWatcher"
#define N_SIZES 3

static const int SIZES[N_SIZES] = { 22, 32, 48 };

static struct {
    SxApp *app;
    SxTrayItem is;
    DBusConnection *c;                  /* NULL: no session bus, no tray */
    char name[96];
    int shown;
    uint8_t *px[N_SIZES];               /* A R G B a pixel (network order), as sent */
} T;

static const char *const INTROSPECT =
    "<!DOCTYPE node PUBLIC \"-//freedesktop//DTD D-BUS Object Introspection 1.0//EN\" "
    "\"http://www.freedesktop.org/standards/dbus/1.0/introspect.dtd\">"
    "<node><interface name='" ITEM_IFACE "'>"
    "<property name='Category' type='s' access='read'/><property name='Id' type='s' access='read'/>"
    "<property name='Title' type='s' access='read'/><property name='Status' type='s' access='read'/>"
    "<property name='WindowId' type='i' access='read'/><property name='IconName' type='s' access='read'/>"
    "<property name='IconPixmap' type='a(iiay)' access='read'/>"
    "<property name='ToolTip' type='(sa(iiay)ss)' access='read'/>"
    "<property name='ItemIsMenu' type='b' access='read'/>"
    "<method name='Activate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
    "<method name='SecondaryActivate'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
    "<method name='ContextMenu'><arg type='i' direction='in'/><arg type='i' direction='in'/></method>"
    "<method name='Scroll'><arg type='i' direction='in'/><arg type='s' direction='in'/></method>"
    "<signal name='NewIcon'/><signal name='NewTitle'/><signal name='NewToolTip'/>"
    "</interface><interface name='org.freedesktop.DBus.Properties'>"
    "<method name='Get'><arg type='s' direction='in'/><arg type='s' direction='in'/><arg type='v' direction='out'/></method>"
    "<method name='GetAll'><arg type='s' direction='in'/><arg type='a{sv}' direction='out'/></method>"
    "</interface><interface name='org.freedesktop.DBus.Introspectable'>"
    "<method name='Introspect'><arg type='s' direction='out'/></method></interface></node>";

static void pixmaps(DBusMessageIter *it)      /* a(iiay) */
{
    DBusMessageIter arr, st, bytes;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "(iiay)", &arr);
    for (int k = 0; k < N_SIZES; k++) {
        if (!T.px[k])
            continue;
        dbus_int32_t w = SIZES[k], h = SIZES[k];
        const uint8_t *p = T.px[k];
        dbus_message_iter_open_container(&arr, DBUS_TYPE_STRUCT, NULL, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &w);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &h);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &bytes);
        dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &p, (int) (w * h * 4));
        dbus_message_iter_close_container(&st, &bytes);
        dbus_message_iter_close_container(&arr, &st);
    }
    dbus_message_iter_close_container(it, &arr);
}

/* one property's value, as a variant; 0: not one of ours */
static int prop(DBusMessageIter *it, const char *name)
{
    DBusMessageIter v;
    const char *s = NULL;
    if (!strcmp(name, "Category"))
        s = T.is.category;
    else if (!strcmp(name, "Id"))
        s = T.is.id;
    else if (!strcmp(name, "Title"))
        s = T.is.title();
    else if (!strcmp(name, "Status"))
        s = "Active";
    else if (!strcmp(name, "IconName"))
        s = "";
    if (s) {
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "s", &v);
        dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &s);
        dbus_message_iter_close_container(it, &v);
        return 1;
    }
    if (!strcmp(name, "WindowId")) {
        SxWindow *w = T.is.window();
        dbus_int32_t id = w ? (dbus_int32_t) w->win : 0;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "i", &v);
        dbus_message_iter_append_basic(&v, DBUS_TYPE_INT32, &id);
        dbus_message_iter_close_container(it, &v);
        return 1;
    }
    if (!strcmp(name, "ItemIsMenu")) {
        dbus_bool_t no = FALSE;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "b", &v);
        dbus_message_iter_append_basic(&v, DBUS_TYPE_BOOLEAN, &no);
        dbus_message_iter_close_container(it, &v);
        return 1;
    }
    if (!strcmp(name, "IconPixmap")) {
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "a(iiay)", &v);
        pixmaps(&v);
        dbus_message_iter_close_container(it, &v);
        return 1;
    }
    if (!strcmp(name, "ToolTip")) {     /* (icon name, icon pixels, title, text) */
        DBusMessageIter st, none;
        char head_is[200];              /* (title and text may share their room) */
        snprintf(head_is, sizeof head_is, "%s", T.is.head ? T.is.head : T.is.title());
        const char *empty = "", *head = head_is, *text = T.is.text();
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "(sa(iiay)ss)", &v);
        dbus_message_iter_open_container(&v, DBUS_TYPE_STRUCT, NULL, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &empty);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "(iiay)", &none);
        dbus_message_iter_close_container(&st, &none);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &head);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &text);
        dbus_message_iter_close_container(&v, &st);
        dbus_message_iter_close_container(it, &v);
        return 1;
    }
    return 0;
}

static const char *const PROPS[] = { "Category", "Id", "Title", "Status", "WindowId", "IconName",
                                     "IconPixmap", "ToolTip", "ItemIsMenu" };

static DBusHandlerResult on_call(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) data;
    DBusMessage *r = NULL;
    if (dbus_message_is_method_call(m, "org.freedesktop.DBus.Introspectable", "Introspect")) {
        r = dbus_message_new_method_return(m);
        dbus_message_append_args(r, DBUS_TYPE_STRING, &INTROSPECT, DBUS_TYPE_INVALID);
    } else if (dbus_message_is_method_call(m, "org.freedesktop.DBus.Properties", "GetAll")) {
        DBusMessageIter it, dict, e;
        r = dbus_message_new_method_return(m);
        dbus_message_iter_init_append(r, &it);
        dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
        for (size_t i = 0; i < sizeof PROPS / sizeof PROPS[0]; i++) {
            dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
            dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &PROPS[i]);
            prop(&e, PROPS[i]);
            dbus_message_iter_close_container(&dict, &e);
        }
        dbus_message_iter_close_container(&it, &dict);
    } else if (dbus_message_is_method_call(m, "org.freedesktop.DBus.Properties", "Get")) {
        const char *iface = NULL, *name = NULL;
        DBusMessageIter it;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID)) {
            r = dbus_message_new_method_return(m);
            dbus_message_iter_init_append(r, &it);
            if (!prop(&it, name)) {
                dbus_message_unref(r);
                r = dbus_message_new_error(m, DBUS_ERROR_UNKNOWN_PROPERTY, name);
            }
        }
    } else if (dbus_message_is_method_call(m, ITEM_IFACE, "Activate")) {
        r = dbus_message_new_method_return(m);
        if (T.shown)
            T.is.click();
    } else if (dbus_message_is_method_call(m, ITEM_IFACE, "SecondaryActivate")) {
        r = dbus_message_new_method_return(m);
        SxWindow *w = T.is.window();
        if (w)
            sx_window_present(w);       /* to the front, from minimised too */
    } else if (dbus_message_is_method_call(m, ITEM_IFACE, "ContextMenu") ||
               dbus_message_is_method_call(m, ITEM_IFACE, "Scroll")) {
        r = dbus_message_new_method_return(m);   /* no menu, nothing to scroll */
    } else {
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (r) {
        dbus_connection_send(c, r, NULL);
        dbus_message_unref(r);
    }
    return DBUS_HANDLER_RESULT_HANDLED;
}

static void tell_watcher(void)
{
    DBusMessage *m = dbus_message_new_method_call(WATCHER, "/StatusNotifierWatcher", WATCHER,
                                                  "RegisterStatusNotifierItem");
    if (!m)
        return;
    const char *n = T.name;
    dbus_message_append_args(m, DBUS_TYPE_STRING, &n, DBUS_TYPE_INVALID);
    dbus_message_set_no_reply(m, TRUE);
    dbus_connection_send(T.c, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(T.c);
}

static DBusHandlerResult on_signal(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c, (void) data;
    const char *name, *old, *now;
    if (T.shown && dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &now,
                              DBUS_TYPE_INVALID) && !strcmp(name, WATCHER) && *now)
        tell_watcher();                 /* a watcher came (slynxnote started anew): told again */
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void lost(SxApp *app)
{
    (void) app;
    T.c = NULL;                         /* the bus went away: no tray icon any more */
}

void sx_tray_start(SxApp *app, const SxTrayItem *is)
{
    if (T.c)
        return;
    T.app = app, T.is = *is;
    DBusConnection *c = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!c)
        return;                         /* no session bus: no tray icon, nothing else changes */
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    snprintf(T.name, sizeof T.name, "org.kde.StatusNotifierItem-%d-1", (int) getpid());
    static const DBusObjectPathVTable VT = { .message_function = on_call };
    if (!dbus_connection_register_object_path(c, ITEM_PATH, &VT, NULL)) {
        dbus_connection_close(c);
        dbus_connection_unref(c);
        return;
    }
    dbus_bus_add_match(c, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" WATCHER "'",
                       NULL);
    dbus_connection_add_filter(c, on_signal, NULL, NULL);
    T.c = c;
    sx_dbus_watch(app, c, lost);
}

static void draw(void)
{
    for (int k = 0; k < N_SIZES; k++) {
        free(T.px[k]);
        T.px[k] = T.is.draw(T.app, SIZES[k]);
    }
}

void sx_tray_show(int on)
{
    if (!T.c || T.shown == !!on)
        return;
    if (!on) {                          /* the name given back: the watcher drops the icon */
        T.shown = 0;
        dbus_bus_release_name(T.c, T.name, NULL);
        dbus_connection_flush(T.c);
        return;
    }
    draw();                             /* the pictures, before anyone asks */
    T.shown = 1;
    if (dbus_bus_request_name(T.c, T.name, DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL) == DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
        tell_watcher();
}

void sx_tray_changed(void)
{
    if (!T.c || !T.shown)
        return;
    draw();
    static const char *const SIG[] = { "NewIcon", "NewTitle", "NewToolTip" };
    for (int i = 0; i < 3; i++) {
        DBusMessage *m = dbus_message_new_signal(ITEM_PATH, ITEM_IFACE, SIG[i]);
        if (m) {
            dbus_connection_send(T.c, m, NULL);
            dbus_message_unref(m);
        }
    }
    dbus_connection_flush(T.c);
}
