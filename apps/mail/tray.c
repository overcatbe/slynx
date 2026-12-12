/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmail in the tray, while it runs: its logo, the unread mails (every mailbox's inbox) as a
 * number on it. A click brings slynxmail to the front. The window is never hidden: minimised, it
 * stays in the bar like every window; closed, slynxmail ends and its tray icon goes with it.
 *
 * The tray's way (StatusNotifierItem, the protocol KDE started; slynxnote is slynx's watcher, the
 * bar and slynxcontrol draw the icons, and KDE's, Xfce's … trays do the same): an object on the
 * session bus, /StatusNotifierItem under the name org.kde.StatusNotifierItem-<pid>-1, told to
 * the watcher, and told again when a watcher starts later (slynxnote started anew).
 *
 *   Id "slynxmail", Title and ToolTip "slynxmail: 3 unread", Status Active, Category Communications
 *   IconPixmap   the logo and the number, drawn here (22, 32, 48 pixels); no IconName, so a tray
 *                shows these pixels and not a plain logo by name. slynx's own tray keeps the pixels
 *                of an item whose Id starts with "slynx" (apps/control/tray.c)
 *   Activate, SecondaryActivate   slynxmail to the front (also from minimised)
 *   NewIcon, NewTitle, NewToolTip  sent when the number changes */
#include "mail.h"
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
    DBusConnection *c;
    char name[96];
    long unread;                        /* -1: not told yet */
    uint8_t *px[N_SIZES];               /* each size's pixels: A R G B a pixel (network order), as sent */
} T = { .unread = -1 };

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

/* ---- the picture: the logo, the number in a bubble at its top right (as the bar's grouped
 * windows show how many) ---- */
static uint8_t *render(SxApp *a, int size, long n)
{
    SxCanvas c = { .argb = 1 };
    sx_canvas_resize(&c, a, a->root, size, size);
    if (!c.argb) {                      /* no 32-bit visual: no see-through picture to send */
        sx_canvas_free(&c);
        return NULL;
    }
    XRenderColor clear = { 0, 0, 0, 0 };
    XRenderFillRectangle(a->dpy, PictOpSrc, c.pic, &clear, 0, 0, (unsigned) size, (unsigned) size);
    SxImage *logo = sx_icon_load(a, "slynxmail", size);
    if (!logo)
        logo = sx_icon_load(a, "mail-unread", size);
    if (logo) {
        sx_image_draw(&c, logo, 0, 0, size, size);
        sx_image_free(logo);
    }
    if (n > 0) {
        char num[8];
        snprintf(num, sizeof num, n > 99 ? "99+" : "%ld", n);
        XftFont *f = a->font_small;
        int nh = sx_font_height(f), nw = sx_text_width(a, f, num) + sx_px(a, 6);
        if (nw < nh)
            nw = nh;
        if (nw > size)
            nw = size;
        int nx = size - nw, ny = 0;
        sx_rrect(&c, &a->theme.accent, nx, ny, nw, nh, nh / 2);
        sx_text(&c, f, &a->theme.accent_text, nx + (nw - sx_text_width(a, f, num)) / 2, ny, num);
    }
    XImage *im = XGetImage(a->dpy, c.pix, 0, 0, (unsigned) size, (unsigned) size, AllPlanes, ZPixmap);
    uint8_t *out = im ? malloc((size_t) size * (size_t) size * 4) : NULL;
    for (int y = 0; out && y < size; y++)
        for (int x = 0; x < size; x++) {
            unsigned long p = XGetPixel(im, x, y);      /* premultiplied: made plain again */
            unsigned al = (unsigned) (p >> 24) & 0xff, r = (unsigned) (p >> 16) & 0xff, g = (unsigned) (p >> 8) & 0xff,
                     b = (unsigned) p & 0xff;
            if (al && al < 255)
                r = r * 255 / al, g = g * 255 / al, b = b * 255 / al;
            uint8_t *o = out + ((size_t) y * (size_t) size + (size_t) x) * 4;
            o[0] = (uint8_t) al, o[1] = (uint8_t) (r > 255 ? 255 : r), o[2] = (uint8_t) (g > 255 ? 255 : g),
            o[3] = (uint8_t) (b > 255 ? 255 : b);
        }
    if (im)
        XDestroyImage(im);
    sx_canvas_free(&c);
    return out;
}

