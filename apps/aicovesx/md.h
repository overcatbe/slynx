/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Markdown in an answer's bubble: laid out for a width, then drawn (md.c) */
#ifndef AICOVESX_MD_H
#define AICOVESX_MD_H
#include "slynx.h"

typedef struct {
    int s, n;                       /* in shown */
    int x, line;
    unsigned char style;
} MdPiece;

typedef struct {
    int top, h, ascent;
    unsigned char kind;             /* MD_TEXT, MD_CODE (a code block's line), MD_RULE, MD_QUOTE */
    int indent;
    int s;                          /* in shown: where it begins */
    int mark, deep;                 /* a list's: its mark's bytes, the spaces it's indented by */
    unsigned char cont;             /* the line before goes on here (wrapped) */
} MdLine;

typedef struct {
    char *shown;                    /* the text without its marks */
    int shown_len, shown_cap;
    MdPiece *pc;
    int npc, pccap;
    MdLine *ln;
    int nln, lncap;
    int w, h;                       /* the widest line, all of it */
} MdLayout;

/* the fonts it draws with (opened when first needed, again when the theme changes) */
typedef struct {
    XftFont *italic, *bold_italic, *code;
    unsigned serial;
} MdFonts;

void md_layout(SxApp *a, MdFonts *f, const char *text, int len, int room, MdLayout *out);
void md_paint(SxCanvas *cv, SxApp *a, MdFonts *f, const MdLayout *l, int x, int y, int room, const XftColor *fg,
              int from, int to, const XftColor *marked);    /* from … to (bytes of shown): marked; to 0 none */
/* marking by the mouse: the place in shown at x, y (from where it's drawn); the words between two places
 * as they're seen: no marks, lines and paragraphs as they are, not where they wrap (malloc'd, NULL none) */
int md_at(SxApp *a, MdFonts *f, const MdLayout *l, int x, int y);
char *md_copy(const MdLayout *l, int from, int to);
void md_free(MdLayout *l);
char *md_plain(const char *text);     /* for speech: the words alone, one line (malloc'd) */
/* sound tags ("[laughing]", "[calm, slower]": letters, spaces, commas, - and ' between brackets, not
 * a link's words): the one at s[i], its length (0 none); the text without them, code as it is (malloc'd) */
int md_sound_tag(const char *s, size_t n, size_t i);
char *md_drop_tags(const char *text, size_t len);
/* what the voice says (md_plain), without [x], [1] and other brackets that aren't links, none in
 * code; tags: its sound tags stay (the persona uses them), else they go too (malloc'd) */
char *md_voice_text(const char *text, int tags);
void md_fonts_free(SxApp *a, MdFonts *f);

#endif
