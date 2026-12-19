/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Sound through libpulse: the PulseAudio client library, plain C, no GLib. PipeWire answers it
 * (pipewire-pulse), PulseAudio itself too, so the page works with either.
 *
 * We keep one connection while slynxsys runs and use it one question at a time: ask, then turn
 * the library's own loop until the answer is in (it is quick, everything is local). Changes are
 * sent the same way; the server keeps them (WirePlumber remembers volumes and the default
 * output), so there is nothing for us to save.
 *
 * snd_watch: a second connection in libpulse's own thread, only while a page shows the sound. It asks
 * nothing, it only passes on "something changed" as a byte in a pipe. */
#define _GNU_SOURCE
#include "sound.h"
#include "slynx.h"
#include <fcntl.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

static pa_mainloop *ML;
static pa_context *CTX;

static int connected(void)
{
    while (CTX && pa_mainloop_iterate(ML, 0, NULL) > 0)
        ;                           /* what came meanwhile: the server may be gone */
    if (CTX && pa_context_get_state(CTX) == PA_CONTEXT_READY)
        return 1;
    if (CTX) {                      /* it went away (the server restarted): start over */
        pa_context_unref(CTX);
        pa_mainloop_free(ML);
        CTX = NULL, ML = NULL;
    }
    ML = pa_mainloop_new();
    CTX = pa_context_new(pa_mainloop_get_api(ML), "slynxsys");
    if (!CTX || pa_context_connect(CTX, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0)
        return 0;
    for (;;) {
        pa_context_state_t st = pa_context_get_state(CTX);
        if (st == PA_CONTEXT_READY)
            return 1;
        if (!PA_CONTEXT_IS_GOOD(st))
            return 0;
        if (pa_mainloop_iterate(ML, 1, NULL) < 0)
            return 0;
    }
}

static void wait_for(pa_operation *op)
{
    if (!op)
        return;
    while (pa_operation_get_state(op) == PA_OPERATION_RUNNING)
        if (pa_mainloop_iterate(ML, 1, NULL) < 0)
            break;
    pa_operation_unref(op);
}

static int percent(const pa_cvolume *v)
{
    return (int) (((uint64_t) pa_cvolume_max(v) * 100 + PA_VOLUME_NORM / 2) / PA_VOLUME_NORM);
}

/* ---- reading ---- */
static char DEF_SINK[256], DEF_SOURCE[256];

static void on_server(pa_context *c, const pa_server_info *i, void *data)
{
    (void) c;
    Sound *s = data;
    snprintf(DEF_SINK, sizeof DEF_SINK, "%s", i->default_sink_name ? i->default_sink_name : "");
    snprintf(DEF_SOURCE, sizeof DEF_SOURCE, "%s", i->default_source_name ? i->default_source_name : "");
    snprintf(s->server, sizeof s->server, "%s", i->server_name ? i->server_name : "");
}

static void fill(SndDev *d, uint32_t index, const char *name, const char *desc, const pa_cvolume *v, int mute,
                 const pa_channel_map *map)
{
    d->map = *map;
    d->can_balance = pa_channel_map_can_balance(map);
    d->balance = d->can_balance ? (int) (pa_cvolume_get_balance(v, map) * 100 + (pa_cvolume_get_balance(v, map) < 0 ? -0.5 : 0.5)) : 0;
    d->index = index;
    snprintf(d->name, sizeof d->name, "%s", name ? name : "");
    snprintf(d->desc, sizeof d->desc, "%s", desc && *desc ? desc : d->name);
    d->volume = *v;
    d->percent = percent(v);
    d->mute = mute;
}

/* sink and source ports have the same fields; libpulse gives them as two types */
#define PORTS(fn, T) \
    static void fn(SndDev *d, T **p, uint32_t n, T *active) \
    { \
        d->port = -1; \
        for (uint32_t k = 0; k < n && d->n_port < SND_MAX_PORT; k++) { \
            int at = d->n_port++; \
            snprintf(d->port_name[at], sizeof d->port_name[at], "%s", p[k]->name); \
            snprintf(d->port_desc[at], sizeof d->port_desc[at], "%s%s", \
                     p[k]->description ? p[k]->description : p[k]->name, \
                     p[k]->available == PA_PORT_AVAILABLE_NO ? _(" (nothing plugged in)") : ""); \
            if (p[k] == active) \
                d->port = at; \
        } \
    }
PORTS(sink_ports, pa_sink_port_info)
PORTS(source_ports, pa_source_port_info)
#define ports(d, p, n, a) _Generic((p), pa_sink_port_info **: sink_ports, default: source_ports)(d, p, n, a)

static void on_sink(pa_context *c, const pa_sink_info *i, int eol, void *data)
{
    (void) c;
    Sound *s = data;
    if (eol || !i || s->n_out == SND_MAX_DEV)
        return;
    SndDev *d = &s->out[s->n_out++];
    fill(d, i->index, i->name, i->description, &i->volume, i->mute, &i->channel_map);
    ports(d, i->ports, i->n_ports, i->active_port);
}

static void on_source(pa_context *c, const pa_source_info *i, int eol, void *data)
{
    (void) c;
    Sound *s = data;
    /* a monitor (what an output plays, as an input) is no microphone: left out */
    if (eol || !i || s->n_in == SND_MAX_DEV || i->monitor_of_sink != PA_INVALID_INDEX)
        return;
    SndDev *d = &s->in[s->n_in++];
    fill(d, i->index, i->name, i->description, &i->volume, i->mute, &i->channel_map);
    ports(d, i->ports, i->n_ports, i->active_port);
}

static void on_input(pa_context *c, const pa_sink_input_info *i, int eol, void *data)
{
    (void) c;
    Sound *s = data;
    if (eol || !i || s->n_play == SND_MAX_STREAM)
        return;
    SndStream *p = &s->play[s->n_play++];
    p->index = i->index;
    const char *app = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_NAME);
    const char *media = pa_proplist_gets(i->proplist, PA_PROP_MEDIA_NAME);
    snprintf(p->app, sizeof p->app, "%s", app ? app : i->name ? i->name : "?");
    snprintf(p->what, sizeof p->what, "%s", media && (!app || strcmp(media, app)) ? media : "");
    p->sink = i->sink;
    p->volume = i->volume;
    p->percent = percent(&i->volume);
    p->mute = i->mute;
    p->has_volume = i->has_volume && i->volume_writable;
}

