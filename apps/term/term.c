/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxterm: the slynx terminal. One window, one shell, no tabs. Black background, white text.
 *
 * A terminal is two things:
 *   - a pseudo-terminal (pty): a pair of connected files; the shell sits on one end and thinks it
 *     talks to a real terminal, we sit on the other and read what it writes, write what you type;
 *   - an emulator: the shell's output is text mixed with escape sequences ("ESC [ 2 J" = clear the
 *     screen, "ESC [ 31 m" = red). We keep a grid of cells and change it as the sequences say, then
 *     draw the grid. We speak enough of xterm's language that TERM=xterm-256color is true.
 *
 * Keys: Ctrl+Shift+C copy, Ctrl+Shift+V paste, middle click pastes the selection, Ctrl+Shift+A
 * selects all, Ctrl+Shift+N opens a new window, Ctrl+Shift+F finds in the scrollback (Enter: the
 * next one up, Shift+Enter: down, Escape: done). Shift+PgUp/PgDn and the wheel scroll back,
 * Shift+Home/End go to its top and bottom; the bar on the right (there whenever there's a
 * scrollback) drags (a click above or below its thumb: a screen back or on). Output doesn't pull a
 * scrolled-back view down, typing and pasting do. Select with the mouse; a double click takes a word;
 * dragging above or below the window scrolls on (faster the further out) and the selection with it;
 * Shift + click moves the selection's end there (click, scroll, Shift + click: more than a screen).
 * Ctrl + click on an address (http://, https://, file://, www.) opens it with xdg-open.
 * A program that asks for the mouse (vim, mc, htop, tmux …: xterm's modes 1000/1002/1003,
 * coordinates the SGR way with 1006) gets clicks, drags and the wheel; on the alternate screen
 * without that (less, man) the wheel becomes ↑/↓ (mode 1007). Hold Shift and the mouse is ours
 * again: select, scroll back, the menu. Focus in and out are told with mode 1004.
 * Right click: a menu with Copy, Paste, Select all, New window, Terminal settings (or, with
 * right-click = paste: paste, and Shift + right click for the menu).
 * The font comes from the theme (font-mono, yours in every theme); its colours from the terminal
 * theme in use (~/.config/slynx/terminal, lib/termtheme.c); the rest is its own (~/.config/slynx/term:
 * opacity, copy-on-select, right-click …), never the desktop theme's;
 * slynxsys → Desktop → Terminal) and follow it at once when it is saved.
 *
 *   slynxterm                  your $SHELL
 *   slynxterm -e cmd args …    run that instead
 *   slynxterm -d dir           start in dir */
#define _XOPEN_SOURCE 700
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <errno.h>
#include <poll.h>
#include <fcntl.h>
#include <pwd.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <time.h>
#include <termios.h>
#include <unistd.h>
#include <wchar.h>

/* ---- a cell: one character and how it looks ---- */
enum { A_BOLD = 1, A_ITALIC = 2, A_UNDER = 4, A_REVERSE = 8, A_DIM = 16, A_STRIKE = 32,
       A_WRAP = 64 };               /* A_WRAP: on a line's last cell, the line went on (we wrapped it) */
#define COL_DEFAULT 0x01000000u     /* the terminal's own fg / bg */
#define COL_RGB 0x02000000u         /* | 0xRRGGBB */
/* otherwise 0 … 255: the xterm palette */

typedef struct {
    uint32_t ch;                    /* a Unicode code point; 0 = empty; WIDE_TAIL = 2nd half of a wide one */
    uint32_t fg, bg;
    uint8_t attr;
    uint8_t link_hi;                /* an OSC 8 link it belongs to: (link_hi << 16) | link_lo, 0 none */
    uint16_t link_lo;               /* (in the padding after attr: a cell is no bigger for it) */
    uint32_t comb;                  /* a combining mark on it (é as e + ◌́), drawn over it; 0 none */
} Cell;
#define CELL_LINK(c) ((uint32_t) (c)->link_hi << 16 | (c)->link_lo)
#define WIDE_TAIL 0xFFFFFFFFu

typedef struct {
    int x, y;
    uint32_t fg, bg;
    uint8_t attr;
    uint8_t g[2], gl;               /* G0 / G1: 1 the line drawing set (ESC ( 0), else ASCII; gl: which is in use (SO / SI) */
    uint32_t link;                  /* OSC 8: the link what's written now belongs to, 0 none */
} Pen;                              /* where we write, in which colours and character set */


typedef struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *view;
    XftFont *font, *font_bold, *font_italic;
    FcPattern *pattern;             /* the font as asked for: the start for finding fallbacks */
    int cw, ch;                     /* a cell's size in pixels */
    int pad;
    int cols, rows;
    Cell *screen, *alt;             /* the main screen and the alternate one (vim, less, htop) */
    int on_alt;
    Cell **sb;                      /* scrollback: lines that left the top of the main screen */
    int sb_n, sb_head, sb_cols;
    int sb_max;                     /* how many lines it keeps (slynxsys: 5 000 … 50 000), set at start */
    int view_off;                   /* how many lines we're looking back */
    int drag_x, drag_y;             /* the mouse while selecting, in the view (outside it too) */
    int autoscroll;                 /* the timer scrolling while it's above or below the view */
    int bar_drag, bar_grab;         /* the scrollback bar held (1), where on it it was grabbed (px) */
    int anchor;                    /* a click set where a selection starts (sel_x0/sel_y0): Shift + click ends it */
    Pen cur, saved, saved_alt;
    int wrapnext;                   /* the cursor sits past the last column: the next char wraps */
    uint32_t last_ch;               /* the last character written (after the line set): CSI b repeats it */
    int top, bot;                   /* the scroll region */
    int mode_appcursor, mode_wrap, mode_cursor, mode_bpaste, mode_insert, mode_origin;
    int mouse;                      /* the program wants the mouse: 9, 1000, 1002 or 1003; 0 not */
    int mouse_sgr, alt_scroll, focus_report;
    int mouse_btn, mouse_cx, mouse_cy;  /* the button held for the program (-1 none), its last cell */
    uint8_t *tabs;
    /* the parser */
    int state;
    char csi[256];
    int csi_len;
    char osc[1024];
    int osc_len;
    int osc_over;                   /* it was longer than osc[]: cut (an OSC 8 address is then no link) */
    /* the title: what runs in front ("ssh user@host", "mc /mnt/hd"), or the title set with OSC */
    int title_prog;                 /* the setting: show the program in front (on unless switched off) */
    char shell_title[256];          /* OSC 0/2 while the shell itself was in front ("" none yet) */
    char prog_title[256];           /* OSC 0/2 from the program in front, … */
    pid_t prog_title_pg;            /* … whose process group that was */
    pid_t shown_pg;                 /* the group the title was worked out for (-1: work it out again) */
    char shown[256];
    uint32_t utf8;                  /* a character being put together, and how many bytes are missing */
    int utf8_need;
    /* the shell */
    int pty;
    pid_t child;
    /* selection, in screen rows counted from the top of the scrollback (absolute) */
    int sel_active, sel_x0, sel_y0, sel_x1, sel_y1, selecting;
    int slip, press_x, press_y;     /* the button is down & the mouse hasn't moved a character yet: only a click */
    char *clip_primary;             /* what we offer when someone pastes the selection (middle click) */
    char *clip_clipboard;           /* … or the clipboard (Ctrl+V somewhere else) */
    Atom a_clipboard, a_utf8, a_targets, a_paste;
    Time last_click;
    uint32_t def_fg, def_bg;        /* 0xRRGGBB */
    uint32_t pal[16];               /* the 16 programs ask for (the terminal theme in use) */
    uint32_t sel_col, cur_col;      /* selection and cursor, when the terminal theme gives them */
    int has_sel, has_cur;           /* … else they're drawn reversed */
    int focused;
    /* from the theme */
    int opacity;                    /* the background, 10 … 100 percent (needs a compositor) */
    int copy_on_select;             /* selecting copies to the clipboard too */
    int right_paste;                /* right click pastes; Shift + right click: the menu */
    int bell;                       /* the bell (\a) flashes the window (off unless switched on) */
    int flashing;                   /* … and it is flashing now */
    int cur_shape, cur_blink;       /* the cursor as set in slynxsys: 0 block, 1 bar, 2 underline; blinking */
    int prog_shape, prog_blink;     /* as a program asked (CSI n SP q, vim's insert mode): -1 not */
    int blink_off, blink_timer;     /* blinking: hidden now; the timer (0 none) */
} Term;

static Term T;

/* ---- the xterm palette ---- */
static uint32_t palette(int i)
{
    if (i < 16)
        return T.pal[i];            /* the terminal theme's (termtheme.c) */
    if (i < 232) {                  /* the 6×6×6 cube */
        i -= 16;
        static const int lv[6] = { 0, 95, 135, 175, 215, 255 };
        return (uint32_t) (lv[i / 36] << 16 | lv[(i / 6) % 6] << 8 | lv[i % 6]);
    }
    int g = 8 + (i - 232) * 10;     /* the grey ramp */
    return (uint32_t) (g << 16 | g << 8 | g);
}

static uint32_t rgb_of(uint32_t c, int fg)
{
    if (c & COL_DEFAULT)
        return fg ? T.def_fg : T.def_bg;
    if (c & COL_RGB)
        return c & 0xffffff;
    return palette((int) (c & 0xff));
}

/* ---- the grid ---- */
static Cell *line(int y)
{
    return (T.on_alt ? T.alt : T.screen) + (size_t) y * T.cols;
}

static Cell blank(void)
{
    return (Cell) { .ch = 0, .fg = T.cur.fg & COL_DEFAULT ? COL_DEFAULT : T.cur.fg, .bg = T.cur.bg };
}

static void clear_cells(Cell *c, int n)
{
    Cell b = blank();
    b.fg = COL_DEFAULT;
    for (int i = 0; i < n; i++)
        c[i] = b;
}

/* Ctrl+Shift+F's bar at the bottom, like slynxedit's: Find [ ] and "Not found." (the code: further
 * down, find_show / find_go). While it's open the terminal is that much shorter */
static struct {
    SxWidget *label, *entry, *note;
    int open;
    int have, ay, x;                    /* the last one found: its line and first cell */
} FIND;

/* the scrollback is full, its oldest line goes: what is counted from there moves up */
static void sb_lost_one(void)
{
    if (T.on_alt)
        return;                         /* a selection there counts the program's screen */
    if (T.sel_active || T.selecting || T.anchor) {
        T.sel_y0--, T.sel_y1--;
        if (T.sel_y0 < 0 || T.sel_y1 < 0)
            T.sel_active = T.selecting = T.anchor = T.sel_y0 = T.sel_y1 = 0;
    }
    if (FIND.have && --FIND.ay < 0)
        FIND.have = 0;
}

static void sb_keep(const Cell *l)
{
    /* cell 0 keeps the line's width: a line that fits isn't touched by a resize */
    Cell *copy = malloc(sizeof(Cell) * (T.cols + 1));
    if (!copy)
        return;                     /* no memory: this line isn't kept */
    copy[0].ch = (uint32_t) T.cols;
    memcpy(copy + 1, l, sizeof(Cell) * T.cols);
    int slot = (T.sb_head + T.sb_n) % T.sb_max;
    if (T.sb_n == T.sb_max) {
        slot = T.sb_head;
        T.sb_head = (T.sb_head + 1) % T.sb_max;
        sb_lost_one();
    } else {
        T.sb_n++;
    }
    free(T.sb[slot]);
    T.sb[slot] = copy;
    if (T.view_off)                 /* keep looking at the same lines while output scrolls */
        T.view_off = T.view_off + 1 > T.sb_n ? T.sb_n : T.view_off + 1;
}

static void sb_push(Cell *l)
{
    if (!T.on_alt)
        sb_keep(l);
}

/* move lines top … bot up by n (new blank lines at the bottom) */
static void scroll_up(int top, int bot, int n)
{
    if (n > bot - top + 1)
        n = bot - top + 1;
    for (int i = 0; i < n; i++) {
        if (top == 0)
            sb_push(line(top));
        memmove(line(top), line(top + 1), sizeof(Cell) * T.cols * (bot - top));
        clear_cells(line(bot), T.cols);
    }
}

static void scroll_down(int top, int bot, int n)
{
    if (n > bot - top + 1)
        n = bot - top + 1;
    for (int i = 0; i < n; i++) {
        memmove(line(top + 1), line(top), sizeof(Cell) * T.cols * (bot - top));
        clear_cells(line(top), T.cols);
    }
}

static void clamp_cursor(void)
{
    if (T.cur.x < 0)
        T.cur.x = 0;
    if (T.cur.x >= T.cols)
        T.cur.x = T.cols - 1;
    if (T.cur.y < 0)
        T.cur.y = 0;
    if (T.cur.y >= T.rows)
        T.cur.y = T.rows - 1;
}

static void sug_line_done(void);

static void newline(void)
{
    sug_line_done();                    /* Enter, a long line wrapping, output: the typing line is over */
    if (T.cur.y == T.bot)
        scroll_up(T.top, T.bot, 1);
    else if (T.cur.y < T.rows - 1)
        T.cur.y++;
}

/* ---- suggestions as you type (slynxsys → Programs → slynxterm → Features: suggest; bash) ----
 * With the switch on, bash gets PROMPT_COMMAND from us (start_shell) and marks its prompt (OSC 133:
 * A before it, B at its end, where your typing starts). After B, what's on that line up to the
 * cursor is what you typed: bash's own echo, so Tab, ↑ and Ctrl+R count too. The rest of the first
 * line that starts with it, from what you typed in this window (newest first), then your bash
 * history ($HISTFILE, newest first), then slynx's list (data/term-words), is drawn dim after the
 * cursor; → takes it, sent to bash as if typed. It's never run. One line only. No marks (another
 * shell, su's password, vim, mc, ssh, tmux): no suggestion, nothing guessed. */
#define SUG_LEN 400                     /* characters: longer lines aren't offered */
#define SUG_SESS 200
#define SUG_HIST 5000
static struct {
    int on;                             /* the setting */
    int prompt;                         /* after B, until the line is over */
    long y_abs;                         /* where your typing starts: absolute row, column */
    int x;
    uint32_t cp[SUG_LEN];               /* the rest, as drawn */
    char rest[SUG_LEN * 4 + 1];         /* and as sent */
    int n;
    char *sess[SUG_SESS];               /* typed in this window, oldest first */
    int n_sess;
    char **hist;                        /* $HISTFILE, newest first, each once */
    int n_hist;
    time_t hist_mtime, hist_checked;
    char **words;                       /* slynx's list, in its order */
    int n_words, words_read;
} SUG;

static long sug_abs(void)
{
    return (long) T.sb_n + T.cur.y;
}

static void sug_line_done(void)
{
    SUG.prompt = 0;
    SUG.n = 0;
}

/* OSC 133: A a prompt begins, B your typing starts (not on the alternate screen: a program's) */
static void sug_mark(const char *what)
{
    if (*what == 'A') {
        sug_line_done();
    } else if (*what == 'B' && !T.on_alt) {
        SUG.prompt = 1;
        SUG.y_abs = sug_abs();
        SUG.x = T.wrapnext ? T.cols : T.cur.x;
        SUG.n = 0;
    }
}

static int utf8_put(uint32_t c, char *o)
{
    if (c < 0x80)
        return o[0] = (char) c, 1;
    if (c < 0x800)
        return o[0] = (char) (0xC0 | c >> 6), o[1] = (char) (0x80 | (c & 0x3F)), 2;
    if (c < 0x10000)
        return o[0] = (char) (0xE0 | c >> 12), o[1] = (char) (0x80 | (c >> 6 & 0x3F)), o[2] = (char) (0x80 | (c & 0x3F)), 3;
    return o[0] = (char) (0xF0 | c >> 18), o[1] = (char) (0x80 | (c >> 12 & 0x3F)), o[2] = (char) (0x80 | (c >> 6 & 0x3F)),
           o[3] = (char) (0x80 | (c & 0x3F)), 4;
}

/* a file's lines, newest (last) first, each once; blank ones, and bash's "#1712345678" times, left out */
static char **sug_read(const char *path, int newest_first, int max, int *n)
{
    *n = 0;
    FILE *f = fopen(path, "r");
    if (!f)
        return NULL;
    char **all = NULL, *line = NULL;
    size_t cap = 0;
    int got = 0, room = 0;
    while (getline(&line, &cap, f) > 0) {
        line[strcspn(line, "\r\n")] = 0;
        if (!*line || (*line == '#' && (newest_first || line[1] == ' ' || !line[1])) || strlen(line) > SUG_LEN)
            continue;
        if (got == room) {
            room = room ? room * 2 : 256;
            all = realloc(all, sizeof *all * (size_t) room);
        }
        all[got++] = strdup(line);
    }
    free(line);
    fclose(f);
    if (newest_first)                   /* the newest first, and only the last max of them */
        for (int i = 0; i < got / 2; i++) {
            char *t = all[i];
            all[i] = all[got - 1 - i];
            all[got - 1 - i] = t;
        }
    int k = 0;
    for (int i = 0; i < got; i++) {     /* each once: its first (newest) place */
        int seen = k >= max;
        for (int j = 0; j < k && !seen; j++)
            seen = !strcmp(all[j], all[i]);
        if (seen)
            free(all[i]);
        else
            all[k++] = all[i];
    }
    *n = k;
    return all;
}

static void sug_free(char **v, int n)
{
    for (int i = 0; i < n; i++)
        free(v[i]);
    free(v);
}

/* your bash history, again when its file changed (looked at every 2 seconds at most) */
static void sug_history(void)
{
    time_t now = time(NULL);
    if (SUG.hist && now - SUG.hist_checked < 2)
        return;
    SUG.hist_checked = now;
    char path[1024];
    const char *hf = getenv("HISTFILE"), *home = getenv("HOME");
    if (hf && *hf)
        snprintf(path, sizeof path, "%s", hf);
    else
        snprintf(path, sizeof path, "%s/.bash_history", home ? home : "");
    struct stat st;
    if (stat(path, &st) != 0 || (SUG.hist && st.st_mtime == SUG.hist_mtime))
        return;
    sug_free(SUG.hist, SUG.n_hist);
    SUG.hist = sug_read(path, 1, SUG_HIST, &SUG.n_hist);
    SUG.hist_mtime = st.st_mtime;
}

static void sug_words(void)
{
    if (SUG.words_read)
        return;
    SUG.words_read = 1;
    char path[1024];
    snprintf(path, sizeof path, "%s/term-words", SLYNX_DATADIR);
    struct stat st;
#ifdef SLYNX_SOURCE_THEMES
    if (stat(path, &st) != 0)           /* not installed (from the build folder): the source's */
        snprintf(path, sizeof path, "%s/../term-words", SLYNX_SOURCE_THEMES);
#endif
    (void) st;
    SUG.words = sug_read(path, 0, 2000, &SUG.n_words);
}

/* what you typed on the prompt's line, up to the cursor ("" not at a prompt, or not at the end) */
static int sug_typed(char *out, size_t n)
{
    out[0] = 0;
    if (!SUG.on || !SUG.prompt || T.on_alt || T.view_off || T.wrapnext || sug_abs() != SUG.y_abs ||
        T.cur.x < SUG.x)
        return 0;
    Cell *l = line(T.cur.y);
    for (int x = T.cur.x; x < T.cols; x++)          /* the cursor at the end: nothing after it */
        if (l[x].ch && l[x].ch != ' ')
            return 0;
    size_t k = 0;
    int chars = 0, letters = 0;
    for (int x = SUG.x; x < T.cur.x && k + 5 < n; x++) {
        if (l[x].ch == WIDE_TAIL)
            continue;
        uint32_t c = l[x].ch ? l[x].ch : ' ';
        k += (size_t) utf8_put(c, out + k);
        chars++;
        letters += c != ' ';
    }
    out[k] = 0;
    return chars >= 2 && letters ? (int) k : 0;     /* two characters at least, not only spaces */
}

static const char *sug_match(char **v, int n, int newest_last, const char *typed, size_t tl)
{
    for (int i = 0; i < n; i++) {
        const char *c = v[newest_last ? n - 1 - i : i];
        if (!strncmp(c, typed, tl) && c[tl])
            return c;
    }
    return NULL;
}

