/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia: recording the screen, its sound and the microphone into projects (main.c); the
 * sound levels through libpulse (meter.c); ffmpeg doing the recording (rec.c); the part of the
 * screen chosen by hand (pick.c). */
#ifndef MEDIA_H
#define MEDIA_H

#include "slynx.h"
#include <stdint.h>
#include <sys/types.h>

/* ---- pick.c ---- */
uint32_t *pick_screen_grab(SxApp *app, int *sw, int *sh);   /* the whole screen now, 0xAARRGGBB; free() */
/* 1 with the part chosen in x, y, w, h; 0 cancelled. px: the frozen screen (pick_screen_grab) */
int pick_area(SxApp *app, const uint32_t *px, int sw, int sh, const char *title, const char *hint, int *x, int *y,
              int *w, int *h);

/* ---- meter.c: the sound server (PipeWire or PulseAudio, through libpulse) ---- */
enum { SRC_SCREEN, SRC_MIC, N_SRC };    /* what's playing (the default output's monitor), the default input */
int meter_init(SxApp *app);             /* 0: no sound server */
void meter_listen(int src, int on);     /* its level read (the microphone only while it's ticked) */
float meter_level(int src);             /* 0 … 1, the loudest since the last call */
const char *meter_device(int src);      /* the source's name for ffmpeg; "" unknown */
void meter_on_change(void (*fn)(void *data), void *data);   /* the default output or input changed */
/* one program's sound instead of everything: the programs playing (by name), the one chosen ("" or
 * NULL: everything); the screen meter follows it */
int meter_programs(char (*names)[128], int max);
void meter_program(const char *name);
const char *meter_program_chosen(void);
void meter_on_programs(void (*fn)(void *data), void *data);
/* the chosen program's sound into fd (48 kHz stereo f32le, silence while it plays nothing) until
 * stop, which closes fd; 0: none chosen */
int meter_capture_start(int fd);
void meter_capture_stop(void);

/* ---- cam.c: the camera ---- */
typedef struct {
    char dev[64];                       /* /dev/video0; "test": the test picture */
    char name[96];
} CamDev;
typedef struct {
    int fake;                           /* the test picture (SLYNXMEDIA_TEST_CAMERA) */
    char dev[64];
    char fmt[24];                       /* "mjpeg", "yuyv422"; "": the camera's own choice */
    int w, h;                           /* 0: its own */
} CamSel;
enum { CORNER_TL, CORNER_TR, CORNER_BL, CORNER_BR, N_CORNERS };
int cam_list(CamDev *out, int max);     /* from sysfs, nothing opened; how many */
/* how to read it (ffmpeg lists its formats; nothing streamed): done(sel, data) */
void cam_probe(SxApp *app, const char *dev, void (*done)(const CamSel *sel, void *data), void *data);
int cam_args(const CamSel *c, const char **out);    /* ffmpeg's input options and -i for it; how many (≤ 12) */
/* a small live picture (320 wide, 10 a second, 0xAARRGGBB) for the preview; stop waits until the
 * camera is free again */
int cam_feed_start(SxApp *app, const CamSel *c, void (*frame)(const uint32_t *px, int w, int h, void *data),
                   void *data);
void cam_feed_stop(void);
int cam_feed_running(void);

/* ---- tray.c: the red dot in the tray while recording; a click stops ---- */
enum { TRAY_NONE, TRAY_REC, TRAY_PAUSED, TRAY_REPLAY };
/* click(): stop a recording, or save the replay buffer; no session bus: nothing */
void media_tray_init(SxApp *app, SxWindow *win, void (*click)(void));
void media_tray_set(int state);         /* TRAY_*: shown, changed, gone */

/* ---- rec.c: ffmpeg ---- */
typedef struct {
    int picture;                        /* record the screen: x, y, w, h */
    int x, y, w, h, fps;
    int screen_sound, mic;              /* and these */
    int vol[N_SRC];                     /* percent */
    int prog_fd;                        /* ≥ 0: the screen sound is one program's, from this pipe (meter.c) */
    int cam;                            /* the camera: in a corner of the picture, or alone */
    CamSel camsel;
    int corner, cam_pct;                /* CORNER_*; its width in percent of the picture's */
    const char *segdir;                 /* the replay buffer: pieces piece-<source>-NNN.mkv in here, not file */
    int segsec, segwrap;                /* each this long, this many, then overwritten */
} RecWhat;

/* which encoders work here, found once in the background: done(data) when known */
void rec_probe(SxApp *app, void (*done)(void *data), void *data);
const char *rec_video_encoder(void);    /* "h264_vaapi", …; "" none found (yet) */
const char *rec_audio_encoder(void);
const char *rec_video_device(void);     /* VAAPI's render node, "" none */
const char *rec_av1_encoder(void);      /* "av1_vaapi", "av1_nvenc"; "" none (no WebM export) */
int rec_has_mp3(void);                  /* libmp3lame (MP3 export) */
int rec_video_options(const char **o);  /* the encoder's options after -c:v; how many (≤ 12) */    /* "libopus", "opus", "flac" */
/* a part into file (a pause ends one): an ffmpeg for each source, joined into file at the end; 1
 * started. ended(ok, why, data) when that's done: ok 1 the file is there; why: ffmpeg's last words
 * when it failed, or (ok) why it stopped without being asked */
int rec_start(SxApp *app, const RecWhat *what, const char *file, void (*ended)(int ok, const char *why, void *data),
              void *data);
void rec_stop(void);                    /* ffmpeg closes the file properly; ended() follows */
int rec_running(void);
void rec_abort(void);                   /* the program ends: ffmpeg stopped now, waited for */
/* the parts one after the other into out (no re-encoding, in the background), the parts deleted
 * when it worked (keep: never; the replay buffer's pieces); one part is just renamed (unless keep).
 * done(ok, why, data); 0: it couldn't even start */
int rec_join(SxApp *app, char *const *parts, int n, const char *out, int keep,
             void (*done)(int ok, const char *why, void *data), void *data);
/* the replay buffer's (segdir) last seconds into out, each source's pieces put side by side, in the
 * background: done(ok, why, data); 1 started, -1 nothing kept yet, 0 it couldn't */
int rec_replay_save(SxApp *app, const char *segdir, int seconds, const char *out,
                    void (*done)(int ok, const char *why, void *data), void *data);

#endif
