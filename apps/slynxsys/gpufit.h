/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* AI servers by memory: what this machine holds, what each server takes, whether more fits (gpufit.c) */
#ifndef SLYNXSYS_GPUFIT_H
#define SLYNXSYS_GPUFIT_H
#include "slynx.h"

/* this machine's memory for models: a GPU's (an APU's shared pool: VRAM and GTT together), else RAM */
typedef struct {
    long long total, used;          /* bytes */
    char what[160];                 /* "AMD Radeon, shared memory 44 GB" */
} GpuMem;
int gpu_mem(GpuMem *m);             /* 1 read; 0 a GPU whose memory can't be read (m->what says which) */

/* models on this machine (setting ai fit): together when they fit, else the ones not needed now step
 * aside (helpers first, the chat model last); always together; always one at a time */
enum { FIT_AUTO, FIT_TOGETHER, FIT_TURNS };
int fit_recommended(char *why, size_t n);   /* for this machine: FIT_AUTO when its memory can be read */
int fit_mode(void);                 /* the setting, else the recommendation */

/* what a server takes (key: a tool's id, "model:<file>" a chat model): learned, else an estimate from
 * the files its start line names (+ 1.5 GB for its context and buffers) */
long long fit_need(const char *key, const char *start_line);
int fit_room(long long need);       /* 1: it fits beside what runs here now (a margin kept) */
/* measured: the memory in use before a start, and once it answers what it took (learned, once);
 * while it loads, need counts as taken (fit_room) */
void fit_before(const char *key, long long need);
void fit_settle(const char *key);
int fit_pending(const char *key);   /* a start measured, not settled yet */
/* what's been measured here: up to max keys ("model:<file>", a tool's id) and their bytes; how many */
int fit_learned_list(char (*keys)[300], long long *bytes, int max);
#endif
