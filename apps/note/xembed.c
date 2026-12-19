/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The XEmbed bridge: old-style tray icons (Wine and Proton programs, older X11 ones) shown in
 * slynx's tray like every other.
 *
 * The old way (freedesktop System Tray Protocol): a tray owns the selection _NET_SYSTEM_TRAY_S0;
 * a program sends it SYSTEM_TRAY_REQUEST_DOCK with a small window of its own, and the tray puts
 * that window inside itself (XEmbed). slynxbar and slynxcontrol both show the tray, and a window can
 * only be in one place, so they show a copy: we take the selection, give each icon a little box of
 * its own, and offer it on D-Bus as a StatusNotifierItem (/XEmbedItem/<n>) in our own watcher.
 *
 * The box sits where slynxbar draws the copy (it tells us: Place), so a program that opens its window
 * or menu beside its icon finds the right spot. It can't be seen and lets clicks through: its shape
 * is empty, and the icon is drawn into a picture of its own only (redirected, by us). That picture is
 * read when someone asks; when the program draws a new one, we say so (NewIcon).
 *
 * A click is sent to the icon window as a mouse press. A program on XInput 2 (GTK 3) never hears
 * such a one: for it the box comes under the pointer for a moment and gets a real click (XTest).
 * KDE's xembedsniproxy does the same job; this is our own code.
 *
 * If another tray already holds the selection (an XFCE panel in an XFCE session), we leave it. */
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/shape.h>
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void tray_add_local(const char *path);
void tray_remove_local(const char *path);

#define MAX_DOCK 32
#define ICON 32                         /* the box's size: what we ask the icon to be */
#define FREE_MS 20                      /* a real click waits for the pointer: asked this often … */
#define FREE_TRIES 100                  /* … and this many times (2 s), then given up */
#define NEWS_MS 250                     /* a blinking icon: told about at most this often */

typedef struct {
    Window icon, box;
    int id;
    char path[64];
    char title[128];
    int cx, cy;                         /* where its copy is on the screen: the middle */
    Damage damage;                      /* the program drew something new */
    int news;                           /* … and we are about to say so */
    unsigned button;                    /* a real click waiting for the pointer (0: none) */
    int tries;
} Dock;

static SxApp *A;
static DBusConnection *BUS;
static Window OWNER;
static Atom OPCODE, XEMBED, XEMBED_INFO, SEL;
static Dock DOCKS[MAX_DOCK];
static int N_DOCK, NEXT_ID = 1;
static int DAMAGE_EV;                   /* XDamage's events start here; 0: X has none */

static int FAILED;
static int trap(Display *d, XErrorEvent *e)
{
    (void) d; (void) e;
    FAILED = 1;
    return 0;
}

static Dock *by_icon(Window w)
{
    for (int i = 0; i < N_DOCK; i++)
        if (DOCKS[i].icon == w)
            return &DOCKS[i];
    return NULL;
}

static Dock *by_path(const char *p)
{
    for (int i = 0; i < N_DOCK; i++)
        if (!strcmp(DOCKS[i].path, p))
            return &DOCKS[i];
    return NULL;
}

static Dock *by_id(int id)
{
    for (int i = 0; i < N_DOCK; i++)
        if (DOCKS[i].id == id)
            return &DOCKS[i];
    return NULL;
}

/* the box out of the way: nothing of it to see or to click, wherever it is */
static void box_away(Window box)
{
    XShapeCombineRectangles(A->dpy, box, ShapeBounding, 0, 0, NULL, 0, ShapeSet, YXBanded);
}

/* the icon's middle at x, y */
static void box_at(Dock *d, int x, int y)
{
    XWindowAttributes wa;
    int w = ICON, h = ICON;
    if (XGetWindowAttributes(A->dpy, d->icon, &wa))
        w = wa.width, h = wa.height;
    XMoveWindow(A->dpy, d->box, x - w / 2, y - h / 2);
}

