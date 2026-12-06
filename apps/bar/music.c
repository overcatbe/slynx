/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxbar's music widget: MPRIS, the D-Bus interface every player has (VLC, Strawberry, Audacious
 * with its plugin, Spotify, the browsers for YouTube and the like; mpv only with mpv-mpris). Its
 * own connection to the session bus; every call is sent and answered later, so a player that
 * hangs never holds the bar. What the bus says: a player came or went (NameOwnerChanged), it plays
 * something else or stopped (PropertiesChanged). */
#define _GNU_SOURCE
#include "music.h"
#include <dbus/dbus.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MPRIS "org.mpris.MediaPlayer2"
#define PREFIX "org.mpris.MediaPlayer2."
#define PATH "/org/mpris/MediaPlayer2"
#define PLAYER "org.mpris.MediaPlayer2.Player"
#define PROPS "org.freedesktop.DBus.Properties"

static DBusConnection *BUS;
static void (*CHANGED)(void);
static MusicPlayer P[MUSIC_MAX];
static int N;
static char FOLLOW[160];                /* picked by hand */
static unsigned long CLOCK;

static void tell(void)
{
    if (CHANGED)
        CHANGED();
}

static MusicPlayer *by_bus(const char *bus)
{
    for (int i = 0; i < N; i++)
        if (!strcmp(P[i].bus, bus))
            return &P[i];
    return NULL;
}

static MusicPlayer *by_owner(const char *owner)
{
    for (int i = 0; i < N; i++)
        if (!strcmp(P[i].owner, owner))
            return &P[i];
    return NULL;
}

/* ---- calls, answered later ---- */
typedef void (*Answer)(MusicPlayer *p, DBusMessage *r);

typedef struct {
    char bus[160];
    Answer answer;
} Ask;

static void answered(DBusPendingCall *pc, void *data)
{
    Ask *a = data;
    DBusMessage *r = dbus_pending_call_steal_reply(pc);
    if (r && dbus_message_get_type(r) == DBUS_MESSAGE_TYPE_METHOD_RETURN) {
        MusicPlayer *p = a->bus[0] ? by_bus(a->bus) : NULL;
        if (p || !a->bus[0])
            a->answer(p, r);
    }
    if (r)
        dbus_message_unref(r);
    dbus_pending_call_unref(pc);
}

static void ask(const char *dest, const char *path, const char *iface, const char *method, const char *arg,
                const char *for_bus, Answer answer)
{
    DBusMessage *m = dbus_message_new_method_call(dest, path, iface, method);
    if (!m)
        return;
    if (arg)
        dbus_message_append_args(m, DBUS_TYPE_STRING, &arg, DBUS_TYPE_INVALID);
    DBusPendingCall *pc = NULL;
    if (dbus_connection_send_with_reply(BUS, m, &pc, 3000) && pc) {
        Ask *a = calloc(1, sizeof *a);
        if (a) {
            snprintf(a->bus, sizeof a->bus, "%s", for_bus ? for_bus : "");
            a->answer = answer;
            dbus_pending_call_set_notify(pc, answered, a, free);
        } else {
            dbus_pending_call_unref(pc);
        }
    }
    dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

/* ---- what they say ---- */
static void variant_string(DBusMessageIter *v, char *out, size_t n)
{
    int t = dbus_message_iter_get_arg_type(v);
    if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH) {
        const char *s;
        dbus_message_iter_get_basic(v, &s);
        snprintf(out, n, "%s", s);
    } else if (t == DBUS_TYPE_ARRAY && dbus_message_iter_get_element_type(v) == DBUS_TYPE_STRING) {
        DBusMessageIter a;                  /* xesam:artist is a list: "A, B" */
        dbus_message_iter_recurse(v, &a);
        *out = 0;
        size_t len = 0;
        while (dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRING) {
            const char *s;
            dbus_message_iter_get_basic(&a, &s);
            len += (size_t) snprintf(out + len, len < n ? n - len : 0, "%s%s", len ? ", " : "", s);
            if (len >= n)
                break;
            dbus_message_iter_next(&a);
        }
    }
}

static int variant_bool(DBusMessageIter *v)
{
    dbus_bool_t b = 0;
    if (dbus_message_iter_get_arg_type(v) == DBUS_TYPE_BOOLEAN)
        dbus_message_iter_get_basic(v, &b);
    return b != 0;
}

