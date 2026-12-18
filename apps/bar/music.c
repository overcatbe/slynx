/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxbar's music widget: MPRIS, the D-Bus interface every player has (VLC, Strawberry, Audacious
 * with its plugin, Spotify, the browsers for YouTube and the like; mpv only with mpv-mpris). Its
 * own connection to the session bus; every call is sent and answered later, so a player that
 * hangs never holds the bar. What the bus says: a player came or went (NameOwnerChanged), it plays
 * something else or stopped (PropertiesChanged).
 *
 * MPD as one more player, if its address is set (slynxsys → slynxbar → Widgets → Music): its own
 * protocol, text lines over TCP or a socket; "idle player" waits until it plays something else, so
 * it is never asked over and over. Gone: tried again every 10 seconds. */
#define _GNU_SOURCE
#include "music.h"
#include <dbus/dbus.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define MPRIS "org.mpris.MediaPlayer2"
#define PREFIX "org.mpris.MediaPlayer2."
#define PATH "/org/mpris/MediaPlayer2"
#define PLAYER "org.mpris.MediaPlayer2.Player"
#define PROPS "org.freedesktop.DBus.Properties"

static DBusConnection *BUS;
static void (*CHANGED)(void);
static MusicPlayer P[MUSIC_MAX];
static int N;
static char FOLLOW[160], FOLLOW_ID[64]; /* picked by hand: that one, or (started again) its program */
static char CHOSEN[96];                 /* the name of the one picked or preferred, as it said it */
static char PREFER[64];                 /* slynxsys → slynxbar → Widgets → Music, or the music menu */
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
        } else if (!strcmp(k, "DesktopEntry")) {
            variant_string(&v, p->desktop, sizeof p->desktop);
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
    snprintf(p->id, sizeof p->id, "%.*s", (int) strcspn(bus + strlen(PREFIX), "."), bus + strlen(PREFIX));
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
    for (int i = N - 1; i >= 0; i--)    /* the D-Bus players gone; MPD stays */
        if (strcmp(P[i].bus, "mpd")) {
            memmove(P + i, P + i + 1, sizeof *P * (size_t) (N - i - 1));
            N--;
        }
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

/* the one chosen, picked or preferred: -1 it isn't there (now) */
static int chosen(void)
{
    if (FOLLOW[0]) {
        for (int i = 0; i < N; i++)
            if (!strcmp(P[i].bus, FOLLOW))
                return i;
        for (int i = 0; i < N; i++)     /* started again: another name on the bus */
            if (!strcmp(P[i].id, FOLLOW_ID))
                return i;
        return -1;
    }
    for (int i = 0; i < N; i++)
        if (music_is_preferred(&P[i]))
            return i;
    return -1;
}

/* nobody chosen, or the chosen one gone: playing, the one that began last */
static int last_playing(void)
{
    int best = -1;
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

int music_is_chosen(void)
{
    return FOLLOW[0] || PREFER[0];
}

/* the chosen one, and only that (SCerovec: MPD away for a moment, a video took its place); it isn't
 * there: -1, waited for */
int music_current(void)
{
    if (!music_is_chosen())
        return last_playing();
    int i = chosen();
    if (i >= 0)
        snprintf(CHOSEN, sizeof CHOSEN, "%s", P[i].name);
    return i;
}

const char *music_waiting(void)
{
    if (!music_is_chosen() || chosen() >= 0)
        return NULL;
    if (!CHOSEN[0]) {                   /* never there yet: "Strawberry" from org.….strawberry */
        const char *id = FOLLOW[0] ? FOLLOW_ID : PREFER, *dot = strrchr(id, '.');
        snprintf(CHOSEN, sizeof CHOSEN, "%s", !strcmp(id, "mpd") ? "MPD" : dot && dot[1] ? dot + 1 : id);
        if (CHOSEN[0] >= 'a' && CHOSEN[0] <= 'z')
            CHOSEN[0] = (char) (CHOSEN[0] - 'a' + 'A');
    }
    return CHOSEN;
}

void music_prefer(const char *id)
{
    if (!strcmp(PREFER, id ? id : ""))
        return;                         /* as it was (a bar's other setting saved) */
    snprintf(PREFER, sizeof PREFER, "%s", id ? id : "");
    FOLLOW[0] = CHOSEN[0] = 0;
    tell();
}

const char *music_preferred(void)
{
    return PREFER;
}

/* slynxsys saves a desktop id ("org.strawberrymusicplayer.strawberry"), the bar's menu the bus
 * name's ("strawberry"): either, or their last parts alike */
static int same_name(const char *a, const char *b)
{
    if (!*a || !*b)
        return 0;
    const char *da = strrchr(a, '.'), *db = strrchr(b, '.');
    return !strcasecmp(a, b) || !strcasecmp(da ? da + 1 : a, db ? db + 1 : b);
}

int music_is_preferred(const MusicPlayer *p)
{
    return p && PREFER[0] && (same_name(PREFER, p->id) || same_name(PREFER, p->desktop));
}

void music_follow(int i)
{
    FOLLOW[0] = CHOSEN[0] = 0;
    if (i >= 0 && i < N) {
        snprintf(FOLLOW, sizeof FOLLOW, "%s", P[i].bus);
        snprintf(FOLLOW_ID, sizeof FOLLOW_ID, "%s", P[i].id);
    }
    tell();
}

static void bus_send(const char *bus, const char *iface, const char *method)
{
    DBusMessage *m = dbus_message_new_method_call(bus, PATH, iface, method);
    if (!m)
        return;
    dbus_message_set_no_reply(m, TRUE);
    dbus_connection_send(BUS, m, NULL);
    dbus_message_unref(m);
    dbus_connection_flush(BUS);
}

static void mpd_send(const char *method);

static void send_to(int i, const char *method)
{
    if (i >= 0 && !strcmp(P[i].bus, "mpd"))
        mpd_send(method);
    else if (BUS && i >= 0)
        bus_send(P[i].bus, PLAYER, method);
}

void music_send(const char *method)
{
    send_to(music_current(), method);
}

void music_key(const char *method)
{
    int i = music_current();
    send_to(i >= 0 ? i : last_playing(), method);
}

static char EDITOR[256];                /* MPD's playlist editor (bar.c starts it): set or not */

void music_raise(void)                  /* MPD's editor: bar.c (editor_run) */
{
    int i = music_current();
    if (BUS && i >= 0 && strcmp(P[i].bus, "mpd"))
        bus_send(P[i].bus, MPRIS, "Raise");
}

/* ---- MPD ---- */
enum { MPD_HELLO, MPD_PASSWORD, MPD_ROUND, MPD_IDLE };
static struct {
    SxApp *app;
    char addr[256];                     /* where: host[:port], password@host[:port], /a/socket */
    int automatic;                      /* the setting empty: found on this machine, if mpd is installed */
    int fd;                             /* -1: not connected */
    int stage;                          /* MPD_*: what the next answer is to */
    int retry;                          /* a try again is waiting */
    char pend[48];                      /* a command for after the idle or the round */
    char in[8192];
    size_t n_in;
    int state;
    char title[256], artist[256], name[256], file[256];
} MPD = { .fd = -1 };

static void mpd_connect(void);

static void mpd_retry(SxApp *app, void *data)
{
    (void) app; (void) data;
    MPD.retry = 0;
    mpd_connect();
}

static void mpd_close(int again)
{
    if (MPD.fd >= 0) {
        sx_unwatch(MPD.app, MPD.fd);
        close(MPD.fd);
        MPD.fd = -1;
    }
    drop("mpd");
    if (again && (MPD.addr[0] || MPD.automatic) && !MPD.retry) {
        MPD.retry = 1;
        sx_after(MPD.app, 10000, mpd_retry, NULL);
    }
}

static void mpd_write(const char *s)
{
    size_t n = strlen(s);
    while (n && MPD.fd >= 0) {
        ssize_t k = write(MPD.fd, s, n);
        if (k > 0) {
            s += k, n -= (size_t) k;
        } else if (k < 0 && (errno == EAGAIN || errno == EINTR)) {
            usleep(1000);               /* a few lines: the socket takes them at once */
        } else {
            mpd_close(1);
            return;
        }
    }
}

/* a command (or none), then what plays now, in one list: one OK at its end */
static void mpd_round(const char *cmd)
{
    char out[256];
    snprintf(out, sizeof out, "command_list_begin\n%s%sstatus\ncurrentsong\ncommand_list_end\n", cmd ? cmd : "",
             cmd ? "\n" : "");
    MPD.state = MUSIC_STOPPED;
    MPD.title[0] = MPD.artist[0] = MPD.name[0] = MPD.file[0] = 0;
    MPD.stage = MPD_ROUND;
    mpd_write(out);
}

/* the round's answer, into the list of players */
static void mpd_show(void)
{
    MusicPlayer *p = by_bus("mpd");
    if (!p) {
        if (N == MUSIC_MAX)
            return;
        p = &P[N++];
        memset(p, 0, sizeof *p);
        snprintf(p->bus, sizeof p->bus, "mpd");
        snprintf(p->id, sizeof p->id, "mpd");
        snprintf(p->name, sizeof p->name, "MPD");
    }
    if (MPD.state == MUSIC_PLAYING && p->state != MUSIC_PLAYING)
        p->played = ++CLOCK;
    p->state = MPD.state;
    const char *f = strrchr(MPD.file, '/');     /* no title: a stream's name, else the file's */
    snprintf(p->title, sizeof p->title, "%s", MPD.title[0] ? MPD.title : MPD.name[0] ? MPD.name : f ? f + 1 : MPD.file);
    snprintf(p->artist, sizeof p->artist, "%s", MPD.artist);
    p->can_next = p->can_prev = p->can_play = p->can_pause = 1;
    p->can_raise = EDITOR[0] != 0;
    tell();
}

static void mpd_line(const char *l)
{
    int ok = !strcmp(l, "OK"), ack = !strncmp(l, "ACK ", 4);
    switch (MPD.stage) {
    case MPD_HELLO:
        if (strncmp(l, "OK MPD ", 7)) {
            mpd_close(1);
            return;
        }
        if (strchr(MPD.addr, '@') && MPD.addr[0] != '/') {
            char out[300];
            snprintf(out, sizeof out, "password %.*s\n", (int) strcspn(MPD.addr, "@"), MPD.addr);
            MPD.stage = MPD_PASSWORD;
            mpd_write(out);
        } else {
            mpd_round(NULL);
        }
        return;
    case MPD_PASSWORD:
        if (ok)
            mpd_round(NULL);
        else if (ack)
            mpd_close(0);               /* a wrong password: not again and again */
        return;
    case MPD_ROUND:
        if (ok || ack) {
            mpd_show();
            if (MPD.pend[0]) {          /* pressed meanwhile */
                char c[48];
                snprintf(c, sizeof c, "%s", MPD.pend);
                MPD.pend[0] = 0;
                mpd_round(c);
            } else {
                MPD.stage = MPD_IDLE;
                mpd_write("idle player\n");
            }
            return;
        }
        if (!strncmp(l, "state: ", 7))
            MPD.state = !strcmp(l + 7, "play") ? MUSIC_PLAYING : !strcmp(l + 7, "pause") ? MUSIC_PAUSED : MUSIC_STOPPED;
        else if (!strncmp(l, "Title: ", 7))
            snprintf(MPD.title, sizeof MPD.title, "%s", l + 7);
        else if (!strncmp(l, "Artist: ", 8))
            snprintf(MPD.artist, sizeof MPD.artist, "%s", l + 8);
        else if (!strncmp(l, "Name: ", 6))
            snprintf(MPD.name, sizeof MPD.name, "%s", l + 6);
        else if (!strncmp(l, "file: ", 6))
            snprintf(MPD.file, sizeof MPD.file, "%s", l + 6);
        return;
    case MPD_IDLE:                      /* "changed: player", then OK; or OK after noidle */
        if (ok || ack) {
            char c[48];
            snprintf(c, sizeof c, "%s", MPD.pend);
            MPD.pend[0] = 0;
            mpd_round(c[0] ? c : NULL);
        }
        return;
    }
}

static void mpd_ready(SxApp *app, void *data)
{
    (void) app; (void) data;
    ssize_t k = read(MPD.fd, MPD.in + MPD.n_in, sizeof MPD.in - 1 - MPD.n_in);
    if (k <= 0) {
        if (k < 0 && (errno == EAGAIN || errno == EINTR))
            return;
        mpd_close(1);                   /* gone, or never there */
        return;
    }
    MPD.n_in += (size_t) k;
    MPD.in[MPD.n_in] = 0;
    char *s = MPD.in, *nl;
    while (MPD.fd >= 0 && (nl = strchr(s, '\n'))) {
        *nl = 0;
        mpd_line(s);
        s = nl + 1;
    }
    if (MPD.fd < 0)
        return;
    MPD.n_in = strlen(s);
    memmove(MPD.in, s, MPD.n_in + 1);
    if (MPD.n_in == sizeof MPD.in - 1)  /* a line longer than all of it: away */
        MPD.n_in = 0;
}

/* connected without waiting: MPD's "OK MPD 0.23" (or the failure) comes when it comes */
/* MPD on this machine, where its own clients look: $MPD_HOST / $MPD_PORT, its socket, port 6600 */
static void mpd_find(void)
{
    const char *h = getenv("MPD_HOST"), *port = getenv("MPD_PORT"), *run = getenv("XDG_RUNTIME_DIR");
    char sock[300];
    if (h && *h) {
        if (port && *port && h[0] != '/' && !strchr(h, ':'))
            snprintf(MPD.addr, sizeof MPD.addr, "%.200s:%.16s", h, port);
        else
            snprintf(MPD.addr, sizeof MPD.addr, "%s", h);
        return;
    }
    snprintf(sock, sizeof sock, "%s/mpd/socket", run ? run : "/nonexistent");
    if (run && access(sock, F_OK) == 0)
        snprintf(MPD.addr, sizeof MPD.addr, "%.255s", sock);
    else if (access("/run/mpd/socket", F_OK) == 0)
        snprintf(MPD.addr, sizeof MPD.addr, "/run/mpd/socket");
    else
        snprintf(MPD.addr, sizeof MPD.addr, "localhost:%.16s", port && *port ? port : "6600");
}

static void mpd_connect(void)
{
    mpd_close(0);
    if (MPD.automatic)                  /* anew each try: its socket may come later */
        mpd_find();
    if (!MPD.addr[0])
        return;
    const char *at = strchr(MPD.addr, '@'), *where = at ? at + 1 : MPD.addr;
    int fd = -1;
    if (where[0] == '/') {
        struct sockaddr_un un = { .sun_family = AF_UNIX };
        snprintf(un.sun_path, sizeof un.sun_path, "%.107s", where);
        fd = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
        if (fd >= 0 && connect(fd, (struct sockaddr *) &un, sizeof un) < 0 && errno != EINPROGRESS && errno != EAGAIN) {
            close(fd);
            fd = -1;
        }
    } else {
        char host[256], port[16] = "6600";
        snprintf(host, sizeof host, "%.255s", where);
        char *colon = strrchr(host, ':');
        if (colon && !strchr(colon, ']')) {    /* host:port ([::1]:6600 too) */
            snprintf(port, sizeof port, "%s", colon + 1);
            *colon = 0;
        }
        if (host[0] == '[') {
            memmove(host, host + 1, strlen(host));
            host[strcspn(host, "]")] = 0;
        }
        struct addrinfo hints = { .ai_socktype = SOCK_STREAM }, *res = NULL;
        if (getaddrinfo(host, port, &hints, &res) == 0) {
            /* this machine (127.x, ::1): connected at once, refused at once, so the next address
             * is tried (localhost is ::1 first, MPD may listen on 127.0.0.1 only); another
             * machine: without waiting, the answer comes when it comes */
            for (struct addrinfo *r = res; r && fd < 0; r = r->ai_next) {
                int local = (r->ai_family == AF_INET &&
                             (ntohl(((struct sockaddr_in *) r->ai_addr)->sin_addr.s_addr) >> 24) == 127) ||
                            (r->ai_family == AF_INET6 &&
                             IN6_IS_ADDR_LOOPBACK(&((struct sockaddr_in6 *) r->ai_addr)->sin6_addr));
                fd = socket(r->ai_family, r->ai_socktype | SOCK_CLOEXEC | (local ? 0 : SOCK_NONBLOCK), r->ai_protocol);
                if (fd >= 0 && connect(fd, r->ai_addr, r->ai_addrlen) < 0 && (local || errno != EINPROGRESS)) {
                    close(fd);
                    fd = -1;
                } else if (fd >= 0 && local) {
                    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
                }
            }
            freeaddrinfo(res);
        }
    }
    if (fd < 0) {
        mpd_close(1);
        return;
    }
    MPD.fd = fd;
    MPD.stage = MPD_HELLO;
    MPD.n_in = 0;
    MPD.pend[0] = 0;
    if (!sx_watch(MPD.app, fd, mpd_ready, NULL))
        mpd_close(1);
}

static void mpd_send(const char *method)
{
    const MusicPlayer *p = by_bus("mpd");
    const char *c = !strcmp(method, "Next") ? "next" : !strcmp(method, "Previous") ? "previous"
                  : !strcmp(method, "Stop") ? "stop"
                  : p && p->state == MUSIC_PLAYING ? "pause 1" : p && p->state == MUSIC_PAUSED ? "pause 0" : "play";
    if (MPD.fd < 0)
        return;
    snprintf(MPD.pend, sizeof MPD.pend, "%s", c);
    if (MPD.stage == MPD_IDLE)
        mpd_write("noidle\n");         /* the idle ends with OK: then the command (mpd_line) */
}

void music_mpd(SxApp *app, const char *addr, const char *editor)
{
    static char said[256] = "\001";    /* the setting as last time ("\001": never) */
    MPD.app = app;
    snprintf(EDITOR, sizeof EDITOR, "%s", editor ? editor : "");
    MusicPlayer *p = by_bus("mpd");
    if (p)
        p->can_raise = EDITOR[0] != 0;
    if (!addr)
        addr = "";
    if (!strcmp(said, addr) && (MPD.fd >= 0 || MPD.retry))
        return;                         /* the same: stays connected */
    snprintf(said, sizeof said, "%s", addr);
    /* empty: automatic, only if MPD is installed; "off": never */
    MPD.automatic = !*addr && sx_in_path("mpd");
    snprintf(MPD.addr, sizeof MPD.addr, "%s", !strcasecmp(addr, "off") ? "" : addr);
    if (!*addr && !MPD.automatic) {
        mpd_close(0);
        return;
    }
    mpd_connect();
}