/* the suggestion for the line as it is now (before every paint, and before → is taken) */
static void sug_update(void)
{
    SUG.n = 0;
    SUG.rest[0] = 0;
    char typed[SUG_LEN * 4 + 8];
    int tl = sug_typed(typed, sizeof typed);
    if (!tl)
        return;
    sug_history();
    sug_words();
    const char *m = sug_match(SUG.sess, SUG.n_sess, 1, typed, (size_t) tl);
    if (!m)
        m = sug_match(SUG.hist, SUG.n_hist, 0, typed, (size_t) tl);
    if (!m)
        m = sug_match(SUG.words, SUG.n_words, 0, typed, (size_t) tl);
    if (!m)
        return;
    const unsigned char *r = (const unsigned char *) m + tl;
    int n = 0;
    while (*r && n < SUG_LEN) {         /* its characters: plain ones a cell wide only */
        uint32_t c = *r;
        int more = c < 0x80 ? 0 : (c & 0xE0) == 0xC0 ? 1 : (c & 0xF0) == 0xE0 ? 2 : (c & 0xF8) == 0xF0 ? 3 : -1;
        if (more < 0)
            return;
        c = more == 0 ? c : more == 1 ? c & 0x1F : more == 2 ? c & 0x0F : c & 0x07;
        r++;
        for (int k = 0; k < more; k++, r++) {
            if ((*r & 0xC0) != 0x80)
                return;
            c = c << 6 | (*r & 0x3F);
        }
        if (c < 0x20 || c == 0x7f || wcwidth((wchar_t) c) != 1)
            return;
        SUG.cp[n++] = c;
    }
    if (*r || T.cur.x + n > T.cols)     /* doesn't fit on the line: one line only */
        return;
    snprintf(SUG.rest, sizeof SUG.rest, "%s", m + tl);
    SUG.n = n;
}

/* Enter on the prompt: the line goes into this window's own list (newest last, each once) */
static void sug_remember(void)
{
    if (!SUG.on || !SUG.prompt || T.on_alt || sug_abs() != SUG.y_abs)
        return;
    Cell *l = line(T.cur.y);
    int end = T.cols;
    while (end > SUG.x && (!l[end - 1].ch || l[end - 1].ch == ' '))
        end--;
    char t[SUG_LEN * 4 + 8];
    size_t k = 0;
    for (int x = SUG.x; x < end && k + 5 < sizeof t; x++)
        if (l[x].ch != WIDE_TAIL)
            k += (size_t) utf8_put(l[x].ch ? l[x].ch : ' ', t + k);
    t[k] = 0;
    if (!*t || t[0] == ' ')             /* bash leaves a line starting with a space out of its history too */
        return;
    for (int i = 0; i < SUG.n_sess; i++)
        if (!strcmp(SUG.sess[i], t)) {
            free(SUG.sess[i]);
            memmove(&SUG.sess[i], &SUG.sess[i + 1], sizeof *SUG.sess * (size_t) (SUG.n_sess - i - 1));
            SUG.n_sess--;
            break;
        }
    if (SUG.n_sess == SUG_SESS) {
        free(SUG.sess[0]);
        memmove(&SUG.sess[0], &SUG.sess[1], sizeof *SUG.sess * (SUG_SESS - 1));
        SUG.n_sess--;
    }
    SUG.sess[SUG.n_sess++] = strdup(t);
}

/* the DEC line drawing set (ESC ( 0, as dialog, pkgtool, mc and tmux draw their boxes): ` … ~ */
static const uint16_t DEC_LINES[32] = {
    0x0020, 0x25C6, 0x2592, 0x2409, 0x240C, 0x240D, 0x240A, 0x00B0,     /* _ ` a b c d e f */
    0x00B1, 0x2424, 0x240B, 0x2518, 0x2510, 0x250C, 0x2514, 0x253C,     /* g h i j k l m n */
    0x23BA, 0x23BB, 0x2500, 0x23BC, 0x23BD, 0x251C, 0x2524, 0x2534,     /* o p q r s t u v */
    0x252C, 0x2502, 0x2264, 0x2265, 0x03C0, 0x2260, 0x00A3, 0x00B7,     /* w x y z { | } ~ */
};

static void put_char(uint32_t ch)
{
    /* never a control character in a cell: an overlong UTF-8 form (C0 9B is ESC) would sit there
     * unseen and go along with a copy of the line, into a paste. Surrogates and beyond Unicode: � */
    if (ch < 0x20 || (ch >= 0x7f && ch < 0xA0) || (ch >= 0xD800 && ch <= 0xDFFF) || ch > 0x10FFFF)
        ch = 0xFFFD;
    int w = wcwidth((wchar_t) ch);
    if (w < 0)
        w = 1;
    if (w == 0) {                   /* a combining mark: onto the character just written, one per cell */
        if (ch < 0x300)
            return;                     /* control-ish zero widths: nothing to draw */
        int x = T.wrapnext ? T.cur.x : T.cur.x - 1;
        if (x < 0)
            return;
        Cell *l = line(T.cur.y);
        if (x > 0 && l[x].ch == WIDE_TAIL)
            x--;                        /* a wide one: the mark belongs to its first half */
        if (l[x].ch && !l[x].comb && (ch < 0x200B || ch > 0x200F) && ch != 0xFEFF)
            l[x].comb = ch;             /* not the zero-width spaces and joiners: they stay invisible */
        return;
    }
    if (T.wrapnext && T.mode_wrap) {
        line(T.cur.y)[T.cols - 1].attr |= A_WRAP;      /* it goes on below: one line, for links */
        T.cur.x = 0;
        newline();
    }
    T.wrapnext = 0;
    if (T.cur.x + w > T.cols) {     /* a wide char that doesn't fit: next line */
        if (T.mode_wrap) {
            line(T.cur.y)[T.cols - 1].attr |= A_WRAP;
            T.cur.x = 0;
            newline();
        } else {
            T.cur.x = T.cols - w;
        }
    }
    Cell *l = line(T.cur.y);
    if (T.mode_insert)
        memmove(&l[T.cur.x + w], &l[T.cur.x], sizeof(Cell) * (T.cols - T.cur.x - w));
    T.last_ch = ch;
    l[T.cur.x] = (Cell) { .ch = ch, .fg = T.cur.fg, .bg = T.cur.bg, .attr = T.cur.attr,
                          .link_hi = (uint8_t) (T.cur.link >> 16), .link_lo = (uint16_t) T.cur.link };
    if (w == 2) {
        l[T.cur.x + 1] = l[T.cur.x];
        l[T.cur.x + 1].ch = WIDE_TAIL;
    }
    if (T.cur.x + w >= T.cols)
        T.wrapnext = 1;
    else
        T.cur.x += w;
}

static void erase(int y, int x0, int x1)
{
    Cell *l = line(y), b = blank();
    for (int x = x0; x < x1 && x < T.cols; x++)
        l[x] = b;
}

static void reset(void)
{
    T.cur = (Pen) { .fg = COL_DEFAULT, .bg = COL_DEFAULT };     /* G0 and G1 ASCII, G0 in use */
    T.saved = T.saved_alt = T.cur;
    T.last_ch = 0;                  /* nothing to repeat yet */
    T.top = 0;
    T.bot = T.rows - 1;
    T.mode_wrap = T.mode_cursor = 1;
    T.mode_appcursor = T.mode_bpaste = T.mode_insert = T.mode_origin = 0;
    T.mouse = T.mouse_sgr = T.focus_report = 0;
    T.alt_scroll = 1;               /* like most terminals: less and man scroll with the wheel */
    T.prog_shape = -1;              /* the cursor as set */
    T.mouse_btn = -1;
    T.wrapnext = 0;
    for (int x = 0; x < T.cols; x++)
        T.tabs[x] = x % 8 == 0;
    for (int y = 0; y < T.rows; y++)
        erase(y, 0, T.cols);
}

/* ---- talking back to the shell ---- */
static void send(const char *s, size_t n)
{
    int waited = 0;
    while (n > 0) {
        ssize_t w = write(T.pty, s, n);
        if (w < 0 && errno == EINTR)
            continue;
        if (w < 0 && errno == EAGAIN) {
            /* the program doesn't read (a raw-mode one flooded with answers, a huge paste): wait
             * for room, 2 s at most, then the rest is dropped (it spun for ever and froze us) */
            struct pollfd pf = { T.pty, POLLOUT, 0 };
            if (waited >= 2000 || poll(&pf, 1, 100) < 0)
                return;
            waited += 100;
            continue;
        }
        if (w <= 0)
            return;
        s += w;
        n -= (size_t) w;
    }
}

static void sendf(const char *fmt, int a, int b)
{
    char buf[64];
    int n = snprintf(buf, sizeof buf, fmt, a, b);
    send(buf, (size_t) n);
}

/* ---- the escape sequences ---- */
enum { S_GROUND, S_ESC, S_CSI, S_OSC, S_OSC_ESC, S_SKIP1, S_DCS, S_DCS_ESC, S_G0, S_G1 };

static void set_title(const char *t)
{
    if (strcmp(t, T.shown)) {
        snprintf(T.shown, sizeof T.shown, "%s", t);
        sx_set_title(T.app, T.win->win, t);
    }
}

/* who is in front in the terminal: the shell (0) or another program's process group */
static pid_t front_pg(void)
{
    if (T.pty <= 0)
        return 0;
    pid_t pg = tcgetpgrp(T.pty);
    return pg > 0 && pg != T.child ? pg : 0;
}

/* a program's command line, as typed: "ssh user@host" (/proc/PID/cmdline, its 0s as spaces) */
static int cmdline_of(pid_t pid, char *out, size_t n)
{
    char path[64];
    snprintf(path, sizeof path, "/proc/%d/cmdline", (int) pid);
    FILE *f = fopen(path, "r");
    if (!f)
        return 0;
    size_t len = fread(out, 1, n - 1, f);
    fclose(f);
    while (len && !out[len - 1])
        len--;
    for (size_t i = 0; i < len; i++)
        if (!out[i] || out[i] == '\n' || out[i] == '\t')
            out[i] = ' ';
    out[len] = 0;
    if (!len)
        return 0;
    /* the program's own name without its folder: /usr/bin/mc → mc */
    char *sp = strchr(out, ' '), *sl = NULL;
    for (char *c = out; *c && (!sp || c < sp); c++)
        if (*c == '/')
            sl = c;
    if (sl)
        memmove(out, sl + 1, strlen(sl + 1) + 1);
    return 1;
}

/* the window's title now: the program in front, else what the shell said, else slynxterm */
static void update_title(void)
{
    pid_t pg = T.title_prog ? front_pg() : 0;
    if (pg && pg == T.prog_title_pg && T.prog_title[0]) {
        set_title(T.prog_title);        /* it named itself (ssh's far shell, tmux, mc): its words */
    } else if (pg) {
        if (pg != T.shown_pg) {
            char line[256];
            if (cmdline_of(pg, line, sizeof line))
                set_title(line);
        }
    } else {
        set_title(T.shell_title[0] ? T.shell_title : "slynxterm");
    }
    T.shown_pg = pg;
}

/* once a second as well: a program that starts and says nothing (sleep, a build) */
static void title_tick(SxApp *a, void *data)
{
    (void) data;
    if (T.title_prog)
        update_title();
    sx_after(a, 1000, title_tick, NULL);
}

/* ---- OSC 8 links (ls --hyperlink, gcc, git …): text that stands for an address. Each address gets
 * a number (24 bits, counted up, never 0) kept in the cells it covers; the addresses themselves in
 * a table of LINKS. One that fell out of the table is no link any more: never someone else's */
#define LINKS 8192
static struct {
    uint32_t id;
    char *uri;
} LINK[LINKS];
static uint32_t LINK_NEXT = 1;

static uint32_t link_add(const char *uri)
{
    for (uint32_t k = 1; k <= 8 && k < LINK_NEXT; k++) {    /* the same as one just before (ls: a file twice) */
        const typeof(LINK[0]) *e = &LINK[(LINK_NEXT - k) % LINKS];
        if (e->id == LINK_NEXT - k && e->uri && !strcmp(e->uri, uri))
            return e->id;
    }
    char *copy = strdup(uri);
    if (!copy)
        return 0;
    uint32_t id = LINK_NEXT;
    LINK_NEXT = LINK_NEXT >= 0xFFFFFF ? 1 : LINK_NEXT + 1;
    typeof(LINK[0]) *e = &LINK[id % LINKS];
    free(e->uri);
    e->uri = copy;
    e->id = id;
    return id;
}

static const char *link_uri(uint32_t id)
{
    if (!id)
        return NULL;
    const typeof(LINK[0]) *e = &LINK[id % LINKS];
    return e->id == id ? e->uri : NULL;
}

static void osc(void)
{
    T.osc[T.osc_len] = 0;
    int num = atoi(T.osc);
    char *arg = strchr(T.osc, ';');
    arg = arg ? arg + 1 : (char *) "";
    if (num == 0 || num == 2) {
        pid_t pg = front_pg();
        if (T.title_prog && pg) {
            snprintf(T.prog_title, sizeof T.prog_title, "%s", arg);
            T.prog_title_pg = pg;
        } else {
            snprintf(T.shell_title, sizeof T.shell_title, "%s", arg);
        }
        T.shown_pg = -1;
        update_title();
    } else if (num == 133) {
        sug_mark(arg);                  /* bash's prompt marks: suggestions as you type */
    } else if (num == 8) {              /* OSC 8 ; params ; address: a link begins; an empty address ends it */
        const char *uri = strchr(arg, ';');
        uri = uri ? uri + 1 : "";
        int ok = *uri && !T.osc_over;   /* a cut address would be a wrong one */
        for (const char *s = uri; ok && *s; s++)
            ok = (unsigned char) *s > ' ' && *s != 0x7f;
        T.cur.link = ok ? link_add(uri) : 0;
    } else if ((num == 10 || num == 11) && !strcmp(arg, "?")) {
        /* programs ask for our colours (to pick theirs): answer like xterm */
        uint32_t c = num == 10 ? T.def_fg : T.def_bg;
        char buf[80];
        int r = c >> 16 & 0xff, g = c >> 8 & 0xff, b = c & 0xff;
        int n = snprintf(buf, sizeof buf, "\033]%d;rgb:%02x%02x/%02x%02x/%02x%02x\033\\", num, r, r, g, g, b, b);
        send(buf, (size_t) n);
    }
}

/* SGR: colours and looks. "38;5;n" / "38;2;r;g;b" are 256 / true colour. */
static void sgr(int *p, int n)
{
    if (n == 0) {
        p[0] = 0;
        n = 1;
    }
    for (int i = 0; i < n; i++) {
        int v = p[i];
        if (v == 0) {
            T.cur.fg = T.cur.bg = COL_DEFAULT;
            T.cur.attr = 0;
        } else if (v == 1) T.cur.attr |= A_BOLD;
        else if (v == 2) T.cur.attr |= A_DIM;
        else if (v == 3) T.cur.attr |= A_ITALIC;
        else if (v == 4) T.cur.attr |= A_UNDER;
        else if (v == 7) T.cur.attr |= A_REVERSE;
        else if (v == 9) T.cur.attr |= A_STRIKE;
        else if (v == 22) T.cur.attr &= ~(A_BOLD | A_DIM);
        else if (v == 23) T.cur.attr &= ~A_ITALIC;
        else if (v == 24) T.cur.attr &= ~A_UNDER;
        else if (v == 27) T.cur.attr &= ~A_REVERSE;
        else if (v == 29) T.cur.attr &= ~A_STRIKE;
        else if (v >= 30 && v <= 37) T.cur.fg = (uint32_t) (v - 30);
        else if (v == 39) T.cur.fg = COL_DEFAULT;
        else if (v >= 40 && v <= 47) T.cur.bg = (uint32_t) (v - 40);
        else if (v == 49) T.cur.bg = COL_DEFAULT;
        else if (v >= 90 && v <= 97) T.cur.fg = (uint32_t) (v - 90 + 8);
        else if (v >= 100 && v <= 107) T.cur.bg = (uint32_t) (v - 100 + 8);
        else if ((v == 38 || v == 48) && i + 1 < n) {
            uint32_t col = COL_DEFAULT;
            if (p[i + 1] == 5 && i + 2 < n) {
                col = (uint32_t) (p[i + 2] & 0xff);
                i += 2;
            } else if (p[i + 1] == 2 && i + 4 < n) {
                col = COL_RGB | (uint32_t) ((p[i + 2] & 0xff) << 16 | (p[i + 3] & 0xff) << 8 | (p[i + 4] & 0xff));
                i += 4;
            }
            if (v == 38)
                T.cur.fg = col;
            else
                T.cur.bg = col;
        }
    }
}

static void switch_alt(int on)
{
    if (on == T.on_alt)
        return;
    T.on_alt = on;
    T.sel_active = 0, T.selecting = 0, T.anchor = 0;  /* another screen (mc, dialog, vim): an old highlight would shine
                                         * through it; the text stays for a middle click */
    if (on)
        for (int y = 0; y < T.rows; y++)
            erase(y, 0, T.cols);
    T.view_off = 0;
}

static void private_mode(int m, int on)
{
    switch (m) {
    case 1: T.mode_appcursor = on; break;
    case 6: T.mode_origin = on; T.cur.x = 0; T.cur.y = on ? T.top : 0; break;
    case 7: T.mode_wrap = on; break;
    case 25: T.mode_cursor = on; break;
    case 47: case 1047: switch_alt(on); break;
    case 1048: if (on) T.saved = T.cur; else T.cur = T.saved; break;
    case 1049:              /* the alternate screen, with the cursor saved */
        if (on) {
            T.saved_alt = T.cur;
            switch_alt(1);
        } else {
            switch_alt(0);
            T.cur = T.saved_alt;
        }
        break;
    case 2004: T.mode_bpaste = on; break;
    case 9: case 1000: case 1002: case 1003: T.mouse = on ? m : 0; T.mouse_btn = -1; break;
    case 1006: T.mouse_sgr = on; break;
    case 1007: T.alt_scroll = on; break;
    case 1004: T.focus_report = on; break;
    default: break;          /* synchronised output, urxvt's mouse coordinates …: not in this version */
    }
}

/* ---- the cursor: its shape and blinking (the setting, or what the program in front asked) ---- */
static int cursor_shape(void)
{
    return T.prog_shape >= 0 ? T.prog_shape : T.cur_shape;
}

static int cursor_blinks(void)
{
    return T.prog_shape >= 0 ? T.prog_blink : T.cur_blink;
}

/* the window's row it is in: scrolled back it moves down with its line (empty lines under it: it can
 * still be seen then); -1 hidden, or past the edge */
static int cursor_row(void)
{
    int y = T.cur.y + T.view_off;
    return T.mode_cursor && y < T.rows ? y : -1;
}

static void blink_tick(SxApp *a, void *data)
{
    (void) data;
    T.blink_timer = 0;
    if (!cursor_blinks() || !T.focused) {
        T.blink_off = 0;
        return;
    }
    T.blink_off = !T.blink_off;
    sx_window_redraw(T.win);
    T.blink_timer = sx_after(a, 530, blink_tick, NULL);
}

/* shown again, and blinking from now (typing, focus, another shape); a timer only while it blinks */
static void blink_restart(void)
{
    if (!T.win)
        return;
    if (T.blink_timer)
        sx_after_cancel(T.app, T.blink_timer);
    T.blink_timer = 0;
    if (T.blink_off) {
        T.blink_off = 0;
        sx_window_redraw(T.win);
    }
    if (cursor_blinks() && T.focused)
        T.blink_timer = sx_after(T.app, 530, blink_tick, NULL);
}

/* DECSCUSR: 0 the setting again; 1 2 block, 3 4 underline, 5 6 bar; odd ones blink */
static void cursor_style(int ps)
{
    if (ps <= 0 || ps > 6) {
        T.prog_shape = -1;
    } else {
        T.prog_shape = ps <= 2 ? 0 : ps <= 4 ? 2 : 1;
        T.prog_blink = ps & 1;
    }
    blink_restart();
    if (T.win)
        sx_window_redraw(T.win);
}

