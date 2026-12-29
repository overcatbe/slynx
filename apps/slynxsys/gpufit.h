/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI servers by memory: the card they run on, what each server takes, whether more fits (gpufit.c) */
#ifndef SLYNXSYS_GPUFIT_H
#define SLYNXSYS_GPUFIT_H
#include "slynx.h"

/* this machine's memory for models: the card the servers were built for, a GPU in the processor (VRAM and GTT
 * together), else RAM */
typedef struct {
    long long total, used;          /* bytes */
    int own;                        /* 1: a card with its own memory; what runs on the processor takes nothing of it */
    char what[160];                 /* "NVIDIA GeForce RTX 5060, 8 GB" */
} GpuMem;
int gpu_mem(GpuMem *m);             /* 1 read; 0 a GPU whose memory can't be read (m->what says which) */

/* models on this machine (setting ai fit): Auto; always together; always one at a time */
enum { FIT_AUTO, FIT_TOGETHER, FIT_TURNS };
int fit_mode(void);
/* Auto here: 1 one at a time (up to 8 GB, or its memory can't be read), 0 together while the estimates fit;
 * what: the card & its memory, or why it can't be read */
int fit_auto_turns(char *what, size_t n);
/* the same line for a start line (the voice's audio part in RAM): asked often, so a card once read isn't asked again */
int fit_small_card(void);

/* what a server takes, estimated from its start line: its files, a chat model's context, buffers. 0: it runs on the
 * processor beside a card. As words apart: a start line's by \n (paths may have spaces) */
long long fit_need(const char *start_line);
int fit_room(long long need);       /* 1: this much fits in the memory, a reserve kept (need: all of them together) */
#endif
