/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia's editor: the timeline (edit_model.c), what's known about the recordings, their
 * waveforms and pictures (edit_media.c), the finished picture and sound built by ffmpeg for the
 * preview, playing and the export (edit_render.c), the Edit tab (edit_ui.c).
 *
 * The timeline: rows (a video row per picture track, a sound row per sound track, by the tracks'
 * names: Screen, Camera, Screen sound, Microphone …), each with clips: a piece of one track of one
 * recording (in … out, in its own seconds) placed at a time on the timeline. A row can be switched
 * off; a sound row has its volume. Saved as plain text in the project folder (slynxmedia.edit);
 * the recordings themselves are never changed. */
#ifndef EDIT_H
#define EDIT_H

#include "media.h"

enum { ROW_VIDEO, ROW_AUDIO };
#define MAX_ROWS 16
#define MAX_CLIPS 512
#define MAX_KEYS 24
#define GAIN_MIN (-60.0)                /* dB: silent from here down */
#define GAIN_MAX 12.0

/* a point of a clip's line: its volume (sound: dB on top of the clip's gain) or how much of it
 * shows (picture: 0 … 1) at t seconds from the clip's start; straight lines between them */
typedef struct {
    double t, v;
} Key;

typedef struct {
    char file[256];                     /* in the project folder */
    int stream;                         /* the n-th track of its kind in the file (0:v:N, 0:a:N) */
    double in, out;                     /* in the recording's own seconds */
    double at;                          /* where it starts on the timeline */
    int sel;
    double drag0;                       /* where it was when a drag began (not saved) */
    /* its place in the picture, set by hand: its middle (0 … 1 of the canvas' width and height)
     * and its size (1: as big as fits the canvas; 2 twice that …); not placed: the middle and 1,
     * a camera row's in its corner */
    int placed;
    double px, py, scale;
    double gain;                        /* sound: dB (0 as recorded) */
    Key keys[MAX_KEYS];                 /* its line (none: flat, the gain / all of it) */
    int n_keys;
    double fade_in, fade_out;           /* seconds (0 none): from / to black or white (sound: silence) */
    int in_white, out_white;
    double blend;                       /* seconds: into the clip right after it, across the cut (0 none) */
} Clip;

typedef struct {
    int kind;                           /* ROW_* */
    char name[96];
    int on, vol;                        /* switched on; volume in % (sound rows) */
    int clean;                          /* sound rows: CLEAN_* */
    double floor;                       /* its noise floor (dB, measured when Noise is ticked); 0 not yet */
    Clip clips[MAX_CLIPS];
    int n;
} Row;

enum { CLEAN_HUM = 1, CLEAN_NOISE = 2, CLEAN_LEVEL = 4 };   /* a sound row cleaned of */
#define CLEAN_HUM_FILTER "highpass=f=75,highpass=f=75,bandreject=f=50:width_type=q:w=10," \
                         "bandreject=f=100:width_type=q:w=10,bandreject=f=150:width_type=q:w=10"
enum { FMT_AS_RECORDED, FMT_16_9, FMT_9_16, FMT_1_1, N_FMT };   /* the finished picture's shape */

typedef struct {
    Row rows[MAX_ROWS];
    int n_rows;
    int corner, cam_pct;                /* the camera row's place: CORNER_*, its width in % */
    int format;                         /* FMT_* */
} Timeline;

/* ---- edit_model.c ---- */
extern Timeline TL;
void tl_clear(void);
double tl_end(void);                    /* where the last clip ends (rows switched off too) */
double tl_clip_len(const Clip *c);
/* a clip's line at t (from its start): sound the dB in all (its gain and the line), a picture how
 * much shows (0 … 1) */
double tl_clip_level(int kind, const Clip *c, double t);
double tl_key_line(const Clip *c, double t);    /* the points alone (0 without any) */
int tl_gain_selected(double db);        /* the chosen sound clips louder or quieter; how many */
int tl_touches_next(const Row *w, int i);       /* clip i ends where the next one starts */
/* the chosen clips: a fade in / out of so long (0: none; white or black); a blend into the next */
int tl_fade_selected(int out, double len, int white);
int tl_blend_selected(double len);
Row *tl_row(int kind, const char *name);        /* found or made (video rows before sound rows) */
int tl_load(const char *path);          /* 1 read */
int tl_save(const char *path);
/* undo: a snapshot before each change */
void tl_snap(void);
int tl_undo(void);
int tl_redo(void);
void tl_undo_clear(void);
/* the changes (each takes its snapshot itself) */
int tl_split_all(double t);             /* every row's clip under t in two; how many */
int tl_split_row(int r, double t);
int tl_delete_selected(void);           /* the selected clips away, gaps stay */
void tl_select_none(void);
/* copy: the selected clips kept (until another project); paste: them at t, each on its row, over
 * what's there; the pasted ones selected */
int tl_copy(void);
int tl_copied(void);                    /* how many kept */
int tl_paste(double t);
int tl_selected(void);                  /* how many */
/* moving: the selected clips by dt (none before 0, none onto another clip in its row) */
int tl_move_selected(double dt);
/* … by d rows (each onto a row of its kind, none onto another clip): 1 moved */
int tl_move_selected_rows(int d);
void tl_move_row(int from, int to);
void tl_remove_row(int r);     /* a row to another place (the rows between move up / down) */
/* where a time snaps to (clip edges, the playhead), within tol seconds; else t */
double tl_snap_time(double t, double playhead, double tol, int skip_selected);
/* the picture: row r's clip c (its picture sw × sh) on a canvas cw × ch: x, y, w, h (it may reach
 * past the edges) */
