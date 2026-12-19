/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Looks: how pictures are painted, saved by name, yours or a persona's (look.c) */
#ifndef SLYNXART_LOOK_H
#define SLYNXART_LOOK_H
#include "paint.h"
#include "../aicovesx/persona.h"

#define LOOK_NAME PERSONA_FILE_NAME
#define LOOKS_MAX 64

/* home: a persona's folder, or your own (looks_own_home): looks in <home>/looks, their LoRAs in <home>/loras */
void looks_own_home(char *out, size_t n);       /* ~/.local/share/slynx */
int looks_names(const char *home, char (*names)[LOOK_NAME], int max);  /* sorted; how many */
int look_read(const char *home, const char *name, PaintAsk *a);        /* 1 there */
int look_write(const char *home, const char *name, const PaintAsk *a); /* 0 done; its LoRAs are there already */
void look_free_name(const char *home, const char *base, char *out, size_t n);    /* base_1, base_2 … */
int look_rename(const char *home, const char *from, const char *to);   /* never over another; 0 done */
int look_trash(const char *home, const char *name);                    /* 0 done */
/* LoRAs of yours that no look of yours uses any more, nor the window (open): into the trash */
void looks_own_sweep(const PaintAsk *open);
/* the look a persona paints with (look: in its persona.txt); 1 it has one */
int look_of_persona(const char *pdir, PaintAsk *a);
/* what it looks like in words (looks-like: in its persona.txt): read; written when it's another one */
void persona_looks_like(const char *pdir, char *out, size_t n);
void persona_set_looks_like(const char *pdir, const char *text);
/* a persona's look renamed (now) or gone (""): its persona.txt follows, and the AIcoveSX that runs hears of it */
void look_persona_follows(const char *pdir, const char *was, const char *now);

/* a program (for sx_run_async) that brings a's LoRAs into <home>/loras; a then has their names there.
 * argv[4] NULL: they are there already. look_bring_free it. NULL: a name is too long */
char **look_bring_argv(const char *home, PaintAsk *a);
void look_bring_free(char **argv);

#endif
