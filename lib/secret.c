/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Passwords through the Secret Service (org.freedesktop.secrets on the session bus): on slynx
 * that is slynx-keyring; elsewhere whatever answers (gnome-keyring, KWallet, KeePassXC). One client
 * for every slynx program (before: Chromium's secret only, in slynxsys's passio.c).
 *
 *   sx_secret_get(attrs, out, n)              the first unlocked item with these attributes
 *   sx_secret_store(label, attrs, secret)     an item in the default collection (replacing one alike)
 *   sx_secret_clear(attrs)                    every item with these attributes gone
 *   sx_secret_list(out, max)                  every unlocked item: label, attributes, secret, its path
 *                                             (slynxsys's keyring list, slynxvault's import; sx_secret_list_free
 *                                             wipes the secrets)
 *   sx_secret_delete(path)                    one item gone
 *   sx_secret_why()                           why the last store didn't work, in a sentence to show
 *                                             (no keyring running, locked, refused)
 *
 * attrs: key, value, key, value, …, NULL. A "plain" session: the bus is this machine's own and only
 * yours. Nothing answers, or the collection is locked: 0, and the program asks you instead. Secrets
 * live in memory only as long as needed; the caller wipes its copy. */
#include "slynx.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SS_DEST "org.freedesktop.secrets"
#define SS_PATH "/org/freedesktop/secrets"
#define SS_IFACE "org.freedesktop.Secret.Service"

static DBusConnection *bus(void)
{
    DBusConnection *c = dbus_bus_get(DBUS_BUS_SESSION, NULL);
    if (c)
        dbus_connection_set_exit_on_disconnect(c, FALSE);
    return c;
}

int sx_secret_there(void)
{
    DBusConnection *c = bus();
    return c && dbus_bus_name_has_owner(c, SS_DEST, NULL) == TRUE;
}

/* a keyring runs and is open. Only asked, never a window: "Locked" is told without a password. 0 too when it doesn't say */
int sx_secret_unlocked(void)
{
    if (!sx_secret_there())
        return 0;
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, SS_PATH "/aliases/default", "org.freedesktop.DBus.Properties", "Get");
    const char *iface = "org.freedesktop.Secret.Collection", *name = "Locked";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    dbus_message_set_auto_start(m, FALSE);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(bus(), m, 5000, NULL);
    dbus_message_unref(m);
    DBusMessageIter it, v;
    dbus_bool_t locked = TRUE;
    if (r && dbus_message_iter_init(r, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
        dbus_message_iter_recurse(&it, &v);
        if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_BOOLEAN)
            dbus_message_iter_get_basic(&v, &locked);
    }
    if (r)
        dbus_message_unref(r);
    return !locked;
}

/* a plain session; its path into sess, 0 if nothing answers */
static int open_session(DBusConnection *c, char *sess, size_t n)
{
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, SS_PATH, SS_IFACE, "OpenSession");
    DBusMessageIter it, v;
    const char *alg = "plain", *empty = "";
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_append_basic(&it, DBUS_TYPE_STRING, &alg);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "s", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &empty);
    dbus_message_iter_close_container(&it, &v);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, NULL);
    dbus_message_unref(m);
    *sess = 0;
    if (!r)
        return 0;
    DBusMessageIter ri;
    if (dbus_message_iter_init(r, &ri)) {
        dbus_message_iter_next(&ri);                    /* the output variant */
        if (dbus_message_iter_get_arg_type(&ri) == DBUS_TYPE_OBJECT_PATH) {
            const char *s;
            dbus_message_iter_get_basic(&ri, &s);
            snprintf(sess, n, "%s", s);
        }
    }
    dbus_message_unref(r);
    return *sess != 0;
}

static void close_session(DBusConnection *c, const char *sess)
{
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, sess, "org.freedesktop.Secret.Session", "Close");
    dbus_message_set_no_reply(m, TRUE);
    dbus_connection_send(c, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(c);
}

static void put_attrs(DBusMessageIter *it, const char *const *attrs)
{
    DBusMessageIter d, e;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "{ss}", &d);
    for (int i = 0; attrs && attrs[i] && attrs[i + 1]; i += 2) {
        dbus_message_iter_open_container(&d, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &attrs[i]);
        dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &attrs[i + 1]);
        dbus_message_iter_close_container(&d, &e);
    }
    dbus_message_iter_close_container(it, &d);
}

/* SearchItems: the unlocked items' paths (up to max), how many */
/* SearchItems: slynx-keyring holds it while it's locked and asks for its password in a window of its
 * own, then answers (opened: what it found; cancelled: nothing). Waited for as long as a person
 * types, not 5 s: given up early, the program asked for the password itself and two windows fought
 * (random_guy). Other keyrings answer at once. */
