/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Secret Service on D-Bus (freedesktop.org Secret Service API, version 0.2): what Chromium,
 * Signal and every libsecret program talk to. Spoken with libdbus, no GLib.
 *
 *   /org/freedesktop/secrets                       the service: OpenSession, SearchItems,
 *                                                  GetSecrets, Unlock, Lock, ReadAlias, SetAlias,
 *                                                  CreateCollection; property Collections
 *   /org/freedesktop/secrets/collection/<name>     a collection: CreateItem, SearchItems, Delete;
 *                                                  Items, Label, Locked, Created, Modified
 *   …/collection/<name>/<id>                       an item: GetSecret, SetSecret, Delete;
 *                                                  Attributes, Label, Locked, Created, Modified
 *   /org/freedesktop/secrets/aliases/<alias>[/<id>] the same, by alias ("default" → login)
 *   /org/freedesktop/secrets/session/<n>           a session (session.c): Close
 *   /org/freedesktop/secrets/prompt/<n>            a prompt: Prompt, Dismiss; signal Completed
 *
 * Everything is in memory while we run (store.c's collections) and written back after every
 * change. Locked (the login didn't unlock us), we can't even know which items there are: names
 * and attributes are encrypted too (gnome-keyring keeps them readable; we don't). So a question
 * that needs the contents waits: we hold it, the window asks for the password once (main.c), and
 * the question is answered when the keyring is open; dismissed, it gets an empty answer or "is
 * locked". Unlock itself gives a prompt the usual way. After that everything is open until
 * logout. */
#include "service.h"
#include "session.h"
#include "store.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define BASE "/org/freedesktop/secrets"
#define I_SERVICE "org.freedesktop.Secret.Service"
#define I_COLL "org.freedesktop.Secret.Collection"
#define I_ITEM "org.freedesktop.Secret.Item"
#define I_SESSION "org.freedesktop.Secret.Session"
#define I_PROMPT "org.freedesktop.Secret.Prompt"
#define I_PROPS "org.freedesktop.DBus.Properties"
#define E_LOCKED "org.freedesktop.Secret.Error.IsLocked"
#define E_NOSESSION "org.freedesktop.Secret.Error.NoSession"
#define E_NOOBJECT "org.freedesktop.Secret.Error.NoSuchObject"

#define MAX_COLL 16
#define MAX_SESSIONS 64
#define MAX_ALIAS 8

static DBusConnection *BUS;
static KrCollection COLL[MAX_COLL];
static int N_COLL;
static struct {
    char alias[32], coll[64];
} ALIAS[MAX_ALIAS];
static int N_ALIAS;
static struct {
    unsigned id;                    /* 0: free */
    KrSession s;
    char owner[64];                 /* the program's bus name: its sessions go when it does */
} SESS[MAX_SESSIONS];
static unsigned NEXT_SESSION = 1, NEXT_PROMPT = 1;
static unsigned PENDING_PROMPT;     /* an Unlock waiting for the password, 0 none */
static int LOCKED = 1;
static void (*ASK)(void);           /* main.c: ask for the password */
#define MAX_WAITING 32
static DBusMessage *WAITING[MAX_WAITING];  /* questions held while locked */
static int N_WAITING;

static uint64_t now(void)
{
    return (uint64_t) time(NULL);
}

/* ---- names and paths ---- */
enum { K_NONE, K_SERVICE, K_COLL, K_ITEM, K_SESSION, K_PROMPT };

static int coll_index(const char *name)
{
    for (int i = 0; i < N_COLL; i++)
        if (!strcmp(COLL[i].name, name))
            return i;
    return -1;
}

static const char *alias_target(const char *alias)
{
    for (int i = 0; i < N_ALIAS; i++)
        if (!strcmp(ALIAS[i].alias, alias))
            return ALIAS[i].coll;
    return NULL;
}

/* what a path is; *c and *it the collection and item (indexes), *n a session or prompt number */
static int resolve(const char *path, int *c, int *it, unsigned *n)
{
    *c = *it = -1, *n = 0;
    if (!path || strncmp(path, BASE, strlen(BASE)))
        return K_NONE;
    const char *p = path + strlen(BASE);
    if (!*p)
        return K_SERVICE;
    char name[64];
    const char *rest;
    if (!strncmp(p, "/collection/", 12) || !strncmp(p, "/aliases/", 9)) {
        int is_alias = p[1] == 'a';
        p += is_alias ? 9 : 12;
        rest = strchr(p, '/');
        size_t len = rest ? (size_t) (rest - p) : strlen(p);
        if (!len || len >= sizeof name)
            return K_NONE;
        memcpy(name, p, len);
        name[len] = 0;
        const char *target = is_alias ? alias_target(name) : name;
        if (!target || (*c = coll_index(target)) < 0)
            return K_NONE;
        if (!rest)
            return K_COLL;
        unsigned id = (unsigned) strtoul(rest + 1, NULL, 10);
        for (int i = 0; i < COLL[*c].n_items; i++)
            if (COLL[*c].items[i].id == id) {
                *it = i;
                return K_ITEM;
            }
        return K_NONE;
    }
    if (!strncmp(p, "/session/", 9)) {
        *n = (unsigned) strtoul(p + 9, NULL, 10);
        return K_SESSION;
    }
    if (!strncmp(p, "/prompt/", 8)) {
        *n = (unsigned) strtoul(p + 8, NULL, 10);
        return K_PROMPT;
    }
    return K_NONE;
}

static void coll_path(int c, char *out, size_t n)
{
    snprintf(out, n, BASE "/collection/%.63s", COLL[c].name);   /* a name is 63 at most (store.h) */
}

static void item_path(int c, int i, char *out, size_t n)
{
    snprintf(out, n, BASE "/collection/%.63s/%u", COLL[c].name, COLL[c].items[i].id);
}

static KrSession *session(const char *path)
{
    int c, it;
    unsigned n;
    if (resolve(path, &c, &it, &n) != K_SESSION || !n)
        return NULL;
    for (int i = 0; i < MAX_SESSIONS; i++)
        if (SESS[i].id == n)
            return &SESS[i].s;
    return NULL;
}

/* ---- writing replies ---- */
static void add_path(DBusMessageIter *it, const char *path)
{
    dbus_message_iter_append_basic(it, DBUS_TYPE_OBJECT_PATH, &path);
}

static void add_str(DBusMessageIter *it, const char *s)
{
    if (!s)
        s = "";
    dbus_message_iter_append_basic(it, DBUS_TYPE_STRING, &s);
}

static void add_bytes(DBusMessageIter *it, const unsigned char *b, size_t n)
{
    DBusMessageIter a;
    dbus_message_iter_open_container(it, DBUS_TYPE_ARRAY, "y", &a);
    if (n)
        dbus_message_iter_append_fixed_array(&a, DBUS_TYPE_BYTE, &b, (int) n);
    dbus_message_iter_close_container(it, &a);
}

/* (oayays): session, parameters, value, content type */
static int add_secret(DBusMessageIter *it, const char *sess_path, const KrSession *s, const KrItem *item)
{
    unsigned char *params = NULL, *value = NULL;
    size_t pl = 0, vl = 0;
    if (!kr_session_encode(s, item->secret, item->secret_len, &params, &pl, &value, &vl))
        return 0;
    DBusMessageIter st;
    dbus_message_iter_open_container(it, DBUS_TYPE_STRUCT, NULL, &st);
    add_path(&st, sess_path);
    add_bytes(&st, params, pl);
    add_bytes(&st, value, vl);
    add_str(&st, item->content_type && *item->content_type ? item->content_type : "text/plain");
    dbus_message_iter_close_container(it, &st);
    if (value)
        kr_wipe(value, vl);
    free(params);
    free(value);
    return 1;
}

/* ---- reading arguments ---- */
typedef struct {
    char *key[64], *value[64];
    int n;
} Attrs;

/* a{ss} */
static void read_attrs(DBusMessageIter *it, Attrs *a)
{
    a->n = 0;
    if (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_ARRAY)
        return;
    DBusMessageIter arr, e;
    dbus_message_iter_recurse(it, &arr);
    while (a->n < 64 && dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_DICT_ENTRY) {
        dbus_message_iter_recurse(&arr, &e);
        if (dbus_message_iter_get_arg_type(&e) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&e, &a->key[a->n]);
            dbus_message_iter_next(&e);
            if (dbus_message_iter_get_arg_type(&e) == DBUS_TYPE_STRING) {
                dbus_message_iter_get_basic(&e, &a->value[a->n]);
                a->n++;
            }
        }
        dbus_message_iter_next(&arr);
    }
}

static int matches(const KrItem *item, const Attrs *a)
{
    for (int i = 0; i < a->n; i++) {
        const char *v = kr_get_attr(item, a->key[i]);
        if (!v || strcmp(v, a->value[i]))
            return 0;
    }
    return 1;
}

/* the bytes of an ay; 0 another type (libdbus ends the program that reads the wrong one) */
static int read_bytes(DBusMessageIter *it, const unsigned char **b, int *n)
{
    DBusMessageIter a;
    if (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_ARRAY || dbus_message_iter_get_element_type(it) != DBUS_TYPE_BYTE)
        return 0;
    dbus_message_iter_recurse(it, &a);
    dbus_message_iter_get_fixed_array(&a, b, n);
    return 1;
}

/* (oayays) → session and the secret itself; 1 ok, 0 not that, -1 no such session */
static int read_secret(DBusMessageIter *it, unsigned char **secret, size_t *len, char **ctype)
{
    if (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_STRUCT)
        return 0;
    DBusMessageIter st;
    const char *sess, *ct = "";
    const unsigned char *params = NULL, *value = NULL;
    int pl = 0, vl = 0;
    dbus_message_iter_recurse(it, &st);
    if (dbus_message_iter_get_arg_type(&st) != DBUS_TYPE_OBJECT_PATH)
        return 0;
    dbus_message_iter_get_basic(&st, &sess);
    dbus_message_iter_next(&st);
    if (!read_bytes(&st, &params, &pl))
        return 0;
    dbus_message_iter_next(&st);
    if (!read_bytes(&st, &value, &vl))
        return 0;
    dbus_message_iter_next(&st);
    if (dbus_message_iter_get_arg_type(&st) == DBUS_TYPE_STRING)
        dbus_message_iter_get_basic(&st, &ct);
    KrSession *s = session(sess);
    if (!s)
        return -1;
    if (!kr_session_decode(s, params, (size_t) pl, value, (size_t) vl, secret, len))
        return 0;
    *ctype = strdup(ct);
    return 1;
}

/* ---- signals ---- */
static void signal_path(const char *path, const char *iface, const char *name, const char *arg)
{
    DBusMessage *m = dbus_message_new_signal(path, iface, name);
    DBusMessageIter it;
    dbus_message_iter_init_append(m, &it);
    add_path(&it, arg);
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
}

static void item_signal(int c, int i, const char *name)
{
    char cp[256], ip[300];
    coll_path(c, cp, sizeof cp);
    item_path(c, i, ip, sizeof ip);
    signal_path(cp, I_COLL, name, ip);
}

/* ---- properties ---- */
static void variant_str(DBusMessageIter *it, const char *s)
{
    DBusMessageIter v;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "s", &v);
    add_str(&v, s);
    dbus_message_iter_close_container(it, &v);
}

static void variant_bool(DBusMessageIter *it, int b)
{
    DBusMessageIter v;
    dbus_bool_t x = b ? TRUE : FALSE;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "b", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_BOOLEAN, &x);
    dbus_message_iter_close_container(it, &v);
}

