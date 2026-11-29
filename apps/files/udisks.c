/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Sticks, disks, SD cards and discs straight from udisks2 (the system bus), as millerX 0.9.0 does it,
 * but with plain libdbus: no GLib.
 *
 * udisks2 is what every desktop's tray asks; talking to it directly gives what the stick-shift way
 * needs: what arrived, mount it, where it went, unmount (which writes out what is left), lock, switch
 * off, safe to remove. Its own signals keep the picture up to date: nothing is polled. Without
 * udisks2 (no udisksd) computer.c works with lsblk and udisksctl as before.
 *
 * Shown: every device with a file system or an encrypted (LUKS) container that udisks2 doesn't ask
 * us to hide, except the system's own devices while they are mounted (those come from the mount
 * table). An unlocked container is shown as its cleartext device. */
#define _GNU_SOURCE
#include "files.h"
#include "ops.h"
#include <dbus/dbus.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <time.h>
#include <unistd.h>

#define UD "org.freedesktop.UDisks2"
#define UD_PATH "/org/freedesktop/UDisks2"
#define UD_BLOCK UD ".Block"
#define UD_FS UD ".Filesystem"
#define UD_CRYPT UD ".Encrypted"
#define UD_DRIVE UD ".Drive"
#define UD_LOOP UD ".Loop"
#define PATH_LEN 192

/* what we know of one udisks2 object (a block device or a drive) */
typedef struct {
    char path[PATH_LEN];
    int block, fs, crypt, loop, drive;                  /* which interfaces it has */
    char dev[128], pdev[128], label[128], hintname[128], idtype[48];
    char drive_path[PATH_LEN], backing[PATH_LEN], clear[PATH_LEN];
    char mount[1024];
    int ignore, system, hauto;
    unsigned long long size;
    /* a drive */
    int removable, media_removable, ejectable, can_poweroff, optical;
    char bus[32];
} Obj;

static SxApp *APP;
static DBusConnection *BUS;
static Obj *OBJ;
static int NOBJ, CAP;
static int HAVE;                    /* udisks2 is there and we have its list */
static int DOWN = 1;                /* udisks2 not there (yet): what it lists when it comes isn't news */
static long long SETTLE_UNTIL;      /* just came (back): stragglers aren't news either */
static char **KNOWN;                /* object paths already seen as devices: not "arrived" again */
static int NKNOWN;
static int CHANGE_TIMER;
static void (*ON_CHANGE)(void);
static void (*ON_ARRIVAL)(const UdRow *r);

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* ---- the picture ------------------------------------------------------------------------------ */
static Obj *find(const char *path)
{
    for (int i = 0; path && *path && i < NOBJ; i++)
        if (!strcmp(OBJ[i].path, path))
            return &OBJ[i];
    return NULL;
}

static Obj *get(const char *path)
{
    Obj *o = find(path);
    if (o)
        return o;
    if (NOBJ == CAP) {
        int nc = CAP ? CAP * 2 : 32;
        Obj *n = realloc(OBJ, sizeof *OBJ * (size_t) nc);
        if (!n)
            return NULL;
        OBJ = n, CAP = nc;
    }
    o = &OBJ[NOBJ++];
    memset(o, 0, sizeof *o);
    snprintf(o->path, sizeof o->path, "%s", path);
    return o;
}

static void forget(const char *path)
{
    Obj *o = find(path);
    if (o)
        *o = OBJ[--NOBJ];
}

static int known(const char *path)
{
    for (int i = 0; i < NKNOWN; i++)
        if (!strcmp(KNOWN[i], path))
            return 1;
    return 0;
}

static void know(const char *path)
{
    if (known(path))
        return;
    char **n = realloc(KNOWN, sizeof *KNOWN * (size_t) (NKNOWN + 1));
    if (!n)
        return;
    KNOWN = n;
    KNOWN[NKNOWN++] = strdup(path);
}

static void unknow(const char *path)
{
    for (int i = 0; i < NKNOWN; i++)
        if (!strcmp(KNOWN[i], path)) {
            free(KNOWN[i]);
            KNOWN[i] = KNOWN[--NKNOWN];
            return;
        }
}

static void unknow_all(void)
{
    for (int i = 0; i < NKNOWN; i++)
        free(KNOWN[i]);
    NKNOWN = 0;
}