static void on_output(pa_context *c, const pa_source_output_info *i, int eol, void *data)
{
    (void) c;
    Sound *s = data;
    if (eol || !i || s->n_rec == SND_MAX_STREAM)
        return;
    const char *role = pa_proplist_gets(i->proplist, PA_PROP_MEDIA_ROLE);
    if (role && !strcmp(role, "abstract"))      /* volume meters, peak detectors: not a program */
        return;
    SndStream *p = &s->rec[s->n_rec++];
    p->index = i->index;
    const char *app = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_NAME);
    const char *media = pa_proplist_gets(i->proplist, PA_PROP_MEDIA_NAME);
    snprintf(p->app, sizeof p->app, "%s", app ? app : i->name ? i->name : "?");
    snprintf(p->what, sizeof p->what, "%s", media && (!app || strcmp(media, app)) ? media : "");
    p->sink = i->source;
    p->volume = i->volume;
    p->percent = percent(&i->volume);
    p->mute = i->mute;
    p->has_volume = i->has_volume && i->volume_writable;
}

static void on_card(pa_context *c, const pa_card_info *i, int eol, void *data)
{
    (void) c;
    Sound *s = data;
    if (eol || !i || s->n_card == SND_MAX_CARD)
        return;
    SndCard *k = &s->card[s->n_card++];
    k->index = i->index;
    snprintf(k->name, sizeof k->name, "%s", i->name);
    const char *desc = pa_proplist_gets(i->proplist, PA_PROP_DEVICE_DESCRIPTION);
    snprintf(k->desc, sizeof k->desc, "%s", desc && *desc ? desc : i->name);
    k->prof = -1;
    /* the ways it can be used now: what has nothing plugged in is left out (the one in use stays) */
    for (uint32_t p = 0; p < i->n_profiles && k->n_prof < SND_MAX_PROFILE; p++) {
        pa_card_profile_info2 *pr = i->profiles2[p];
        int active = pr == i->active_profile2;
        if (!pr->available && !active)
            continue;
        snprintf(k->prof_name[k->n_prof], sizeof k->prof_name[0], "%s", pr->name);
        snprintf(k->prof_desc[k->n_prof], sizeof k->prof_desc[0], "%s", pr->description ? pr->description : pr->name);
        if (active)
            k->prof = k->n_prof;
        k->n_prof++;
    }
}