static void csi(void)
{
    T.csi[T.csi_len] = 0;
    char final = T.csi[T.csi_len - 1];
    char *s = T.csi;
    char priv = 0;
    if (*s == '?' || *s == '>' || *s == '=' || *s == '<')
        priv = *s++;
    int p[32], n = 0;
    memset(p, 0, sizeof p);
    while (*s && n < 32 && (s < T.csi + T.csi_len - 1)) {
        if (*s >= '0' && *s <= '9') {
            /* at most 65535: a longer number would wrap to a negative one, and a negative count
             * moves memory outside the screen (ESC[4294867296@ crashed it: security review) */
            p[n] = p[n] * 10 + (*s - '0');
            if (p[n] > 65535)
                p[n] = 65535;
        } else if (*s == ';' || *s == ':') {
            n++;
        } else {
            break;                  /* an intermediate like " " in "CSI 2 q": ignored */
        }
        s++;
    }
    if (s > T.csi + (priv ? 1 : 0) && n < 32)     /* 32 at most: p has no 33rd */
        n++;
    int a = n > 0 && p[0] ? p[0] : 1;   /* the usual "missing or 0 means 1" */
    T.wrapnext = 0;
    switch (final) {
    case '@': {                         /* insert blank characters */
        Cell *l = line(T.cur.y);
        int k = a > T.cols - T.cur.x ? T.cols - T.cur.x : a;
        memmove(&l[T.cur.x + k], &l[T.cur.x], sizeof(Cell) * (T.cols - T.cur.x - k));
        erase(T.cur.y, T.cur.x, T.cur.x + k);
        break;
    }
    case 'A': T.cur.y -= a; if (T.cur.y < T.top && T.cur.y + a >= T.top) T.cur.y = T.top; break;
    case 'B': case 'e': T.cur.y += a; if (T.cur.y > T.bot && T.cur.y - a <= T.bot) T.cur.y = T.bot; break;
    case 'C': case 'a': T.cur.x += a; break;
    case 'D': T.cur.x -= a; break;
    case 'E': T.cur.y += a; T.cur.x = 0; break;
    case 'F': T.cur.y -= a; T.cur.x = 0; break;
    case 'G': case '`': T.cur.x = a - 1; break;
    case 'H': case 'f':
        T.cur.y = (n > 0 && p[0] ? p[0] : 1) - 1 + (T.mode_origin ? T.top : 0);
        T.cur.x = (n > 1 && p[1] ? p[1] : 1) - 1;
        break;
    case 'I': for (int i = 0; i < a && i < T.cols && T.cur.x < T.cols - 1; i++) do T.cur.x++; while (T.cur.x < T.cols - 1 && !T.tabs[T.cur.x]); break;
    case 'Z': for (int i = 0; i < a && i < T.cols && T.cur.x > 0; i++) do T.cur.x--; while (T.cur.x > 0 && !T.tabs[T.cur.x]); break;
    case 'J': {
        int m = n ? p[0] : 0;
        if (m == 0) {
            erase(T.cur.y, T.cur.x, T.cols);
            for (int y = T.cur.y + 1; y < T.rows; y++)
                erase(y, 0, T.cols);
        } else if (m == 1) {
            erase(T.cur.y, 0, T.cur.x + 1);
            for (int y = 0; y < T.cur.y; y++)
                erase(y, 0, T.cols);
        } else if (m == 2 || m == 3) {
            for (int y = 0; y < T.rows; y++)
                erase(y, 0, T.cols);
            if (m == 3 && !T.on_alt)
                T.sb_n = 0, T.view_off = 0;
        }
        break;
    }
    case 'K': {
        int m = n ? p[0] : 0;
        if (m == 0) erase(T.cur.y, T.cur.x, T.cols);
        else if (m == 1) erase(T.cur.y, 0, T.cur.x + 1);
        else erase(T.cur.y, 0, T.cols);
        break;
    }
    case 'L': if (T.cur.y >= T.top && T.cur.y <= T.bot) scroll_down(T.cur.y, T.bot, a); break;
    case 'M':                           /* delete lines: they don't go to the scrollback */
        if (T.cur.y >= T.top && T.cur.y <= T.bot)
            for (int i = 0; i < a && i <= T.bot - T.cur.y; i++) {
                memmove(line(T.cur.y), line(T.cur.y + 1), sizeof(Cell) * T.cols * (T.bot - T.cur.y));
                clear_cells(line(T.bot), T.cols);
            }
        break;
    case 'P': {                         /* delete characters */
        Cell *l = line(T.cur.y);
        int k = a > T.cols - T.cur.x ? T.cols - T.cur.x : a;
        memmove(&l[T.cur.x], &l[T.cur.x + k], sizeof(Cell) * (T.cols - T.cur.x - k));
        erase(T.cur.y, T.cols - k, T.cols);
        break;
    }
    case 'S': if (!priv) scroll_up(T.top, T.bot, a); break;
    case 'T': if (!priv) scroll_down(T.top, T.bot, a); break;
    case 'X': erase(T.cur.y, T.cur.x, T.cur.x + a); break;
    case 'b':                           /* repeat the last character (REP), as xterm. ncurses uses it
                                         * for runs (TERM=xterm-256color says rep): in a C or Latin-1
                                         * locale dialog's lines (q … in the line set) and spaces came
                                         * out one cell long and the rest of the row slid left */
        if (!priv && T.last_ch)
            for (int i = 0; i < a && i < T.cols * T.rows; i++)
                put_char(T.last_ch);
        break;
    case 'c':
        if (priv == '>')
            send("\033[>1;10;0c", 10);
        else if (!priv)
            send("\033[?62;22c", 9);
        break;
    case 'd': T.cur.y = a - 1; break;
    case 'g': if (n && p[0] == 3) memset(T.tabs, 0, T.cols); else T.tabs[T.cur.x] = 0; break;
    case 'h': case 'l':
        for (int i = 0; i < (n ? n : 1); i++) {
            if (priv == '?')
                private_mode(p[i], final == 'h');
            else if (p[i] == 4)
                T.mode_insert = final == 'h';
        }
        break;
    case 'm': if (!priv) sgr(p, n); break;
    case 'n':
        if (n && p[0] == 5)
            send("\033[0n", 4);
        else if (n && p[0] == 6)
            sendf("\033[%d;%dR", T.cur.y + 1, T.cur.x + 1);
        break;
    case 'r':
        if (!priv) {
            int t = n > 0 && p[0] ? p[0] - 1 : 0, b = n > 1 && p[1] ? p[1] - 1 : T.rows - 1;
            if (t < b && b < T.rows) {
                T.top = t;
                T.bot = b;
            }
            T.cur.x = 0;
            T.cur.y = T.mode_origin ? T.top : 0;
        }
        break;
    case 's': if (!priv) T.saved = T.cur; break;
    case 'u': if (!priv) T.cur = T.saved; break;
    case 'q':
        if (!priv && strchr(T.csi, ' '))   /* CSI n SP q: the cursor's shape */
            cursor_style(n ? p[0] : 0);
        break;
    case 'p':
        if (strchr(T.csi, '!')) {       /* soft reset */
            T.mode_insert = T.mode_origin = T.mode_appcursor = 0;
            T.mode_wrap = T.mode_cursor = 1;
            T.top = 0, T.bot = T.rows - 1;
            T.cur.attr = 0, T.cur.fg = T.cur.bg = COL_DEFAULT;
            T.cur.g[0] = T.cur.g[1] = T.cur.gl = 0;
        }
        break;
    default: break;                     /* window ops, cursor shapes …: not needed */
    }
    clamp_cursor();
}

static void esc(unsigned char c)
{
    T.state = S_GROUND;
    switch (c) {
    case '[': T.state = S_CSI; T.csi_len = 0; break;
    case ']': T.state = S_OSC; T.osc_len = 0; T.osc_over = 0; break;
    case 'P': T.state = S_DCS; break;                   /* device control strings: skipped */
    case '(': T.state = S_G0; break;                    /* a character set for G0 / G1 next */
    case ')': T.state = S_G1; break;
    case '*': case '+': case '#': case '%': T.state = S_SKIP1; break;
    case '7': T.saved = T.cur; break;
    case '8': T.cur = T.saved; clamp_cursor(); break;
    case 'D': newline(); break;
    case 'E': T.cur.x = 0; newline(); break;
    case 'H': T.tabs[T.cur.x] = 1; break;
    case 'M':                                           /* reverse index: up, scrolling down at the top */
        if (T.cur.y == T.top)
            scroll_down(T.top, T.bot, 1);
        else if (T.cur.y > 0)
            T.cur.y--;
        break;
    case 'c': switch_alt(0); reset(); break;
    default: break;                                     /* ESC = ESC >: keypad modes, not needed */
    }
}

/* the bell: the window flashes for a moment, if that is switched on; bells while it flashes are one */
static void unflash(SxApp *a, void *data)
{
    (void) a; (void) data;
    T.flashing = 0;
    if (T.win)
        sx_window_redraw(T.win);
}

static void bell(void)
{
    if (!T.bell || T.flashing || !T.win)
        return;
    T.flashing = 1;
    sx_window_redraw(T.win);
    sx_after(T.app, 150, unflash, NULL);
}

static void control(unsigned char c)
{
    switch (c) {
    case '\a': bell(); break;
    case '\b': if (T.cur.x > 0) T.cur.x--; T.wrapnext = 0; break;
    case '\t':
        do T.cur.x++; while (T.cur.x < T.cols - 1 && !T.tabs[T.cur.x]);
        clamp_cursor();
        break;
    case '\n': case '\v': case '\f': newline(); T.wrapnext = 0; break;
    case '\r': T.cur.x = 0; T.wrapnext = 0; break;
    case 0x0e: T.cur.gl = 1; break;     /* SO: G1 in use */
    case 0x0f: T.cur.gl = 0; break;     /* SI: G0 again */
    case 0x1b: T.state = S_ESC; break;
    default: break;
    }
}

static unsigned CHANGED;                 /* counts what came from the shell: a link under the mouse found before is stale */

static void feed(const unsigned char *buf, size_t n)
{
    CHANGED++;
    for (size_t i = 0; i < n; i++) {
        unsigned char c = buf[i];
        switch (T.state) {
        case S_ESC: esc(c); continue;
        case S_SKIP1: T.state = S_GROUND; continue;
        case S_G0: case S_G1:           /* "0": line drawing; "B", "A", "U" …: as ASCII */
            T.cur.g[T.state == S_G1] = c == '0';
            T.state = S_GROUND;
            continue;
        case S_CSI:
            if (c == 0x1b) { T.state = S_ESC; continue; }
            if (c < 0x20) { control(c); continue; }
            if (T.csi_len < (int) sizeof T.csi - 1)
                T.csi[T.csi_len++] = (char) c;
            if (c >= 0x40 && c <= 0x7e) {
                csi();
                T.state = S_GROUND;
            }
            continue;
        case S_OSC:
            if (c == '\a') { osc(); T.state = S_GROUND; }
            else if (c == 0x1b) T.state = S_OSC_ESC;
            else if (T.osc_len < (int) sizeof T.osc - 1) T.osc[T.osc_len++] = (char) c;
            else T.osc_over = 1;
            continue;
        case S_OSC_ESC: osc(); T.state = S_GROUND; if (c != '\\') esc(c); continue;
        case S_DCS: if (c == 0x1b) T.state = S_DCS_ESC; continue;
        case S_DCS_ESC: T.state = c == '\\' ? S_GROUND : S_DCS; continue;
        default: break;
        }
        /* ground: text, UTF-8 put together byte by byte */
        if (T.utf8_need) {
            if ((c & 0xC0) == 0x80) {
                T.utf8 = T.utf8 << 6 | (c & 0x3F);
                if (--T.utf8_need == 0)
                    put_char(T.utf8);
                continue;
            }
            T.utf8_need = 0;
            put_char(0xFFFD);           /* a broken sequence: the replacement character */
        }
        if (c < 0x20 || c == 0x7f)
            control(c);
        else if (c < 0x80)
            put_char(T.cur.g[T.cur.gl] && c >= 0x5f ? DEC_LINES[c - 0x5f] : c);
        else if ((c & 0xE0) == 0xC0) T.utf8 = c & 0x1F, T.utf8_need = 1;
        else if ((c & 0xF0) == 0xE0) T.utf8 = c & 0x0F, T.utf8_need = 2;
        else if ((c & 0xF8) == 0xF0) T.utf8 = c & 0x07, T.utf8_need = 3;
        else put_char(0xFFFD);
    }
}

/* ---- the pty and the shell ---- */
static void tell_size(void)
{
    struct winsize ws = { (unsigned short) T.rows, (unsigned short) T.cols, (unsigned short) (T.cols * T.cw),
                          (unsigned short) (T.rows * T.ch) };
    ioctl(T.pty, TIOCSWINSZ, &ws);
}

static int OWN_START;                   /* started your own start command (slynxsys → Programs → slynxterm) */

static int start_shell(char **cmd, const char *dir)
{
    /* no program asked for (-e): your own start command, when it's on (slynxsys → Programs →
     * slynxterm, ~/.config/slynx/term: start-own, command), through /bin/sh -c; else your shell */
    char own[1024] = "";
    if (!cmd && sx_setting_bool("term", "start-own", 0)) {
        const char *c = sx_setting_get("term", "command");
        if (c && *c)
            snprintf(own, sizeof own, "%s", c);
    }
    OWN_START = *own != 0;
    int master = posix_openpt(O_RDWR | O_NOCTTY);
    if (master < 0 || grantpt(master) || unlockpt(master))
        return -1;
    char *slave_name = ptsname(master);
    T.child = fork();
    if (T.child < 0)
        return -1;
    if (T.child == 0) {
        setsid();
        int slave = open(slave_name, O_RDWR);
        if (slave < 0)
            _exit(127);
        ioctl(slave, TIOCSCTTY, 0);
        dup2(slave, 0), dup2(slave, 1), dup2(slave, 2);
        if (slave > 2)
            close(slave);
        close(master);
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        if (SUG.on)                     /* suggestions: bash marks its prompt (A) and where typing starts (B) */
            setenv("PROMPT_COMMAND", "printf '\\033]133;A\\007'; [[ $PS1 == *'133;B'* ]] || "
                                     "PS1=\"$PS1\"'\\[\\033]133;B\\007\\]'", 1);
        unsetenv("COLUMNS"), unsetenv("LINES");
        char wid[32];
        snprintf(wid, sizeof wid, "%lu", (unsigned long) T.win->win);
        setenv("WINDOWID", wid, 1);
        signal(SIGCHLD, SIG_DFL), signal(SIGPIPE, SIG_DFL), signal(SIGINT, SIG_DFL);
        if (dir && chdir(dir)) {
        }
        if (cmd) {
            execvp(cmd[0], cmd);
        } else if (*own) {
            execl("/bin/sh", "sh", "-c", own, (char *) NULL);
        } else {
            const char *sh = getenv("SHELL");
            struct passwd *pw = getpwuid(getuid());
            if (!sh || !*sh)
                sh = pw && pw->pw_shell && *pw->pw_shell ? pw->pw_shell : "/bin/sh";
            /* a login-less interactive shell, named "-sh"-style only by login; plain is right here */
            execl(sh, sh, (char *) NULL);
        }
        _exit(127);
    }
    T.pty = master;
    fcntl(master, F_SETFL, fcntl(master, F_GETFL) | O_NONBLOCK);
    tell_size();
    return 0;
}

/* --hold (slynxsys's ssh to a machine): when the program ends, the window stays
 * with a line saying so and how it ended, until Enter or Escape; so an error can be read. Without
 * it, the window goes with its program, as always. */
static int HOLD, HELD;

/* how the program ended: its exit code, 128 + a signal; -1 not known */
static int child_code(void)
{
    int st = 0;
    for (int i = 0; i < 50 && T.child > 0; i++) {     /* it has just ended: a moment to collect it */
        pid_t r = waitpid(T.child, &st, WNOHANG);
        if (r == T.child)
            return WIFEXITED(st) ? WEXITSTATUS(st) : 128 + WTERMSIG(st);
        nanosleep(&(struct timespec) { 0, 10000000 }, NULL);
    }
    return -1;
}

static void hold_after_end(SxApp *app, int code)
{
    HELD = 1;
    sx_unwatch(app, T.pty);
    char how[32] = "";
    if (code > 0)
        snprintf(how, sizeof how, _(" (exit %d)"), code);
    char line[140], msg[160];
    /* TRANSLATORS: shown dim in the terminal when its program ended; %s: " (exit 1)" or nothing */
    snprintf(line, sizeof line, _("— it ended%s: Enter or Esc closes the window."), how);
    snprintf(msg, sizeof msg, "\r\n\033[2m%s\033[0m", line);
    feed((const unsigned char *) msg, strlen(msg));
    sx_window_redraw(T.win);
}

static void on_pty(SxApp *app, void *data)
{
    (void) data;
    unsigned char buf[65536];
    for (int rounds = 0; rounds < 16; rounds++) {
        ssize_t n = read(T.pty, buf, sizeof buf);
        if (n > 0) {
            feed(buf, (size_t) n);
            sx_window_redraw(T.win);
            if (T.title_prog && front_pg() != T.shown_pg)
                update_title();         /* a program came or went: the title at once */
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EINTR))
            break;
        int code = HOLD || OWN_START ? child_code() : 0;
        if (HOLD || (OWN_START && code != 0))
            hold_after_end(app, code);  /* --hold, or your start command failed: the window stays, saying how it ended */
        else
            app->quit = 1;          /* the shell has gone: so do we */
        break;
    }
}

/* ---- size: the lines flow ----
 * A line longer than the window goes on in the next row, A_WRAP on the last cell says so. With another width those rows
 * become one line again and are broken anew, in the scrollback too; a line that ended itself stays one. What has a place
 * in the text (the cursor, a selection, the row scrolled to) moves with it.
 * The line you type in belongs to the shell: told of the new size, it goes up as many rows as the line had, and draws it
 * again. So its rows are only kept free. Programs that draw the screen themselves get it as it was, cut or padded. */
enum { FLOW_ALL,                        /* plain output */
       FLOW_SHELL,                      /* a shell waits: the cursor's line is drawn by it */
       FLOW_FAR,                        /* perhaps a shell, behind ssh or su: as above, but nothing is taken away */
       FLOW_KEPT };                     /* a program draws the screen (less, claude, python): only the scrollback flows */

static int flow_kind(void)
{
    static const char *const SHELL[] = { "bash", "zsh", "fish" }, *const FAR[] = { "ssh", "mosh-client", "telnet", "su", "sudo", "doas" };
    struct termios t;
    char path[64], name[32] = "";
    if (T.on_alt || T.pty <= 0 || tcgetattr(T.pty, &t) != 0 || (t.c_lflag & ICANON))
        return FLOW_ALL;
    pid_t pg = tcgetpgrp(T.pty);
    snprintf(path, sizeof path, "/proc/%d/comm", (int) pg);
    FILE *f = pg > 0 ? fopen(path, "re") : NULL;
    if (f) {
        if (!fgets(name, sizeof name, f))
            *name = 0;
        fclose(f);
        name[strcspn(name, "\n")] = 0;
    }
    for (size_t i = 0; i < sizeof SHELL / sizeof *SHELL; i++)
        if (!strcmp(name, SHELL[i]))
            return FLOW_SHELL;
    for (size_t i = 0; i < sizeof FAR / sizeof *FAR; i++)
        if (!strcmp(name, FAR[i]))      /* bash & zsh want pasted text bracketed while they wait, not while a command runs */
            return T.mode_bpaste ? FLOW_SHELL : FLOW_FAR;
    return FLOW_KEPT;
}

typedef struct {
    Cell **v;                           /* rows as the scrollback has them: cell 0 the width */
    unsigned char *old;                 /* that one is an old row as it was, not a new one */
    long n, room;
    int failed;                         /* no memory */
} Rows;

typedef struct {
    long row;                           /* a place in the text: before … */
    int x;
    long to;                            /* … and after; -1: gone */
    int to_x;
} Place;
enum { P_CURSOR, P_SAVED, P_TOP, P_VIEW, P_SEL0, P_SEL1, P_FIND, PLACES };

static const Cell EMPTY = { .fg = COL_DEFAULT, .bg = COL_DEFAULT };

static Cell *row_new(int cols)
{
    Cell *o = malloc(sizeof(Cell) * (size_t) (cols + 1));
    for (int x = 1; o && x <= cols; x++)
        o[x] = EMPTY;
    if (o)
        o[0] = EMPTY, o[0].ch = (uint32_t) cols;
    return o;
}

