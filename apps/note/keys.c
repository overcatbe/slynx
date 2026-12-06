/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The keyboard layout switched (Win+Space or whatever System → Input says): a short bubble says
 * which one is on now. X tells us (XKB's StateNotify, the group changed); the bubble goes through
 * the same notify() as any program's, and replaces the one before it, so switching quickly leaves
 * one bubble, not a pile. */
#include "slynx.h"
#include <stdio.h>                      /* before XKBrules.h, which needs FILE */
#include <X11/XKBlib.h>
#include <X11/extensions/XKBrules.h>
#include <dbus/dbus.h>
#include <string.h>

unsigned note_notify(DBusMessage *msg);  /* note.c */

static int XKB_EVENT = -1, LAST_GROUP = -1;
static unsigned BUBBLE;                 /* our last bubble: replaced by the next */

/* "my_keyboard,my_keyboard" ",game" → the n-th: "my_keyboard · game" */
static void name_of(Display *d, int group, char *out, size_t n)
{
    snprintf(out, n, "layout %d", group + 1);
    XkbRF_VarDefsRec vd;
    char *rules = NULL;
    if (!XkbRF_GetNamesProp(d, &rules, &vd))
        return;
    char l[128] = "", v[128] = "";
    if (vd.layout)
        snprintf(l, sizeof l, "%s", vd.layout);
    if (vd.variant)
        snprintf(v, sizeof v, "%s", vd.variant);
    XFree(rules), XFree(vd.model), XFree(vd.layout), XFree(vd.variant), XFree(vd.options);
    char *lp = l, *vp = v;
    for (int i = 0; i < group && lp; i++) {
        lp = strchr(lp, ',');
        lp = lp ? lp + 1 : NULL;
        vp = vp ? strchr(vp, ',') : NULL;
        vp = vp ? vp + 1 : NULL;
    }
    if (!lp)
        return;
    char layout[64] = "", variant[64] = "";
    snprintf(layout, sizeof layout, "%.*s", (int) strcspn(lp, ","), lp);
    if (vp)
        snprintf(variant, sizeof variant, "%.*s", (int) strcspn(vp, ","), vp);
    snprintf(out, n, "%s%s%s", layout, *variant ? " · " : "", variant);
}

static void tell(Display *d, int group)
{
    char body[160];
    name_of(d, group, body, sizeof body);
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                                  "org.freedesktop.Notifications", "Notify");
    const char *app = "slynx", *icon = "input-keyboard", *summary = "Keyboard", *b = body;
    dbus_int32_t timeout = 1500;
    DBusMessageIter it, arr;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &app);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &BUBBLE);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &icon);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &summary);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &b);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &arr);
    dbus_message_iter_close_container(&it, &arr);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &arr);
    dbus_message_iter_close_container(&it, &arr);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &timeout);
    BUBBLE = note_notify(m);
    dbus_message_unref(m);
}

/* 1: it was the keyboard's */
int keys_event(SxApp *a, XEvent *ev)
{
    if (XKB_EVENT < 0 || ev->type != XKB_EVENT)
        return 0;
    XkbEvent *x = (XkbEvent *) ev;
    if (x->any.xkb_type == XkbStateNotify && (x->state.changed & XkbGroupStateMask)) {
        int g = x->state.group;
        if (g != LAST_GROUP && LAST_GROUP >= 0)
            tell(a->dpy, g);
        LAST_GROUP = g;
    }
    return 1;
}

void keys_start(SxApp *a)
{
    int op, err, maj = XkbMajorVersion, min = XkbMinorVersion;
    if (!XkbQueryExtension(a->dpy, &op, &XKB_EVENT, &err, &maj, &min)) {
        XKB_EVENT = -1;
        return;
    }
    XkbSelectEventDetails(a->dpy, XkbUseCoreKbd, XkbStateNotify, XkbGroupStateMask, XkbGroupStateMask);
    XkbStateRec s;
    if (XkbGetState(a->dpy, XkbUseCoreKbd, &s) == Success)
        LAST_GROUP = s.group;
}
