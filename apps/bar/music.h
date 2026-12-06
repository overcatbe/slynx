/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxbar's music: the players on the session bus that speak MPRIS (music.c). Told, never asked
 * over and over: the bus says when one comes, goes, or plays something else. */
#ifndef BAR_MUSIC_H
#define BAR_MUSIC_H

#include "slynx.h"

#define MUSIC_MAX 8

enum { MUSIC_STOPPED, MUSIC_PAUSED, MUSIC_PLAYING };

typedef struct {
    char bus[160];                  /* org.mpris.MediaPlayer2.vlc */
    char owner[64];                 /* its unique name (:1.42): the signals come from it */
    char name[96];                  /* "VLC media player" (its Identity) */
    char title[256], artist[256];
    int state;                      /* MUSIC_* */
    int can_next, can_prev, can_play, can_pause, can_raise;
    unsigned long played;           /* when it last began playing (a count): the newest is followed */
} MusicPlayer;

/* changed() is called (in the main loop) whenever a player comes, goes or changes */
void music_start(SxApp *app, void (*changed)(void));
int music_count(void);
const MusicPlayer *music_player(int i);
int music_current(void);            /* the one followed: picked, else playing, else the last one; -1 none */
void music_follow(int i);           /* picked by hand (until it goes) */
void music_send(const char *method);    /* to the one followed: "PlayPause", "Next", "Previous" */
void music_raise(void);             /* its window up */

#endif