static void rows_add(Rows *r, Cell *row, int old)
{
    if (row && r->n == r->room) {
        long room = r->room ? r->room * 2 : 1024;
        Cell **v = realloc(r->v, sizeof *v * (size_t) room);
        if (v)
            r->v = v;
        unsigned char *o = v ? realloc(r->old, (size_t) room) : NULL;
        if (o)
            r->old = o, r->room = room;
    }
    if (!row || r->n == r->room) {
        r->failed = 1;
        if (!old)
            free(row);
        return;
    }
    r->old[r->n] = (unsigned char) old;
    r->v[r->n++] = row;
}

static int row_wraps(const Cell *l)
{
    int w = (int) l[0].ch;
    return w > 0 && (l[w].attr & A_WRAP);
}

/* its cells that count: up to the last one written; all of a row that goes on, but the empty one a wide character left */
static int row_len(const Cell *l)
{
    int w = (int) l[0].ch;
    if (row_wraps(l))
        return l[w].ch ? w : w - 1;
    while (w > 0 && !l[w].ch)
        w--;
    return w;
}

/* rows a … b, one line, into rows of this width */
static void flow_line(Rows *out, Cell *const *in, long a, long b, int cols, Place *p)
{
    Cell *o = row_new(cols);
    int x = 0;
    for (long i = a; i <= b; i++) {
        const Cell *l = in[i] + 1;
        int w = (int) in[i][0].ch, n = row_len(in[i]);
        if (i == b && p[P_CURSOR].row == i && p[P_CURSOR].x > n)
            n = p[P_CURSOR].x < w ? p[P_CURSOR].x : w;      /* blanks up to the cursor are text */
        for (int c = 0; c < n; c++) {
            int wide = c + 1 < w && l[c + 1].ch == WIDE_TAIL;
            if (x + 1 + wide > cols) {
                if (o) {
                    if (x == cols && !o[cols].ch)       /* empty there means: no room for a wide one */
                        o[cols].ch = ' ';
                    o[cols].attr |= A_WRAP;
                }
                rows_add(out, o, 0);
                o = row_new(cols);
                x = 0;
            }
            for (int k = 0; k < PLACES; k++)
                if (p[k].row == i && p[k].x == c)
                    p[k].to = out->n, p[k].to_x = x;
            if (o) {
                o[x + 1] = l[c];
                o[x + 1].attr &= (uint8_t) ~A_WRAP;
            }
            x++;
        }
        for (int k = 0; k < PLACES; k++)        /* behind the text */
            if (p[k].row == i && p[k].x >= n)
                p[k].to = out->n, p[k].to_x = x;
        if (i == b && o && w > 0 && !l[w - 1].ch && !row_wraps(in[i]) && l[w - 1].bg != COL_DEFAULT)
            for (int c = x; c < cols; c++)      /* a coloured line stays coloured to the edge */
                o[c + 1] = l[w - 1];
        if (i == b && o && row_wraps(in[i]) && x == cols)
            o[cols].attr |= A_WRAP;             /* it goes on in what isn't flowed */
    }
    rows_add(out, o, 0);
}

/* the main screen and its scrollback for another width, the screen's height as it is. 0: no memory, nothing changed */
static int reflow(int cols, int kind)
{
    int sbn = T.sb_n, rows = T.rows, old = T.cols, used = 0;
    Pen *cur = T.on_alt ? &T.saved_alt : &T.cur;
    int cy = cur->y < 0 ? 0 : cur->y >= rows ? rows - 1 : cur->y, cx = !T.on_alt && T.wrapnext ? old : cur->x;
    Rows in = { 0 }, out = { 0 };
    Cell *grid = calloc((size_t) cols * (size_t) rows, sizeof(Cell));
    unsigned char *in_use = calloc((size_t) (sbn + rows + 1), 1);       /* goes on as it is */
    in.v = malloc(sizeof *in.v * (size_t) (sbn + rows + 1));
    if (!grid || !in.v || !in_use) {
        free(grid), free(in.v), free(in_use);
        return 0;
    }
    for (int i = 0; i < cols * rows; i++)
        grid[i] = EMPTY;
    for (int i = 0; i < sbn; i++)
        in.v[in.n++] = T.sb[(T.sb_head + i) % T.sb_max];
    for (int y = 0; kind != FLOW_KEPT && y < rows; y++) {
        const Cell *l = T.screen + (size_t) y * old;
        for (int x = 0; x < old && used <= y; x++)
            if (l[x].ch || l[x].bg != COL_DEFAULT)
                used = y + 1;
    }
    if (kind != FLOW_KEPT && used <= cy)
        used = cy + 1;
    for (int y = 0; y < used; y++) {
        Cell *l = row_new(old);
        if (!l) {
            while (in.n > sbn)
                free(in.v[--in.n]);
            free(grid), free(in.v), free(in_use);
            return 0;
        }
        memcpy(l + 1, T.screen + (size_t) y * old, sizeof(Cell) * (size_t) old);
        in.v[in.n++] = l;
    }
    Place p[PLACES];
    for (int k = 0; k < PLACES; k++)
        p[k] = (Place) { -1, 0, -1, 0 };
    if (kind != FLOW_KEPT) {
        p[P_CURSOR] = (Place) { sbn + cy, cx, -1, 0 };
        if (!T.on_alt)
            p[P_SAVED] = (Place) { sbn + T.saved.y, T.saved.x, -1, 0 };
        p[P_TOP] = (Place) { sbn, 0, -1, 0 };
    }
    if (T.view_off && !T.on_alt)
        p[P_VIEW] = (Place) { sbn - T.view_off, 0, -1, 0 };
    if (T.sel_active && !T.on_alt)
        p[P_SEL0] = (Place) { T.sel_y0, T.sel_x0, -1, 0 }, p[P_SEL1] = (Place) { T.sel_y1, T.sel_x1, -1, 0 };
    if (FIND.have && !T.on_alt)
        p[P_FIND] = (Place) { FIND.ay, FIND.x, -1, 0 };
    long own0 = -1, own1 = -1, end = in.n;      /* the line you type in */
    if (kind == FLOW_SHELL || kind == FLOW_FAR) {
        own0 = own1 = sbn + cy;
        while (own0 > 0 && row_wraps(in.v[own0 - 1]))
            own0--;
        while (own1 + 1 < in.n && row_wraps(in.v[own1]))
            own1++;
        if (kind == FLOW_SHELL)
            end = own0;
    }
    for (long a = 0, b; a < end; a = b + 1) {
        int fits = 1;
        for (b = a; ; b++) {            /* one line's rows; broken for this width already: nothing to do */
            int goes_on = row_wraps(in.v[b]), w = (int) in.v[b][0].ch;
            fits &= goes_on || b > a ? w == cols : row_len(in.v[b]) <= cols && (p[P_CURSOR].row != b || p[P_CURSOR].x <= cols) &&
                    (w >= cols || in.v[b][w].ch || in.v[b][w].bg == COL_DEFAULT);       /* coloured to the edge: to the new one */
            if (!goes_on || b + 1 >= end)
                break;
        }
        int as_is = kind == FLOW_FAR && cols > old && a <= own0 && own0 <= b;       /* it goes up as many rows as before */
        if (!fits && !as_is) {
            flow_line(&out, in.v, a, b, cols, p);
            continue;
        }
        for (long i = a; i <= b; i++) {
            for (int k = 0; k < PLACES; k++)
                if (p[k].row == i)
                    p[k].to = out.n, p[k].to_x = p[k].x;
            rows_add(&out, in.v[i], 1);
            in_use[i] = 1;
        }
    }
    if (kind == FLOW_SHELL) {
        for (long i = end; i < in.n; i++) {
            for (int k = 0; k < PLACES; k++)
                if (p[k].row == i)
                    p[k].to = k == P_SEL0 || k == P_SEL1 || k == P_FIND ? -1 : out.n + (i - own0), p[k].to_x = p[k].x;
        }
        for (long i = own0; i <= sbn + cy; i++)
            rows_add(&out, row_new(cols), 0);
    }
    if (out.failed) {                   /* everything as it was */
        for (long i = 0; i < out.n; i++)
            if (!out.old[i])
                free(out.v[i]);
        for (long i = sbn; i < in.n; i++)
            free(in.v[i]);
        free(out.v), free(out.old), free(in.v), free(in_use), free(grid);
        return 0;
    }
    for (long i = 0; i < in.n; i++)     /* the rows that are new ones now */
        if (!in_use[i])
            free(in.v[i]);
    free(in.v), free(in_use), free(out.old);
    /* which rows the window shows: a full one stays full, else its first row stays the first */
    long top = out.n, at = p[P_CURSOR].to;
    if (kind != FLOW_KEPT) {
        top = used == rows || p[P_TOP].to < 0 ? out.n - rows : p[P_TOP].to;
        if (out.n - top > rows)
            top = out.n - rows;
        if (at >= 0 && top > at)
            top = at;
        if (at >= 0 && at - top >= rows)
            top = at - rows + 1;
        if (top < 0)
            top = 0;
    }
    long gone = top > T.sb_max ? top - T.sb_max : 0;        /* narrower: more rows than the scrollback keeps */
    for (long i = 0; i < gone; i++)
        free(out.v[i]);
    memset(T.sb, 0, sizeof *T.sb * (size_t) T.sb_max);
    T.sb_head = 0;
    T.sb_n = (int) (top - gone);
    for (long i = gone; i < top; i++)
        T.sb[i - gone] = out.v[i];
    for (long i = top; i < out.n; i++) {
        int w = (int) out.v[i][0].ch;
        if (i - top < rows)
            memcpy(grid + (size_t) (i - top) * (size_t) cols, out.v[i] + 1, sizeof(Cell) * (size_t) (w < cols ? w : cols));
        free(out.v[i]);
    }
    free(out.v);
    if (kind == FLOW_KEPT) {
        for (int y = 0; y < rows; y++)
            memcpy(grid + (size_t) y * (size_t) cols, T.screen + (size_t) y * (size_t) old, sizeof(Cell) * (size_t) (old < cols ? old : cols));
    } else if (at >= 0) {
        int x = p[P_CURSOR].to_x;
        cur->y = (int) (at - top);
        cur->x = x < cols ? x : cols - 1;
        if (!T.on_alt)
            T.wrapnext = x == cols;
        if (p[P_SAVED].to >= top && p[P_SAVED].to - top < rows)
            T.saved.y = (int) (p[P_SAVED].to - top), T.saved.x = p[P_SAVED].to_x < cols ? p[P_SAVED].to_x : cols - 1;
    }
    free(T.screen);
    T.screen = grid;
    if (!T.on_alt) {
        T.view_off = p[P_VIEW].to >= gone && p[P_VIEW].to < top ? (int) (top - p[P_VIEW].to) : 0;
        long last = top + rows;         /* behind it: fell off the screen */
        for (int k = P_SEL0; k <= P_FIND; k++)
            if (p[k].to_x >= cols)
                p[k].to_x = cols - 1;
        if (T.sel_active && p[P_SEL0].to >= gone && p[P_SEL1].to >= gone && p[P_SEL0].to < last && p[P_SEL1].to < last) {
            T.sel_y0 = (int) (p[P_SEL0].to - gone), T.sel_x0 = p[P_SEL0].to_x;
            T.sel_y1 = (int) (p[P_SEL1].to - gone), T.sel_x1 = p[P_SEL1].to_x;
        } else if (T.sel_active && (kind != FLOW_KEPT || T.sel_y0 < sbn || T.sel_y1 < sbn)) {
            T.sel_active = T.selecting = 0;
        } else if (T.sel_active) {      /* on the screen that was kept */
            T.sel_y0 += T.sb_n - sbn, T.sel_y1 += T.sb_n - sbn;
        }
        T.anchor = 0;
        if (p[P_FIND].to >= gone && p[P_FIND].to < last)
            FIND.ay = (int) (p[P_FIND].to - gone), FIND.x = p[P_FIND].to_x;
        else
            FIND.have = 0;
    }
    return 1;
}

static Cell *grid_new(int cols, int rows)
{
    Cell *n = calloc((size_t) cols * (size_t) rows, sizeof(Cell));
    for (int i = 0; n && i < cols * rows; i++)
        n[i] = EMPTY;
    return n;
}

/* a grid's rows from row "from" on into an empty one of another size, cut or padded */
static void grid_cut(Cell *n, const Cell *g, int from, int old, int old_rows, int cols, int rows)
{
    for (int y = 0; g && y < rows && y + from < old_rows; y++)
        memcpy(n + (size_t) y * (size_t) cols, g + (size_t) (y + from) * (size_t) old, sizeof(Cell) * (size_t) (cols < old ? cols : old));
}

/* what the shell wrote for the size as it is, before that changes */
static void catch_up(void)
{
    unsigned char buf[65536];
    ssize_t n;
    for (int i = 0; T.pty > 0 && i < 16 && (n = read(T.pty, buf, sizeof buf)) > 0; i++)
        feed(buf, (size_t) n);          /* its end is on_pty's: read says so again */
}

static void resize_grid(int cols, int rows)
{
    if (cols < 2)
        cols = 2;
    if (rows < 1)
        rows = 1;
    if (cols == T.cols && rows == T.rows)
        return;
    uint8_t *tabs = calloc((size_t) cols, 1);
    Cell *main = grid_new(cols, rows), *alt = grid_new(cols, rows);
    int old = T.cols, wide = old;       /* wide: the main screen's width now */
    if (!tabs || !main || !alt) {       /* no memory: the old size stays */
        free(tabs), free(main), free(alt);
        return;
    }
    if (T.screen && cols != old) {
        catch_up();
        sug_line_done();
        if (reflow(cols, flow_kind()))
            wide = cols;
    }
    /* another height: the bottom stays (where the cursor usually is), rows that fall off the top go to the scrollback */
    Pen *cur = T.on_alt ? &T.saved_alt : &T.cur;
    int off = cur->y - (rows - 1) > 0 ? cur->y - (rows - 1) : 0, alt_off = T.on_alt && T.cur.y > rows - 1 ? T.cur.y - (rows - 1) : 0;
    grid_cut(main, T.screen, off, wide, T.rows, cols, rows);
    grid_cut(alt, T.on_alt ? T.alt : NULL, alt_off, old, T.rows, cols, rows);
    if (T.screen) {
        T.cols = wide;                  /* sb_keep's width */
        for (int y = 0; y < off && y < T.rows; y++)
            sb_keep(T.screen + (size_t) y * (size_t) wide);
        cur->y -= off;
        T.saved.y -= T.on_alt ? 0 : off;
        T.cur.y -= alt_off;
        free(T.screen), free(T.alt), free(T.tabs);
    }
    T.screen = main;
    T.alt = alt;
    T.tabs = tabs;
    for (int x = 0; x < cols; x++)
        T.tabs[x] = x % 8 == 0;
    T.cols = cols;
    T.rows = rows;
    T.top = 0;
    T.bot = rows - 1;
    if (cols != old && T.cur.x < cols - 1)
        T.wrapnext = 0;
    clamp_cursor();
    Pen *const kept[] = { &T.saved, &T.saved_alt };
    for (int i = 0; i < 2; i++) {       /* gone back to later (ESC 8, vim's end): inside the window too */
        kept[i]->x = kept[i]->x < 0 ? 0 : kept[i]->x >= cols ? cols - 1 : kept[i]->x;
        kept[i]->y = kept[i]->y < 0 ? 0 : kept[i]->y >= rows ? rows - 1 : kept[i]->y;
    }
    int all = (T.on_alt ? 0 : T.sb_n) + rows;
    if (T.sel_y0 >= all || T.sel_y1 >= all)     /* lower: rows below the cursor went */
        T.sel_active = T.selecting = T.anchor = T.sel_y0 = T.sel_y1 = 0;
    if (FIND.ay >= all)
        FIND.have = 0;
    CHANGED++;                          /* a link found under the mouse is somewhere else now */
    if (T.pty > 0)
        tell_size();
}

static int bar_height(void)
{
    return FIND.open ? sx_control_height(T.app) + 2 * sx_pt(T.app, 4.5) : 0;
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    int bh = bar_height(), h = w->h - bh;
    sx_widget_place(T.view, 0, 0, w->w, h);
    resize_grid((w->w - 2 * T.pad) / T.cw, (h - 2 * T.pad) / T.ch);
    if (FIND.open) {
        int gap = sx_pt(T.app, 4.5), ch = sx_control_height(T.app), lw, lh, nw, nh;
        sx_widget_size(FIND.label, &lw, &lh);
        sx_widget_size(FIND.note, &nw, &nh);
        int ew = sx_pt(T.app, 225), x = T.pad + gap;
        if (x + lw + gap + ew > w->w - gap)
            ew = w->w - gap - x - lw - gap;
        sx_widget_place(FIND.label, x, h + (bh - lh) / 2, lw, lh);
        sx_widget_place(FIND.entry, x + lw + gap, h + gap, ew, ch);
        sx_widget_place(FIND.note, x + lw + 2 * gap + ew, h + (bh - nh) / 2, nw, nh);
    }
}

/* ---- fonts: a character the font doesn't have comes from one that does ---- */
#define MAX_FALLBACK 32
static struct { XftFont *font; } FALLBACK[MAX_FALLBACK];
static int N_FALLBACK;

/* Which font draws a character is looked up once and remembered: the first time costs a fontconfig
 * search, every paint after that is one table lookup. Before, a character no font had (or one
 * the found font lacked as well) was searched again on every paint, opening a new font each
 * time, until 32 were open, and then every such cell was checked against all 32: with a
 * program's spinner symbols that was most of the time spent drawing. */
#define CACHE 4096                         /* a power of two */
static struct { uint32_t ch; uint8_t style; XftFont *font; } CACHED[CACHE];
static int N_CACHED;

static XftFont *base_font(uint8_t attr)
{
    return attr & A_BOLD ? T.font_bold : attr & A_ITALIC ? T.font_italic : T.font;
}

/* a font that has ch, from the fallbacks we have or a new one fontconfig finds; NULL if none has it */
static XftFont *find_fallback(uint32_t ch)
{
    for (int i = 0; i < N_FALLBACK; i++)
        if (XftCharExists(T.app->dpy, FALLBACK[i].font, ch))
            return FALLBACK[i].font;
    if (N_FALLBACK == MAX_FALLBACK)
        return NULL;
    FcPattern *p = FcPatternDuplicate(T.pattern);
    FcCharSet *cs = FcCharSetCreate();
    FcCharSetAddChar(cs, ch);
    FcPatternAddCharSet(p, FC_CHARSET, cs);
    FcPatternDel(p, FC_FAMILY);             /* any family; spacing and size stay */
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    XftDefaultSubstitute(T.app->dpy, T.app->screen, p);
    FcResult r;
    FcPattern *m = FcFontMatch(NULL, p, &r);
    FcCharSetDestroy(cs);
    FcPatternDestroy(p);
    if (!m)
        return NULL;
    /* the best match may not have it either (then nobody has): don't open it for nothing */
    FcCharSet *has = NULL;
    if (FcPatternGetCharSet(m, FC_CHARSET, 0, &has) != FcResultMatch || !FcCharSetHasChar(has, ch)) {
        FcPatternDestroy(m);
        return NULL;
    }
    XftFont *nf = XftFontOpenPattern(T.app->dpy, m);
    if (!nf) {
        FcPatternDestroy(m);
        return NULL;
    }
    FALLBACK[N_FALLBACK++].font = nf;
    return nf;
}

static XftFont *font_for(uint32_t ch, uint8_t attr)
{
    uint8_t style = attr & (A_BOLD | A_ITALIC);
    unsigned h = (ch * 2654435761u ^ style) & (CACHE - 1);
    for (int k = 0; k < CACHE; k++, h = (h + 1) & (CACHE - 1)) {
        if (!CACHED[h].font)
            break;
        if (CACHED[h].ch == ch && CACHED[h].style == style)
            return CACHED[h].font;
    }
    XftFont *f = base_font(attr);
    if (!XftCharExists(T.app->dpy, f, ch)) {
        if (XftCharExists(T.app->dpy, T.font, ch))
            f = T.font;
        else {
            XftFont *fb = find_fallback(ch);
            f = fb ? fb : T.font;           /* nobody has it: the font's own box, remembered too */
        }
    }
    if (N_CACHED < CACHE * 3 / 4) {          /* full enough: just don't remember more */
        CACHED[h].ch = ch;
        CACHED[h].style = style;
        CACHED[h].font = f;
        N_CACHED++;
    }
    return f;
}

