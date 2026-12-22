/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The tray's host: slynxcontrol shows the icons programs gave the watcher (apps/note/tray.c).
 *
 * When slynxcontrol opens we ask the watcher for its list ("busname/objectpath" each), then every
 * program for its item's properties (org.kde.StatusNotifierItem: the protocol's name, no KDE code),
 * all questions sent at once and the answers collected after, so a slow program costs its timeout
 * once and not for every icon. From each we keep the title, status, menu and the picture: the
 * pixels it sent (IconPixmap, ARGB in network byte order, several sizes: we take the one nearest
 * what we draw) or, if only an icon name came, that icon from the program's IconThemePath or the
 * icon theme (sx_icon_load); a letter if none is found.
 *
 * Clicks go back as method calls: Activate (left), SecondaryActivate (middle), ContextMenu (right;
 * a program that offers a dbusmenu instead gets its menu drawn by us, the next step). */
#include "tray.h"
#include <dbus/dbus.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#define ITEM_IFACE "org.kde.StatusNotifierItem"
#define TIMEOUT_MS 400

static DBusConnection *bus(void)
{
    static DBusConnection *c;
    if (!c) {
        DBusError e;
        dbus_error_init(&e);
        c = dbus_bus_get(DBUS_BUS_SESSION, &e);
        if (!c) {
            dbus_error_free(&e);
            return NULL;
        }
        dbus_connection_set_exit_on_disconnect(c, FALSE);
    }
    return c;
}

/* the watcher's list */
static int registered(char list[][512], int max)
{
    DBusConnection *c = bus();
    if (!c)
        return 0;
    DBusMessage *m = dbus_message_new_method_call("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher",
                                                  "org.freedesktop.DBus.Properties", "Get");
    const char *iface = "org.kde.StatusNotifierWatcher", *prop = "RegisteredStatusNotifierItems";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &prop, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, TIMEOUT_MS, NULL);
    dbus_message_unref(m);
    if (!r)
        return 0;
    int n = 0;
    DBusMessageIter it, var, arr;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
        dbus_message_iter_recurse(&it, &var);
        if (dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&var, &arr);
            while (n < max && dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRING) {
                const char *s;
                dbus_message_iter_get_basic(&arr, &s);
                snprintf(list[n++], 512, "%s", s);
                dbus_message_iter_next(&arr);
            }
        }
    }
    dbus_message_unref(r);
    return n;
}

/* a bus name and an object path libdbus takes: a bad one makes it abort the whole program (security
 * review: an item registered as "x y" crashed slynxbar at every start) */
static int names_ok(const char *service, const char *path)
{
    return *service && dbus_validate_bus_name(service, NULL) && dbus_validate_path(path, NULL);
}

/* "busname/object/path" → the two halves (a unique name ":1.42" has no slash in it) */
static void split(const char *entry, TrayItem *t)
{
    const char *slash = strchr(entry, '/');
    if (!slash) {
        if (!sx_fits(t->service, "%s", entry))  /* a cut bus name is another program */
            *t->service = 0;
        snprintf(t->path, sizeof t->path, "/StatusNotifierItem");
        return;
    }
    snprintf(t->service, sizeof t->service, "%.*s", (int) (slash - entry), entry);
    snprintf(t->path, sizeof t->path, "%s", slash);
}

static void string_of(DBusMessageIter *v, char *out, size_t n)
{
    int ty = dbus_message_iter_get_arg_type(v);
    if (ty == DBUS_TYPE_STRING || ty == DBUS_TYPE_OBJECT_PATH) {
        const char *s;
        dbus_message_iter_get_basic(v, &s);
        snprintf(out, n, "%s", s);
    }
}

/* a(iiay): the sizes it offers; the one nearest `want` (a bigger one shrinks better than a small
 * one grows), as host-order ARGB */
