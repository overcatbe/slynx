/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Sound: the outputs, inputs and the programs playing, through the sound server (sound.c). */
#ifndef SYS_SOUND_H
#define SYS_SOUND_H

#include <pulse/pulseaudio.h>

#define SND_MAX_DEV 16
#define SND_MAX_STREAM 12
#define SND_MAX_PORT 8
#define SND_MAX_CARD 8
#define SND_MAX_PROFILE 24

typedef struct {
    uint32_t index;
    char name[256];                 /* the server's name for it */
    char desc[256];                 /* for people: "Speaker", "USB headset" */
    pa_cvolume volume;
    pa_channel_map map;             /* which channel is left, right … (for the balance) */
    int percent, mute, is_default;
    int balance;                    /* -100 all left … 0 even … 100 all right */
    int can_balance;                /* it has a left and a right */
    /* its connectors ("ports"): speaker, headphones, line out …; one of them is in use */
    char port_name[SND_MAX_PORT][128], port_desc[SND_MAX_PORT][160];
    int n_port, port;               /* port: the one in use, -1 none */
} SndDev;

/* a sound card, and how it is used (its "profile": stereo out, HDMI, duplex, off …) */
typedef struct {
    uint32_t index;
    char name[256], desc[256];
    char prof_name[SND_MAX_PROFILE][128], prof_desc[SND_MAX_PROFILE][160];
    int n_prof, prof;               /* prof: the one in use */
} SndCard;

typedef struct {
    uint32_t index;
    char app[128];                  /* the program */
    char what[128];                 /* what it plays (media name), may be "" */
    uint32_t sink;                  /* the output it goes to (a recording: the input it hears) */
    pa_cvolume volume;
    int percent, mute, has_volume;
} SndStream;

typedef struct {
    SndDev out[SND_MAX_DEV], in[SND_MAX_DEV];
    int n_out, n_in;
    SndStream play[SND_MAX_STREAM];
    int n_play;
    SndStream rec[SND_MAX_STREAM];  /* programs recording */
    int n_rec;
    SndCard card[SND_MAX_CARD];
    int n_card;
    char server[128];               /* "PulseAudio (on PipeWire 1.6.11)" */
} Sound;

/* told of changes while a page shows them (another program plays, a volume, a device plugged in): an fd
 * that becomes readable (-1: none); read it empty, then snd_read. snd_watch_end when the page goes */
int snd_watch(void);
void snd_watch_end(void);
int snd_read(Sound *s);                                     /* 0: no sound server */
void snd_set_default(int output, const char *name);
void snd_set_volume(int output, uint32_t index, const pa_cvolume *now, int percent);
void snd_set_mute(int output, uint32_t index, int mute);
void snd_stream_volume(uint32_t index, const pa_cvolume *now, int percent);
void snd_stream_mute(uint32_t index, int mute);
void snd_stream_move(uint32_t index, uint32_t sink);
void snd_set_port(int output, uint32_t index, const char *port);
void snd_set_balance(int output, uint32_t index, const pa_cvolume *now, const pa_channel_map *map, int balance);
void snd_card_profile(uint32_t card, const char *profile);
void snd_rec_volume(uint32_t index, const pa_cvolume *now, int percent);
void snd_rec_mute(uint32_t index, int mute);
void snd_rec_move(uint32_t index, uint32_t source);

#endif