/* ---- reading D-Bus values ----------------------------------------------------------------------- */
/* a byte string (ay) into out; it ends at its first zero */
static void bytes(DBusMessageIter *v, char *out, size_t n)
{
    out[0] = 0;
    if (dbus_message_iter_get_arg_type(v) != DBUS_TYPE_ARRAY ||
        dbus_message_iter_get_element_type(v) != DBUS_TYPE_BYTE)
        return;
    DBusMessageIter a;
    dbus_message_iter_recurse(v, &a);
    const char *p = NULL;
    int len = 0;
    dbus_message_iter_get_fixed_array(&a, &p, &len);
    if (p && len > 0)
        snprintf(out, n, "%.*s", len, p);
}

static void str(DBusMessageIter *v, char *out, size_t n)
{
    int t = dbus_message_iter_get_arg_type(v);
    const char *s = NULL;
    if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH)
        dbus_message_iter_get_basic(v, &s);
    snprintf(out, n, "%s", s && strcmp(s, "/") ? s : "");      /* "/": no object */
}

static int boolean(DBusMessageIter *v)
{
    dbus_bool_t b = 0;
    if (dbus_message_iter_get_arg_type(v) == DBUS_TYPE_BOOLEAN)
        dbus_message_iter_get_basic(v, &b);
    return b != 0;
}

/* one property of one interface */
static void prop(Obj *o, const char *iface, const char *name, DBusMessageIter *v)
{
    if (!strcmp(iface, UD_BLOCK)) {
        if (!strcmp(name, "Device"))
            bytes(v, o->dev, sizeof o->dev);
        else if (!strcmp(name, "PreferredDevice"))
            bytes(v, o->pdev, sizeof o->pdev);
        else if (!strcmp(name, "IdLabel"))
            str(v, o->label, sizeof o->label);
        else if (!strcmp(name, "HintName"))
            str(v, o->hintname, sizeof o->hintname);
        else if (!strcmp(name, "IdType"))
            str(v, o->idtype, sizeof o->idtype);
        else if (!strcmp(name, "Drive"))
            str(v, o->drive_path, sizeof o->drive_path);
        else if (!strcmp(name, "CryptoBackingDevice"))
            str(v, o->backing, sizeof o->backing);
        else if (!strcmp(name, "HintIgnore"))
            o->ignore = boolean(v);
        else if (!strcmp(name, "HintSystem"))
            o->system = boolean(v);
        else if (!strcmp(name, "HintAuto"))
            o->hauto = boolean(v);
        else if (!strcmp(name, "Size") && dbus_message_iter_get_arg_type(v) == DBUS_TYPE_UINT64) {
            dbus_uint64_t s;
            dbus_message_iter_get_basic(v, &s);
            o->size = s;
        }
    } else if (!strcmp(iface, UD_FS) && !strcmp(name, "MountPoints")) {
        o->mount[0] = 0;                                /* aay: the first one */
        if (dbus_message_iter_get_arg_type(v) == DBUS_TYPE_ARRAY) {
            DBusMessageIter a;
            dbus_message_iter_recurse(v, &a);
            if (dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_ARRAY)
                bytes(&a, o->mount, sizeof o->mount);
        }
    } else if (!strcmp(iface, UD_CRYPT) && !strcmp(name, "CleartextDevice")) {
        str(v, o->clear, sizeof o->clear);
    } else if (!strcmp(iface, UD_DRIVE)) {
        if (!strcmp(name, "Removable"))
            o->removable = boolean(v);
        else if (!strcmp(name, "MediaRemovable"))
            o->media_removable = boolean(v);
        else if (!strcmp(name, "Ejectable"))
            o->ejectable = boolean(v);
        else if (!strcmp(name, "CanPowerOff"))
            o->can_poweroff = boolean(v);
        else if (!strcmp(name, "Optical"))
            o->optical = boolean(v);
        else if (!strcmp(name, "ConnectionBus"))
            str(v, o->bus, sizeof o->bus);
    }
}

/* a{sv} of one interface */
static void props(Obj *o, const char *iface, DBusMessageIter *dict)
{
    if (dbus_message_iter_get_arg_type(dict) != DBUS_TYPE_ARRAY)
        return;
    DBusMessageIter e;
    dbus_message_iter_recurse(dict, &e);
    while (dbus_message_iter_get_arg_type(&e) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter kv, v;
        const char *name;
        dbus_message_iter_recurse(&e, &kv);
        dbus_message_iter_get_basic(&kv, &name);
        dbus_message_iter_next(&kv);
        dbus_message_iter_recurse(&kv, &v);
        prop(o, iface, name, &v);
        dbus_message_iter_next(&e);
    }
}