static SxImage *pixmap_of(SxApp *app, DBusMessageIter *v, int want)
{
    if (dbus_message_iter_get_arg_type(v) != DBUS_TYPE_ARRAY)
        return NULL;
    DBusMessageIter arr, st, bytes;
    dbus_message_iter_recurse(v, &arr);
    int bw = 0, bh = 0, blen = 0;
    const unsigned char *best = NULL;
    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_STRUCT) {
        dbus_message_iter_recurse(&arr, &st);
        dbus_int32_t w = 0, h = 0;
        if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_INT32)
            dbus_message_iter_get_basic(&st, &w);
        dbus_message_iter_next(&st);
        if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_INT32)
            dbus_message_iter_get_basic(&st, &h);
        dbus_message_iter_next(&st);
        if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_ARRAY) {
            const unsigned char *data;
            int len;
            dbus_message_iter_recurse(&st, &bytes);
            dbus_message_iter_get_fixed_array(&bytes, &data, &len);
            /* in 64 bits and 1024 px a side at most: w * h * 4 in int wrapped, and a tiny array
             * passed for a huge picture (the copy then read far past it) */
            int ok = w > 0 && h > 0 && w <= 1024 && h <= 1024 && (long long) len >= (long long) w * h * 4;
            /* better: none yet; or this one reaches `want` and is smaller than the best; or the best
             * is still too small and this one is bigger */
            if (ok && (!best || (w >= want && (bw < want || w < bw)) || (bw < want && w > bw)))
                best = data, bw = w, bh = h, blen = len;
        }
        dbus_message_iter_next(&arr);
    }
    if (!best)
        return NULL;
    (void) blen;
    uint32_t *px = malloc((size_t) bw * (size_t) bh * 4);
    if (!px)
        return NULL;
    for (int i = 0; i < bw * bh; i++)       /* network byte order: A R G B */
        px[i] = (uint32_t) best[4 * i] << 24 | (uint32_t) best[4 * i + 1] << 16 | (uint32_t) best[4 * i + 2] << 8 |
                best[4 * i + 3];
    SxImage *im = sx_image_new(app, px, bw, bh);
    free(px);
    return im;
}

/* ToolTip: (s a(iiay) s s): icon name, icon, title, text; we keep its title */
static void tooltip_title(DBusMessageIter *v, char *out, size_t n)
{
    if (dbus_message_iter_get_arg_type(v) != DBUS_TYPE_STRUCT)
        return;
    DBusMessageIter st;
    dbus_message_iter_recurse(v, &st);
    for (int i = 0; i < 2; i++)
        dbus_message_iter_next(&st);
    char t[256] = "";
    string_of(&st, t, sizeof t);
    if (*t)
        snprintf(out, n, "%s", t);
}

/* a tunnel is there (tun0, wg0 …): the kernel's type for it, 65534. A VPN program that doesn't go through
 * NetworkManager tells nobody that it's connected */
static int tunnel_up(void)
{
    DIR *d = opendir("/sys/class/net");
    struct dirent *e;
    int up = 0;
    while (d && !up && (e = readdir(d))) {
        char p[320], v[16] = "";
        snprintf(p, sizeof p, "/sys/class/net/%s/type", e->d_name);
        FILE *f = e->d_name[0] != '.' ? fopen(p, "re") : NULL;
        if (f) {
            up = fgets(v, sizeof v, f) && atoi(v) == 65534;
            fclose(f);
        }
    }
    if (d)
        closedir(d);
    return up;
}