static void variant_u64(DBusMessageIter *it, uint64_t t)
{
    DBusMessageIter v;
    dbus_uint64_t x = t;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "t", &v);
    dbus_message_iter_append_basic(&v, DBUS_TYPE_UINT64, &x);
    dbus_message_iter_close_container(it, &v);
}

static void variant_paths(DBusMessageIter *it, int c)  /* c < 0: the collections; else its items */
{
    DBusMessageIter v, a;
    char p[300];
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "ao", &v);
    dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "o", &a);
    if (c < 0)
        for (int i = 0; i < N_COLL; i++) {
            coll_path(i, p, sizeof p);
            add_path(&a, p);
        }
    else
        for (int i = 0; i < COLL[c].n_items; i++) {
            item_path(c, i, p, sizeof p);
            add_path(&a, p);
        }
    dbus_message_iter_close_container(&v, &a);
    dbus_message_iter_close_container(it, &v);
}

static void variant_attrs(DBusMessageIter *it, const KrItem *item)
{
    DBusMessageIter v, a, e;
    dbus_message_iter_open_container(it, DBUS_TYPE_VARIANT, "a{ss}", &v);
    dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "{ss}", &a);
    for (int i = 0; i < item->n_attrs; i++) {
        dbus_message_iter_open_container(&a, DBUS_TYPE_DICT_ENTRY, NULL, &e);
        add_str(&e, item->attrs[i].key);
        add_str(&e, item->attrs[i].value);
        dbus_message_iter_close_container(&a, &e);
    }
    dbus_message_iter_close_container(&v, &a);
    dbus_message_iter_close_container(it, &v);
}

