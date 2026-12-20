/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-keyring --import: everything from the keyring that answers now (gnome-keyring) into ours.
 *
 * We talk to it as any program would, through the Secret Service on the session bus: a plain
 * session, its collections, each collection's items with their label, attributes, dates and
 * secret. A locked collection is unlocked first (gnome-keyring then asks for its own password,
 * in its own window). The other keyring's default collection (its alias "default": gnome-keyring's
 * is often "Default keyring", not "login") comes into our "login", which is our default: programs
 * like Chromium look only in the default one, so their key must land there. The other
 * collections become ours under the same name;
 * items that are there already (the same attributes) are left as they are, so importing twice
 * does no harm. The other keyring's own files are not touched. */
#include "store.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define SVC "org.freedesktop.secrets"
#define BASE "/org/freedesktop/secrets"
#define PROPS "org.freedesktop.DBus.Properties"
#define TIMEOUT 25000                   /* a prompt for the other keyring's password takes a while */

static DBusConnection *BUS;
static char SESSION[256];

static DBusMessage *call(const char *path, const char *iface, const char *method, DBusMessage *prepared)
{
    DBusMessage *m = prepared ? prepared : dbus_message_new_method_call(SVC, path, iface, method);
    DBusError e;
    dbus_error_init(&e);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(BUS, m, TIMEOUT, &e);
    dbus_message_unref(m);
    if (!r) {
        fprintf(stderr, "  %s %s: %s\n", path, method, e.message);
        dbus_error_free(&e);
    }
    return r;
}

/* a property's variant, ready to read: the reply must be unref'ed by the caller */
static DBusMessage *get_prop(const char *path, const char *iface, const char *name, DBusMessageIter *v)
{
    DBusMessage *m = dbus_message_new_method_call(SVC, path, PROPS, "Get");
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    DBusMessage *r = call(path, PROPS, "Get", m);
    DBusMessageIter it;
    if (!r || !dbus_message_iter_init(r, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_VARIANT) {
        if (r)
            dbus_message_unref(r);
        return NULL;
    }
    dbus_message_iter_recurse(&it, v);
    return r;
}

static int paths_of(DBusMessageIter *v, char out[][256], int max)
{
    int n = 0;
    if (dbus_message_iter_get_arg_type(v) != DBUS_TYPE_ARRAY)
        return 0;
    DBusMessageIter a;
    dbus_message_iter_recurse(v, &a);
    while (n < max && dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_OBJECT_PATH) {
        const char *p;
        dbus_message_iter_get_basic(&a, &p);
        snprintf(out[n++], 256, "%s", p);
        dbus_message_iter_next(&a);
    }
    return n;
}

static char *str_prop(const char *path, const char *iface, const char *name)
{
    DBusMessageIter v;
    DBusMessage *r = get_prop(path, iface, name, &v);
    char *s = NULL;
    if (r && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING) {
        const char *x;
        dbus_message_iter_get_basic(&v, &x);
        s = strdup(x);
    }
    if (r)
        dbus_message_unref(r);
    return s ? s : strdup("");
}

static uint64_t time_prop(const char *path, const char *iface, const char *name)
{
    DBusMessageIter v;
    DBusMessage *r = get_prop(path, iface, name, &v);
    dbus_uint64_t t = 0;
    if (r && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_UINT64)
        dbus_message_iter_get_basic(&v, &t);
    if (r)
        dbus_message_unref(r);
    return t;
}

static int bool_prop(const char *path, const char *iface, const char *name)
{
    DBusMessageIter v;
    DBusMessage *r = get_prop(path, iface, name, &v);
    dbus_bool_t b = FALSE;
    if (r && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_BOOLEAN)
        dbus_message_iter_get_basic(&v, &b);
    if (r)
        dbus_message_unref(r);
    return b;
}

/* a locked collection: Unlock, and if a prompt comes, let it ask and wait for Completed */
static int unlock(const char *coll)
{
    DBusMessage *m = dbus_message_new_method_call(SVC, BASE, "org.freedesktop.Secret.Service", "Unlock");
    DBusMessageIter it, a;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "o", &a);
    dbus_message_iter_append_basic(&a, DBUS_TYPE_OBJECT_PATH, &coll);
    dbus_message_iter_close_container(&it, &a);
    DBusMessage *r = call(BASE, "org.freedesktop.Secret.Service", "Unlock", m);
    if (!r)
        return 0;
    const char *prompt = "/";
    DBusMessageIter ri;
    dbus_message_iter_init(r, &ri);
    dbus_message_iter_next(&ri);
    if (dbus_message_iter_get_arg_type(&ri) == DBUS_TYPE_OBJECT_PATH)
        dbus_message_iter_get_basic(&ri, &prompt);
    int ok = 1;
    if (strcmp(prompt, "/")) {
        char match[400];
        snprintf(match, sizeof match, "type='signal',interface='org.freedesktop.Secret.Prompt',path='%s'", prompt);
        dbus_bus_add_match(BUS, match, NULL);
        DBusMessage *p = dbus_message_new_method_call(SVC, prompt, "org.freedesktop.Secret.Prompt", "Prompt");
        const char *window = "";
        dbus_message_append_args(p, DBUS_TYPE_STRING, &window, DBUS_TYPE_INVALID);
        DBusMessage *pr = call(prompt, "org.freedesktop.Secret.Prompt", "Prompt", p);
        if (pr)
            dbus_message_unref(pr);
        printf("  %s is locked: its keyring asks for its password …\n", coll);
        ok = 0;
        for (int waited = 0; waited < 300 && !ok; waited++) {      /* up to five minutes */
            dbus_connection_read_write(BUS, 1000);
            DBusMessage *s;
            while ((s = dbus_connection_pop_message(BUS))) {
                if (dbus_message_is_signal(s, "org.freedesktop.Secret.Prompt", "Completed")) {
                    dbus_bool_t dismissed = TRUE;
                    dbus_message_get_args(s, NULL, DBUS_TYPE_BOOLEAN, &dismissed, DBUS_TYPE_INVALID);
                    ok = dismissed ? -1 : 1;
                }
                dbus_message_unref(s);
            }
        }
        if (ok < 0)
            ok = 0;
    }
    dbus_message_unref(r);
    return ok;
}

