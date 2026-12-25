/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Painting pictures in AIchatSX through the picture server configured in slynxsys → AI → Pictures. */
#ifndef AICHAT_PAINT_H
#define AICHAT_PAINT_H
#include "personas.h"

void paint_start(SxApp *app, void (*done)(const char *who, const char *file, const char *rel, const char *why));
void paint_stop(void);
int paint_order(char *text, char *what, size_t n);
int paint_ask(const ChatPersona *p, const char *what);
int paint_attach(const char *src, char *full, size_t fn, char *rel, size_t rn, char *err, size_t en);
void paint_fetch(const char *pc, const char *rel, const char *who);
#endif
