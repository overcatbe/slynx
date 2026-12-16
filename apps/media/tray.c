/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia in the tray, only while it records: a red dot (a red ring while paused; a thin ring
 * with a small dot while the replay buffer keeps the last seconds), so it's always to be seen that
 * something records. A click stops the recording (saved, as with Stop), or saves the replay
 * buffer; the middle button brings slynxmedia to the front. When nothing records, the icon goes.
 *
 * The tray's way, as slynxmail does it (StatusNotifierItem; slynxnote is slynx's watcher, slynxbar
 * and slynxcontrol draw the icons, other desktops' trays too): /StatusNotifierItem under the name
 * org.kde.StatusNotifierItem-<pid>-1 on the session bus, told to the watcher; the name given back
 * when the recording ends, so the watcher drops the icon. slynx's own tray keeps the pixels of an
 * item whose Id starts with "slynx" (apps/control/tray.c). */
#include "media.h"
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
    DBusConnection *c;
    char name[96];
    int state;                          /* TRAY_* now */
    uint8_t *px[N_SIZES];               /* A R G B a pixel (network order), as sent */
    void (*stop)(void);
    SxWindow *win;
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

/* ---- the picture: a red dot, or a red ring while paused ---- */
static uint8_t *render(int size, int state)
{
    int paused = state == TRAY_PAUSED, replay = state == TRAY_REPLAY;
    uint8_t *out = calloc((size_t) size * (size_t) size, 4);
    if (!out)
        return NULL;
    double c = (size - 1) / 2.0, r = size * 0.36, ring = size * 0.11;
    for (int y = 0; y < size; y++)
        for (int x = 0; x < size; x++) {
            /* a few samples a pixel: a smooth edge */
            int in = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++) {
                    double dx = x + (sx + 0.5) / 4 - 0.5 - c, dy = y + (sy + 0.5) / 4 - 0.5 - c;
                    double d = dx * dx + dy * dy;
                    if (replay)         /* a thin ring, a small dot */
                        in += (d <= r * r && d >= (r - ring * 0.6) * (r - ring * 0.6)) || d <= r * r * 0.16;
                    else
                        in += paused ? d <= r * r && d >= (r - ring) * (r - ring) : d <= r * r;
                }
            uint8_t *o = out + ((size_t) y * (size_t) size + (size_t) x) * 4;
            o[0] = (uint8_t) (in * 255 / 16), o[1] = 0xe5, o[2] = 0x39, o[3] = 0x35;    /* #e53935 */
        }
    return out;
}

static const char *title(void)
{
    return T.state == TRAY_PAUSED   ? _("slynxmedia: paused")
         : T.state == TRAY_REPLAY ? _("slynxmedia: keeping the last seconds")
                                  : _("slynxmedia: recording");
}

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

static int prop(DBusMessageIter *it, const char *name)
{
    DBusMessageIter v;
    const char *s = NULL;
    if (!strcmp(name, "Category"))
        s = "ApplicationStatus";
    else if (!strcmp(name, "Id"))
        s = "slynxmedia";
    else if (!strcmp(name, "Title"))
        s = title();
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
        dbus_int32_t id = T.win ? (dbus_int32_t) T.win->win : 0;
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
        const char *empty = "", *head = title(),
                   *text = T.state == TRAY_REPLAY ? _("Click: save them") : _("Click: stop and save");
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
        if (T.state != TRAY_NONE && T.stop)
            T.stop();                   /* the click: stop and save */
    } else if (dbus_message_is_method_call(m, ITEM_IFACE, "SecondaryActivate")) {
        r = dbus_message_new_method_return(m);
        if (T.win)
            sx_window_present(T.win);   /* to the front, from minimised too */
    } else if (dbus_message_is_method_call(m, ITEM_IFACE, "ContextMenu") ||
               dbus_message_is_method_call(m, ITEM_IFACE, "Scroll")) {
        r = dbus_message_new_method_return(m);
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
    if (T.state != TRAY_NONE && dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &now,
                              DBUS_TYPE_INVALID) && !strcmp(name, WATCHER) && *now)
        tell_watcher();                 /* a watcher came (slynxnote started anew): told again */
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void lost(SxApp *app)
{
    (void) app;
    T.c = NULL;
}

void media_tray_init(SxApp *app, SxWindow *win, void (*stop)(void))
{
    T.app = app, T.win = win, T.stop = stop;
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

void media_tray_set(int state)
{
    if (!T.c || state == T.state)
        return;
    int was = T.state;
    T.state = state;
    if (state == TRAY_NONE) {           /* the name given back: the watcher drops the icon */
        dbus_bus_release_name(T.c, T.name, NULL);
        dbus_connection_flush(T.c);
        return;
    }
    for (int k = 0; k < N_SIZES; k++) {
        free(T.px[k]);
        T.px[k] = render(SIZES[k], state);
    }
    if (was == TRAY_NONE) {             /* it appears */
        if (dbus_bus_request_name(T.c, T.name, DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL) ==
            DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER)
            tell_watcher();
        return;
    }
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