int snd_read(Sound *s)
{
    memset(s, 0, sizeof *s);
    if (!connected())
        return 0;
    wait_for(pa_context_get_server_info(CTX, on_server, s));
    wait_for(pa_context_get_sink_info_list(CTX, on_sink, s));
    wait_for(pa_context_get_source_info_list(CTX, on_source, s));
    wait_for(pa_context_get_sink_input_info_list(CTX, on_input, s));
    wait_for(pa_context_get_source_output_info_list(CTX, on_output, s));
    wait_for(pa_context_get_card_info_list(CTX, on_card, s));
    for (int i = 0; i < s->n_out; i++)
        s->out[i].is_default = !strcmp(s->out[i].name, DEF_SINK);
    for (int i = 0; i < s->n_in; i++)
        s->in[i].is_default = !strcmp(s->in[i].name, DEF_SOURCE);
    return 1;
}

/* ---- changing ---- */
static pa_cvolume scaled(const pa_cvolume *now, int pct)
{
    pa_cvolume v = *now;
    if (pct < 0)
        pct = 0;
    pa_volume_t to = (pa_volume_t) ((uint64_t) pct * PA_VOLUME_NORM / 100);
    if (pa_cvolume_max(&v) == PA_VOLUME_MUTED)  /* all at zero: no balance left to keep */
        pa_cvolume_set(&v, v.channels ? v.channels : 2, to);
    else
        pa_cvolume_scale(&v, to);               /* the balance between left and right stays */
    return v;
}

void snd_set_default(int output, const char *name)
{
    if (connected())
        wait_for(output ? pa_context_set_default_sink(CTX, name, NULL, NULL)
                        : pa_context_set_default_source(CTX, name, NULL, NULL));
}

void snd_set_volume(int output, uint32_t index, const pa_cvolume *now, int pct)
{
    pa_cvolume v = scaled(now, pct);
    if (connected())
        wait_for(output ? pa_context_set_sink_volume_by_index(CTX, index, &v, NULL, NULL)
                        : pa_context_set_source_volume_by_index(CTX, index, &v, NULL, NULL));
}

void snd_set_mute(int output, uint32_t index, int mute)
{
    if (connected())
        wait_for(output ? pa_context_set_sink_mute_by_index(CTX, index, mute, NULL, NULL)
                        : pa_context_set_source_mute_by_index(CTX, index, mute, NULL, NULL));
}

void snd_stream_volume(uint32_t index, const pa_cvolume *now, int pct)
{
    pa_cvolume v = scaled(now, pct);
    if (connected())
        wait_for(pa_context_set_sink_input_volume(CTX, index, &v, NULL, NULL));
}

void snd_stream_mute(uint32_t index, int mute)
{
    if (connected())
        wait_for(pa_context_set_sink_input_mute(CTX, index, mute, NULL, NULL));
}

void snd_stream_move(uint32_t index, uint32_t sink)
{
    if (connected())
        wait_for(pa_context_move_sink_input_by_index(CTX, index, sink, NULL, NULL));
}

void snd_set_port(int output, uint32_t index, const char *port)
{
    if (connected())
        wait_for(output ? pa_context_set_sink_port_by_index(CTX, index, port, NULL, NULL)
                        : pa_context_set_source_port_by_index(CTX, index, port, NULL, NULL));
}

