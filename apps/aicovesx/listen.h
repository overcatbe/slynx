/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Talking instead of typing: hold to record, let go, the words come back (listen.c) */
#ifndef AICOVESX_LISTEN_H
#define AICOVESX_LISTEN_H
#include "slynx.h"

/* the words heard (text, error NULL), or why not (text NULL, error) */
typedef void (*ListenDone)(const char *text, const char *error, void *data);

/* pressed: recording starts (and the speech server, when it isn't running); 0: it can't (msg says) */
int listen_begin(SxApp *app, ListenDone done, void *data, char *msg, int len);
void listen_end(void);              /* let go: the recording goes to the server, done comes later */
/* a sound file's words (a voice's clip, its first 30 s): done comes later; 0: it can't (msg says) */
int listen_file(SxApp *app, const char *path, ListenDone done, void *data, char *msg, int len);
int listen_busy(void);              /* recording, or waiting for the words */

/* a recording: pw-record (else arecord), mono 16-bit WAV at rate into wav; ended(code) when it's
 * closed; its pid (0: it can't, msg says). rec_stop: closed properly (SIGINT, later SIGTERM, SIGKILL) */
pid_t rec_start(SxApp *app, const char *wav, int rate, SxRunDone ended, void *data, char *msg, int len);
void rec_stop(SxApp *app, pid_t rec);

#endif
