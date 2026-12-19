/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* System → Sound: where sound goes out and comes in, how loud, and every program playing.
 *
 * Everything takes effect at once, there is no Apply: the sound server (PipeWire, or PulseAudio)
 * keeps it, WirePlumber remembers volumes and the default output by itself. The page reads the
 * server when it opens, after every change here, and whenever something changed elsewhere while it's
 * open (snd_watch: a program starts playing, a volume key, headphones); not under your hand: a slider
 * held or a list open waits until you let go. The server gone, it's looked for until it's back.
 * ../sound.c talks to the server. */
#include "../sys.h"
#include "../sound.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

/* groups: programs playing 1…12, then the rest; programs recording and cards after */
enum { G_PLAY = 1, G_NONE = SND_MAX_STREAM + 1, G_SOUND, G_NOSERVER, G_OUTPORT, G_INPORT, G_BAL,
       G_REC, G_NOREC = G_REC + SND_MAX_STREAM, G_CARD };
_Static_assert(G_CARD + SND_MAX_CARD - 1 <= 63, "form groups go to 63");

static struct {
    SysForm *form;
    Sound s;
    SxWidget *out, *out_vol, *out_mute, *in, *in_vol, *in_mute, *server;
    SxWidget *p_name[SND_MAX_STREAM], *p_vol[SND_MAX_STREAM], *p_mute[SND_MAX_STREAM], *p_to[SND_MAX_STREAM];
    SxWidget *out_port, *in_port, *balance;
    SxWidget *r_name[SND_MAX_STREAM], *r_vol[SND_MAX_STREAM], *r_mute[SND_MAX_STREAM], *r_from[SND_MAX_STREAM];
    SxWidget *c_name[SND_MAX_CARD], *c_prof[SND_MAX_CARD];
    int fd, soon, up;               /* snd_watch's, -1 none; a reading is coming; the server answers */
} P;

/* a device's connectors into a dropdown; the row only when there is a choice */
static void show_ports(SxWidget *dd, int group, const SndDev *d, int have)
{
    const char *names[SND_MAX_PORT];
    int n = have ? d->n_port : 0;
    for (int i = 0; i < n; i++)
        names[i] = d->port_desc[i];
    sx_dropdown_set_items(dd, names, n, d && d->port >= 0 ? d->port : 0);
    form_show_group(P.form, group, n > 1);
}

static void show_streams(const SndStream *st, int n, int ok, int g0, int gnone, SxWidget **name, SxWidget **vol,
                         SxWidget **mute, SxWidget **to, const SndDev *devs, int n_dev)
{
    const char *names[SND_MAX_DEV];
    for (int i = 0; i < n_dev; i++)
        names[i] = devs[i].desc;
    for (int k = 0; k < SND_MAX_STREAM; k++) {
        int on = ok && k < n;
        form_show_group(P.form, g0 + k, on);
        if (!on)
            continue;
        const SndStream *p = &st[k];
        char label[300];
        snprintf(label, sizeof label, *p->what ? "%s · %s" : "%s", p->app, p->what);
        sx_label_set(name[k], label);
        sx_slider_set(vol[k], p->percent);
        sx_widget_disable(vol[k], !p->has_volume);
        sx_check_set(mute[k], p->mute);
        int at = 0;
        for (int i = 0; i < n_dev; i++)
            if (devs[i].index == p->sink)
                at = i;
        sx_dropdown_set_items(to[k], names, n_dev, at);
    }
    form_show_group(P.form, gnone, ok && n == 0);
}

static int def_of(const SndDev *d, int n)
{
    for (int i = 0; i < n; i++)
        if (d[i].is_default)
            return i;
    return 0;
}