/* one property's value (a variant) onto it; 0: no such property */
static int property(DBusMessageIter *it, int kind, int c, int i, const char *name)
{
    if (kind == K_SERVICE && !strcmp(name, "Collections"))
        variant_paths(it, -1);
    else if (kind == K_COLL && !strcmp(name, "Items"))
        variant_paths(it, c);
    else if (kind == K_COLL && !strcmp(name, "Label"))
        variant_str(it, COLL[c].label);
    else if ((kind == K_COLL || kind == K_ITEM) && !strcmp(name, "Locked"))
        variant_bool(it, LOCKED);
    else if (kind == K_COLL && !strcmp(name, "Created"))
        variant_u64(it, COLL[c].created);
    else if (kind == K_COLL && !strcmp(name, "Modified"))
        variant_u64(it, COLL[c].modified);
    else if (kind == K_ITEM && !strcmp(name, "Label"))
        variant_str(it, COLL[c].items[i].label);
    else if (kind == K_ITEM && !strcmp(name, "Attributes"))
        variant_attrs(it, &COLL[c].items[i]);
    else if (kind == K_ITEM && !strcmp(name, "Created"))
        variant_u64(it, COLL[c].items[i].created);
    else if (kind == K_ITEM && !strcmp(name, "Modified"))
        variant_u64(it, COLL[c].items[i].modified);
    else if (kind == K_ITEM && !strcmp(name, "Type")) {
        const char *schema = kr_get_attr(&COLL[c].items[i], "xdg:schema");
        variant_str(it, schema ? schema : "");
    } else
        return 0;
    return 1;
}

static const char *const SERVICE_PROPS[] = { "Collections", NULL };
static const char *const COLL_PROPS[] = { "Items", "Label", "Locked", "Created", "Modified", NULL };
static const char *const ITEM_PROPS[] = { "Locked", "Attributes", "Label", "Type", "Created", "Modified", NULL };

/* ---- changing things ---- */
static DBusMessage *error(DBusMessage *m, const char *name, const char *text);
static int save(int c)
{
    COLL[c].modified = now();
    return LOCKED ? 0 : kr_save(&COLL[c]);
}

/* not written: what's here is again what the file has, and the program hears it */
static DBusMessage *not_saved(DBusMessage *m, int c)
{
    fprintf(stderr, "slynx-keyring: couldn't write the collection %s\n", COLL[c].name);
    KrCollection was;
    if (kr_load(COLL[c].name, &was)) {
        kr_free(&COLL[c]);
        COLL[c] = was;
    }
    return m ? error(m, DBUS_ERROR_IO_ERROR, "the keyring couldn't be written") : NULL;
}

static int new_collection(const char *name, const char *label)
{
    if (N_COLL == MAX_COLL || kr_there(name))       /* there, but not loaded: it can't be read. Never over it */
        return -1;
    KrCollection *c = &COLL[N_COLL];
    memset(c, 0, sizeof *c);
    snprintf(c->name, sizeof c->name, "%s", name);
    c->label = strdup(label && *label ? label : name);
    c->created = c->modified = now();
    c->next_id = 1;
    N_COLL++;
    if (!save(N_COLL - 1)) {
        kr_free(c);
        N_COLL--;
        return -1;
    }
    char p[256];
    coll_path(N_COLL - 1, p, sizeof p);
    signal_path(BASE, I_SERVICE, "CollectionCreated", p);
    return N_COLL - 1;
}

