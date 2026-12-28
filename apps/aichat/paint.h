/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Painting pictures in AIchatSX through the picture server chosen in slynxsys → AI → Defaults. */
#ifndef AICHAT_PAINT_H
#define AICHAT_PAINT_H
#include "personas.h"

/* done: a picture (file), or why there is none yet or at all (file NULL) */
void paint_start(SxApp *app, void (*done)(int room, const char *who, const char *file, const char *rel, const char *why, int ordered));
/* talks: is a persona answering now (all 0), or also asked and still to answer (1)? */
void paint_after(int (*talks)(int all));
int paint_has_room(void);       /* 1: the picture server here has the memory, no chat model runs: personas wait */
void paint_stop(void);
/* "picture: …" at the start of a line, out of text into what. called: also after "@name", which goes with it */
int paint_order(char *text, char *what, size_t n, int called);
int paint_ask(const ChatPersona *p, int room, const char *what, int ordered);    /* ordered: by the user, not by an agent */
int paint_takes(const char *path);
int paint_attach(const char *src, char *full, size_t fn, char *rel, size_t rn, char *err, size_t en);
void paint_fetch(const char *pc, const char *rel, const char *who, int room);
/* before paint_start: pictures of the --code window with this key in a folder of its own */
void paint_code(int key);
#endif