/* ---- drawing ---- */
static XftColor color(uint32_t rgb)
{
    XRenderColor rc = { (unsigned short) ((rgb >> 16 & 0xff) * 257), (unsigned short) ((rgb >> 8 & 0xff) * 257),
                        (unsigned short) ((rgb & 0xff) * 257), 0xffff };
    XftColor c;
    XftColorAllocValue(T.app->dpy, T.app->visual, T.app->cmap, &rc, &c);
    return c;
}

/* ---- box drawing and blocks (U+2500 … U+259F): drawn here, not taken from the font, so lines meet
 * across cells as in xterm (a font's │ is often shorter than our row: dialog's boxes had a gap at
 * every line). Each box character's arms: 2 bits each, left, up, right, down (1 light, 2 heavy,
 * 3 double); dashes << 8 (2, 3, 4); an arc (╭╮╯╰) << 11. Made from the characters' Unicode names. ---- */
static const uint16_t BOX[128] = {
    0x011, 0x022, 0x044, 0x088, 0x311, 0x322, 0x344, 0x388,     /* ─ … ┇ */
    0x411, 0x422, 0x444, 0x488, 0x050, 0x060, 0x090, 0x0a0,     /* ┈ … ┏ */
    0x041, 0x042, 0x081, 0x082, 0x014, 0x024, 0x018, 0x028,     /* ┐ … ┗ */
    0x005, 0x006, 0x009, 0x00a, 0x054, 0x064, 0x058, 0x094,     /* ┘ … ┟ */
    0x098, 0x068, 0x0a4, 0x0a8, 0x045, 0x046, 0x049, 0x085,     /* ┠ … ┧ */
    0x089, 0x04a, 0x086, 0x08a, 0x051, 0x052, 0x061, 0x062,     /* ┨ … ┯ */
    0x091, 0x092, 0x0a1, 0x0a2, 0x015, 0x016, 0x025, 0x026,     /* ┰ … ┷ */
    0x019, 0x01a, 0x029, 0x02a, 0x055, 0x056, 0x065, 0x066,     /* ┸ … ┿ */
    0x059, 0x095, 0x099, 0x05a, 0x069, 0x096, 0x0a5, 0x06a,     /* ╀ … ╇ */
    0x0a6, 0x09a, 0x0a9, 0x0aa, 0x211, 0x222, 0x244, 0x288,     /* ╈ … ╏ */
    0x033, 0x0cc, 0x070, 0x0d0, 0x0f0, 0x043, 0x0c1, 0x0c3,     /* ═ … ╗ */
    0x034, 0x01c, 0x03c, 0x007, 0x00d, 0x00f, 0x074, 0x0dc,     /* ╘ … ╟ */
    0x0fc, 0x047, 0x0cd, 0x0cf, 0x073, 0x0d1, 0x0f3, 0x037,     /* ╠ … ╧ */
    0x01d, 0x03f, 0x077, 0x0dd, 0x0ff, 0x850, 0x841, 0x805,     /* ╨ … ╯ */
    0x814, 0x000, 0x000, 0x000, 0x001, 0x004, 0x010, 0x040,     /* ╰ … ╷ (╱╲╳: diagonals) */
    0x002, 0x008, 0x020, 0x080, 0x021, 0x084, 0x012, 0x048,     /* ╸ … ╿ */
};

static char box_mark;
#define BOX_FONT ((XftFont *) (void *) &box_mark)   /* paint(): "drawn by draw_art", never a real font */

static int drawn_art(uint32_t ch)
{
    return ch >= 0x2500 && ch <= 0x259F;
}

static uint32_t mix_rgb(uint32_t a, uint32_t b, int pct)    /* pct of a, the rest b */
{
    uint32_t out = 0;
    for (int s = 16; s >= 0; s -= 8)
        out |= (((a >> s & 0xff) * (unsigned) pct + (b >> s & 0xff) * (unsigned) (100 - pct)) / 100) << s;
    return out;
}

/* ▀ ▁ … █ ▉ … ▏ ▐ ░ ▒ ▓ ▔ ▕ and the quadrants */
static void draw_block(SxCanvas *c, uint32_t ch, int x0, int y0, const XftColor *f, uint32_t fg, uint32_t bg)
{
    int w = T.cw, h = T.ch;
    if (ch == 0x2580) {
        sx_fill(c, f, x0, y0, w, h / 2);
    } else if (ch <= 0x2588) {                      /* lower eighths, up to the whole cell */
        int k = (h * (int) (ch - 0x2580) + 4) / 8;
        sx_fill(c, f, x0, y0 + h - k, w, k);
    } else if (ch <= 0x258F) {                      /* left eighths: ▉ 7 … ▏ 1 */
        int k = (w * (int) (0x2590 - ch) + 4) / 8;
        sx_fill(c, f, x0, y0, k > 0 ? k : 1, h);
    } else if (ch == 0x2590) {
        sx_fill(c, f, x0 + w / 2, y0, w - w / 2, h);
    } else if (ch <= 0x2593) {                      /* shades: ░ ▒ ▓ */
        XftColor m = color(mix_rgb(fg, bg, 25 * (int) (ch - 0x2590)));
        sx_fill(c, &m, x0, y0, w, h);
    } else if (ch == 0x2594) {
        sx_fill(c, f, x0, y0, w, h / 8 > 0 ? h / 8 : 1);
    } else if (ch == 0x2595) {
        int k = w / 8 > 0 ? w / 8 : 1;
        sx_fill(c, f, x0 + w - k, y0, k, h);
    } else {                                        /* quadrants: 1 upper left, 2 upper right, 4 lower left, 8 lower right */
        static const uint8_t Q[10] = { 4, 8, 1, 13, 9, 7, 11, 2, 6, 14 };
        int q = Q[ch - 0x2596], hw = w / 2, hh = h / 2;
        if (q & 1) sx_fill(c, f, x0, y0, hw, hh);
        if (q & 2) sx_fill(c, f, x0 + hw, y0, w - hw, hh);
        if (q & 4) sx_fill(c, f, x0, y0 + hh, hw, h - hh);
        if (q & 8) sx_fill(c, f, x0 + hw, y0 + hh, w - hw, h - hh);
    }
}

/* one box drawing or block character in the cell at x0, y0 */
static void draw_art(SxCanvas *c, uint32_t ch, int x0, int y0, const XftColor *f, uint32_t fg, uint32_t bg)
{
    if (ch >= 0x2580) {
        draw_block(c, ch, x0, y0, f, fg, bg);
        return;
    }
    int w = T.cw, h = T.ch, x1 = x0 + w, y1 = y0 + h;
    int lt = (h + 8) / 16 > 0 ? (h + 8) / 16 : 1;  /* light; heavy twice that; double: two light lines ± d */
    int d = 2 * lt > 2 ? 2 * lt : 2;
    int cx = x0 + w / 2, cy = y0 + h / 2;
    if (ch >= 0x2571 && ch <= 0x2573) {             /* ╱ ╲ ╳ */
        if (ch != 0x2572)
            sx_line(c, f, x1, y0, x0, y1, lt);
        if (ch != 0x2571)
            sx_line(c, f, x0, y0, x1, y1, lt);
        return;
    }
    unsigned v = BOX[ch - 0x2500];
    int a[4] = { (int) (v & 3), (int) (v >> 2 & 3), (int) (v >> 4 & 3), (int) (v >> 6 & 3) };   /* left up right down */
    int dash = (int) (v >> 8 & 7);
#define THICK(k) ((k) == 2 ? 2 * lt : lt)
    if (dash) {                                     /* ┄ ┆ …: the whole cell, in pieces */
        int horiz = a[0] != 0, t = THICK(horiz ? a[0] : a[1]), len = horiz ? w : h;
        for (int i = 0; i < dash; i++) {
            int from = len * i / dash, piece = len * 3 / (5 * dash) > 0 ? len * 3 / (5 * dash) : 1;
            if (horiz)
                sx_fill(c, f, x0 + from, cy - t / 2, piece, t);
            else
                sx_fill(c, f, cx - t / 2, y0 + from, t, piece);
        }
        return;
    }
    if (v >> 11 & 1) {                              /* ╭ ╮ ╯ ╰: straight to the edges, a quarter circle between */
        static const double CS[9][2] = { { 1, 0 }, { .981, .195 }, { .924, .383 }, { .831, .556 }, { .707, .707 },
                                         { .556, .831 }, { .383, .924 }, { .195, .981 }, { 0, 1 } };
        int r = (w < h ? w : h) / 2, sx = a[2] ? 1 : -1, sy = a[3] ? 1 : -1;
        int ox = cx + sx * r, oy = cy + sy * r;
        sx_fill(c, f, cx - lt / 2, sy > 0 ? oy : y0, lt, sy > 0 ? y1 - oy : oy - y0);
        sx_fill(c, f, sx > 0 ? ox : x0, cy - lt / 2, sx > 0 ? x1 - ox : ox - x0, lt);
        double fx = cx - lt / 2 + lt / 2.0, fy = cy - lt / 2 + lt / 2.0;   /* the straight lines' middles */
        double px = fx, py = fy + sy * r;
        for (int i = 1; i < 9; i++) {
            double nx = fx + sx * r - sx * r * CS[i][0], ny = fy + sy * r - sy * r * CS[i][1];
            sx_line(c, f, px, py, nx, ny, lt);
            px = nx, py = ny;
        }
        return;
    }
    /* light and heavy arms: from the edge to the middle, a square in the middle joins them; a lone
     * arm meeting double lines stops at them (╡) or reaches the far one in a corner (╒) */
    int horiz_dbl = a[0] == 3 || a[2] == 3, vert_dbl = a[1] == 3 || a[3] == 3;
    int tv = 0, th = 0;
    for (int k = 0; k < 4; k++) {
        if (a[k] != 1 && a[k] != 2)
            continue;
        int t = THICK(a[k]), opp = a[(k + 2) & 3], vert = k & 1, mid = vert ? cy : cx;
        int perp_dbl = vert ? horiz_dbl : vert_dbl, both = vert ? a[0] == 3 && a[2] == 3 : a[1] == 3 && a[3] == 3;
        /* where it ends (left, up) or starts (right, down); the double lines across lie at mid ± d */
        int at = mid;
        if (!opp && perp_dbl) {
            if (k < 2)
                at = both ? mid - d - lt / 2 + lt : mid + d - lt / 2 + lt;   /* to the near line, or past the far one */
            else
                at = both ? mid + d - lt / 2 : mid - d - lt / 2;
        }
        if (vert)
            tv = t > tv ? t : tv;
        else
            th = t > th ? t : th;
        switch (k) {
        case 0: sx_fill(c, f, x0, cy - t / 2, at - x0, t); break;
        case 1: sx_fill(c, f, cx - t / 2, y0, t, at - y0); break;
        case 2: sx_fill(c, f, at, cy - t / 2, x1 - at, t); break;
        case 3: sx_fill(c, f, cx - t / 2, at, t, y1 - at); break;
        }
    }
    if ((tv || th) && !horiz_dbl && !vert_dbl)     /* with double lines the arms meet by themselves */
        sx_fill(c, f, cx - (tv ? tv : th) / 2, cy - (th ? th : tv) / 2, tv ? tv : th, th ? th : tv);
    /* double arms: two light lines; where each starts depends on what's beside it (╔ ╠ ╬ ╒ ╞) */
    for (int k = 0; k < 4; k++) {
        if (a[k] != 3)
            continue;
        int vert = k & 1;
        for (int side = -1; side <= 1; side += 2) { /* the line on the up / left side, then down / right */
            int beside = vert ? a[side < 0 ? 0 : 2] : a[side < 0 ? 1 : 3];
            int other = vert ? a[side < 0 ? 2 : 0] : a[side < 0 ? 3 : 1];
            int start;                              /* signed: how far before (-) or past (+) the middle it starts */
            if (beside == 3)
                start = d;                          /* at the double line beside it: an inner corner */
            else if (beside)
                start = 0;                          /* at the single line beside it */
            else
                start = other == 3 ? -d : other ? 0 : -d;   /* outer corner, at a single line, or straight on */
            int pos = (vert ? cx : cy) + side * d - lt / 2;
            switch (k) {
            case 0: sx_fill(c, f, x0, pos, cx - start + lt - lt / 2 - x0, lt); break;
            case 1: sx_fill(c, f, pos, y0, lt, cy - start + lt - lt / 2 - y0); break;
            case 2: sx_fill(c, f, cx + start - lt / 2, pos, x1 - (cx + start - lt / 2), lt); break;
            case 3: sx_fill(c, f, pos, cy + start - lt / 2, lt, y1 - (cy + start - lt / 2)); break;
            }
        }
    }
#undef THICK
}

/* the line shown in row y of the window, counting the scrollback we're looking at */
static const Cell *shown_line(int y, int *width)
{
    int back = T.view_off - y;      /* > 0: from the scrollback */
    if (!T.on_alt && back > 0) {
        Cell *l = T.sb[(T.sb_head + T.sb_n - back) % T.sb_max];
        *width = (int) l[0].ch;
        return l + 1;
    }
    *width = T.cols;
    return line(y - T.view_off);
}

static int in_selection(int x, int y_abs)
{
    if (!T.sel_active)
        return 0;
    int x0 = T.sel_x0, y0 = T.sel_y0, x1 = T.sel_x1, y1 = T.sel_y1;
    if (y0 > y1 || (y0 == y1 && x0 > x1)) {
        int t;
        t = x0, x0 = x1, x1 = t;
        t = y0, y0 = y1, y1 = t;
    }
    if (y_abs < y0 || y_abs > y1)
        return 0;
    if (y_abs == y0 && x < x0)
        return 0;
    if (y_abs == y1 && x > x1)
        return 0;
    return 1;
}

/* absolute row: 0 is the oldest scrollback line */
static int abs_row(int window_row)
{
    return (T.on_alt ? 0 : T.sb_n) - T.view_off + window_row;
}

/* A see-through window (32 bits, for its opacity) whose background is fully opaque says so
 * (_NET_WM_OPAQUE_REGION): the compositor then copies it straight, like any other window, instead of
 * blending it and drawing everything under it again. Said again when the size or opacity changes. */
static void tell_opaque(SxWindow *w, int argb)
{
    static int last_w = -1, last_h = -1, last_opaque = -1;
    int opaque = argb && T.opacity >= 100;
    if (w->w == last_w && w->h == last_h && opaque == last_opaque)
        return;
    last_w = w->w, last_h = w->h, last_opaque = opaque;
    Atom a = XInternAtom(T.app->dpy, "_NET_WM_OPAQUE_REGION", False);
    if (opaque) {
        long r[4] = { 0, 0, w->w, w->h };
        XChangeProperty(T.app->dpy, w->win, a, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) r, 4);
    } else {
        XDeleteProperty(T.app->dpy, w->win, a);
    }
}

static int in_hover(int x, int ay);     /* the link under the mouse (further down, with the links) */

/* the scrollback: where we are, a thin bar on the right edge (the whole height is the scrollback
 * plus the screen; the thumb is the part in view). Drawn by paint, held and dragged with the mouse
 * (view_press): the same numbers for both. */
typedef struct {
    int x, bw, m, track;            /* its left edge, width, margin, the track's height */
    int top, bh;                    /* the thumb: from the track's top, its height */
    int total;                      /* the scrollback plus the screen, in lines */
} Bar;

static int bar_geom(SxWindow *w, Bar *b)     /* its numbers, shown or not (a drag goes on at the bottom) */
{
    if (T.sb_n <= 0 || T.on_alt)
        return 0;
    SxApp *a = w->app;
    b->total = T.sb_n + T.rows;
    b->bw = sx_pt(a, 3) > 3 ? sx_pt(a, 3) : 3;
    b->m = sx_pt(a, 1.5);
    b->x = w->w - b->bw - b->m;
    b->track = w->h - 2 * b->m;
    b->bh = b->track * T.rows / b->total;
    b->top = b->track * (T.sb_n - T.view_off) / b->total;
    if (b->bh < sx_pt(a, 18))
        b->bh = sx_pt(a, 18);
    if (b->top + b->bh > b->track)
        b->top = b->track - b->bh;
    return 1;
}

static int bar_at(SxWindow *w, Bar *b)       /* shown whenever there's a scrollback */
{
    return bar_geom(w, b);
}