static void has(Obj *o, const char *iface, int on)
{
    if (!strcmp(iface, UD_BLOCK))
        o->block = on;
    else if (!strcmp(iface, UD_FS)) {
        o->fs = on;
        if (!on)
            o->mount[0] = 0;
    } else if (!strcmp(iface, UD_CRYPT)) {
        o->crypt = on;
        if (!on)
            o->clear[0] = 0;
    } else if (!strcmp(iface, UD_LOOP))
        o->loop = on;
    else if (!strcmp(iface, UD_DRIVE))
        o->drive = on;
}

/* a{sa{sv}}: an object's interfaces with their properties */
static void interfaces(Obj *o, DBusMessageIter *ifaces)
{
    if (dbus_message_iter_get_arg_type(ifaces) != DBUS_TYPE_ARRAY)
        return;
    DBusMessageIter e;
    dbus_message_iter_recurse(ifaces, &e);
    while (dbus_message_iter_get_arg_type(&e) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter kv;
        const char *iface;
        dbus_message_iter_recurse(&e, &kv);
        dbus_message_iter_get_basic(&kv, &iface);
        dbus_message_iter_next(&kv);
        has(o, iface, 1);
        props(o, iface, &kv);
        dbus_message_iter_next(&e);
    }
}

/* ---- what a device is -------------------------------------------------------------------------- */
static int state_of(const Obj *o)
{
    if (!o->block || o->ignore)
        return UD_SKIP;
    if (o->crypt)
        return *o->clear ? UD_SKIP : UD_LOCKED;         /* unlocked: its cleartext device is shown */
    if (!o->fs)
        return UD_SKIP;                                 /* a whole disk, swap, a partition table … */
    return *o->mount ? UD_MOUNTED : UD_UNMOUNTED;
}

static const Obj *backing_of(const Obj *o)
{
    return *o->backing ? find(o->backing) : NULL;
}

static const char *drive_of(const Obj *o)
{
    if (*o->drive_path)
        return o->drive_path;
    const Obj *b = backing_of(o);
    return b ? b->drive_path : "";
}

static int is_system(const Obj *o)
{
    const Obj *b = backing_of(o);
    return (b ? b : o)->system;
}

/* does anything on that drive hold the running system (Linux started from a USB disk)? */
static int drive_holds_system(const char *drive)
{
    static const char *const SYS[] = { "/", "/usr", "/var", "/home", "/boot", "/boot/efi", "/opt", "/tmp", NULL };
    for (int i = 0; i < NOBJ; i++) {
        const Obj *o = &OBJ[i];
        if (!o->fs || !*o->mount || strcmp(drive_of(o), drive))
            continue;
        for (int k = 0; SYS[k]; k++)
            if (!strcmp(o->mount, SYS[k]))
                return 1;
    }
    return 0;
}

/* can it be taken away: a stick, a card, a disc, a USB disk, a mounted image; never the system's drive */
static int removable(const Obj *o)
{
    if (o->loop)
        return 1;
    const char *d = drive_of(o);
    const Obj *dr = *d ? find(d) : NULL;
    if (!dr || drive_holds_system(d))
        return 0;
    return dr->removable || dr->media_removable || dr->ejectable || dr->can_poweroff || !strcmp(dr->bus, "usb");
}

/* the device as people know it: /dev/sdb1, also for an unlocked container (not /dev/dm-0) */
static const char *dev_name(const Obj *o)
{
    const Obj *b = backing_of(o);
    const Obj *x = b ? b : o;
    return *x->pdev ? x->pdev : x->dev;
}

