/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Answers read aloud by the voice server (voice.c) */
#ifndef AICOVESX_VOICE_H
#define AICOVESX_VOICE_H
#include "slynx.h"

int voice_available(void);                      /* a voice server among slynxsys's tools */
/* the next take's seed (voice_say, voice_say_as): a number that one, VOICE_SEED_NEW a new throw of
 * the dice (not the voice's), VOICE_SEED_VOICE the voice's own (none: a new throw; the default) */
enum { VOICE_SEED_VOICE = -1, VOICE_SEED_NEW = -2 };
void voice_next_seed(long seed);
/* the record of the take that ended last (JSON: voice, clip, model, how, seed, settings, each piece
 * as sent with its reference and their words, how it ended; malloc'd), NULL none (only played) */
char *voice_take_record(void);
/* the voices to choose from: the persona's own (pdir its folder); how many */
int voice_profiles(const char *pdir, char (*names)[96], int max);
/* the sound of this text in this voice if it was made before (out: its file); mood: the persona's
 * (wins over the voice's), NULL or "" none; tags: its sound tags go to the voice (else they're left out) */
int voice_said(const char *dir, const char *where, const char *voice, const char *mood, int tags, const char *text,
               char *out, size_t n);
/* the sound made (or the one made before, unless anew: a new take in its place): done(file, NULL) or
 * done(NULL, why); dir: the persona's; where: the chat's folder (its sounds in audio/) */
void voice_say(SxApp *app, const char *dir, const char *where, const char *voice, const char *mood, int tags, int anew,
               const char *text, void (*done)(const char *file, const char *why, void *data),
               void (*progress)(int at, int n, void *data), void *data);
/* voice_say plays it itself, in one go once all of it is made: done comes when it has been
 * heard (file: made and kept; NULL and why NULL: stopped); progress(at, n): part at of n is being
 * made. voice_say_cancel stops it (the making and the playing); busy: one is going */
void voice_say_cancel(void);
/* Voice text…: what the voice gets for an answer (its words with their cues; mood: the persona's or
 * its voice's), malloc'd; and a new take of it with other words and mood, kept as the answer's */
char *voice_spoken(const char *dir, const char *voice, const char *mood_of, int tags, const char *text, char *mood,
                   size_t mn);
void voice_say_as(SxApp *app, const char *dir, const char *where, const char *voice, const char *mood_of, int tags,
                  const char *text,
                  const char *spoken, const char *mood, void (*done)(const char *file, const char *why, void *data),
                  void (*progress)(int at, int n, void *data), void *data);
int voice_say_busy(void);
int voice_say_making(void);     /* its sound is still being made: the voice server needs its room */
/* called when a sound of voice_say is made and starts to play (data: voice_say's): it can be kept, the server is free */
void voice_on_made(void (*made)(const char *file, void *data));
/* Voices' "Speak": this clip, mood and words, through S2 Pro, nothing kept (one file in the cache);
 * rest: the voice's saved lines, its settings among them (NULL none) */
void voice_try(SxApp *app, const char *clip, const char *mood, const char *words, const char *rest, const char *text,
               void (*done)(const char *file, const char *why, void *data), void *data);
/* the voice cues for the model: the user's voice-cues.txt, else slynx's own (malloc'd) */
char *voice_cues(void);
const char *voice_cues_default(void);
void voice_cues_path(char *out, size_t n);       /* ~/.config/slynx/aicovesx/voice-cues.txt */
/* the voice a persona would speak with is S2 Pro (the only one that takes the cues): dir its folder
 * (its voice-server:), or want instead ("" Defaults) when not NULL */
int voice_s2_for(const char *dir, const char *want);
/* its voice's model takes sound tags at all ([laughing] in the sentence, or one at the start) */
int voice_tags_for(const char *dir, const char *want);
int voice_play(SxApp *app, const char *file, void (*end)(void *data), void *data);   /* 0: no player */
void voice_stop(void);
int voice_playing(void);

#endif
