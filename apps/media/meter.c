/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The sound levels for slynxmedia's meters, through libpulse (PipeWire answers it as pipewire-pulse,
 * PulseAudio itself too). One connection while slynxmedia runs; its loop is turned from a timer,
 * never blocking. A level is a small stream with peak detection (25 values a second, as pavucontrol
 * does): from the default output's monitor (what's playing) and, only while Microphone is ticked,
 * from the default input. The microphone's stream shows in slynxbar's list of who records from it,
 * as it should: it does listen. The output's is a meter only (media.role abstract).
 *
 * The default output or input changed (slynxsys → Sound, a headset plugged in): the names are read
 * again and the meters follow.
 *
 * One program's sound only: the programs playing are listed (their streams, by name); the screen
 * sound's meter then follows that program's stream alone (a monitor of one stream, as pavucontrol's
 * meters do), and a recording gets it from here: a stream of its own, 48 kHz stereo floats, written
 * into a pipe ffmpeg reads. Silence is written while the program plays nothing (paused, between two
 * videos), so the sound keeps pace with the picture; a new stream of the same program (the next
 * video) is found again by its name. A program with several streams at once: the first. */
#include "media.h"
#include <pulse/pulseaudio.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>

static SxApp *APP;
static pa_mainloop *ML;
static pa_context *CTX;
static char DEF_SINK[256], DEV[N_SRC][320];
static pa_stream *ST[N_SRC];
static int WANT[N_SRC];
static float PEAK[N_SRC];
static void (*CHANGED)(void *data);
static void *CHANGED_DATA;

/* the programs playing, the outputs' monitors (by index), the one chosen ("": everything) */
typedef struct {
    uint32_t idx, sink;
    char name[128];
} Prog;
static Prog PROGS[32], NEXT[32];
static int N_PROGS, N_NEXT;
static uint32_t SINK_IDX[32], SINK_MON[32];
static int N_SINKS;
static char WANT_PROG[128];
static uint32_t METER_IDX = PA_INVALID_INDEX;   /* the stream the screen meter follows now */
static void (*PROGS_CHANGED)(void *data);
static void *PROGS_DATA;

/* the recording's own stream of the chosen program, into a pipe */
static pa_stream *CAP;
static uint32_t CAP_IDX = PA_INVALID_INDEX;
static int CAP_FD = -1;
static char *CAP_BUF;
static size_t CAP_N, CAP_SIZE;
static double CAP_T0;
static unsigned long long CAP_FRAMES;           /* written into the pipe */
static void cap_connect(void);

static void reconnect(int src);

static void on_read(pa_stream *s, size_t n, void *data)
{
    int src = (int) (intptr_t) data;
    const void *d;
    while (pa_stream_readable_size(s) > 0) {
        if (pa_stream_peek(s, &d, &n) < 0)
            return;
        if (!n)
            return;
        if (d) {                        /* NULL: a hole, nothing to read */
            const float *f = d;
            for (size_t i = 0; i < n / sizeof(float); i++) {
                float v = fabsf(f[i]);
                if (v > PEAK[src])
                    PEAK[src] = v;
            }
        }
        pa_stream_drop(s);
    }
}

static void close_stream(int src)
{
    if (!ST[src])
        return;
    pa_stream_set_read_callback(ST[src], NULL, NULL);
    pa_stream_disconnect(ST[src]);
    pa_stream_unref(ST[src]);
    ST[src] = NULL;
    PEAK[src] = 0;
}