/* the controls show P.s */
static void show(void)
{
    SysForm *f = P.form;
    int ok = P.up = snd_read(&P.s);
    form_show_group(f, G_SOUND, ok);
    form_show_group(f, G_NOSERVER, !ok);
    const char *names[SND_MAX_DEV];
    for (int i = 0; i < P.s.n_out; i++)
        names[i] = P.s.out[i].desc;
    int o = def_of(P.s.out, P.s.n_out), in = def_of(P.s.in, P.s.n_in);
    sx_dropdown_set_items(P.out, names, P.s.n_out, o);
    if (P.s.n_out) {
        sx_slider_set(P.out_vol, P.s.out[o].percent);
        sx_check_set(P.out_mute, P.s.out[o].mute);
    }
    for (int i = 0; i < P.s.n_in; i++)
        names[i] = P.s.in[i].desc;
    sx_dropdown_set_items(P.in, names, P.s.n_in, in);
    if (P.s.n_in) {
        sx_slider_set(P.in_vol, P.s.in[in].percent);
        sx_check_set(P.in_mute, P.s.in[in].mute);
    }
    show_ports(P.out_port, G_OUTPORT, P.s.n_out ? &P.s.out[o] : NULL, P.s.n_out > 0);
    show_ports(P.in_port, G_INPORT, P.s.n_in ? &P.s.in[in] : NULL, P.s.n_in > 0);
    int bal = P.s.n_out && P.s.out[o].can_balance;
    form_show_group(f, G_BAL, ok && bal);
    if (bal)
        sx_slider_set(P.balance, P.s.out[o].balance);
    show_streams(P.s.play, P.s.n_play, ok, G_PLAY, G_NONE, P.p_name, P.p_vol, P.p_mute, P.p_to, P.s.out, P.s.n_out);
    show_streams(P.s.rec, P.s.n_rec, ok, G_REC, G_NOREC, P.r_name, P.r_vol, P.r_mute, P.r_from, P.s.in, P.s.n_in);
    for (int k = 0; k < SND_MAX_CARD; k++) {
        int on = ok && k < P.s.n_card;
        form_show_group(f, G_CARD + k, on);
        if (!on)
            continue;
        SndCard *c = &P.s.card[k];
        const char *prof[SND_MAX_PROFILE];
        for (int i = 0; i < c->n_prof; i++)
            prof[i] = c->prof_desc[i];
        sx_label_set(P.c_name[k], c->desc);
        sx_dropdown_set_items(P.c_prof[k], prof, c->n_prof, c->prof >= 0 ? c->prof : 0);
    }
    char srv[200];
    snprintf(srv, sizeof srv, _("Sound server: %s"), P.s.server);
    sx_label_set(P.server, srv);
}

static void on_change(SxWidget *w, void *data)
{
    (void) data;
    int o = sx_dropdown_get(P.out), in = sx_dropdown_get(P.in);
    if (w == P.out && o < P.s.n_out) {
        snd_set_default(1, P.s.out[o].name);
    } else if (w == P.in && in < P.s.n_in) {
        snd_set_default(0, P.s.in[in].name);
    } else if (w == P.out_vol && o < P.s.n_out) {
        snd_set_volume(1, P.s.out[o].index, &P.s.out[o].volume, sx_slider_get(w));
    } else if (w == P.out_mute && o < P.s.n_out) {
        snd_set_mute(1, P.s.out[o].index, sx_check_get(w));
    } else if (w == P.in_vol && in < P.s.n_in) {
        snd_set_volume(0, P.s.in[in].index, &P.s.in[in].volume, sx_slider_get(w));
    } else if (w == P.in_mute && in < P.s.n_in) {
        snd_set_mute(0, P.s.in[in].index, sx_check_get(w));
    } else if (w == P.out_port && o < P.s.n_out && sx_dropdown_get(w) < P.s.out[o].n_port) {
        snd_set_port(1, P.s.out[o].index, P.s.out[o].port_name[sx_dropdown_get(w)]);
    } else if (w == P.in_port && in < P.s.n_in && sx_dropdown_get(w) < P.s.in[in].n_port) {
        snd_set_port(0, P.s.in[in].index, P.s.in[in].port_name[sx_dropdown_get(w)]);
    } else if (w == P.balance && o < P.s.n_out) {
        snd_set_balance(1, P.s.out[o].index, &P.s.out[o].volume, &P.s.out[o].map, sx_slider_get(w));
    } else {
        for (int k = 0; k < P.s.n_rec; k++) {
            SndStream *r = &P.s.rec[k];
            if (w == P.r_vol[k])
                snd_rec_volume(r->index, &r->volume, sx_slider_get(w));
            else if (w == P.r_mute[k])
                snd_rec_mute(r->index, sx_check_get(w));
            else if (w == P.r_from[k] && sx_dropdown_get(w) < P.s.n_in)
                snd_rec_move(r->index, P.s.in[sx_dropdown_get(w)].index);
        }
        for (int k = 0; k < P.s.n_card; k++) {
            SndCard *c = &P.s.card[k];
            if (w == P.c_prof[k] && sx_dropdown_get(w) < c->n_prof)
                snd_card_profile(c->index, c->prof_name[sx_dropdown_get(w)]);
        }
        for (int k = 0; k < P.s.n_play; k++) {
            SndStream *p = &P.s.play[k];
            if (w == P.p_vol[k])
                snd_stream_volume(p->index, &p->volume, sx_slider_get(w));
            else if (w == P.p_mute[k])
                snd_stream_mute(p->index, sx_check_get(w));
            else if (w == P.p_to[k] && sx_dropdown_get(w) < P.s.n_out)
                snd_stream_move(p->index, P.s.out[sx_dropdown_get(w)].index);
        }
    }
    show();                             /* as the server has it now */
}

