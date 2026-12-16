/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxvoice's engine: a text said with a voice clip, through llama-server's /tts (render.c) */
#ifndef SLYNXVOICE_RENDER_H
#define SLYNXVOICE_RENDER_H
#include "slynx.h"

/* how the text goes to the model (a voice's "render:", voiceset.c): all at once (cut only where it
 * gets too long, Piece), in pieces (also where the volume turns: a whisper, a shout), or in pieces
 * that carry on from the one before (its reference: the clip and the piece before, as it came) */
enum { RENDER_WHOLE, RENDER_PIECES, RENDER_CARRY };

typedef struct {
    char clip[1300];                /* the voice: a WAV (or anything ffmpeg reads) */
    char words[1200];               /* what's said in it, "" not known */
    int how;                        /* RENDER_* */
    long seed;                      /* < 0: a new one each time (render_seed says which) */
    /* the model's (sent only when set; S2 Pro's own: 0.8, 0.8, 30, 1.1 over 16) */
    double temp;                    /* < 0: its own */
    double top_p;                   /* <= 0: its own */
    int top_k;                      /* <= 0: its own */
    double repeat;                  /* <= 0: its own */
    int repeat_n;                   /* <= 0: its own */
    int max_frames;                 /* <= 0: 3000 (about 2 minutes a piece) */
    int fine_greedy;                /* S2 Pro: a frame's fine codes the likeliest (flat), not sampled */
    /* made here, for every engine */
    double speed;                   /* <= 0 or 1: as it came (0.5 to 2: slower, faster, the voice kept) */
    double loudness;                /* >= 0: as it came; else evened out to that many LUFS (-16: speech) */
    double gap;                     /* < 0: 0.15 s all at once, 0.25 s otherwise */
    int piece;                      /* <= 0: 600 characters a piece all at once */
    int denoise;                    /* 0 off, 1 light, 2 strong: noise taken out of the finished sound */
} RenderVoice;

/* what it's doing now ("Starting the voice server …", "2 of 5"), for a status line */
typedef void (*RenderStep)(const char *what, void *data);
/* the sound (a WAV, file), or why not (file NULL) */
typedef void (*RenderDone)(const char *file, const char *why, void *data);

/* text said with v into out (a WAV). [pause 2s] in it: that much silence (0.1 to 10 s); every
 * other [tag] goes to the model as it is. 0: it couldn't start (msg says why) */
int render_start(SxApp *app, const RenderVoice *v, const char *text, const char *out, RenderStep step,
                 RenderDone done, void *data, char *msg, int len);
void render_stop(void);                 /* done(NULL, "Stopped.") */
int render_busy(void);
long render_seed(void);                 /* the seed the last one used */
#endif