/* a collection's name from its label: letters and digits, "_" for the rest; unique */
static void name_from(const char *label, char *out, size_t n)
{
    size_t k = 0;
    for (const char *s = label; *s && k + 1 < n && k < 40; s++)
        out[k++] = ((*s >= 'a' && *s <= 'z') || (*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9')) ? *s : '_';
    out[k] = 0;
    if (!k)
        snprintf(out, n, "collection");
    char base[64];                      /* 50 at most: room left for the number after it */
    snprintf(base, sizeof base, "%.50s", out);
    for (int i = 2; (coll_index(out) >= 0 || kr_there(out)) && i < 100000; i++)
        snprintf(out, n, "%.50s%d", base, i);
}

static void set_alias(const char *alias, const char *coll)
{
    for (int i = 0; i < N_ALIAS; i++)
        if (!strcmp(ALIAS[i].alias, alias)) {
            snprintf(ALIAS[i].coll, sizeof ALIAS[i].coll, "%s", coll);
            return;
        }
    if (N_ALIAS < MAX_ALIAS) {
        snprintf(ALIAS[N_ALIAS].alias, sizeof ALIAS[0].alias, "%s", alias);
        snprintf(ALIAS[N_ALIAS].coll, sizeof ALIAS[0].coll, "%s", coll);
        N_ALIAS++;
    }
}

/* ---- the methods ---- */
static DBusMessage *error(DBusMessage *m, const char *name, const char *text)
{
    return dbus_message_new_error(m, name, text);
}

static DBusMessage *open_session(DBusMessage *m)
{
    DBusMessageIter it, v;
    const char *algo = "";
    if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_STRING)
        return error(m, DBUS_ERROR_INVALID_ARGS, "OpenSession(s, v)");
    dbus_message_iter_get_basic(&it, &algo);
    dbus_message_iter_next(&it);
    int slot = -1;
    for (int i = 0; i < MAX_SESSIONS && slot < 0; i++)
        if (!SESS[i].id)
            slot = i;
    if (slot < 0) {                     /* full: the oldest goes */
        unsigned oldest = ~0u;
        for (int i = 0; i < MAX_SESSIONS; i++)
            if (SESS[i].id < oldest)
                oldest = SESS[i].id, slot = i;
    }
    memset(&SESS[slot], 0, sizeof SESS[slot]);
    unsigned char *pub = NULL;
    size_t pub_len = 0;
    if (!strcmp(algo, "plain")) {
        SESS[slot].s.encrypted = 0;
    } else if (!strcmp(algo, "dh-ietf1024-sha256-aes128-cbc-pkcs7")) {
        const unsigned char *their = NULL;
        int tl = 0;
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_VARIANT) {
            dbus_message_iter_recurse(&it, &v);
            if (dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_ARRAY) {
                DBusMessageIter a;
                dbus_message_iter_recurse(&v, &a);
                dbus_message_iter_get_fixed_array(&a, &their, &tl);
            }
        }
        if (!kr_session_dh(&SESS[slot].s, their, (size_t) tl, &pub, &pub_len))
            return error(m, DBUS_ERROR_INVALID_ARGS, "the Diffie-Hellman key didn't work");
    } else {
        return error(m, DBUS_ERROR_NOT_SUPPORTED, algo);
    }
    SESS[slot].id = NEXT_SESSION++;
    snprintf(SESS[slot].owner, sizeof SESS[slot].owner, "%s", dbus_message_get_sender(m) ? dbus_message_get_sender(m) : "");
    char path[128];
    snprintf(path, sizeof path, BASE "/session/%u", SESS[slot].id);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o, var;
    dbus_message_iter_init_append(r, &o);
    if (pub) {
        dbus_message_iter_open_container(&o, DBUS_TYPE_VARIANT, "ay", &var);
        add_bytes(&var, pub, pub_len);
    } else {
        dbus_message_iter_open_container(&o, DBUS_TYPE_VARIANT, "s", &var);
        add_str(&var, "");
    }
    dbus_message_iter_close_container(&o, &var);
    add_path(&o, path);
    free(pub);
    return r;
}

/* SearchItems on the service (two lists: unlocked, locked) or on a collection (one) */
static DBusMessage *search(DBusMessage *m, int only)
{
    DBusMessageIter it;
    Attrs a = { 0 };
    if (dbus_message_iter_init(m, &it))
        read_attrs(&it, &a);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o, l1, l2;
    char p[300];
    dbus_message_iter_init_append(r, &o);
    for (int pass = 0; pass < (only >= 0 ? 1 : 2); pass++) {
        DBusMessageIter *l = pass ? &l2 : &l1;
        dbus_message_iter_open_container(&o, DBUS_TYPE_ARRAY, "o", l);
        if ((only >= 0) || (pass == 0) != LOCKED)   /* unlocked items in the first list, locked in the second */
            for (int c = 0; c < N_COLL; c++) {
                if (only >= 0 && c != only)
                    continue;
                for (int i = 0; i < COLL[c].n_items; i++)
                    if (matches(&COLL[c].items[i], &a)) {
                        item_path(c, i, p, sizeof p);
                        add_path(l, p);
                    }
            }
        dbus_message_iter_close_container(&o, l);
    }
    return r;
}

static DBusMessage *get_secrets(DBusMessage *m)
{
    DBusMessageIter it, arr;
    if (!dbus_message_iter_init(m, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return error(m, DBUS_ERROR_INVALID_ARGS, "GetSecrets(ao, o)");
    DBusMessageIter items = it;
    dbus_message_iter_next(&it);
    const char *sess_path = "/";
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_OBJECT_PATH)
        dbus_message_iter_get_basic(&it, &sess_path);
    KrSession *s = session(sess_path);
    if (!s)
        return error(m, E_NOSESSION, "no such session");
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o, dict, e;
    dbus_message_iter_init_append(r, &o);
    dbus_message_iter_open_container(&o, DBUS_TYPE_ARRAY, "{o(oayays)}", &dict);
    dbus_message_iter_recurse(&items, &arr);
    while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_OBJECT_PATH) {
        const char *ip;
        int c, i;
        unsigned n;
        dbus_message_iter_get_basic(&arr, &ip);
        if (resolve(ip, &c, &i, &n) == K_ITEM) {
            dbus_message_iter_open_container(&dict, DBUS_TYPE_DICT_ENTRY, NULL, &e);
            add_path(&e, ip);
            add_secret(&e, sess_path, s, &COLL[c].items[i]);
            dbus_message_iter_close_container(&dict, &e);
        }
        dbus_message_iter_next(&arr);
    }
    dbus_message_iter_close_container(&o, &dict);
    return r;
}

/* Unlock / Lock: the objects asked about, and a prompt ("/" none needed) */
static DBusMessage *unlock(DBusMessage *m, int lock)
{
    DBusMessageIter it, arr;
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o, l;
    dbus_message_iter_init_append(r, &o);
    dbus_message_iter_open_container(&o, DBUS_TYPE_ARRAY, "o", &l);
    /* lock: we keep it open for the session (that is the point: asked for once at most), so
     * nothing is locked; unlock: open already, everything is; locked, a prompt asks */
    if (!lock && !LOCKED && dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
        dbus_message_iter_recurse(&it, &arr);
        while (dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_OBJECT_PATH) {
            const char *p;
            dbus_message_iter_get_basic(&arr, &p);
            add_path(&l, p);
            dbus_message_iter_next(&arr);
        }
    }
    dbus_message_iter_close_container(&o, &l);
    char prompt[128] = "/";
    if (!lock && LOCKED) {
        if (!PENDING_PROMPT)
            PENDING_PROMPT = NEXT_PROMPT++;
        snprintf(prompt, sizeof prompt, BASE "/prompt/%u", PENDING_PROMPT);
    }
    add_path(&o, prompt);
    return r;
}