/* ---- the answers ---- */
static void title(char *out, size_t n)
{
    if (T.unread > 0)
        snprintf(out, n, ngettext("slynxmail: %ld unread", "slynxmail: %ld unread", (unsigned long) T.unread), T.unread);
    else
        snprintf(out, n, "slynxmail");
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

/* one property's value, as a variant; 0: not one of ours */
static int prop(DBusMessageIter *it, const char *name)
{
    DBusMessageIter v;
    char t[128];
    title(t, sizeof t);
    const char *s = NULL;
    if (!strcmp(name, "Category"))
        s = "Communications";
    else if (!strcmp(name, "Id"))
        s = "slynxmail";
    else if (!strcmp(name, "Title"))
        s = t;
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
        SxWindow *w = mail_window();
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
        const char *empty = "", *head = "slynxmail";
        char text[96] = "";
        if (T.unread > 0)
            snprintf(text, sizeof text, ngettext("%ld unread", "%ld unread", (unsigned long) T.unread), T.unread);
        const char *tp = text;
        dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "(sa(iiay)ss)", &v);
        dbus_message_iter_open_container(&v, DBUS_TYPE_STRUCT, NULL, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &empty);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "(iiay)", &none);
        dbus_message_iter_close_container(&st, &none);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &head);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &tp);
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
    } else if (dbus_message_is_method_call(m, ITEM_IFACE, "Activate") ||
               dbus_message_is_method_call(m, ITEM_IFACE, "SecondaryActivate")) {
        SxWindow *w = mail_window();
        if (w)
            sx_window_present(w);       /* to the front, from minimised too */
        r = dbus_message_new_method_return(m);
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

/* a watcher came (slynxnote started anew): told again */
static DBusHandlerResult on_signal(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c, (void) data;
    const char *name, *old, *now;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") &&
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &now,
                              DBUS_TYPE_INVALID) && !strcmp(name, WATCHER) && *now)
        tell_watcher();
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void lost(SxApp *app)
{
    (void) app;
    T.c = NULL;                         /* the bus went away: no tray icon any more */
}

void mail_tray_start(SxApp *app)
{
    DBusConnection *c = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!c)
        return;                         /* no session bus: no tray, nothing else changes */
    dbus_connection_set_exit_on_disconnect(c, FALSE);
    snprintf(T.name, sizeof T.name, "org.kde.StatusNotifierItem-%d-1", (int) getpid());
    static const DBusObjectPathVTable VT = { .message_function = on_call };
    if (dbus_bus_request_name(c, T.name, DBUS_NAME_FLAG_DO_NOT_QUEUE, NULL) != DBUS_REQUEST_NAME_REPLY_PRIMARY_OWNER ||
        !dbus_connection_register_object_path(c, ITEM_PATH, &VT, NULL)) {
        dbus_connection_close(c);
        dbus_connection_unref(c);
        return;
    }
    dbus_bus_add_match(c, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" WATCHER "'",
                       NULL);
    dbus_connection_add_filter(c, on_signal, NULL, NULL);
    T.c = c;
    mail_tray_unread(app, 0);           /* the pictures, before anyone asks */
    tell_watcher();
    sx_dbus_watch(app, c, lost);
}

void mail_tray_unread(SxApp *app, long n)
{
    if (!T.c || n == T.unread)
        return;
    T.unread = n;
    for (int k = 0; k < N_SIZES; k++) {
        free(T.px[k]);
        T.px[k] = render(app, SIZES[k], n);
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