/* ---- changed elsewhere ---- */
static int in_hand(void)                /* a slider held, a dropdown's list open */
{
    SxWindow *w = form_window(P.form);
    for (int i = 0; i < w->app->n_windows; i++)
        if (w->app->windows[i]->popup)
            return 1;
    return w->grab != NULL;
}

static void watch_end(SysForm *f, void *data)
{
    (void) f; (void) data;
    if (P.fd >= 0)
        sx_unwatch(sys_app(), P.fd);
    P.fd = -1;
    snd_watch_end();
}

static void watch_start(void);

static void server_back(SysForm *f)     /* it went (restarted, updated): looked for until it's there */
{
    show();
    if (P.up)
        watch_start();
    else
        form_after(f, 3000, server_back);
}

static void changed_soon(SysForm *f)
{
    if (in_hand()) {
        form_after(f, 300, changed_soon);
        return;
    }
    P.soon = 0;
    show();
    if (!P.up) {
        watch_end(f, NULL);
        form_after(f, 3000, server_back);
    }
}

static void on_watch(SxApp *app, void *data)
{
    (void) app; (void) data;
    char b[256];
    ssize_t n;
    while ((n = read(P.fd, b, sizeof b)) == (ssize_t) sizeof b)
        ;
    if (!P.soon) {                      /* several at once (a program starts): read once, a moment later */
        P.soon = 1;
        form_after(P.form, 120, changed_soon);
    }
}

static void watch_start(void)
{
    watch_end(P.form, NULL);
    P.fd = snd_watch();
    if (P.fd >= 0 && !sx_watch(sys_app(), P.fd, on_watch, NULL))
        watch_end(P.form, NULL);
}

static void on_refresh(SxWidget *w, void *data)
{
    (void) w; (void) data;
    show();
    watch_start();
}