static DBusMessage *read_alias(DBusMessage *m)
{
    const char *alias = "";
    dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &alias, DBUS_TYPE_INVALID);
    const char *target = alias_target(alias);
    int c = target ? coll_index(target) : -1;
    char p[256] = "/";
    if (c >= 0)
        coll_path(c, p, sizeof p);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o;
    dbus_message_iter_init_append(r, &o);
    add_path(&o, p);
    return r;
}

static DBusMessage *set_alias_call(DBusMessage *m)
{
    const char *alias = "", *path = "/";
    dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &alias, DBUS_TYPE_OBJECT_PATH, &path, DBUS_TYPE_INVALID);
    int c, i;
    unsigned n;
    if (resolve(path, &c, &i, &n) != K_COLL)
        return error(m, E_NOOBJECT, "no such collection");
    set_alias(alias, COLL[c].name);
    return dbus_message_new_method_return(m);
}

/* a{sv}: the label in it ("org.freedesktop.Secret.Collection.Label" or ….Item.Label) and, for an
 * item, its attributes */
static void read_props(DBusMessageIter *it, const char **label, Attrs *a)
{
    *label = "";
    a->n = 0;
    if (dbus_message_iter_get_arg_type(it) != DBUS_TYPE_ARRAY)
        return;
    DBusMessageIter arr, e, v;
    dbus_message_iter_recurse(it, &arr);
    for (; dbus_message_iter_get_arg_type(&arr) == DBUS_TYPE_DICT_ENTRY; dbus_message_iter_next(&arr)) {
        const char *k;
        dbus_message_iter_recurse(&arr, &e);
        if (dbus_message_iter_get_arg_type(&e) != DBUS_TYPE_STRING)
            return;                     /* another kind of dictionary: all its entries are */
        dbus_message_iter_get_basic(&e, &k);
        dbus_message_iter_next(&e);
        if (dbus_message_iter_get_arg_type(&e) != DBUS_TYPE_VARIANT)
            return;
        dbus_message_iter_recurse(&e, &v);
        size_t kl = strlen(k);
        if (kl >= 6 && !strcmp(k + kl - 6, ".Label") && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING)
            dbus_message_iter_get_basic(&v, label);
        else if (!strcmp(k, I_ITEM ".Attributes"))
            read_attrs(&v, a);
    }
}

static DBusMessage *create_collection(DBusMessage *m)
{
    DBusMessageIter it;
    const char *label = "", *alias = "";
    Attrs a;
    if (dbus_message_iter_init(m, &it)) {
        read_props(&it, &label, &a);
        dbus_message_iter_next(&it);
        if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
            dbus_message_iter_get_basic(&it, &alias);
    }
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    int c = *alias && alias_target(alias) ? coll_index(alias_target(alias)) : -1;
    if (c < 0 && !strcmp(alias, "default") && kr_there("login"))
        return error(m, DBUS_ERROR_IO_ERROR, "the login collection can't be read");     /* no other one in its place */
    if (c < 0) {
        char name[64];
        name_from(*label ? label : *alias ? alias : "collection", name, sizeof name);
        c = new_collection(name, label);
        if (c < 0)
            return error(m, DBUS_ERROR_IO_ERROR, "the collection couldn't be made");
        if (*alias)
            set_alias(alias, name);
    }
    char p[256];
    coll_path(c, p, sizeof p);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o;
    dbus_message_iter_init_append(r, &o);
    add_path(&o, p);
    add_path(&o, "/");
    return r;
}

static DBusMessage *create_item(DBusMessage *m, int c)
{
    DBusMessageIter it;
    const char *label = "";
    Attrs a = { 0 };
    dbus_bool_t replace = FALSE;
    unsigned char *secret = NULL;
    size_t len = 0;
    char *ctype = NULL;
    if (!dbus_message_iter_init(m, &it))
        return error(m, DBUS_ERROR_INVALID_ARGS, "CreateItem(a{sv}, (oayays), b)");
    read_props(&it, &label, &a);
    dbus_message_iter_next(&it);
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    int got = read_secret(&it, &secret, &len, &ctype);
    if (got < 0)
        return error(m, E_NOSESSION, "no such session");
    if (!got)
        return error(m, DBUS_ERROR_INVALID_ARGS, "the secret couldn't be read");
    dbus_message_iter_next(&it);
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_BOOLEAN)
        dbus_message_iter_get_basic(&it, &replace);
    KrCollection *col = &COLL[c];
    int idx = -1;
    if (replace)                        /* the same attributes, all of them: that one gets the new secret */
        for (int i = 0; i < col->n_items && idx < 0; i++)
            if (col->items[i].n_attrs == a.n && matches(&col->items[i], &a))
                idx = i;
    int created = idx < 0;
    if (created) {
        KrItem *n = kr_add_item(col);
        if (!n) {
            kr_wipe(secret, len);
            free(secret);
            free(ctype);
            return error(m, DBUS_ERROR_NO_MEMORY, "no memory");
        }
        n->id = col->next_id++;
        n->created = now();
        idx = col->n_items - 1;
    }
    KrItem *item = &col->items[idx];
    free(item->label);
    item->label = strdup(label);
    if (item->secret) {
        kr_wipe(item->secret, item->secret_len);
        free(item->secret);
    }
    item->secret = secret, item->secret_len = len;
    free(item->content_type);
    item->content_type = ctype;
    for (int i = 0; i < item->n_attrs; i++) {
        free(item->attrs[i].key);
        free(item->attrs[i].value);
    }
    item->n_attrs = 0;
    for (int i = 0; i < a.n; i++)
        kr_set_attr(item, a.key[i], a.value[i]);
    item->modified = now();
    if (!save(c))
        return not_saved(m, c);
    item_signal(c, idx, created ? "ItemCreated" : "ItemChanged");
    char p[300];
    item_path(c, idx, p, sizeof p);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o;
    dbus_message_iter_init_append(r, &o);
    add_path(&o, p);
    add_path(&o, "/");
    return r;
}