#define SEARCH_WAIT_MS 120000

static int search(DBusConnection *c, const char *const *attrs, char out[][256], int max)
{
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, SS_PATH, SS_IFACE, "SearchItems");
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    put_attrs(&it, attrs);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, SEARCH_WAIT_MS, NULL);
    dbus_message_unref(m);
    if (!r)
        return 0;
    int n = 0;
    DBusMessageIter ri, arr;
    if (dbus_message_iter_init(r, &ri) && dbus_message_iter_get_arg_type(&ri) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&ri, &arr);           /* the unlocked ones */
        while (n < max && dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_OBJECT_PATH) {
            const char *p;
            dbus_message_iter_get_basic(&arr, &p);
            snprintf(out[n++], 256, "%s", p);
            dbus_message_iter_next(&arr);
        }
    }
    dbus_message_unref(r);
    return n;
}

int sx_secret_get(const char *const *attrs, char *out, size_t n)
{
    *out = 0;
    DBusConnection *c = bus();
    char sess[256], items[1][256];
    if (!c || !open_session(c, sess, sizeof sess))
        return 0;
    int ok = 0;
    if (search(c, attrs, items, 1) == 1) {
        /* Item.GetSecret(session) → (o session, ay params, ay value, s type) */
        DBusMessage *m = dbus_message_new_method_call(SS_DEST, items[0], "org.freedesktop.Secret.Item", "GetSecret");
        const char *sp = sess;
        dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &sp, DBUS_TYPE_INVALID);
        DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, NULL);
        dbus_message_unref(m);
        DBusMessageIter ri, st, bytes;
        if (r && dbus_message_iter_init(r, &ri) && dbus_message_iter_get_arg_type(&ri) == DBUS_TYPE_STRUCT) {
            dbus_message_iter_recurse(&ri, &st);
            dbus_message_iter_next(&st);                /* parameters */
            dbus_message_iter_next(&st);                /* the value */
            if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&st, &bytes);
                const unsigned char *b;
                int bl = 0;
                dbus_message_iter_get_fixed_array(&bytes, &b, &bl);
                if (bl > 0 && (size_t) bl < n) {
                    memcpy(out, b, (size_t) bl);
                    out[bl] = 0;
                    ok = 1;
                }
            }
        }
        if (r)
            dbus_message_unref(r);
    }
    close_session(c, sess);
    return ok;
}

/* why the last sx_secret_store didn't work: none running, locked (or no collection to put it in:
 * the keyring wants to ask first), refused */
enum { WHY_OK, WHY_NONE, WHY_LOCKED, WHY_REFUSED };
static int WHY;

const char *sx_secret_why(void)
{
    return WHY == WHY_NONE ? _("No keyring is running (slynx-keyring, gnome-keyring, KeePassXC …), so the password has nowhere to go.")
         : WHY == WHY_LOCKED ? _("The keyring is locked or not set up yet: open it, then try again.")
         : WHY == WHY_REFUSED ? _("The keyring didn't take the password.") : "";
}