static void read_props(SxApp *app, DBusMessage *r, TrayItem *t, int icon_px)
{
    DBusMessageIter it, dict, entry, var;
    char tip[256] = "";
    /* a{sv} exactly: the key below is taken as a string without asking (a{tv} made it a pointer of
     * the program's choosing) */
    if (!dbus_message_has_signature(r, "a{sv}") || !dbus_message_iter_init(r, &it))
        return;
    dbus_message_iter_recurse(&it, &dict);
    while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        const char *key;
        dbus_message_iter_recurse(&dict, &entry);
        dbus_message_iter_get_basic(&entry, &key);
        dbus_message_iter_next(&entry);
        dbus_message_iter_recurse(&entry, &var);
        if (!strcmp(key, "Id"))
            string_of(&var, t->id, sizeof t->id);
        else if (!strcmp(key, "Title"))
            string_of(&var, t->title, sizeof t->title);
        else if (!strcmp(key, "Status"))
            string_of(&var, t->status, sizeof t->status);
        else if (!strcmp(key, "SlynxClass"))
            string_of(&var, t->wm_class, sizeof t->wm_class);
        else if (!strcmp(key, "IconName"))
            string_of(&var, t->icon_name, sizeof t->icon_name);
        else if (!strcmp(key, "IconThemePath"))
            string_of(&var, t->theme_path, sizeof t->theme_path);
        else if (!strcmp(key, "Menu"))
            string_of(&var, t->menu, sizeof t->menu);
        else if (!strcmp(key, "ItemIsMenu") && dbus_message_iter_get_arg_type(&var) == DBUS_TYPE_BOOLEAN) {
            dbus_bool_t b;
            dbus_message_iter_get_basic(&var, &b);
            t->is_menu = b;
        } else if (!strcmp(key, "IconPixmap") && !t->img && (!sx_icons_ours_only() || !strncmp(t->id, "slynx", 5)))
            t->img = pixmap_of(app, &var, icon_px);     /* slynx's own (slynxmail, its Id first): ours already */
        else if (!strcmp(key, "ToolTip"))
            tooltip_title(&var, tip, sizeof tip);
        dbus_message_iter_next(&dict);
    }
    if (!(t->img && !strncmp(t->id, "slynx", 5))) {  /* ours first, by its icon's name, its id, its title;
                                             * not for slynx's own (slynxmail): its pixels are ours, its number on them */
        const char *tries[] = { t->icon_name, t->id, t->title }, *names[] = { t->wm_class, t->id, t->title };
        SxImage *o = NULL;
        for (int i = 0; i < 3 && !o; i++)   /* the one you chose for the program, where it says who it is */
            o = sx_icon_load_chosen(app, names[i], icon_px);
        for (int i = 0; i < 3 && !o; i++)
            o = sx_icon_load_ours(app, !strcasecmp(tries[i], "torguard") && !tunnel_up() ? "torguard-off" : tries[i], icon_px);
        if (o) {                            /* instead of the pixels it sent */
            sx_image_free(t->img);
            t->img = o;
        }
    }
    if (!t->img && *t->icon_name) {         /* by name: the program's own folder, then the icon theme */
        char p[900];
        const char *ext[] = { "svg", "png" };
        for (int i = 0; i < 2 && !t->img && *t->theme_path && !sx_icons_ours_only(); i++) {
            snprintf(p, sizeof p, "%s/%s.%s", t->theme_path, t->icon_name, ext[i]);
            if (access(p, R_OK) == 0)
                t->img = sx_image_load(app, p, icon_px);
        }
        if (!t->img)
            t->img = sx_icon_load(app, t->icon_name, icon_px);
    }
    if (!*t->title && *tip)
        snprintf(t->title, sizeof t->title, "%s", tip);
    if (!t->img && sx_icons_ours_only())    /* none of ours: our letter (or, not drawn yet, the written one) */
        t->img = sx_icon_letter(app, *t->title ? t->title : *t->id ? t->id : t->service, icon_px, NULL);
    if (!strcmp(t->menu, "/"))              /* some say "/" for none */
        *t->menu = 0;
}

int tray_read(SxApp *app, TrayItem *out, int max, int icon_px)
{
    char list[MAX_TRAY][512];
    if (max > MAX_TRAY)
        max = MAX_TRAY;
    int n = registered(list, max);
    DBusConnection *c = bus();
    if (!c || n <= 0)                           /* no session bus (or nothing in the tray): nothing to ask */
        return 0;
    DBusPendingCall *pend[MAX_TRAY] = { 0 };
    const char *iface = ITEM_IFACE;
    for (int i = 0; i < n; i++) {               /* all questions first … */
        memset(&out[i], 0, sizeof out[i]);
        split(list[i], &out[i]);
        if (!names_ok(out[i].service, out[i].path))
            continue;
        DBusMessage *m = dbus_message_new_method_call(out[i].service, out[i].path, "org.freedesktop.DBus.Properties",
                                                      "GetAll");
        dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID);
        dbus_connection_send_with_reply(c, m, &pend[i], TIMEOUT_MS);
        dbus_message_unref(m);
    }
    dbus_connection_flush(c);
    int k = 0;
    for (int i = 0; i < n; i++) {               /* … then the answers */
        if (!pend[i])
            continue;
        dbus_pending_call_block(pend[i]);
        DBusMessage *r = dbus_pending_call_steal_reply(pend[i]);
        dbus_pending_call_unref(pend[i]);
        if (!r)
            continue;
        if (dbus_message_get_type(r) == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
            if (k != i)
                out[k] = out[i];
            read_props(app, r, &out[k], icon_px);
            /* the answer came from its unique name: the one its signals will come from */
            snprintf(out[k].owner, sizeof out[k].owner, "%s", dbus_message_get_sender(r) ? dbus_message_get_sender(r) : "");
            k++;
        }
        dbus_message_unref(r);
    }
    return k;
}