/* the thumb's top at y (in the track): the view there, newest at the bottom */
static void bar_to(const Bar *b, int top)
{
    int off = b->track > 0 ? T.sb_n - (int) ((long) top * b->total / b->track) : T.view_off;
    if (off > T.sb_n)
        off = T.sb_n;
    if (off < 0)
        off = 0;
    if (off != T.view_off) {
        T.view_off = off;
        sx_window_redraw(T.win);
    }
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    tell_opaque(w, c->argb);
    XftColor bg0 = color(T.def_bg);
    if (c->argb && T.opacity < 100) {
        /* see-through: Render wants the colour premultiplied by its alpha */
        XRenderColor rc = bg0.color;
        rc.red = (unsigned short) (rc.red * T.opacity / 100);
        rc.green = (unsigned short) (rc.green * T.opacity / 100);
        rc.blue = (unsigned short) (rc.blue * T.opacity / 100);
        rc.alpha = (unsigned short) (0xffff * T.opacity / 100);
        XftColorAllocValue(T.app->dpy, T.app->visual, T.app->cmap, &rc, &bg0);
    }
    sx_fill(c, &bg0, 0, 0, w->w, w->h);
    sug_update();                       /* the suggestion for the line as it is now */
    if (FIND.open) {                    /* the find bar: the desktop theme's, readable on any terminal */
        int bh = bar_height();
        sx_fill(c, &T.app->theme.bg, 0, w->h - bh, w->w, bh);
        sx_fill(c, &T.app->theme.border, 0, w->h - bh, w->w, 1);
    }
    int cy = cursor_row();
    for (int y = 0; y < T.rows; y++) {
        int width;
        const Cell *l = shown_line(y, &width);
        if (!l)
            continue;
        static Cell with_sug[1024];     /* the cursor's line with the suggestion in its empty cells */
        if (SUG.n && y == T.cur.y && T.view_off == 0 && T.cols <= 1024) {
            memcpy(with_sug, l, sizeof *l * (size_t) T.cols);
            for (int i = 0; i < SUG.n && T.cur.x + i < T.cols; i++) {
                Cell *c = &with_sug[T.cur.x + i];
                *c = (Cell) { .ch = SUG.cp[i], .fg = 8, .bg = c->bg };      /* bright black: the quiet one */
            }
            l = with_sug;
        }
        int py = T.pad + y * T.ch, ay = abs_row(y);
        /* The row in runs: neighbours with the same colours, font and lines are drawn together,
         * one background fill and one text call per run (not one per character). Each character
         * still gets its own x, so wide ones and fallback fonts stay on the grid. */
        XftCharSpec spec[512];
        int x = 0;
        while (x < T.cols && x < width) {
            uint32_t fg = 0, bg = 0;
            XftFont *font = NULL;
            int lines = 0, start = x, n = 0, end = x;
            for (; x < T.cols && x < width; x++) {
                const Cell *cell = &l[x];
                if (cell->ch == WIDE_TAIL)
                    continue;
                uint32_t cfg = rgb_of(cell->fg, 1), cbg = rgb_of(cell->bg, 0);
                if (cell->attr & A_BOLD && !(cell->fg & (COL_DEFAULT | COL_RGB)) && (cell->fg & 0xff) < 8)
                    cfg = palette((int) (cell->fg & 0xff) + 8);   /* bold brightens the 8 base colours */
                int is_cursor = y == cy && x == T.cur.x && T.focused &&
                                cursor_shape() == 0 && !T.blink_off;     /* a block: the cell reversed */
                if (cell->attr & A_REVERSE) {
                    uint32_t t = cfg;
                    cfg = cbg, cbg = t;
                }
                /* selected, the cursor: in the terminal theme's colours, else reversed (again) */
                if (in_selection(x, ay)) {
                    if (T.has_sel)
                        cbg = T.sel_col;
                    else {
                        uint32_t t = cfg;
                        cfg = cbg, cbg = t;
                    }
                }
                if (is_cursor) {
                    if (T.has_cur)
                        cbg = T.cur_col, cfg = T.def_bg;
                    else {
                        uint32_t t = cfg;
                        cfg = cbg, cbg = t;
                    }
                }
                if (cell->attr & A_DIM)
                    cfg = (cfg >> 1) & 0x7f7f7f;
                int ink = cell->ch && cell->ch != ' ';
                XftFont *cf = !ink ? NULL : drawn_art(cell->ch) ? BOX_FONT : font_for(cell->ch, cell->attr);
                int cl = (cell->attr & (A_UNDER | A_STRIKE)) | (in_hover(x, ay) ? A_UNDER : 0);   /* the link under the mouse */
                if (x > start) {
                    /* a blank cell joins any run with its background; ink must match the run's */
                    int same = cbg == bg && cl == lines && (!ink || !font || (cf == font && cfg == fg));
                    if (!same || n == (int) (sizeof spec / sizeof spec[0]))
                        break;
                }
                if (x == start || (ink && !font)) {
                    fg = cfg;
                    if (ink)
                        font = cf;
                }
                bg = cbg;
                lines = cl;
                if (ink) {
                    spec[n].ucs4 = cell->ch;
                    spec[n].x = (short) (T.pad + x * T.cw);
                    spec[n].y = (short) (py + T.font->ascent);
                    n++;
                    if (cell->comb && cf != BOX_FONT && n < (int) (sizeof spec / sizeof spec[0])) {   /* its mark, on it */
                        spec[n] = spec[n - 1];
                        spec[n].ucs4 = cell->comb;
                        n++;
                    }
                }
                end = x + ((x + 1 < width && l[x + 1].ch == WIDE_TAIL) ? 2 : 1);
            }
            int px = T.pad + start * T.cw, pw = (end - start) * T.cw;
            if (bg != T.def_bg) {
                XftColor b = color(bg);
                sx_fill(c, &b, px, py, pw, T.ch);
            }
            if (n || lines) {
                XftColor f = color(fg);
                if (n && font == BOX_FONT)
                    for (int i = 0; i < n; i++)
                        draw_art(c, spec[i].ucs4, spec[i].x, py, &f, fg, bg);
                else if (n)
                    XftDrawCharSpec(c->xft, &f, font, spec, n);
                if (lines & A_UNDER)
                    sx_fill(c, &f, px, py + T.font->ascent + 1, pw, 1);
                if (lines & A_STRIKE)
                    sx_fill(c, &f, px, py + T.ch / 2, pw, 1);
            }
            if (x == start)
                x++;                                /* a lone wide tail: never stuck */
        }
    }
    /* a bar or an underline, over the cell; without the keyboard thinner, and a block only its outline */
    if (cy >= 0 && (T.focused ? cursor_shape() && !T.blink_off : 1)) {
        XftColor f = color(T.has_cur ? T.cur_col : T.def_fg);
        int px = T.pad + T.cur.x * T.cw, py = T.pad + cy * T.ch;
        int t = (T.focused ? 2 : 1) * ((T.ch + 8) / 16 > 0 ? (T.ch + 8) / 16 : 1);
        if (cursor_shape() == 1)
            sx_fill(c, &f, px, py, t, T.ch);
        else if (cursor_shape() == 2)
            sx_fill(c, &f, px, py + T.ch - t, T.cw, t);
        else {
            sx_fill(c, &f, px, py, T.cw, 1);
            sx_fill(c, &f, px, py + T.ch - 1, T.cw, 1);
            sx_fill(c, &f, px, py, 1, T.ch);
            sx_fill(c, &f, px + T.cw - 1, py, 1, T.ch);
        }
    }
    if (T.flashing) {                   /* the bell: the text colour over everything, a quarter strong */
        XRenderColor rc = { (unsigned short) ((T.def_fg >> 16 & 0xff) * 257 / 4),
                            (unsigned short) ((T.def_fg >> 8 & 0xff) * 257 / 4),
                            (unsigned short) ((T.def_fg & 0xff) * 257 / 4), 0xffff / 4 };   /* premultiplied */
        XftColor fl;
        XftColorAllocValue(T.app->dpy, T.app->visual, T.app->cmap, &rc, &fl);
        sx_fill(c, &fl, 0, 0, w->w, w->h);
    }
    Bar b;                              /* the scrollback bar, when there is one */
    if (bar_at(w, &b)) {
        sx_rrect(c, &w->app->theme.border, b.x, b.m, b.bw, b.track, b.bw / 2);
        sx_rrect(c, &w->app->theme.accent, b.x, b.m + b.top, b.bw, b.bh, b.bw / 2);
    }
}

/* ---- the clipboard: we own PRIMARY (the selection) and CLIPBOARD (Ctrl+Shift+C) ---- */
static const Cell *line_abs(int ay, int *width)
{
    int sbn = T.on_alt ? 0 : T.sb_n;
    *width = T.cols;
    if (ay < sbn) {
        Cell *l = T.sb[(T.sb_head + ay) % T.sb_max];
        *width = (int) l[0].ch;
        return l + 1;
    }
    if (ay - sbn < T.rows)
        return line(ay - sbn);
    return NULL;
}

/* cells a … b of a line as UTF-8 text (*s), and where each cell starts in it (*at, at[n] = the
 * end); empty cells are blanks. The length, -1 out of memory; free both */
static int cells_text(const Cell *l, int a, int b, char **s, int **at)
{
    int n = b - a + 1;
    *s = malloc((size_t) n * 4 + 1);
    *at = malloc(sizeof(int) * (size_t) (n + 1));
    if (!*s || !*at) {
        free(*s), free(*at);
        return -1;
    }
    int len = 0;
    for (int i = 0; i < n; i++) {
        (*at)[i] = len;
        uint32_t ch = l[a + i].ch;
        if (ch != WIDE_TAIL)
            len += utf8_put(ch ? ch : ' ', *s + len);
    }
    (*at)[n] = len;
    (*s)[len] = 0;
    return len;
}

/* ---- Ctrl+Shift+F: find in the scrollback (the bar: FIND, above layout) ---- */
static void find_show(int open)
{
    FIND.open = open;
    FIND.have = 0;
    sx_widget_show(FIND.label, open);
    sx_widget_show(FIND.entry, open);
    sx_widget_show(FIND.note, open);
    sx_label_set(FIND.note, "");
    sx_window_focus(T.win, open ? FIND.entry : T.view);
    sx_window_relayout(T.win);
    sx_window_redraw(T.win);
}

/* t at s, upper and lower case the same (ASCII; other letters as they are) */
static int same_text(const char *s, const char *t, size_t n)
{
    for (size_t i = 0; i < n; i++) {
        unsigned char a = (unsigned char) s[i], b = (unsigned char) t[i];
        if (a >= 'A' && a <= 'Z')
            a = (unsigned char) (a + 32);
        if (b >= 'A' && b <= 'Z')
            b = (unsigned char) (b + 32);
        if (a != b)
            return 0;
    }
    return 1;
}

/* Enter: the next one up (older), Shift+Enter: the next one down; once round, then "Not found."
 * Found: selected (Ctrl+Shift+C copies it) and in sight */
static void find_go(int newer)
{
    const char *t = sx_entry_get(FIND.entry);
    size_t tl = strlen(t);
    if (!tl)
        return;
    int sbn = T.on_alt ? 0 : T.sb_n, total = sbn + T.rows;
    int ay = FIND.ay, from = FIND.x;
    if (!FIND.have || ay >= total) {    /* the first time: from the bottom (or the top) */
        ay = newer ? 0 : total - 1;
        from = newer ? -1 : 1 << 30;
    }
    for (int step = 0; step <= total; step++) {
        int lw;
        const Cell *l = line_abs(ay, &lw);
        char *s;
        int *at;
        if (l && lw > 0 && cells_text(l, 0, lw - 1, &s, &at) >= 0) {
            int hit = -1, end = -1;
            for (int k = 0; k < lw; k++) {
                int c = newer ? k : lw - 1 - k;
                if ((newer ? c <= from : c >= from) || l[c].ch == WIDE_TAIL)
                    continue;
                if ((size_t) (at[lw] - at[c]) >= tl && same_text(s + at[c], t, tl)) {
                    hit = c;
                    end = c;
                    while (end + 1 < lw && at[end + 1] < at[c] + (int) tl)
                        end++;
                    break;
                }
            }
            free(s), free(at);
            if (hit >= 0) {
                FIND.have = 1, FIND.ay = ay, FIND.x = hit;
                T.sel_x0 = hit, T.sel_x1 = end, T.sel_y0 = T.sel_y1 = ay;
                T.sel_active = 1, T.selecting = 0;
                if (ay < sbn - T.view_off || ay > sbn - T.view_off + T.rows - 1) {
                    T.view_off = sbn - ay + T.rows / 2;     /* in the middle */
                    if (T.view_off > sbn)
                        T.view_off = sbn;
                    if (T.view_off < 0)
                        T.view_off = 0;
                }
                sx_label_set(FIND.note, "");
                sx_window_redraw(T.win);
                return;
            }
        }
        ay = newer ? (ay + 1) % total : (ay + total - 1) % total;
        from = newer ? -1 : 1 << 30;
    }
    sx_label_set(FIND.note, _("Not found."));
    sx_window_relayout(T.win);
}

static void own(Atom which);            /* the clipboard, further down */

/* the find bar's keys: Enter, Shift+Enter, Escape, and Ctrl+Shift+C copies what was found (plain
 * Ctrl+C is the field's own copy); only while its field has the keyboard: an Escape in the
 * terminal stays the program's */
static int on_window_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) data;
    if (ks == XK_F11 && !(state & (ShiftMask | ControlMask | Mod1Mask | Mod4Mask)) && !w->app->embed) {
        sx_window_full(w, -1);          /* as every slynx program (and the other terminals); Esc is the program's */
        return 1;
    }
    if (!FIND.open || w->focus != FIND.entry)
        return 0;
    if (ks == XK_Escape) {
        find_show(0);
        return 1;
    }
    if ((state & ControlMask) && (state & ShiftMask) && (ks == XK_C || ks == XK_c)) {
        if (T.sel_active)
            own(T.a_clipboard);
        return 1;
    }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        find_go(state & ShiftMask);
        return 1;
    }
    return 0;
}

static char *selection_text(void)
{
    int x0 = T.sel_x0, y0 = T.sel_y0, x1 = T.sel_x1, y1 = T.sel_y1;
    if (y0 > y1 || (y0 == y1 && x0 > x1)) {
        int t;
        t = x0, x0 = x1, x1 = t;
        t = y0, y0 = y1, y1 = t;
    }
    size_t cap = 4096, len = 0;
    char *s = malloc(cap);
    for (int y = y0; y <= y1; y++) {
        int lw;
        const Cell *l = line_abs(y, &lw);
        if (!l)
            continue;
        int from = y == y0 ? x0 : 0, to = y == y1 ? x1 : lw - 1, last = from - 1;
        for (int x = from; x <= to && x < lw; x++)          /* trailing blanks don't count */
            if (l[x].ch && l[x].ch != ' ' && l[x].ch != WIDE_TAIL)
                last = x;
        int goes_on = y < y1 && lw > 0 && (l[lw - 1].attr & A_WRAP);
        if (goes_on)                        /* one line with the next: its blanks count (0: no room for a wide one) */
            last = l[lw - 1].ch ? lw - 1 : lw - 2;
        for (int x = from; x <= last; x++) {
            if (len + 16 > cap)
                s = realloc(s, cap *= 2);
            if (l[x].ch == WIDE_TAIL)
                continue;
            len += (size_t) utf8_put(l[x].ch ? l[x].ch : ' ', s + len);
            if (l[x].comb)                  /* its mark comes along (é stays é) */
                len += (size_t) utf8_put(l[x].comb, s + len);
        }
        if (y < y1 && !goes_on) {
            if (len + 2 > cap)
                s = realloc(s, cap *= 2);
            s[len++] = '\n';
        }
    }
    s[len] = 0;
    return s;
}

static void own(Atom which)
{
    char **buf = which == XA_PRIMARY ? &T.clip_primary : &T.clip_clipboard, *text = selection_text();
    if (which != XA_PRIMARY && !text[strspn(text, " \n")]) {     /* nothing in it: what was copied elsewhere stays */
        free(text);
        return;
    }
    free(*buf);
    *buf = text;
    XSetSelectionOwner(T.app->dpy, which, T.win->win, CurrentTime);
}

static Atom PASTE_FROM, PASTE_AS;           /* what the paste asked for (UTF-8 first, then STRING) */

static void paste(Atom which)
{
    PASTE_FROM = which;
    PASTE_AS = T.a_utf8;
    XConvertSelection(T.app->dpy, which, T.a_utf8, T.a_paste, T.win->win, CurrentTime);
}

static void paste_text(const char *s, size_t n)
{
    if (T.mode_bpaste)
        send("\033[200~", 6);
    /* newlines as Enter (CR), like every terminal. Escape and the other control characters (but
     * tab) are left out: a copied "command" from a web page or a file could carry ESC[201~ and end
     * the bracketed paste early, the rest then running as typed */
    for (size_t i = 0; i < n; i++) {
        unsigned char u = (unsigned char) s[i];
        if ((u < 0x20 && u != '\n' && u != '\r' && u != '\t') || u == 0x7f)
            continue;
        char c = s[i] == '\n' ? '\r' : s[i];
        send(&c, 1);
    }
    if (T.mode_bpaste)
        send("\033[201~", 6);
    T.view_off = 0;
}

static void on_xevent(SxWindow *w, XEvent *ev, void *data)
{
    (void) data;
    Display *d = w->app->dpy;
    if (ev->type == SelectionRequest) {
        /* someone pastes what we selected */
        XSelectionRequestEvent *r = &ev->xselectionrequest;
        XSelectionEvent reply = { .type = SelectionNotify, .display = d, .requestor = r->requestor,
                                  .selection = r->selection, .target = r->target, .property = None,
                                  .time = r->time };
        Atom prop = r->property ? r->property : r->target;
        if (r->target == T.a_targets) {
            Atom t[] = { T.a_targets, T.a_utf8, XA_STRING };
            XChangeProperty(d, r->requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char *) t, 3);
            reply.property = prop;
        } else if ((r->target == T.a_utf8 || r->target == XA_STRING) &&
                   (r->selection == XA_PRIMARY ? T.clip_primary : T.clip_clipboard)) {
            const char *clip = r->selection == XA_PRIMARY ? T.clip_primary : T.clip_clipboard;
            char *l1 = r->target == XA_STRING ? sx_utf8_to_latin1(clip) : NULL;   /* an old program */
            const char *give = l1 ? l1 : clip;
            XChangeProperty(d, r->requestor, prop, r->target, 8, PropModeReplace, (const unsigned char *) give,
                            (int) strlen(give));
            free(l1);
            reply.property = prop;
        }
        XSendEvent(d, r->requestor, False, 0, (XEvent *) &reply);
    } else if (ev->type == SelectionNotify && ev->xselection.property == T.a_paste) {
        /* what we asked to paste has arrived */
        Atom type;
        int fmt;
        unsigned long n, after;
        unsigned char *val = NULL;
        if (XGetWindowProperty(d, w->win, T.a_paste, 0, 1 << 24, True, AnyPropertyType, &type, &fmt, &n, &after,
                               &val) == Success && val) {
            char *u = type == XA_STRING ? sx_latin1_to_utf8((char *) val, n) : NULL;    /* Latin-1 → ours */
            if (u)
                paste_text(u, strlen(u));
            else
                paste_text((char *) val, n);
            free(u);
            XFree(val);
        }
    } else if (ev->type == SelectionNotify && ev->xselection.property == None && PASTE_AS == T.a_utf8) {
        /* an old program without UTF-8: ask for STRING */
        PASTE_AS = XA_STRING;
        XConvertSelection(d, PASTE_FROM, XA_STRING, T.a_paste, w->win, CurrentTime);
    } else if (ev->type == SelectionClear) {
        if (ev->xselectionclear.selection == XA_PRIMARY) {
            T.sel_active = 0;
            sx_window_redraw(w);
        }
    } else if (ev->type == FocusIn || ev->type == FocusOut) {
        T.focused = ev->type == FocusIn;
        blink_restart();
        if (T.focus_report)
            send(T.focused ? "\033[I" : "\033[O", 3);
        sx_window_redraw(w);
    }
}

/* ---- keys ---- */
static void zoom(int step);              /* further down, with the theme */
static void on_select_all(SxMenu *m, int item, void *data);    /* the right-click menu's, further down */
static void on_new_window(SxMenu *m, int item, void *data);

static int view_key(SxWidget *wd, KeySym ks, const char *text, unsigned state)
{
    (void) wd;
    blink_restart();                    /* typing: the cursor stays in sight */
    if (HELD) {                     /* --hold and the program has ended: Enter or Escape closes */
        if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_Escape)
            T.app->quit = 1;
        return 1;
    }
    int ctrl = state & ControlMask, shift = state & ShiftMask, alt = state & Mod1Mask;
    if (ctrl && !alt) {                 /* zoom: Ctrl + Plus (= too), Minus, 0 */
        if (ks == XK_plus || ks == XK_equal || ks == XK_KP_Add) {
            zoom(1);
            return 1;
        }
        if (ks == XK_minus || ks == XK_underscore || ks == XK_KP_Subtract) {
            zoom(-1);
            return 1;
        }
        if (ks == XK_0 || ks == XK_KP_0 || ks == XK_KP_Insert) {
            zoom(0);
            return 1;
        }
    }
    if (ctrl && shift && (ks == XK_C || ks == XK_c)) {
        if (T.sel_active)
            own(T.a_clipboard);
        return 1;
    }
    if (ctrl && shift && (ks == XK_V || ks == XK_v)) {
        paste(T.a_clipboard);
        return 1;
    }
    if (shift && ks == XK_Insert) {
        paste(XA_PRIMARY);
        return 1;
    }
    if (ctrl && shift && !alt && (ks == XK_A || ks == XK_a)) {
        on_select_all(NULL, 0, NULL);
        return 1;
    }
    if (ctrl && shift && !alt && (ks == XK_N || ks == XK_n)) {
        on_new_window(NULL, 0, NULL);
        return 1;
    }
    if (ctrl && shift && !alt && (ks == XK_F || ks == XK_f)) {
        if (FIND.open)
            sx_window_focus(T.win, FIND.entry);
        else
            find_show(1);
        return 1;
    }
    /* Shift+Home / Shift+End: the top / the bottom of the scrollback; on the alternate screen (mc,
     * vim, nano) they stay the program's, which selects with them */
    if (shift && !ctrl && !alt && !T.on_alt && (ks == XK_Home || ks == XK_End)) {
        T.view_off = ks == XK_Home ? T.sb_n : 0;
        sx_window_redraw(T.win);
        return 1;
    }
    if (shift && (ks == XK_Prior || ks == XK_Next)) {
        int page = T.rows - 1;
        T.view_off += ks == XK_Prior ? page : -page;
        if (T.view_off > T.sb_n)
            T.view_off = T.sb_n;
        if (T.view_off < 0)
            T.view_off = 0;
        sx_window_redraw(T.win);
        return 1;
    }
    if (ks == XK_Right && !ctrl && !alt && !shift && SUG.on) {    /* → takes the suggestion */
        sug_update();
        if (SUG.n) {
            send(SUG.rest, strlen(SUG.rest));
            SUG.n = 0;
            T.view_off = 0;
            return 1;
        }
    }
    if (ks == XK_Return || ks == XK_KP_Enter)
        sug_remember();
    /* xterm's way to say which modifiers are held: 1 + shift + 2·alt + 4·ctrl */
    int mod = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
    const char *seq = NULL;
    char buf[32];
    struct { KeySym ks; char fin; } CURSOR[] = {
        { XK_Up, 'A' }, { XK_Down, 'B' }, { XK_Right, 'C' }, { XK_Left, 'D' }, { XK_Home, 'H' }, { XK_End, 'F' },
        { XK_KP_Up, 'A' }, { XK_KP_Down, 'B' }, { XK_KP_Right, 'C' }, { XK_KP_Left, 'D' }, { XK_KP_Home, 'H' },
        { XK_KP_End, 'F' },
    };
    for (size_t i = 0; i < sizeof CURSOR / sizeof CURSOR[0]; i++)
        if (ks == CURSOR[i].ks) {
            if (mod > 1)
                snprintf(buf, sizeof buf, "\033[1;%d%c", mod, CURSOR[i].fin);
            else
                snprintf(buf, sizeof buf, "\033%c%c", T.mode_appcursor ? 'O' : '[', CURSOR[i].fin);
            seq = buf;
        }
    struct { KeySym ks; int n; } TILDE[] = {
        { XK_Insert, 2 }, { XK_Delete, 3 }, { XK_Prior, 5 }, { XK_Next, 6 }, { XK_KP_Insert, 2 },
        { XK_KP_Delete, 3 }, { XK_KP_Prior, 5 }, { XK_KP_Next, 6 }, { XK_F5, 15 }, { XK_F6, 17 }, { XK_F7, 18 },
        { XK_F8, 19 }, { XK_F9, 20 }, { XK_F10, 21 }, { XK_F11, 23 }, { XK_F12, 24 },
    };
    /* F11 is full screen (on_window_key): Shift+F11 is the program's F11 then */
    int plain = ks == XK_F11 && mod == 2 && !wd->win->app->embed;
    for (size_t i = 0; !seq && i < sizeof TILDE / sizeof TILDE[0]; i++)
        if (ks == TILDE[i].ks) {
            if (mod > 1 && !plain)
                snprintf(buf, sizeof buf, "\033[%d;%d~", TILDE[i].n, mod);
            else
                snprintf(buf, sizeof buf, "\033[%d~", TILDE[i].n);
            seq = buf;
        }
    if (!seq && ks >= XK_F1 && ks <= XK_F4) {
        if (mod > 1)
            snprintf(buf, sizeof buf, "\033[1;%d%c", mod, (char) ('P' + (ks - XK_F1)));
        else
            snprintf(buf, sizeof buf, "\033O%c", (char) ('P' + (ks - XK_F1)));
        seq = buf;
    }
    if (!seq && ks == XK_BackSpace)
        seq = alt ? "\033\177" : ctrl ? "\b" : "\177";
    if (!seq && ks == XK_ISO_Left_Tab)
        seq = "\033[Z";
    if (!seq && (ks == XK_Return || ks == XK_KP_Enter))
        seq = alt ? "\033\r" : "\r";
    if (seq) {
        send(seq, strlen(seq));
        T.view_off = 0;
        return 1;
    }
    size_t n = strlen(text);
    if (n) {
        if (alt)
            send("\033", 1);            /* Alt+x = ESC x, like xterm with metaSendsEscape */
        send(text, n);
        T.view_off = 0;
        if (T.sel_active && !shift) {   /* typing: the highlight goes (the text stays for a middle click) */
            T.sel_active = 0, T.selecting = 0, T.anchor = 0;
            sx_window_redraw(T.win);
        }
        return 1;
    }
    return 1;                           /* everything else stays with us (no Tab focus moving) */
}