static void row_of(const Obj *o, UdRow *r)
{
    memset(r, 0, sizeof *r);
    snprintf(r->obj, sizeof r->obj, "%s", o->path);
    r->state = state_of(o);
    r->system = is_system(o);
    r->removable = removable(o);
    r->automount = o->hauto;
    snprintf(r->dev, sizeof r->dev, "%s", dev_name(o));
    snprintf(r->real_dev, sizeof r->real_dev, "%s", o->dev);
    const Obj *b = backing_of(o);
    if (b)                                              /* TRANSLATORS: a file system, e.g. "ext4, encrypted" */
        snprintf(r->fs, sizeof r->fs, _("%s, encrypted"), *o->idtype ? o->idtype : "?");
    else
        snprintf(r->fs, sizeof r->fs, "%s", o->idtype);
    snprintf(r->mount, sizeof r->mount, "%s", o->mount);
    char size[32];
    human_size(size, sizeof size, (long long) o->size);
    snprintf(r->size, sizeof r->size, "%s", size);
    if (*o->label)
        snprintf(r->name, sizeof r->name, "%s", o->label);
    else if (*o->hintname)
        snprintf(r->name, sizeof r->name, "%s", o->hintname);
    else if (r->state == UD_LOCKED)                     /* TRANSLATORS: "8.0 GB Encrypted": a nameless device */
        snprintf(r->name, sizeof r->name, _("%s Encrypted"), size);
    else                                                /* TRANSLATORS: "8.0 GB Volume": a nameless device */
        snprintf(r->name, sizeof r->name, _("%s Volume"), size);
}

int ud_ready(void)
{
    return HAVE;
}

static int by_dev(const void *a, const void *b)
{
    return strcmp(((const UdRow *) a)->dev, ((const UdRow *) b)->dev);
}

int ud_rows(UdRow **out)
{
    *out = NULL;
    if (!HAVE)
        return 0;
    int n = 0;
    for (int i = 0; i < NOBJ; i++) {
        int st = state_of(&OBJ[i]);
        if (st == UD_SKIP || (st == UD_MOUNTED && is_system(&OBJ[i])))
            continue;                                   /* the system's own: from the mount table */
        UdRow *v = realloc(*out, sizeof **out * (size_t) (n + 1));
        if (!v)
            break;
        *out = v;
        row_of(&OBJ[i], &v[n++]);
    }
    qsort(*out, (size_t) n, sizeof **out, by_dev);
    return n;
}

int ud_row(const char *obj, UdRow *r)
{
    const Obj *o = find(obj);
    if (!o)
        return 0;
    row_of(o, r);
    return 1;
}

/* ---- telling main.c --------------------------------------------------------------------------- */
static void change_now(SxApp *a, void *d)
{
    (void) a; (void) d;
    CHANGE_TIMER = 0;
    if (ON_CHANGE)
        ON_CHANGE();
}

static void changed(void)
{
    if (!CHANGE_TIMER && APP)
        CHANGE_TIMER = sx_after(APP, 150, change_now, NULL);
}

/* seen for the first time: a stick (or card, disc …) just arrived. Only a new device or a new file
 * system on one (a disc put in) is news; a change of state (locked, unmounted) is not. */
static void check(const Obj *o, int announce)
{
    if (state_of(o) == UD_SKIP || known(o->path))
        return;
    know(o->path);
    if (!announce || DOWN || now_ms() < SETTLE_UNTIL || is_system(o) || *o->backing)
        return;                                         /* (an unlocked container: we know the stick) */
    if (ON_ARRIVAL) {
        UdRow r;
        row_of(o, &r);
        ON_ARRIVAL(&r);
    }
}

/* ---- the list, and udisks2's signals ---------------------------------------------------------- */
static void managed_reply(DBusPendingCall *p, void *data)
{
    (void) data;
    DBusMessage *m = dbus_pending_call_steal_reply(p);
    dbus_pending_call_unref(p);
    if (!m)
        return;
    if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        NOBJ = 0;
        DBusMessageIter it, e;
        dbus_message_iter_init(m, &it);
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
            dbus_message_iter_recurse(&it, &e);
            while (dbus_message_iter_get_arg_type(&e) == DBUS_TYPE_DICT_ENTRY) {
                DBusMessageIter kv;
                const char *path;
                dbus_message_iter_recurse(&e, &kv);
                dbus_message_iter_get_basic(&kv, &path);
                dbus_message_iter_next(&kv);
                Obj *o = get(path);
                if (o)
                    interfaces(o, &kv);
                dbus_message_iter_next(&e);
            }
        }
        for (int i = 0; i < NOBJ; i++)
            check(&OBJ[i], 0);                          /* there before us (or before it came back) */
        HAVE = 1;
        DOWN = 0;
        SETTLE_UNTIL = now_ms() + 3000;                 /* stragglers after a (re)start */
        changed();
    }
    dbus_message_unref(m);
}