static void metadata(MusicPlayer *p, DBusMessageIter *v)
{
    p->title[0] = p->artist[0] = 0;
    if (dbus_message_iter_get_arg_type(v) != DBUS_TYPE_ARRAY)
        return;
    DBusMessageIter d;
    dbus_message_iter_recurse(v, &d);
    while (dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter e, val;
        const char *k;
        dbus_message_iter_recurse(&d, &e);
        dbus_message_iter_get_basic(&e, &k);
        dbus_message_iter_next(&e);
        dbus_message_iter_recurse(&e, &val);
        if (!strcmp(k, "xesam:title"))
            variant_string(&val, p->title, sizeof p->title);
        else if (!strcmp(k, "xesam:artist"))
            variant_string(&val, p->artist, sizeof p->artist);
        dbus_message_iter_next(&d);
    }
}

/* a{sv} of the Player's properties, or of MediaPlayer2's */
static void properties(MusicPlayer *p, DBusMessageIter *dict)
{
    DBusMessageIter d;
    dbus_message_iter_recurse(dict, &d);
    while (dbus_message_iter_get_arg_type(&d) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter e, v;
        const char *k;
        dbus_message_iter_recurse(&d, &e);
        dbus_message_iter_get_basic(&e, &k);
        dbus_message_iter_next(&e);
        dbus_message_iter_recurse(&e, &v);
        if (!strcmp(k, "PlaybackStatus")) {
            char s[32] = "";
            variant_string(&v, s, sizeof s);
            int was = p->state;
            p->state = !strcmp(s, "Playing") ? MUSIC_PLAYING : !strcmp(s, "Paused") ? MUSIC_PAUSED : MUSIC_STOPPED;
            if (p->state == MUSIC_PLAYING && was != MUSIC_PLAYING)
                p->played = ++CLOCK;
        } else if (!strcmp(k, "Metadata")) {
            metadata(p, &v);
        } else if (!strcmp(k, "CanGoNext")) {
            p->can_next = variant_bool(&v);
        } else if (!strcmp(k, "CanGoPrevious")) {
            p->can_prev = variant_bool(&v);
        } else if (!strcmp(k, "CanPlay")) {
            p->can_play = variant_bool(&v);
        } else if (!strcmp(k, "CanPause")) {
            p->can_pause = variant_bool(&v);
        } else if (!strcmp(k, "CanRaise")) {
            p->can_raise = variant_bool(&v);
        } else if (!strcmp(k, "Identity")) {
            variant_string(&v, p->name, sizeof p->name);
        }
        dbus_message_iter_next(&d);
    }
}