void tl_place(int r, const Clip *c, int sw, int sh, double cw, double ch, double *x, double *y, double *w, double *h);
void tl_fix_place(int r, Clip *c, int sw, int sh, double cw, double ch);   /* where it's shown now, set by hand */
int tl_first_video(void);               /* the first picture row with clips (the canvas' size); -1 none */
const char *tl_format_name(int f);      /* "16:9 (YouTube)" */

/* ---- edit_media.c: what ffprobe says, waveforms, pictures (in the background) ---- */
typedef struct {
    int kind;                           /* ROW_* */
    int nth;                            /* its number among its kind */
    char title[96];
    int w, h;
    double dur;
} Track;
int media_is_file(const char *name);
double media_length(const char *path, int kind, int nth);    /* a track's seconds; 0 not known yet */    /* a video or sound file it takes (by its ending) */
/* the tracks of a recording: done(ok, tracks, n, camera tag "bottom-right 25%" or "", data) */
void media_probe(SxApp *app, const char *path, void (*done)(int ok, const Track *t, int n, const char *cam,
                                                             void *data), void *data);
/* a sound track's loudness, 100 values a second (0 … 255), worked out once in the background;
 * NULL while it isn't there yet (changed() is called when it comes) */
const unsigned char *media_peaks(SxApp *app, const char *path, int nth, int *n);
/* a picture track's small pictures, one every 2 s, 64 × 36 (0xAARRGGBB each, row after row) */
const uint32_t *media_thumbs(SxApp *app, const char *path, int nth, int *n);
#define THUMB_W 64
#define THUMB_H 36
#define THUMB_EVERY 2.0
void media_on_changed(void (*fn)(void *data), void *data);
void media_forget(void);                /* another project: everything worked out goes */
int media_size(const char *path, int nth, int *w, int *h);   /* a picture track's size, once probed; 1 known */

/* ---- edit_render.c: the finished picture and sound, by ffmpeg ---- */
/* the canvas' size: the format's, or the first picture row's first clip's; 0 no picture */
int render_canvas(const char *dir, int *w, int *h);
/* one picture at t, fitted into w × h: frame(px, w, h, data) */
void render_still(SxApp *app, const char *dir, double t, int w, int h,
                  void (*frame)(const uint32_t *px, int w, int h, void *data), void *data);
/* playing from t: the pictures (w × h, 30 a second) to frame(), the sound to the speakers; at(t)
 * as it goes; ended() at the end or when stopped */
int render_play(SxApp *app, const char *dir, double t, int w, int h,
                void (*frame)(const uint32_t *px, int w, int h, void *data), void (*ended)(void *data), void *data);
void render_stop(void);
/* one sound row alone, from t (the cleaning's Listen); ended as render_play's */
int render_play_solo(SxApp *app, const char *dir, double t, int row, void (*ended)(void *data), void *data);
double render_blend_half(const char *dir, const Row *w, int i);  /* half a blend's length, as it'll be */
int render_playing(void);
double render_position(void);           /* the time shown last while playing */
/* the export's formats: a video, or the sound only (the mix) */
enum { EX_MP4, EX_MP4_MP3, EX_MKV, EX_WEBM, EX_MP3, EX_OPUS, EX_FLAC, EX_WAV, N_EX };
typedef struct {
    int fmt;                            /* EX_* */
    int height;                         /* the picture's shorter side at most (1080, 720); 0: the canvas' */
    int loud;                           /* the sound evened out to -14 LUFS */
} ExportOpts;
const char *export_name(int fmt);       /* "MP4 (H.264 + Opus)" */
const char *export_ext(int fmt);        /* "mp4" */
const char *export_key(int fmt);        /* for the settings: "mp4" */
int export_is_video(int fmt);
int export_works(int fmt);              /* this ffmpeg can (AV1, MP3, Opus …) */
/* the whole timeline into out as o says: progress(0 … 1), done(ok, why) */
int render_export(SxApp *app, const char *dir, const char *out, const ExportOpts *o,
                  void (*progress)(double part, void *data), void (*done)(int ok, const char *why, void *data),
                  void *data);
void render_export_stop(void);
int render_exporting(void);

/* ---- edit_ui.c: the Edit tab ---- */
void edit_init(SxApp *app, SxWindow *win);
void edit_show(int on);                 /* the tab chosen or left */
void edit_layout(int x, int y, int w, int h);
int edit_key(KeySym ks, unsigned state);        /* 1 used */
void edit_project(const char *dir);     /* the project (a folder; "" none yet) the Edit tab works on */
void edit_say(const char *t);           /* main.c's status line */
void main_import(void);                 /* main.c: a file from disk into the project */
void edit_pick(const char *name);       /* that file chosen in the list */
/* the menu's commands: undo, redo, razor, cut, cut-row, copy, paste, delete, louder, quieter, clean, fi:b:1 (fade in black 1 s; fo: out, w white, n none), bl:1 (blend), normal, razor-on, new-video, new-sound, remove-row, zoom-in, zoom-out, fit,
 * export, play (only while the Edit tab is shown) */
void edit_command(const char *what);
int edit_razor_on(void);
void edit_moved(const char *dir);       /* the open project's folder renamed */

#endif