static void ask_list(void)
{
    DBusMessage *m = dbus_message_new_method_call(UD, UD_PATH, "org.freedesktop.DBus.ObjectManager",
                                                  "GetManagedObjects");
    DBusPendingCall *p = NULL;
    if (m && dbus_connection_send_with_reply(BUS, m, &p, 10000) && p)
        dbus_pending_call_set_notify(p, managed_reply, NULL, NULL);
    if (m)
        dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

static DBusHandlerResult filter(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_SIGNAL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *iface = dbus_message_get_interface(m), *member = dbus_message_get_member(m);
    if (!iface || !member)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    DBusMessageIter it;
    if (!strcmp(iface, "org.freedesktop.DBus") && !strcmp(member, "NameOwnerChanged") &&
        dbus_message_get_sender(m) && !strcmp(dbus_message_get_sender(m), "org.freedesktop.DBus")) {    /* the bus itself (the match says so too) */
        const char *name = NULL, *old = NULL, *now = NULL;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &now,
                                  DBUS_TYPE_INVALID) && name && !strcmp(name, UD)) {
            if (!now || !*now) {                        /* udisks2 went away: nothing is known now */
                HAVE = 0;
                DOWN = 1;
                NOBJ = 0;
                unknow_all();
                changed();
            } else {
                ask_list();                             /* back: its list, none of it news */
            }
        }
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (!HAVE)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (!strcmp(iface, "org.freedesktop.DBus.ObjectManager") && dbus_message_iter_init(m, &it) &&
        dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_OBJECT_PATH) {
        const char *path;
        dbus_message_iter_get_basic(&it, &path);
        dbus_message_iter_next(&it);
        if (!strcmp(member, "InterfacesAdded")) {
            Obj *o = get(path);
            if (o) {
                interfaces(o, &it);
                check(o, 1);                            /* also a disc put in: its file system came */
            }
        } else if (!strcmp(member, "InterfacesRemoved")) {
            Obj *o = find(path);
            if (o && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
                DBusMessageIter a;
                dbus_message_iter_recurse(&it, &a);
                while (dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRING) {
                    const char *gone;
                    dbus_message_iter_get_basic(&a, &gone);
                    has(o, gone, 0);
                    dbus_message_iter_next(&a);
                }
                if (!o->block && !o->drive) {           /* nothing of it left */
                    unknow(path);
                    forget(path);
                } else if (state_of(o) == UD_SKIP) {
                    unknow(path);                       /* a disc taken out: the next one is news */
                }
            }
        }
        changed();
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    if (!strcmp(iface, "org.freedesktop.DBus.Properties") && !strcmp(member, "PropertiesChanged") &&
        dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) {
        const char *path = dbus_message_get_path(m), *which;
        Obj *o = path ? find(path) : NULL;
        if (o) {
            dbus_message_iter_get_basic(&it, &which);
            dbus_message_iter_next(&it);
            props(o, which, &it);
            check(o, 0);                                /* locked again, say: known now, but no news */
            changed();
        }
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void lost(SxApp *a)
{
    (void) a;
    HAVE = 0;
    DOWN = 1;
    NOBJ = 0;
    BUS = NULL;
    changed();
}

int ud_start(SxApp *app, void (*on_change)(void), void (*on_arrival)(const UdRow *r))
{
    if (BUS)
        return 1;
    APP = app;
    ON_CHANGE = on_change;
    ON_ARRIVAL = on_arrival;
    DBusError err;
    dbus_error_init(&err);
    BUS = dbus_bus_get_private(DBUS_BUS_SYSTEM, &err);
    if (!BUS) {
        dbus_error_free(&err);
        return 0;
    }
    dbus_connection_set_exit_on_disconnect(BUS, FALSE);
    dbus_bus_add_match(BUS, "type='signal',sender='" UD "',interface='org.freedesktop.DBus.ObjectManager',"
                       "path='" UD_PATH "'", NULL);
    dbus_bus_add_match(BUS, "type='signal',sender='" UD "',interface='org.freedesktop.DBus.Properties',"
                       "member='PropertiesChanged',path_namespace='" UD_PATH "'", NULL);
    dbus_bus_add_match(BUS, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                       "member='NameOwnerChanged',arg0='" UD "'", NULL);
    dbus_connection_add_filter(BUS, filter, NULL, NULL);
    if (!sx_dbus_watch(app, BUS, lost)) {
        dbus_connection_close(BUS);
        dbus_connection_unref(BUS);
        BUS = NULL;
        return 0;
    }
    if (dbus_bus_name_has_owner(BUS, UD, NULL))
        ask_list();                                     /* else: when it starts (NameOwnerChanged) */
    return 1;
}

/* ---- calls ------------------------------------------------------------------------------------ */
/* udisks2's error, said the way people understand it */
static void explain(DBusMessage *m, char *out, size_t n)
{
    const char *name = dbus_message_get_error_name(m), *text = NULL;
    dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &text, DBUS_TYPE_INVALID);
    if (name && !strcmp(name, UD ".Error.DeviceBusy"))
        snprintf(out, n, "%s", _("Something still uses it (a program, or a terminal open in it). Close that and try again."));
    else if (name && !strncmp(name, UD ".Error.NotAuthorized", strlen(UD ".Error.NotAuthorized")))
        snprintf(out, n, _("Not allowed: %s"), text ? text : name);
    else if (name && !strcmp(name, UD ".Error.Failed") && text && strstr(text, "passphrase"))
        snprintf(out, n, "%s", _("Wrong passphrase."));
    else
        snprintf(out, n, "%s", text ? text : name ? name : "?");
}

static int error_is(DBusMessage *m, const char *what)
{
    const char *name = dbus_message_get_error_name(m);
    return name && !strcmp(name, what);
}

static void put_options(DBusMessageIter *it)
{
    DBusMessageIter d;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "{sv}", &d);
    dbus_message_iter_close_container(it, &d);
}

/* object, interface, method, an optional string first, then the options (a{sv}) */
static DBusMessage *call_new(const char *path, const char *iface, const char *method, const char *first)
{
    DBusMessage *m = dbus_message_new_method_call(UD, path, iface, method);
    if (!m)
        return NULL;
    dbus_message_set_allow_interactive_authorization(m, TRUE);     /* polkit may ask for a password */
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    if (first)
        dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &first);
    put_options(&it);
    return m;
}

