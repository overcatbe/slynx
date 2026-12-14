/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxbar's status: the network, the sound, the clipboard keeper (status.c). Told, never asked
 * over and over: NetworkManager's signals, the sound server's events, XFixes. */
#ifndef BAR_STATUS_H
#define BAR_STATUS_H

#include "slynx.h"

enum { NET_NONE, NET_CABLE, NET_WIFI, NET_CONNECTING, NET_OTHER };

typedef struct {
    int nm;                         /* NetworkManager answers */
    int kind;                       /* NET_* */
    int strength;                   /* Wi-Fi: 0 … 100 */
    char name[128];                 /* the connection's name (the Wi-Fi network's) */
    char iface[32];
    int vpn;                        /* a VPN (or WireGuard) is up */
    char vpn_name[128];
} BarNet;

typedef struct {
    int ok;                         /* a sound server answers */
    int percent, mute;
    char desc[128];                 /* the output: "Speaker", "USB headset" */
} BarSound;

/* while the volume popup is open (status_sound_more(1)): the programs playing and the microphone */
#define BAR_MAX_STREAMS 8
typedef struct {
    uint32_t index;                 /* the sound server's, for status_stream_volume */
    char name[64];                  /* the program: "Firefox", "Strawberry" */
    int percent;
} BarStream;

typedef struct {
    int n;
    BarStream s[BAR_MAX_STREAMS];   /* playing (a paused one isn't), in the server's order */
    int mic;                        /* 0 none, 1 on, 2 muted */
    char mic_users[96];             /* the programs recording from it now: "Discord, OBS" ("" none) */
} BarSoundMore;

/* changed() is called (in the main loop) whenever one of them changed */
void status_start(SxApp *app, void (*changed)(void));
const BarNet *status_net(void);
const BarSound *status_sound(void);
void status_volume_step(int percent);   /* + louder, − quieter; up to 100 % */
void status_volume_set(int percent);    /* 0 … 100, the balance kept */
void status_mute_toggle(void);
void status_sound_more(int on);         /* the popup opened (1) or closed (0): followed only meanwhile */
const BarSoundMore *status_sound_more_now(void);
void status_stream_volume(uint32_t index, int percent);  /* a program's, 0 … 100, its balance kept */
void status_mic_mute(int mute);         /* the microphone muted (1) or on (0) */

/* slynxclip: running (it owns CLIPBOARD_MANAGER), and its history (newest first) */
int status_clip_running(void);
int status_clip_history(char out[][96], int max);
void status_clip_pick(int i);           /* that one onto the clipboard again */
int status_xevent(SxApp *app, XEvent *ev);   /* 1: XFixes told us about slynxclip (on_other) */

/* a short message the way every program says one: the notification server (slynxnote) */
void status_notify(const char *summary, const char *body);

#endif