static int same_attrs(const KrItem *a, const KrItem *b)
{
    if (a->n_attrs != b->n_attrs)
        return 0;
    for (int i = 0; i < a->n_attrs; i++) {
        const char *v = kr_get_attr(b, a->attrs[i].key);
        if (!v || strcmp(v, a->attrs[i].value))
            return 0;
    }
    return 1;
}

/* one item: its label, attributes, dates and secret into c (unless it's there already) */
static int import_item(const char *path, KrCollection *c, int *skipped)
{
    KrItem tmp = { 0 };
    DBusMessageIter v, a, e;
    DBusMessage *r = get_prop(path, "org.freedesktop.Secret.Item", "Attributes", &v);
    if (r && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&v, &a);
        while (dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_DICT_ENTRY) {
            const char *k, *val;
            dbus_message_iter_recurse(&a, &e);
            dbus_message_iter_get_basic(&e, &k);
            dbus_message_iter_next(&e);
            dbus_message_iter_get_basic(&e, &val);
            kr_set_attr(&tmp, k, val);
            dbus_message_iter_next(&a);
        }
    }
    if (r)
        dbus_message_unref(r);
    for (int i = 0; i < c->n_items; i++)
        if (same_attrs(&tmp, &c->items[i])) {
            kr_item_free(&tmp);
            (*skipped)++;
            return 1;
        }
    /* the secret: GetSecret(session) → (oayays); in a plain session the value is the secret */
    DBusMessage *m = dbus_message_new_method_call(SVC, path, "org.freedesktop.Secret.Item", "GetSecret");
    const char *sess = SESSION;
    dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &sess, DBUS_TYPE_INVALID);
    r = call(path, "org.freedesktop.Secret.Item", "GetSecret", m);
    if (!r) {
        kr_item_free(&tmp);
        return 0;
    }
    DBusMessageIter it, st, b;
    const unsigned char *value = NULL;
    const char *ctype = "text/plain";
    int vl = 0;
    if (dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRUCT) {
        dbus_message_iter_recurse(&it, &st);
        dbus_message_iter_next(&st);            /* the session */
        dbus_message_iter_next(&st);            /* parameters: none in plain */
        dbus_message_iter_recurse(&st, &b);
        dbus_message_iter_get_fixed_array(&b, &value, &vl);
        dbus_message_iter_next(&st);
        if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_STRING)
            dbus_message_iter_get_basic(&st, &ctype);
    }
    KrItem *it2 = kr_add_item(c);
    if (!it2) {
        dbus_message_unref(r);
        kr_item_free(&tmp);
        return 0;
    }
    *it2 = tmp;                                 /* the attributes move over */
    it2->id = c->next_id++;
    it2->secret = malloc(vl > 0 ? (size_t) vl : 1);
    if (it2->secret && vl > 0)
        memcpy(it2->secret, value, (size_t) vl);
    it2->secret_len = (size_t) (vl > 0 ? vl : 0);
    if (vl > 0)
        kr_wipe((void *) value, (size_t) vl);   /* the reply's copy, too */
    it2->content_type = strdup(ctype);
    dbus_message_unref(r);
    it2->label = str_prop(path, "org.freedesktop.Secret.Item", "Label");
    it2->created = time_prop(path, "org.freedesktop.Secret.Item", "Created");
    it2->modified = time_prop(path, "org.freedesktop.Secret.Item", "Modified");
    return 1;
}