/* its name: the window's title, else its class (wine programs give the program's name there) */
static void name_of(Window w, char *out, size_t n)
{
    snprintf(out, n, "tray icon");
    char name[256];
    sx_title_of(A->dpy, w, name, sizeof name);
    if (*name) {
        snprintf(out, n, "%.*s", (int) n - 1, name);   /* shown */
        return;
    }
    XClassHint ch = { 0 };
    if (XGetClassHint(A->dpy, w, &ch)) {
        snprintf(out, n, "%s", ch.res_class ? ch.res_class : ch.res_name ? ch.res_name : "tray icon");
        XFree(ch.res_name);
        XFree(ch.res_class);
    }
}

/* ---- the picture: the icon's pixmap, as 0xAARRGGBB in network byte order ---- */
static unsigned char *picture(Dock *d, int *w, int *h)
{
    Display *dpy = A->dpy;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    FAILED = 0;
    XWindowAttributes wa;
    unsigned char *out = NULL;
    if (!XGetWindowAttributes(dpy, d->icon, &wa) || wa.map_state != IsViewable)
        goto done;
    Pixmap pix = XCompositeNameWindowPixmap(dpy, d->icon);
    XSync(dpy, False);
    if (FAILED)
        goto done;
    XImage *im = XGetImage(dpy, pix, 0, 0, (unsigned) wa.width, (unsigned) wa.height, AllPlanes, ZPixmap);
    XSync(dpy, False);
    if (im && !FAILED) {
        int argb = wa.depth == 32;
        *w = wa.width, *h = wa.height;
        out = malloc((size_t) *w * (size_t) *h * 4);
        for (int y = 0; out && y < *h; y++)
            for (int x = 0; x < *w; x++) {
                unsigned long p = XGetPixel(im, x, y);
                unsigned a = argb ? (p >> 24) & 0xff : 0xff, r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
                if (argb && a && a < 255) {     /* X keeps it premultiplied; D-Bus icons are not */
                    r = r * 255 / a, g = g * 255 / a, b = b * 255 / a;
                    if (r > 255) r = 255;
                    if (g > 255) g = 255;
                    if (b > 255) b = 255;
                }
                unsigned char *q = out + 4 * (y * *w + x);
                q[0] = (unsigned char) a, q[1] = (unsigned char) r, q[2] = (unsigned char) g, q[3] = (unsigned char) b;
            }
    }
    if (im)
        XDestroyImage(im);
    XFreePixmap(dpy, pix);
done:
    XSync(dpy, False);
    XSetErrorHandler(old);
    return out;
}