static void reconnect(int src)
{
    close_stream(src);
    if (!WANT[src] || !*DEV[src] || !CTX || pa_context_get_state(CTX) != PA_CONTEXT_READY)
        return;
    pa_sample_spec ss = { .format = PA_SAMPLE_FLOAT32NE, .rate = 25, .channels = 1 };
    pa_proplist *pl = pa_proplist_new();
    pa_proplist_sets(pl, PA_PROP_APPLICATION_NAME, "slynxmedia");
    pa_proplist_sets(pl, PA_PROP_APPLICATION_ICON_NAME, "slynxmedia");
    if (src == SRC_SCREEN)              /* a meter on what's playing: no recorder of anyone */
        pa_proplist_sets(pl, PA_PROP_MEDIA_ROLE, "abstract");
    ST[src] = pa_stream_new_with_proplist(CTX, src == SRC_MIC ? _("Microphone level") : _("Screen sound level"), &ss,
                                          NULL, pl);
    pa_proplist_free(pl);
    if (!ST[src])
        return;
    pa_stream_set_read_callback(ST[src], on_read, (void *) (intptr_t) src);
    pa_buffer_attr ba = { .maxlength = (uint32_t) -1, .fragsize = sizeof(float) };
    const char *dev = DEV[src];
    char mon[32];
    METER_IDX = src == SRC_SCREEN ? PA_INVALID_INDEX : METER_IDX;
    if (src == SRC_SCREEN && *WANT_PROG) {      /* one program: its stream alone */
        const Prog *p = NULL;
        for (int i = 0; i < N_PROGS && !p; i++)
            if (!strcmp(PROGS[i].name, WANT_PROG))
                p = &PROGS[i];
        uint32_t m = PA_INVALID_INDEX;
        for (int i = 0; p && i < N_SINKS; i++)
            if (SINK_IDX[i] == p->sink)
                m = SINK_MON[i];
        if (!p || m == PA_INVALID_INDEX) {      /* it plays nothing now: no level */
            close_stream(src);
            return;
        }
        pa_stream_set_monitor_stream(ST[src], p->idx);
        snprintf(mon, sizeof mon, "%u", m);
        dev = mon;
        METER_IDX = p->idx;
    }
    if (pa_stream_connect_record(ST[src], dev, &ba,
                                 PA_STREAM_DONT_MOVE | PA_STREAM_PEAK_DETECT | PA_STREAM_ADJUST_LATENCY) < 0)
        close_stream(src);
}

/* ---- the defaults ---- */
static void on_sink(pa_context *c, const pa_sink_info *i, int eol, void *data)
{
    (void) c, (void) data;
    if (eol || !i)
        return;
    if (i->monitor_source_name && strcmp(DEV[SRC_SCREEN], i->monitor_source_name)) {
        snprintf(DEV[SRC_SCREEN], sizeof DEV[SRC_SCREEN], "%s", i->monitor_source_name);
        reconnect(SRC_SCREEN);
        if (CHANGED)
            CHANGED(CHANGED_DATA);
    }
}

static void on_server(pa_context *c, const pa_server_info *i, void *data)
{
    (void) data;
    if (!i)
        return;
    const char *src = i->default_source_name ? i->default_source_name : "";
    if (strcmp(DEV[SRC_MIC], src)) {
        snprintf(DEV[SRC_MIC], sizeof DEV[SRC_MIC], "%s", src);
        reconnect(SRC_MIC);
        if (CHANGED)
            CHANGED(CHANGED_DATA);
    }
    snprintf(DEF_SINK, sizeof DEF_SINK, "%s", i->default_sink_name ? i->default_sink_name : "");
    if (*DEF_SINK) {
        pa_operation *o = pa_context_get_sink_info_by_name(c, DEF_SINK, on_sink, NULL);
        if (o)
            pa_operation_unref(o);
    }
}

/* ---- the programs playing, and the outputs (whose monitor a program's stream is heard on) ---- */
static void on_sink_list(pa_context *c, const pa_sink_info *i, int eol, void *data)
{
    (void) c, (void) data;
    static int n;
    if (eol) {
        N_SINKS = n, n = 0;
        return;
    }
    if (i && n < 32)
        SINK_IDX[n] = i->index, SINK_MON[n] = i->monitor_source, n++;
}

static const Prog *find_prog(const char *name)
{
    for (int i = 0; i < N_PROGS; i++)
        if (!strcmp(PROGS[i].name, name))
            return &PROGS[i];
    return NULL;
}

static void on_input_list(pa_context *c, const pa_sink_input_info *i, int eol, void *data)
{
    (void) c, (void) data;
    if (!eol) {
        if (!i || N_NEXT >= 32)
            return;
        const char *app = pa_proplist_gets(i->proplist, PA_PROP_APPLICATION_NAME);
        const char *role = pa_proplist_gets(i->proplist, PA_PROP_MEDIA_ROLE);
        if (role && (!strcmp(role, "event") || !strcmp(role, "abstract")))
            return;                     /* clicks and meters: not a program playing */
        if (!app || !*app)
            app = i->name ? i->name : "";
        if (!*app || !strcmp(app, "slynxmedia"))
            return;
        for (int k = 0; k < N_NEXT; k++)
            if (!strcmp(NEXT[k].name, app))
                return;                 /* its first stream only */
        NEXT[N_NEXT].idx = i->index, NEXT[N_NEXT].sink = i->sink;
        snprintf(NEXT[N_NEXT].name, sizeof NEXT[N_NEXT].name, "%s", app);
        N_NEXT++;
        return;
    }
    memcpy(PROGS, NEXT, sizeof NEXT);
    N_PROGS = N_NEXT, N_NEXT = 0;
    if (*WANT_PROG) {                   /* the chosen one's stream came, went or is a new one */
        const Prog *p = find_prog(WANT_PROG);
        uint32_t now = p ? p->idx : PA_INVALID_INDEX;
        if (now != METER_IDX)
            reconnect(SRC_SCREEN);
        if (CAP_FD >= 0 && now != CAP_IDX)
            cap_connect();
    }
    if (PROGS_CHANGED)
        PROGS_CHANGED(PROGS_DATA);
}

