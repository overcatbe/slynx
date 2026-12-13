/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* the on-screen keyboard's board: its keys (by their XKB names), what each shows in the layout in
 * use, where each sits, and its picture. slynxkbd sends the keys to X (XTest); slynxlock types
 * them into its password line itself. */
#ifndef SLYNX_OSK_BOARD_H
#define SLYNX_OSK_BOARD_H
#include "slynx.h"
#include <X11/XKBlib.h>

enum { KK_CHAR, KK_FIXED, KK_MOD, KK_HIDE };
enum { M_SHIFT, M_CTRL, M_ALT, M_ALTGR, M_SUPER, N_MODS };

typedef struct {
    const char *name;                   /* the XKB key name (evdev): what is pressed */
    int kind;                           /* KK_* */
    int mod;                            /* KK_MOD: which */
    double w;                           /* in key widths */
    const char *label;                  /* KK_FIXED / KK_MOD / KK_HIDE: shown as on a real keyboard; else X's */
} KeyDef;

/* the four rows both share: 15 widths each, a 105-key board's letters, with the ISO key (<>,
 * LSGT) by left Shift. A row ends with a key of width 0 */
extern const KeyDef OSK_ROW0[], OSK_ROW1[], OSK_ROW2[], OSK_ROW3[];
#define OSK_ROW_UNITS 15.0
#define OSK_MAX_KEYS 80

typedef struct {
    const KeyDef *d;
    KeyCode kc;                         /* 0: this keyboard has no such key (it isn't drawn) */
    int row;
    int x, y, w, h;                     /* in the board */
} OskKey;

typedef struct {
    SxApp *a;
    OskKey key[OSK_MAX_KEYS];
    int n, rows;
    int mods[N_MODS];                   /* 0 off, 1 for the next key, 2 locked */
    int down;                           /* the key held down (its index), -1 none */
    int group, caps;                    /* the layout in use, Caps Lock on */
    int (*usable)(const KeyDef *d);     /* a key the program has no use for: not drawn, not hit (NULL: all) */
} OskBoard;

void osk_init(OskBoard *b, SxApp *a, const KeyDef *const *rows, int n_rows, int (*usable)(const KeyDef *d));
void osk_keys_find(OskBoard *b);        /* X's keycodes for the names (again after a new layout) */
void osk_state_read(OskBoard *b);       /* X's layout in use and Caps Lock */
int osk_row_px(const char *size);       /* a row's height (unscaled) for slynxsys's size: small, medium, large */
int osk_height(const OskBoard *b, int row);   /* the board's height (unscaled) with rows that tall */
KeySym osk_keysym(const OskBoard *b, const OskKey *k);  /* what a KK_CHAR key types now (NoSymbol: nothing) */
void osk_label(const OskBoard *b, const OskKey *k, char *out, size_t n);
void osk_layout(OskBoard *b, int w, int h);
int osk_key_at(const OskBoard *b, int x, int y);       /* -1: none */
void osk_paint(const OskBoard *b, SxCanvas *c, int x, int y, int w, int h);
#endif