int sx_secret_store(const char *label, const char *const *attrs, const char *secret)
{
    DBusConnection *c = bus();
    char sess[256];
    WHY = WHY_OK;
    if (!c) {                           /* no session bus: nothing could answer */
        WHY = WHY_NONE;
        return 0;
    }
    if (!secret || !open_session(c, sess, sizeof sess)) {
        /* nobody there, and nothing the bus could start for the name (a keyring installed but not
         * running is started by the bus itself, and then it answers) */
        WHY = secret && !dbus_bus_name_has_owner(c, SS_DEST, NULL) ? WHY_NONE : WHY_REFUSED;
        return 0;
    }
    /* Collection.CreateItem(a{sv} properties, (o session, ay params, ay value, s type) secret,
     * b replace) → (o item, o prompt); a prompt ("/" when none) means it is locked: given up */
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, "/org/freedesktop/secrets/aliases/default",
                                                  "org.freedesktop.Secret.Collection", "CreateItem");
    DBusMessageIter it, props, e, v, st, arr;
    dbus_message_iter_init_append(m, &it);
    dbus_message_iter_open_container(&it, DBUS_TYPE_ARRAY, "{sv}", &props);
    const char *kl = "org.freedesktop.Secret.Item.Label", *ka = "org.freedesktop.Secret.Item.Attributes";
    dbus_message_iter_open_container(&props, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &kl);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "s", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_STRING, &label);
    dbus_message_iter_close_container(&e, &v);
    dbus_message_iter_close_container(&props, &e);
    dbus_message_iter_open_container(&props, DBUS_TYPE_DICT_ENTRY, NULL, &e);
    dbus_message_iter_append_basic(&e, DBUS_TYPE_STRING, &ka);
    dbus_message_iter_open_container(&e, DBUS_TYPE_VARIANT, "a{ss}", &v);
    put_attrs(&v, attrs);
    dbus_message_iter_close_container(&e, &v);
    dbus_message_iter_close_container(&props, &e);
    dbus_message_iter_close_container(&it, &props);
    dbus_message_iter_open_container(&it, DBUS_TYPE_STRUCT, NULL, &st);
    const char *sp = sess, *type = "text/plain";
    dbus_message_iter_append_basic(&st, DBUS_TYPE_OBJECT_PATH, &sp);
    dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &arr);   /* params: none for plain */
    dbus_message_iter_close_container(&st, &arr);
    dbus_message_iter_open_container(&st, DBUS_TYPE_ARRAY, "y", &arr);
    const unsigned char *sb = (const unsigned char *) secret;
    dbus_message_iter_append_fixed_array(&arr, DBUS_TYPE_BYTE, &sb, (int) strlen(secret));
    dbus_message_iter_close_container(&st, &arr);
    dbus_message_iter_append_basic(&st, DBUS_TYPE_STRING, &type);
    dbus_message_iter_close_container(&it, &st);
    dbus_bool_t replace = TRUE;
    dbus_message_iter_append_basic(&it, DBUS_TYPE_BOOLEAN, &replace);
    DBusError err;
    dbus_error_init(&err);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, &err);
    dbus_message_unref(m);
    int ok = 0;
    if (r) {
        const char *item = NULL, *prompt = NULL;
        int got = dbus_message_get_args(r, NULL, DBUS_TYPE_OBJECT_PATH, &item, DBUS_TYPE_OBJECT_PATH, &prompt,
                                        DBUS_TYPE_INVALID);
        ok = got && item && strcmp(item, "/") && (!prompt || !strcmp(prompt, "/"));
        if (!ok)                        /* a prompt: it wants to be opened first */
            WHY = got && prompt && strcmp(prompt, "/") ? WHY_LOCKED : WHY_REFUSED;
        dbus_message_unref(r);
    } else {                            /* locked, or no default collection yet: it wants you first */
        WHY = dbus_error_has_name(&err, "org.freedesktop.Secret.Error.IsLocked") ||
              dbus_error_has_name(&err, "org.freedesktop.Secret.Error.NoSuchObject") ||
              dbus_error_has_name(&err, "org.freedesktop.DBus.Error.UnknownObject") ||
              dbus_error_has_name(&err, "org.freedesktop.DBus.Error.UnknownMethod") ? WHY_LOCKED : WHY_REFUSED;
        /* (gnome-keyring without its login keyring yet: UnknownMethod, "object does not exist") */
    }
    dbus_error_free(&err);
    close_session(c, sess);
    return ok;
}

int sx_secret_clear(const char *const *attrs)
{
    DBusConnection *c = bus();
    char sess[256], items[16][256];
    if (!c || !open_session(c, sess, sizeof sess))
        return 0;
    int n = search(c, attrs, items, 16), gone = 0;
    for (int i = 0; i < n; i++) {
        DBusMessage *m = dbus_message_new_method_call(SS_DEST, items[i], "org.freedesktop.Secret.Item", "Delete");
        DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, NULL);
        dbus_message_unref(m);
        if (r) {
            gone++;
            dbus_message_unref(r);
        }
    }
    close_session(c, sess);
    return gone;
}

/* ---- every unlocked item, for an import ---- */
/* Properties.Get(Item, name): the variant's iterator into v; the reply to unref, NULL if none */
static DBusMessage *item_prop(DBusConnection *c, const char *path, const char *name, DBusMessageIter *v)
{
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, path, "org.freedesktop.DBus.Properties", "Get");
    const char *iface = "org.freedesktop.Secret.Item";
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, NULL);
    dbus_message_unref(m);
    DBusMessageIter ri;
    if (!r || !dbus_message_iter_init(r, &ri) || dbus_message_iter_get_arg_type(&ri) != DBUS_TYPE_VARIANT) {
        if (r)
            dbus_message_unref(r);
        return NULL;
    }
    dbus_message_iter_recurse(&ri, v);
    return r;
}