static void ask_programs(void)
{
    pa_operation *o = pa_context_get_sink_info_list(CTX, on_sink_list, NULL);
    if (o)
        pa_operation_unref(o);
    N_NEXT = 0;
    o = pa_context_get_sink_input_info_list(CTX, on_input_list, NULL);
    if (o)
        pa_operation_unref(o);
}

int meter_programs(char (*names)[128], int max)
{
    int n = 0;
    for (int i = 0; i < N_PROGS && n < max; i++)
        snprintf(names[n++], 128, "%s", PROGS[i].name);
    return n;
}

void meter_program(const char *name)
{
    snprintf(WANT_PROG, sizeof WANT_PROG, "%s", name ? name : "");
    reconnect(SRC_SCREEN);
}

const char *meter_program_chosen(void)
{
    return WANT_PROG;
}

void meter_on_programs(void (*fn)(void *data), void *data)
{
    PROGS_CHANGED = fn, PROGS_DATA = data;
}

/* ---- the chosen program's sound for a recording ---- */
static double mono_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double) t.tv_sec + t.tv_nsec / 1e9;
}

#define CAP_RATE 48000
#define CAP_FRAME (2 * sizeof(float))   /* stereo */

static void cap_add(const void *d, size_t n)
{
    if (CAP_N + n > CAP_SIZE) {
        size_t want = CAP_N + n + 65536;
        if (want > 16u << 20)           /* ffmpeg doesn't read: more than ~40 s waiting is dropped */
            return;
        char *b = realloc(CAP_BUF, want);
        if (!b)
            return;
        CAP_BUF = b, CAP_SIZE = want;
    }
    if (d)
        memcpy(CAP_BUF + CAP_N, d, n);
    else
        memset(CAP_BUF + CAP_N, 0, n);  /* a hole: silence */
    CAP_N += n;
    CAP_FRAMES += n / CAP_FRAME;
}

static void on_cap_read(pa_stream *s, size_t n, void *data)
{
    (void) data;
    const void *d;
    while (pa_stream_readable_size(s) > 0) {
        if (pa_stream_peek(s, &d, &n) < 0 || !n)
            return;
        cap_add(d, n);
        pa_stream_drop(s);
    }
}

static void cap_close(void)
{
    if (!CAP)
        return;
    pa_stream_set_read_callback(CAP, NULL, NULL);
    pa_stream_disconnect(CAP);
    pa_stream_unref(CAP);
    CAP = NULL;
    CAP_IDX = PA_INVALID_INDEX;
}

static void cap_connect(void)
{
    cap_close();
    const Prog *p = find_prog(WANT_PROG);
    uint32_t m = PA_INVALID_INDEX;
    for (int i = 0; p && i < N_SINKS; i++)
        if (SINK_IDX[i] == p->sink)
            m = SINK_MON[i];
    if (!p || m == PA_INVALID_INDEX || !CTX)
        return;                         /* not playing now: silence is written meanwhile */
    pa_sample_spec ss = { .format = PA_SAMPLE_FLOAT32LE, .rate = CAP_RATE, .channels = 2 };
    pa_proplist *pl = pa_proplist_new();
    pa_proplist_sets(pl, PA_PROP_APPLICATION_NAME, "slynxmedia");
    CAP = pa_stream_new_with_proplist(CTX, _("Recording a program's sound"), &ss, NULL, pl);
    pa_proplist_free(pl);
    if (!CAP)
        return;
    pa_stream_set_read_callback(CAP, on_cap_read, NULL);
    pa_stream_set_monitor_stream(CAP, p->idx);
    char mon[32];
    snprintf(mon, sizeof mon, "%u", m);
    pa_buffer_attr ba = { .maxlength = (uint32_t) -1, .fragsize = (uint32_t) (CAP_RATE / 50 * CAP_FRAME) };
    if (pa_stream_connect_record(CAP, mon, &ba, PA_STREAM_DONT_MOVE | PA_STREAM_ADJUST_LATENCY) < 0) {
        cap_close();
        return;
    }
    CAP_IDX = p->idx;
}

int meter_capture_start(int fd)
{
    if (!*WANT_PROG || CAP_FD >= 0)
        return 0;
    CAP_FD = fd;
    CAP_N = 0, CAP_FRAMES = 0;
    CAP_T0 = mono_s();
    cap_connect();
    return 1;
}