/* ---- the program drew: whoever shows the icon reads it again ---- */
static void tell_news(SxApp *a, void *data)
{
    (void) a;
    Dock *d = by_id((int) (intptr_t) data);
    if (!d)
        return;
    d->news = 0;
    DBusMessage *m = dbus_message_new_signal(d->path, "org.kde.StatusNotifierItem", "NewIcon");
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

/* ---- a real click: the box under the pointer, over everything, a press and a release, away again.
 * While a button is still down, or something holds the pointer (slynxbar until the button is let go,
 * a menu, the lock), a click now would be lost or go there. So we wait until it is free. ---- */
static int pointer_free(int *x, int *y)
{
    Display *dpy = A->dpy;
    Window r, c;
    int wx, wy;
    unsigned mask;
    if (!XQueryPointer(dpy, A->root, &r, &c, x, y, &wx, &wy, &mask) ||
        (mask & (Button1Mask | Button2Mask | Button3Mask)) ||
        XGrabPointer(dpy, A->root, False, 0, GrabModeAsync, GrabModeAsync, None, None, CurrentTime) != GrabSuccess)
        return 0;
    XUngrabPointer(dpy, CurrentTime);
    return 1;
}

static void real_click(SxApp *a, void *data)
{
    Display *dpy = a->dpy;
    Dock *d = by_id((int) (intptr_t) data);
    int px, py;
    if (!d || !d->button)
        return;
    if (!pointer_free(&px, &py)) {
        if (d->tries-- > 0)
            sx_after(a, FREE_MS, real_click, data);
        else
            d->button = 0;
        return;
    }
    unsigned button = d->button;
    d->button = 0;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    box_at(d, px, py);
    XShapeCombineMask(dpy, d->box, ShapeBounding, 0, 0, None, ShapeSet);    /* whole again */
    XRaiseWindow(dpy, d->box);
    XTestFakeButtonEvent(dpy, button, True, CurrentTime);
    XTestFakeButtonEvent(dpy, button, False, CurrentTime);
    box_away(d->box);
    box_at(d, d->cx, d->cy);
    XSync(dpy, False);
    XSetErrorHandler(old);
}

/* ---- a click: a press and a release on the icon window, as if the mouse did it ---- */
static void click(Dock *d, unsigned button, int rx, int ry)
{
    Display *dpy = A->dpy;
    XWindowAttributes wa;
    int ev_base, err_base, major, minor;
    if (XGetWindowAttributes(dpy, d->icon, &wa) && !(wa.all_event_masks & ButtonPressMask) &&
        XTestQueryExtension(dpy, &ev_base, &err_base, &major, &minor)) {   /* it wouldn't hear ours */
        int waiting = d->button != 0;
        d->button = button;
        d->tries = FREE_TRIES;
        if (!waiting)
            real_click(A, (void *) (intptr_t) d->id);
        return;
    }
    for (int k = 0; k < 2; k++) {
        XEvent ev = { 0 };
        ev.xbutton.type = k ? ButtonRelease : ButtonPress;
        ev.xbutton.window = d->icon;
        ev.xbutton.root = A->root;
        ev.xbutton.subwindow = None;
        ev.xbutton.time = CurrentTime;
        ev.xbutton.x = ICON / 2, ev.xbutton.y = ICON / 2;
        ev.xbutton.x_root = rx, ev.xbutton.y_root = ry;
        ev.xbutton.state = k ? (Button1Mask << (button - 1)) : 0;
        ev.xbutton.button = button;
        ev.xbutton.same_screen = True;
        XSendEvent(dpy, d->icon, False, k ? ButtonReleaseMask : ButtonPressMask, &ev);
    }
    XFlush(dpy);
}

/* ---- the StatusNotifierItem each icon is on D-Bus ---- */
static void dict_str(DBusMessageIter *d, const char *k, const char *sig, const char *v)
{
    DBusMessageIter e, var;
    dbus_message_iter_open_container(d, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &k);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, sig, &var);
    dbus_message_iter_append_basic(&var, sig[0] == 'o' ? DBUS_TYPE_OBJECT_PATH : DBUS_TYPE_STRING, &v);
    dbus_message_iter_close_container(&e, &var);
    dbus_message_iter_close_container(d, &e);
}

static void dict_pixmap(DBusMessageIter *d, Dock *dk)
{
    int w = 0, h = 0;
    unsigned char *px = picture(dk, &w, &h);
    DBusMessageIter e, var, arr, st, bytes;
    const char *k = "IconPixmap";
    dbus_message_iter_open_container(d, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &k);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "a(iiay)", &var);
    dbus_message_iter_open_container(&var, DBUS_TYPE_ARRAY, "(iiay)", &arr);
    if (px) {
        dbus_int32_t iw = w, ih = h;
        const unsigned char *data = px;
        dbus_message_iter_open_container(&arr, DBUS_TYPE_STRUCT, NULL, &st);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &iw);
        dbus_message_iter_append_basic(&st, DBUS_TYPE_INT32, &ih);
        dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &bytes);
        dbus_message_iter_append_fixed_array(&bytes, DBUS_TYPE_BYTE, &data, w * h * 4);
        dbus_message_iter_close_container(&st, &bytes);
        dbus_message_iter_close_container(&arr, &st);
    }
    dbus_message_iter_close_container(&var, &arr);
    dbus_message_iter_close_container(&e, &var);
    dbus_message_iter_close_container(d, &e);
    free(px);
}