static DBusMessage *delete_item(DBusMessage *m, int c, int i)
{
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    char p[300], cp[256];
    item_path(c, i, p, sizeof p);
    coll_path(c, cp, sizeof cp);
    KrCollection *col = &COLL[c];
    kr_item_free(&col->items[i]);
    memmove(&col->items[i], &col->items[i + 1], (size_t) (col->n_items - i - 1) * sizeof col->items[0]);
    col->n_items--;
    if (!save(c))
        return not_saved(m, c);
    signal_path(cp, I_COLL, "ItemDeleted", p);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o;
    dbus_message_iter_init_append(r, &o);
    add_path(&o, "/");
    return r;
}

static DBusMessage *delete_collection(DBusMessage *m, int c)
{
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    char p[256];
    coll_path(c, p, sizeof p);
    if (!kr_remove(COLL[c].name))
        return error(m, DBUS_ERROR_IO_ERROR, "the collection couldn't be deleted");
    kr_free(&COLL[c]);
    memmove(&COLL[c], &COLL[c + 1], (size_t) (N_COLL - c - 1) * sizeof COLL[0]);
    N_COLL--;
    signal_path(BASE, I_SERVICE, "CollectionDeleted", p);
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o;
    dbus_message_iter_init_append(r, &o);
    add_path(&o, "/");
    return r;
}

static DBusMessage *item_get_secret(DBusMessage *m, int c, int i)
{
    const char *sess = "/";
    dbus_message_get_args(m, NULL, DBUS_TYPE_OBJECT_PATH, &sess, DBUS_TYPE_INVALID);
    KrSession *s = session(sess);
    if (!s)
        return error(m, E_NOSESSION, "no such session");
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    DBusMessage *r = dbus_message_new_method_return(m);
    DBusMessageIter o;
    dbus_message_iter_init_append(r, &o);
    add_secret(&o, sess, s, &COLL[c].items[i]);
    return r;
}

static DBusMessage *item_set_secret(DBusMessage *m, int c, int i)
{
    DBusMessageIter it;
    unsigned char *secret = NULL;
    size_t len = 0;
    char *ctype = NULL;
    if (LOCKED)
        return error(m, E_LOCKED, "the keyring is locked");
    if (!dbus_message_iter_init(m, &it))
        return error(m, DBUS_ERROR_INVALID_ARGS, "SetSecret((oayays))");
    int got = read_secret(&it, &secret, &len, &ctype);
    if (got <= 0)
        return error(m, got < 0 ? E_NOSESSION : DBUS_ERROR_INVALID_ARGS, "the secret couldn't be read");
    KrItem *item = &COLL[c].items[i];
    if (item->secret) {
        kr_wipe(item->secret, item->secret_len);
        free(item->secret);
    }
    item->secret = secret, item->secret_len = len;
    free(item->content_type);
    item->content_type = ctype;
    item->modified = now();
    if (!save(c))
        return not_saved(m, c);
    item_signal(c, i, "ItemChanged");
    return dbus_message_new_method_return(m);
}

/* org.freedesktop.DBus.Properties: Get, GetAll, Set (Label; an item's Attributes) */
static DBusMessage *props_call(DBusMessage *m, int kind, int c, int i)
{
    const char *member = dbus_message_get_member(m), *iface = "", *name = "";
    DBusMessageIter it;
    dbus_message_iter_init(m, &it);
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
        dbus_message_iter_get_basic(&it, &iface);
    dbus_message_iter_next(&it);
    if (!strcmp(member, "GetAll")) {
        const char *const *names = kind == K_SERVICE ? SERVICE_PROPS : kind == K_COLL ? COLL_PROPS
                                 : kind == K_ITEM ? ITEM_PROPS : NULL;
        DBusMessage *r = dbus_message_new_method_return(m);
        DBusMessageIter o, d, e;
        dbus_message_iter_init_append(r, &o);
        dbus_message_iter_open_container(&o, DBUS_TYPE_ARRAY, "{sv}", &d);
        for (int k = 0; names && names[k]; k++) {
            dbus_message_iter_open_container(&d, DBUS_TYPE_DICT_ENTRY, NULL, &e);
            add_str(&e, names[k]);
            property(&e, kind, c, i, names[k]);
            dbus_message_iter_close_container(&d, &e);
        }
        dbus_message_iter_close_container(&o, &d);
        return r;
    }
    if (dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING)
        dbus_message_iter_get_basic(&it, &name);
    dbus_message_iter_next(&it);
    if (!strcmp(member, "Get")) {
        DBusMessage *r = dbus_message_new_method_return(m);
        DBusMessageIter o;
        dbus_message_iter_init_append(r, &o);
        if (!property(&o, kind, c, i, name)) {
            dbus_message_unref(r);
            return error(m, DBUS_ERROR_UNKNOWN_PROPERTY, name);
        }
        return r;
    }
    if (!strcmp(member, "Set")) {
        DBusMessageIter v;
        if (dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_VARIANT)
            return error(m, DBUS_ERROR_INVALID_ARGS, "Set(s, s, v)");
        if (LOCKED)
            return error(m, E_LOCKED, "the keyring is locked");
        dbus_message_iter_recurse(&it, &v);
        if (!strcmp(name, "Label") && dbus_message_iter_get_arg_type(&v) == DBUS_TYPE_STRING &&
            (kind == K_COLL || kind == K_ITEM)) {
            const char *l;
            dbus_message_iter_get_basic(&v, &l);
            char **target = kind == K_COLL ? &COLL[c].label : &COLL[c].items[i].label;
            free(*target);
            *target = strdup(l);
        } else if (!strcmp(name, "Attributes") && kind == K_ITEM) {
            Attrs a = { 0 };
            read_attrs(&v, &a);
            KrItem *item = &COLL[c].items[i];
            for (int k = 0; k < item->n_attrs; k++) {
                free(item->attrs[k].key);
                free(item->attrs[k].value);
            }
            item->n_attrs = 0;
            for (int k = 0; k < a.n; k++)
                kr_set_attr(item, a.key[k], a.value[k]);
        } else {
            return error(m, DBUS_ERROR_PROPERTY_READ_ONLY, name);
        }
        if (kind == K_ITEM)
            COLL[c].items[i].modified = now();
        if (!save(c))
            return not_saved(m, c);
        if (kind == K_ITEM)
            item_signal(c, i, "ItemChanged");
        return dbus_message_new_method_return(m);
    }
    (void) iface;
    return error(m, DBUS_ERROR_UNKNOWN_METHOD, member);
}