void snd_set_balance(int output, uint32_t index, const pa_cvolume *now, const pa_channel_map *map, int balance)
{
    pa_cvolume v = *now;
    if (!pa_cvolume_set_balance(&v, map, balance / 100.0f) || !connected())
        return;
    wait_for(output ? pa_context_set_sink_volume_by_index(CTX, index, &v, NULL, NULL)
                    : pa_context_set_source_volume_by_index(CTX, index, &v, NULL, NULL));
}

void snd_card_profile(uint32_t card, const char *profile)
{
    if (connected())
        wait_for(pa_context_set_card_profile_by_index(CTX, card, profile, NULL, NULL));
}

void snd_rec_volume(uint32_t index, const pa_cvolume *now, int pct)
{
    pa_cvolume v = scaled(now, pct);
    if (connected())
        wait_for(pa_context_set_source_output_volume(CTX, index, &v, NULL, NULL));
}

void snd_rec_mute(uint32_t index, int mute)
{
    if (connected())
        wait_for(pa_context_set_source_output_mute(CTX, index, mute, NULL, NULL));
}

void snd_rec_move(uint32_t index, uint32_t source)
{
    if (connected())
        wait_for(pa_context_move_source_output_by_index(CTX, index, source, NULL, NULL));
}

/* ---- told of changes ---- */
static pa_threaded_mainloop *WL;
static pa_context *WC;
static int WATCH[2] = { -1, -1 };

static void watch_event(pa_context *c, pa_subscription_event_type_t t, uint32_t idx, void *data)
{
    (void) c; (void) t; (void) idx; (void) data;
    ssize_t n = write(WATCH[1], "x", 1);    /* full: one is waiting already */
    (void) n;
}

static void watch_state(pa_context *c, void *data)
{
    (void) data;
    pa_context_state_t st = pa_context_get_state(c);
    if (st == PA_CONTEXT_READY) {
        pa_context_set_subscribe_callback(c, watch_event, NULL);
        pa_operation *o = pa_context_subscribe(c, PA_SUBSCRIPTION_MASK_SINK | PA_SUBSCRIPTION_MASK_SOURCE |
                                               PA_SUBSCRIPTION_MASK_SINK_INPUT | PA_SUBSCRIPTION_MASK_SOURCE_OUTPUT |
                                               PA_SUBSCRIPTION_MASK_SERVER | PA_SUBSCRIPTION_MASK_CARD, NULL, NULL);
        if (o)
            pa_operation_unref(o);
    } else if (!PA_CONTEXT_IS_GOOD(st)) {   /* the server went: shown, too (Refresh finds it again) */
        watch_event(c, 0, 0, NULL);
    }
}

void snd_watch_end(void)
{
    if (WL)
        pa_threaded_mainloop_stop(WL);      /* its thread is gone after this: no more callbacks */
    if (WC) {
        pa_context_set_state_callback(WC, NULL, NULL);
        pa_context_disconnect(WC);
        pa_context_unref(WC);
    }
    if (WL)
        pa_threaded_mainloop_free(WL);
    WL = NULL, WC = NULL;
    for (int i = 0; i < 2; i++) {
        if (WATCH[i] >= 0)
            close(WATCH[i]);
        WATCH[i] = -1;
    }
}

int snd_watch(void)
{
    snd_watch_end();
    if (pipe2(WATCH, O_CLOEXEC | O_NONBLOCK) != 0) {
        WATCH[0] = WATCH[1] = -1;
        return -1;
    }
    WL = pa_threaded_mainloop_new();
    WC = WL ? pa_context_new(pa_threaded_mainloop_get_api(WL), "slynxsys") : NULL;
    if (WC)
        pa_context_set_state_callback(WC, watch_state, NULL);
    if (!WC || pa_context_connect(WC, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0 || pa_threaded_mainloop_start(WL) < 0) {
        snd_watch_end();
        return -1;
    }
    return WATCH[0];
}