typedef struct {
    UdDone done;
    void *data;
    char steps[8][3][PATH_LEN];     /* path, interface, method; run one after the other */
    int n, next;
    char clear[PATH_LEN];           /* mounting: the device to mount (after unlocking) */
    int tries;
    char result[1024];
} Op;

static void op_finish(Op *op, const char *err)
{
    if (op->done)
        op->done(err ? NULL : op->result, err, op->data);
    free(op);
}

static int send(DBusMessage *m, DBusPendingCallNotifyFunction cb, Op *op)
{
    DBusPendingCall *p = NULL;
    /* no time limit: unmounting writes out what is left (minutes on a slow stick), polkit may ask */
    int ok = m && BUS && dbus_connection_send_with_reply(BUS, m, &p, DBUS_TIMEOUT_INFINITE) && p;
    if (ok)
        dbus_pending_call_set_notify(p, cb, op, NULL);
    if (m)
        dbus_message_unref(m);
    if (BUS)
        dbus_connection_flush(BUS);
    return ok;
}

/* ---- unmounting, locking, switching off: steps ---- */
static void run_steps(Op *op);

static void step_done(DBusPendingCall *p, void *data)
{
    Op *op = data;
    DBusMessage *m = dbus_pending_call_steal_reply(p);
    dbus_pending_call_unref(p);
    if (m && dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_ERROR &&
        !error_is(m, UD ".Error.NotMounted") && !error_is(m, UD ".Error.NotLocked") &&
        !error_is(m, UD ".Error.AlreadyUnmounting")) {  /* already done by somebody else: fine */
        char why[512];
        explain(m, why, sizeof why);
        dbus_message_unref(m);
        op_finish(op, why);
        return;
    }
    if (m)
        dbus_message_unref(m);
    run_steps(op);
}

static void run_steps(Op *op)
{
    if (op->next >= op->n) {
        op_finish(op, NULL);
        return;
    }
    char (*s)[PATH_LEN] = op->steps[op->next++];
    if (!send(call_new(s[0], s[1], s[2], NULL), step_done, op))
        op_finish(op, _("udisks2 isn't there any more."));
}

static void add_step(Op *op, const char *path, const char *iface, const char *method)
{
    if (op->n >= 8)
        return;
    snprintf(op->steps[op->n][0], PATH_LEN, "%s", path);
    snprintf(op->steps[op->n][1], PATH_LEN, "%s", iface);
    snprintf(op->steps[op->n][2], PATH_LEN, "%s", method);
    op->n++;
}