/* the prompt: Prompt asks for the password (main.c); Completed comes when it's done */
static void prompt_completed(int dismissed)
{
    if (!PENDING_PROMPT)
        return;
    char p[128];
    snprintf(p, sizeof p, BASE "/prompt/%u", PENDING_PROMPT);
    DBusMessage *s = dbus_message_new_signal(p, I_PROMPT, "Completed");
    DBusMessageIter it, v, a;
    dbus_message_iter_init_append(s, &it);
    dbus_bool_t d = dismissed ? TRUE : FALSE;
    dbus_message_iter_append_basic(&it, DBUS_TYPE_BOOLEAN, &d);
    dbus_message_iter_open_container(&it, DBUS_TYPE_VARIANT, "ao", &v);
    dbus_message_iter_open_container(&v, DBUS_TYPE_ARRAY, "o", &a);
    char cp[256];
    for (int c = 0; !dismissed && c < N_COLL; c++) {
        coll_path(c, cp, sizeof cp);
        add_path(&a, cp);
    }
    dbus_message_iter_close_container(&v, &a);
    dbus_message_iter_close_container(&it, &v);
    dbus_connection_send(BUS, s, NULL);
    dbus_message_unref(s);
    PENDING_PROMPT = 0;
}

/* questions that need the contents (all but sessions, prompts, Unlock/Lock and reading
 * properties) wait while the keyring is locked */
static int needs_contents(int kind, const char *iface, const char *member)
{
    if (kind == K_SESSION || kind == K_PROMPT)
        return 0;
    if (!strcmp(iface, I_PROPS))
        return !strcmp(member, "Set");
    return strcmp(member, "OpenSession") && strcmp(member, "Unlock") && strcmp(member, "Lock");
}

static DBusHandlerResult handle(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) data;
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_METHOD_CALL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    const char *iface = dbus_message_get_interface(m), *member = dbus_message_get_member(m);
    if (!member)                        /* D-Bus never sends a call without one; any program can talk
                                         * to us, so it's checked anyway */
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (LOCKED && ASK && N_WAITING < MAX_WAITING &&
        needs_contents(resolve(dbus_message_get_path(m), &(int){ 0 }, &(int){ 0 }, &(unsigned){ 0 }),
                       iface ? iface : "", member ? member : "")) {
        WAITING[N_WAITING++] = dbus_message_ref(m);   /* answered once it's open (or not) */
        ASK();
        return DBUS_HANDLER_RESULT_HANDLED;
    }
    int c, i;
    unsigned n;
    int kind = resolve(dbus_message_get_path(m), &c, &i, &n);
    DBusMessage *r = NULL;
    if (!iface)
        iface = "";
    if (kind == K_NONE) {
        r = error(m, E_NOOBJECT, "no such object");
    } else if (!strcmp(iface, I_PROPS)) {
        r = props_call(m, kind, c, i);
    } else if (kind == K_SERVICE) {
        if (!strcmp(member, "OpenSession"))
            r = open_session(m);
        else if (!strcmp(member, "SearchItems"))
            r = search(m, -1);
        else if (!strcmp(member, "GetSecrets"))
            r = get_secrets(m);
        else if (!strcmp(member, "Unlock"))
            r = unlock(m, 0);
        else if (!strcmp(member, "Lock"))
            r = unlock(m, 1);
        else if (!strcmp(member, "ReadAlias"))
            r = read_alias(m);
        else if (!strcmp(member, "SetAlias"))
            r = set_alias_call(m);
        else if (!strcmp(member, "CreateCollection"))
            r = create_collection(m);
    } else if (kind == K_COLL) {
        if (!strcmp(member, "CreateItem"))
            r = create_item(m, c);
        else if (!strcmp(member, "SearchItems"))
            r = search(m, c);
        else if (!strcmp(member, "Delete"))
            r = delete_collection(m, c);
    } else if (kind == K_ITEM) {
        if (!strcmp(member, "GetSecret"))
            r = item_get_secret(m, c, i);
        else if (!strcmp(member, "SetSecret"))
            r = item_set_secret(m, c, i);
        else if (!strcmp(member, "Delete"))
            r = delete_item(m, c, i);
    } else if (kind == K_SESSION && !strcmp(member, "Close")) {
        for (int k = 0; k < MAX_SESSIONS; k++)
            if (SESS[k].id == n) {
                kr_wipe(&SESS[k], sizeof SESS[k]);
                SESS[k].id = 0;
            }
        r = dbus_message_new_method_return(m);
    } else if (kind == K_PROMPT) {
        if (!strcmp(member, "Prompt")) {
            r = dbus_message_new_method_return(m);
            if (n == PENDING_PROMPT && ASK)
                ASK();                  /* the window; kr_service_unlocked or _dismissed follows */
            else if (n != PENDING_PROMPT || !LOCKED)
                prompt_completed(0);
        } else if (!strcmp(member, "Dismiss")) {
            r = dbus_message_new_method_return(m);
            prompt_completed(1);
        }
    }
    if (!r)
        r = error(m, DBUS_ERROR_UNKNOWN_METHOD, member ? member : "?");
    dbus_connection_send(bus, r, NULL);
    dbus_message_unref(r);
    return DBUS_HANDLER_RESULT_HANDLED;
}

/* a program left the bus: its sessions go. Only when the bus itself says so: any program may send a
 * signal with this interface and name, only the sender can't be made up (security review: a fake
 * "Chromium left" wiped Chromium's session) */
static DBusHandlerResult filter(DBusConnection *bus, DBusMessage *m, void *data)
{
    (void) bus; (void) data;
    const char *from = dbus_message_get_sender(m);
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged") && from &&
        !strcmp(from, "org.freedesktop.DBus")) {
        const char *name, *old_owner, *new_owner;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old_owner, DBUS_TYPE_STRING,
                                  &new_owner, DBUS_TYPE_INVALID) && !*new_owner)
            for (int k = 0; k < MAX_SESSIONS; k++)
                if (SESS[k].id && !strcmp(SESS[k].owner, name)) {
                    kr_wipe(&SESS[k], sizeof SESS[k]);
                    SESS[k].id = 0;
                }
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