int tray_read_one(SxApp *app, TrayItem *t, int icon_px)
{
    DBusConnection *c = bus();
    if (!c || !names_ok(t->service, t->path))
        return 0;
    DBusMessage *m = dbus_message_new_method_call(t->service, t->path, "org.freedesktop.DBus.Properties", "GetAll");
    const char *iface = ITEM_IFACE;
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, TIMEOUT_MS, NULL);
    dbus_message_unref(m);
    if (!r)
        return 0;
    TrayItem n = { 0 };
    snprintf(n.service, sizeof n.service, "%s", t->service);
    snprintf(n.path, sizeof n.path, "%s", t->path);
    snprintf(n.owner, sizeof n.owner, "%s", t->owner);
    read_props(app, r, &n, icon_px);
    dbus_message_unref(r);
    sx_image_free(t->img);
    *t = n;
    return 1;
}

/* ---- told, not asking ---- */
static void (*ON_LIST)(void);
static void (*ON_ITEM)(const char *owner, const char *path);

static DBusHandlerResult on_signal(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_SIGNAL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *iface = dbus_message_get_interface(m);
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged")) {
        const char *name = NULL;            /* the watcher (slynxnote) came back: its list anew */
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) && name &&
            !strcmp(name, "org.kde.StatusNotifierWatcher") && ON_LIST)
            ON_LIST();
    } else if (iface && !strcmp(iface, "org.kde.StatusNotifierWatcher")) {
        const char *member = dbus_message_get_member(m);
        if (member && strstr(member, "Item") && ON_LIST)     /* …ItemRegistered, …ItemUnregistered */
            ON_LIST();
    } else if (iface && !strcmp(iface, ITEM_IFACE) && ON_ITEM) {
        const char *sender = dbus_message_get_sender(m), *path = dbus_message_get_path(m);
        if (sender && path)
            ON_ITEM(sender, path);
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

int tray_watch(SxApp *app, void (*list)(void), void (*item)(const char *owner, const char *path))
{
    DBusConnection *c = bus();
    if (!c)
        return 0;
    ON_LIST = list;
    ON_ITEM = item;
    dbus_bus_add_match(c, "type='signal',interface='org.kde.StatusNotifierWatcher'", NULL);
    dbus_bus_add_match(c, "type='signal',interface='" ITEM_IFACE "'", NULL);
    dbus_bus_add_match(c, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',"
                          "arg0='org.kde.StatusNotifierWatcher'", NULL);
    dbus_connection_add_filter(c, on_signal, NULL, NULL);
    return sx_dbus_watch(app, c, NULL);
}

void tray_drain(void)
{
    DBusConnection *c = bus();
    if (c)
        while (dbus_connection_dispatch(c) == DBUS_DISPATCH_DATA_REMAINS)
            ;
}

/* a click goes back to the program; we don't wait for its answer */
static void call(const TrayItem *it, const char *method, int x, int y)
{
    DBusConnection *c = bus();
    if (!c || !names_ok(it->service, it->path))
        return;
    DBusMessage *m = dbus_message_new_method_call(it->service, it->path, ITEM_IFACE, method);
    dbus_int32_t px = x, py = y;
    dbus_message_append_args(m, DBUS_TYPE_INT32, &px, DBUS_TYPE_INT32, &py, DBUS_TYPE_INVALID);
    dbus_message_set_no_reply(m, TRUE);
    dbus_connection_send(c, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(c);
}

void tray_activate(const TrayItem *it, int x, int y)
{
    call(it, "Activate", x, y);
}

void tray_secondary(const TrayItem *it, int x, int y)
{
    call(it, "SecondaryActivate", x, y);
}

void tray_context(const TrayItem *it, int x, int y)
{
    call(it, "ContextMenu", x, y);
}

void tray_place(const TrayItem *it, int x, int y)
{
    if (!strncmp(it->id, "xembed-", 7))
        call(it, "Place", x, y);
}

const char *tray_label(const TrayItem *it)
{
    return *it->title ? it->title : *it->id ? it->id : it->service;
}

void tray_free(TrayItem *items, int n)
{
    for (int i = 0; i < n; i++) {
        sx_image_free(items[i].img);
        items[i].img = NULL;
    }
}

/* ---- the program's menu (com.canonical.dbusmenu: Canonical's protocol, our code) ----
 * GetLayout(0, -1, []) gives the whole tree: each entry (id, {label, enabled, visible, type,
 * toggle-type, toggle-state, children-display}, [children]); we build an SxMenu from it, and a
 * choice goes back as Event(id, "clicked"). Labels mark their keyboard letter with _ ("_Quit"):
 * we draw no underline, so it goes. */
#define MAX_PICKS 256
static struct Pick {
    char service[256], path[256];
    dbus_int32_t id;
} PICKS[MAX_PICKS];
static int N_PICKS;
static void (*AFTER)(void);

static void picked(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    struct Pick *p = data;
    DBusConnection *c = bus();
    if (!c || !names_ok(p->service, p->path))
        return;
    DBusMessage *msg = dbus_message_new_method_call(p->service, p->path, "com.canonical.dbusmenu", "Event");
    const char *what = "clicked";
    dbus_uint32_t when = 0;
    DBusMessageIter it, var;
    dbus_message_iter_init_append(msg, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &p->id);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &what);
    dbus_int32_t zero = 0;
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "i", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_INT32, &zero);
    dbus_message_iter_close_container(&it, &var);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_UINT32, &when);
    dbus_message_set_no_reply(msg, TRUE);
    dbus_connection_send(c, msg, NULL);
    dbus_message_unref(msg);
    dbus_connection_flush(c);
    if (AFTER)
        AFTER();
}

