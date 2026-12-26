/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxbar's status ("no polling then"): what the network, the sound and the
 * clipboard keeper are doing, and nothing read while nothing changes. The way XFCE's panel does it:
 *
 *   the network    NetworkManager's signals on the system bus (its properties changed, a device's
 *                  state, NetworkManager itself coming or going). A burst of them is read once,
 *                  a quarter second after the first: the active connections, the one that is the
 *                  way out (cable, Wi-Fi with its strength), and whether a VPN is up
 *   the sound      libpulse in its own small thread (pa_threaded_mainloop), subscribed to the
 *                  outputs and the server: when the default output's volume or mute changes, the
 *                  thread writes a byte into a pipe and the bar's main loop wakes on it. PipeWire
 *                  answers it too (pipewire-pulse). Gone away: a new connection that waits for the
 *                  server to come back (PA_CONTEXT_NOFAIL, libpulse's own waiting). While the
 *                  volume popup is open, also the programs playing and the microphone (its mute,
 *                  who records from it): subscribed to only meanwhile, nothing read when it's shut
 *   slynxclip      XFixes tells us when CLIPBOARD_MANAGER gets an owner or loses it; its history
 *                  is read only when you click
 *
 * Changing: the volume through the same connection; a VPN up or down through slynxsys's own
 * net.c (bar.c), so it is the same as on the Network page. */
#define _GNU_SOURCE
#include "status.h"
#include "../slynxsys/netsx.h"
#include <X11/Xatom.h>
#include <X11/extensions/Xfixes.h>
#include <dbus/dbus.h>
#include <errno.h>
#include <fcntl.h>
#include <pulse/pulseaudio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#define NM "org.freedesktop.NetworkManager"
#define NM_PATH "/org/freedesktop/NetworkManager"
#define PROPS "org.freedesktop.DBus.Properties"
#define SETTLE_MS 250                   /* a burst of signals: read once, this long after the first */

static SxApp *APP;
static void (*CHANGED)(void);

/* ======== the network ======== */
static DBusConnection *SYS;
static BarNet NET;
static char ACTIVE_AP[128];             /* the access point we're on: its strength changes matter */
static int NET_PENDING;

static DBusMessage *getall(const char *path, const char *iface)
{
    if (!SYS)
        return NULL;
    DBusMessage *m = dbus_message_new_method_call(NM, path, PROPS, "GetAll");
    dbus_message_append_args(m, DBUS_TYPE_STRING, &iface, DBUS_TYPE_INVALID);
    DBusMessage *r = dbus_connection_send_with_reply_and_block(SYS, m, 2000, NULL);
    dbus_message_unref(m);
    return r;
}

/* the value of key in GetAll's a{sv} (inside its variant), 0 when it isn't there */
static int find(DBusMessage *r, const char *key, DBusMessageIter *val)
{
    DBusMessageIter it, dict;
    if (!r || !dbus_message_iter_init(r, &it) || dbus_message_iter_get_arg_type(&it) != DBUS_TYPE_ARRAY)
        return 0;
    dbus_message_iter_recurse(&it, &dict);
    while (dbus_message_iter_get_arg_type(&dict) == DBUS_TYPE_DICT_ENTRY) {
        DBusMessageIter e;
        const char *k;
        dbus_message_iter_recurse(&dict, &e);
        dbus_message_iter_get_basic(&e, &k);
        if (!strcmp(k, key)) {
            dbus_message_iter_next(&e);
            dbus_message_iter_recurse(&e, val);
            return 1;
        }
        dbus_message_iter_next(&dict);
    }
    return 0;
}

static void get_str(DBusMessage *r, const char *key, char *out, size_t n)
{
    DBusMessageIter v;
    out[0] = 0;
    if (find(r, key, &v)) {
        int t = dbus_message_iter_get_arg_type(&v);
        if (t == DBUS_TYPE_STRING || t == DBUS_TYPE_OBJECT_PATH) {
            const char *s;
            dbus_message_iter_get_basic(&v, &s);
            snprintf(out, n, "%s", s);
        }
    }
}

static unsigned get_uint(DBusMessage *r, const char *key)
{
    DBusMessageIter v;
    if (!find(r, key, &v))
        return 0;
    switch (dbus_message_iter_get_arg_type(&v)) {
    case DBUS_TYPE_UINT32: { dbus_uint32_t u; dbus_message_iter_get_basic(&v, &u); return u; }
    case DBUS_TYPE_BOOLEAN: { dbus_bool_t b; dbus_message_iter_get_basic(&v, &b); return b; }
    case DBUS_TYPE_BYTE: { unsigned char y; dbus_message_iter_get_basic(&v, &y); return y; }
    default: return 0;
    }
}

/* an "ao": its paths; or an "ay" as text (a Wi-Fi network's name) */
static int get_paths(DBusMessage *r, const char *key, char out[][128], int max)
{
    DBusMessageIter v, a;
    int n = 0;
    if (!find(r, key, &v) || dbus_message_iter_get_arg_type(&v) != DBUS_TYPE_ARRAY)
        return 0;
    dbus_message_iter_recurse(&v, &a);
    while (n < max && dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_OBJECT_PATH) {
        const char *p;
        dbus_message_iter_get_basic(&a, &p);
        snprintf(out[n++], 128, "%s", p);
        dbus_message_iter_next(&a);
    }
    return n;
}

static void get_bytes(DBusMessage *r, const char *key, char *out, size_t n)
{
    DBusMessageIter v, a;
    size_t k = 0;
    out[0] = 0;
    if (!find(r, key, &v) || dbus_message_iter_get_arg_type(&v) != DBUS_TYPE_ARRAY)
        return;
    dbus_message_iter_recurse(&v, &a);
    while (k + 1 < n && dbus_message_iter_get_arg_type(&a) == DBUS_TYPE_BYTE) {
        unsigned char c;
        dbus_message_iter_get_basic(&a, &c);
        out[k++] = (char) c;
        dbus_message_iter_next(&a);
    }
    out[k] = 0;
}

static int is_vpn(const char *type)
{
    return !strcmp(type, "vpn") || !strcmp(type, "wireguard");
}

static int NET_FD = -1;                 /* slynx-net tells its changes here */
static int NET_SX;                      /* the last picture came from slynx-net */

/* the same from slynx-net; 0: it doesn't run the network */
static int read_slynx_net(BarNet *n)
{
    static Net all;
    NET_SX = netsx_read(&all);
    if (!NET_SX)
        return 0;
    const NetDev *main_dev = NULL;
    n->nm = 1;
    for (int i = 0; i < all.n_dev; i++) {
        const NetDev *d = &all.dev[i];
        if (d->state == 100 && (!main_dev || d->type < main_dev->type))     /* a cable before Wi-Fi */
            main_dev = d;
        else if (d->state >= 40 && d->state < 100 && !main_dev)
            n->kind = NET_CONNECTING;
    }
    for (int i = 0; i < all.n_conn && !n->vpn; i++)
        if (all.conn[i].vpn && all.conn[i].state == 2) {
            n->vpn = 1;
            snprintf(n->vpn_name, sizeof n->vpn_name, "%s", all.conn[i].id);
        }
    if (!main_dev)
        return 1;
    n->kind = main_dev->type == 2 ? NET_WIFI : NET_CABLE;
    snprintf(n->name, sizeof n->name, "%s", main_dev->connection);
    snprintf(n->iface, sizeof n->iface, "%s", main_dev->iface);
    for (int i = 0; i < all.n_ap && n->kind == NET_WIFI; i++)
        if (all.ap[i].active)
            n->strength = all.ap[i].strength;
    return 1;
}

static void read_net(BarNet *n)
{
    memset(n, 0, sizeof *n);
    ACTIVE_AP[0] = 0;
    if (read_slynx_net(n))
        return;
    DBusMessage *r = getall(NM_PATH, NM);
    if (!r)
        return;                         /* no NetworkManager: nothing we can say */
    n->nm = 1;
    char act[16][128], primary[128];
    int na = get_paths(r, "ActiveConnections", act, 16);
    get_str(r, "PrimaryConnection", primary, sizeof primary);
    dbus_message_unref(r);

    struct { char type[48], id[128], dev[128]; unsigned state; int dflt; } ac[16];
    int main_i = -1, connecting = 0;
    for (int i = 0; i < na; i++) {
        memset(&ac[i], 0, sizeof ac[i]);
        r = getall(act[i], NM ".Connection.Active");
        if (!r)
            continue;
        get_str(r, "Type", ac[i].type, sizeof ac[i].type);
        get_str(r, "Id", ac[i].id, sizeof ac[i].id);
        ac[i].state = get_uint(r, "State");          /* 1 activating, 2 activated */
        ac[i].dflt = (int) get_uint(r, "Default");
        char devs[1][128];
        if (get_paths(r, "Devices", devs, 1))
            snprintf(ac[i].dev, sizeof ac[i].dev, "%s", devs[0]);
        dbus_message_unref(r);
        if (!strcmp(ac[i].type, "loopback"))
            continue;
        if (is_vpn(ac[i].type)) {
            if (ac[i].state == 2 && !n->vpn) {
                n->vpn = 1;
                snprintf(n->vpn_name, sizeof n->vpn_name, "%s", ac[i].id);
            }
            continue;
        }
        if (ac[i].state == 1)
            connecting = 1;
        if (ac[i].state != 2)
            continue;
        /* the way out: the primary one; else the default route's; else a cable or Wi-Fi that is up */
        int wired_or_wifi = !strcmp(ac[i].type, "802-3-ethernet") || !strcmp(ac[i].type, "802-11-wireless");
        if (!strcmp(act[i], primary))
            main_i = i;
        else if (main_i < 0 && (ac[i].dflt || wired_or_wifi))
            main_i = i;
    }
    if (main_i < 0) {
        n->kind = connecting ? NET_CONNECTING : NET_NONE;
        return;
    }
    snprintf(n->name, sizeof n->name, "%s", ac[main_i].id);
    const char *type = ac[main_i].type, *dev = ac[main_i].dev;
    n->kind = !strcmp(type, "802-11-wireless") ? NET_WIFI : !strcmp(type, "802-3-ethernet") ? NET_CABLE : NET_OTHER;
    if (*dev && (r = getall(dev, NM ".Device"))) {
        get_str(r, "Interface", n->iface, sizeof n->iface);
        dbus_message_unref(r);
    }
    if (n->kind == NET_WIFI && *dev && (r = getall(dev, NM ".Device.Wireless"))) {
        get_str(r, "ActiveAccessPoint", ACTIVE_AP, sizeof ACTIVE_AP);
        dbus_message_unref(r);
        if (*ACTIVE_AP && strcmp(ACTIVE_AP, "/") && (r = getall(ACTIVE_AP, NM ".AccessPoint"))) {
            n->strength = (int) get_uint(r, "Strength");
            char ssid[64];
            get_bytes(r, "Ssid", ssid, sizeof ssid);
            if (*ssid)
                snprintf(n->name, sizeof n->name, "%s", ssid);
            dbus_message_unref(r);
        }
    }
}

/* what came in while we waited for answers: handed to the filters now (the socket has been read,
 * so the main loop wouldn't wake for it) */
static void drain(void)
{
    if (SYS)
        while (dbus_connection_dispatch(SYS) == DBUS_DISPATCH_DATA_REMAINS)
            ;
}

#define FIND_MS 10000                       /* nobody runs the network: is slynx-net there now? */
static void net_find(SxApp *a, void *data);
static int FINDING;

static void find_later(void)
{
    if (NET_FD < 0 && (!NET.nm || NET_SX) && !FINDING) {    /* NetworkManager tells when it goes; slynx-net without a watch: asked */
        FINDING = 1;
        sx_after(APP, FIND_MS, net_find, NULL);
    }
}

static void net_tick(SxApp *a, void *data)
{
    (void) a; (void) data;
    NET_PENDING = 0;
    BarNet n;
    read_net(&n);
    int changed = memcmp(&n, &NET, sizeof n) != 0;
    NET = n;
    find_later();
    drain();
    if (changed && CHANGED)
        CHANGED();
}

static void net_soon(void)
{
    if (!NET_PENDING) {
        NET_PENDING = 1;
        sx_after(APP, SETTLE_MS, net_tick, NULL);
    }
}

static DBusHandlerResult on_signal(DBusConnection *c, DBusMessage *m, void *data)
{
    (void) c; (void) data;
    if (dbus_message_get_type(m) != DBUS_MESSAGE_TYPE_SIGNAL)
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (dbus_message_is_signal(m, "org.freedesktop.DBus", "NameOwnerChanged")) {
        const char *name = NULL;
        if (!(dbus_message_get_sender(m) && !strcmp(dbus_message_get_sender(m), "org.freedesktop.DBus")))
            return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;     /* the bus itself only (the match says so too) */
        if (dbus_message_get_args(m, NULL, DBUS_TYPE_STRING, &name, DBUS_TYPE_INVALID) && name && !strcmp(name, NM))
            net_soon();                 /* NetworkManager came or went */
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    }
    const char *path = dbus_message_get_path(m);
    if (!path || strncmp(path, NM_PATH, strlen(NM_PATH)))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    /* a scan tells about every access point around: only ours matters (its strength) */
    if (strstr(path, "/AccessPoint/") && strcmp(path, ACTIVE_AP))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
    if (!strncmp(path, NM_PATH "/Settings", strlen(NM_PATH "/Settings")))
        return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;  /* a saved connection edited: nothing shown changes */
    net_soon();
    return DBUS_HANDLER_RESULT_NOT_YET_HANDLED;
}

static void sys_lost(SxApp *a)
{
    (void) a;
    SYS = NULL;
    read_net(&NET);
    find_later();
    if (CHANGED)
        CHANGED();
}

static void on_slynx_net(SxApp *a, void *data)
{
    char b[64];
    (void) data;
    ssize_t k = recv(NET_FD, b, sizeof b, MSG_DONTWAIT);
    if (k == 0 || (k < 0 && errno != EAGAIN && errno != EINTR)) {
        sx_unwatch(a, NET_FD);
        close(NET_FD);
        NET_FD = -1;
    }
    net_soon();
}

static void net_find(SxApp *a, void *data)
{
    (void) data;
    FINDING = 0;
    if (NET_FD >= 0)
        return;
    if ((NET_FD = netsx_watch()) >= 0 && !sx_watch(a, NET_FD, on_slynx_net, NULL)) {
        close(NET_FD);
        NET_FD = -1;
    }
    if (NET_FD >= 0 || NET_SX)
        net_soon();
    else
        find_later();
}

static void net_start(void)
{
    NET_FD = netsx_watch();
    if (NET_FD >= 0 && !sx_watch(APP, NET_FD, on_slynx_net, NULL)) {
        close(NET_FD);
        NET_FD = -1;
    }
    SYS = dbus_bus_get(DBUS_BUS_SYSTEM, NULL);  /* shared: net.c's calls (the VPN menu) use it too */
    if (!SYS) {
        read_net(&NET);
        find_later();
        return;
    }
    dbus_connection_set_exit_on_disconnect(SYS, FALSE);
    dbus_bus_add_match(SYS, "type='signal',sender='" NM "'", NULL);
    dbus_bus_add_match(SYS, "type='signal',sender='org.freedesktop.DBus',member='NameOwnerChanged',arg0='" NM "'",
                       NULL);
    dbus_connection_add_filter(SYS, on_signal, NULL, NULL);
    sx_dbus_watch(APP, SYS, sys_lost);
    read_net(&NET);
    find_later();
    drain();
}

const BarNet *status_net(void)
{
    return &NET;
}

/* ======== the sound ======== */
static pa_threaded_mainloop *TL;
static pa_context *PC;
static int PIPE[2] = { -1, -1 };
static BarSound SND;                    /* the main loop's copy */
/* the thread's side, under the loop's lock */
static BarSound T_SND;
static uint32_t T_SINK;
static pa_cvolume T_VOL;
/* the popup's: followed only while it's open (T_MORE_ON); MORE is the main loop's copy */
static int T_MORE_ON;
static BarSoundMore T_MORE, MORE;
static pa_cvolume T_SVOL[BAR_MAX_STREAMS];      /* the programs' volumes, as T_MORE.s */
static uint32_t T_SOURCE = PA_INVALID_INDEX;    /* the microphone */

static void wake(char c)
{
    if (write(PIPE[1], &c, 1) < 0) {
        /* full: the main loop has a byte to wake on already */
    }
}

static void on_sink(pa_context *c, const pa_sink_info *i, int eol, void *data)
{
    (void) c; (void) data;
    if (eol < 0) {                      /* no default output */
        T_SND.ok = 0;
        wake('v');
        return;
    }
    if (eol || !i)
        return;
    T_SND.ok = 1;
    T_SND.percent = (int) (((unsigned long long) pa_cvolume_max(&i->volume) * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM);
    T_SND.mute = i->mute;
    snprintf(T_SND.desc, sizeof T_SND.desc, "%s", i->description ? i->description : i->name ? i->name : "");
    T_SINK = i->index;
    T_VOL = i->volume;
    wake('v');
}

static void query(pa_context *c)
{
    pa_operation *o = pa_context_get_sink_info_by_name(c, "@DEFAULT_SINK@", on_sink, NULL);
    if (o)
        pa_operation_unref(o);
}

/* ---- the popup's: programs playing, the microphone and who records from it. Each list is read
 * into its own buffer (two reads at once don't mix) and copied over when it's complete ---- */
typedef struct {
    BarSoundMore m;
    pa_cvolume vol[BAR_MAX_STREAMS];
} StreamRead;

static void on_input(pa_context *c, const pa_sink_input_info *i, int eol, void *data)
{
    (void) c;
    StreamRead *r = data;
    if (eol) {
        T_MORE.n = r->m.n;
        memcpy(T_MORE.s, r->m.s, sizeof T_MORE.s);
        memcpy(T_SVOL, r->vol, sizeof T_SVOL);
        free(r);
        wake('m');
        return;
    }
    if (!i || i->corked || !i->has_volume || !i->volume_writable || r->m.n == BAR_MAX_STREAMS)
        return;                         /* paused, or nothing to set */
    const char *role = pa_proplist_gets(i->proplist, PA_PROP_MEDIA_ROLE);
    if (role && (!strcmp(role, "event") || !strcmp(role, "abstract")))
        return;                         /* a click, a beep, a meter: not a program playing */
    BarStream *b = &r->m.s[r->m.n];
    const char *app = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_NAME);
    b->index = i->index;
    snprintf(b->name, sizeof b->name, "%s", app ? app : i->name ? i->name : "?");
    b->percent = (int) (((unsigned long long) pa_cvolume_max(&i->volume) * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM);
    r->vol[r->m.n++] = i->volume;
}

static void query_streams(pa_context *c)
{
    StreamRead *r = calloc(1, sizeof *r);
    pa_operation *o = r ? pa_context_get_sink_input_info_list(c, on_input, r) : NULL;
    if (o)
        pa_operation_unref(o);
    else
        free(r);
}

static void on_recorder(pa_context *c, const pa_source_output_info *i, int eol, void *data)
{
    (void) c;
    char *users = data;                 /* 96 bytes, "Discord, OBS" */
    if (eol) {
        snprintf(T_MORE.mic_users, sizeof T_MORE.mic_users, "%s", users);
        free(users);
        wake('m');
        return;
    }
    if (!i || i->corked || i->source != T_SOURCE)
        return;
    const char *role = pa_proplist_gets(i->proplist, PA_PROP_MEDIA_ROLE);
    if (role && !strcmp(role, "abstract"))      /* volume meters, peak detectors: not a program */
        return;
    const char *app = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_NAME);
    const char *name = app ? app : i->name ? i->name : "?";
    size_t nl = strlen(name);
    for (const char *p = users; *p;) {          /* each program once: "a, b, c" */
        const char *end = strstr(p, ", ");
        size_t k = end ? (size_t) (end - p) : strlen(p);
        if (k == nl && !strncmp(p, name, nl))
            return;
        p += k + (end ? 2 : 0);
    }
    size_t len = strlen(users);
    snprintf(users + len, 96 - len, "%s%s", len ? ", " : "", name);
}

static void query_recorders(pa_context *c)
{
    char *users = calloc(1, 96);
    pa_operation *o = users ? pa_context_get_source_output_info_list(c, on_recorder, users) : NULL;
    if (o)
        pa_operation_unref(o);
    else
        free(users);
}

static void on_source(pa_context *c, const pa_source_info *i, int eol, void *data)
{
    (void) data;
    if (eol < 0) {                      /* no microphone */
        T_MORE.mic = 0;
        T_SOURCE = PA_INVALID_INDEX;
        T_MORE.mic_users[0] = 0;
        wake('m');
        return;
    }
    if (eol || !i)
        return;
    if (i->monitor_of_sink != PA_INVALID_INDEX) {   /* only an output's monitor: no microphone */
        T_MORE.mic = 0;
        T_SOURCE = PA_INVALID_INDEX;
    } else {
        T_MORE.mic = i->mute ? 2 : 1;
        T_SOURCE = i->index;
    }
    query_recorders(c);                 /* who records from this one */
}

static void query_mic(pa_context *c)
{
    pa_operation *o = pa_context_get_source_info_by_name(c, "@DEFAULT_SOURCE@", on_source, NULL);
    if (o)
        pa_operation_unref(o);
}

/* what we follow: the output and the server always; with the popup open the rest too */
static void subscribe(pa_context *c)
{
    pa_subscription_mask_t m = PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SERVER;
    if (T_MORE_ON)
        m |= PA_SUBSCRIPTION_MASK_SINK_INPUT | PA_SUBSCRIPTION_MASK_SOURCE | PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT;
    pa_operation *o = pa_context_subscribe(c, m, NULL, NULL);
    if (o)
        pa_operation_unref(o);
}

static void on_event(pa_context *c, pa_subscription_event_type_t t, uint32_t idx, void *data)
{
    (void) idx; (void) data;
    unsigned f = t & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
    if (f == PA_SUBSCRIPTION_EVENT_SINK || f == PA_SUBSCRIPTION_EVENT_SERVER)   /* a volume; another default */
        query(c);
    if (!T_MORE_ON)
        return;
    if (f == PA_SUBSCRIPTION_EVENT_SINK_INPUT)
        query_streams(c);
    else if (f == PA_SUBSCRIPTION_EVENT_SOURCE || f == PA_SUBSCRIPTION_EVENT_SERVER)
        query_mic(c);
    else if (f == PA_SUBSCRIPTION_EVENT_SOURCE_OUTPUT)
        query_recorders(c);
}

static void on_state(pa_context *c, void *data)
{
    (void) data;
    switch (pa_context_get_state(c)) {
    case PA_CONTEXT_READY: {
        pa_context_set_subscribe_callback(c, on_event, NULL);
        subscribe(c);
        query(c);
        if (T_MORE_ON) {
            query_streams(c);
            query_mic(c);
        }
        break;
    }
    case PA_CONTEXT_FAILED:
    case PA_CONTEXT_TERMINATED:
        T_SND.ok = 0;
        wake('f');                      /* the main loop makes a new connection */
        break;
    default:
        break;
    }
}

static void pa_connect_new(void)        /* with the lock held */
{
    if (PC) {
        pa_context_set_state_callback(PC, NULL, NULL);
        pa_context_disconnect(PC);
        pa_context_unref(PC);
    }
    PC = pa_context_new(pa_threaded_mainloop_get_api(TL), "slynxbar");
    if (!PC)
        return;
    pa_context_set_state_callback(PC, on_state, NULL);
    /* NOFAIL: no server yet (or gone): wait for it to come, libpulse watches for it */
    pa_context_connect(PC, NULL, PA_CONTEXT_NOAUTOSPAWN | PA_CONTEXT_NOFAIL, NULL);
}

static void on_pipe(SxApp *a, void *data)
{
    (void) a; (void) data;
    char buf[64];
    int failed = 0;
    ssize_t got;
    while ((got = read(PIPE[0], buf, sizeof buf)) > 0)
        for (ssize_t i = 0; i < got; i++)
            failed |= buf[i] == 'f';
    pa_threaded_mainloop_lock(TL);
    BarSound s = T_SND;
    BarSoundMore m = T_MORE;
    if (failed)
        pa_connect_new();
    pa_threaded_mainloop_unlock(TL);
    int changed = memcmp(&s, &SND, sizeof s) != 0 || memcmp(&m, &MORE, sizeof m) != 0;
    SND = s;
    MORE = m;
    if (changed && CHANGED)
        CHANGED();
}

static void sound_start(void)
{
    if (pipe2(PIPE, O_NONBLOCK | O_CLOEXEC) < 0)
        return;
    TL = pa_threaded_mainloop_new();
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    pa_connect_new();
    pa_threaded_mainloop_unlock(TL);
    if (pa_threaded_mainloop_start(TL) < 0) {
        pa_threaded_mainloop_free(TL);
        TL = NULL;
        return;
    }
    sx_watch(APP, PIPE[0], on_pipe, NULL);
}

const BarSound *status_sound(void)
{
    return &SND;
}

void status_sound_more(int on)
{
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    T_MORE_ON = on;
    if (on) {                           /* fresh: not what it was the last time it was open */
        memset(&T_MORE, 0, sizeof T_MORE);
        memset(&MORE, 0, sizeof MORE);
    }
    if (PC && pa_context_get_state(PC) == PA_CONTEXT_READY) {
        subscribe(PC);
        if (on) {
            query_streams(PC);
            query_mic(PC);
        }
    }
    pa_threaded_mainloop_unlock(TL);
}

void status_mic_mute(int mute)
{
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    if (PC && pa_context_get_state(PC) == PA_CONTEXT_READY && T_SOURCE != PA_INVALID_INDEX) {
        pa_operation *o = pa_context_set_source_mute_by_index(PC, T_SOURCE, mute, NULL, NULL);
        if (o)
            pa_operation_unref(o);
    }
    pa_threaded_mainloop_unlock(TL);
}

const BarSoundMore *status_sound_more_now(void)
{
    return &MORE;
}

void status_stream_volume(uint32_t index, int pct)
{
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    for (int k = 0; k < T_MORE.n; k++) {
        if (T_MORE.s[k].index != index || !T_SVOL[k].channels)
            continue;
        pa_cvolume v = T_SVOL[k];
        pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
        pa_volume_t to = (pa_volume_t) ((unsigned long long) PA_VOLUME_NORM * (unsigned) pct / 100);
        if (pa_cvolume_max(&v) == PA_VOLUME_MUTED)
            pa_cvolume_set(&v, v.channels, to);
        else
            pa_cvolume_scale(&v, to);   /* its balance stays */
        pa_operation *o = PC ? pa_context_set_sink_input_volume(PC, index, &v, NULL, NULL) : NULL;
        if (o)
            pa_operation_unref(o);
        T_SVOL[k] = v;
        break;
    }
    pa_threaded_mainloop_unlock(TL);
}

/* the default output to pct (0 … 100), its balance kept; with the loop's lock held */
static void set_percent_locked(int pct)
{
    pa_cvolume v = T_VOL;
    pa_volume_t now = pa_cvolume_max(&v);
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    pa_volume_t to = (pa_volume_t) ((unsigned long long) PA_VOLUME_NORM * (unsigned) pct / 100);
    if (now == PA_VOLUME_MUTED)
        pa_cvolume_set(&v, v.channels, to);
    else
        pa_cvolume_scale(&v, to);       /* the balance stays */
    pa_operation *o = pa_context_set_sink_volume_by_index(PC, T_SINK, &v, NULL, NULL);
    if (o)
        pa_operation_unref(o);
    T_VOL = v;                          /* the next step goes on from here, before the server answers */
}

static int ready_locked(void)
{
    return PC && pa_context_get_state(PC) == PA_CONTEXT_READY && T_SND.ok && T_VOL.channels;
}

void status_volume_step(int step)
{
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    if (ready_locked()) {
        pa_volume_t now = pa_cvolume_max(&T_VOL);
        int pct = (int) (((unsigned long long) now * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM);
        if (!(step > 0 && pct >= 100))  /* louder than 100 % (set elsewhere): the wheel leaves it */
            set_percent_locked(pct + step);
    }
    pa_threaded_mainloop_unlock(TL);
}

void status_volume_set(int pct)
{
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    if (ready_locked())
        set_percent_locked(pct);
    pa_threaded_mainloop_unlock(TL);
}

void status_mute_toggle(void)
{
    if (!TL)
        return;
    pa_threaded_mainloop_lock(TL);
    if (PC && pa_context_get_state(PC) == PA_CONTEXT_READY && T_SND.ok) {
        pa_operation *o = pa_context_set_sink_mute_by_index(PC, T_SINK, !T_SND.mute, NULL, NULL);
        if (o)
            pa_operation_unref(o);
    }
    pa_threaded_mainloop_unlock(TL);
}

/* ======== slynxclip ======== */
static Atom MANAGER, HISTORY, PICK;
static int XF_BASE = -1;
static Window CLIP_OWNER;

static void clip_start(void)
{
    Display *d = APP->dpy;
    MANAGER = XInternAtom(d, "CLIPBOARD_MANAGER", False);
    HISTORY = XInternAtom(d, "_SLYNX_CLIP_HISTORY", False);
    PICK = XInternAtom(d, "_SLYNX_CLIP_PICK", False);
    int err;
    if (XFixesQueryExtension(d, &XF_BASE, &err))
        XFixesSelectSelectionInput(d, APP->root, MANAGER, XFixesSetSelectionOwnerNotifyMask |
                                   XFixesSelectionWindowDestroyNotifyMask | XFixesSelectionClientCloseNotifyMask);
    else
        XF_BASE = -1;
    CLIP_OWNER = XGetSelectionOwner(d, MANAGER);
}

int status_xevent(SxApp *app, XEvent *ev)
{
    if (XF_BASE < 0 || ev->type != XF_BASE + XFixesSelectionNotify)
        return 0;
    XFixesSelectionNotifyEvent *s = (XFixesSelectionNotifyEvent *) ev;
    if (s->selection != MANAGER)
        return 0;
    CLIP_OWNER = XGetSelectionOwner(app->dpy, MANAGER);
    if (CHANGED)
        CHANGED();
    return 1;
}

int status_clip_running(void)
{
    return CLIP_OWNER != None;
}

/* one line, short enough for a menu: line breaks and tabs as spaces, cut on a whole character */
static void one_line(const char *in, char *out, size_t n)
{
    size_t k = 0, limit = n > 52 ? 48 : n - 4;
    while (*in == ' ' || *in == '\n' || *in == '\t' || *in == '\r')
        in++;
    for (; *in && k < limit; in++)
        out[k++] = (*in == '\n' || *in == '\t' || *in == '\r') ? ' ' : *in;
    if (*in) {
        if (((unsigned char) *in & 0xC0) == 0x80) {   /* cut in the middle of a character: all of it goes */
            while (k && ((unsigned char) out[k - 1] & 0xC0) == 0x80)
                k--;
            if (k)
                k--;
        }
        memcpy(out + k, "…", 3);
        k += 3;
    }
    out[k] = 0;
}

int status_clip_history(char out[][96], int max)
{
    if (!CLIP_OWNER)
        return 0;
    Atom type;
    int format, n_out = 0;
    unsigned long n, left;
    unsigned char *got = NULL;
    if (XGetWindowProperty(APP->dpy, CLIP_OWNER, HISTORY, 0, 65536, False, AnyPropertyType, &type, &format, &n, &left,
                           &got) == Success && got && format == 8)
        for (unsigned long o = 0; o < n && n_out < max;) {
            one_line((char *) got + o, out[n_out++], 96);
            o += strlen((char *) got + o) + 1;
        }
    if (got)
        XFree(got);
    return n_out;
}

void status_clip_pick(int i)
{
    if (!CLIP_OWNER)
        return;
    XEvent ev = { .xclient = { .type = ClientMessage, .window = CLIP_OWNER, .format = 32, .message_type = PICK,
                               .data.l = { i } } };
    XSendEvent(APP->dpy, CLIP_OWNER, False, NoEventMask, &ev);
    XFlush(APP->dpy);
}

/* ======== a message ======== */
void status_notify(const char *summary, const char *body)
{
    if (!sx_notify("slynxbar", "", summary, body, -1))     /* no session bus: said at least here */
        fprintf(stderr, "slynxbar: %s: %s\n", summary, body);
}

void status_start(SxApp *app, void (*changed)(void))
{
    APP = app;
    CHANGED = changed;
    net_start();
    sound_start();
    clip_start();
}
