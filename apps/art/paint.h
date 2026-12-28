/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* How a picture is painted: model, shape, steps, LoRAs … as text and as sd-server's request; slynxart
 * and AIcoveSX use the same (paint.c) */
#ifndef SLYNXART_PAINT_H
#define SLYNXART_PAINT_H
#include "slynx.h"
#include "../slynxsys/tools.h"
#include <stdio.h>

#define PAINT_LORAS 6
enum { PAINT_FACES_OFF, PAINT_FACES_GENTLE, PAINT_FACES_NORMAL, PAINT_FACES_STRONG };
#define PAINT_SHAPES 4

typedef struct {
    char file[1300];                /* a name in <home>/loras, or a whole path */
    char trigger[200];
    double strength;                /* 1 as trained */
    int style;                      /* 0 a face (only when the persona is in the picture), 1 a style (always) */
} PaintLora;

typedef struct {
    char model[160];                /* a picture server: a tool's id, "@host", "" as in Defaults */
    char shape[24];                 /* PAINT_SHAPE */
    char steps[16], cfg[16];        /* "" the server's own */
    int facefix;                    /* faces painted again: PAINT_FACES_* (the DGL way only) */
    char style[600];                /* words after every prompt */
    char person[600];               /* what the persona in it looks like ("" none, or it isn't in it) */
    PaintLora lora[PAINT_LORAS];
    int n_loras;
    char desc[4000];                /* the prompt */
    long seed;                      /* <= 0: a new one each time */
    long seconds;                   /* a painted one: how long it took, 0 not known */
} PaintAsk;

extern const struct PaintShape { const char *name; int w, h; } PAINT_SHAPE[PAINT_SHAPES];
int paint_shape(const char *name);              /* its index, 0 (wide) for one it doesn't know */

void paint_init(PaintAsk *a);
double paint_number(const char *s);             /* "1.25" or "1,25", whatever the language */
/* "key: value" lines, without prompt and seed (a look's file is only these) */
void paint_write(FILE *f, const PaintAsk *a);
int paint_read_line(PaintAsk *a, const char *line);      /* 1: one of its lines */
/* a picture's own file, <picture>.txt: the lines, the seed, the seconds, where it was made, an empty line, the prompt */
int paint_note_write(const char *picture, const PaintAsk *a, const char *made_on);      /* 0 written */
int paint_note_read(const char *picture, PaintAsk *a);  /* 1: it's known how it was made */
/* the metadata, into the PNG itself, as other programs for AI pictures read it (a text chunk "parameters"):
 * the whole prompt, a line "Steps: 8, CFG scale: 1.0, Seed: 7, …". No path, no machine's name. 0 written */
int paint_embed(const char *picture, const PaintAsk *a, const Tool *t);
void paint_time(long seconds, char *out, size_t n);      /* "0:09", "1:02:03" */

/* a LoRA as the server gets it. The server only takes files in its LoRA folder (tools_loras_dir): one
 * that lies elsewhere, or a server on another machine, needs it put there first (paint_put_argv) */
typedef struct {
    char here[1400];                /* the file */
    char rel[700];                  /* its path in the server's LoRA folder */
    char there[1500];               /* where it has to be put, "" nowhere */
} PaintPut;
void paint_lora_path(const char *home, const PaintLora *l, char *out, size_t n);     /* its whole path */
void paint_put_argv(const Tool *t, const PaintPut *p, char *argv[8]);
void paint_puts_gone(void);         /* what was put into this machine's LoRA folder goes again */

/* the request, malloc'd; url its address; put its LoRAs (PAINT_LORAS), n_put how many. home: whose loras
 * folder names are in. A seed is chosen when there's none.
 * PAINT_PLAIN   the OpenAI way when nothing but prompt, shape and seed is asked for (any image server),
 *               else as PAINT_DIRECT
 * PAINT_DIRECT  sd-server's /sdapi: the picture is the answer
 * PAINT_JOB     sd-server's jobs: counted steps, and it can be stopped */
enum { PAINT_PLAIN, PAINT_DIRECT, PAINT_JOB };
char *paint_request(PaintAsk *a, const Tool *t, const char *addr, const char *home, int way, char *url, size_t un,
                    PaintPut *put, int *n_put);
/* the DGL way, for a server slynxsys built (Z-Image, Qwen-Image): its script from GET /sdcpp/v1/dgl/script?name=
 * PICTURES_DGL (json: that answer; NULL when it has none: paint the other way), and the job's request for
 * POST /sdcpp/v1/dgl/jobs with the picture's numbers filled in, malloc'd (NULL: err says why) */
char *paint_dgl_script(const char *json);
char *paint_dgl_request(PaintAsk *a, const Tool *t, const char *script, const char *addr, const char *home,
                        char *url, size_t un, PaintPut *put, int *n_put, char *err, size_t en);
/* an option in its start line ("--steps"), "" not there */
void paint_default(const Tool *t, const char *option, char *out, size_t n);

/* the picture in a server's answer (any of the ways) into dir/pictures, without the text inside it; rel: "pictures/<when>.png"; 0 done */
int paint_save(const char *json, const char *dir, char *rel, size_t n, char *err, size_t en);

#endif