/* ---- the mouse: select, paste, scroll ---- */
static void cell_at(int px, int py, int *cx, int *cy)
{
    *cx = (px - T.pad) / T.cw;
    *cy = (py - T.pad) / T.ch;
    if (*cx < 0) *cx = 0;
    if (*cx >= T.cols) *cx = T.cols - 1;
    if (*cy < 0) *cy = 0;
    if (*cy >= T.rows) *cy = T.rows - 1;
}

static int is_word(uint32_t ch)
{
    return ch && ch != ' ' && !strchr("\"'`()[]{}<>|;,", (int) (ch < 128 ? ch : 'a'));
}

/* ---- links: the one under the mouse underlined (an OSC 8 one says its address in a tip), Ctrl +
 * click opens it (xdg-open). A link goes on over lines slynxterm wrapped itself (A_WRAP on a line's
 * last cell), never over a line that just ends at the edge ---- */
static int url_char(uint32_t ch)
{
    return ch == WIDE_TAIL || (ch > ' ' && ch != 0x7F && (ch >= 128 || !strchr("\"'<>`{}|\\^", (int) ch)));
}

#define LINK_LINES 8                    /* how many wrapped lines one link may run over, up and down */
typedef struct {
    int a0, x0, a1, x1;                 /* from absolute row a0, column x0 to a1, x1 (both in) */
} Span;

typedef struct {
    int ay, x;
    const Cell *c;
} JCell;

/* line ay's last cell says it goes on below */
static int wraps(int ay)
{
    int lw;
    const Cell *l = line_abs(ay, &lw);
    return l && lw > 0 && (l[lw - 1].attr & A_WRAP);
}

/* the cells of the lines that are one with row ay (wrapped), in reading order; how many, -1 no memory */
static int joined(int ay, JCell **out)
{
    int a = ay, b = ay, lw;
    while (a > 0 && ay - a < LINK_LINES && wraps(a - 1))
        a--;
    while (b - ay < LINK_LINES && wraps(b) && line_abs(b + 1, &lw))
        b++;
    int total = 0;
    for (int r = a; r <= b; r++)
        if (line_abs(r, &lw))
            total += lw;
    JCell *j = malloc(sizeof *j * (size_t) (total > 0 ? total : 1));
    if (!j)
        return -1;
    int n = 0;
    for (int r = a; r <= b; r++) {
        const Cell *l = line_abs(r, &lw);
        for (int x = 0; l && x < lw; x++)
            j[n++] = (JCell) { r, x, &l[x] };
    }
    *out = j;
    return n;
}

/* cells i0 … i1 of a joined row as UTF-8 (*s), where each starts in it (*at); the length, -1 no memory */
static int jtext(const JCell *j, int i0, int i1, char **s, int **at)
{
    int n = i1 - i0 + 1;
    *s = malloc((size_t) n * 4 + 1);
    *at = malloc(sizeof(int) * (size_t) (n + 1));
    if (!*s || !*at) {
        free(*s), free(*at);
        return -1;
    }
    int len = 0;
    for (int i = 0; i < n; i++) {
        (*at)[i] = len;
        uint32_t ch = j[i0 + i].c->ch;
        if (ch != WIDE_TAIL)
            len += utf8_put(ch ? ch : ' ', *s + len);
    }
    (*at)[n] = len;
    (*s)[len] = 0;
    return len;
}

/* the link at (px, py): where it runs (*sp) and its address (*url, malloc'd); *osc8: an OSC 8 one.
 * A written one: http://, https://, file:// or www. up to the next blank, without what closes a
 * sentence after it (. , ; : ! ? and a ) or ] it didn't open). 1: there is one */
static int link_at(int px, int py, Span *sp, char **url, int *osc8)
{
    int cx, cy, lw;
    cell_at(px, py, &cx, &cy);
    int ay = abs_row(cy);
    const Cell *l = line_abs(ay, &lw);
    if (!l || cx >= lw)
        return 0;
    JCell *j;
    int n = joined(ay, &j);
    if (n <= 0)
        return 0;
    int ci = 0;
    while (ci < n && !(j[ci].ay == ay && j[ci].x == cx))
        ci++;
    int found = 0;
    uint32_t id = ci < n ? CELL_LINK(j[ci].c) : 0;
    if (ci == n) {
        free(j);
        return 0;
    }
    if (id) {                           /* OSC 8: the cells with its number, its address from the table */
        const char *u = link_uri(id);
        if (u) {
            int i0 = ci, i1 = ci;
            while (i0 > 0 && CELL_LINK(j[i0 - 1].c) == id)
                i0--;
            while (i1 < n - 1 && CELL_LINK(j[i1 + 1].c) == id)
                i1++;
            *sp = (Span) { j[i0].ay, j[i0].x, j[i1].ay, j[i1].x };
            *url = strdup(u);
            *osc8 = 1;
            found = *url != NULL;
        }
        free(j);
        return found;
    }
    if (!url_char(j[ci].c->ch)) {
        free(j);
        return 0;
    }
    int a = ci, b = ci;
    while (a > 0 && url_char(j[a - 1].c->ch))
        a--;
    while (b < n - 1 && url_char(j[b + 1].c->ch))
        b++;
    char *s;
    int *at;                                /* where each cell starts in s */
    int len = jtext(j, a, b, &s, &at);
    if (len < 0) {
        free(j);
        return 0;
    }
    int click = at[ci - a];
    static const char *const START[] = { "https://", "http://", "file://", "www." };
    int start = -1, skip = 0;               /* the last address that starts at or before the click */
    for (int i = 0; i <= click && i < len; i++)
        for (int k = 0; k < 4; k++) {
            int kl = (int) strlen(START[k]);
            if (strncmp(s + i, START[k], (size_t) kl))
                continue;
            /* www. only on its own: not the host of an http://www. we already have */
            char p = i > 0 ? s[i - 1] : ' ';
            if (k == 3 && ((p >= 'a' && p <= 'z') || (p >= 'A' && p <= 'Z') || (p >= '0' && p <= '9')
                           || strchr("/.-", p)))
                continue;
            start = i, skip = kl;
            break;
        }
    int end = len;
    while (start >= 0 && end > start + skip) {
        char c = s[end - 1];
        if (strchr(".,;:!?", c)) {
            end--;
            continue;
        }
        if (c == ')' || c == ']') {         /* (see http://x.org) — but http://x.org/a_(b) keeps it */
            char o = c == ')' ? '(' : '[';
            int opens = 0, closes = 0;
            for (int i = start; i < end; i++)
                opens += s[i] == o, closes += s[i] == c;
            if (closes > opens) {
                end--;
                continue;
            }
        }
        break;
    }
    found = start >= 0 && end > start + skip && click < end;
    if (found) {
        int k0 = a, k1 = b;                 /* its cells: from the one it starts in to the last before end */
        while (k0 < b && at[k0 - a] < start)
            k0++;
        while (k1 > k0 && at[k1 - a] >= end)
            k1--;
        *sp = (Span) { j[k0].ay, j[k0].x, j[k1].ay, j[k1].x };
        s[end] = 0;
        size_t sz = (size_t) (end - start) + 9;
        *url = malloc(sz);
        if (*url)
            snprintf(*url, sz, "%s%s", skip == 4 ? "https://" : "", s + start);
        *osc8 = 0;
        found = *url != NULL;
    }
    free(s), free(at), free(j);
    return found;
}

/* an address to xdg-open. An OSC 8 one comes from whatever printed it: only for a browser, mail, or
 * a file on this machine (ls --hyperlink writes file://thishost/path) */
static void open_url(const char *url, int osc8)
{
    char buf[1200];
    if (osc8 && !strncasecmp(url, "file://", 7)) {
        const char *host = url + 7, *path = strchr(host, '/');
        char me[256] = "";
        gethostname(me, sizeof me - 1);
        size_t hl = path ? (size_t) (path - host) : 0;
        if (!path || !(hl == 0 || (hl == 9 && !strncasecmp(host, "localhost", 9)) ||
                       (*me && hl == strlen(me) && !strncasecmp(host, me, hl))))
            return;                         /* a file on another machine: not ours to open */
        snprintf(buf, sizeof buf, "file://%s", path);
        url = buf;
    } else if (osc8 && strncasecmp(url, "http://", 7) && strncasecmp(url, "https://", 8) &&
               strncasecmp(url, "mailto:", 7)) {
        return;
    }
    char *argv[] = { "xdg-open", (char *) url, NULL };
    sx_spawn(argv, NULL);
}

/* Ctrl + click: the link there opened, 1; none there: 0 (a normal click) */
static int open_link(int px, int py)
{
    Span sp;
    char *url = NULL;
    int osc8 = 0;
    if (!link_at(px, py, &sp, &url, &osc8))
        return 0;
    open_url(url, osc8);
    free(url);
    return 1;
}

/* the link under the mouse: underlined, the hand; found again when the mouse moves */
static struct {
    int on;
    Span s;
    unsigned changed;                   /* CHANGED when found: new output makes it stale */
    int view_off;                       /* scrolled since: stale too */
} HOV;
static Cursor HAND;

static int in_hover(int x, int ay)
{
    if (!HOV.on || HOV.changed != CHANGED || HOV.view_off != T.view_off || !T.view->hover)
        return 0;
    return (ay > HOV.s.a0 || (ay == HOV.s.a0 && x >= HOV.s.x0)) && (ay < HOV.s.a1 || (ay == HOV.s.a1 && x <= HOV.s.x1));
}

static void hover_at(SxWidget *wd, int x, int y)
{
    Span sp;
    char *url = NULL;
    int osc8 = 0, on = link_at(x, y, &sp, &url, &osc8);
    int same = on == HOV.on && (!on || (!memcmp(&sp, &HOV.s, sizeof sp) && HOV.changed == CHANGED &&
                                        HOV.view_off == T.view_off));
    if (!same) {
        HOV.on = on;
        if (on)
            HOV.s = sp;
        HOV.changed = CHANGED;
        HOV.view_off = T.view_off;
        if (!HAND)
            HAND = XCreateFontCursor(T.app->dpy, XC_hand2);
        if (on)
            XDefineCursor(T.app->dpy, T.win->win, HAND);
        else
            XUndefineCursor(T.app->dpy, T.win->win);
        sx_widget_redraw(wd);
    }
    if (on && osc8) {                   /* its text can say anything: the real address beside it */
        int cx, cy;
        cell_at(x, y, &cx, &cy);
        sx_tip(wd, wd->x + T.pad + cx * T.cw, wd->y + T.pad + cy * T.ch, T.cw, T.ch, url);
    }
    free(url);
}

static void show_menu(void);            /* the right-click menu, further down */

/* the mouse for the program: code 0 1 2 left middle right, 64 65 wheel, +32 moving; a cell,
 * pressed or let go. SGR (1006): ESC [ < code ; col ; row M/m; else xterm's old bytes (cells up
 * to 223 only), where letting go is code 3 */
static void report(int code, int cx, int cy, int release, unsigned mask)
{
    if (T.mouse != 9)               /* X10 knows no modifiers */
        code += (mask & ShiftMask ? 4 : 0) + (mask & Mod1Mask ? 8 : 0) + (mask & ControlMask ? 16 : 0);
    char buf[48];
    int n;
    if (T.mouse_sgr) {
        n = snprintf(buf, sizeof buf, "\033[<%d;%d;%d%c", code, cx + 1, cy + 1, release ? 'm' : 'M');
    } else {
        if (release)
            code = (code & ~3) | 3;
        if (cx > 222) cx = 222;
        if (cy > 222) cy = 222;
        n = snprintf(buf, sizeof buf, "\033[M%c%c%c", 32 + code, 33 + cx, 33 + cy);
    }
    send(buf, (size_t) n);
}

static void view_press(SxWidget *wd, int x, int y, int button)
{
    (void) wd;
    unsigned mask = sx_pointer_mods(T.win);
    int shift = mask & ShiftMask;
    if ((button == Button4 || button == Button5) && (mask & ControlMask)) {   /* Ctrl + wheel: zoom */
        zoom(button == Button4 ? 1 : -1);
        return;
    }
    Bar b;
    if (button == Button1 && !shift && bar_at(T.win, &b) && x >= b.x - (T.view_off ? sx_pt(T.app, 6) : 0)) {
        /* the scrollback bar (scrolled back a little wider than drawn, to be hit; at the bottom
         * only the bar itself: the last column stays the text's): the thumb is held and dragged;
         * above or below it, a screen back or on */
        int top = b.m + b.top;
        if (y >= top && y < top + b.bh) {
            T.bar_drag = 1;
            T.bar_grab = y - top;
        } else {
            T.view_off += y < top ? T.rows : -T.rows;
            if (T.view_off > T.sb_n)
                T.view_off = T.sb_n;
            if (T.view_off < 0)
                T.view_off = 0;
            sx_window_redraw(T.win);
        }
        return;
    }
    if (T.mouse && !shift && button >= Button1 && button <= Button5) {   /* the program's */
        int cx, cy;
        cell_at(x, y, &cx, &cy);
        int code = button <= Button3 ? button - Button1 : 64 + (button - Button4);
        if (T.mouse == 9 && button > Button3)
            return;                 /* X10 has no wheel */
        report(code, cx, cy, 0, mask);
        if (button <= Button3)
            T.mouse_btn = code, T.mouse_cx = cx, T.mouse_cy = cy;
        return;
    }
    if (button == Button1 && (mask & ControlMask) && open_link(x, y))   /* Ctrl + click: a link */
        return;
    if ((button == Button4 || button == Button5) && T.on_alt && T.alt_scroll && !shift) {
        /* less, man: the wheel is the arrow keys */
        const char *k = button == Button4 ? (T.mode_appcursor ? "\033OA" : "\033[A")
                                          : (T.mode_appcursor ? "\033OB" : "\033[B");
        for (int i = 0; i < 3; i++)
            send(k, 3);
        return;
    }
    if (button == Button4 || button == Button5) {
        T.view_off += button == Button4 ? 3 : -3;
        if (T.view_off > (T.on_alt ? 0 : T.sb_n))
            T.view_off = T.on_alt ? 0 : T.sb_n;
        if (T.view_off < 0)
            T.view_off = 0;
        sx_window_redraw(T.win);
        return;
    }
    if (button == Button2) {
        paste(XA_PRIMARY);
        return;
    }
    if (button == Button3) {
        if (T.right_paste && !shift)
            paste(T.a_clipboard);
        else
            show_menu();
        return;
    }
    if (button != Button1)
        return;
    int cx, cy;
    cell_at(x, y, &cx, &cy);
    int ay = abs_row(cy);
    if (shift && (T.sel_active || T.anchor)) {  /* Shift + click: the selection's end here (scrolled or not) */
        T.sel_x1 = cx, T.sel_y1 = ay;
        T.sel_active = T.sel_x1 != T.sel_x0 || T.sel_y1 != T.sel_y0;
        T.selecting = 1;                    /* dragging on moves it further */
        T.slip = 0;
        T.drag_x = x, T.drag_y = y;
        own(XA_PRIMARY);
        if (T.copy_on_select)
            own(T.a_clipboard);
        sx_window_redraw(T.win);
        return;
    }
    Time now = T.win->last_click;           /* this click; T.last_click is the one before */
    if (now - T.last_click < 400 && T.sel_y0 == ay && abs(T.sel_x0 - cx) <= 1) {
        /* a double click: the word under the mouse */
        int lw;
        const Cell *l = line_abs(ay, &lw);
        int a = cx, b = cx;
        if (a > lw)                         /* a scrollback line kept narrower than the window now */
            a = b = lw;
        while (l && a > 0 && is_word(l[a - 1].ch))
            a--;
        while (l && b < lw - 1 && is_word(l[b + 1].ch))
            b++;
        T.sel_active = 1;
        T.sel_x0 = a, T.sel_x1 = b, T.sel_y0 = T.sel_y1 = ay;
        T.selecting = 0;
        own(XA_PRIMARY);
        if (T.copy_on_select)
            own(T.a_clipboard);
    } else {
        T.sel_active = 0;
        T.selecting = 1;
        T.slip = 1;
        T.press_x = x, T.press_y = y;
        T.anchor = 1;                       /* where a Shift + click later ends it */
        T.sel_x0 = T.sel_x1 = cx;
        T.sel_y0 = T.sel_y1 = ay;
    }
    T.last_click = now;
    sx_window_redraw(T.win);
}

/* the selection's end at the mouse (kept on the window's edge row while it's outside) */
static void sel_end_at(int x, int y)
{
    int cx, cy;
    cell_at(x, y, &cx, &cy);
    T.sel_x1 = cx;
    T.sel_y1 = abs_row(cy);
    T.sel_active = T.sel_x1 != T.sel_x0 || T.sel_y1 != T.sel_y0;
}

/* selecting with the mouse above or below the window: every 50 ms a line on, more the further out
 * (up to 10), the selection's end along with it; stops when the mouse is back or let go */
