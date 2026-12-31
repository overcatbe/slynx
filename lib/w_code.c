/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A code editor: the text of a file, in a monospace font, with line numbers, a cursor and a
 * selection, the usual keys, undo, the clipboard, and colours for the language (slynxedit).
 *
 *   the text      an array of lines (UTF-8, without their "\n"); the cursor and the selection's other
 *                 end are (line, byte), always at the start of a character
 *   columns       a tab goes to the next multiple of the tab width; the cursor keeps the column it
 *                 wants when going up and down through shorter lines
 *   keys          arrows, Home (the first non-blank, then the very start) / End, PgUp / PgDn,
 *                 Ctrl+Home / End, Ctrl+Left / Right by word, Shift with any of them selects;
 *                 Backspace, Delete, Enter keeps the indentation, Tab / Shift+Tab indent or unindent
 *                 (a whole selection too), Ctrl+A, Ctrl+C / X / V, Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z
 *   mouse         a click places the cursor (with Shift: selects up to it), dragging selects, a double
 *                 click a word, a triple click the line; the wheel scrolls; a longer text than shown has
 *                 a bar on the right: its thumb dragged scrolls, a click beside it jumps there
 *   lines         commented in or out (the language's own marks), doubled, joined, their letters big or small: the
 *                 program calls these (sx_code_toggle_comment …). Ctrl+/ and Ctrl+D do two of them here,
 *                 unless the program has keys of its own for them (sx_code_commands);
 *                 Alt+↑ / Alt+↓ move them; Enter after { ( [ (or : in Python) goes one step in, a } typed
 *                 on an empty line goes one step out; the bracket matching the one at the cursor is marked
 *   undo          every change is an insert or a delete; typing in a row is one step
 *   colours       a small tokenizer per language (by the file's name): keywords, types, strings,
 *                 comments (also over several lines), numbers, the preprocessor, tags; the colours
 *                 come from the theme (keywords the accent, strings "ok", comments the quiet colour …)
 *   suggestions   sx_code_suggest, as slynxterm's: typing at a line's end (only spaces after the
 *                 cursor), from two letters on, the rest of a word quiet after the cursor: the nearest
 *                 in the text (above first), then the program's (slynxedit: the other open files),
 *                 then the language's own words. → takes it (or Tab: sx_code_suggest_keys);
 *                 anything else and it's gone
 *
 *   folding       sx_code_folding: a triangle beside the number of a line that opens a block; a click closes
 *                 the block: its lines are there as always, they take no rows (line_rows: 0). What changes the
 *                 lines in a closed block, or puts the cursor in it, opens it first; a selection with closed
 *                 lines in it: the first Delete (or typing, cut, paste) only opens them, so nothing goes unseen
 *
 * It tells (on_change) after every change. */
#define _GNU_SOURCE
#include "slynx.h"
#include "indent.h"
#include <ctype.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/time.h>
#include <langinfo.h>
#include <locale.h>
#include <wchar.h>
#include <wctype.h>
#include <X11/keysym.h>

enum { T_TEXT, T_KEYWORD, T_TYPE, T_STRING, T_COMMENT, T_NUMBER, T_PREPROC, T_TAG };
enum { L_NONE, L_C, L_SHELL, L_PYTHON, L_PHP, L_JS, L_CSS, L_HTML, L_LUA, L_MARKDOWN, L_JSON, L_CONF, L_DIFF,
       L_PERL, L_YAML, L_SQL, L_RUST, L_GO, L_BBCODE, L_LINES };

/* the colours to choose by hand (slynxedit: a right click on a file's tab), in the order above;
 * L_LINES is slynxsys' own (settings files) and not offered */
static const char *const LANG_NAMES[] = { N_("Plain text"), "C", "Shell", "Python", "PHP", "JavaScript", "CSS", "HTML",
                                          "Lua", "Markdown", "JSON", N_("Settings (conf, ini)"), "Diff", "Perl", "YAML",
                                          "SQL", "Rust", "Go", N_("BBCode (forums)") };

typedef struct {
    int insert;                     /* 1 inserted, 0 deleted */
    int line, col;                  /* where */
    char *text;
    int group;                      /* steps with the same number are undone together */
} Op;

typedef struct {
    SxWidget base;
    char **line;
    int *len, *cap, n, max;
    int cl, cc;                     /* the cursor: line, byte */
    int al, ac;                     /* the selection's other end (= the cursor: none) */
    int mid_l, mid_c;               /* where a middle click pastes (once the selection's text came) */
    int want;                       /* the column up / down keeps */
    int top, left;                  /* the first line shown; pixels scrolled sideways */
    XftFont *font;
    int cw, lh;                     /* a character's width, a line's height */
    int tab, spaces;                /* tab width; Tab inserts spaces */
    int lang;
    unsigned char *state;           /* per line: in a comment / string at its start (a cache) */
    int *fold;                      /* per line: a closed block begins here: how many lines after it are hidden; 0 */
    unsigned char *hid;             /* per line: hidden (worked out from fold: hide_again) */
    int n_fold;                     /* how many are closed; 0: fold and hid needn't be asked */
    int folding;                    /* sx_code_folding */
    int *blk, blk_n, blk_ok;        /* per line: the lines a block that begins here would hide; worked out when painted */
    int state_ok;                   /* lines below this need it worked out again */
    Op *undo, *redo;
    int n_undo, cap_undo, n_redo, cap_redo, group, last_kind;
    int joined;                     /* the next insert belongs to the step before it */
    int modified;
    int saved_at;                   /* n_undo when it was saved (or read); -1: that state can't come back */
    int sb_drag, sb_grab;           /* the scroll bar's thumb held, where on it */
    struct timeval last_click;
    int clicks;
    int show_ws;                    /* spaces as ·, tabs as → (quiet) */
    int wrap;                       /* long lines go on in the next row (no sideways scrolling) */
    int top_row;                    /* wrapping: the view starts this many rows down into line top */
    unsigned fonts_seen;            /* the fonts_serial its font was opened at */
    int zoom;                       /* points more (or less) than the theme's font-mono */
    SxCodeMark *marks;              /* sx_code_marks: ranges shown otherwise, moved with every edit */
    int readonly;                   /* sx_code_readonly: looked at, selected, copied; not changed */
    int n_marks, cap_marks, cur_mark;
    SxCallback on_scroll;           /* sx_code_on_scroll: the view moved by a hand (wheel, bar, keys, mouse) */
    void *scroll_data;
    int no_numbers, no_indent;      /* sx_code_numbers, sx_code_autoindent: off */
    int no_commands;                /* sx_code_commands */
    int guides;                     /* sx_code_guides */
    int block_on;                   /* sx_code_block: */
    SxCodeBlock block;
    SxCallback on_pick;             /* sx_code_on_pick */
    int (*on_menu)(SxWidget *w, SxMenu *m, int line, void *data);   /* sx_code_on_menu */
    void *menu_data;
    void *pick_data;
    unsigned placed;                /* sx_code_placed */
    int picking;                    /* the mouse is at it, */
    int pick_a, pick_b;             /* from this column to this one (-1: the selection's own) */
    int put_on, put_l, put_at, put_c;   /* a rectangle was drawn, or a block pasted: Ctrl+V puts a
                                     * block at line put_l, column put_c, until the cursor moves (a short line ends before
                                     * that column: the cursor is at byte put_at) */
    int take_keys;                  /* SX_TAKE_…: the keys that take a suggestion; 0: → */
    int suggest;                    /* sx_code_suggest: the rest of a word, quiet after the cursor */
    char sug[128];                  /* that rest ("" none), for the cursor at sug_l, sug_c */
    int sug_l, sug_c;
    int off_l;                      /* off_of: line off_l begins at byte off_at */
    size_t off_at;
    SxCodeWords sug_more;           /* the program's words (slynxedit: the other files) */
    void *sug_data;
} Code;

#define MK_BASE 200                 /* a byte's kind from MK_BASE on: a mark's (kind | 8: the current one) */

/* a place (line, byte) as a byte in the whole text */
static size_t off_of(Code *c, int l, int col)
{
    int at = c->off_l;                  /* from the line asked for last: with a change in each of 50000 lines one step each */
    size_t o = c->off_at;
    if (l > c->n)
        l = c->n;
    if (at > c->n || l < at / 2)
        at = 0, o = 0;
    for (; at < l; at++)
        o += (size_t) c->len[at] + 1;
    for (; at > l; at--)
        o -= (size_t) c->len[at - 1] + 1;
    c->off_l = at, c->off_at = o;
    return o + (size_t) col;
}

/* line l is another one now, or a new one: where those below it begin has to be counted again */
static void off_new(Code *c, int l)
{
    if (c->off_l > l)
        c->off_l = 0, c->off_at = 0;
}

/* ---- the lines ---- */
static void reserve(Code *c, int lines)
{
    if (lines <= c->max)
        return;
    int m = c->max ? c->max : 64;
    while (m < lines)
        m *= 2;
    c->line = realloc(c->line, sizeof *c->line * (size_t) m);
    c->len = realloc(c->len, sizeof *c->len * (size_t) m);
    c->cap = realloc(c->cap, sizeof *c->cap * (size_t) m);
    c->state = realloc(c->state, (size_t) m);
    c->fold = realloc(c->fold, sizeof *c->fold * (size_t) m);
    c->hid = realloc(c->hid, (size_t) m);
    memset(c->fold + c->max, 0, sizeof *c->fold * (size_t) (m - c->max));
    memset(c->hid + c->max, 0, (size_t) (m - c->max));
    c->max = m;
}

static void line_room(Code *c, int l, int need)
{
    if (need + 1 <= c->cap[l])
        return;
    int m = c->cap[l] ? c->cap[l] : 16;
    while (m < need + 1)
        m *= 2;
    c->line[l] = realloc(c->line[l], (size_t) m);
    c->cap[l] = m;
}

static void set_line(Code *c, int l, const char *s, int n)
{
    line_room(c, l, n);
    memcpy(c->line[l], s, (size_t) n);
    c->line[l][n] = 0;
    c->len[l] = n;
    off_new(c, l);
}

static void insert_lines(Code *c, int at, int count)
{
    reserve(c, c->n + count);
    memmove(&c->line[at + count], &c->line[at], sizeof *c->line * (size_t) (c->n - at));
    memmove(&c->len[at + count], &c->len[at], sizeof *c->len * (size_t) (c->n - at));
    memmove(&c->cap[at + count], &c->cap[at], sizeof *c->cap * (size_t) (c->n - at));
    memmove(&c->fold[at + count], &c->fold[at], sizeof *c->fold * (size_t) (c->n - at));
    memset(&c->fold[at], 0, sizeof *c->fold * (size_t) count);
    for (int i = 0; i < count; i++) {
        c->line[at + i] = NULL;
        c->cap[at + i] = 0;
        c->len[at + i] = 0;
        line_room(c, at + i, 0);
        c->line[at + i][0] = 0;
    }
    c->n += count;
    off_new(c, at);
}

static void remove_lines(Code *c, int at, int count)
{
    for (int i = 0; i < count; i++)
        free(c->line[at + i]);
    memmove(&c->line[at], &c->line[at + count], sizeof *c->line * (size_t) (c->n - at - count));
    memmove(&c->len[at], &c->len[at + count], sizeof *c->len * (size_t) (c->n - at - count));
    memmove(&c->cap[at], &c->cap[at + count], sizeof *c->cap * (size_t) (c->n - at - count));
    memmove(&c->fold[at], &c->fold[at + count], sizeof *c->fold * (size_t) (c->n - at - count));
    memset(&c->fold[c->n - count], 0, sizeof *c->fold * (size_t) count);
    c->n -= count;
    off_new(c, at);
}

/* ---- closed blocks ---- */
static int hidden(const Code *c, int l)
{
    return c->n_fold && l >= 0 && l < c->n && c->hid[l];
}

static void hide_again(Code *c)         /* hid and n_fold from fold */
{
    int end = -1;
    c->n_fold = 0;
    for (int l = 0; l < c->n; l++) {
        c->hid[l] = l <= end;
        if (c->fold[l] <= 0)
            continue;
        if (l + c->fold[l] >= c->n)
            c->fold[l] = c->n - 1 - l;
        c->n_fold += c->fold[l] > 0;
        if (l + c->fold[l] > end)
            end = l + c->fold[l];
    }
    while (c->n_fold && c->top > 0 && c->top < c->n && c->hid[c->top])
        c->top--, c->top_row = 0;
}

static int shown_at(const Code *c, int l)       /* line l, or the line whose closed block it is in */
{
    while (l > 0 && hidden(c, l))
        l--;
    return l;
}

static int shown_up(const Code *c, int l)       /* the line shown above, below line l; -1: none */
{
    return l > 0 ? shown_at(c, l - 1) : -1;
}

static int shown_down(const Code *c, int l)
{
    do
        l++;
    while (l < c->n && hidden(c, l));
    return l < c->n ? l : -1;
}

/* the closed blocks with one of the lines a … b hidden in them open; 1: there were some */
static int unfold(Code *c, int a, int b)
{
    int any = 0;
    if (!c->n_fold)
        return 0;
    for (int h = 0; h < b && h < c->n; h++)
        if (c->fold[h] && h + c->fold[h] >= a)
            c->fold[h] = 0, any = 1;
    if (any) {
        hide_again(c);
        sx_widget_redraw(&c->base);
    }
    return any;
}

/* before lines a … b become other lines: no closed block may lose its first line or a part of itself */
static void unfold_for(Code *c, int a, int b)
{
    if (!c->n_fold)
        return;
    unfold(c, a, b);
    int any = 0;
    for (int h = a; h <= b && h < c->n; h++)
        if (c->fold[h])
            c->fold[h] = 0, any = 1;
    if (any)
        hide_again(c);
}

/* the two primitives every change is made of; both return where the cursor goes */
static void raw_insert(Code *c, int l, int col, const char *s, int *el, int *ec)
{
    int more = strchr(s, '\n') != NULL;
    if (more)
        unfold_for(c, l, l);
    c->blk_ok = 0;
    if (c->n_marks) {                   /* the marks after it move on; typed at a mark's edge stays outside */
        size_t pos = off_of(c, l, col), k = strlen(s);
        for (int i = 0; i < c->n_marks; i++) {
            SxCodeMark *m = &c->marks[i];
            if (pos <= m->from)
                m->from += k;
            if (pos < m->to)
                m->to += k;
        }
    }
    /* the line's rest is put after the inserted text */
    int restn = c->len[l] - col;
    char *rest = malloc((size_t) restn + 1);
    memcpy(rest, c->line[l] + col, (size_t) restn);
    c->len[l] = col;
    off_new(c, l);
    c->line[l][col] = 0;
    int cur = l;
    const char *p = s;
    for (;;) {
        const char *nl = strchr(p, '\n');
        int k = nl ? (int) (nl - p) : (int) strlen(p);
        line_room(c, cur, c->len[cur] + k);
        memcpy(c->line[cur] + c->len[cur], p, (size_t) k);
        c->len[cur] += k;
        off_new(c, cur);
        c->line[cur][c->len[cur]] = 0;
        if (!nl)
            break;
        insert_lines(c, cur + 1, 1);
        cur++;
        p = nl + 1;
    }
    *el = cur;
    *ec = c->len[cur];
    line_room(c, cur, c->len[cur] + restn);
    memcpy(c->line[cur] + c->len[cur], rest, (size_t) restn);
    c->len[cur] += restn;
    off_new(c, cur);
    c->line[cur][c->len[cur]] = 0;
    free(rest);
    if (l < c->state_ok)
        c->state_ok = l;
    if (more && c->n_fold)
        hide_again(c);
}

/* the text between two places (l1,c1) before (l2,c2), malloc'd */
static char *range_text(Code *c, int l1, int c1, int l2, int c2)
{
    size_t n = 0;
    for (int l = l1; l <= l2; l++)
        n += (size_t) c->len[l] + 1;
    char *out = malloc(n + 1), *o = out;
    for (int l = l1; l <= l2; l++) {
        int from = l == l1 ? c1 : 0, to = l == l2 ? c2 : c->len[l];
        memcpy(o, c->line[l] + from, (size_t) (to - from));
        o += to - from;
        if (l < l2)
            *o++ = '\n';
    }
    *o = 0;
    return out;
}

static void raw_delete(Code *c, int l1, int c1, int l2, int c2)
{
    if (l2 > l1)
        unfold_for(c, l1, l2);
    c->blk_ok = 0;
    if (c->n_marks) {                   /* the marks move back; one inside what goes shrinks */
        size_t a = off_of(c, l1, c1), b = off_of(c, l2, c2), d = b - a;
        for (int i = 0; i < c->n_marks; i++) {
            SxCodeMark *m = &c->marks[i];
            m->from = m->from <= a ? m->from : m->from >= b ? m->from - d : a;
            m->to = m->to <= a ? m->to : m->to >= b ? m->to - d : a;
        }
    }
    int tail = c->len[l2] - c2;
    line_room(c, l1, c1 + tail);
    memmove(c->line[l1] + c1, c->line[l2] + c2, (size_t) tail);
    c->len[l1] = c1 + tail;
    off_new(c, l1);
    c->line[l1][c->len[l1]] = 0;
    if (l2 > l1)
        remove_lines(c, l1 + 1, l2 - l1);
    if (l1 < c->state_ok)
        c->state_ok = l1;
    if (l2 > l1 && c->n_fold)
        hide_again(c);
}

/* ---- undo ---- */
static void push(Op **list, int *n, int *cap, Op op)
{
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 64;
        *list = realloc(*list, sizeof **list * (size_t) *cap);
    }
    (*list)[(*n)++] = op;
}

static void clear_redo(Code *c)
{
    if (c->saved_at > c->n_undo)        /* the saved state was in what's thrown away */
        c->saved_at = -1;
    for (int i = 0; i < c->n_redo; i++)
        free(c->redo[i].text);
    c->n_redo = 0;
}

static void changed(Code *c)
{
    c->modified = 1;
    c->put_on = 0;
    sx_widget_changed(&c->base);
    sx_widget_redraw(&c->base);
}

/* kind: 1 typing, 2 deleting by key, 0 anything else (never joined to the step before) */
static void do_insert(Code *c, int l, int col, const char *s, int kind)
{
    if (c->readonly)
        return;
    if (!*s)
        return;
    if (!c->joined && (!kind || kind != c->last_kind))
        c->group++;
    c->last_kind = kind;
    clear_redo(c);
    push(&c->undo, &c->n_undo, &c->cap_undo, (Op) { 1, l, col, strdup(s), c->group });
    raw_insert(c, l, col, s, &c->cl, &c->cc);
    c->al = c->cl, c->ac = c->cc;
    changed(c);
}

static void do_delete(Code *c, int l1, int c1, int l2, int c2, int kind)
{
    if (c->readonly)
        return;
    if (l1 == l2 && c1 == c2)
        return;
    if (!kind || kind != c->last_kind)
        c->group++;
    c->last_kind = kind;
    clear_redo(c);
    push(&c->undo, &c->n_undo, &c->cap_undo, (Op) { 0, l1, c1, range_text(c, l1, c1, l2, c2), c->group });
    raw_delete(c, l1, c1, l2, c2);
    c->cl = c->al = l1;
    c->cc = c->ac = c1;
    changed(c);
}

/* where a text inserted at (l, col) ends */
static void end_of(int l, int col, const char *s, int *el, int *ec)
{
    *el = l;
    *ec = col;
    for (const char *p = s; *p; p++)
        if (*p == '\n')
            (*el)++, *ec = 0;
        else
            (*ec)++;
}

static void undo_redo(Code *c, int redo)
{
    if (c->readonly)
        return;
    Op **from = redo ? &c->redo : &c->undo, **to = redo ? &c->undo : &c->redo;
    int *nf = redo ? &c->n_redo : &c->n_undo, *nt = redo ? &c->n_undo : &c->n_redo,
        *ct = redo ? &c->cap_undo : &c->cap_redo;
    if (!*nf)
        return;
    int g = (*from)[*nf - 1].group;
    while (*nf && (*from)[*nf - 1].group == g) {
        Op op = (*from)[--*nf];
        int insert = redo ? op.insert : !op.insert;
        int el, ec;
        if (insert) {
            raw_insert(c, op.line, op.col, op.text, &el, &ec);
            c->cl = el, c->cc = ec;
        } else {
            end_of(op.line, op.col, op.text, &el, &ec);
            raw_delete(c, op.line, op.col, el, ec);
            c->cl = op.line, c->cc = op.col;
        }
        push(to, nt, ct, op);
    }
    c->al = c->cl, c->ac = c->cc;
    c->last_kind = 0;
    changed(c);
}

/* ---- places ---- */
static int has_sel(Code *c)
{
    return c->al != c->cl || c->ac != c->cc;
}

static void sel_range(Code *c, int *l1, int *c1, int *l2, int *c2)
{
    if (c->al < c->cl || (c->al == c->cl && c->ac < c->cc))
        *l1 = c->al, *c1 = c->ac, *l2 = c->cl, *c2 = c->cc;
    else
        *l1 = c->cl, *c1 = c->cc, *l2 = c->al, *c2 = c->ac;
}

/* how many columns the character at s takes, as a terminal counts them (wcwidth): an emoji or a
 * Chinese one 2, everything else 1; its bytes in *nb. The cursor, clicks, the selection and the
 * drawing all count with it, so they agree (an emoji counted 1 but drawn 2 wide put the cursor a
 * letter off behind it) */
static int ch_cols(const char *s, int len, int *nb)
{
    unsigned char ch = (unsigned char) s[0];
    int n = 1;
    while (n < len && ((unsigned char) s[n] & 0xc0) == 0x80)
        n++;
    *nb = n;
    if (ch < 0x80 || n < 2)
        return 1;
    unsigned cp = n == 2 ? ch & 0x1f : n == 3 ? ch & 0x0f : ch & 0x07;
    for (int k = 1; k < n; k++)
        cp = cp << 6 | ((unsigned char) s[k] & 0x3f);
    return wcwidth((wchar_t) cp) == 2 ? 2 : 1;
}

static int column(Code *c, int l, int col)        /* a byte place → its column on the screen */
{
    int x = 0;
    for (int i = 0; i < col && i < c->len[l];) {
        unsigned char ch = (unsigned char) c->line[l][i];
        if (ch == '\t')
            x = (x / c->tab + 1) * c->tab, i++;
        else {
            int nb;
            x += ch_cols(c->line[l] + i, c->len[l] - i, &nb);
            i += nb;
        }
    }
    return x;
}

static int byte_at(Code *c, int l, int want)       /* a column → the byte place nearest to it */
{
    int x = 0, i = 0;
    while (i < c->len[l]) {
        unsigned char ch = (unsigned char) c->line[l][i];
        int nb = 1;
        int nx = ch == '\t' ? (x / c->tab + 1) * c->tab : x + ch_cols(c->line[l] + i, c->len[l] - i, &nb);
        if (nx > want)
            return want - x > nx - want ? i + nb : i;
        x = nx;
        i += nb;
    }
    return i;
}

/* a sign that belongs to the one before it (an accent of its own, U+0301): never parted from it */
static int joins(const char *s, int len)
{
    wchar_t ch;
    mbstate_t st = { 0 };
    size_t n = (unsigned char) *s < 0x80 ? 0 : mbrtowc(&ch, s, (size_t) len, &st);
    return n && n < (size_t) -2 && wcwidth(ch) == 0;
}

/* line l's part of the rectangle b, in bytes; 0: the line ends before it begins */
static int block_in(Code *c, const SxCodeBlock *b, int l, int *from, int *to)
{
    int x = 0, i = 0, nb;
    *from = -1;
    while (i < c->len[l]) {
        int with = i > 0 && joins(c->line[l] + i, c->len[l] - i);
        if (!with && b->c2 >= 0 && x >= b->c2 && x >= b->c1)
            break;
        if (*from < 0 && x >= b->c1 && !with)
            *from = i;
        if (c->line[l][i] == '\t') {
            x = (x / c->tab + 1) * c->tab, i++;
        } else {
            x += ch_cols(c->line[l] + i, c->len[l] - i, &nb);
            i += nb;
        }
    }
    *to = i;
    if (*from < 0)                      /* right at its end: something can go in, nothing is there */
        *from = i;
    return x >= b->c1;
}

static int prev_char(Code *c, int l, int i)
{
    if (i <= 0)
        return 0;
    i--;
    while (i > 0 && ((unsigned char) c->line[l][i] & 0xc0) == 0x80)
        i--;
    return i;
}

static int next_char(Code *c, int l, int i)
{
    if (i >= c->len[l])
        return c->len[l];
    i++;
    while (i < c->len[l] && ((unsigned char) c->line[l][i] & 0xc0) == 0x80)
        i++;
    return i;
}

static int word_ch(unsigned char ch)
{
    return isalnum(ch) || ch == '_' || ch >= 0x80;
}

static int rows(Code *c)
{
    return c->lh ? c->base.h / c->lh : 1;
}

static int gutter(Code *c)
{
    if (c->no_numbers)                  /* a margin, for the marks' bars */
        return c->folding ? 2 * c->cw : c->cw;
    int digits = 1;
    for (int n = c->n; n >= 10; n /= 10)
        digits++;
    if (digits < 3)
        digits = 3;
    return (digits + (c->folding ? 3 : 2)) * c->cw;
}

/* wrapping: how many columns a row has, how many rows a line takes */
static int sb_width(SxWidget *w);
static int wrap_cols(Code *c)
{
    int k = (c->base.w - gutter(c) - sb_width(&c->base) - c->cw) / (c->cw ? c->cw : 1);
    return k < 10 ? 10 : k;
}

/* where each row of a wrapped line starts (screen columns): after the last space that still fits,
 * else (one long word) where the row is full; how many rows */
#define MAX_ROWS 512
static int row_starts(Code *c, int l, int *st)
{
    int wc = wrap_cols(c), n = 1, col = 0, last_space = -1;
    st[0] = 0;
    for (int b = 0; b < c->len[l] && n < MAX_ROWS;) {
        unsigned char ch = (unsigned char) c->line[l][b];
        int nb = 1;
        int w = ch == '\t' ? (col / c->tab + 1) * c->tab - col : ch_cols(c->line[l] + b, c->len[l] - b, &nb);
        if (col + w - st[n - 1] > wc && col > st[n - 1]) {  /* doesn't fit: the row ends at the last space, or here */
            st[n] = last_space > st[n - 1] ? last_space : col;
            n++;
            last_space = -1;
            continue;                   /* this character again, in the new row */
        }
        col += w;
        if (ch == ' ' || ch == '\t')
            last_space = col;           /* a row may start after it */
        b += nb;
    }
    return n;
}

static int line_rows(Code *c, int l)
{
    if (hidden(c, l))
        return 0;
    if (!c->wrap)
        return 1;
    int st[MAX_ROWS];
    return row_starts(c, l, st);
}

/* wrapping and closed blocks: rows are counted, not lines: all of them, how far down the view starts, the view from there */
static int all_rows(Code *c)
{
    if (!c->wrap && !c->n_fold)
        return c->n;
    int s = 0;
    for (int l = 0; l < c->n; l++)
        s += line_rows(c, l);
    return s;
}

static int view_row(Code *c)
{
    if (!c->wrap && !c->n_fold)
        return c->top;
    int s = c->top_row;
    for (int l = 0; l < c->top && l < c->n; l++)
        s += line_rows(c, l);
    return s;
}

static void row_line(Code *c, int row, int *l, int *r)     /* which line's which row */
{
    int ln = 0;
    if (row < 0)
        row = 0;
    while (ln < c->n - 1 && row >= line_rows(c, ln))
        row -= line_rows(c, ln++);
    if (hidden(c, ln))                  /* the text ends in a closed block */
        ln = shown_at(c, ln), row = 1 << 30;
    int lr = line_rows(c, ln);
    *l = ln;
    *r = row < lr ? row : lr - 1;
}

static void view_to(Code *c, int row)
{
    if (!c->wrap && !c->n_fold) {
        c->top = row;
        c->top_row = 0;
        return;
    }
    row_line(c, row, &c->top, &c->top_row);
}

/* a screen column of line l: its row and its column in that row (st, n: row_starts) */
static void col_row(const int *st, int n, int col, int *row, int *x)
{
    int r = 0;
    while (r + 1 < n && col >= st[r + 1])
        r++;
    *row = r;
    *x = col - st[r];
}

static void follow(Code *c)                         /* the cursor in view */
{
    if (hidden(c, c->cl))               /* in a closed block: it opens */
        unfold(c, c->cl, c->cl);
    if (c->base.h < c->lh || c->lh <= 0)
        return;                         /* no room yet (not laid out): nothing to scroll; it used to scroll a line */
    if (c->wrap || c->n_fold) {         /* rows, not lines: the cursor's row in view */
        int r = rows(c), st[MAX_ROWS], nst = c->wrap ? row_starts(c, c->cl, st) : (st[0] = 0, 1), crow, cx;
        col_row(st, nst, column(c, c->cl, c->cc), &crow, &cx);
        if (c->cl < c->top || (c->cl == c->top && crow < c->top_row)) {
            c->top = c->cl;
            c->top_row = crow;
        }
        int used = crow + 1 - c->top_row;   /* rows from the view's top down to the cursor's */
        for (int l = c->top; l < c->cl; l++)
            used += line_rows(c, l);
        if (used > r)
            view_to(c, view_row(c) + used - r);
        if (c->wrap) {
            c->left = 0;
            return;
        }
    } else {
        int r = rows(c);
        if (c->cl < c->top)
            c->top = c->cl;
        if (c->cl >= c->top + r)
            c->top = c->cl - r + 1;
        if (c->top < 0)
            c->top = 0;
    }
    int x = column(c, c->cl, c->cc) * c->cw, room = c->base.w - gutter(c) - c->cw;
    if (x < c->left)
        c->left = x - 4 * c->cw < 0 ? 0 : x - 4 * c->cw;
    if (x > c->left + room)
        c->left = x - room + 4 * c->cw;
}

static void a_third_down(Code *c)       /* the cursor's line a third down the view (go to line, a hit) */
{
    if (!c->n_fold) {
        c->top = c->cl - rows(c) / 3 < 0 ? 0 : c->cl - rows(c) / 3;
        c->top_row = 0;
        return;
    }
    int row = 0;
    for (int l = 0; l < c->cl; l++)
        row += line_rows(c, l);
    view_to(c, row - rows(c) / 3 < 0 ? 0 : row - rows(c) / 3);
}

/* before the selection is deleted or typed over: closed lines in it open and stay for now; 1: there were some */
static int sel_opened(Code *c)
{
    int l1, c1, l2, c2;
    if (!c->n_fold || c->readonly || !has_sel(c))
        return 0;
    sel_range(c, &l1, &c1, &l2, &c2);
    for (int l = l1; l <= l2; l++)
        if (hidden(c, l))
            return unfold(c, l1, l2);
    return 0;
}

/* ---- the languages ---- */
typedef struct {
    const char *line_comment, *block_open, *block_close;
    const char *keywords, *types;       /* space-separated */
    int preproc_hash;                   /* # at a line's start: the preprocessor (C) */
    int triple;                         /* """ and ''' strings (Python) */
    int tags;                           /* <tags> (HTML) */
} Lang;

static const Lang LANGS[] = {
    [L_NONE] = { 0 },
    [L_C] = { "//", "/*", "*/",
              "if else for while do switch case default break continue return goto sizeof typedef struct union enum "
              "static extern const volatile inline register restrict NULL true false",
              "void char short int long float double signed unsigned bool size_t ssize_t uint8_t uint16_t uint32_t "
              "uint64_t int8_t int16_t int32_t int64_t FILE pid_t off_t time_t", 1, 0, 0 },
    [L_SHELL] = { "#", NULL, NULL,
                  "if then else elif fi for while until do done case esac in function return local export readonly "
                  "set unset shift exit break continue source eval exec echo print read test true false",
                  NULL, 0, 0, 0 },
    [L_PYTHON] = { "#", NULL, NULL,
                   "if elif else for while break continue return def class lambda import from as with try except "
                   "finally raise pass yield global nonlocal assert del in is not and or async await True False None",
                   "int str float bool list dict set tuple bytes object self", 0, 1, 0 },
    [L_PHP] = { "//", "/*", "*/",
                "if else elseif for foreach while do switch case default break continue return function class new "
                "public private protected static const echo print require require_once include include_once use "
                "namespace try catch finally throw as array isset empty unset null true false fn match",
                "int string float bool array object mixed void self", 0, 0, 1 },
    [L_JS] = { "//", "/*", "*/",
               "if else for while do switch case default break continue return function class new const let var "
               "this typeof instanceof in of try catch finally throw async await import export from null undefined "
               "true false",
               NULL, 0, 0, 0 },
    [L_CSS] = { NULL, "/*", "*/", "important media import font-face keyframes root", NULL, 0, 0, 0 },
    [L_HTML] = { NULL, "<!--", "-->", NULL, NULL, 0, 0, 1 },
    [L_LUA] = { "--", "--[[", "]]",
                "if then else elseif end for while repeat until do return function local break in and or not nil "
                "true false goto",
                NULL, 0, 0, 0 },
    [L_MARKDOWN] = { NULL, NULL, NULL, NULL, NULL, 0, 0, 0 },
    [L_JSON] = { NULL, NULL, NULL, "true false null", NULL, 0, 0, 0 },
    [L_CONF] = { "#", NULL, NULL, "yes no true false on off", NULL, 0, 0, 0 },
    [L_DIFF] = { 0 },
    [L_LINES] = { "#", NULL, NULL, NULL, NULL, 0, 0, 0 },
    [L_PERL] = { "#", NULL, NULL,
                 "if elsif else unless for foreach while until do last next redo return sub my our local use require "
                 "package print printf say die warn eq ne lt gt le ge and or not undef",
                 NULL, 0, 0, 0 },
    [L_YAML] = { "#", NULL, NULL, "true false yes no on off null", NULL, 0, 0, 0 },
    [L_SQL] = { "--", "/*", "*/",
                "select from where and or not insert into values update set delete create table drop alter index "
                "primary key foreign references join left right inner outer on group by order having limit offset "
                "distinct as is null like in between union all exists case when then else end begin commit rollback "
                "SELECT FROM WHERE AND OR NOT INSERT INTO VALUES UPDATE SET DELETE CREATE TABLE DROP ALTER INDEX PRIMARY "
                "KEY FOREIGN REFERENCES JOIN LEFT RIGHT INNER OUTER ON GROUP BY ORDER HAVING LIMIT OFFSET DISTINCT AS IS "
                "NULL LIKE IN BETWEEN UNION ALL EXISTS CASE WHEN THEN ELSE END BEGIN COMMIT ROLLBACK",
                "int integer text varchar char real float double boolean date timestamp blob INT INTEGER TEXT VARCHAR "
                "CHAR REAL FLOAT DOUBLE BOOLEAN DATE TIMESTAMP BLOB", 0, 0, 0 },
    [L_RUST] = { "//", "/*", "*/",
                 "fn let mut if else match for while loop break continue return struct enum impl trait pub use mod "
                 "crate self super where as in ref move unsafe async await const static dyn true false Some None Ok Err",
                 "i8 i16 i32 i64 i128 isize u8 u16 u32 u64 u128 usize f32 f64 bool char str String Vec Option Result Box "
                 "Self", 0, 0, 0 },
    [L_GO] = { "//", "/*", "*/",
               "package import func var const type struct interface map chan if else for range switch case default "
               "break continue return go defer select fallthrough goto nil true false",
               "int int8 int16 int32 int64 uint uint8 uint16 uint32 uint64 float32 float64 string bool byte rune error "
               "any", 0, 0, 0 },
};

/* ---- suggestions: a word that starts as the one being typed, longer ---- */
/* at a word's start i of line l: the word, if it starts with p (n bytes) and is longer; 1 found */
static int word_here(Code *c, int l, int i, const char *p, size_t n, char *out, size_t outn)
{
    const char *t = c->line[l];
    if ((size_t) (c->len[l] - i) <= n || memcmp(t + i, p, n))
        return 0;
    int e = i;
    while (e < c->len[l] && word_ch((unsigned char) t[e]))
        e++;
    if ((size_t) (e - i) <= n || (size_t) (e - i) >= outn)
        return 0;
    memcpy(out, t + i, (size_t) (e - i));
    out[e - i] = 0;
    return 1;
}

/* in line l, between bytes from and to: the first such word (last: the last one); 1 found */
static int line_word(Code *c, int l, int from, int to, int last, const char *p, size_t n, char *out, size_t outn)
{
    if (to - from < (int) n + 1 || !memmem(c->line[l] + from, (size_t) (to - from), p, n))
        return 0;                       /* most lines: not there at all */
    int found = 0;
    for (int i = from; i < to; i++)
        if ((i == 0 || !word_ch((unsigned char) c->line[l][i - 1])) && word_here(c, l, i, p, n, out, outn)) {
            found = 1;
            if (!last)
                return 1;
        }
    return found;
}

/* the nearest word in the text that starts with p and is longer, not the one being typed (line sl,
 * bytes s0 … s1): before it first, nearest first, then after it; 1 found */
static int text_word(Code *c, int sl, int s0, int s1, const char *p, size_t n, char *out, size_t outn)
{
    for (int l = sl; l >= 0; l--)
        if (line_word(c, l, 0, l == sl ? s0 : c->len[l], 1, p, n, out, outn))
            return 1;
    for (int l = sl; l < c->n; l++)
        if (line_word(c, l, l == sl ? s1 : 0, c->len[l], 0, p, n, out, outn))
            return 1;
    return 0;
}

/* the language's own words (its keywords and types, as it colours them) */
static int lang_word(Code *c, const char *p, size_t n, char *out, size_t outn)
{
    if (c->lang < 0 || c->lang >= (int) (sizeof LANGS / sizeof LANGS[0]))
        return 0;
    const char *lists[] = { LANGS[c->lang].keywords, LANGS[c->lang].types };
    for (int k = 0; k < 2; k++)
        for (const char *t = lists[k]; t && *t;) {
            size_t wl = strcspn(t, " ");
            if (wl > n && wl < outn && !memcmp(t, p, n)) {
                memcpy(out, t, wl);
                out[wl] = 0;
                return 1;
            }
            t += wl;
            while (*t == ' ')
                t++;
        }
    return 0;
}

/* after a typed character: the rest of the word, if there is one to suggest */
static void suggest_now(Code *c)
{
    c->sug[0] = 0;
    if (!c->suggest || c->readonly || c->al != c->cl || c->ac != c->cc)
        return;
    const char *t = c->line[c->cl];
    for (int i = c->cc; i < c->len[c->cl]; i++)
        if (t[i] != ' ' && t[i] != '\t')
            return;                     /* only at a line's end: it never covers text */
    int s0 = c->cc;
    while (s0 > 0 && word_ch((unsigned char) t[s0 - 1]))
        s0--;
    size_t n = (size_t) (c->cc - s0);
    int chars = 0;
    for (size_t i = 0; i < n; i++)
        chars += ((unsigned char) t[s0 + i] & 0xc0) != 0x80;
    if (chars < 2 || n >= sizeof c->sug || isdigit((unsigned char) t[s0]))
        return;                         /* two letters at least; a number isn't a word */
    char p[sizeof c->sug], word[256];
    memcpy(p, t + s0, n);
    p[n] = 0;
    int ok = text_word(c, c->cl, s0, c->cc, p, n, word, sizeof word);
    if (!ok && c->sug_more)
        ok = c->sug_more(&c->base, p, n, word, sizeof word, c->sug_data) && strlen(word) > n && !memcmp(word, p, n);
    if (!ok)
        ok = lang_word(c, p, n, word, sizeof word);
    if (!ok || strlen(word + n) >= sizeof c->sug)
        return;
    snprintf(c->sug, sizeof c->sug, "%s", word + n);
    c->sug_l = c->cl;
    c->sug_c = c->cc;
}

static int has_word(const char *list, const char *w, int n)
{
    if (!list)
        return 0;
    for (const char *p = list; *p;) {
        const char *e = strchr(p, ' ');
        int k = e ? (int) (e - p) : (int) strlen(p);
        if (k == n && !strncmp(p, w, (size_t) n))
            return 1;
        if (!e)
            break;
        p = e + 1;
    }
    return 0;
}

/* tokenizes line l from state st into kinds[] (one per byte); returns the state at its end:
 * 0 nothing open, 1 in a block comment, 2 in a """ string, 3 in a ''' string */
static int tokenize(Code *c, int l, int st, unsigned char *kinds)
{
    const Lang *g = &LANGS[c->lang];
    const char *s = c->line[l];
    int n = c->len[l], i = 0;
    memset(kinds, T_TEXT, (size_t) n);
    if (c->lang == L_NONE)              /* plain text: no colours (an apostrophe in "that's" isn't a string) */
        return 0;
    if (c->lang == L_DIFF) {            /* a whole line by its first character: + new, - gone, @@ where */
        int k = !n ? T_TEXT : !strncmp(s, "@@", 2) ? T_KEYWORD : !strncmp(s, "+++", 3) || !strncmp(s, "---", 3) ||
                                                                  !strncmp(s, "diff ", 5) ? T_PREPROC
              : s[0] == '+' ? T_STRING : s[0] == '-' ? T_NUMBER : T_TEXT;
        memset(kinds, k, (size_t) n);
        return 0;
    }
    if (c->lang == L_LINES) {           /* a setting's line in the accent, a # comment quiet */
        int k = 0;
        while (k < n && (s[k] == ' ' || s[k] == '\t'))
            k++;
        if (k < n)
            memset(kinds, s[k] == '#' ? T_COMMENT : T_KEYWORD, (size_t) n);
        return 0;
    }
    if (c->lang == L_BBCODE) {          /* [tags] in the tag colour, all inside [QUOTE]…[/QUOTE] in the accent (st: how deep) */
        while (i < n) {
            if (s[i] == '[') {
                int k = i + 1, close = k < n && s[k] == '/';
                if (close)
                    k++;
                int w0 = k;
                while (k < n && (isalnum((unsigned char) s[k]) || s[k] == '*'))
                    k++;
                int wl = k - w0;
                if (wl > 0 && k < n && (s[k] == ']' || (!close && s[k] == '='))) {
                    const char *e = memchr(s + k, ']', (size_t) (n - k));
                    if (e) {
                        int end = (int) (e - s) + 1;
                        int quote = wl == 5 && !strncasecmp(s + w0, "quote", 5);
                        if (quote && close && st > 0)
                            st--;
                        memset(kinds + i, T_TAG, (size_t) (end - i));
                        if (quote && !close && st < 250)
                            st++;
                        i = end;
                        continue;
                    }
                }
            }
            kinds[i++] = st > 0 ? T_KEYWORD : T_TEXT;     /* quoted: the theme's main colour */
        }
        return st;
    }
    if (c->lang == L_MARKDOWN) {
        if (n && s[0] == '#')
            memset(kinds, T_KEYWORD, (size_t) n);
        else if (n >= 3 && !strncmp(s, "```", 3))
            memset(kinds, T_COMMENT, (size_t) n);
        return 0;
    }
    if (g->preproc_hash) {
        int k = 0;
        while (k < n && (s[k] == ' ' || s[k] == '\t'))
            k++;
        if (k < n && s[k] == '#') {
            memset(kinds, T_PREPROC, (size_t) n);
            return 0;
        }
    }
    while (i < n) {
        if (st == 1) {                              /* inside a block comment */
            const char *e = g->block_close ? strstr(s + i, g->block_close) : NULL;
            int end = e ? (int) (e - s) + (int) strlen(g->block_close) : n;
            memset(kinds + i, T_COMMENT, (size_t) (end - i));
            i = end;
            if (e)
                st = 0;
            continue;
        }
        if (st == 2 || st == 3) {                   /* inside a triple-quoted string */
            const char *q = st == 2 ? "\"\"\"" : "'''", *e = strstr(s + i, q);
            int end = e ? (int) (e - s) + 3 : n;
            memset(kinds + i, T_STRING, (size_t) (end - i));
            i = end;
            if (e)
                st = 0;
            continue;
        }
        if (g->block_open && !strncmp(s + i, g->block_open, strlen(g->block_open))) {
            st = 1;
            int k = (int) strlen(g->block_open);
            memset(kinds + i, T_COMMENT, (size_t) k);
            i += k;
            continue;
        }
        if (g->line_comment && !strncmp(s + i, g->line_comment, strlen(g->line_comment)) &&
            (c->lang != L_SHELL || i == 0 || isspace((unsigned char) s[i - 1]))) {
            memset(kinds + i, T_COMMENT, (size_t) (n - i));
            break;
        }
        if (g->triple && (!strncmp(s + i, "\"\"\"", 3) || !strncmp(s + i, "'''", 3))) {
            st = s[i] == '"' ? 2 : 3;
            memset(kinds + i, T_STRING, 3);
            i += 3;
            continue;
        }
        char ch = s[i];
        if (ch == '"' || ch == '\'' || (ch == '`' && c->lang == L_JS)) {
            int k = i + 1;
            while (k < n && s[k] != ch) {
                if (s[k] == '\\' && k + 1 < n)
                    k++;
                k++;
            }
            if (k < n)
                k++;
            int after = k;                  /* JSON: a name, before its ":" */
            while (c->lang == L_JSON && after < n && (s[after] == ' ' || s[after] == '\t'))
                after++;
            memset(kinds + i, c->lang == L_JSON && after < n && s[after] == ':' ? T_TYPE : T_STRING, (size_t) (k - i));
            i = k;
            continue;
        }
        if (g->tags && ch == '<' && i + 1 < n && (isalpha((unsigned char) s[i + 1]) || s[i + 1] == '/')) {
            int k = i + 1;
            while (k < n && s[k] != ' ' && s[k] != '>')
                k++;
            memset(kinds + i, T_TAG, (size_t) (k - i));
            i = k;
            continue;
        }
        if (isdigit((unsigned char) ch) && (i == 0 || !word_ch((unsigned char) s[i - 1]))) {
            int k = i;
            while (k < n && (isalnum((unsigned char) s[k]) || s[k] == '.' || s[k] == '_'))
                k++;
            memset(kinds + i, T_NUMBER, (size_t) (k - i));
            i = k;
            continue;
        }
        if (word_ch((unsigned char) ch) || (c->lang == L_PHP && ch == '$')) {
            int k = i + 1;
            while (k < n && word_ch((unsigned char) s[k]))
                k++;
            int kind = has_word(g->keywords, s + i, k - i) ? T_KEYWORD : has_word(g->types, s + i, k - i) ? T_TYPE
                                                                                                           : T_TEXT;
            if (c->lang == L_CSS && kind == T_TEXT && k < n && s[k] == ':')
                kind = T_TYPE;              /* a property */
            if (c->lang == L_CONF && kind == T_TEXT && i == 0)
                kind = T_TYPE;              /* a key at a line's start */
            memset(kinds + i, (unsigned char) kind, (size_t) (k - i));
            i = k;
            continue;
        }
        i++;
    }
    return st;
}

/* the state at line l's start, worked out from the last line known */
static int state_at(Code *c, int l)
{
    static unsigned char *tmp;
    static int tmp_n;
    if (c->state_ok == 0) {
        c->state[0] = 0;
        c->state_ok = 1;
    }
    while (c->state_ok <= l && c->state_ok < c->n) {
        int k = c->state_ok - 1;
        if (c->len[k] + 1 > tmp_n) {
            tmp_n = c->len[k] + 64;
            tmp = realloc(tmp, (size_t) tmp_n);
        }
        c->state[c->state_ok] = (unsigned char) tokenize(c, k, c->state[k], tmp);
        c->state_ok++;
    }
    return c->state[l < c->n ? l : c->n - 1];
}

/* ---- painting ---- */
/* the colours code is drawn in: the desktop theme's, or, with "Colours from: slynxterm" on slynxedit's
 * page (~/.config/slynx/terminal: code = on), the terminal theme's: its background and text,
 * keywords blue, types cyan, strings green, comments its quiet bright black, numbers yellow, the
 * preprocessor and tags magenta. 1: the terminal's (kc filled, by kind) */
static int code_palette(SxApp *a, SxTheme *t, XftColor kc[8], int diff, int *has_sel)
{
    *has_sel = 0;
    *t = a->theme;
    const char *on = sx_setting_get("terminal", "code");
    if (!on || strcmp(on, "on"))
        return 0;
    SxTermColors tc;
    sx_term_colors(&tc);
    t->sidebar = sx_color_rgb(a, tc.bg);
    t->fg = sx_color_rgb(a, tc.fg);
    /* quiet things (comments, line numbers): its bright black, unless that's (nearly) the background
     * (Solarized's is): then between text and background, quiet but readable */
    char q[8], b[8];
    snprintf(q, sizeof q, "#%06x", tc.color[8] & 0xffffff);
    snprintf(b, sizeof b, "#%06x", tc.bg & 0xffffff);
    if (sx_contrast(q, b) < 2) {
        uint32_t m = 0;
        for (int sh = 16; sh >= 0; sh -= 8)
            m |= (((tc.fg >> sh & 0xff) * 55 + (tc.bg >> sh & 0xff) * 45) / 100) << sh;
        tc.color[8] = m;
    }
    t->dim = sx_color_rgb(a, tc.color[8]);
    *has_sel = tc.has_sel;                  /* the accent is its selection then */
    t->accent = sx_color_rgb(a, tc.has_sel ? tc.sel : tc.color[4]);
    t->focus = sx_color_rgb(a, tc.color[6]);
    static const int SLOT[8] = { -1, 4, 6, 2, 8, 3, 5, 5 };     /* by T_TEXT … T_TAG */
    static const int SLOT_DIFF[8] = { -1, 4, 6, 2, 8, 1, 5, 5 };   /* a diff: "-" lines (T_NUMBER) red */
    const int *slot = diff ? SLOT_DIFF : SLOT;
    for (int k = 0; k < 8; k++)
        kc[k] = slot[k] < 0 ? t->fg : sx_color_rgb(a, tc.color[slot[k]]);
    return 1;
}

static void colour_of(SxApp *a, const SxTheme *t, const XftColor *kc, int kind, XftColor *out)
{
    if (kc) {
        *out = kc[kind >= 0 && kind < 8 ? kind : 0];
        return;
    }
    switch (kind) {
    case T_KEYWORD:
        *out = t->accent;
        break;
    case T_TYPE:
        *out = t->focus;
        break;
    case T_STRING:
        *out = t->ok;
        break;
    case T_COMMENT:
        *out = t->dim;
        break;
    case T_NUMBER:
        *out = t->danger;
        break;
    case T_PREPROC:
    case T_TAG:
        sx_color_mix(a, &t->accent, &t->focus, 50, out);
        break;
    default:
        *out = t->fg;
    }
}

/* ---- the scroll bar: only when there's more than fits ---- */
static int sb_width(SxWidget *w)
{
    return sx_pt(w->win->app, 7.5);
}

static int sb_shown(Code *c)
{
    return all_rows(c) > rows(c);
}

/* its thumb: where (y, from the widget's top) and how tall */
static void sb_thumb(Code *c, int *ty, int *th)
{
    SxWidget *w = &c->base;
    int h = w->h, r = rows(c), least = sx_pt(w->win->app, 21), n = all_rows(c);
    *th = n > 0 ? (int) ((long) h * r / n) : h;
    if (*th < least)
        *th = least;
    if (*th > h)
        *th = h;
    int span = n - r / 2 > 0 ? n - r / 2 : 1;   /* as far as the wheel goes */
    *ty = (int) ((long) (h - *th) * view_row(c) / span);
    if (*ty > h - *th)
        *ty = h - *th;
}

static void sb_to(Code *c, int y)       /* the thumb's top at y: the lines follow */
{
    SxWidget *w = &c->base;
    int ty, th;
    sb_thumb(c, &ty, &th);
    int n = all_rows(c), span = n - rows(c) / 2 > 0 ? n - rows(c) / 2 : 1;
    int top = w->h - th > 0 ? (int) ((long) y * span / (w->h - th)) : 0;
    if (top > span)
        top = span;
    if (top < 0)
        top = 0;
    if (top != view_row(c)) {
        view_to(c, top);
        sx_widget_redraw(w);
    }
}

static int bracket_pair(Code *c, int *l1, int *c1, int *l2, int *c2);
static int indent_of(Code *c, int l);

/* a column's row (y) or its column in that row (x) */
static int rcol(const int *st, int n, int col, int want_row)
{
    int row, x;
    col_row(st, n, col, &row, &x);
    return want_row ? row : x;
}

static void open_font(Code *c, int points);

/* line l's indentation in columns; -1: nothing but spaces in it */
static int indent_cols(Code *c, int l)
{
    int k = 0, col = 0;
    for (; k < c->len[l]; k++)
        if (c->line[l][k] == ' ')
            col++;
        else if (c->line[l][k] == '\t')
            col = (col / c->tab + 1) * c->tab;
        else
            return col;
    return -1;
}

/* the text's own step of indentation (2 in most YAML, whatever the Tab key types): the one lines go
 * further in by most often, in the first 2000; none: the Tab key's */
static int guide_step(Code *c)
{
    int often[17] = { 0 }, before = 0, best = 0;
    for (int l = 0; l < c->n && l < 2000; l++) {
        int k = indent_cols(c, l);
        if (k < 0)
            continue;
        if (k - before >= 2 && k - before <= 16)
            often[k - before]++;
        before = k;
    }
    for (int i = 2; i <= 16; i++)
        if (often[i] > often[best])
            best = i;
    return best ? best : c->tab > 1 ? c->tab : 2;
}

/* how far in line l's guides go: its indentation; an empty line's: the lesser of the lines around it
 * (looked for 500 lines far), so a block's guides aren't broken by it */
static int guide_cols(Code *c, int l)
{
    int k = indent_cols(c, l), up = -1, down = -1;
    if (k >= 0)
        return k;
    for (int i = l - 1; i >= 0 && i > l - 500 && up < 0; i--)
        up = indent_cols(c, i);
    for (int i = l + 1; i < c->n && i < l + 500 && down < 0; i++)
        down = indent_cols(c, i);
    return up < 0 || down < 0 ? 0 : up < down ? up : down;
}

/* the languages lib/indent.c can read; 0: another */
static int indent_kind(Code *c)
{
    switch (c->lang) {
    case L_C: return IND_C;
    case L_CSS: return IND_CSS;
    case L_JS: return IND_JS;
    case L_PHP: return IND_PHP;
    case L_JSON: return IND_JSON;
    case L_RUST: return IND_RUST;
    case L_GO: return IND_GO;
    }
    return 0;
}

/* where blocks begin and how many lines each would hide: by the brackets, else by the indentation
 * (Python, YAML, HTML, shell …: the lines further in than this one) */
static void find_blocks(Code *c)
{
    if (c->blk_ok && c->blk_n == c->n)
        return;
    int *b = realloc(c->blk, sizeof *b * (size_t) c->n);
    if (!b)
        return;
    c->blk = b, c->blk_n = c->n, c->blk_ok = 1;
    memset(b, 0, sizeof *b * (size_t) c->n);
    int kind = indent_kind(c);
    if (kind) {
        indent_blocks(c->line, c->len, c->n, kind, b);
        return;
    }
    switch (c->lang) {
    case L_PYTHON: case L_YAML: case L_SHELL: case L_LUA: case L_HTML: case L_PERL: case L_SQL:
        break;
    default:
        return;
    }
    int *open = malloc(sizeof *open * (size_t) c->n), *in = malloc(sizeof *in * (size_t) c->n), n = 0, last = -1;
    for (int l = 0; open && in && l <= c->n; l++) {     /* open: the lines whose block may still go on */
        int k = l < c->n ? indent_cols(c, l) : 0;
        if (k < 0)
            continue;
        while (n && in[n - 1] >= k) {
            n--;
            b[open[n]] = last - open[n];    /* as far as the last line with something in it */
        }
        open[n] = l, in[n++] = k;
        if (l == c->n)
            break;
        last = l;
    }
    free(open);
    free(in);
}

static void fold_close(Code *c, int l)
{
    find_blocks(c);
    if (l < 0 || l >= c->n || !c->blk_ok || !c->blk[l] || c->fold[l])
        return;
    c->fold[l] = c->blk[l];
    hide_again(c);
}

/* the cursor, the selection's other end and the view out of what was just closed */
static void fold_closed(Code *c)
{
    if (hidden(c, c->al))
        c->al = shown_at(c, c->al), c->ac = c->len[c->al];
    if (hidden(c, c->cl))
        c->cl = shown_at(c, c->cl), c->cc = c->len[c->cl];
    if (hidden(c, c->top))
        c->top = shown_at(c, c->top), c->top_row = 0;
    c->want = column(c, c->cl, c->cc);
    c->sug[0] = 0;
    sx_widget_redraw(&c->base);
}

static void fold_toggle(Code *c, int l)
{
    if (c->fold[l]) {
        c->fold[l] = 0;
        hide_again(c);
    } else {
        fold_close(c, l);
    }
    fold_closed(c);
}

/* what stands after a closed block's first line: … and its last line when that is only the closing one */
static void fold_tail(Code *c, int l, char *out, size_t n)
{
    int e = l + c->fold[l], k = indent_of(c, e);
    int closes = k < c->len[e] && strchr("}])", c->line[e][k]) && c->len[e] - k < 12;
    snprintf(out, n, " … %s", closes ? c->line[e] + k : "");
}

static void paint(SxWidget *w, SxCanvas *cv)
{
    if (((Code *) w)->fonts_seen != w->win->app->fonts_serial)
        open_font((Code *) w, ((Code *) w)->zoom);    /* the fonts changed (slynxsys) */
    Code *c = (Code *) w;
    SxApp *a = w->win->app;
    SxTheme tt;
    XftColor kc[8];
    int own_sel, term = code_palette(a, &tt, kc, c->lang == L_DIFF, &own_sel);    /* the desktop theme's, or the terminal theme's */
    SxTheme *t = &tt;
    sx_canvas_clip(cv, w->x, w->y, w->w, w->h);     /* a last row half in view ends at our edge, not on what's below */
    /* the darker colour of the sidebars: easier on the eyes for long reading */
    sx_fill(cv, &t->sidebar, w->x, w->y, w->w, w->h);
    int g = gutter(c), r = rows(c) + 1;
    XftColor gbg, lineh, sel, black = t->sidebar;
    black.color.red = black.color.green = black.color.blue = 0;
    sx_color_mix(a, &t->sidebar, &black, 25, &gbg);
    sx_color_mix(a, &t->sidebar, &t->fg, 4, &lineh);
    if (own_sel)                        /* the same as in the terminal, not mixed */
        sel = t->accent;
    else
        sx_color_mix(a, &t->sidebar, &t->accent, 30, &sel);
    sx_fill(cv, &gbg, w->x, w->y, g - c->cw / 2, w->h);
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    int sel_on = has_sel(c);
    int bl1 = -1, bc1 = 0, bl2 = -1, bc2 = 0;      /* the bracket at the cursor and its partner */
    if (w->focus && !sel_on)
        bracket_pair(c, &bl1, &bc1, &bl2, &bc2);
    XftColor quietws;                   /* spaces and tabs shown: barely there */
    sx_color_mix(a, &t->sidebar, &t->dim, 45, &quietws);
    static unsigned char *kinds;
    static int kinds_n;
    int st = c->top < c->n ? state_at(c, c->top) : 0;
    static int rst[MAX_ROWS];           /* the line's rows: where each starts (wrapping) */
    int nrst = 1;
#define RX(col) (x0 + rcol(rst, nrst, col, 0) * c->cw)
#define RY(col) (y + rcol(rst, nrst, col, 1) * c->lh)
    if (c->folding)
        find_blocks(c);
    if (hidden(c, c->top))
        c->top = shown_at(c, c->top), c->top_row = 0;
    int skipped = 0;
    if (!c->wrap)
        c->top_row = 0;
    else if (c->top < c->n && c->top_row >= line_rows(c, c->top))   /* narrower now: fewer rows */
        c->top_row = line_rows(c, c->top) - 1;
    int yrow = -c->top_row;             /* wrapping: the top line's first rows above the view */
    int step = c->guides ? guide_step(c) : 0;
    XftColor guide;
    sx_color_mix(a, &t->sidebar, &t->dim, 35, &guide);
    size_t line_off = off_of(c, c->top, 0);     /* where each line begins in the whole text */
    for (int l = c->top; l < c->n && yrow < r; line_off += (size_t) c->len[l] + 1, l++) {
        if (hidden(c, l)) {
            skipped = 1;
            continue;
        }
        if (skipped)                    /* what begins in a closed block may end after it (a comment) */
            st = state_at(c, l), skipped = 0;
        nrst = c->wrap ? row_starts(c, l, rst) : (rst[0] = 0, 1);
        int nr = nrst, y = w->y + yrow * c->lh;
        yrow += nr;
        int base0 = (c->lh - c->font->height) / 2;     /* the text's top inside a row */
        /* the cursor's line, quietly */
        if (l == c->cl && !sel_on) {
            int fy = y < w->y ? w->y : y;
            sx_fill(cv, &lineh, w->x + g - c->cw / 2, fy, w->w - g + c->cw / 2, y + c->lh * nr - fy);
        }
        /* whole lines marked (SX_MARK_LINE): a ground from edge to edge under the selection and the text, which
         * keeps its colours; the accent itself is the bar at the left, wider on the current one. The
         * desktop theme's, always: the terminal's colours have none, theirs is the selection's */
        int lined = 0;
        for (int i = 0; i < c->n_marks && lined < 2; i++) {
            SxCodeMark *m = &c->marks[i];
            size_t le = line_off + (size_t) c->len[l];
            if (m->kind == SX_MARK_LINE && m->to > m->from && m->from <= le && m->to > line_off &&
                !(m->from == le && m->to > le))
                lined = i == c->cur_mark ? 2 : 1;
        }
        if (lined) {
            XftColor ground;
            sx_color_mix(a, &t->sidebar, &a->theme.accent, lined == 2 ? 26 : 13, &ground);
            int fy = y < w->y ? w->y : y;
            sx_fill(cv, &ground, w->x + g - c->cw / 2, fy, w->w - g + c->cw / 2, y + c->lh * nr - fy);
        }
        /* its number (on its first row) */
        char num[16];
        snprintf(num, sizeof num, "%d", l + 1);
        int nw = (int) strlen(num) * c->cw;
        if (y >= w->y && !c->no_numbers) {      /* its first row in view */
            sx_canvas_clip(cv, w->x, y, g, c->lh);
            sx_text_draw(cv, c->font, l == c->cl ? &t->fg : &t->dim, w->x + g - (c->folding ? 2 : 1) * c->cw - nw, y + base0, num,
                         (int) strlen(num));
            sx_canvas_unclip(cv);
        }
        if (c->folding && y >= w->y && (c->fold[l] || (c->blk_ok && c->blk[l]))) {     /* ▾ a block, ▸ a closed one */
            double e = c->cw * 0.36, mx = w->x + g - 1.25 * c->cw, my = y + c->lh / 2.0;
            if (c->fold[l])
                sx_triangle(cv, &t->accent, mx - e * 0.7, my - e, mx + e * 0.9, my, mx - e * 0.7, my + e);
            else
                sx_triangle(cv, &t->dim, mx - e, my - e * 0.7, mx + e, my - e * 0.7, mx, my + e * 0.9);
        }
        sx_canvas_clip(cv, w->x + g, w->y, w->w - g, w->h);
        int x0 = w->x + g - c->left;
        /* the selection on this line (row by row when it wraps) */
        if (sel_on && l >= l1 && l <= l2 && !(c->picking && c->block_on)) {
            int from = l == l1 ? column(c, l, c1) : 0, to = l == l2 ? column(c, l, c2) : column(c, l, c->len[l]) + 1;
            while (from < to) {
                int fr, fx;
                col_row(rst, nrst, from, &fr, &fx);
                int row_end = fr + 1 < nrst ? rst[fr + 1] : 1 << 30, until = to < row_end ? to : row_end;
                sx_fill(cv, &sel, RX(from), RY(from), (until - from) * c->cw, c->lh);
                from = until;
            }
        }
        if (c->block_on && l >= c->block.l1 && l <= c->block.l2) {      /* the columns meant, the same way */
            int ba, bb;
            block_in(c, &c->block, l, &ba, &bb);
            int from = column(c, l, ba), to = column(c, l, bb);
            while (from < to) {
                int fr, fx;
                col_row(rst, nrst, from, &fr, &fx);
                int row_end = fr + 1 < nrst ? rst[fr + 1] : 1 << 30, until = to < row_end ? to : row_end;
                sx_fill(cv, &sel, RX(from), RY(from), (until - from) * c->cw, c->lh);
                from = until;
            }
        }
        if (step) {                     /* the indentation's lines, on its first row (the others start at the left) */
            int in = guide_cols(c, l), wide = sx_line_px(a, 1);
            if (nrst > 1 && in > rst[1])
                in = rst[1];
            for (int k = 0; k < in; k += step)
                sx_fill(cv, &guide, x0 + k * c->cw, y, wide, c->lh);
        }
        /* the text, in runs of the same colour (a run ends at a tab and where a row ends) */
        if (c->len[l] + 1 > kinds_n) {
            kinds_n = c->len[l] + 64;
            kinds = realloc(kinds, (size_t) kinds_n);
        }
        int next = tokenize(c, l, st, kinds);
        if (l + 1 < c->n && c->state_ok > l + 1 && c->state[l + 1] != next)
            c->state_ok = l + 1;            /* what follows changed: worked out again */
        st = next;
        /* marks over it (sx_code_marks): their kinds over the colours; an accent bar in the margin */
        int marked = 0;
        for (int i = 0; i < c->n_marks; i++) {
            SxCodeMark *m = &c->marks[i];
            size_t ls = line_off, le = line_off + (size_t) c->len[l];
            if (m->to <= m->from || m->from > le || m->to <= ls)
                continue;
            if (m->from == le && m->to > le)    /* starts at the line's end: the next line's */
                continue;
            marked = 1;
            size_t ma = m->from > ls ? m->from - ls : 0, mz = m->to - ls < (size_t) c->len[l] ? m->to - ls : (size_t) c->len[l];
            for (size_t k = ma; k < mz && m->kind != SX_MARK_LINE; k++)
                kinds[k] = (unsigned char) (MK_BASE + m->kind + (i == c->cur_mark ? 8 : 0));
        }
        if (marked) {
            int bw2 = sx_pt(a, 2.25) > 2 ? sx_pt(a, 2.25) : 2, fy = y < w->y ? w->y : y;
            int more = lined == 2 ? c->cw / 2 - 1 : 0;      /* towards the text: the numbers stay whole */
            if (lined)
                bw2 += bw2 / 3;
            sx_canvas_unclip(cv);
            sx_fill(cv, &a->theme.accent, w->x + g - c->cw / 2 - bw2, fy, bw2 + more, y + c->lh * nr - fy);
            sx_canvas_clip(cv, w->x + g, w->y, w->w - g, w->h);
        }
        for (int i = 0; i < c->n_marks; i++) {      /* lines are gone here (SX_MARK_GAP): a wedge between the two rows */
            SxCodeMark *m = &c->marks[i];
            int end = l == c->n - 1 && c->len[l] && m->from == line_off + (size_t) c->len[l];
            if (m->kind != SX_MARK_GAP || (m->from != line_off && !end))
                continue;
            int h = c->lh / 4, gy = end ? y + c->lh * nr : y, now = i == c->cur_mark, sw = sx_pt(a, 1.5) > 0 ? sx_pt(a, 1.5) : 1;
            for (int k = -h; k <= h; k++)
                if (gy + k >= w->y)
                    sx_fill(cv, &a->theme.accent, w->x + g, gy + k, h + 1 - abs(k), 1);
            if (now && gy >= w->y)
                sx_fill(cv, &a->theme.accent, w->x + g, gy - sw / 2, w->w - g, sw);
        }
        int col = 0;
        for (int b = 0; b < c->len[l];) {
            int e = b, kind = kinds[b];
            if (c->line[l][b] == '\t') {
                col = (col / c->tab + 1) * c->tab;
                b++;
                continue;
            }
            int rr, rx;
            col_row(rst, nrst, col, &rr, &rx);
            /* a run of one kind; a character that isn't ASCII stands alone, drawn at its own column
             * (its font's width can't push the rest of the line off the grid) */
            int cols = 0, row_left = rr + 1 < nrst ? rst[rr + 1] - col : 1 << 30;
            while (e < c->len[l] && kinds[e] == kind && c->line[l][e] != '\t' && cols < row_left) {
                int wide = (unsigned char) c->line[l][e] >= 0x80, nb;
                if (wide && e > b)
                    break;              /* the ASCII run ends before it */
                cols += ch_cols(c->line[l] + e, c->len[l] - e, &nb);
                e += nb;
                if (wide)
                    break;              /* and it is a run of its own */
            }
            int px = RX(col);
            if (px + cols * c->cw >= w->x + g && px < w->x + w->w) {
                XftColor col_k;
                int mk = kind >= MK_BASE ? (kind - MK_BASE) & 7 : 0, now = kind >= MK_BASE && (kind - MK_BASE) & 8;
                if (mk == SX_MARK_OLD)          /* old: in the quiet colour */
                    col_k = t->dim;
                else if (mk == SX_MARK_NEW)     /* new: in the accent */
                    col_k = t->accent;
                else if (mk)
                    col_k = t->fg;
                else
                    colour_of(a, t, term ? kc : NULL, kind, &col_k);
                sx_text_draw(cv, c->font, &col_k, px, RY(col) + base0, c->line[l] + b, e - b);
                if (mk == SX_MARK_NEW && now) { /* the one you're on: a line under it */
                    int sw = sx_pt(a, 0.75) > 0 ? sx_pt(a, 0.75) : 1;
                    sx_fill(cv, &t->accent, px, RY(col) + c->lh - sw - 1, cols * c->cw, sw);
                }
                if (mk == SX_MARK_NOTE) {       /* a note: a dotted line under it */
                    int sw = sx_pt(a, 1.5) > 0 ? sx_pt(a, 1.5) : 1;
                    for (int dx = 0; dx < cols * c->cw; dx += 3 * sw)
                        sx_fill(cv, now ? &t->accent : &t->focus, px + dx, RY(col) + c->lh - sw - 1, sw * 2, sw);
                }
            }
            col += cols;
            b = e;
        }
        if (c->n_fold && c->fold[l]) {  /* closed: … } */
            char tail[32];
            fold_tail(c, l, tail, sizeof tail);
            sx_text_draw(cv, c->font, &t->dim, RX(col), RY(col) + base0, tail, (int) strlen(tail));
        }
        /* spaces as ·, tabs as →, quietly */
        if (c->show_ws) {
            int cc2 = 0;
            for (int b = 0; b < c->len[l]; b++) {
                unsigned char ch = (unsigned char) c->line[l][b];
                if (ch == ' ') {
                    sx_text_draw(cv, c->font, &quietws, RX(cc2), RY(cc2) + base0, "·", (int) strlen("·"));
                    cc2++;
                } else if (ch == '\t') {
                    sx_text_draw(cv, c->font, &quietws, RX(cc2), RY(cc2) + base0, "→", (int) strlen("→"));
                    cc2 = (cc2 / c->tab + 1) * c->tab;
                } else if ((ch & 0xc0) != 0x80) {
                    int nb;
                    cc2 += ch_cols(c->line[l] + b, c->len[l] - b, &nb);
                }
            }
        }
        /* the bracket and its partner: each a filled block, the bracket in the ground's colour on it */
        for (int i = 0; i < 2; i++) {
            int bc = i ? bc2 : bc1;
            if (l != (i ? bl2 : bl1))
                continue;
            int k = column(c, l, bc);
            sx_fill(cv, &t->focus, RX(k), RY(k), c->cw, c->lh);
            sx_text_draw(cv, c->font, &t->sidebar, RX(k), RY(k) + base0, c->line[l] + bc, 1);
        }
        /* the suggestion, quiet after the cursor */
        if (l == c->cl && w->focus && *c->sug && c->sug_l == l && c->sug_c == c->cc && !sel_on) {
            int k = column(c, l, c->cc);
            sx_text_draw(cv, c->font, &t->dim, RX(k), RY(k) + base0, c->sug, (int) strlen(c->sug));
        }
        /* the cursor */
        if (l == c->cl && w->focus) {
            int k = column(c, l, c->cc);
            sx_fill(cv, &t->accent, RX(k), RY(k) + 1, sx_pt(a, 1.5), c->lh - 2);
        }
        sx_canvas_unclip(cv);
    }
#undef RX
#undef RY
    if (sb_shown(c)) {                  /* the scroll bar, over the text's right edge */
        int bw = sb_width(w), ty, th;
        sb_thumb(c, &ty, &th);
        XftColor track, thumb;
        sx_color_mix(a, &t->sidebar, &t->fg, 4, &track);
        sx_color_mix(a, &t->sidebar, &t->fg, c->sb_drag ? 45 : 25, &thumb);
        sx_fill(cv, &track, w->x + w->w - bw, w->y, bw, w->h);
        sx_rrect(cv, &thumb, w->x + w->w - bw + sx_pt(a, 1.5), w->y + ty, bw - sx_pt(a, 3), th, sx_pt(a, 2.25));
    }
    sx_canvas_unclip(cv);
}

/* ---- changes of several pieces, undone as one ---- */
static void grp_begin(Code *c)
{
    c->group++;
    c->last_kind = -1;
    clear_redo(c);
}

static void grp_ins(Code *c, int l, int col, const char *s)
{
    if (c->readonly)
        return;
    int el, ec;
    push(&c->undo, &c->n_undo, &c->cap_undo, (Op) { 1, l, col, strdup(s), c->group });
    raw_insert(c, l, col, s, &el, &ec);
}

static void grp_del(Code *c, int l1, int c1, int l2, int c2)
{
    if (c->readonly)
        return;
    if (l1 == l2 && c1 == c2)
        return;
    push(&c->undo, &c->n_undo, &c->cap_undo, (Op) { 0, l1, c1, range_text(c, l1, c1, l2, c2), c->group });
    raw_delete(c, l1, c1, l2, c2);
}

/* the lines the selection touches (one ending at a line's start leaves that line out) */
static void sel_lines(Code *c, int *a, int *b)
{
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    if (l2 > l1 && c2 == 0)
        l2--;
    *a = l1, *b = l2;
}

/* the same, a closed block at their end with all of its lines: what is done to its first is done to it */
static void sel_blocks(Code *c, int *a, int *b)
{
    sel_lines(c, a, b);
    if (c->n_fold)
        *b += c->fold[*b];
}

static int indent_of(Code *c, int l)
{
    int k = 0;
    while (k < c->len[l] && (c->line[l][k] == ' ' || c->line[l][k] == '\t'))
        k++;
    return k;
}

/* Ctrl+/: commented out, or in again when they all are (the language's line comment, else its
 * block marks around each line) */
static void toggle_comment(Code *c)
{
    const Lang *L = &LANGS[c->lang];
    const char *open = L->line_comment ? L->line_comment : L->block_open;
    const char *close = L->line_comment ? NULL : L->block_close;
    if (!open)
        return;
    int a, b, all = 1, any = 0, minind = 1 << 30;
    sel_blocks(c, &a, &b);
    size_t ol = strlen(open), cl = close ? strlen(close) : 0;
    for (int l = a; l <= b; l++) {
        int k = indent_of(c, l);
        if (k == c->len[l])
            continue;                   /* empty: left as it is */
        any = 1;
        if (k < minind)
            minind = k;
        if (strncmp(c->line[l] + k, open, ol))
            all = 0;
    }
    if (!any)
        return;
    grp_begin(c);
    for (int l = a; l <= b; l++) {
        int k = indent_of(c, l);
        if (k == c->len[l])
            continue;
        if (all) {                      /* out: the mark, the space after it, the closing one */
            if (close) {
                int e = c->len[l];
                while (e > 0 && (c->line[l][e - 1] == ' ' || c->line[l][e - 1] == '\t'))
                    e--;
                if (e >= (int) cl && !strncmp(c->line[l] + e - cl, close, cl)) {
                    int from = e - (int) cl;
                    if (from > 0 && c->line[l][from - 1] == ' ')
                        from--;
                    grp_del(c, l, from, l, e);
                }
            }
            int n = (int) ol + (c->line[l][k + ol] == ' ');
            grp_del(c, l, k, l, k + n);
        } else {                        /* in: at the shallowest indentation, so they line up */
            char m[16];
            snprintf(m, sizeof m, "%s ", open);
            grp_ins(c, l, minind, m);
            if (close) {
                char e[16];
                snprintf(e, sizeof e, " %s", close);
                grp_ins(c, l, c->len[l], e);
            }
        }
    }
    c->al = a, c->ac = 0;
    c->cl = b, c->cc = c->len[b];
    changed(c);
}

/* one comment around the selection (without one: this line), or its marks away when it is one: 1. Blanks at the edges stay
 * outside. 0: the language has none; -1: a comment ends inside, a second one around it would end there too */
static int block_comment(Code *c)
{
    const char *open = LANGS[c->lang].block_open, *close = LANGS[c->lang].block_close;
    int l1 = c->cl, c1 = 0, l2 = c->cl, c2 = c->len[c->cl];
    if (!open || !close)
        return 0;
    if (has_sel(c))
        sel_range(c, &l1, &c1, &l2, &c2);
    while (l1 < l2 || c1 < c2) {        /* the blanks before, the blanks behind */
        if (c1 >= c->len[l1] && l1 < l2)
            l1++, c1 = 0;
        else if (c->line[l1][c1] == ' ' || c->line[l1][c1] == '\t')
            c1++;
        else
            break;
    }
    while (l2 > l1 || c2 > c1) {
        if (!c2 && l2 > l1)
            l2--, c2 = c->len[l2];
        else if (c->line[l2][c2 - 1] == ' ' || c->line[l2][c2 - 1] == '\t')
            c2--;
        else
            break;
    }
    if (l1 == l2 && c1 == c2)
        return 1;                       /* nothing there */
    char *t = range_text(c, l1, c1, l2, c2);
    size_t n = strlen(t), ol = strlen(open), cl = strlen(close);
    int is = n >= ol + cl && !strncmp(t, open, ol) && !strcmp(t + n - cl, close);
    const char *end = strstr(t + (is ? ol : 0), close);
    int inside = end && !(is && end == t + n - cl);
    int before = is && n > ol + cl && t[ol] == ' ', behind = is && n > ol + cl + 1 && t[n - cl - 1] == ' ';
    free(t);
    if (inside)
        return -1;
    grp_begin(c);
    if (is) {
        grp_del(c, l2, c2 - (int) cl - behind, l2, c2);
        grp_del(c, l1, c1, l1, c1 + (int) ol + before);
        c2 -= (int) cl + behind + (l1 == l2 ? (int) ol + before : 0);
    } else {
        char m[16];
        snprintf(m, sizeof m, " %s", close);
        grp_ins(c, l2, c2, m);
        snprintf(m, sizeof m, "%s ", open);
        grp_ins(c, l1, c1, m);
        c2 += (int) cl + 1 + (l1 == l2 ? (int) ol + 1 : 0);
    }
    c->al = l1, c->ac = c1;
    c->cl = l2, c->cc = c2;
    c->want = column(c, c->cl, c->cc);
    changed(c);
    follow(c);
    return 1;
}

/* the lines once more, under them, or the selected part of a line; the copy is selected */
static void duplicate_lines(Code *c)
{
    int a, b;
    if (has_sel(c) && c->al == c->cl) {     /* a part of one line: only that, once more right behind itself */
        int l1, c1, l2, c2;
        sel_range(c, &l1, &c1, &l2, &c2);
        char *t = range_text(c, l1, c1, l2, c2);
        grp_begin(c);
        grp_ins(c, l1, c2, t);
        free(t);
        c->ac = c2, c->cc = c2 + (c2 - c1);
        c->want = column(c, c->cl, c->cc);
        changed(c);
        follow(c);
        return;
    }
    sel_blocks(c, &a, &b);
    char *t = range_text(c, a, 0, b, c->len[b]);
    size_t n = strlen(t);
    char *ins = malloc(n + 2);
    ins[0] = '\n';
    memcpy(ins + 1, t, n + 1);
    grp_begin(c);
    grp_ins(c, b, c->len[b], ins);
    free(ins);
    free(t);
    int k = b - a + 1;
    c->al = a + k, c->ac = 0;
    c->cl = b + k, c->cc = c->len[b + k];
    changed(c);
    follow(c);
}

/* the lines the selection touches (without one: this line and the next) become one, a space between
 * them; the first keeps its indentation, empty ones just go */
static void join_lines(Code *c)
{
    int a, b, sel = has_sel(c);
    sel_lines(c, &a, &b);
    if (a == b)
        b++;
    if (c->readonly || b >= c->n)
        return;
    size_t room = 1, n = 0;
    for (int l = a + 1; l <= b; l++)
        room += (size_t) c->len[l] + 1;
    char *t = malloc(room);
    if (!t)
        return;
    int end = c->len[a];                /* the first line's text, without the spaces after it */
    while (end > 0 && (c->line[a][end - 1] == ' ' || c->line[a][end - 1] == '\t'))
        end--;
    int seam = end;                     /* where the last one was put on */
    for (int l = a + 1; l <= b; l++) {
        int f = 0, e = c->len[l];
        while (f < e && (c->line[l][f] == ' ' || c->line[l][f] == '\t'))
            f++;
        while (e > f && (c->line[l][e - 1] == ' ' || c->line[l][e - 1] == '\t'))
            e--;
        if (e == f)
            continue;
        seam = end + (int) n;
        if (seam > 0)
            t[n++] = ' ';
        memcpy(t + n, c->line[l] + f, (size_t) (e - f));
        n += (size_t) (e - f);
    }
    t[n] = 0;
    grp_begin(c);
    grp_del(c, a, end, b, c->len[b]);
    if (n)
        grp_ins(c, a, end, t);
    free(t);
    c->al = c->cl = a;
    c->ac = c->cc = sel ? c->len[a] : seam;
    c->want = column(c, c->cl, c->cc);
    changed(c);
    follow(c);
}

/* the selection's letters, or the word's at the cursor: SX_CASE_UPPER, _LOWER, or _TITLE (each word's
 * first letter big, the others small; the t of don't is no word's first) */
static void change_case(Code *c, int how)
{
    int l1, c1, l2, c2, sel = has_sel(c);
    if (c->readonly)
        return;
    if (sel) {
        sel_range(c, &l1, &c1, &l2, &c2);
    } else {
        l1 = l2 = c->cl, c1 = c2 = c->cc;
        while (c1 > 0 && word_ch((unsigned char) c->line[l1][c1 - 1]))
            c1--;
        while (c2 < c->len[l1] && word_ch((unsigned char) c->line[l1][c2]))
            c2++;
        if (c1 == c2)
            return;
    }
    char *old = range_text(c, l1, c1, l2, c2);
    size_t n = strlen(old), o = 0;
    char *t = malloc(n * MB_LEN_MAX + 1);
    if (!t) {
        free(old);
        return;
    }
    mbstate_t in = { 0 }, out = { 0 };
    wchar_t b1 = ' ', b2 = ' ';         /* the character before, and the one before that */
    if (c1 > 0) {
        int p = c1 - 1;
        while (p > 0 && ((unsigned char) c->line[l1][p] & 0xc0) == 0x80)
            p--;
        mbstate_t st = { 0 };
        size_t k = mbrtowc(&b1, c->line[l1] + p, (size_t) (c1 - p), &st);
        if (k == 0 || k == (size_t) -1 || k == (size_t) -2)
            b1 = ' ';
    }
    for (size_t i = 0; i < n;) {
        wchar_t ch;
        size_t k = mbrtowc(&ch, old + i, n - i, &in);
        if (k == 0 || k == (size_t) -1 || k == (size_t) -2) {      /* no character here: the byte as it is */
            memset(&in, 0, sizeof in);
            t[o++] = old[i++];
            b2 = b1, b1 = ' ';
            continue;
        }
        /* by characters, not bytes: “ and — are no letters */
        int first = !(iswalnum((wint_t) b1) || b1 == '_') &&
                    !((b1 == '\'' || b1 == 0x2019) && iswalnum((wint_t) b2));
        wchar_t to = how == SX_CASE_UPPER || (how == SX_CASE_TITLE && first) ? (wchar_t) towupper((wint_t) ch)
                                                                           : (wchar_t) towlower((wint_t) ch);
        size_t m = wcrtomb(t + o, to, &out);
        if (m == (size_t) -1) {
            memset(&out, 0, sizeof out);
            memcpy(t + o, old + i, k);
            m = k;
        }
        o += m;
        i += k;
        b2 = b1, b1 = ch;
    }
    t[o] = 0;
    if (strcmp(t, old)) {
        const char *nl = strrchr(t, '\n');
        int end = nl ? (int) strlen(nl + 1) : c1 + (int) o;     /* a letter can get longer or shorter */
        int back = sel && (c->al > c->cl || (c->al == c->cl && c->ac > c->cc)), at = c->cc;
        grp_begin(c);
        grp_del(c, l1, c1, l2, c2);
        grp_ins(c, l1, c1, t);
        if (!sel) {                     /* the cursor stays where it was in the word */
            c->cl = c->al = l1;
            c->cc = c->ac = o == n ? at : end;
        } else if (back) {
            c->al = l2, c->ac = end, c->cl = l1, c->cc = c1;
        } else {
            c->al = l1, c->ac = c1, c->cl = l2, c->cc = end;
        }
        c->want = column(c, c->cl, c->cc);
        changed(c);
        follow(c);
    }
    free(t);
    free(old);
}

/* Alt+↑ / Alt+↓: the lines change places with the one above / below */
static void move_lines(Code *c, int down)
{
    int a, b;
    sel_blocks(c, &a, &b);
    if ((!down && a == 0) || (down && b + 1 >= c->n))
        return;
    int ka = c->al, kac = c->ac, kc = c->cl, kcc = c->cc;
    grp_begin(c);
    if (!down) {                        /* the line above goes below them */
        char *above = range_text(c, a - 1, 0, a - 1, c->len[a - 1]);
        grp_del(c, a - 1, 0, a, 0);
        size_t n = strlen(above);
        char *ins = malloc(n + 2);
        ins[0] = '\n';
        memcpy(ins + 1, above, n + 1);
        grp_ins(c, b - 1, c->len[b - 1], ins);
        free(ins);
        free(above);
        ka--, kc--;
    } else {                            /* the line below goes above them */
        char *below = range_text(c, b + 1, 0, b + 1, c->len[b + 1]);
        grp_del(c, b, c->len[b], b + 1, c->len[b + 1]);
        size_t n = strlen(below);
        char *ins = malloc(n + 2);
        memcpy(ins, below, n);
        ins[n] = '\n';
        ins[n + 1] = 0;
        grp_ins(c, a, 0, ins);
        free(ins);
        free(below);
        ka++, kc++;
    }
    if (ka >= c->n)                     /* the selection ended at the start of the text's last line */
        ka = c->n - 1, kac = c->len[ka];
    if (kc >= c->n)
        kc = c->n - 1, kcc = c->len[kc];
    c->al = ka, c->ac = kac < c->len[ka] ? kac : c->len[ka];
    c->cl = kc, c->cc = kcc < c->len[kc] ? kcc : c->len[kc];
    changed(c);
    follow(c);
}

/* one step of indentation, as Tab types it */
static void indent_unit(Code *c, char *out, size_t n)
{
    int k = c->spaces ? c->tab : 1;
    if ((size_t) k >= n)
        k = (int) n - 1;
    memset(out, c->spaces ? ' ' : '\t', (size_t) k);
    out[k] = 0;
}

/* the bracket at (or just before) the cursor and its partner; 0 when there's none */
static int bracket_pair(Code *c, int *l1, int *c1, int *l2, int *c2)
{
    static const char OPEN[] = "([{", CLOSE[] = ")]}";
    int l = c->cl, col = -1;
    if (c->cc < c->len[l] && strchr("()[]{}", c->line[l][c->cc]) && c->line[l][c->cc])
        col = c->cc;
    else if (c->cc > 0 && strchr("()[]{}", c->line[l][c->cc - 1]) && c->line[l][c->cc - 1])
        col = c->cc - 1;
    if (col < 0)
        return 0;
    char ch = c->line[l][col];
    const char *o = strchr(OPEN, ch);
    char want = o ? CLOSE[o - OPEN] : OPEN[strchr(CLOSE, ch) - CLOSE];
    int dir = o ? 1 : -1, depth = 0, steps = 0;
    int pl = l, pc = col;
    while (steps++ < 200000) {
        pc += dir;
        while (pc < 0 || pc >= c->len[pl]) {    /* on to the next / previous line */
            pl += dir;
            if (pl < 0 || pl >= c->n || (pl - l) * dir > 3000)
                return 0;
            pc = dir > 0 ? 0 : c->len[pl] - 1;
            if (c->len[pl] == 0)
                continue;
            break;
        }
        if (pc < 0 || pc >= c->len[pl])
            continue;
        char x = c->line[pl][pc];
        if (x == ch)
            depth++;
        else if (x == want) {
            if (!depth) {
                *l1 = l, *c1 = col, *l2 = pl, *c2 = pc;
                return 1;
            }
            depth--;
        }
    }
    return 0;
}

/* ---- the keys ---- */
static char *selected_text(SxWidget *w);

static void move_to(Code *c, int l, int col, int select)
{
    c->cl = l;
    c->cc = col;
    c->put_on = 0;
    if (!select)
        c->al = l, c->ac = col;
    else if (has_sel(c))                    /* mouse, Shift+keys, Ctrl+A: offered as the selection */
        sx_primary_claim(&c->base, selected_text);
    c->last_kind = 0;
    follow(c);
    sx_widget_redraw(&c->base);
}

static void delete_sel(Code *c)
{
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    do_delete(c, l1, c1, l2, c2, 0);
}

static void insert_here(Code *c, const char *s, int kind)
{
    if (has_sel(c)) {                   /* over a selection: one step, one Ctrl+Z brings it back */
        delete_sel(c);
        c->joined = 1;
    }
    do_insert(c, c->cl, c->cc, s, kind);
    c->joined = 0;
    follow(c);
}

static void indent_lines(Code *c, int out)
{
    if (c->readonly)
        return;
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    int whole = l2 > l1 && c2 == 0;
    if (whole)
        l2--;                               /* a selection ending at a line's start leaves that line */
    int seen = l2;                          /* the last one shown: a closed block goes along with all its lines */
    if (c->n_fold)
        l2 += c->fold[l2];
    c->group++;
    c->last_kind = -1;
    for (int l = l1; l <= l2; l++) {
        if (out) {
            int k = 0;
            if (c->line[l][0] == '\t')
                k = 1;
            else
                while (k < c->tab && k < c->len[l] && c->line[l][k] == ' ')
                    k++;
            if (k) {
                clear_redo(c);
                push(&c->undo, &c->n_undo, &c->cap_undo, (Op) { 0, l, 0, range_text(c, l, 0, l, k), c->group });
                raw_delete(c, l, 0, l, k);
            }
        } else if (c->len[l]) {
            char ind[64];
            int k = c->spaces ? c->tab : 1;
            memset(ind, c->spaces ? ' ' : '\t', (size_t) k);
            ind[k] = 0;
            int el, ec;
            clear_redo(c);
            push(&c->undo, &c->n_undo, &c->cap_undo, (Op) { 1, l, 0, strdup(ind), c->group });
            raw_insert(c, l, 0, ind, &el, &ec);
        }
    }
    c->al = l1, c->ac = 0;
    c->cl = seen, c->cc = c->len[seen];
    if (whole)                              /* it goes on ending there (l2 may be in a closed block) */
        c->cl = l2 + 1, c->cc = 0;
    changed(c);
}

static void copy_sel(Code *c)
{
    if (!has_sel(c)) {
        if (c->block_on)                /* a rectangle is shown: that is meant */
            sx_code_block_copy(&c->base, &c->block);
        return;
    }
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    char *s = range_text(c, l1, c1, l2, c2);
    sx_clip_set(c->base.win->app, s, 0);
    free(s);
}

static void cut_sel(Code *c)
{
    copy_sel(c);
    if (has_sel(c))
        delete_sel(c);
    else if (c->block_on)
        sx_code_block_delete(&c->base, &c->block);
}

/* the selection, for a middle click elsewhere (PRIMARY) */
static char *selected_text(SxWidget *w)
{
    Code *c = (Code *) w;
    if (!has_sel(c))
        return NULL;
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    return range_text(c, l1, c1, l2, c2);
}

static void pasted(const char *text, void *data);

/* a middle click: the selection goes in where it was clicked, whatever was selected stays text */
static void pasted_mid(const char *text, void *data)
{
    Code *c = data;
    if (!text)
        return;
    int l = c->mid_l < c->n ? c->mid_l : c->n - 1;
    int col = c->mid_c <= c->len[l] ? c->mid_c : c->len[l];
    char *t = strdup(text);                 /* the text may be our own: taken before anything moves */
    move_to(c, l, col, 0);
    c->want = column(c, c->cl, c->cc);
    pasted(t, c);
    free(t);
}

static void pasted(const char *text, void *data)
{
    Code *c = data;
    if (!text)
        return;
    /* \r\n from elsewhere: plain \n */
    char *t = strdup(text), *o = t;
    for (const char *p = text; *p; p++)
        if (*p != '\r')
            *o++ = *p;
    *o = 0;
    insert_here(c, t, 0);
    free(t);
}

static void pasted_any(const char *text, const char *block, void *data)
{
    if (block)
        sx_code_block_put(data, block, -1, 0);
    else
        pasted(text, data);
}

static int key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    Code *c = (Code *) w;
    int ctrl = state & ControlMask, shift = state & ShiftMask;
    if ((ks >= XK_Home && ks <= XK_End) || (ks >= XK_KP_Home && ks <= XK_KP_End) || (!ctrl && text && (unsigned char) *text >= 32))
        c->placed++;
    int r = rows(c);
    int take = *c->sug && c->sug_l == c->cl && c->sug_c == c->cc && !has_sel(c);
    char rest[sizeof c->sug];
    snprintf(rest, sizeof rest, "%s", c->sug);
    if (*c->sug) {                      /* any key: the suggestion goes (a typed one may bring the next) */
        c->sug[0] = 0;
        sx_widget_redraw(w);
    }
    if ((ks == XK_BackSpace || ks == XK_Delete || ks == XK_Return || ks == XK_KP_Enter ||
         (ctrl ? ks == XK_x || ks == XK_X || ks == XK_v || ks == XK_V
               : text && (unsigned char) *text >= 0x20 && *text != 0x7f)) && sel_opened(c))
        return 1;                       /* closed lines were in it: now they are seen, the next key does it */
    int takes = c->take_keys ? c->take_keys : SX_TAKE_RIGHT;
    if (((ks == XK_Right && takes & SX_TAKE_RIGHT) || (ks == XK_Tab && takes & SX_TAKE_TAB)) &&
        take && !shift && !ctrl && !(state & Mod1Mask) && !c->readonly) {
        insert_here(c, rest, 1);        /* the rest of the word, as if typed */
        c->want = column(c, c->cl, c->cc);
        return 1;
    }
    if ((state & Mod1Mask) && !ctrl && (ks == XK_Up || ks == XK_Down)) {   /* Alt+↑↓: the lines move */
        move_lines(c, ks == XK_Down);
        return 1;
    }
    if (!c->no_indent && text && (text[0] == '}' || text[0] == ')' || text[0] == ']') && !text[1] && !has_sel(c) &&
        indent_of(c, c->cl) == c->cc && c->cc > 0) {    /* a closer on an empty line: one step out */
        int k = c->line[c->cl][c->cc - 1] == '\t' ? 1 : c->tab;
        int n = 0;
        while (n < k && n < c->cc && c->line[c->cl][c->cc - 1 - n] == (k == 1 ? '\t' : ' '))
            n++;
        if (n)
            do_delete(c, c->cl, c->cc - n, c->cl, c->cc, 0);
    }
    switch (ks) {
    case XK_Left:
        if (has_sel(c) && !shift) {
            int l1, c1, l2, c2;
            sel_range(c, &l1, &c1, &l2, &c2);
            move_to(c, l1, c1, 0);
        } else if (ctrl) {
            int l = c->cl, i = c->cc;
            if (i == 0 && l > 0)
                l = shown_up(c, l), i = c->len[l];
            while (i > 0 && !word_ch((unsigned char) c->line[l][i - 1]))
                i--;
            while (i > 0 && word_ch((unsigned char) c->line[l][i - 1]))
                i--;
            move_to(c, l, i, shift);
        } else if (c->cc > 0) {
            move_to(c, c->cl, prev_char(c, c->cl, c->cc), shift);
        } else if (c->cl > 0) {
            int l = shown_up(c, c->cl);
            move_to(c, l, c->len[l], shift);
        }
        c->want = column(c, c->cl, c->cc);
        return 1;
    case XK_Right:
        if (has_sel(c) && !shift) {
            int l1, c1, l2, c2;
            sel_range(c, &l1, &c1, &l2, &c2);
            move_to(c, l2, c2, 0);
        } else if (ctrl) {
            int l = c->cl, i = c->cc;
            if (i == c->len[l] && shown_down(c, l) >= 0)
                l = shown_down(c, l), i = 0;
            while (i < c->len[l] && !word_ch((unsigned char) c->line[l][i]))
                i++;
            while (i < c->len[l] && word_ch((unsigned char) c->line[l][i]))
                i++;
            move_to(c, l, i, shift);
        } else if (c->cc < c->len[c->cl]) {
            move_to(c, c->cl, next_char(c, c->cl, c->cc), shift);
        } else if (shown_down(c, c->cl) >= 0) {
            move_to(c, shown_down(c, c->cl), 0, shift);
        }
        c->want = column(c, c->cl, c->cc);
        return 1;
    case XK_Up:
    case XK_Down:
    case XK_Page_Up:
    case XK_Page_Down: {
        int d = ks == XK_Up ? -1 : ks == XK_Down ? 1 : ks == XK_Page_Up ? -(r - 1) : r - 1;
        if (c->wrap && (ks == XK_Up || ks == XK_Down)) {   /* a row up or down, inside a long line too */
            int st[MAX_ROWS], n = row_starts(c, c->cl, st), row, x, l = c->cl, tr;
            col_row(st, n, column(c, c->cl, c->cc), &row, &x);
            x = c->want - st[row] >= 0 ? c->want - st[row] : x;     /* the column it wants, in its row */
            if (d < 0 && row > 0)
                tr = row - 1;
            else if (d > 0 && row < n - 1)
                tr = row + 1;
            else if (d < 0 && l > 0)
                l = shown_up(c, l), n = row_starts(c, l, st), tr = n - 1;
            else if (d > 0 && shown_down(c, l) >= 0)
                l = shown_down(c, l), n = row_starts(c, l, st), tr = 0;
            else
                return 1;
            int end = tr + 1 < n ? st[tr + 1] - 1 : 1 << 30, want = st[tr] + x;
            move_to(c, l, byte_at(c, l, want > end ? end : want), shift);
            c->want = st[tr] + x;
            return 1;
        }
        if (c->wrap) {                  /* a page of rows: the view and the cursor go down as far */
            int st[MAX_ROWS], n = row_starts(c, c->cl, st), row, x, all = all_rows(c);
            col_row(st, n, column(c, c->cl, c->cc), &row, &x);
            x = c->want - st[row] >= 0 ? c->want - st[row] : x;
            int at = row, to;
            for (int l = 0; l < c->cl; l++)
                at += line_rows(c, l);
            to = view_row(c) + d;
            if (to > all - r)
                to = all - r;
            view_to(c, to < 0 ? 0 : to);
            at += d;
            if (at >= all)
                at = all - 1;
            int l, tr;
            row_line(c, at, &l, &tr);
            n = row_starts(c, l, st);
            int end = tr + 1 < n ? st[tr + 1] - 1 : 1 << 30, want = st[tr] + x;
            move_to(c, l, byte_at(c, l, want > end ? end : want), shift);
            c->want = st[tr] + x;
            return 1;
        }
        int l = c->cl + d;
        if (l < 0)
            l = 0;
        if (l >= c->n)
            l = c->n - 1;
        if (c->n_fold) {                /* the lines shown count */
            l = c->cl;
            for (int k = d < 0 ? -d : d, to; k > 0 && (to = d < 0 ? shown_up(c, l) : shown_down(c, l)) >= 0; k--)
                l = to;
            if (ks == XK_Page_Up || ks == XK_Page_Down) {
                int to = view_row(c) + d, most = all_rows(c) - r;
                to = to > most ? most : to;
                view_to(c, to < 0 ? 0 : to);
            }
        } else if (ks == XK_Page_Up || ks == XK_Page_Down) {
            c->top_row = 0;
            c->top += d;
            if (c->top > c->n - r)
                c->top = c->n - r;
            if (c->top < 0)
                c->top = 0;
        }
        move_to(c, l, byte_at(c, l, c->want), shift);
        return 1;
    }
    case XK_Home:
        if (ctrl) {
            move_to(c, 0, 0, shift);
        } else {
            int k = 0;                      /* the first non-blank; then the very start */
            while (k < c->len[c->cl] && (c->line[c->cl][k] == ' ' || c->line[c->cl][k] == '\t'))
                k++;
            move_to(c, c->cl, c->cc == k ? 0 : k, shift);
        }
        c->want = column(c, c->cl, c->cc);
        return 1;
    case XK_End:
        if (ctrl)
            move_to(c, shown_at(c, c->n - 1), c->len[shown_at(c, c->n - 1)], shift);
        else
            move_to(c, c->cl, c->len[c->cl], shift);
        c->want = column(c, c->cl, c->cc);
        return 1;
    case XK_BackSpace:
        if (has_sel(c)) {
            delete_sel(c);
        } else if (c->cc > 0) {
            do_delete(c, c->cl, prev_char(c, c->cl, c->cc), c->cl, c->cc, 2);
        } else if (c->cl > 0) {
            int pl = c->cl - 1;
            do_delete(c, pl, c->len[pl], c->cl, 0, 2);
        }
        c->want = column(c, c->cl, c->cc);
        follow(c);
        return 1;
    case XK_Delete:
        if (has_sel(c))
            delete_sel(c);
        else if (c->cc < c->len[c->cl])
            do_delete(c, c->cl, c->cc, c->cl, next_char(c, c->cl, c->cc), 3);
        else if (c->cl + 1 < c->n)
            do_delete(c, c->cl, c->cc, c->cl + 1, 0, 3);
        follow(c);
        return 1;
    case XK_Return:
    case XK_KP_Enter: {
        if (c->no_indent) {
            insert_here(c, "\n", 0);
            c->want = column(c, c->cl, c->cc);
            return 1;
        }
        /* the new line starts as indented as this one */
        char ind[256] = "\n";
        int k = 0;
        while (k < c->len[c->cl] && k < 200 && (c->line[c->cl][k] == ' ' || c->line[c->cl][k] == '\t'))
            ind[1 + k] = c->line[c->cl][k], k++;
        ind[1 + k] = 0;
        /* after { ( [ (or Python's :) one step further in; between {} the } goes to a line of its own */
        int b = c->cc;
        while (b > 0 && (c->line[c->cl][b - 1] == ' ' || c->line[c->cl][b - 1] == '\t'))
            b--;
        char last = b > 0 ? c->line[c->cl][b - 1] : 0, next = c->cc < c->len[c->cl] ? c->line[c->cl][c->cc] : 0;
        if (!has_sel(c) && (strchr("{([", last) && last ? 1 : (c->lang == L_PYTHON && last == ':'))) {
            char unit[20], more[512];
            indent_unit(c, unit, sizeof unit);
            int closer = (last == '{' && next == '}') || (last == '(' && next == ')') || (last == '[' && next == ']');
            snprintf(more, sizeof more, "%.240s%.30s%.240s", ind, unit, closer ? ind : "");   /* indentation: never that deep */
            int at_l = c->cl;
            insert_here(c, more, 0);
            if (closer) {               /* the cursor on the middle line, the closer below */
                c->cl = c->al = at_l + 1;
                c->cc = c->ac = c->len[c->cl];
            }
        } else {
            insert_here(c, ind, 0);
        }
        c->want = column(c, c->cl, c->cc);
        return 1;
    }
    case XK_Tab:
    case XK_ISO_Left_Tab:
        if (has_sel(c) && c->al != c->cl) {
            indent_lines(c, ks == XK_ISO_Left_Tab || shift);
        } else if (ks == XK_ISO_Left_Tab || shift) {
            int a = c->al;
            c->al = c->cl;
            indent_lines(c, 1);
            (void) a;
        } else if (c->spaces) {
            char sp[64];
            int col = column(c, c->cl, c->cc), k = c->tab - col % c->tab;
            memset(sp, ' ', (size_t) k);
            sp[k] = 0;
            insert_here(c, sp, 1);
        } else {
            insert_here(c, "\t", 1);
        }
        c->want = column(c, c->cl, c->cc);
        return 1;
    }
    if (ctrl) {
        switch (ks) {
        case XK_a:
        case XK_A:
            c->al = 0, c->ac = 0;
            move_to(c, c->n - 1, c->len[c->n - 1], 1);
            return 1;
        case XK_c:
        case XK_C:
            copy_sel(c);
            return 1;
        case XK_x:
        case XK_X:
            cut_sel(c);
            follow(c);
            return 1;
        case XK_v:
        case XK_V:
            sx_clip_get_block(w->win->app, pasted_any, c);
            return 1;
        case XK_z:
        case XK_Z:
            undo_redo(c, shift);
            follow(c);
            return 1;
        case XK_y:
        case XK_Y:
            undo_redo(c, 1);
            follow(c);
            return 1;
        }
        if (c->no_commands)                 /* the program has its own keys for these (slynxedit: they can be set) */
            return 0;
        switch (ks) {
        case XK_slash:
        case XK_KP_Divide:
        case XK_numbersign:                 /* Ctrl+# too (Ctrl+/ is Ctrl+Shift+7 on German keyboards) */
            toggle_comment(c);
            follow(c);
            return 1;
        case XK_d:
        case XK_D:
            duplicate_lines(c);
            return 1;
        }
        return 0;                           /* Ctrl+S, Ctrl+F …: the program's */
    }
    if (text && *text && (unsigned char) text[0] >= 0x20 && text[0] != 0x7f) {
        insert_here(c, text, 1);
        c->want = column(c, c->cl, c->cc);
        suggest_now(c);
        return 1;
    }
    return 0;
}

/* ---- the mouse ---- */
static void place_at(Code *c, int x, int y, int *l, int *col)
{
    int dy = 0;
    if (c->lh > 0)
        dy = y >= 0 ? y / c->lh : -((-y + c->lh - 1) / c->lh);
    if (c->wrap || c->n_fold) {         /* which line's which row */
        int row = dy + c->top_row, ln = c->top, st[MAX_ROWS], n;
        while (ln > 0 && row < 0)
            row += line_rows(c, --ln);
        if (row < 0)
            row = 0;
        while (ln < c->n - 1 && row >= line_rows(c, ln))
            row -= line_rows(c, ln++);
        if (hidden(c, ln))
            ln = shown_at(c, ln), row = 1 << 30;
        *l = ln;
        if (!c->wrap) {
            int at = (x - gutter(c) + c->left + c->cw / 2) / (c->cw ? c->cw : 1);
            *col = byte_at(c, ln, at < 0 ? 0 : at);
            return;
        }
        n = row_starts(c, ln, st);
        if (row >= n)
            row = n - 1;
        if (row < 0)
            row = 0;
        int xc = (x - gutter(c) + c->cw / 2) / (c->cw ? c->cw : 1);
        if (xc < 0)
            xc = 0;
        int end = row + 1 < n ? st[row + 1] - 1 : 1 << 30;   /* not past its row's end */
        int want = st[row] + xc;
        *col = byte_at(c, ln, want > end ? end : want);
        return;
    }
    *l = c->top + dy;
    if (*l >= c->n)
        *l = c->n - 1;
    if (*l < 0)
        *l = 0;
    int want = (x - gutter(c) + c->left + c->cw / 2) / (c->cw ? c->cw : 1);
    *col = byte_at(c, *l, want < 0 ? 0 : want);
}

/* ---- the right click: the usual edit menu, each with its key on the right ---- */
enum { EM_UNDO, EM_REDO, EM_CUT, EM_COPY, EM_PASTE, EM_ALL };
static Code *EDIT_FOR;                  /* the one whose menu is open (one menu at a time) */

static void edit_item(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    Code *c = EDIT_FOR;
    if (!c)
        return;
    switch ((int) (long) data) {
    case EM_UNDO:
    case EM_REDO:
        undo_redo(c, (int) (long) data == EM_REDO);
        break;
    case EM_CUT:
        if (sel_opened(c))
            return;
        cut_sel(c);
        break;
    case EM_COPY:
        copy_sel(c);
        return;
    case EM_PASTE:
        if (sel_opened(c))
            return;
        sx_clip_get_block(c->base.win->app, pasted_any, c);
        return;
    case EM_ALL:
        c->al = 0, c->ac = 0;
        move_to(c, c->n - 1, c->len[c->n - 1], 1);
        break;
    }
    c->want = column(c, c->cl, c->cc);
    follow(c);
}

static void edit_done(SxMenu *m, void *data)
{
    (void) data;
    sx_menu_free(m);
}

/* a right click outside the selection puts the cursor there first (Paste goes where you clicked);
 * inside it, the selection stays for Cut and Copy */
static void edit_menu(Code *c, int x, int y)
{
    int l, col;
    place_at(c, x, y, &l, &col);
    int l1 = c->al, c1 = c->ac, l2 = c->cl, c2 = c->cc;
    if (l1 > l2 || (l1 == l2 && c1 > c2)) {
        int t = l1; l1 = l2; l2 = t;
        t = c1; c1 = c2; c2 = t;
    }
    int inside = has_sel(c) && (l > l1 || (l == l1 && col >= c1)) && (l < l2 || (l == l2 && col <= c2));
    if (!inside) {
        move_to(c, l, col, 0);
        c->want = column(c, c->cl, c->cc);
    }
    sx_window_focus(c->base.win, &c->base);
    EDIT_FOR = c;
    SxMenu *m = sx_menu_new(c->base.win->app);
    if (c->on_menu && c->on_menu(&c->base, m, l, c->menu_data))
        sx_menu_add_separator(m);
    if (!c->readonly) {
        sx_menu_add(m, _("Undo\tCtrl+Z"), edit_item, (void *) (long) EM_UNDO);
        if (!c->n_undo)
            sx_menu_disable(m, sx_menu_count(m) - 1);
        sx_menu_add(m, _("Redo\tCtrl+Y"), edit_item, (void *) (long) EM_REDO);
        if (!c->n_redo)
            sx_menu_disable(m, sx_menu_count(m) - 1);
        sx_menu_add_separator(m);
        sx_menu_add(m, _("Cut\tCtrl+X"), edit_item, (void *) (long) EM_CUT);
        if (!has_sel(c) && !c->block_on)
            sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add(m, _("Copy\tCtrl+C"), edit_item, (void *) (long) EM_COPY);
    if (!has_sel(c) && !c->block_on)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    if (!c->readonly)
        sx_menu_add(m, _("Paste\tCtrl+V"), edit_item, (void *) (long) EM_PASTE);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Select all\tCtrl+A"), edit_item, (void *) (long) EM_ALL);
    sx_menu_on_done(m, edit_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* the column at x, for a rectangle: also where line l is too short to reach it. A wrapped line: the one of its byte
 * col, x says nothing there */
static int mouse_column(Code *c, int l, int col, int x)
{
    if (c->wrap && line_rows(c, l) > 1)
        return column(c, l, col);
    int at = (x - gutter(c) + c->left + c->cw / 2) / (c->cw ? c->cw : 1);
    if (at < 0)
        at = 0;
    return at > column(c, l, c->len[l]) ? at : column(c, l, byte_at(c, l, at));
}

static void press(SxWidget *w, int x, int y, int button)
{
    Code *c = (Code *) w;
    c->sug[0] = 0;
    if (button == 3) {
        if (!(sb_shown(c) && x >= w->w - sb_width(w)))
            edit_menu(c, x, y);
        return;
    }
    if (button == 2) {                      /* middle click: the selection (PRIMARY) goes in here */
        if (sb_shown(c) && x >= w->w - sb_width(w))
            return;
        place_at(c, x, y, &c->mid_l, &c->mid_c);
        sx_window_focus(w->win, w);
        sx_primary_get(w->win->app, pasted_mid, c);   /* the text first: it may be our own selection */
        return;
    }
    if (button != 1)
        return;
    if (sb_shown(c) && x >= w->w - sb_width(w)) {   /* the scroll bar */
        int ty, th;
        sb_thumb(c, &ty, &th);
        c->sb_drag = 1;
        c->sb_grab = y >= ty && y < ty + th ? y - ty : th / 2;   /* beside it: it jumps there */
        sb_to(c, y - c->sb_grab);
        sx_widget_redraw(w);
        return;
    }
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (now.tv_sec - c->last_click.tv_sec) * 1000 + (now.tv_usec - c->last_click.tv_usec) / 1000;
    c->clicks = ms < 400 ? c->clicks % 3 + 1 : 1;
    c->last_click = now;
    c->placed++;
    int l, col;
    place_at(c, x, y, &l, &col);
    sx_window_focus(w->win, w);
    if (c->folding && l < c->n && y >= 0) {     /* the triangle; or the … after a closed block's first line */
        int g = gutter(c), tri = x >= g - 2 * c->cw && x < g - c->cw / 2, ly = 0, st2[MAX_ROWS], n2 = 1, rr = 0, rx2 = 0;
        for (int i = c->top; i < l; i++)
            ly += line_rows(c, i);
        ly -= c->top_row;               /* the row line l begins at */
        int row = c->lh ? y / c->lh - ly : 0, end = column(c, l, c->len[l]);
        if (c->wrap)
            n2 = row_starts(c, l, st2);
        else
            st2[0] = 0;
        col_row(st2, n2, end, &rr, &rx2);
        int ex = g - c->left + rx2 * c->cw;
        find_blocks(c);
        if ((tri && row == 0 && (c->fold[l] || (c->blk_ok && c->blk[l]))) ||
            (c->fold[l] && row == rr && x > ex + c->cw / 2 && x < ex + 5 * c->cw)) {
            c->clicks = 0;
            fold_toggle(c, l);
            return;
        }
    }
    if (c->clicks == 2) {                   /* a word */
        int a = col, b = col;
        while (a > 0 && word_ch((unsigned char) c->line[l][a - 1]))
            a--;
        while (b < c->len[l] && word_ch((unsigned char) c->line[l][b]))
            b++;
        c->al = l, c->ac = a;
        move_to(c, l, b, 1);
    } else if (c->clicks == 3) {            /* the line */
        c->al = l, c->ac = 0;
        if (shown_down(c, l) >= 0)      /* a closed block: all of it */
            move_to(c, shown_down(c, l), 0, 1);
        else
            move_to(c, l, c->len[l], 1);
    } else {
        int shift = 0;
        Window r, ch;
        int rx, ry, wx, wy;
        unsigned mask = 0;
        XQueryPointer(w->win->app->dpy, w->win->win, &r, &ch, &rx, &ry, &wx, &wy, &mask);
        shift = (mask & ShiftMask) != 0;
        int left = c->left;
        move_to(c, l, col, shift);
        if (c->block_on)                /* a rectangle may begin beside a short line: the view stays */
            c->left = left;
        c->pick_a = shift ? -1 : mouse_column(c, l, col, x);
        sx_drag_repeat(w, 0, w->h);
    }
    c->want = column(c, c->cl, c->cc);
}

static void drag(SxWidget *w, int x, int y)
{
    Code *c = (Code *) w;
    if (c->sb_drag) {
        sb_to(c, y - c->sb_grab);
        return;
    }
    if (c->clicks != 1)
        return;
    int l, col, left = c->left;
    place_at(c, x, y, &l, &col);
    move_to(c, l, col, 1);
    c->want = column(c, c->cl, c->cc);
    if (c->block_on && !c->wrap) {      /* sideways it's the mouse that moves the view, at the edges, not the cursor: */
        int a = column(c, c->al, c->len[c->al]), b = column(c, l, c->len[l]), far = (a > b ? a : b) * c->cw;
        int right = w->w - sb_width(w);     /* that one stops where a short line ends */
        c->left = left;
        if (x >= right && left + right - gutter(c) < far)
            c->left += 2 * c->cw;
        else if (x < gutter(c))
            c->left = left > 2 * c->cw ? left - 2 * c->cw : 0;
    }
    if (c->on_pick) {
        c->picking = 1;
        c->pick_b = mouse_column(c, l, col, x);
        c->on_pick(w, c->pick_data);
    }
}

static void release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    Code *c = (Code *) w;
    sx_drag_repeat_stop(w);
    if (c->sb_drag) {
        c->sb_drag = 0;
        sx_widget_redraw(w);
    } else if (c->on_pick && (c->picking || has_sel(c))) {
        SxCodeBlock b;
        int drawn = sx_code_block_sel(w, &b);       /* 0: a click, the mouse moved a little */
        c->on_pick(w, c->pick_data);
        if (c->block_on) {              /* the rectangle is what's meant, not the text between its corners */
            c->cl = c->al, c->cc = c->ac;
            if (drawn) {                /* its first corner, whichever way it was drawn: Ctrl+V goes in there */
                c->cl = c->al = c->block.l1 < c->n ? c->block.l1 : c->n - 1;
                c->cc = c->ac = byte_at(c, c->cl, c->block.c1);
                c->put_on = 1, c->put_l = c->cl, c->put_at = c->cc, c->put_c = c->block.c1;
            }
            c->want = column(c, c->cl, c->cc);
        }
        sx_widget_redraw(w);
    }
    c->picking = 0;
}

static int scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Code *c = (Code *) w;
    int was = view_row(c), to = was + dir * 3, n = all_rows(c);
    if (to > n - rows(c) / 2)
        to = n - rows(c) / 2;
    if (to < 0)
        to = 0;
    view_to(c, to);
    sx_widget_redraw(w);
    return to != was;
}

static void size(SxWidget *w, int *width, int *height)
{
    Code *c = (Code *) w;
    *width = 80 * c->cw;
    *height = 20 * c->lh;
}

static void destroy(SxWidget *w)
{
    Code *c = (Code *) w;
    if (EDIT_FOR == c)                      /* its menu still open: it chooses nothing now */
        EDIT_FOR = NULL;
    free(c->marks);
    sx_primary_release(w);                  /* also a paste still on its way here goes nowhere */
    for (int i = 0; i < c->n; i++)
        free(c->line[i]);
    free(c->line);
    free(c->len);
    free(c->cap);
    free(c->state);
    free(c->fold);
    free(c->hid);
    free(c->blk);
    for (int i = 0; i < c->n_undo; i++)
        free(c->undo[i].text);
    for (int i = 0; i < c->n_redo; i++)
        free(c->redo[i].text);
    free(c->undo);
    free(c->redo);
}

/* the same, and then sx_code_on_scroll's callback when the view moved (not for sx_code_set_top) */
static void moved(Code *c, int top, int row)
{
    if (c->on_scroll && (c->top != top || c->top_row != row))
        c->on_scroll(&c->base, c->scroll_data);
}

static int key_m(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    Code *c = (Code *) w;
    int t = c->top, r = c->top_row, done = key(w, ks, text, state);
    moved(c, t, r);
    return done;
}

static void press_m(SxWidget *w, int x, int y, int button)
{
    Code *c = (Code *) w;
    int t = c->top, r = c->top_row;
    press(w, x, y, button);
    moved(c, t, r);
}

static void drag_m(SxWidget *w, int x, int y)
{
    Code *c = (Code *) w;
    int t = c->top, r = c->top_row;
    drag(w, x, y);
    moved(c, t, r);
}

static void release_m(SxWidget *w, int x, int y, int inside)
{
    Code *c = (Code *) w;
    int t = c->top, r = c->top_row;
    release(w, x, y, inside);
    moved(c, t, r);
}

static int scroll_m(SxWidget *w, int x, int y, int dir)
{
    Code *c = (Code *) w;
    int t = c->top, r = c->top_row, done = scroll(w, x, y, dir);
    moved(c, t, r);
    return done;
}

static int types(SxWidget *w)
{
    return !((Code *) w)->readonly;
}

static const SxClass CODE = { .name = "code", .types = types, .paint = paint, .size = size, .press = press_m, .drag = drag_m,
                              .release = release_m, .key = key_m, .destroy = destroy, .scroll = scroll_m, .swipe = 1 };

/* ---- the program's side ---- */
SxWidget *sx_code_new(SxWindow *win)
{
    Code *c = calloc(1, sizeof *c);
    if (c)
        c->cur_mark = -1;               /* no mark is the current one */
    c->base.cls = &CODE;
    c->base.visible = 1;
    c->base.focusable = 1;
    SxApp *a = win->app;
    const char *mono = sx_theme_get("font-mono");
    c->fonts_seen = a->fonts_serial;
    c->font = sx_font_open(a, mono && *mono ? mono : "monospace:size=11");
    if (!c->font)
        c->font = a->font;
    c->cw = sx_text_measure(a, c->font, "M", 1);
    if (c->cw < 1)
        c->cw = 8;
    c->lh = c->font->height + sx_pt(a, 1.5);
    c->tab = 4;
    c->spaces = 1;
    reserve(c, 1);
    c->n = 1;
    off_new(c, 0);
    c->line[0] = NULL;
    c->cap[0] = 0;
    line_room(c, 0, 0);
    c->line[0][0] = 0;
    c->len[0] = 0;
    sx_window_add(win, &c->base);
    return &c->base;
}

void sx_code_set(SxWidget *w, const char *text)
{
    Code *c = (Code *) w;
    c->sug[0] = 0;
    c->n_marks = 0;                     /* a new text: its marks are set anew */
    c->cur_mark = -1;
    for (int i = 0; i < c->n; i++)
        free(c->line[i]);
    memset(c->fold, 0, sizeof *c->fold * (size_t) c->max);
    c->n_fold = c->blk_ok = 0;
    c->n = 0;
    off_new(c, 0);
    int lines = 1;
    for (const char *p = text; *p; p++)
        lines += *p == '\n';
    reserve(c, lines);
    const char *p = text;
    for (;;) {
        const char *nl = strchr(p, '\n');
        int k = nl ? (int) (nl - p) : (int) strlen(p);
        if (k && p[k - 1] == '\r')
            k--;
        c->line[c->n] = NULL;
        c->cap[c->n] = 0;
        set_line(c, c->n, p, k);
        c->n++;
        if (!nl)
            break;
        p = nl + 1;
    }
    for (int i = 0; i < c->n_undo; i++)
        free(c->undo[i].text);
    c->n_undo = 0;
    clear_redo(c);
    c->cl = c->cc = c->al = c->ac = c->top = c->top_row = c->left = c->want = 0;
    c->put_on = 0;
    c->state_ok = 0;
    c->modified = 0;
    c->saved_at = 0;                    /* as read: this is how it is on the disk */
    sx_widget_redraw(w);
}

/* the text anew (changed on the disk by someone else): the cursor and the view stay where they were,
 * as near as the new text allows */
void sx_code_reload(SxWidget *w, const char *text)
{
    Code *c = (Code *) w;
    int cl = c->cl, cc = c->cc, top = c->top, left = c->left;
    sx_code_set(w, text);
    c->cl = cl < c->n ? cl : c->n - 1;
    c->cc = cc < c->len[c->cl] ? cc : c->len[c->cl];
    while (c->cc > 0 && ((unsigned char) c->line[c->cl][c->cc] & 0xc0) == 0x80)
        c->cc--;                            /* the start of a character */
    c->al = c->cl, c->ac = c->cc;
    c->top = top < c->n ? top : 0;
    c->top_row = 0;
    c->left = left;
    c->want = column(c, c->cl, c->cc);
    sx_widget_redraw(w);
}

char *sx_code_get(SxWidget *w)
{
    Code *c = (Code *) w;
    return range_text(c, 0, 0, c->n - 1, c->len[c->n - 1]);
}

void sx_code_lang(SxWidget *w, const char *filename)
{
    Code *c = (Code *) w;
    const char *b = strrchr(filename, '/') ? strrchr(filename, '/') + 1 : filename, *e = strrchr(b, '.');
    static const struct { const char *ext; int lang; } BY[] = {
        { "c", L_C }, { "h", L_C }, { "cc", L_C }, { "cpp", L_C }, { "hpp", L_C },
        { "sh", L_SHELL }, { "bash", L_SHELL }, { "zsh", L_SHELL }, { "py", L_PYTHON }, { "php", L_PHP },
        { "js", L_JS }, { "mjs", L_JS }, { "ts", L_JS }, { "json", L_JSON }, { "css", L_CSS },
        { "html", L_HTML }, { "htm", L_HTML }, { "xml", L_HTML }, { "svg", L_HTML }, { "lua", L_LUA },
        { "md", L_MARKDOWN }, { "diff", L_DIFF }, { "patch", L_DIFF }, { "conf", L_CONF }, { "ini", L_CONF }, { "toml", L_CONF }, { "cfg", L_CONF },
        { "build", L_PYTHON }, { "txt", L_NONE },
        { "SlackBuild", L_SHELL }, { "info", L_SHELL }, { "pl", L_PERL }, { "pm", L_PERL }, { "yml", L_YAML },
        { "bbcode", L_BBCODE },
        { "yaml", L_YAML }, { "sql", L_SQL }, { "rs", L_RUST }, { "go", L_GO }, { "tsx", L_JS }, { "jsx", L_JS },
    };
    c->lang = L_NONE;
    for (size_t i = 0; e && i < sizeof BY / sizeof BY[0]; i++)
        if (!strcasecmp(e + 1, BY[i].ext))
            c->lang = BY[i].lang;
    if (!e && (!strncmp(b, "rc.", 3) || !strcmp(b, "Makefile")))
        c->lang = L_SHELL;
    if (!strcmp(b, "meson.build"))
        c->lang = L_PYTHON;
    if (!strcmp(b, "slack-desc") || !strcmp(b, "doinst.sh") || !strcmp(b, "douninst.sh") || !strcmp(b, "PKGBUILD"))
        c->lang = L_SHELL;              /* Slackware's (and Arch's) package files are shell */
    /* a script without an ending: its first line says */
    if (c->lang == L_NONE && c->n && !strncmp(c->line[0], "#!", 2))
        c->lang = strstr(c->line[0], "python") ? L_PYTHON : strstr(c->line[0], "php") ? L_PHP
                : strstr(c->line[0], "perl") ? L_PERL : strstr(c->line[0], "lua") ? L_LUA : L_SHELL;
    c->blk_ok = 0;
    c->state_ok = 0;
    sx_widget_redraw(w);
}

int sx_code_modified(SxWidget *w)
{
    Code *c = (Code *) w;               /* undone back to how it was saved: not changed */
    return c->modified && c->n_undo != c->saved_at;
}

void sx_code_saved(SxWidget *w)
{
    ((Code *) w)->modified = 0;
    ((Code *) w)->saved_at = ((Code *) w)->n_undo;
}

void sx_code_tabs(SxWidget *w, int width, int spaces)
{
    Code *c = (Code *) w;
    c->tab = width > 0 && width <= 16 ? width : 4;
    c->blk_ok = 0;
    c->spaces = spaces;
    sx_widget_redraw(w);
}

void sx_code_cursor(SxWidget *w, int *line, int *col)
{
    Code *c = (Code *) w;
    *line = c->cl + 1;
    *col = column(c, c->cl, c->cc) + 1;
}

int sx_code_top(SxWidget *w)
{
    return ((Code *) w)->top + 1;
}

void sx_code_set_top(SxWidget *w, int line)
{
    Code *c = (Code *) w;
    int top = line - 1, most = c->wrap ? c->n - 1 : c->n - rows(c) / 2;   /* as far as the wheel goes */
    if (top > most)
        top = most;
    if (top < 0)
        top = 0;
    top = shown_at(c, top);
    if (top == c->top && !c->top_row)
        return;
    c->top = top;
    c->top_row = 0;
    sx_widget_redraw(w);
}

void sx_code_on_scroll(SxWidget *w, SxCallback fn, void *data)
{
    Code *c = (Code *) w;
    c->on_scroll = fn;
    c->scroll_data = data;
}

void sx_code_goto(SxWidget *w, int line)
{
    Code *c = (Code *) w;
    if (line < 1)
        line = 1;
    if (line > c->n)
        line = c->n;
    move_to(c, line - 1, 0, 0);
    a_third_down(c);
    c->want = 0;
}

/* ---- find and replace (find.c says what matches) ---- */
typedef struct { char *s; size_t n, cap; } Text;

static void buf_add(Text *b, const char *s, size_t k)
{
    if (b->n + k + 1 > b->cap) {
        size_t cap = (b->n + k + 1) * 2;
        char *more = realloc(b->s, cap);
        if (!more)
            return;
        b->s = more, b->cap = cap;
    }
    memcpy(b->s + b->n, s, k);
    b->n += k;
    b->s[b->n] = 0;
}

int sx_code_range(SxWidget *w, SxCodeRange *r)
{
    sel_range((Code *) w, &r->l1, &r->c1, &r->l2, &r->c2);
    return r->l2 > r->l1;
}

/* in as it is, or all of the text; never past its end */
static SxCodeRange range_of(Code *c, const SxCodeRange *in)
{
    SxCodeRange r = in ? *in : (SxCodeRange) { 0, 0, c->n - 1, c->len[c->n - 1] };
    if (r.l2 >= c->n)
        r.l2 = c->n - 1, r.c2 = c->len[r.l2];
    if (r.l1 > r.l2)
        r.l1 = r.l2, r.c1 = 0;
    return r;
}

/* line l's part of r */
static void part_of(Code *c, const SxCodeRange *r, int l, int *lo, int *hi)
{
    *lo = l == r->l1 ? r->c1 : 0;
    *hi = l == r->l2 && r->c2 < c->len[l] ? r->c2 : c->len[l];
    if (*lo > c->len[l])
        *lo = c->len[l];
}

/* one that can be selected in line l between lo and hi: the first, or (back) the last */
static int line_find(Code *c, SxFind *f, int l, int lo, int hi, int back, int *a, int *b)
{
    int got = 0, x, y;
    while (lo <= hi && sx_find_in(f, c->line[l], c->len[l], lo, hi, &x, &y)) {
        if (y > x) {
            *a = x, *b = y, got = 1;
            if (!back)
                return 1;
        }
        lo = y > x ? y : next_char(c, l, y);    /* nothing at all found there (x*): one further */
        if (y == x && y >= c->len[l])
            break;
    }
    return got;
}

static void find_show(Code *c, int l, int a, int b)
{
    int was = c->top;
    c->al = l, c->ac = a;
    move_to(c, l, b, 1);
    if (c->cl < was || c->cl >= was + rows(c)) {
        a_third_down(c);
        follow(c);                      /* wrapping: the found text really in view */
    }
}

int sx_code_find(SxWidget *w, SxFind *f, const SxCodeRange *in, int back, int wrap)
{
    Code *c = (Code *) w;
    SxCodeRange r = range_of(c, in);
    int l1, c1, l2, c2, a, b, lo, hi, n = r.l2 - r.l1 + 1;
    sel_range(c, &l1, &c1, &l2, &c2);
    int l = back ? l1 : l2, at = back ? c1 : c2;
    if (l < r.l1 || (l == r.l1 && at < r.c1))       /* the cursor is outside: from the nearer end */
        l = back ? r.l2 : r.l1, at = back ? r.c2 : r.c1;
    else if (l > r.l2 || (l == r.l2 && at > r.c2))
        l = back ? r.l2 : r.l1, at = back ? r.c2 : r.c1;
    for (int k = 0; k <= n; k++) {      /* the first line twice: from the cursor on, and at last up to there */
        int x = back ? l - k : l + k;
        if (x < r.l1 || x > r.l2) {
            if (!wrap)
                return 0;
            x += x < r.l1 ? n : -n;
        }
        part_of(c, &r, x, &lo, &hi);
        if (!k && back)
            hi = at < hi ? at : hi;
        else if (!k)
            lo = at > lo ? at : lo;
        if (line_find(c, f, x, lo, hi, back, &a, &b)) {
            find_show(c, x, a, b);
            return 1;
        }
        if (k == n - 1 && !wrap)
            return 0;
    }
    return 0;
}

int sx_code_find_edge(SxWidget *w, SxFind *f, int back)
{
    Code *c = (Code *) w;
    int a, b;
    for (int k = 0; k < c->n; k++) {
        int l = back ? c->n - 1 - k : k;
        if (line_find(c, f, l, 0, c->len[l], back, &a, &b)) {
            find_show(c, l, a, b);
            return 1;
        }
    }
    return 0;
}

int sx_code_replace(SxWidget *w, SxFind *f, const char *repl)
{
    Code *c = (Code *) w;
    int l1, c1, l2, c2, a, b;
    sel_range(c, &l1, &c1, &l2, &c2);
    if (c->readonly || !has_sel(c) || l1 != l2 || !sx_find_in(f, c->line[l1], c->len[l1], c1, c->len[l1], &a, &b) ||
        a != c1 || b != c2)
        return 0;
    char *put = sx_find_put(f, c->line[l1], repl);
    if (!put)
        return 0;
    c->last_kind = 0;
    do_delete(c, l1, c1, l2, c2, 98);
    do_insert(c, c->cl, c->cc, put, 98);
    c->last_kind = 0;
    free(put);
    return 1;
}

/* every one, one undo step; from the last line up, so a new line put in moves nothing still to come */
int sx_code_replace_all(SxWidget *w, SxFind *f, const char *repl, SxCodeRange *in)
{
    Code *c = (Code *) w;
    SxCodeRange r = range_of(c, in);
    int n = 0;
    if (c->readonly)
        return 0;
    for (int l = r.l2; l >= r.l1; l--) {
        int lo, hi, a, b, from = -1, to = 0, done = -1, more = 0;
        Text o = { 0 };
        part_of(c, &r, l, &lo, &hi);
        for (int at = lo; at <= hi && sx_find_in(f, c->line[l], c->len[l], at, hi, &a, &b);) {
            if (a == b && a == done) {  /* nothing at all, right behind the one before: that was it */
                if (a >= hi)
                    break;
                at = next_char(c, l, a);
                done = -1;
                continue;
            }
            char *put = sx_find_put(f, c->line[l], repl);
            if (from < 0)
                from = a, to = a;
            buf_add(&o, c->line[l] + to, (size_t) (a - to));
            buf_add(&o, put ? put : "", put ? strlen(put) : 0);
            free(put);
            to = done = b;
            more++;
            if (a == b) {
                if (b >= hi)
                    break;
                at = next_char(c, l, b);
            } else {
                at = b;
            }
        }
        if (!more)
            continue;
        if (!n)
            grp_begin(c);
        n += more;
        int el = l, ec = from;
        grp_del(c, l, from, l, to);
        if (o.n) {
            end_of(l, from, o.s, &el, &ec);
            grp_ins(c, l, from, o.s);
        }
        if (l == r.l2)
            r.c2 += ec - to, r.l2 = el;
        else
            r.l2 += el - l;
        free(o.s);
    }
    if (n) {
        if (in)
            *in = r;
        c->cl = c->cl < c->n ? c->cl : c->n - 1;
        c->cc = c->cc < c->len[c->cl] ? c->cc : c->len[c->cl];
        while (c->cc > 0 && ((unsigned char) c->line[c->cl][c->cc] & 0xc0) == 0x80)
            c->cc--;                    /* the start of a character */
        c->al = c->cl, c->ac = c->cc;
        c->want = column(c, c->cl, c->cc);
        changed(c);
        follow(c);
    }
    return n;
}

/* each: called once for a line with one in it (NULL: only counted); how many there are, as All would replace them */
int sx_code_hits(SxWidget *w, SxFind *f, const SxCodeRange *in, void (*each)(int line, const char *text, void *d), void *d)
{
    Code *c = (Code *) w;
    SxCodeRange r = range_of(c, in);
    int n = 0;
    for (int l = r.l1; l <= r.l2; l++) {
        int lo, hi, a, b, here = 0, done = -1;
        part_of(c, &r, l, &lo, &hi);
        for (int at = lo; at <= hi && sx_find_in(f, c->line[l], c->len[l], at, hi, &a, &b);) {
            int again = a == b && a == done;
            here += !again;
            done = again ? -1 : b;
            if (a == b && b >= hi)
                break;
            at = a == b ? next_char(c, l, b) : b;
        }
        if (here && each)
            each(l + 1, c->line[l], d);
        n += here;
    }
    return n;
}

/* bytes from … to of its text replaced by text (one undo step; marks move along) */
/* ---- a rectangle (SxCodeBlock) ---- */
void sx_code_block(SxWidget *w, const SxCodeBlock *b)
{
    Code *c = (Code *) w;
    if (!b && !c->block_on)
        return;
    if (b && c->block_on && !memcmp(b, &c->block, sizeof *b))
        return;
    c->block_on = b != NULL;
    if (b)
        c->block = *b;
    sx_widget_redraw(w);
}

unsigned sx_code_placed(SxWidget *w)
{
    return ((Code *) w)->placed;
}

void sx_code_on_pick(SxWidget *w, SxCallback fn, void *data)
{
    ((Code *) w)->on_pick = fn, ((Code *) w)->pick_data = data;
}

int sx_code_block_sel(SxWidget *w, SxCodeBlock *b)
{
    Code *c = (Code *) w;
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    int a = column(c, l1, c1), z = column(c, l2, c2), any = has_sel(c);
    if (c->picking && c->pick_a >= 0) {
        a = c->pick_a, z = c->pick_b;
        any = a != z || l1 != l2;
    } else if (any && !c1 && ((l2 > l1 && !c2) || (c->clicks == 3 && l1 == l2 && l2 == c->n - 1 && c2 == c->len[l2]))) {
        *b = (SxCodeBlock) { l1, l2 > l1 ? l2 - 1 : l2, 0, -1 };       /* whole lines (three clicks) */
        return 2;
    }
    *b = (SxCodeBlock) { l1, l2, a < z ? a : z, a < z ? z : a };
    return any;
}

/* b's last line that is there; the empty one after the text's last line end isn't a line */
static int block_last(Code *c, const SxCodeBlock *b)
{
    int last = b->l2 < c->n ? b->l2 : c->n - 1;
    return last == c->n - 1 && last > b->l1 && !c->len[last] ? last - 1 : last;
}

char *sx_code_block_text(SxWidget *w, const SxCodeBlock *b, int *n)
{
    Code *c = (Code *) w;
    Text t = { 0 };
    *n = 0;
    buf_add(&t, "", 0);
    for (int l = b->l1; l <= block_last(c, b); l++) {
        int from, to;
        if (l > b->l1)
            buf_add(&t, "\n", 1);       /* a short line is an empty one: the rows stay beside each other */
        if (block_in(c, b, l, &from, &to) && to > from) {
            buf_add(&t, c->line[l] + from, (size_t) (to - from));
            (*n)++;
        }
    }
    return t.s;
}

/* text put in before the rectangle, or (NULL) the rectangle taken out */
static int block_edit(Code *c, const SxCodeBlock *b, const char *text)
{
    int n = 0, last = block_last(c, b), cl = c->cl, put = c->put_on && c->put_l == b->l1 && c->put_c == b->c1;
    if (c->readonly || (text && !*text))
        return 0;
    for (int l = b->l1; l <= last; l++) {
        int from, to;
        if (!block_in(c, b, l, &from, &to) || (!text && to == from))
            continue;
        if (!n++) {
            unfold_for(c, b->l1, last);     /* nothing changes unseen */
            grp_begin(c);
        }
        if (text)
            grp_ins(c, l, from, text);
        else
            grp_del(c, l, from, l, to);
    }
    if (n) {
        c->cl = c->al = cl;             /* the cursor stays in its line, at the rectangle's left */
        c->cc = c->ac = byte_at(c, cl, b->c1);
        c->want = column(c, c->cl, c->cc);
        changed(c);
        c->put_on = put && !text, c->put_at = c->cc;    /* Cut: Ctrl+V puts it back */
    }
    return n;
}

int sx_code_block_delete(SxWidget *w, const SxCodeBlock *b)
{
    return block_edit((Code *) w, b, NULL);
}

int sx_code_block_insert(SxWidget *w, const SxCodeBlock *b, const char *text)
{
    return block_edit((Code *) w, b, text);
}

/* ---- a rectangle on the clipboard: "WIDTH\n", then a row for each line. Tabs are spaces in it, as wide as they were:
 * at another place they would be wider or smaller, and its columns crooked ---- */
#define BLOCK_WIDEST 100000

static void buf_spaces(Text *t, int n)
{
    static const char SP[] = "                                                                ";
    for (; n > 0; n -= (int) sizeof SP - 1)
        buf_add(t, SP, n < (int) sizeof SP - 1 ? (size_t) n : sizeof SP - 1);
}

/* line l's row; how many columns it has */
static int block_row(Code *c, const SxCodeBlock *b, int l, Text *t)
{
    int from, to, nb;
    if (!block_in(c, b, l, &from, &to) || to == from)
        return 0;
    int x = column(c, l, from);
    buf_spaces(t, x - b->c1);           /* a tab from before reaches into it */
    for (int i = from; i < to; i += nb) {
        int was = x;
        if (c->line[l][i] == '\t') {
            nb = 1;
            x = (x / c->tab + 1) * c->tab;
            if (b->c2 >= 0 && x > b->c2)
                x = b->c2;
            buf_spaces(t, x - was);
        } else {
            x += ch_cols(c->line[l] + i, c->len[l] - i, &nb);
            buf_add(t, c->line[l] + i, (size_t) nb);
        }
    }
    return x - b->c1;
}

int sx_code_block_copy(SxWidget *w, const SxCodeBlock *b)
{
    Code *c = (Code *) w;
    int n = 0, wide = b->c2 >= 0 ? b->c2 - b->c1 : 0;
    char *text = sx_code_block_text(w, b, &n), head[24];
    Text rows = { 0 }, all = { 0 };
    buf_add(&rows, "", 0);
    for (int l = b->l1; n && l <= block_last(c, b); l++) {
        if (l > b->l1)
            buf_add(&rows, "\n", 1);
        int k = block_row(c, b, l, &rows);
        wide = k > wide ? k : wide;
    }
    snprintf(head, sizeof head, "%d\n", wide < BLOCK_WIDEST ? wide : BLOCK_WIDEST);
    buf_add(&all, head, strlen(head));
    if (rows.s)
        buf_add(&all, rows.s, rows.n);
    if (n && text && all.s)
        sx_clip_set_block(w->win->app, all.s, text);
    free(text);
    free(rows.s);
    free(all.s);
    return n;
}

static int text_cols(const char *s, int len)
{
    int x = 0, nb;
    for (int i = 0; i < len; i += nb)
        x += ch_cols(s + i, len - i, &nb);
    return x;
}

/* the place in line l where column col begins; *fill: spaces missing before it (the line is too short, or a wide sign
 * stands across it: before that one). A tab across it becomes spaces first */
static int block_place(Code *c, int l, int col, int *fill)
{
    int x = 0, i = 0, nb;
    *fill = 0;
    while (i < c->len[l]) {
        int with = i > 0 && joins(c->line[l] + i, c->len[l] - i), tab = c->line[l][i] == '\t';
        if (x >= col && !with)
            return i;
        int to = tab ? (x / c->tab + 1) * c->tab : x + ch_cols(c->line[l] + i, c->len[l] - i, &nb);
        if (tab)
            nb = 1;
        if (to > col && !with) {
            if (!tab) {
                *fill = col - x;
                return i;
            }
            Text sp = { 0 };
            buf_spaces(&sp, to - x);
            grp_del(c, l, i, l, i + 1);
            grp_ins(c, l, i, sp.s);
            free(sp.s);
            return i + col - x;
        }
        x = to;
        i += nb;
    }
    *fill = col > x ? col - x : 0;
    return i;
}

int sx_code_block_put(SxWidget *w, const char *block, int line, int col)
{
    Code *c = (Code *) w;
    char *rows;
    long wide = strtol(block, &rows, 10);
    if (c->readonly || rows == block || *rows++ != '\n' || wide < 0 || wide > BLOCK_WIDEST || col > BLOCK_WIDEST || line >= c->n)
        return 0;
    int n_rows = 0, last = -1, n = 0;   /* last: the last row with something in it */
    for (const char *p = rows;; p++) {
        size_t k = strcspn(p, "\n");
        if (k)
            last = n_rows;
        n_rows++;
        p += k;
        if (!*p)
            break;
    }
    int l1, c1, l2, c2, at_l, at_c;
    if (line < 0) {
        sel_range(c, &l1, &c1, &l2, &c2);
        at_l = l1;
        at_c = c->put_on && !has_sel(c) && c->put_l == l1 && c->put_at == c1 ? c->put_c : column(c, l1, c1);
    } else {
        l1 = l2 = at_l = line, c1 = c2 = 0, at_c = col;
    }
    if (last < 0 || (long long) n_rows * (at_c + wide) > 256 * 1024 * 1024)
        return 0;
    int end = l2 + n_rows - 1;
    unfold_for(c, l1, end < c->n ? end : c->n - 1);     /* nothing changes unseen */
    grp_begin(c);
    grp_del(c, l1, c1, l2, c2);         /* a selection gives way, as for any paste */
    int ended = c->n > 1 && !c->len[c->n - 1];          /* the text ends with a line end: it still will */
    const char *p = rows;
    c->cl = at_l, c->cc = 0;
    for (int i = 0; i < n_rows; i++) {
        int l = at_l + i, k = (int) strcspn(p, "\n"), fill;
        if (l >= c->n) {
            if (i > last)
                break;
            grp_ins(c, c->n - 1, c->len[c->n - 1], "\n");
        }
        int at = block_place(c, l, at_c, &fill), behind = at < c->len[l], cols = text_cols(p, k);
        Text t = { 0 };
        buf_add(&t, "", 0);
        if (k || behind) {              /* (no spaces at a line's end for nothing) */
            buf_spaces(&t, fill);
            buf_add(&t, p, (size_t) k);
            if (behind)
                buf_spaces(&t, (int) wide - cols);
        }
        if (t.n) {
            grp_ins(c, l, at, t.s);
            n++;
        }
        if (!i)
            c->cc = at + (int) t.n;     /* the cursor behind the first row: once more, and it stands beside it */
        free(t.s);
        p += k + (p[k] == '\n');
    }
    if (ended && c->len[c->n - 1])
        grp_ins(c, c->n - 1, c->len[c->n - 1], "\n");
    c->al = c->cl, c->ac = c->cc;
    c->want = column(c, c->cl, c->cc);
    changed(c);
    c->put_on = 1, c->put_l = c->cl, c->put_at = c->cc, c->put_c = at_c + (int) wide;   /* beside it, also after a short row */
    follow(c);
    return n;
}

/* a number as people write it: 12  -3.5  1.234,50  1,234.50; dec: the decimal sign, 0 when it isn't known. 1: it is
 * one; 2: it is one, and *saw is the decimal sign it shows; 3: "1,234", both would do (dec decides) */
static int number(const char *s, char dec, double *v, char *saw)
{
    char plain[64];
    int n = 0, signs = 0, digits = 0;
    char last = 0;
    const char *at = NULL, *p = s;
    if (*p == '-' || *p == '+')
        plain[n++] = *p++;
    const char *begin = p;
    for (const char *q = p; *q; q++)
        if (*q == '.' || *q == ',') {
            signs++;
            if (last && last != *q && strchr(q + 1, last))
                return 0;               /* 1.2,3.4 */
            last = *q, at = q;
        } else if (*q >= '0' && *q <= '9') {
            digits++;
        } else {
            return 0;
        }
    if (!digits || digits > 40 || (at && !at[1]))
        return 0;
    int two = signs && strchr(begin, last == '.' ? ',' : '.') != NULL, kind = 1;
    if (two && strchr(begin, last) != at)
        return 0;                       /* 1,2.3.4 */
    if (two)
        kind = 2;
    else if (signs == 1)
        kind = strlen(at + 1) == 3 && at > begin && at - begin <= 3 && *begin != '0' ? 3 : 2;
    if (kind == 2)
        *saw = last;
    else if (kind == 3 && dec != last)
        at = NULL;                      /* it parts the thousands */
    else if (kind == 1)
        at = NULL;
    int group = -1;                     /* digits since the last sign: thousands come in threes */
    for (const char *q = begin; *q && q != at; q++) {
        if (*q == '.' || *q == ',') {
            if (group == 0 || (group > 0 && group != 3) || q == begin || (group < 0 && q - begin > 3))
                return 0;
            group = 0;
        } else {
            plain[n++] = *q;
            if (group >= 0)
                group++;
        }
    }
    if (group >= 0 && group != 3)
        return 0;                       /* 27.12.2026 */
    if (at) {
        plain[n++] = '.';
        for (const char *q = at + 1; *q; q++)
            plain[n++] = *q;
    }
    plain[n] = 0;
    /* (strtod: LC_NUMERIC stays C in slynx's programs) */
    *v = strtod(plain, NULL);
    return kind;
}

typedef struct {
    int at;                             /* which line it was */
    int none;
    double v;
    wchar_t *key;
} SortLine;

static struct {
    int down, numbers;
    locale_t loc;
} SORT;

static int sort_cmp(const void *x, const void *y)
{
    const SortLine *a = x, *b = y;
    if (a->none != b->none)
        return a->none - b->none;       /* nothing there: last, both ways */
    int d = 0;
    if (!a->none && SORT.numbers)
        d = (a->v > b->v) - (a->v < b->v);
    else if (!a->none)
        d = SORT.loc ? wcscoll_l(a->key, b->key, SORT.loc) : wcscmp(a->key, b->key);
    if (!d)
        return a->at - b->at;
    return SORT.down ? -d : d;
}

int sx_code_block_sort(SxWidget *w, const SxCodeBlock *b, int down, int *numbers)
{
    Code *c = (Code *) w;
    int n = block_last(c, b) - b->l1 + 1, moved = 0, some = 0;
    *numbers = 0;
    if (c->readonly || n < 2)
        return 0;
    SortLine *s = calloc((size_t) n, sizeof *s);
    char **cell = calloc((size_t) n, sizeof *cell), **text = calloc((size_t) n, sizeof *text);
    for (int i = 0; i < n; i++) {       /* what stands there, without the spaces around it */
        int l = b->l1 + i, from, to;
        s[i].at = i;
        if (!block_in(c, b, l, &from, &to))
            to = from;
        while (from < to && (c->line[l][from] == ' ' || c->line[l][from] == '\t'))
            from++;
        while (to > from && (c->line[l][to - 1] == ' ' || c->line[l][to - 1] == '\t'))
            to--;
        cell[i] = strndup(c->line[l] + from, (size_t) (to - from));
        s[i].none = to == from;
        some += !s[i].none;
    }
    SORT.down = down;
    /* the order of the letters' language (LC_CTYPE), not LC_COLLATE: Slackware sets that to C, for ls, and an Ä
     * would come after the Z */
    const char *lang = setlocale(LC_CTYPE, NULL);
    SORT.loc = newlocale(LC_NUMERIC_MASK, "", (locale_t) 0);
    locale_t ours = newlocale(LC_COLLATE_MASK | LC_CTYPE_MASK, lang ? lang : "C", SORT.loc);
    if (ours)
        SORT.loc = ours;
    /* numbers? One that shows its decimal sign tells it for all, else the language */
    char dec = 0, saw;
    int all = some > 0;
    for (int i = 0; i < n && all; i++)
        if (!s[i].none) {
            int k = number(cell[i], 0, &s[i].v, &saw);
            if (k == 2 && dec && dec != saw)
                all = 0;                /* 1.5 and 1,5 in one column */
            else if (k == 2)
                dec = saw;
            all = all && k;
        }
    if (!dec)
        dec = SORT.loc && *nl_langinfo_l(RADIXCHAR, SORT.loc) == ',' ? ',' : '.';
    for (int i = 0; i < n && all; i++)
        if (!s[i].none)
            all = number(cell[i], dec, &s[i].v, &saw) != 0;
    SORT.numbers = *numbers = all;
    for (int i = 0; i < n && !all; i++) {       /* text: big and small letters alike */
        size_t k = strlen(cell[i]), o = 0;
        s[i].key = calloc(k + 1, sizeof *s[i].key);
        mbstate_t st = { 0 };
        for (size_t p = 0; p < k;) {
            wchar_t ch;
            size_t m = mbrtowc(&ch, cell[i] + p, k - p, &st);
            if (!m || m >= (size_t) -2) {
                ch = (unsigned char) cell[i][p], m = 1;
                memset(&st, 0, sizeof st);
            }
            s[i].key[o++] = (wchar_t) towlower((wint_t) ch);
            p += m;
        }
    }
    qsort(s, (size_t) n, sizeof *s, sort_cmp);
    for (int i = 0; i < n; i++)
        moved += s[i].at != i;
    if (moved) {
        for (int i = 0; i < n; i++)
            text[i] = strdup(c->line[b->l1 + i]);
        unfold_for(c, b->l1, b->l1 + n - 1);
        grp_begin(c);
        for (int i = 0; i < n; i++)     /* line by line in its place: fast in the middle of a big file too */
            if (strcmp(text[i], text[s[i].at])) {
                grp_del(c, b->l1 + i, 0, b->l1 + i, c->len[b->l1 + i]);
                if (*text[s[i].at])
                    grp_ins(c, b->l1 + i, 0, text[s[i].at]);
            }
        c->cc = byte_at(c, c->cl, b->c1);
        c->al = c->cl, c->ac = c->cc;
        c->want = column(c, c->cl, c->cc);
        changed(c);
    }
    for (int i = 0; i < n; i++)
        free(cell[i]), free(text[i]), free(s[i].key);
    free(cell), free(text), free(s);
    if (SORT.loc)
        freelocale(SORT.loc);
    return moved ? n : 0;
}

void sx_code_replace_bytes(SxWidget *w, size_t from, size_t to, const char *text)
{
    Code *c = (Code *) w;
    int l1 = 0, l2;
    size_t o = 0;
    while (l1 < c->n - 1 && o + (size_t) c->len[l1] + 1 <= from)
        o += (size_t) c->len[l1++] + 1;
    int c1 = (int) (from - o) < c->len[l1] ? (int) (from - o) : c->len[l1];
    l2 = l1;
    while (l2 < c->n - 1 && o + (size_t) c->len[l2] + 1 <= to)
        o += (size_t) c->len[l2++] + 1;
    int c2 = (int) (to - o) < c->len[l2] ? (int) (to - o) : c->len[l2];
    c->last_kind = 0;
    if (l1 != l2 || c1 != c2)
        do_delete(c, l1, c1, l2, c2, 96);
    if (text && *text)
        do_insert(c, l1, c1, text, 96);
    c->last_kind = 0;
    c->al = c->cl, c->ac = c->cc;
    follow(c);
    sx_widget_redraw(w);
}

int sx_code_lines(SxWidget *w)
{
    return ((Code *) w)->n;
}

/* spaces as ·, tabs as → (slynxedit: a setting) */
void sx_code_show_space(SxWidget *w, int on)
{
    ((Code *) w)->show_ws = on;
    sx_widget_redraw(w);
}

/* the theme's font-mono and the zoom, opened at the size it is now */
static void open_font(Code *c, int points)
{
    SxApp *a = c->base.win->app;
    c->fonts_seen = a->fonts_serial;
    const char *mono = sx_theme_get("font-mono");
    char spec[300];
    snprintf(spec, sizeof spec, "%s", mono && *mono ? mono : "monospace:size=11");
    c->zoom = 0;
    if (points) {                       /* none: as the theme says it, pt or px */
        double size = 11;
        char *sz = strstr(spec, ":size=");
        if (sz) {
            size = atof(sz + 6);
            char *end = strchr(sz + 1, ':');
            memmove(sz, end ? end : sz + strlen(sz), strlen(end ? end : sz + strlen(sz)) + 1);
        }
        double want = size + points;
        if (want < 6)
            want = 6;
        if (want > 48)
            want = 48;
        c->zoom = (int) (want - size);
        snprintf(spec + strlen(spec), sizeof spec - strlen(spec), ":size=%g", want);
    }
    XftFont *f = sx_font_open(a, spec);
    if (!f)
        return;
    if (c->font && c->font != a->font)
        XftFontClose(a->dpy, c->font);
    c->font = f;
    c->cw = sx_text_measure(a, c->font, "M", 1);
    if (c->cw < 1)
        c->cw = 8;
    c->lh = c->font->height + sx_pt(a, 1.5);
}

/* bigger or smaller than the theme's font-mono, in points (Ctrl+plus / minus in slynxedit) */
void sx_code_zoom(SxWidget *w, int points)
{
    Code *c = (Code *) w;
    open_font(c, points);
    follow(c);
    sx_widget_redraw(w);
}

/* spaces and tabs at the lines' ends taken away (one undo step); how many lines changed */
int sx_code_trim(SxWidget *w)
{
    Code *c = (Code *) w;
    int changed_lines = 0, began = 0;
    for (int l = 0; l < c->n; l++) {
        int e = c->len[l];
        while (e > 0 && (c->line[l][e - 1] == ' ' || c->line[l][e - 1] == '\t'))
            e--;
        if (e == c->len[l])
            continue;
        if (!began) {
            grp_begin(c);
            began = 1;
        }
        grp_del(c, l, e, l, c->len[l]);
        changed_lines++;
    }
    if (began) {
        if (c->cc > c->len[c->cl])
            c->cc = c->len[c->cl];
        if (c->al >= c->n)
            c->al = c->n - 1;
        if (c->ac > c->len[c->al])
            c->ac = c->len[c->al];
        changed(c);
    }
    return changed_lines;
}

/* marks: ranges of the text shown otherwise (old, new, a note), moved along with every edit */
void sx_code_marks(SxWidget *w, const SxCodeMark *marks, int n)
{
    Code *c = (Code *) w;
    if (n > c->cap_marks) {
        SxCodeMark *t = realloc(c->marks, sizeof *t * (size_t) n);
        if (!t)
            return;
        c->marks = t;
        c->cap_marks = n;
    }
    if (n)
        memcpy(c->marks, marks, sizeof *marks * (size_t) n);
    c->n_marks = n;
    if (c->cur_mark >= n)
        c->cur_mark = -1;
    sx_widget_redraw(w);
}

int sx_code_marks_get(SxWidget *w, SxCodeMark *out, int max)
{
    Code *c = (Code *) w;
    int n = c->n_marks < max ? c->n_marks : max;
    if (n > 0)
        memcpy(out, c->marks, sizeof *out * (size_t) n);
    return c->n_marks;
}

void sx_code_mark_current(SxWidget *w, int i)
{
    Code *c = (Code *) w;
    c->cur_mark = i;
    sx_widget_redraw(w);
}

/* bytes from … to of its text selected (from == to: the cursor there), in view */
void sx_code_select_bytes(SxWidget *w, size_t from, size_t to)
{
    Code *c = (Code *) w;
    int l = 0;
    size_t o = 0;
    while (l < c->n - 1 && o + (size_t) c->len[l] + 1 <= from)
        o += (size_t) c->len[l++] + 1;
    c->al = l;
    c->ac = (int) (from - o) < c->len[l] ? (int) (from - o) : c->len[l];
    int l2 = l;
    size_t o2 = o;
    while (l2 < c->n - 1 && o2 + (size_t) c->len[l2] + 1 <= to)
        o2 += (size_t) c->len[l2++] + 1;
    int col = (int) (to - o2) < c->len[l2] ? (int) (to - o2) : c->len[l2];
    move_to(c, l2, col, 1);
    c->want = column(c, c->cl, c->cc);
    sx_widget_redraw(w);
}

/* the selection as byte places in sx_code_get's text: 1 there is one; 0 none (both: the cursor) */
int sx_code_selection(SxWidget *w, size_t *from, size_t *to)
{
    Code *c = (Code *) w;
    int l1, c1, l2, c2;
    sel_range(c, &l1, &c1, &l2, &c2);
    size_t a = 0, b = 0;
    for (int l = 0; l < c->n; l++) {
        if (l < l1)
            a += (size_t) c->len[l] + 1;
        if (l < l2)
            b += (size_t) c->len[l] + 1;
    }
    *from = a + (size_t) c1;
    *to = b + (size_t) c2;
    if (!has_sel(c)) {                  /* the cursor */
        size_t k = 0;
        for (int l = 0; l < c->cl; l++)
            k += (size_t) c->len[l] + 1;
        *from = *to = k + (size_t) c->cc;
        return 0;
    }
    return 1;
}

/* long lines go on in the next row (no sideways scrolling) */
void sx_code_wrap(SxWidget *w, int on)
{
    Code *c = (Code *) w;
    c->wrap = on;
    c->top_row = 0;
    if (on)
        c->left = 0;
    follow(c);
    sx_widget_redraw(w);
}

int sx_code_lang_count(void)
{
    return (int) (sizeof LANG_NAMES / sizeof LANG_NAMES[0]);
}

const char *sx_code_lang_name(int i)
{
    return i >= 0 && i < sx_code_lang_count() ? _(LANG_NAMES[i]) : "";
}

void sx_code_set_lang(SxWidget *w, int i)
{
    Code *c = (Code *) w;
    if (i < 0 || i >= sx_code_lang_count())
        return;
    c->lang = i;
    c->blk_ok = 0;
    c->state_ok = 0;
    sx_widget_redraw(w);
}

int sx_code_get_lang(SxWidget *w)
{
    int l = ((Code *) w)->lang;
    return l < sx_code_lang_count() ? l : -1;     /* slynxsys' settings colours: none of the list */
}

void sx_code_settings(SxWidget *w)
{
    Code *c = (Code *) w;
    c->lang = L_LINES;
    c->state_ok = 0;
    sx_widget_redraw(w);
}

void sx_code_on_menu(SxWidget *w, int (*add)(SxWidget *w, SxMenu *m, int line, void *data), void *data)
{
    ((Code *) w)->on_menu = add;
    ((Code *) w)->menu_data = data;
}

void sx_code_readonly(SxWidget *w, int on)
{
    ((Code *) w)->readonly = on;
}

/* the menu's way to Ctrl+/ (slynxedit → Text); 0: this kind of file has no comments */
int sx_code_toggle_comment(SxWidget *w)
{
    Code *c = (Code *) w;
    const Lang *L = &LANGS[c->lang];
    if (c->readonly || (!L->line_comment && !L->block_open))
        return 0;
    toggle_comment(c);
    return 1;
}

int sx_code_block_comment(SxWidget *w)
{
    Code *c = (Code *) w;
    return c->readonly ? 0 : block_comment(c);
}

/* lines, words and characters: of the selection, else of everything; 1 = the selection */
int sx_code_count(SxWidget *w, int *lines, int *words, int *chars)
{
    Code *c = (Code *) w;
    int l1 = 0, c1 = 0, l2 = c->n - 1, c2 = c->len[c->n - 1], sel = has_sel(c);
    if (sel)
        sel_range(c, &l1, &c1, &l2, &c2);
    *lines = l2 - l1 + 1;
    *words = *chars = 0;
    for (int l = l1; l <= l2; l++) {
        int from = l == l1 ? c1 : 0, to = l == l2 ? c2 : c->len[l], in = 0;
        for (int k = from; k < to; k++) {
            unsigned char ch = (unsigned char) c->line[l][k];
            if ((ch & 0xc0) != 0x80)
                (*chars)++;                 /* a character's first byte */
            int space = ch == ' ' || ch == '\t';
            if (!space && !in)
                (*words)++;
            in = !space;
        }
        if (l < l2)
            (*chars)++;                     /* the line's end */
    }
    return sel;
}

/* suggestions as you type (see the top): on or off; more: the program's words after the text's own */
void sx_code_suggest(SxWidget *w, SxCodeWords more, void *data, int on)
{
    Code *c = (Code *) w;
    c->suggest = on;
    c->sug_more = more;
    c->sug_data = data;
    if (!on && *c->sug) {
        c->sug[0] = 0;
        sx_widget_redraw(w);
    }
}

/* blocks can be closed, a triangle beside each first line's number; off: all open, no triangles */
void sx_code_folding(SxWidget *w, int on)
{
    Code *c = (Code *) w;
    c->folding = on;
    if (!on)
        sx_code_fold_all(w, 0);
    sx_widget_redraw(w);
}

/* every block that isn't in another one closed (its inner ones stay as they are), or every one open */
void sx_code_fold_all(SxWidget *w, int close)
{
    Code *c = (Code *) w;
    if (close && c->folding) {
        find_blocks(c);
        for (int l = 0; c->blk_ok && l < c->n; l++)
            if (c->fold[l] || c->blk[l]) {
                if (!c->fold[l])
                    c->fold[l] = c->blk[l];
                l += c->fold[l];
            }
    } else {
        memset(c->fold, 0, sizeof *c->fold * (size_t) c->n);
    }
    int at = view_row(c);
    hide_again(c);
    if (close && at > 0)
        view_to(c, at < all_rows(c) - rows(c) / 2 ? at : 0);
    fold_closed(c);
    follow(c);
}

int sx_code_folded(SxWidget *w)
{
    return ((Code *) w)->n_fold;
}

void sx_code_numbers(SxWidget *w, int on)
{
    ((Code *) w)->no_numbers = !on;
    sx_widget_redraw(w);
}

void sx_code_guides(SxWidget *w, int on)
{
    ((Code *) w)->guides = on;
    sx_widget_redraw(w);
}

void sx_code_autoindent(SxWidget *w, int on)
{
    ((Code *) w)->no_indent = !on;
}

/* Indentation ▸ Indent, Remove indentation: only what lib/indent.c can read; in Python and YAML the
 * indentation is the meaning, shell and Lua have words for brackets, Perl hides them too well */
int sx_code_can_indent(SxWidget *w, int none)
{
    Code *c = (Code *) w;
    return !c->readonly && (indent_kind(c) || (none && c->lang == L_NONE));
}

int sx_code_indent(SxWidget *w, int none, int *line)
{
    Code *c = (Code *) w;
    int a = 0, b = c->n - 1, bad = 0, moved = 0;
    *line = 0;
    if (!sx_code_can_indent(w, none))
        return SX_INDENT_FAILED;
    if (has_sel(c))
        sel_blocks(c, &a, &b);
    int *cols = malloc((size_t) c->n * sizeof *cols);
    if (!cols)
        return SX_INDENT_FAILED;
    int r = none ? indent_none_for(c->line, c->len, c->n, indent_kind(c), a, b, cols, &bad)
                 : indent_cols_for(c->line, c->len, c->n, indent_kind(c), a, b, c->tab, c->tab, guide_step(c), cols, &bad);
    if (r != IND_OK) {
        free(cols);
        *line = bad + 1;
        return r == IND_BRACKETS ? SX_INDENT_BRACKETS : r == IND_HTML ? SX_INDENT_HTML : SX_INDENT_FAILED;
    }
    int al = c->al, ac = c->ac, cl = c->cl, cc = c->cc;
    for (int l = a; l <= b; l++) {
        if (cols[l] < 0)
            continue;
        int k = indent_of(c, l), tabs = c->spaces ? 0 : cols[l] / c->tab, sp = cols[l] - tabs * c->tab, n = tabs + sp;
        char *in = malloc((size_t) n + 1);
        if (!in)
            break;
        memset(in, '\t', (size_t) tabs);
        memset(in + tabs, ' ', (size_t) sp);
        in[n] = 0;
        if (n != k || memcmp(in, c->line[l], (size_t) n)) {
            if (!moved++)
                grp_begin(c);
            grp_del(c, l, 0, l, k);         /* the spaces at its start, never more */
            if (n)
                grp_ins(c, l, 0, in);
            if (l == al)                    /* the cursor and the selection stay at their letters */
                ac = ac >= k ? ac - k + n : ac < n ? ac : n;
            if (l == cl)
                cc = cc >= k ? cc - k + n : cc < n ? cc : n;
        }
        free(in);
    }
    free(cols);
    if (moved) {
        c->al = al, c->ac = ac, c->cl = cl, c->cc = cc;
        c->want = column(c, c->cl, c->cc);
        changed(c);
        follow(c);
    }
    return moved;
}

void sx_code_commands(SxWidget *w, int on)
{
    ((Code *) w)->no_commands = !on;
}

void sx_code_duplicate(SxWidget *w)
{
    duplicate_lines((Code *) w);
}

void sx_code_join(SxWidget *w)
{
    join_lines((Code *) w);
}

void sx_code_case(SxWidget *w, int how)
{
    change_case((Code *) w, how);
}

void sx_code_suggest_keys(SxWidget *w, int keys)
{
    ((Code *) w)->take_keys = keys;
}

/* a word in w's text that starts with start (n bytes) and is longer (for another one's suggestions);
 * 1 found, into out */
int sx_code_word(SxWidget *w, const char *start, size_t n, char *out, size_t outn)
{
    Code *c = (Code *) w;
    for (int l = 0; l < c->n; l++)
        if (line_word(c, l, 0, c->len[l], 0, start, n, out, outn))
            return 1;
    return 0;
}