static void unmnemonic(const char *in, char *out, size_t n)
{
    size_t k = 0;
    for (const char *s = in; *s && k + 1 < n; s++) {
        if (*s == '_') {
            if (s[1] == '_')
                out[k++] = '_', s++;
            continue;
        }
        out[k++] = *s;
    }
    out[k] = 0;
}

/* one entry's children, into m */
static void fill_menu(SxApp *app, SxMenu *m, DBusMessageIter *children, const TrayItem *t)
{
    while (dbus_message_iter_get_arg_type(children) == DBUS_TYPE_VARIANT) {
        DBusMessageIter var, node, props, e, val, kids;
        dbus_message_iter_recurse(children, &var);
        dbus_message_iter_next(children);
        if (dbus_message_iter_get_arg_type(&var) != DBUS_TYPE_STRUCT)
            continue;
        char *sig = dbus_message_iter_get_signature(&var);   /* (ia{sv}av), dbusmenu's, exactly */
        int good = sig && !strcmp(sig, "(ia{sv}av)");
        dbus_free(sig);
        if (!good)
            continue;
        dbus_message_iter_recurse(&var, &node);
        dbus_int32_t id = 0;
        dbus_message_iter_get_basic(&node, &id);
        dbus_message_iter_next(&node);
        char label[256] = "", type[32] = "", toggle[32] = "", display[32] = "";
        int enabled = 1, visible = 1, state = 0;
        dbus_message_iter_recurse(&node, &props);
        while (dbus_message_iter_get_arg_type(&props) == DBUS_TYPE_DICT_ENTRY) {
            const char *k;
            dbus_message_iter_recurse(&props, &e);
            dbus_message_iter_get_basic(&e, &k);
            dbus_message_iter_next(&e);
            dbus_message_iter_recurse(&e, &val);
            int ty = dbus_message_iter_get_arg_type(&val);
            if (ty == DBUS_TYPE_STRING) {
                const char *s;
                dbus_message_iter_get_basic(&val, &s);
                if (!strcmp(k, "label"))
                    unmnemonic(s, label, sizeof label);
                else if (!strcmp(k, "type"))
                    snprintf(type, sizeof type, "%s", s);
                else if (!strcmp(k, "toggle-type"))
                    snprintf(toggle, sizeof toggle, "%s", s);
                else if (!strcmp(k, "children-display"))
                    snprintf(display, sizeof display, "%s", s);
            } else if (ty == DBUS_TYPE_BOOLEAN) {
                dbus_bool_t b;
                dbus_message_iter_get_basic(&val, &b);
                if (!strcmp(k, "enabled"))
                    enabled = b;
                else if (!strcmp(k, "visible"))
                    visible = b;
            } else if (ty == DBUS_TYPE_INT32 && !strcmp(k, "toggle-state")) {
                dbus_int32_t v;
                dbus_message_iter_get_basic(&val, &v);
                state = v == 1;
            }
            dbus_message_iter_next(&props);
        }
        dbus_message_iter_next(&node);
        if (!visible)
            continue;
        if (!strcmp(type, "separator")) {
            sx_menu_add_separator(m);
            continue;
        }
        int has_kids = 0;
        if (dbus_message_iter_get_arg_type(&node) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&node, &kids);
            has_kids = dbus_message_iter_get_arg_type(&kids) == DBUS_TYPE_VARIANT;
        }
        if (has_kids || !strcmp(display, "submenu")) {
            SxMenu *sub = sx_menu_new(app);
            if (has_kids)
                fill_menu(app, sub, &kids, t);
            sx_menu_add_sub(m, label, sub);
        } else {
            struct Pick *p = N_PICKS < MAX_PICKS ? &PICKS[N_PICKS++] : NULL;
            if (p) {
                snprintf(p->service, sizeof p->service, "%s", t->service);
                snprintf(p->path, sizeof p->path, "%s", t->menu);
                p->id = id;
            }
            if (*toggle)
                sx_menu_add_check(m, label, state, p ? picked : NULL, p);
            else
                sx_menu_add(m, label, p ? picked : NULL, p);
        }
        if (!enabled)
            sx_menu_disable(m, sx_menu_count(m) - 1);
    }
}

