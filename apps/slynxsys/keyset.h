/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A list of keys to set on a page (pages/keys.c): slynx-wm's on System → Keys, slynxedit's on its own page. One of
 * them at a time: each page's build, load, apply and focus go through these with its own list. */
#ifndef SYS_KEYSET_H
#define SYS_KEYSET_H

#include "sys.h"
#include "../wm/keys.h"

typedef struct {
    const char *prog;                   /* its file in ~/.config/slynx */
    int n;                              /* how many commands, KEYS_MOST at most */
    const SlynxKey *(*at)(int i);
    int (*parse)(const char *s, KeySym *ks, unsigned *mods);
    void (*format)(KeySym ks, unsigned mods, char *out, size_t n);
    int (*fixed)(KeySym ks, unsigned mods);     /* 1: never another's; 2: for typing; 0 free */
    int whole_desktop;                  /* a key taken here no program gets any more */
} KeySet;
#define KEYS_MOST 64

void keyset_build(SysForm *f, const KeySet *set);       /* a line per command, and "The usual keys" */
void keyset_load(SysForm *f, const KeySet *set);
int keyset_apply(SysForm *f, const KeySet *set, char *msg, int len);
void keyset_focus(SysForm *f, const KeySet *set);

#endif