static void autoscroll_tick(SxApp *a, void *data)
{
    (void) data;
    T.autoscroll = 0;
    if (!T.selecting)
        return;
    int top = T.pad, bottom = T.pad + T.rows * T.ch, out = 0, dir = 0;
    if (T.drag_y < top)
        out = top - T.drag_y, dir = 1;          /* above: back into the scrollback */
    else if (T.drag_y >= bottom)
        out = T.drag_y - bottom + 1, dir = -1;  /* below: towards the newest */
    if (!dir)
        return;
    int lines = 1 + out / (T.ch > 0 ? T.ch : 1);
    if (lines > 10)
        lines = 10;
    int was = T.view_off, most = T.on_alt ? 0 : T.sb_n;
    T.view_off += dir * lines;
    if (T.view_off > most)
        T.view_off = most;
    if (T.view_off < 0)
        T.view_off = 0;
    sel_end_at(T.drag_x, T.drag_y);
    if (T.view_off != was || T.sel_active)
        sx_window_redraw(T.win);
    T.autoscroll = sx_after(a, 50, autoscroll_tick, NULL);
}

static void view_drag(SxWidget *wd, int x, int y)
{
    (void) wd;
    if (T.bar_drag) {                   /* the scrollback bar's thumb, held */
        Bar b;
        if (bar_geom(T.win, &b))
            bar_to(&b, y - b.m - T.bar_grab);
        return;
    }
    if (T.mouse_btn >= 0) {             /* held for the program: it hears the moves if it asked */
        int cx, cy;
        cell_at(x, y, &cx, &cy);
        if ((T.mouse == 1002 || T.mouse == 1003) && (cx != T.mouse_cx || cy != T.mouse_cy)) {
            report(T.mouse_btn + 32, cx, cy, 0, sx_pointer_mods(T.win));
            T.mouse_cx = cx, T.mouse_cy = cy;
        }
        return;
    }
    if (!T.selecting)
        return;
    if (T.slip && abs(x - T.press_x) < T.cw && abs(y - T.press_y) < T.ch / 2)
        return;                         /* a click, the hand moved a little: nothing is selected, nothing copied */
    T.slip = 0;
    T.drag_x = x, T.drag_y = y;
    sel_end_at(x, y);
    sx_window_redraw(T.win);
    int outside = y < T.pad || y >= T.pad + T.rows * T.ch;
    if (outside && !T.autoscroll)       /* past the top or bottom: it scrolls on by itself */
        T.autoscroll = sx_after(T.app, 50, autoscroll_tick, NULL);
}

static void view_release(SxWidget *wd, int x, int y, int inside)
{
    (void) wd; (void) inside;
    if (T.bar_drag) {
        T.bar_drag = 0;
        return;
    }
    if (T.mouse_btn >= 0) {
        int cx, cy;
        cell_at(x, y, &cx, &cy);
        if (T.mouse && T.mouse != 9)    /* X10 tells presses only */
            report(T.mouse_btn, cx, cy, 1, sx_pointer_mods(T.win));
        T.mouse_btn = -1;
        return;
    }
    if (T.selecting && T.sel_active) {
        own(XA_PRIMARY);                /* selected = copied to PRIMARY, the X way */
        if (T.copy_on_select)
            own(T.a_clipboard);         /* and to the clipboard, if you want it so */
    }
    T.selecting = 0;
    if (T.autoscroll) {
        sx_after_cancel(T.app, T.autoscroll);
        T.autoscroll = 0;
    }
}

/* the mouse moving with no button held: told to a program that asked for every move (1003) */
static void view_motion(SxWidget *wd, int x, int y)
{
    hover_at(wd, x, y);                 /* a link under it: underlined, the hand */
    if (T.mouse != 1003 || T.mouse_btn >= 0)
        return;
    int cx, cy;
    cell_at(x, y, &cx, &cy);
    if (cx == T.mouse_cx && cy == T.mouse_cy)
        return;
    T.mouse_cx = cx, T.mouse_cy = cy;
    report(32 + 3, cx, cy, 0, sx_pointer_mods(T.win));     /* moving (32), no button (3) */
}

static const SxClass VIEW = { .name = "terminal", .press = view_press, .drag = view_drag,
                              .release = view_release, .motion = view_motion, .key = view_key };

/* ---- the theme: the font (the colours: the terminal theme, read_theme) ---- */

/* the theme's font-mono, drawn the way the theme says; again when the theme changes (then the
 * remembered fallbacks go too: they were found for the old font) */
/* Ctrl + Plus / Minus / 0, Ctrl + wheel (as in xfce4-terminal): this window's font
 * bigger or smaller, a point a step; not saved (the font is set in slynxsys) */
static int ZOOM;

/* the theme's mono font with the zoom in it: "Terminus:size=14" two steps up → size=16 */
static void zoomed(const char *mono, char *out, size_t n)
{
    snprintf(out, n, "%s", mono);
    if (!ZOOM)
        return;
    FcPattern *p = FcNameParse((const FcChar8 *) mono);
    if (!p)
        return;
    double sz;
    if (FcPatternGetDouble(p, FC_PIXEL_SIZE, 0, &sz) == FcResultMatch) {
        sz += 2 * ZOOM;
        FcPatternDel(p, FC_PIXEL_SIZE);
        FcPatternAddDouble(p, FC_PIXEL_SIZE, sz < 7 ? 7 : sz);
    } else {
        if (FcPatternGetDouble(p, FC_SIZE, 0, &sz) != FcResultMatch)
            sz = 11;
        sz += ZOOM;
        FcPatternDel(p, FC_SIZE);
        FcPatternAddDouble(p, FC_SIZE, sz < 5 ? 5 : sz);
    }
    FcChar8 *name = FcNameUnparse(p);
    if (name) {
        snprintf(out, n, "%s", (const char *) name);
        free(name);
    }
    FcPatternDestroy(p);
}

static void load_fonts(void)
{
    SxApp *a = T.app;
    if (T.font) {
        if (T.font_bold != T.font)
            XftFontClose(a->dpy, T.font_bold);
        if (T.font_italic != T.font)
            XftFontClose(a->dpy, T.font_italic);
        XftFontClose(a->dpy, T.font);
        for (int i = 0; i < N_FALLBACK; i++)
            XftFontClose(a->dpy, FALLBACK[i].font);
        N_FALLBACK = 0;
        memset(CACHED, 0, sizeof CACHED);
        N_CACHED = 0;
        FcPatternDestroy(T.pattern);
    }
    const char *theme_mono = sx_theme_get("font-mono");
    char mono[400], spec[500], name[700];
    zoomed(theme_mono ? theme_mono : "monospace:size=11", mono, sizeof mono);
    T.font = sx_font_open(a, mono);
    snprintf(spec, sizeof spec, "%s:weight=bold", mono);
    T.font_bold = sx_font_open(a, spec);
    if (!T.font_bold)
        T.font_bold = T.font;
    snprintf(spec, sizeof spec, "%s:slant=italic", mono);
    T.font_italic = sx_font_open(a, spec);
    if (!T.font_italic)
        T.font_italic = T.font;
    char sized[400];
    sx_font_spec(a, mono, sized, sizeof sized);
    sx_font_name(a, sized, name, sizeof name);
    T.pattern = FcNameParse((const FcChar8 *) name);
    XGlyphInfo g;
    XftTextExtentsUtf8(a->dpy, T.font, (const FcChar8 *) "M", 1, &g);
    T.cw = g.xOff > 0 ? g.xOff : T.font->max_advance_width;
    T.ch = T.font->ascent + T.font->descent;
}

/* the window manager resizes in whole cells */
static void set_hints(void)
{
    XSizeHints *h = XAllocSizeHints();
    h->flags = PResizeInc | PBaseSize | PMinSize;
    h->width_inc = T.cw;
    h->height_inc = T.ch;
    h->base_width = h->base_height = 2 * T.pad;
    h->min_width = 20 * T.cw + 2 * T.pad;
    h->min_height = 5 * T.ch + 2 * T.pad;
    XSetWMNormalHints(T.app->dpy, T.win->win, h);
    XFree(h);
}

/* its colours (the terminal theme) and its own settings */
static void read_theme(void)
{
    SxTermColors tc;                /* the terminal theme in use (~/.config/slynx/terminal) */
    sx_term_colors(&tc);
    T.def_bg = tc.bg, T.def_fg = tc.fg;
    memcpy(T.pal, tc.color, sizeof T.pal);
    T.sel_col = tc.sel, T.has_sel = tc.has_sel;
    T.cur_col = tc.cursor, T.has_cur = tc.has_cursor;
    /* the rest: its own settings (~/.config/slynx/term), never the desktop theme's */
    T.opacity = sx_setting_int("term", "opacity", 100, 10, 100);
    T.copy_on_select = sx_setting_bool("term", "copy-on-select", 0);
    const char *rc = sx_setting_get("term", "right-click");
    T.right_paste = rc && !strcmp(rc, "paste");
    T.title_prog = sx_setting_bool("term", "title-program", 1);
    T.bell = sx_setting_bool("term", "bell", 0);
    const char *cs = sx_setting_get("term", "cursor");
    T.cur_shape = cs && !strcmp(cs, "bar") ? 1 : cs && !strcmp(cs, "underline") ? 2 : 0;
    T.cur_blink = sx_setting_bool("term", "cursor-blink", 0);
    SUG.on = sx_setting_bool("term", "suggest", 0);    /* drawing follows at once; bash's marks: new windows */
    blink_restart();
    T.shown_pg = -1;
    if (T.win && T.app)
        update_title();
}

/* its settings were saved in slynxsys: the same as a saved theme (only behaviour changes) */
static void settings_saved(SxApp *a, const char *prog, void *data)
{
    (void) a; (void) data;
    if (!strcmp(prog, "term") && T.win) {               /* the opacity shows at once too */
        read_theme();
        sx_window_redraw(T.win);
    } else if (!strcmp(prog, "term"))
        read_theme();
    else if (!strcmp(prog, "terminal") && T.win) {     /* another terminal theme: at once */
        read_theme();
        sx_window_redraw(T.win);
    }
}

/* the theme was saved: new font and colours; the window keeps its columns and rows */
static unsigned FONTS_SEEN;             /* the fonts_serial our fonts were opened at */

static void on_theme(SxApp *a, void *data)
{
    (void) data;
    read_theme();
    if (a->fonts_serial != FONTS_SEEN) {    /* only when the fonts changed: a theme is colours */
        FONTS_SEEN = a->fonts_serial;
        int cols = T.cols, rows = T.rows;
        load_fonts();
        set_hints();
        XResizeWindow(a->dpy, T.win->win, (unsigned) (cols * T.cw + 2 * T.pad), (unsigned) (rows * T.ch + 2 * T.pad));
        sx_window_relayout(T.win);
    }
    sx_window_redraw(T.win);
}

/* the zoom: step +1 / -1, 0 back to the theme's size; the window keeps its columns and rows */
static void zoom(int step)
{
    int was = ZOOM;
    ZOOM = step ? ZOOM + step : 0;
    if (ZOOM < -8)
        ZOOM = -8;
    if (ZOOM > 24)
        ZOOM = 24;
    if (ZOOM == was)
        return;
    int cols = T.cols, rows = T.rows;
    load_fonts();
    set_hints();
    XResizeWindow(T.app->dpy, T.win->win, (unsigned) (cols * T.cw + 2 * T.pad), (unsigned) (rows * T.ch + 2 * T.pad));
    sx_window_relayout(T.win);
    sx_window_redraw(T.win);
}

/* ---- the right-click menu ---- */
/* a program of ours, from next to this one (the build folder while developing), else from PATH;
 * twice forked, so it's nobody's child to wait for */
static void start_ours(const char *prog, const char *arg1, const char *arg2)
{
    char self[4096], path[4200];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    snprintf(path, sizeof path, "%s", prog);
    if (n > 0) {
        self[n] = 0;
        char *del = strstr(self, " (deleted)");
        if (del)
            *del = 0;
        char *slash = strrchr(self, '/');
        if (slash) {
            *slash = 0;
            snprintf(path, sizeof path, "%s/%s", self, prog);
            if (access(path, X_OK))
                snprintf(path, sizeof path, "%s", prog);
        }
    }
    pid_t p = fork();
    if (p == 0) {
        if (fork() == 0) {
            setsid();
            signal(SIGCHLD, SIG_DFL), signal(SIGPIPE, SIG_DFL);
            char *argv[] = { path, (char *) arg1, (char *) arg2, NULL };
            execvp(path, argv);
            _exit(127);
        }
        _exit(0);
    }
    if (p > 0)
        waitpid(p, NULL, 0);
}

static void on_copy(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    if (T.sel_active)
        own(T.a_clipboard);
}

static void on_paste(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    paste(T.a_clipboard);
}

static void on_select_all(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    T.sel_x0 = 0, T.sel_y0 = 0;
    T.sel_x1 = T.cols - 1, T.sel_y1 = (T.on_alt ? 0 : T.sb_n) + T.rows - 1;
    T.sel_active = 1;
    own(XA_PRIMARY);
    if (T.copy_on_select)
        own(T.a_clipboard);
    sx_window_redraw(T.win);
}

/* a new window, in the folder the shell is in now */
static void on_new_window(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    char link[64], cwd[4096];
    snprintf(link, sizeof link, "/proc/%d/cwd", (int) T.child);
    ssize_t n = readlink(link, cwd, sizeof cwd - 1);
    if (n > 0) {
        cwd[n] = 0;
        start_ours("slynxterm", "-d", cwd);
    } else {
        start_ours("slynxterm", NULL, NULL);
    }
}

static void on_settings(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    start_ours("slynxsys", "--page", "desktop/programs/slynxterm");
}

static SxMenu *MENU;

static void show_menu(void)
{
    if (!MENU) {                    /* made once, shown again and again */
        MENU = sx_menu_new(T.app);
        sx_menu_add(MENU, _("Copy"), on_copy, NULL);
        sx_menu_add(MENU, _("Paste"), on_paste, NULL);
        sx_menu_add(MENU, _("Select all"), on_select_all, NULL);
        sx_menu_add_separator(MENU);
        sx_menu_add(MENU, _("New window"), on_new_window, NULL);
        sx_menu_add_separator(MENU);
        sx_menu_add(MENU, _("Terminal settings…"), on_settings, NULL);
    }
    sx_menu_popup_at_pointer(MENU, 1);
}

/* ---- direct input from AIchatSX (order.c) ---- */
void term_order_start(SxApp *app, int (*inject)(const char *text, size_t len));
void term_order_stop(SxApp *app);

static void order_cr(SxApp *a, void *data)
{
    (void) a; (void) data;
    if (!HELD)
        send("\r", 1);
}

static int order_inject(const char *text, size_t len)
{
    if (HELD || T.pty < 0)
        return 0;
    while (len > 0 && (text[len - 1] == '\n' || text[len - 1] == '\r'))
        len--;
    if (!len)
        return 0;
    paste_text(text, len);
    sx_after(T.app, 50, order_cr, NULL);
    return 1;
}

/* ---- start ---- */

/* where a new terminal starts unless a folder is asked for (-d): slynxsys → slynxterm → Features →
 * Start in (term: start-in = home | desktop | folder, start-dir = the folder) */
static void start_folder(char *out, size_t n)
{
    const char *how = sx_setting_get("term", "start-in"), *home = getenv("HOME");
    out[0] = 0;
    if (!home || !how || !strcmp(how, "home"))
        return;
    if (!strcmp(how, "desktop")) {      /* XDG_DESKTOP_DIR="$HOME/Desktop" (user-dirs.dirs), else ~/Desktop */
        snprintf(out, n, "%s/Desktop", home);
        char p[1024], line[1024];
        const char *x = getenv("XDG_CONFIG_HOME");
        if (x && *x == '/')
            snprintf(p, sizeof p, "%s/user-dirs.dirs", x);
        else
            snprintf(p, sizeof p, "%s/.config/user-dirs.dirs", home);
        FILE *f = fopen(p, "r");
        while (f && fgets(line, sizeof line, f)) {
            char *v = strstr(line, "XDG_DESKTOP_DIR=\"");
            if (v != line)
                continue;
            v += 17;
            v[strcspn(v, "\"")] = 0;
            if (!strncmp(v, "$HOME", 5))
                snprintf(out, n, "%s%s", home, v + 5);
            else if (v[0] == '/')
                snprintf(out, n, "%s", v);
        }
        if (f)
            fclose(f);
        return;
    }
    const char *d = sx_setting_get("term", "start-dir");
    if (!d || !*d)
        return;
    if (d[0] == '~')
        snprintf(out, n, "%s%s", home, d + 1);
    else
        snprintf(out, n, "%s", d);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxterm"))
        return 0;
    char **cmd = NULL;
    const char *dir = NULL;
    unsigned long into = 0;             /* --into WINDOW: inside another program's window (slynxedit) */
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--into") && i + 1 < argc) {
            into = strtoul(argv[++i], NULL, 0);
        } else if (!strcmp(argv[i], "-e") && i + 1 < argc) {
            cmd = &argv[i + 1];
            break;
        } else if (!strcmp(argv[i], "-d") && i + 1 < argc) {
            dir = argv[++i];
        } else if (!strcmp(argv[i], "--hold")) {
            HOLD = 1;
        } else {
            fprintf(stderr, "slynxterm: unknown option %s\n", argv[i]);
            return 2;
        }
    }
    signal(SIGPIPE, SIG_IGN);
    static char own_dir[1024];
    if (!dir && !into) {                /* no folder asked for: Start in (a folder that's gone: home) */
        start_folder(own_dir, sizeof own_dir);
        struct stat sd;
        if (own_dir[0] && stat(own_dir, &sd) == 0 && S_ISDIR(sd.st_mode))
            dir = own_dir;
    }
    T.app = sx_open();
    if (!T.app)
        return 1;
    SxApp *a = T.app;
    /* the terminal theme in use (none chosen yet: the desktop theme's old terminal colours) */
    read_theme();
    a->embed = (Window) into;
    if (!into)
        sx_use_argb(a);                 /* the window can be see-through (its opacity) */
    load_fonts();
    FONTS_SEEN = a->fonts_serial;
    T.pad = sx_pt(a, 3);
    T.sb_max = sx_setting_int("term", "scrollback", 5000, 1000, 50000);   /* a window keeps its size */
    T.sb = calloc((size_t) T.sb_max, sizeof *T.sb);
    T.focused = 1;

    int cols = 100, rows = 30;
    T.win = sx_window_new(a, _("slynxterm"), sx_to_pt(a, cols * T.cw + 2 * T.pad), sx_to_pt(a, rows * T.ch + 2 * T.pad),
                          sx_to_pt(a, 20 * T.cw), sx_to_pt(a, 5 * T.ch), paint, NULL, NULL);
    sx_window_main(T.win);
    set_hints();
    a->on_theme = on_theme;
    a->on_settings = settings_saved;
    XClassHint ch = { "slynxterm", "slynxterm" };
    XSetClassHint(a->dpy, T.win->win, &ch);
    T.a_clipboard = XInternAtom(a->dpy, "CLIPBOARD", False);
    T.a_utf8 = XInternAtom(a->dpy, "UTF8_STRING", False);
    T.a_targets = XInternAtom(a->dpy, "TARGETS", False);
    T.a_paste = XInternAtom(a->dpy, "SLYNXTERM_PASTE", False);
    T.win->on_xevent = on_xevent;

    T.view = calloc(1, sizeof *T.view);
    T.view->cls = &VIEW;
    T.view->visible = T.view->focusable = 1;
    sx_window_add(T.win, T.view);
    sx_window_focus(T.win, T.view);
    FIND.label = sx_label_new(T.win, _("Find"), SX_LABEL_NORMAL);
    FIND.entry = sx_entry_new(T.win, "", "");
    sx_entry_search(FIND.entry, 1);
    FIND.note = sx_label_new(T.win, "", SX_LABEL_DIM);
    sx_widget_show(FIND.label, 0);
    sx_widget_show(FIND.entry, 0);
    sx_widget_show(FIND.note, 0);
    T.win->on_key = on_window_key;
    resize_grid(cols, rows);
    reset();
    blink_restart();                    /* a blinking cursor as set: its timer now the window is there */
    T.win->layout = layout;
    sx_window_relayout(T.win);          /* the view gets its size now, not only on the first resize */
    if (start_shell(cmd, dir)) {
        fprintf(stderr, "slynxterm: no pseudo-terminal\n");
        return 1;
    }
    sx_watch(a, T.pty, on_pty, NULL);
    term_order_start(a, order_inject);
    sx_after(a, 1000, title_tick, NULL);
    sx_main(a);
    term_order_stop(a);
    if (T.child > 0)
        kill(T.child, SIGHUP);
    sx_close(a);
    return 0;
}