static void add_unmount(Op *op, const Obj *o)
{
    if (o->fs && *o->mount)
        add_step(op, o->path, UD_FS, "Unmount");
}

void ud_unmount(const char *obj, int remove, UdDone done, void *data)
{
    Op *op = calloc(1, sizeof *op);
    if (!op)
        return;
    op->done = done, op->data = data;
    const Obj *o = find(obj);
    if (!HAVE || !o) {
        op_finish(op, _("It isn't there any more."));
        return;
    }
    if (!remove) {
        add_unmount(op, o);
        if (*o->backing)                                /* an encrypted stick: locked again */
            add_step(op, o->backing, UD_CRYPT, "Lock");
        run_steps(op);
        return;
    }
    char drive[PATH_LEN];
    snprintf(drive, sizeof drive, "%s", drive_of(o));
    if (*drive && drive_holds_system(drive)) {
        op_finish(op, _("The system runs from this disk: it can't be switched off."));
        return;
    }
    if (*drive) {
        /* everything on the same drive: unmount all of it, lock what was unlocked, then switch it off */
        for (int i = 0; i < NOBJ; i++)
            if (OBJ[i].block && !strcmp(drive_of(&OBJ[i]), drive))
                add_unmount(op, &OBJ[i]);
        for (int i = 0; i < NOBJ; i++)
            if (OBJ[i].crypt && *OBJ[i].clear && !strcmp(OBJ[i].drive_path, drive))
                add_step(op, OBJ[i].path, UD_CRYPT, "Lock");
        const Obj *dr = find(drive);
        if (dr && dr->can_poweroff)
            add_step(op, drive, UD_DRIVE, "PowerOff");
        else if (dr && dr->ejectable)
            add_step(op, drive, UD_DRIVE, "Eject");
    } else {                                            /* a mounted image: unmount, let go of the loop device */
        add_unmount(op, o);
        const Obj *b = backing_of(o), *loop = b ? b : o;
        if (b)
            add_step(op, b->path, UD_CRYPT, "Lock");
        if (loop->loop)
            add_step(op, loop->path, UD_LOOP, "Delete");
    }
    run_steps(op);
}

/* every place a removal will unmount (so the window can step out first); n at most */
int ud_mounts_on_drive(const char *obj, int remove, char (*out)[1024], int n)
{
    const Obj *o = find(obj);
    if (!o)
        return 0;
    const char *drive = remove ? drive_of(o) : "";
    int k = 0;
    for (int i = 0; i < NOBJ && k < n; i++) {
        const Obj *x = &OBJ[i];
        if (!x->fs || !*x->mount)
            continue;
        if (*drive ? !strcmp(drive_of(x), drive) : x == o)
            snprintf(out[k++], 1024, "%s", x->mount);
    }
    return k;
}

/* ---- mounting (unlocking first) ---- */
static void mount_clear(Op *op);

static void mount_retry(SxApp *a, void *data)
{
    (void) a;
    mount_clear(data);
}

static void mounted(DBusPendingCall *p, void *data)
{
    Op *op = data;
    DBusMessage *m = dbus_pending_call_steal_reply(p);
    dbus_pending_call_unref(p);
    if (!m) {
        op_finish(op, _("udisks2 didn't answer."));
        return;
    }
    if (dbus_message_get_type(m) == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        const char *where = NULL;
        dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &where, DBUS_TYPE_INVALID);
        snprintf(op->result, sizeof op->result, "%s", where ? where : "");
        dbus_message_unref(m);
        op_finish(op, NULL);
        return;
    }
    if (error_is(m, UD ".Error.AlreadyMounted")) {
        const Obj *o = find(op->clear);
        snprintf(op->result, sizeof op->result, "%s", o ? o->mount : "");
        dbus_message_unref(m);
        op_finish(op, NULL);
        return;
    }
    /* just unlocked: udisks2 may not know the file system on it yet; ask again a few times */
    if ((error_is(m, DBUS_ERROR_UNKNOWN_METHOD) || error_is(m, DBUS_ERROR_UNKNOWN_INTERFACE) ||
         error_is(m, DBUS_ERROR_UNKNOWN_OBJECT)) && op->tries++ < 25) {
        dbus_message_unref(m);
        sx_after(APP, 200, mount_retry, op);
        return;
    }
    char why[512];
    explain(m, why, sizeof why);
    dbus_message_unref(m);
    op_finish(op, why);
}

