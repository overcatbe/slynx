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
    char id[64];                    /* "vlc", from its bus name */
    char desktop[128];              /* its DesktopEntry ("org.strawberrymusicplayer.strawberry"), if it says */
    char title[256], artist[256];
    int state;                      /* MUSIC_* */
    int can_next, can_prev, can_play, can_pause, can_raise;
    unsigned long played;           /* when it last began playing (a count): the newest is followed */
} MusicPlayer;

/* changed() is called (in the main loop) whenever a player comes, goes or changes */
void music_start(SxApp *app, void (*changed)(void));
int music_count(void);
const MusicPlayer *music_player(int i);
int music_current(void);            /* the one followed: picked, else the preferred one, and only that one;
                                       none chosen: playing, else the last one; -1 none */
int music_is_chosen(void);          /* one is picked or preferred */
const char *music_waiting(void);    /* the chosen one isn't there: its name; else NULL */
void music_follow(int i);           /* picked by hand (until the bar ends); -1 none any more */
void music_prefer(const char *id);  /* the preferred player (bar: music-prefer), instead of a picked one; NULL none */
const char *music_preferred(void);  /* as set, "" none */
int music_is_preferred(const MusicPlayer *p);
void music_send(const char *method);    /* to the one followed: "PlayPause", "Next", "Previous", "Stop" */
void music_key(const char *method);     /* a media key: the same; the chosen one away: what plays */
/* MPD as a player too: its address (host[:port], password@host[:port], /a/socket; NULL or "": off)
 * and a playlist editor to start from the menu (a command line) */
void music_mpd(SxApp *app, const char *addr, const char *editor);
void music_raise(void);             /* its window up */

#endif