int sx_secret_list(SxSecretItem *out, int max)
{
    DBusConnection *c = bus();
    char sess[256];
    if (!c || !open_session(c, sess, sizeof sess))
        return 0;
    static const char *const none[] = { NULL };
    char (*paths)[256] = calloc((size_t) max, sizeof *paths);
    int n = paths ? search(c, none, paths, max) : 0, got = 0;
    for (int i = 0; i < n; i++) {
        SxSecretItem *it = &out[got];
        memset(it, 0, sizeof *it);
        snprintf(it->path, sizeof it->path, "%s", paths[i]);
        DBusMessageIter v, d, e;
        DBusMessage *r = item_prop(c, paths[i], "Label", &v);
        if (r) {
            if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING) {
                const char *l;
                dbus_message_iter_get_basic(&v, &l);
                snprintf(it->label, sizeof it->label, "%s", l);
            }
            dbus_message_unref(r);
        }
        if ((r = item_prop(c, paths[i], "Attributes", &v))) {
            size_t at = 0;
            if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&v, &d);
                while (dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY) {
                    const char *k, *val;
                    dbus_message_iter_recurse(&d, &e);
                    dbus_message_iter_get_basic(&e, &k);
                    dbus_message_iter_next(&e);
                    dbus_message_iter_get_basic(&e, &val);
                    int w = snprintf(it->attrs + at, sizeof it->attrs - at, "%s=%s\n", k, val);
                    if (w > 0 && at + (size_t) w < sizeof it->attrs)
                        at += (size_t) w;
                    dbus_message_iter_next(&d);
                }
            }
            dbus_message_unref(r);
        }
        /* Item.GetSecret(session) → (o session, ay params, ay value, s type) */
        DBusMessage *m = dbus_message_new_method_call(SS_DEST, paths[i], "org.freedesktop.Secret.Item", "GetSecret");
        const char *sp = sess;
        dbus_message_append_args(m, DBUS_TYPE_OBJECT_PATH, &sp, DBUS_TYPE_INVALID);
        r = dbus_connection_send_with_reply_and_block(c, m, 5000, NULL);
        dbus_message_unref(m);
        DBusMessageIter ri, st, bytes;
        if (r && dbus_message_iter_init(r, &ri) && dbus_message_iter_get_arg_type(&ri) == DBUS_TYPE_STRUCT) {
            dbus_message_iter_recurse(&ri, &st);
            dbus_message_iter_next(&st);
            dbus_message_iter_next(&st);
            if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_ARRAY) {
                dbus_message_iter_recurse(&st, &bytes);
                const unsigned char *b;
                int bl = 0;
                dbus_message_iter_get_fixed_array(&bytes, &b, &bl);
                if (bl > 0 && (it->secret = malloc((size_t) bl + 1))) {
                    memcpy(it->secret, b, (size_t) bl);
                    it->secret[bl] = 0;
                    it->len = (size_t) bl;
                    it->text = 1;       /* text: printable, one line, no NUL inside */
                    for (int k = 0; k < bl && it->text; k++)
                        it->text = b[k] >= 0x20 && b[k] != 0x7f;
                }
            }
            dbus_message_iter_next(&st);
            if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_STRING) {
                const char *ct;
                dbus_message_iter_get_basic(&st, &ct);
                if (strcmp(ct, "text/plain") && strncmp(ct, "text/plain;", 11))
                    it->text = it->text && !*ct;    /* only text/plain (or nothing said) counts */
            }
        }
        if (r)
            dbus_message_unref(r);
        if (it->secret)
            got++;
    }
    free(paths);
    close_session(c, sess);
    return got;
}

int sx_secret_attr(const SxSecretItem *it, const char *key, char *out, size_t n)
{
    size_t k = strlen(key);
    for (const char *l = it->attrs; *l;) {
        const char *end = strchr(l, '\n');
        size_t len = end ? (size_t) (end - l) : strlen(l);
        if (len > k && !strncmp(l, key, k) && l[k] == '=') {
            snprintf(out, n, "%.*s", (int) (len - k - 1), l + k + 1);
            return 1;
        }
        l += len + (end != NULL);
    }
    *out = 0;
    return 0;
}

void sx_secret_list_free(SxSecretItem *items, int n)
{
    for (int i = 0; i < n; i++)
        if (items[i].secret) {
            sx_wipe(items[i].secret, items[i].len);
            free(items[i].secret);
            items[i].secret = NULL;
        }
}

int sx_secret_delete(const char *path)
{
    DBusConnection *c = bus();
    if (!c || !path || !*path)
        return 0;
    /* Item.Delete() → the prompt to show, "/" when none is needed (ours never needs one) */
    DBusMessage *m = dbus_message_new_method_call(SS_DEST, path, "org.freedesktop.Secret.Item", "Delete");
    DBusMessage *r = dbus_connection_send_with_reply_and_block(c, m, 5000, NULL);
    dbus_message_unref(m);
    int ok = 0;
    DBusMessageIter ri;
    if (r && dbus_message_iter_init(r, &ri) && dbus_message_iter_get_arg_type(&ri) == DBUS_TYPE_OBJECT_PATH) {
        const char *prompt;
        dbus_message_iter_get_basic(&ri, &prompt);
        ok = !strcmp(prompt, "/");
    }
    if (r)
        dbus_message_unref(r);
    return ok;
}