/* the collection's last path part, made a store name: letters, digits, _ */
static void name_of(const char *path, char *out, size_t n)
{
    const char *s = strrchr(path, '/');
    s = s ? s + 1 : path;
    size_t k = 0;
    for (; *s && k + 1 < n && k < 60; s++)
        out[k++] = ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9')) ? *s : '_';
    out[k] = 0;
    if (!k)
        snprintf(out, n, "imported");
}

int kr_import(const char *unused)
{
    (void) unused;
    DBusError e;
    dbus_error_init(&e);
    BUS = dbus_bus_get(DBUS_BUS_SESSION, &e);
    if (!BUS) {
        fprintf(stderr, "no session bus: %s\n", e.message);
        return 0;
    }
    /* who answers now: if it's us already, there's nothing to import */
    DBusMessage *m = dbus_message_new_method_call("org.freedesktop.DBus", "/org/freedesktop/DBus",
                                                  "org.freedesktop.DBus", "GetConnectionUnixProcessID");
    const char *svc = SVC;
    dbus_message_append_args(m, DBUS_TYPE_STRING, &svc, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(BUS, m, 3000, &e);
    dbus_message_unref(m);
    if (!r) {
        fprintf(stderr, "no keyring answers on the session bus: nothing to import (%s)\n", e.message);
        return 0;
    }
    dbus_uint32_t pid = 0;
    dbus_message_get_args(r, NULL, DBUS_TYPE_UINT32, &pid, DBUS_TYPE_INVALID);
    dbus_message_unref(r);
    char exe[512] = "", link[64];
    snprintf(link, sizeof link, "/proc/%u/exe", pid);
    ssize_t l = readlink(link, exe, sizeof exe - 1);
    if (l > 0)
        exe[l] = 0;
    if (strstr(exe, "slynx-keyring")) {
        fprintf(stderr, "slynx-keyring answers already: nothing to import\n");
        return 0;
    }
    printf("Importing from the keyring that answers now (%s, pid %u)\n", *exe ? exe : "?", pid);

    /* a plain session: the secrets come as they are (the bus is ours alone) */
    m = dbus_message_new_method_call(SVC, BASE, "org.freedesktop.Secret.Service", "OpenSession");
    DBusMessageIter it, var;
    const char *algo = "plain", *empty = "";
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &algo);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "s", &var);
    dbus_message_iter_append_basic(&var, DBUS_TYPE_STRING, &empty);
    dbus_message_iter_close_container(&it, &var);
    r = call(BASE, "org.freedesktop.Secret.Service", "OpenSession", m);
    if (!r)
        return 0;
    dbus_message_iter_init(r, &it);
    dbus_message_iter_next(&it);
    const char *sp;
    dbus_message_iter_get_basic(&it, &sp);
    snprintf(SESSION, sizeof SESSION, "%s", sp);
    dbus_message_unref(r);

    /* its default collection: that one comes into our "login" (our default) */
    char def[256] = "";
    m = dbus_message_new_method_call(SVC, BASE, "org.freedesktop.Secret.Service", "ReadAlias");
    const char *alias = "default";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &alias, DBUS_TYPE_INVALID);
    r = call(BASE, "org.freedesktop.Secret.Service", "ReadAlias", m);
    if (r) {
        const char *dp = "/";
        dbus_message_get_args(r, NULL, DBUS_TYPE_OBJECT_PATH, &dp, DBUS_TYPE_INVALID);
        snprintf(def, sizeof def, "%s", dp);
        dbus_message_unref(r);
    }

    char colls[32][256];
    DBusMessageIter v;
    r = get_prop(BASE, "org.freedesktop.Secret.Service", "Collections", &v);
    int nc = r ? paths_of(&v, colls, 32) : 0;
    if (r)
        dbus_message_unref(r);
    int total = 0, failed = 0;
    for (int ci = 0; ci < nc; ci++) {
        char name[64];
        name_of(colls[ci], name, sizeof name);
        if (!strcmp(name, "session"))       /* a session collection holds nothing kept */
            continue;
        if (!strcmp(colls[ci], def))        /* its default: into ours */
            snprintf(name, sizeof name, "login");
        if (bool_prop(colls[ci], "org.freedesktop.Secret.Collection", "Locked") && !unlock(colls[ci])) {
            printf("  %s stays locked: skipped\n", colls[ci]);
            failed++;
            continue;
        }
        KrCollection c;
        if (!kr_load(name, &c)) {
            if (kr_there(name)) {               /* ours, but unreadable: never written over */
                fprintf(stderr, "  %s: ours can't be read, left as it is (nothing imported into it)\n", name);
                failed++;
                continue;
            }
            /* new to us */
            memset(&c, 0, sizeof c);
            snprintf(c.name, sizeof c.name, "%s", name);
            c.label = str_prop(colls[ci], "org.freedesktop.Secret.Collection", "Label");
            c.created = time_prop(colls[ci], "org.freedesktop.Secret.Collection", "Created");
            c.next_id = 1;
        }
        c.modified = time_prop(colls[ci], "org.freedesktop.Secret.Collection", "Modified");
        char items[512][256];
        r = get_prop(colls[ci], "org.freedesktop.Secret.Collection", "Items", &v);
        int ni = r ? paths_of(&v, items, 512) : 0;
        if (r)
            dbus_message_unref(r);
        int got = 0, skipped = 0;
        for (int k = 0; k < ni; k++) {
            if (import_item(items[k], &c, &skipped))
                got++;
            else
                failed++;
        }
        if (!kr_save(&c)) {
            fprintf(stderr, "  couldn't write %s\n", name);
            failed++;
        }
        printf("  %s (%s): %d items, %d of them there already\n", name, c.label, got, skipped);
        total += got;
        kr_free(&c);
    }
    m = dbus_message_new_method_call(SVC, SESSION, "org.freedesktop.Secret.Session", "Close");
    r = call(SESSION, "org.freedesktop.Secret.Session", "Close", m);
    if (r)
        dbus_message_unref(r);
    printf("Done: %d items, %d problems. The other keyring's files were not touched.\n", total, failed);
    return failed == 0;
}