static void build(SysForm *f)
{
    SxWindow *win = form_window(f);
    memset(&P, 0, sizeof P);
    P.form = f;
    P.fd = -1;
    form_on_free(f, watch_end, NULL);

    form_group(f, G_NOSERVER);
    form_text(f, N_("No sound server answers (PipeWire with pipewire-pulse, or PulseAudio). Is it running?"));

    form_group(f, G_SOUND);
    form_heading(f, N_("Output"));
    P.out = sx_dropdown_new(win, NULL, 0, 0);
    form_row(f, N_("Plays on"), P.out);
    form_group(f, G_OUTPORT);
    P.out_port = sx_dropdown_new(win, NULL, 0, 0);
    form_row(f, N_("Connector"), P.out_port);
    form_group(f, G_SOUND);
    P.out_vol = sx_slider_new(win, 0, 150, 50, "%");
    form_row(f, N_("Volume"), P.out_vol);
    form_group(f, G_BAL);
    P.balance = sx_slider_new(win, -100, 100, 0, NULL);
    form_row(f, N_("Balance"), P.balance);
    form_group(f, G_SOUND);
    P.out_mute = sx_check_new(win, _("Mute"), 0);
    form_row(f, NULL, P.out_mute);

    form_heading(f, N_("Input"));
    P.in = sx_dropdown_new(win, NULL, 0, 0);
    form_row(f, N_("Listens on"), P.in);
    form_group(f, G_INPORT);
    P.in_port = sx_dropdown_new(win, NULL, 0, 0);
    form_row(f, N_("Connector"), P.in_port);
    form_group(f, G_SOUND);
    P.in_vol = sx_slider_new(win, 0, 150, 50, "%");
    form_row(f, N_("Volume"), P.in_vol);
    P.in_mute = sx_check_new(win, _("Mute"), 0);
    form_row(f, NULL, P.in_mute);

    form_column(f, 1);                  /* the right column, as in Appearance */
    form_heading(f, N_("Programs playing"));
    for (int k = 0; k < SND_MAX_STREAM; k++) {
        form_group(f, G_PLAY + k);
        P.p_name[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_wide(f, P.p_name[k]);
        P.p_vol[k] = sx_slider_new(win, 0, 150, 100, "%");
        P.p_mute[k] = sx_check_new(win, _("Mute"), 0);
        P.p_to[k] = sx_dropdown_new(win, NULL, 0, 0);
        SxWidget *line[] = { P.p_vol[k], P.p_mute[k], P.p_to[k] };
        form_line(f, NULL, line, 3);
    }
    form_group(f, G_NONE);
    form_text(f, N_("Nothing is playing right now."));

    form_group(f, G_SOUND);
    form_heading(f, N_("Programs recording"));
    for (int k = 0; k < SND_MAX_STREAM; k++) {
        form_group(f, G_REC + k);
        P.r_name[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_wide(f, P.r_name[k]);
        P.r_vol[k] = sx_slider_new(win, 0, 150, 100, "%");
        P.r_mute[k] = sx_check_new(win, _("Mute"), 0);
        P.r_from[k] = sx_dropdown_new(win, NULL, 0, 0);
        SxWidget *line[] = { P.r_vol[k], P.r_mute[k], P.r_from[k] };
        form_line(f, NULL, line, 3);
    }
    form_group(f, G_NOREC);
    form_text(f, N_("Nothing is listening right now."));

    form_group(f, G_SOUND);
    form_heading(f, N_("Sound cards"));
    form_text(f, N_("How each card is used: stereo, surround, HDMI, both ways (\"duplex\"), or off. Off frees it "
                 "for other programs; what has nothing plugged in isn't offered."));
    for (int k = 0; k < SND_MAX_CARD; k++) {
        form_group(f, G_CARD + k);
        P.c_name[k] = sx_label_new(win, "", SX_LABEL_NORMAL);
        form_wide(f, P.c_name[k]);
        P.c_prof[k] = sx_dropdown_new(win, NULL, 0, 0);
        form_row(f, N_("Used as"), P.c_prof[k]);
    }
    form_group(f, G_SOUND);
    SxWidget *refresh = sx_button_new(win, _("Refresh"), SX_BUTTON_NORMAL);
    sx_widget_on_change(refresh, on_refresh, NULL);
    form_row(f, NULL, refresh);
    form_gap(f);
    P.server = sx_label_new(win, "", SX_LABEL_DIM);
    form_wide(f, P.server);
    form_text(f, N_("Over 100 % is louder than the device itself goes, and may crackle. Changes take effect "
                 "at once; the sound server keeps them."));
    form_group(f, 0);
    form_column(f, 0);

    SxWidget *live[] = { P.out, P.out_vol, P.out_mute, P.in, P.in_vol, P.in_mute, P.out_port, P.in_port, P.balance };
    for (size_t i = 0; i < sizeof live / sizeof live[0]; i++)
        sx_widget_on_change(live[i], on_change, NULL);
    for (int k = 0; k < SND_MAX_STREAM; k++) {
        sx_widget_on_change(P.p_vol[k], on_change, NULL);
        sx_widget_on_change(P.p_mute[k], on_change, NULL);
        sx_widget_on_change(P.p_to[k], on_change, NULL);
        sx_widget_on_change(P.r_vol[k], on_change, NULL);
        sx_widget_on_change(P.r_mute[k], on_change, NULL);
        sx_widget_on_change(P.r_from[k], on_change, NULL);
    }
    for (int k = 0; k < SND_MAX_CARD; k++)
        sx_widget_on_change(P.c_prof[k], on_change, NULL);
}

static void load(SysForm *f)
{
    (void) f;
    show();
    watch_start();
}

const SysPage page_sound = {
    .area = N_("System"), .name = N_("Sound"), .id = "system/sound",
    .words = "sound audio volume speaker headphones microphone mic output input pipewire pulseaudio mute "
             "balance hdmi card profile port connector recording surround",
    .about = "Where sound plays and where it is heard, how loud, every program playing or recording, "
                "and how each sound card is used.",

    .build = build, .load = load,
};
