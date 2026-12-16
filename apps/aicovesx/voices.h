/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A persona's voices: <persona>/voices/<name>/ (voices.c); pdir: the persona's folder */
#ifndef AICOVESX_VOICES_H
#define AICOVESX_VOICES_H
#include <stddef.h>

#define VOICE_MAX_SECONDS 30
#define VOICE_MIN_SECONDS 15         /* Fish Audio: 10 to 30 s; 15 for a voice worth sharing */

typedef struct {
    char name[96];                  /* its folder's name */
    char mood[200];                 /* mood: how it speaks, in brackets before the words */
    char source[200];               /* source: whose voice (own, made up, with whose yes): required */
    char words[600];                /* words: what's said in the clip (optional: a closer voice) */
    char from[96];                  /* from: the old voice profile it was brought over from, "" none */
    char rest[4096];                /* the lines it doesn't know: slynxvoice's settings, a [section] per model
                                     * (apps/voice/voiceset.c) …: kept as they are */
    double seconds;                 /* its clip's length, 0 no clip */
} Voice;

void voices_dir(const char *pdir, char *out, size_t n);   /* <persona>/voices */
/* slynxvoice's own voices (no persona's): ~/.local/share/slynx/voices; out is the folder to use as a
 * persona's (voices_dir of it is that folder), so everything here works on them too */
void voices_own_home(char *out, size_t n);
void voices_old_dir(char *out, size_t n);       /* ~/AIcoveSX/voices: the shared folder before (only to move from) */
int voices_load(const char *pdir, Voice *v, int max);             /* by name; how many */
int voice_get(const char *pdir, const char *name, Voice *v);      /* 1 there */
int voice_clip(const char *pdir, const char *name, char *out, size_t n);   /* its clip.wav; 1 there */
int voice_name_ok(const char *name);            /* a folder name: no / . at the start, not too long */
/* the first free name base_1, base_2 … among pdir's voices (base: a persona's name; a / in it a -) */
void voice_free_name(const char *pdir, const char *base, char *out, size_t n);
/* written: voice.txt, and clip (a WAV made by voice_convert) moved in when given; a new name renames
 * the folder (old: the name it had, "" a new voice). 1 done, else msg says why */
int voice_store(const char *pdir, const Voice *v, const char *old, const char *clip, char *msg, size_t mn);
int voice_remove(const char *pdir, const char *name);             /* into the trash */
void voice_txt_read(const char *path, Voice *v);        /* a voice.txt's lines into v (the rest kept) */
/* a voice's folder (vdir: clip.wav and voice.txt) copied into pdir's voices as <pname>_<n>, its whole
 * voice.txt with it; 1 done (its name in name), else msg says why (one that doesn't say whose it is
 * isn't taken) */
int voice_copy_in(const char *pdir, const char *pname, const char *vdir, char *name, size_t nn, char *msg,
                  size_t mn);
/* a persona's voice renamed (now) or gone (""): its persona.txt's voice: follows a rename */
void voice_persona_follows(const char *pdir, const char *was, const char *now);
/* the AIcoveSX that runs hears of it (its persona window and list follow): a voice of pdir was
 * renamed (was → now), added ("" → now) or is gone (was → ""); nothing when none runs */
void voices_tell_aicovesx(const char *pdir, const char *was, const char *now);
void voices_sock_path(char *out, size_t n);     /* where the AIcoveSX that runs listens */
int voice_txt_write(const char *path, const Voice *v);  /* 0 written */
double voice_wav_seconds(const char *path);     /* a WAV's length, 0 not one */
#endif