void meter_capture_stop(void)
{
    cap_close();
    if (CAP_FD >= 0)
        close(CAP_FD);                  /* ffmpeg sees the end of this input */
    CAP_FD = -1;
    CAP_N = 0;
}

/* every turn: what's there into the pipe; silence where the program was quiet, so it keeps pace */
static void cap_pump(void)
{
    if (CAP_FD < 0)
        return;
    unsigned long long due = (unsigned long long) ((mono_s() - CAP_T0) * CAP_RATE);
    if (due > CAP_FRAMES + CAP_RATE / 4) {      /* more than a quarter second behind */
        unsigned long long gap = due - CAP_FRAMES;
        while (gap > 0) {
            size_t k = gap > 4800 ? 4800 : (size_t) gap;
            cap_add(NULL, k * CAP_FRAME);
            gap -= k;
        }
    }
    while (CAP_N > 0) {
        ssize_t w = write(CAP_FD, CAP_BUF, CAP_N);
        if (w <= 0) {
            if (w < 0 && errno == EPIPE)
                meter_capture_stop();   /* ffmpeg is gone */
            break;                      /* full: the rest next turn */
        }
        memmove(CAP_BUF, CAP_BUF + w, CAP_N - (size_t) w);
        CAP_N -= (size_t) w;
    }
}

static void ask_defaults(void)
{
    pa_operation *o = pa_context_get_server_info(CTX, on_server, NULL);
    if (o)
        pa_operation_unref(o);
}

static void on_event(pa_context *c, pa_subscription_event_type_t t, uint32_t idx, void *data)
{
    (void) c, (void) idx, (void) data;
    unsigned f = t & PA_SUBSCRIPTION_EVENT_FACILITY_MASK;
    if (f == PA_SUBSCRIPTION_EVENT_SERVER)
        ask_defaults();
    else if (f == PA_SUBSCRIPTION_EVENT_SINK_INPUT || f == PA_SUBSCRIPTION_EVENT_SINK)
        ask_programs();
}

static void on_state(pa_context *c, void *data)
{
    (void) data;
    if (pa_context_get_state(c) != PA_CONTEXT_READY)
        return;
    pa_context_set_subscribe_callback(c, on_event, NULL);
    pa_operation *o = pa_context_subscribe(
        c, PA_SUBSCRIPTION_MASK_SERVER | PA_SUBSCRIPTION_MASK_SINK_INPUT | PA_SUBSCRIPTION_MASK_SINK, NULL, NULL);
    if (o)
        pa_operation_unref(o);
    ask_defaults();
    ask_programs();
}

static void turn(SxApp *app, void *data)
{
    (void) data;
    if (!ML)
        return;
    for (int i = 0; i < 64 && pa_mainloop_iterate(ML, 0, NULL) > 0; i++)
        ;
    cap_pump();
    pa_context_state_t st = CTX ? pa_context_get_state(CTX) : PA_CONTEXT_FAILED;
    if (!PA_CONTEXT_IS_GOOD(st)) {      /* the server went away (restarted): start over */
        for (int s = 0; s < N_SRC; s++)
            close_stream(s), *DEV[s] = 0;
        if (CTX)
            pa_context_unref(CTX);
        CTX = pa_context_new(pa_mainloop_get_api(ML), "slynxmedia");
        if (CTX) {
            pa_context_set_state_callback(CTX, on_state, NULL);
            pa_context_connect(CTX, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL);
        }
        sx_after(app, 2000, turn, NULL);
        return;
    }
    sx_after(app, 40, turn, NULL);
}

int meter_init(SxApp *app)
{
    APP = app;
    ML = pa_mainloop_new();
    if (!ML)
        return 0;
    CTX = pa_context_new(pa_mainloop_get_api(ML), "slynxmedia");
    if (!CTX)
        return 0;
    pa_context_set_state_callback(CTX, on_state, NULL);
    if (pa_context_connect(CTX, NULL, PA_CONTEXT_NOAUTOSPAWN, NULL) < 0)
        return 0;
    sx_after(app, 10, turn, NULL);
    return 1;
}

void meter_listen(int src, int on)
{
    if (WANT[src] == !!on)
        return;
    WANT[src] = !!on;
    reconnect(src);
}

float meter_level(int src)
{
    float v = PEAK[src];
    PEAK[src] = 0;
    return v > 1 ? 1 : v;
}

const char *meter_device(int src)
{
    return DEV[src];
}

void meter_on_change(void (*fn)(void *data), void *data)
{
    CHANGED = fn, CHANGED_DATA = data;
}