/* ---- for others in this program (the NetworkManager agent): the open login collection ---- */
/* the secret of the item whose attributes include all of these (key, value pairs, n of them) */
const KrItem *kr_find(const char *const *pairs, int n)
{
    int c = coll_index("login");
    if (LOCKED || c < 0)
        return NULL;
    for (int i = 0; i < COLL[c].n_items; i++) {
        int ok = 1;
        for (int k = 0; k < n && ok; k++) {
            const char *v = kr_get_attr(&COLL[c].items[i], pairs[2 * k]);
            ok = v && !strcmp(v, pairs[2 * k + 1]);
        }
        if (ok)
            return &COLL[c].items[i];
    }
    return NULL;
}

/* keep a secret with these attributes (replacing one with the same ones) */
int kr_keep(const char *label, const char *const *pairs, int n, const char *secret)
{
    int c = coll_index("login");
    if (LOCKED || c < 0)
        return 0;
    KrCollection *col = &COLL[c];
    KrItem *it = (KrItem *) kr_find(pairs, n);
    int idx = it ? (int) (it - col->items) : -1;
    if (!it) {
        it = kr_add_item(col);
        if (!it)
            return 0;
        it->id = col->next_id++;
        it->created = now();
        for (int k = 0; k < n; k++)
            kr_set_attr(it, pairs[2 * k], pairs[2 * k + 1]);
        idx = col->n_items - 1;
    }
    free(it->label);
    it->label = strdup(label);
    if (it->secret) {
        kr_wipe(it->secret, it->secret_len);
        free(it->secret);
    }
    it->secret_len = strlen(secret);
    it->secret = (unsigned char *) strdup(secret);
    free(it->content_type);
    it->content_type = strdup("text/plain");
    it->modified = now();
    if (!save(c)) {
        not_saved(NULL, c);
        return 0;
    }
    item_signal(c, idx, "ItemChanged");
    return 1;
}

/* forget every secret whose attributes include these */
void kr_forget(const char *const *pairs, int n)
{
    int c = coll_index("login");
    const KrItem *it;
    while (c >= 0 && (it = kr_find(pairs, n))) {
        int i = (int) (it - COLL[c].items);
        char p[300], cp[256];
        item_path(c, i, p, sizeof p);
        coll_path(c, cp, sizeof cp);
        kr_item_free(&COLL[c].items[i]);
        memmove(&COLL[c].items[i], &COLL[c].items[i + 1], (size_t) (COLL[c].n_items - i - 1) * sizeof COLL[c].items[0]);
        COLL[c].n_items--;
        if (!save(c)) {
            not_saved(NULL, c);
            return;
        }
        signal_path(cp, I_COLL, "ItemDeleted", p);
    }
}

int kr_is_open(void)
{
    return !LOCKED;
}

/* ---- for main.c ---- */
static char UNREAD[64];                 /* a collection that's there and can't be read */

const char *kr_service_unread(void)
{
    static char p[1200];
    snprintf(p, sizeof p, "%s/%s.kr", kr_dir(), UNREAD);
    return *UNREAD ? p : NULL;
}

static void load_all(void)
{
    char names[MAX_COLL][64];
    int n = kr_collections(names, MAX_COLL);
    for (int k = 0; k < N_COLL; k++)
        kr_free(&COLL[k]);
    N_COLL = 0;
    *UNREAD = 0;
    for (int k = 0; k < n; k++)
        if (kr_load(names[k], &COLL[N_COLL]))
            N_COLL++;
        else {
            fprintf(stderr, "slynx-keyring: couldn't read the collection %s\n", names[k]);
            if (!*UNREAD || !strcmp(names[k], "login"))
                snprintf(UNREAD, sizeof UNREAD, "%.63s", names[k]);
        }
    LOCKED = 0;
    if (coll_index("login") < 0)        /* every keyring has its login collection (one that can't be read stays) */
        new_collection("login", "Login");
    set_alias("default", "login");
}

/* the held questions: now answered (open), or refused (dismissed) */
static void answer_waiting(int open)
{
    int n = N_WAITING;
    N_WAITING = 0;
    for (int i = 0; i < n; i++) {
        DBusMessage *m = WAITING[i];
        if (open) {
            handle(BUS, m, NULL);
        } else {
            const char *member = dbus_message_get_member(m);
            DBusMessage *r;
            if (member && !strcmp(member, "SearchItems")) {   /* nothing found: empty lists */
                r = dbus_message_new_method_return(m);
                DBusMessageIter o, l;
                dbus_message_iter_init_append(r, &o);
                int lists = strcmp(dbus_message_get_path(m), BASE) ? 1 : 2;
                for (int k = 0; k < lists; k++) {
                    dbus_message_iter_open_container(&o, DBUS_TYPE_ARRAY, "o", &l);
                    dbus_message_iter_close_container(&o, &l);
                }
            } else {
                r = error(m, E_LOCKED, "the keyring stays locked");
            }
            dbus_connection_send(BUS, r, NULL);
            dbus_message_unref(r);
        }
        dbus_message_unref(m);
    }
    dbus_connection_flush(BUS);
}

void kr_service_unlocked(void)
{
    load_all();
    answer_waiting(1);
    char p[256];
    for (int c = 0; c < N_COLL; c++) {
        coll_path(c, p, sizeof p);
        signal_path(BASE, I_SERVICE, "CollectionChanged", p);
    }
    prompt_completed(0);
}

void kr_service_dismissed(void)
{
    prompt_completed(1);
    answer_waiting(0);
}

int kr_service_start(DBusConnection *bus, void (*ask)(void))
{
    BUS = bus;
    ASK = ask;
    set_alias("default", "login");
    if (kr_unlocked())
        load_all();
    static const DBusObjectPathVTable vt = { .message_function = handle };
    if (!dbus_connection_register_fallback(bus, BASE, &vt, NULL))
        return 0;
    dbus_bus_add_match(bus, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged'", NULL);
    dbus_connection_add_filter(bus, filter, NULL, NULL);
    return 1;
}
