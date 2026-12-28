/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxart's painter: one picture at a time, its steps counted, stopped when asked (job.c) */
#ifndef SLYNXART_JOB_H
#define SLYNXART_JOB_H
#include "paint.h"

/* what it's doing: "Starting … · 0:02", "3 of 8 · 0:05" */
typedef void (*JobSays)(const char *text);
/* the end, once: picture its file (its .txt beside it), or NULL and why ("" it was stopped);
 * misfit: a bit for each of ask's LoRAs that the model couldn't use */
typedef void (*JobDone)(const char *picture, const char *why, unsigned misfit);

/* dir: pictures/ is made in it; meta: the settings into the picture file too (paint_embed). 0: it can't begin, msg says why */
int job_start(SxApp *app, const PaintAsk *ask, const char *dir, int meta, JobSays says, JobDone done, char *msg, size_t n);
void job_stop(void);
int job_busy(void);
void job_leave(void);               /* the window closes: the server stops painting, nothing comes any more */

#endif