static DBusHandlerResult item_handle(DBusConnection *c, DBusMessage *msg, void *data)
{
    (void) data;
    if (dbus_message_get_type(msg) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    Dock *d = by_path(dbus_message_get_path(msg));
    if (!d)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *m = dbus_message_get_member(msg);
    DBusMessage *reply = dbus_message_new_method_return(msg);
    if (!strcmp(m, "GetAll")) {
        DBusMessageIter it, dict;
        dbus_message_iter_init_append(reply, &it);
        dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &dict);
        char id[32];
        snprintf(id, sizeof id, "xembed-%d", d->id);
        dict_str(&dict, "Id", "s", id);
        dict_str(&dict, "Title", "s", d->title);
        dict_str(&dict, "Category", "s", "ApplicationStatus");
        XClassHint ch = { 0 };              /* whose it is, for an icon you chose (control/tray.c); ours, not SNI's */
        int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
        if (XGetClassHint(A->dpy, d->icon, &ch)) {
            const char *cls = ch.res_class && *ch.res_class ? ch.res_class : ch.res_name;
            if (cls && dbus_validate_utf8(cls, NULL))
                dict_str(&dict, "SlynxClass", "s", cls);
            XFree(ch.res_name);
            XFree(ch.res_class);
        }
        XSetErrorHandler(old);
        dict_str(&dict, "Status", "s", "Active");
        dict_pixmap(&dict, d);
        dbus_message_iter_close_container(&it, &dict);
    } else if (!strcmp(m, "Activate") || !strcmp(m, "SecondaryActivate") || !strcmp(m, "ContextMenu")) {
        dbus_int32_t x = 0, y = 0;
        dbus_message_get_args(msg, NULL, DBUS_TYPE_INT32, &x, DBUS_TYPE_INT32, &y, DBUS_TYPE_INVALID);
        click(d, !strcmp(m, "Activate") ? Button1 : !strcmp(m, "ContextMenu") ? Button3 : Button2, x, y);
    } else if (!strcmp(m, "Place")) {           /* slynxbar: here is its copy (the middle) */
        dbus_int32_t x = 0, y = 0;
        if (dbus_message_get_args(msg, NULL, DBUS_TYPE_INT32, &x, DBUS_TYPE_INT32, &y, DBUS_TYPE_INVALID)) {
            d->cx = x, d->cy = y;
            int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
            box_at(d, x, y);
            XSync(A->dpy, False);
            XSetErrorHandler(old);
        }
    } else {
        dbus_message_unref(reply);
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (!dbus_message_get_no_reply(msg))
        dbus_connection_send(c, reply, NULL);
    dbus_message_unref(reply);
    dbus_connection_flush(c);
    return DBUS_HANDLER_RESULT_HANDLED;
}

/* ---- docking ---- */
static void dock(Window icon)
{
    Display *dpy = A->dpy;
    if (N_DOCK == MAX_DOCK || by_icon(icon))
        return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    FAILED = 0;
    XWindowAttributes wa;
    /* a tray icon is a small window of the program's own, never an override-redirect one: that is
     * a menu, a tooltip, or slynxlock's lock (security review: any id sent here was taken in,
     * the lock window too, out of sight) */
    if (!XGetWindowAttributes(dpy, icon, &wa) || wa.override_redirect) {
        XSetErrorHandler(old);
        return;
    }
    /* the box: the icon's depth (a see-through icon keeps its alpha), ours alone; in the main
     * monitor's corner until slynxbar says where the copy is */
    XSetWindowAttributes sa = { 0 };
    sa.override_redirect = True;
    sa.event_mask = SubstructureNotifyMask;
    sa.background_pixel = wa.depth == 32 ? 0 : A->theme.surface.pixel;   /* behind an opaque icon: the cell's colour */
    sa.border_pixel = 0;
    sa.colormap = wa.depth == 32 ? XCreateColormap(dpy, A->root, wa.visual, AllocNone) : DefaultColormap(dpy, A->screen);
    Dock *d = &DOCKS[N_DOCK];
    memset(d, 0, sizeof *d);
    d->icon = icon;
    int mx, my, mw, mh;
    sx_main_monitor(A, &mx, &my, &mw, &mh);
    d->cx = mx + mw - ICON / 2, d->cy = my + mh - ICON / 2;
    d->box = XCreateWindow(dpy, A->root, d->cx - ICON / 2, d->cy - ICON / 2, ICON, ICON, 0,
                           wa.depth == 32 ? 32 : DefaultDepth(dpy, A->screen),
                           InputOutput, wa.depth == 32 ? wa.visual : DefaultVisual(dpy, A->screen),
                           CWOverrideRedirect | CWEventMask | CWBackPixel | CWBorderPixel | CWColormap, &sa);
    box_away(d->box);
    if (DAMAGE_EV)
        d->damage = XDamageCreate(dpy, icon, XDamageReportNonEmpty);
    XSelectInput(dpy, icon, StructureNotifyMask | PropertyChangeMask);
    XReparentWindow(dpy, icon, d->box, 0, 0);
    /* a picture of its own, shown nowhere (only now: on the root that is the compositor's job) */
    XCompositeRedirectWindow(dpy, icon, CompositeRedirectManual);
    XAddToSaveSet(dpy, icon);           /* our box gone (we end, or crash): the icon back to the root, not destroyed */
    XResizeWindow(dpy, icon, ICON, ICON);
    XMapWindow(dpy, icon);
    XMapWindow(dpy, d->box);
    /* XEMBED_EMBEDDED_NOTIFY: "you are in" */
    XEvent ev = { 0 };
    ev.xclient.type = ClientMessage;
    ev.xclient.window = icon;
    ev.xclient.message_type = XEMBED;
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = CurrentTime;
    ev.xclient.data.l[1] = 0;
    ev.xclient.data.l[3] = (long) d->box;
    XSendEvent(dpy, icon, False, NoEventMask, &ev);
    XSync(dpy, False);
    XSetErrorHandler(old);
    if (FAILED) {                       /* it went away meanwhile; if not, it doesn't go with the box */
        old = XSetErrorHandler(trap);
        if (d->damage)
            XDamageDestroy(dpy, d->damage);
        XUnmapWindow(dpy, icon);
        XReparentWindow(dpy, icon, A->root, 0, 0);
        XDestroyWindow(dpy, d->box);
        XSync(dpy, False);
        XSetErrorHandler(old);
        return;
    }
    d->id = NEXT_ID++;
    snprintf(d->path, sizeof d->path, "/XEmbedItem/%d", d->id);
    name_of(icon, d->title, sizeof d->title);
    N_DOCK++;
    static const DBusObjectPathVTable vt = { .message_function = item_handle };
    dbus_connection_register_object_path(BUS, d->path, &vt, NULL);
    tray_add_local(d->path);
}

static void undock(Dock *d)
{
    tray_remove_local(d->path);
    dbus_connection_unregister_object_path(BUS, d->path);
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    if (d->damage)
        XDamageDestroy(A->dpy, d->damage);
    XCompositeUnredirectWindow(A->dpy, d->icon, CompositeRedirectManual);   /* it may live on elsewhere */
    XDestroyWindow(A->dpy, d->box);
    XSync(A->dpy, False);
    XSetErrorHandler(old);
    int i = (int) (d - DOCKS);
    memmove(&DOCKS[i], &DOCKS[i + 1], (size_t) (N_DOCK - i - 1) * sizeof DOCKS[0]);
    N_DOCK--;
}

/* events for windows that aren't slynxnote's own (sx's on_other) */
void xembed_event(SxApp *a, XEvent *ev, void *data)
{
    (void) a; (void) data;
    Dock *d;
    if (ev->type == ClientMessage && ev->xclient.window == OWNER && ev->xclient.message_type == OPCODE) {
        if (ev->xclient.data.l[1] == 0)         /* SYSTEM_TRAY_REQUEST_DOCK */
            dock((Window) ev->xclient.data.l[2]);
    } else if (DAMAGE_EV && ev->type == DAMAGE_EV + XDamageNotify) {
        XDamageNotifyEvent *de = (XDamageNotifyEvent *) ev;
        if ((d = by_icon(de->drawable))) {
            int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
            XDamageSubtract(A->dpy, d->damage, None, None);
            XSync(A->dpy, False);
            XSetErrorHandler(old);
            if (!d->news) {
                d->news = 1;
                sx_after(A, NEWS_MS, tell_news, (void *) (intptr_t) d->id);
            }
        }
    } else if (ev->type == DestroyNotify && (d = by_icon(ev->xdestroywindow.window))) {
        undock(d);
    } else if (ev->type == ReparentNotify && (d = by_icon(ev->xreparent.window)) && ev->xreparent.parent != d->box) {
        undock(d);                              /* taken away from us */
    } else if (ev->type == PropertyNotify && (d = by_icon(ev->xproperty.window)) &&
               (ev->xproperty.atom == XA_WM_NAME || ev->xproperty.atom == XA_WM_CLASS)) {
        name_of(d->icon, d->title, sizeof d->title);
    }
}

/* take the old tray's place; 0: another tray has it */
int xembed_start(SxApp *a, DBusConnection *bus)
{
    A = a, BUS = bus;
    Display *dpy = a->dpy;
    char name[64];
    snprintf(name, sizeof name, "_NET_SYSTEM_TRAY_S%d", a->screen);
    SEL = XInternAtom(dpy, name, False);
    OPCODE = XInternAtom(dpy, "_NET_SYSTEM_TRAY_OPCODE", False);
    XEMBED = XInternAtom(dpy, "_XEMBED", False);
    XEMBED_INFO = XInternAtom(dpy, "_XEMBED_INFO", False);
    if (XGetSelectionOwner(dpy, SEL) != None) {
        fprintf(stderr, "slynxnote: another tray holds %s; old-style icons stay there\n", name);
        return 0;
    }
    int ev_base, err_base;
    if (XDamageQueryExtension(dpy, &ev_base, &err_base))
        DAMAGE_EV = ev_base;
    OWNER = XCreateSimpleWindow(dpy, a->root, -1, -1, 1, 1, 0, 0, 0);
    /* which visual icons may use: the 32-bit one, so see-through icons stay see-through */
    if (sx_argb_visual(a)) {
        XVisualInfo tpl = { .screen = a->screen, .depth = 32, .class = TrueColor }, *vi;
        int n = 0;
        vi = XGetVisualInfo(dpy, VisualScreenMask | VisualDepthMask | VisualClassMask, &tpl, &n);
        if (vi && n) {
            unsigned long id = vi[0].visualid;
            XChangeProperty(dpy, OWNER, XInternAtom(dpy, "_NET_SYSTEM_TRAY_VISUAL", False), XA_VISUALID, 32,
                            PropModeReplace, (unsigned char *) &id, 1);
        }
        if (vi)
            XFree(vi);
    }
    long horizontal = 0;
    XChangeProperty(dpy, OWNER, XInternAtom(dpy, "_NET_SYSTEM_TRAY_ORIENTATION", False), XA_CARDINAL, 32,
                    PropModeReplace, (unsigned char *) &horizontal, 1);
    XSetSelectionOwner(dpy, SEL, OWNER, CurrentTime);
    if (XGetSelectionOwner(dpy, SEL) != OWNER)
        return 0;
    /* MANAGER: "a tray is here" (programs that started before us dock now) */
    XEvent ev = { 0 };
    ev.xclient.type = ClientMessage;
    ev.xclient.window = a->root;
    ev.xclient.message_type = XInternAtom(dpy, "MANAGER", False);
    ev.xclient.format = 32;
    ev.xclient.data.l[0] = CurrentTime;
    ev.xclient.data.l[1] = (long) SEL;
    ev.xclient.data.l[2] = (long) OWNER;
    XSendEvent(dpy, a->root, False, StructureNotifyMask, &ev);
    XFlush(dpy);
    a->on_other = xembed_event;
    (void) XEMBED_INFO;
    return 1;
}
