/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A voice's settings, one set per model: voice.txt's [model] sections (voiceset.c). slynxvoice
 * sets and saves them, AIcoveSX speaks with them: both ask the voice server the same way. */
#ifndef SLYNXVOICE_VOICESET_H
#define SLYNXVOICE_VOICESET_H
#include "render.h"
#include "../slynxsys/tools.h"

/* the model a voice server runs, by its entry (its id, the model file in its start line):
 * "s2-pro", "qwen3-tts" …; "" not known */
void voiceset_model(const Tool *t, char *out, size_t n);
const char *voiceset_model_name(const char *model);     /* "S2 Pro", or the model as it is */
int voiceset_takes_knobs(const char *model);    /* its own knobs (temperature …) go to the server */
/* how a model takes tags ([laughing] …): in the sentence where they apply (S2 Pro), or not at all */
enum { VOICESET_TAGS_NONE, VOICESET_TAGS_INLINE };
int voiceset_tags(const char *model);
/* text as model takes it (malloc'd): inline as it is; none: every [tag] goes. [pause Ns] is the
 * caller's (silence, any model) */
char *voiceset_tag_text(const char *text, const char *model);

/* the loudness a voice is evened out to when it has none of its own (LUFS, speech); 0 or more in
 * its settings: as the model made it */
#define VOICESET_LOUDNESS -16.0
/* the volume a tag asks for: -1 quieter ([whisper], [low voice], [volume down] …), 1 louder ([loud],
 * [shouting] …), 0 another tag (the voice back to normal) */
int voiceset_tag_volume(const char *tag, size_t len);
/* a sentence's volume: [s, e) with *state the one in force before it (a tag colours what follows,
 * up to the next): the sentence's, *state after it */
int voiceset_sentence_volume(const char *s, const char *e, int *state);
/* the loudness a piece of that volume is evened out to: base, 8 less for quieter, 4 more for louder */
double voiceset_piece_loudness(double base, int volume);

/* whether [s, s + n) has anything to say: a letter or digit outside [tags] (only tags: nothing for
 * the voice, it'd make something up) */
int voiceset_has_words(const char *s, size_t n);
/* the ffmpeg filter that takes the noise out of a finished sound (denoise: light 1, strong 2), NULL
 * none: afftdn, following the noise as it goes */
const char *voiceset_denoise(int level);
/* a sound file's length in seconds (ffprobe), 0 not known */
double voiceset_seconds(const char *path);

int voiceset_is_setting(const char *line);      /* "temperature: …", "seed: …" … */
/* model's settings in a voice.txt's other lines (rest): its [model] section; for s2-pro, without one,
 * the settings before any section (voices saved before sections) */
void voiceset_get(const char *rest, const char *model, char *out, size_t n);
/* rest with model's section set to lines ("" none); the other sections and lines kept, old settings
 * before any section moved into [s2-pro] */
void voiceset_put(const char *rest, const char *model, const char *lines, char *out, size_t n);
void voiceset_value(const char *lines, const char *key, char *out, size_t n);   /* "" not set */
/* the settings into v (its clip and words untouched; what isn't set: the model's own) */
void voiceset_apply(const char *lines, RenderVoice *v);

/* the settings as /tts form fields (curl "--form-string" pairs) onto argv at *a (room for 16 more);
 * their text lives in f */
typedef struct {
    char b[8][48];
} VoicesetForm;
void voiceset_form(const RenderVoice *v, const char *model, long seed, char **argv, int *a, VoicesetForm *f);
#endif