static void mount_clear(Op *op)
{
    if (!send(call_new(op->clear, UD_FS, "Mount", NULL), mounted, op))
        op_finish(op, _("udisks2 isn't there any more."));
}

static void unlocked(DBusPendingCall *p, void *data)
{
    Op *op = data;
    DBusMessage *m = dbus_pending_call_steal_reply(p);
    dbus_pending_call_unref(p);
    if (!m || dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        char why[512] = "";
        if (m)
            explain(m, why, sizeof why);
        if (m)
            dbus_message_unref(m);
        op_finish(op, *why ? why : _("udisks2 didn't answer."));
        return;
    }
    const char *clear = NULL;
    dbus_message_get_args(m, NULL, DBUS_TYPE_OBJECT_PATH, &clear, DBUS_TYPE_INVALID);
    snprintf(op->clear, sizeof op->clear, "%s", clear ? clear : "");
    dbus_message_unref(m);
    know(op->clear);                                    /* ours: not a new stick */
    mount_clear(op);
}

typedef struct {
    Op *op;
    char obj[PATH_LEN];
} Ask;

static void passphrase_given(int button, const char *text, int ticked, void *data)
{
    (void) ticked;
    Ask *a = data;
    Op *op = a->op;
    /* the window waited for you: the stick may be gone meanwhile; go on by its path, if it's there */
    const Obj *o = find(a->obj);
    if (button != 1) {
        op_finish(op, "");                              /* cancelled: nothing to say */
    } else if (!o || state_of(o) != UD_LOCKED) {
        op_finish(op, _("It isn't there any more."));
    } else {
        /* the passphrase goes into the message and out on the bus; ask.c wipes the field's copies */
        if (!send(call_new(a->obj, UD_CRYPT, "Unlock", text), unlocked, op))
            op_finish(op, _("udisks2 isn't there any more."));
    }
    free(a);
}

void ud_mount(SxWindow *parent, const char *obj, UdDone done, void *data)
{
    Op *op = calloc(1, sizeof *op);
    if (!op)
        return;
    op->done = done, op->data = data;
    const Obj *o = find(obj);
    int st = HAVE && o ? state_of(o) : UD_SKIP;
    if (st == UD_SKIP) {
        op_finish(op, _("It isn't there any more."));
    } else if (st == UD_MOUNTED) {
        snprintf(op->result, sizeof op->result, "%s", o->mount);
        op_finish(op, NULL);
    } else if (st == UD_UNMOUNTED) {
        snprintf(op->clear, sizeof op->clear, "%s", obj);
        mount_clear(op);
    } else {                                            /* locked: its passphrase first */
        Ask *a = calloc(1, sizeof *a);
        if (!a) {
            op_finish(op, "");
            return;
        }
        a->op = op;
        snprintf(a->obj, sizeof a->obj, "%s", obj);
        UdRow r;
        row_of(o, &r);
        char text[512];
        snprintf(text, sizeof text, _("%s is encrypted. Its passphrase:"), r.name);
        static const char *const B[] = { N_("Cancel"), N_("Unlock") };
        const char *b[2] = { _(B[0]), _(B[1]) };
        SxAskOpts opts = { .value = "", .select_to = -1, .secret = 1, .esc_minus = 0 };
        sx_ask_full(APP, parent, _("Unlock"), text, b, 2, &opts, passphrase_given, a);
    }
}

/* ---- only one program reacts to a stick ---------------------------------------------------------
 * With several millerSX windows running, the first to take this lock does: slynx's own file,
 * $XDG_RUNTIME_DIR/slynx/devices.lock (0700 folder, like slynx-mount's net/). */
int ud_devices_ours(void)
{
    static int fd = -1;
    if (fd >= 0)
        return 1;
    const char *run = getenv("XDG_RUNTIME_DIR");
    char path[1024];
    if (!run || !*run)
        return 1;                       /* no runtime folder: nobody to share with, react */
    snprintf(path, sizeof path, "%s/slynx/devices.lock", run);
    if (sx_mkdirs_for(path, 0700) != 0)
        return 1;
    int f = open(path, O_RDWR | O_CREAT | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (f < 0)
        return 1;
    if (flock(f, LOCK_EX | LOCK_NB) != 0) {
        close(f);
        return 0;
    }
    fd = f;
    return 1;
}