SxMenu *tray_menu(SxApp *app, const TrayItem *t, void (*after)(void))
{
    AFTER = after;
    DBusConnection *c = bus();
    if (!c || !*t->menu || !names_ok(t->service, t->menu))
        return NULL;
    /* "about to show": some programs fill their menu only now */
    DBusMessage *m = dbus_message_new_method_call(t->service, t->menu, "com.canonical.dbusmenu", "AboutToShow");
    dbus_int32_t root = 0, depth = -1;
    dbus_message_append_args(m, DBUS_TYPE_INT32, &root, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, TIMEOUT_MS, NULL);
    dbus_message_unref(m);
    if (r)
        dbus_message_unref(r);
    m = dbus_message_new_method_call(t->service, t->menu, "com.canonical.dbusmenu", "GetLayout");
    DBusMessageIter it, names;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &root);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_INT32, &depth);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "s", &names);
    dbus_message_iter_close_container(&it, &names);
    r = dbus_connection_send_with_reply_and_block(c, m, TIMEOUT_MS, NULL);
    dbus_message_unref(m);
    if (!r)
        return NULL;
    SxMenu *menu = NULL;
    DBusMessageIter rit, layout, kids;
    if (dbus_message_iter_init(r, &rit) && dbus_message_iter_get_arg_type(&rit) == DBUS_TYPE_UINT32) {
        dbus_message_iter_next(&rit);                   /* the revision */
        if (dbus_message_iter_get_arg_type(&rit) == DBUS_TYPE_STRUCT) {
            dbus_message_iter_recurse(&rit, &layout);  /* (id, props, children) of the root */
            dbus_message_iter_next(&layout);
            dbus_message_iter_next(&layout);
            if (dbus_message_iter_get_arg_type(&layout) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&layout, &kids);
                N_PICKS = 0;
                menu = sx_menu_new(app);
                fill_menu(app, menu, &kids, t);
                if (!sx_menu_count(menu)) {
                    sx_menu_free(menu);
                    menu = NULL;
                }
            }
        }
    }
    dbus_message_unref(r);
    return menu;
}