static void got_all(MusicPlayer *p, DBusMessage *r)
{
    DBusMessageIter it;
    if (!dbus_message_iter_init(r, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return;
    properties(p, &it);
    tell();
}

static void got_owner(MusicPlayer *p, DBusMessage *r)
{
    const char *o = NULL;
    if (dbus_message_get_args(r, NULL, DBUS_TYPE_STRING, &o, DBUS_TYPE_INVALID) && o)
        snprintf(p->owner, sizeof p->owner, "%s", o);
}

static void add(const char *bus, const char *owner)
{
    if (strncmp(bus, PREFIX, strlen(PREFIX)) || by_bus(bus) || N == MUSIC_MAX)
        return;
    MusicPlayer *p = &P[N++];
    memset(p, 0, sizeof *p);
    snprintf(p->bus, sizeof p->bus, "%s", bus);
    /* its name until it says its own: "vlc" from org.mpris.MediaPlayer2.vlc(.instance123) */
    snprintf(p->name, sizeof p->name, "%.*s", (int) strcspn(bus + strlen(PREFIX), "."), bus + strlen(PREFIX));
    if (owner && *owner)
        snprintf(p->owner, sizeof p->owner, "%s", owner);
    else
        ask("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "GetNameOwner", bus, bus, got_owner);
    ask(bus, PATH, PROPS, "GetAll", MPRIS, bus, got_all);
    ask(bus, PATH, PROPS, "GetAll", PLAYER, bus, got_all);
}

static void drop(const char *bus)
{
    for (int i = 0; i < N; i++)
        if (!strcmp(P[i].bus, bus)) {
            memmove(P + i, P + i + 1, sizeof *P * (size_t) (N - i - 1));
            N--;
            if (!strcmp(FOLLOW, bus))
                FOLLOW[0] = 0;
            tell();
            return;
        }
}

static void got_names(MusicPlayer *p, DBusMessage *r)
{
    (void) p;
    DBusMessageIter it, a;
    if (!dbus_message_iter_init(r, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return;
    dbus_message_iter_recurse(&it, &a);
    while (dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_STRING) {
        const char *s;
        dbus_message_iter_get_basic(&a, &s);
        add(s, NULL);
        dbus_message_iter_next(&a);
    }
    tell();
}

static DBusHandlerResult filter(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged")) {
        const char *name, *old, *now;
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_STRING, &old, DBUS_TYPE_STRING, &now,
                                  DBUS_TYPE_INVALID) &&
            !strncmp(name, PREFIX, strlen(PREFIX))) {
            if (!*now)
                drop(name);
            else if (!by_bus(name))
                add(name, now);
            else
                snprintf(by_bus(name)->owner, sizeof P[0].owner, "%s", now);
        }
    } else if (dbus_message_is_signal(m, PROPS, "PropertiesChanged") && dbus_message_has_path(m, PATH)) {
        MusicPlayer *p = dbus_message_get_sender(m) ? by_owner(dbus_message_get_sender(m)) : NULL;
        DBusMessageIter it;
        const char *iface;
        if (p && dbus_message_iter_init(m, &it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_STRING) {
            dbus_message_iter_get_basic(&it, &iface);
            if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY)
                properties(p, &it);
            /* some only say a property changed, not to what: asked again */
            if (dbus_message_iter_next(&it) && dbus_message_iter_get_arg_type(&it) == DBUS_TYPE_ARRAY) {
                DBusMessageIter inv;
                dbus_message_iter_recurse(&it, &inv);
                if (dbus_message_iter_get_arg_type(&inv) == DBUS_TYPE_STRING)
                    ask(p->bus, PATH, PROPS, "GetAll", iface, p->bus, got_all);
            }
            tell();
        }
    }
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void lost(SxApp *app)
{
    (void) app;
    BUS = NULL;
    N = 0;
    tell();
}

void music_start(SxApp *app, void (*changed)(void))
{
    CHANGED = changed;
    if (BUS)
        return;
    BUS = dbus_bus_get_private(DBUS_BUS_SESSION, NULL);
    if (!BUS)
        return;
    dbus_connection_set_exit_on_disconnect(BUS, FALSE);
    dbus_bus_add_match(BUS, "type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                            "member='NameOwnerChanged',arg0namespace='" MPRIS "'", NULL);
    dbus_bus_add_match(BUS, "type='signal',interface='" PROPS "',member='PropertiesChanged',path='" PATH "'", NULL);
    dbus_connection_add_filter(BUS, filter, NULL, NULL);
    sx_dbus_watch(app, BUS, lost);
    ask("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus", "ListNames", NULL, NULL, got_names);
}

int music_count(void)
{
    return N;
}

const MusicPlayer *music_player(int i)
{
    return i >= 0 && i < N ? &P[i] : NULL;
}

int music_current(void)
{
    int best = -1;
    for (int i = 0; i < N; i++)
        if (FOLLOW[0] && !strcmp(P[i].bus, FOLLOW))
            return i;
    for (int i = 0; i < N; i++)         /* playing: the one that began last */
        if (P[i].state == MUSIC_PLAYING && (best < 0 || P[i].played > P[best].played))
            best = i;
    if (best >= 0)
        return best;
    for (int i = 0; i < N; i++)         /* else the one that played last, else the first */
        if (best < 0 || P[i].played > P[best].played)
            best = i;
    return best;
}

void music_follow(int i)
{
    if (i >= 0 && i < N)
        snprintf(FOLLOW, sizeof FOLLOW, "%s", P[i].bus);
    tell();
}

static void send(const char *bus, const char *iface, const char *method)
{
    DBusMessage *m = dbus_message_new_method_call(bus, PATH, iface, method);
    if (!m)
        return;
    dbus_message_set_no_reply(m, TRUE);
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

void music_send(const char *method)
{
    int i = music_current();
    if (BUS && i >= 0)
        send(P[i].bus, PLAYER, method);
}

void music_raise(void)
{
    int i = music_current();
    if (BUS && i >= 0)
        send(P[i].bus, MPRIS, "Raise");
}
