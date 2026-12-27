/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxedit: a code editor. A menu bar on top (File, View, Text: what the keys do, to find), a folder on
 * the left, the open files as tabs, the editor (libslynx's code widget: colours by language, from
 * the theme), a line at the bottom. No settings of its own window: ~/.config/slynx/edit, set in
 * slynxsys → Programs → slynxedit. A file keeps its encoding (UTF-8, its mark too, or Latin-1) and
 * its line endings (LF or CRLF); Text → Encoding / Line endings change them for the next Save.
 * One window: a file opened while one is open goes into it; a tab's right click (Own window, Side
 * by side) or a drag (the row, a half of the editor, another slynxedit window, the desktop) moves
 * it, with what isn't saved. Reload sits at the right, usable when the disk changed under yours.
 *
 *   slynxedit [FOLDER | FILE …]    a folder: on the left; files: opened (their folder on the left);
 *                                  nothing: a new, empty document to write in at once; the folder comes after, with File → Open a folder…, or
 *                                  File → Reopen last time brings back what was open last time (slynxsys →
 *                                  slynxedit → At start: "what was open last time" does that
 *                                  by itself, as it used to)
 *
 *   slynxedit --compare A B         a window with just those two, side by side, compared (millerSX's Compare)
 *
 *   On the left: the folder you work in, as a tree (a click opens a folder or a file); its name
 *   on top, and Open… next to it: millerSX comes up to choose one (millerSX --choose), a
 *   folder or a file. Each file is a tab with its ×; ● instead of the × when it isn't saved, and
 *   closing one of those asks (Save, Close without saving, Cancel). Save and Reload next to the
 *   tabs. A file changed on the disk (an AI, another program): reloaded by itself if you haven't
 *   changed it here; if you have, it's said and Reload (Ctrl+R) takes the disk's version.
 *
 *   Ctrl+Shift+A save every file with changes   Ctrl+T a terminal window in the file's folder
 *   Ctrl+S save   Ctrl+F find (Enter: the next, Shift+Enter: the one before, Esc or ×: done; back in
 *   the text the bar stays open but quiet: Enter is a new line there)
 *   its boxes: Wildcards, Regex (find.c), All open files, Selection only; Find all: a list of the lines
 *   Ctrl+H find and replace (Replace: this one, then the next; All: every one, one undo step); Replace…
 *   in the find bar opens it up the same way, with what you looked for
 *   Ctrl+N a new file (its first Save asks where)   Ctrl+Shift+S save as (the bar at the bottom)
 *   Suggestions as you type (its setting, off at first): at a line's end, from two letters on, the
 *   rest of a word quiet after the cursor, from this file, the other open ones, then the language's
 *   own words (lib/w_code.c); → takes it, or Tab (its setting)
 *   The line at the bottom counts the words (the selection's while there is one): 2 s after the
 *   typing stops, at once for a selection or another file; nothing is counted while you type
 *   Ctrl+J the selected lines (or this one and the next) become one; Ctrl+U upper case, Ctrl+L lower
 *   case, Ctrl+Alt+U each word's first letter: the selection, or the word at the cursor (Kate's keys)
 *   Ctrl+G go to a line   Ctrl+W close the tab   Ctrl+Tab / Ctrl+Shift+Tab the next / the one before
 *   Ctrl+Q quit (as the window's ×: what isn't saved is asked about)
 *   Ctrl+O open (millerSX chooses)   a middle click on a tab closes it too
 *   Ctrl+\\ (or Split) two files side by side: a click into a half makes it the current one, a tab
 *   goes into the current half; Compare (at the right of the tabs, only then) marks the lines that
 *   differ, the current file's as new, the other's as old (what's in the editors, saved or not);
 *   while the marks are on, the two scroll together, the lines both have level (where one side
 *   has lines the other hasn't, the other waits); Compare again, or one column again, and the marks go.
 *   ↑ ↓ beside it (F7 F8) go from change to change, ← → (Alt+← Alt+→) take the one you're at over
 *   to that side, one undo step each; what's typed is compared again by itself. Text → Swap the two sides, Text →
 *   Differences as a .diff (diff -u, left to right, in a window of its own)
 *   F4 a terminal under the file (slynxterm --into), in the folder on the left; F4 hides it again
 *   F10 long lines wrap (or go on to the right); Ctrl+plus / minus / 0 bigger, smaller, as it was
 *   a right click on a tab: Indentation (auto-indent, Indent, Remove indentation) and Colours, by its name or chosen by hand (BBCode in a .txt …), while it is open
 *   Ctrl+B the folder on the left hidden or shown (a double click on its grip too); the grip,
 *   dragged: the folder wider or narrower, nearly shut it hides (kept in the state file)
 *   Ctrl+Shift+F every line in the folder with the text (grep): a list under the file, a click (or
 *   Enter, ↑↓) goes there; Esc closes it
 *
 * What was open is kept in ~/.local/state/slynx/edit. */
#define _GNU_SOURCE
#include "slynx.h"
#include "keys.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
#include <X11/keysym.h>
#include <X11/Xatom.h>

#ifndef LIBEXECDIR
#define LIBEXECDIR "/usr/local/libexec"
#endif

#define MAX_OPEN 24
#define MAX_TREE 4000
#define MAX_OPENDIRS 256

typedef struct RootSave RootSave;

typedef struct {
    char path[PATH_MAX];
    SxWidget *code;
    time_t mtime;                   /* the file on the disk as we last read or wrote it */
    long mtime_ns;
    off_t size;
    int stale;                      /* changed on the disk while changed here too */
    int hand_lang;                  /* its colours chosen by hand (a right click on its tab) + 1; 0: by its name */
    int hand_indent;                /* Indentation ▸ Indent new lines chosen by hand: the choice + 1; 0: as the setting says */
    int enc;                        /* how it's on the disk: ENC_UTF8 or ENC_LATIN1 (found when read, kept when saved) */
    int crlf;                       /* its lines end in \r\n (Windows), kept when saved */
    int bom;                        /* UTF-8 with the mark at its start (EF BB BF), kept */
    int fmt_dirty;                  /* encoding or line endings changed by hand: not saved yet */
    int pane;                       /* side by side: its column, 0 left, 1 right (its tabs above it) */
    int at_line, at_col;            /* where the cursor was when the bottom line was last looked at */
    int counted, words, words_sel;  /* its words (the selection's: words_sel), once counted */
    size_t sel_from, sel_to;        /* the selection when they were counted */
    unsigned edit_gen;              /* bumped on every edit or format change (for async root save) */
    RootSave *rs;                   /* private root-save pipe for this tab's file (up to 5 min idle) */
} Doc;
enum { ENC_UTF8, ENC_LATIN1 };

typedef struct {
    char path[PATH_MAX];
    int depth, dir;
    int dead;                       /* a link to nothing: a warning sign on its row */
} Entry;

static struct {
    SxApp *app;
    SxWindow *win;
    char root[PATH_MAX];
    Doc doc[MAX_OPEN];
    int n_doc, cur;
    char open_dirs[MAX_OPENDIRS][PATH_MAX];
    int n_open_dirs;
    Entry tree[MAX_TREE];
    int n_tree;
    char tree_text[MAX_TREE][300];
    const char *tree_rows[MAX_TREE];
    const char *tab_names[MAX_OPEN];
    char tab_text[MAX_OPEN][120];
    SxWidget *side, *tabs, *status, *bar_entry, *bar_label;
    SxSuggest *bar_paths;           /* paths under the bar, only for Save as */
    SxWidget *grip;                 /* between the left side and the files: dragged, the side's width */
    int side_w, side_shut;          /* its width (1 = SX_STORED pt) and whether it's shut (Ctrl+B) */
    int side_from;                  /* the width when a drag began (px on the screen) */
    int side_was;                   /* side_w then: shut by a drag, it opens again at that */
    int side_x;                     /* where the line between the side and the files is (paint) */
    SxWidget *rep_label, *rep_entry, *b_rep, *b_all;   /* the bar's second half: replace */
    SxWidget *b_bar_x;                  /* × at the bar's right end: it goes (as Escape) */
    SxWidget *c_wild, *c_regex, *c_open, *c_sel, *b_list;  /* the bar's ways: wildcards, regex, all open files, only the
                                         * selection (there when it goes over several lines); Find all */
    SxWidget *scope_code;               /* the file that selection is in; NULL: none, */
    SxCodeRange scope;                  /* where it is, */
    int scope_ours;                     /* and it's us who change the text now: it stays */
    SxFind *hits_find;                  /* what the list of hits was made with */
    SxWidget **hit_code;                /* the open file a hit is in (Find all); NULL: by its path */
    SxWidget *b_to_rep;                 /* Replace… in the find bar: it opens up to find and replace */
    SxWidget *col[4], *ins;             /* the Columns bar: from, to, line from, to; the text for Insert before */
    SxWidget *col_text[5], *col_all;    /* its words; All lines */
    SxWidget *b_col[6];                 /* Copy, Cut, Delete, Insert, Sort up, down */
    char save_armed[PATH_MAX];      /* save as onto a file that's there: asked once */
    SxWidget *folder, *b_open, *b_reload;   /* folder: its name, over the tree; Reload: at the right, usable when needed */
    SxWidget *menubar;              /* File, Text */
    SxWidget *tabs2;                /* side by side: the right column's tabs (E.tabs: the left one's) */
    int top;                        /* the menu bar's height: everything else starts under it */
    int chosen;                     /* a folder was chosen: the left shows it */
    int start_last;                 /* setting: at start, what was open last time (not a new document) */
    char last_root[PATH_MAX];       /* what was open last time, kept for Reopen */
    char last_files[16][PATH_MAX];
    int n_last, last_cur;
    int keep_state;                 /* a fresh start: last time's list stays saved until something is opened */
    int picking;                    /* millerSX is up, choosing */
    int bar;                        /* 0 none, 1 find, 2 go to line, 3 save as, 4 find and replace,
                                     * 5 search the folder, 6 columns */
    int closing_armed;              /* the tab or the window was asked once */
    int secondary;                  /* a second window (File → New window, a tab of its own): keeps no state */
    int tab_w;                      /* tab width */
    int spaces;
    int show_ws, trim;              /* spaces and tabs shown; trailing ones away when saving */
    int wrap;                       /* long lines wrap (F10, and its setting) */
    int numbers, indent;            /* line numbers; Enter keeps the indentation (its settings, on at first) */
    int guides;                     /* the indentation's vertical lines (its setting, off at first) */
    int saving_all;                 /* Save all: new files are asked about one after the other */
    int take_keys;                  /* the keys that take one (its setting, → at first) */
    int suggest;                    /* suggestions as you type (its setting, off at first) */
    int zoom;                       /* Ctrl+plus / minus: points more or less (kept with what's open) */
    SxWidget *hits;                 /* Ctrl+Shift+F: the folder searched, a row per line found */
    char **hit_path, **hit_rows;
    int *hit_line, n_hits, hits_fd, hits_shown;
    char hits_for[256];             /* what was searched for */
    char hits_buf[8192];
    size_t hits_len;
    char recent[8][PATH_MAX];       /* folders worked in, the newest first (Open… lists them) */
    int n_recent;
    char rfile[10][PATH_MAX];       /* files worked on, the newest first (File → Recent files) */
    int n_rfile;
    int split, left, right;         /* two files side by side (Ctrl+\): which is in which half */
    int split_x, split_y, split_h;  /* where the line between them is */
    Window term_holder;             /* F4: slynxterm runs inside this, under the file */
    int term_on;
    pid_t term_pid;
    SxWidget *b_compare;            /* side by side: Compare, left of Reload */
    SxWidget *cmp[2];               /* the two compared (their marks on), else NULL */
    int *pair[2], n_pair;           /* their lines in common: pair[0][k] on the left is pair[1][k] on the right (from 0) */
    SxWidget *b_cmp[4];             /* while compared: ↑ ↓ the change before, the next; ← → taken over */
    struct Change {                 /* the changes: from which line (from 0), how many, on the left and the right */
        int at[2], n[2];
    } *change;
    int n_change, change_at;        /* the one lit, -1 none */
    int cmp_new;                    /* the side marked as new (the other as old); 2: both alike, neither is old */
    int cmp_rough;                  /* too much to go line by line: nothing to take over */
    int cmp_timer;                  /* typed in one of them: compared again soon */
    int count_timer, count_typed;   /* the words at the bottom: the count to come; typed since */
    SxWidget *status2;              /* side by side: the bottom line's right half (the right file's) */
    pid_t reap_pids[16];            /* exited or abandoned pkexec children, reaped in watch() */
    int n_reap;
} E;

/* ---- its keys (keys.h; set in slynxsys → Programs → slynxedit → Keys) ---- */
static struct {
    KeySym ks;
    unsigned mods;
    int cmd;                        /* which of EDIT_KEYS */
} KEYS[EDIT_N_KEYS * 4];
static int N_KEYS;
static char KEY_SHOWN[EDIT_N_KEYS][32];     /* a command's first key, for the menus; "" none */

static void on_pick(SxWidget *w, void *d);

static void keys_read(void)
{
    N_KEYS = 0;
    for (int i = 0; i < EDIT_N_KEYS; i++) {
        const char *set = sx_setting_get("edit", EDIT_KEYS[i].k.id);
        char list[512], *p = list, *t;
        snprintf(list, sizeof list, "%s", set ? set : EDIT_KEYS[i].k.dflt);
        KEY_SHOWN[i][0] = 0;
        while ((t = strsep(&p, ","))) {
            KeySym ks;
            unsigned mods;
            t = sx_trim(t);
            if (!*t || !strcasecmp(t, "none") || !edit_key_parse(t, &ks, &mods) || edit_key_fixed(ks, mods) ||
                N_KEYS == (int) (sizeof KEYS / sizeof KEYS[0]))
                continue;
            if (!KEY_SHOWN[i][0]) {
                char c[64];
                edit_key_format(ks, mods, c, sizeof c);
                char *comma = strstr(c, "comma");
                if (comma && !comma[5])
                    strcpy(comma, ",");
                snprintf(KEY_SHOWN[i], sizeof KEY_SHOWN[i], "%.31s", c);
            }
            KEYS[N_KEYS].ks = ks, KEYS[N_KEYS].mods = mods, KEYS[N_KEYS++].cmd = i;
        }
    }
}

/* which command is on this key; -1 none */
static int key_command(KeySym ks, unsigned state)
{
    KeySym lower, upper;
    if (ks >= XK_KP_0 && ks <= XK_KP_9)
        ks = XK_0 + (ks - XK_KP_0);
    else if (ks == XK_KP_Divide)
        ks = XK_slash;
    XConvertCase(ks, &lower, &upper);
    unsigned mods = state & SLYNX_KEY_MODS;
    if (edit_key_sign(lower))           /* / on a German keyboard is Shift+7 */
        mods &= ~(unsigned) ShiftMask;
    for (int i = 0; i < N_KEYS; i++)
        if (KEYS[i].ks == lower && KEYS[i].mods == mods)
            return KEYS[i].cmd;
    return -1;
}

static int command_named(const char *id)
{
    for (int i = 0; i < EDIT_N_KEYS; i++)
        if (!strcmp(EDIT_KEYS[i].k.id + 4, id))     /* without "key-" */
            return i;
    return -1;
}

/* ---- settings: its own file (~/.config/slynx/edit), set in slynxsys → Programs → slynxedit ---- */
static void read_settings(void)
{
    E.tab_w = sx_setting_int("edit", "tab-width", 4, 1, 16);
    E.spaces = sx_setting_bool("edit", "spaces", 1);
    E.show_ws = sx_setting_bool("edit", "show-spaces", 0);
    E.trim = sx_setting_bool("edit", "trim-trailing", 1);
    E.wrap = sx_setting_bool("edit", "wrap", 1);
    E.numbers = sx_setting_bool("edit", "line-numbers", 1);
    E.indent = sx_setting_bool("edit", "auto-indent", 1);
    E.guides = sx_setting_bool("edit", "indent-lines", 0);
    keys_read();
    E.suggest = sx_setting_bool("edit", "suggest", 0);
    const char *tk = sx_setting_get("edit", "suggest-keys");     /* "right", "tab", "right, tab" */
    E.take_keys = tk ? (strstr(tk, "right") ? SX_TAKE_RIGHT : 0) | (strstr(tk, "tab") ? SX_TAKE_TAB : 0) : 0;
    const char *st = sx_setting_get("edit", "start");
    E.start_last = st && !strcmp(st, "last");
}

/* suggestions: a word from the other open files, after the one being typed in found none */
static int other_words(SxWidget *w, const char *start, size_t n, char *out, size_t outn, void *data)
{
    (void) data;
    for (int i = 0; i < E.n_doc; i++)
        if (E.doc[i].code != w && sx_code_word(E.doc[i].code, start, n, out, outn))
            return 1;
    return 0;
}

static int doc_indent(const Doc *d)
{
    return d->hand_indent ? d->hand_indent - 1 : E.indent;
}

/* a file's editor as the settings, its own Indentation ▸ and the zoom say */
static void setup_code(const Doc *d)
{
    SxWidget *code = d->code;
    sx_code_suggest(code, other_words, NULL, E.suggest);
    sx_code_suggest_keys(code, E.take_keys);
    sx_code_on_pick(code, on_pick, NULL);
    sx_code_commands(code, 0);              /* on the keys set for them: keys_read */
    sx_code_folding(code, code != E.cmp[0] && code != E.cmp[1]);    /* compared: the lines go level, all shown */
    sx_code_numbers(code, E.numbers);
    sx_code_autoindent(code, doc_indent(d));
    sx_code_guides(code, E.guides);
    sx_code_tabs(code, E.tab_w, E.spaces);
    sx_code_show_space(code, E.show_ws);
    sx_code_wrap(code, E.wrap);
    if (E.zoom)
        sx_code_zoom(code, E.zoom);
}

/* its settings were saved (slynxsys Apply): every open file takes the new tabs */
static void settings_saved(SxApp *a, const char *prog, void *d)
{
    (void) a; (void) d;
    if (strcmp(prog, "edit"))
        return;
    read_settings();
    for (int i = 0; i < E.n_doc; i++)
        setup_code(&E.doc[i]);
}

/* ---- what was open ---- */
#define SIDE_W 260                      /* the left side's width at first, 1 = SX_STORED pt */
#define SIDE_MIN 120                    /* open, never narrower */
#define SIDE_SHUT 75                   /* dragged narrower than this, it shuts */

static void state_path(char *out, size_t n)
{
    const char *x = getenv("XDG_STATE_HOME");
    if (x && *x)
        snprintf(out, n, "%s/slynx/edit", x);
    else
        snprintf(out, n, "%s/.local/state/slynx/edit", getenv("HOME") ? getenv("HOME") : "");
}

/* a file's name, for tabs and messages: a new one has no path yet */
static const char *doc_name(int i)
{
    const char *p = E.doc[i].path, *b = strrchr(p, '/');
    return !*p ? _("new file") : b ? b + 1 : p;
}

/* the left side's lines in the state file, everything else in it as it was */
static void save_side_only(const char *p)
{
    char *old = NULL;
    size_t n = 0;
    FILE *f = fopen(p, "r");
    if (f) {
        FILE *m = open_memstream(&old, &n);
        char l[PATH_MAX + 16];
        while (fgets(l, sizeof l, f))
            if (strncmp(l, "side", 4))
                fputs(l, m);
        fclose(m);
        fclose(f);
    }
    if ((f = fopen(p, "w"))) {
        fprintf(f, "side %d\n", E.side_w);
        if (E.side_shut)
            fprintf(f, "side-shut\n");
        if (old)
            fputs(old, f);
        fclose(f);
    }
    free(old);
}

/* the files open now to the top of the recent files (the one in front first), the rest after,
 * 10 at most; a new file without a path isn't one yet */
static void rfiles_note(void)
{
    char keep[10][PATH_MAX];
    int k = 0;
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < E.n_doc && k < 10; i++) {
            if (!*E.doc[i].path || (pass == 0) != (i == E.cur))
                continue;
            int dup = 0;
            for (int j = 0; j < k && !dup; j++)
                dup = !strcmp(keep[j], E.doc[i].path);
            if (!dup)
                snprintf(keep[k++], sizeof keep[0], "%s", E.doc[i].path);
        }
    for (int i = 0; i < E.n_rfile && k < 10; i++) {
        int dup = 0;
        for (int j = 0; j < k && !dup; j++)
            dup = !strcmp(keep[j], E.rfile[i]);
        if (!dup)
            snprintf(keep[k++], sizeof keep[0], "%s", E.rfile[i]);
    }
    memcpy(E.rfile, keep, sizeof keep[0] * (size_t) k);
    E.n_rfile = k;
}

/* the left side as it was last time (also when files were named on the command line) */
static void load_side(void)
{
    char p[PATH_MAX], l[PATH_MAX + 16];
    state_path(p, sizeof p);
    FILE *f = fopen(p, "r");
    if (!f)
        return;
    while (fgets(l, sizeof l, f)) {
        if (!strncmp(l, "side ", 5)) {
            int v = atoi(l + 5);
            if (v >= SIDE_MIN && v <= 2000)
                E.side_w = v;
        } else if (!strncmp(l, "side-shut", 9)) {
            E.side_shut = 1;
        } else if (!strncmp(l, "rfile ", 6) && E.n_rfile < 10) {   /* the recent files, with every start */
            l[strcspn(l, "\n")] = 0;
            E.n_rfile += sx_fits(E.rfile[E.n_rfile], "%s", l + 6);
        }
    }
    fclose(f);
}

static void save_state(void)
{
    if (E.secondary)                        /* only the first window keeps what was open */
        return;
    char p[PATH_MAX], d[PATH_MAX];
    state_path(p, sizeof p);
    snprintf(d, sizeof d, "%s", p);
    *strrchr(d, '/') = 0;
    for (char *q = d + 1; *q; q++)          /* every folder on the way */
        if (*q == '/') {
            *q = 0;
            mkdir(d, 0755);
            *q = '/';
        }
    mkdir(d, 0755);
    if (E.keep_state) {                     /* a fresh start: keep last time's until something is opened */
        int any = E.chosen;
        for (int i = 0; i < E.n_doc && !any; i++)
            any = *E.doc[i].path != 0;
        if (!any) {
            save_side_only(p);              /* but a side you dragged or shut is kept */
            return;
        }
        E.keep_state = 0;
    }
    FILE *f = fopen(p, "w");
    if (!f)
        return;
    fprintf(f, "side %d\n", E.side_w);
    if (E.side_shut)
        fprintf(f, "side-shut\n");
    if (E.chosen)
        fprintf(f, "folder %s\n", E.root);
    if (E.zoom)
        fprintf(f, "zoom %d\n", E.zoom);
    for (int i = 0; i < E.n_recent; i++)
        fprintf(f, "recent %s\n", E.recent[i]);
    rfiles_note();
    for (int i = 0; i < E.n_rfile; i++)
        fprintf(f, "rfile %s\n", E.rfile[i]);
    for (int i = 0; i < E.n_doc; i++)
        if (*E.doc[i].path)                 /* a new one, never saved: nothing to open again */
            fprintf(f, "%s %s\n", i == E.cur ? "current" : "file", E.doc[i].path);
    fclose(f);
}

/* ---- the tree on the left ---- */
static int dir_open(const char *p)
{
    for (int i = 0; i < E.n_open_dirs; i++)
        if (!strcmp(E.open_dirs[i], p))
            return i;
    return -1;
}

static int by_name(const void *a, const void *b)
{
    const Entry *x = a, *y = b;
    if (x->dir != y->dir)
        return y->dir - x->dir;     /* folders first */
    return strcasecmp(strrchr(x->path, '/'), strrchr(y->path, '/'));
}

/* a folder's entries, sorted, each followed by what's in it when it's open (depth first) */
static void list_dir(const char *dir, int depth)
{
    DIR *d = opendir(dir);
    if (!d || depth > 16)
        return;
    int cap = 64, n = 0;
    Entry *here = malloc(sizeof *here * (size_t) cap);
    struct dirent *e;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;               /* hidden ones (and .git) stay hidden */
        if (n == cap) {
            cap *= 2;
            here = realloc(here, sizeof *here * (size_t) cap);
        }
        Entry *x = &here[n++];
        snprintf(x->path, sizeof x->path, "%.*s/%s", PATH_MAX - 260, dir, e->d_name);
        x->depth = depth;
        struct stat st, ls;
        int got = stat(x->path, &st) == 0;
        x->dir = got && S_ISDIR(st.st_mode);
        x->dead = !got && lstat(x->path, &ls) == 0 && S_ISLNK(ls.st_mode);   /* a link to nothing (brobr) */
    }
    closedir(d);
    qsort(here, (size_t) n, sizeof *here, by_name);
    for (int i = 0; i < n && E.n_tree < MAX_TREE; i++) {
        E.tree[E.n_tree++] = here[i];
        if (here[i].dir && dir_open(here[i].path) >= 0)
            list_dir(here[i].path, depth + 1);
    }
    free(here);
}

static void fill_tree(void)
{
    E.n_tree = 0;
    if (!E.chosen) {
        sx_list_set_items(E.side, NULL, 0, -1);
        return;
    }
    list_dir(E.root, 0);
    int sel = -1;
    for (int i = 0; i < E.n_tree; i++) {
        Entry *x = &E.tree[i];
        const char *name = strrchr(x->path, '/') + 1;
        char ind[64];
        int k = x->depth * 2 < 60 ? x->depth * 2 : 60;
        memset(ind, ' ', (size_t) k);
        ind[k] = 0;
        snprintf(E.tree_text[i], sizeof E.tree_text[0], "%s%s%s%s", ind,
                 x->dir ? (dir_open(x->path) >= 0 ? "▾ " : "▸ ") : x->dead ? "     " : "  ", name,
                 /* TRANSLATORS: after a link's name in slynxedit's folder side: its target is gone */
                 x->dead ? _("  (points to nothing)") : "");
        E.tree_rows[i] = E.tree_text[i];
        if (E.n_doc && !strcmp(x->path, E.doc[E.cur].path))
            sel = i;
    }
    sx_list_set_items(E.side, E.tree_rows, E.n_tree, sel);
    for (int i = 0; i < E.n_tree; i++)
        if (E.tree[i].dead)
            sx_list_row_mark(E.side, i, SX_MARK_WARN);
}

/* ---- files ---- */
static void stamp(Doc *d)
{
    struct stat st;
    if (stat(d->path, &st) == 0) {
        d->mtime = st.st_mtim.tv_sec;
        d->mtime_ns = st.st_mtim.tv_nsec;
        d->size = st.st_size;
    } else {
        d->mtime = 0, d->mtime_ns = 0, d->size = -1;
    }
    d->stale = 0;
}

/* ---- what's on the disk ↔ the text: UTF-8 (a mark at its start kept) or Latin-1, \n or \r\n ---- */
static int utf8_valid(const unsigned char *s, size_t n)
{
    for (size_t i = 0; i < n;) {
        unsigned char c = s[i];
        int k = c < 0x80 ? 0 : (c & 0xe0) == 0xc0 ? 1 : (c & 0xf0) == 0xe0 ? 2 : (c & 0xf8) == 0xf0 ? 3 : -1;
        if (k < 0 || (k == 1 && c < 0xc2) || i + (size_t) k >= n + (k == 0))
            return 0;
        for (int j = 1; j <= k; j++)
            if ((s[i + j] & 0xc0) != 0x80)
                return 0;
        i += (size_t) k + 1;
    }
    return 1;
}

/* the file's bytes as the editor's UTF-8 text; how it was found goes into d (keep: its encoding
 * as it is, unless the bytes can't be that) */
static char *from_disk(Doc *d, const char *raw, size_t len, int keep)
{
    const unsigned char *b = (const unsigned char *) raw;
    d->bom = len >= 3 && b[0] == 0xef && b[1] == 0xbb && b[2] == 0xbf;
    if (d->bom)
        b += 3, len -= 3;
    size_t crlf = 0, lf = 0;
    for (size_t i = 0; i < len; i++)
        if (b[i] == '\n')
            (i && b[i - 1] == '\r') ? crlf++ : lf++;
    d->crlf = crlf && crlf >= lf;
    int utf8 = utf8_valid(b, len);
    if (!keep || (d->enc == ENC_UTF8 && !utf8))
        d->enc = utf8 ? ENC_UTF8 : ENC_LATIN1;
    char *out = malloc(len * 2 + 1), *o = out;
    for (size_t i = 0; i < len; i++) {
        if (d->enc == ENC_LATIN1 && b[i] >= 0x80) {     /* a Latin-1 byte is its own character */
            *o++ = (char) (0xc0 | b[i] >> 6);
            *o++ = (char) (0x80 | (b[i] & 0x3f));
        } else {
            *o++ = (char) b[i];
        }
    }
    *o = 0;
    return out;
}

/* the editor's text as the file wants it; NULL: a character Latin-1 hasn't got */
static char *to_disk(const Doc *d, const char *text, size_t *len)
{
    size_t n = strlen(text);
    char *out = malloc(n * 2 + 8), *o = out;
    if (d->bom && d->enc == ENC_UTF8)
        *o++ = (char) 0xef, *o++ = (char) 0xbb, *o++ = (char) 0xbf;
    for (const unsigned char *t = (const unsigned char *) text; *t; t++) {
        if (*t == '\n' && d->crlf)
            *o++ = '\r';
        if (d->enc == ENC_LATIN1 && *t >= 0x80) {
            if ((*t & 0xe0) != 0xc0 || *t > 0xc3 || (t[1] & 0xc0) != 0x80) {
                free(out);
                return NULL;
            }
            *o++ = (char) (((*t & 0x03) << 6) | (t[1] & 0x3f));
            t++;
        } else {
            *o++ = (char) *t;
        }
    }
    *len = (size_t) (o - out);
    return out;
}

static const char *enc_name(int enc)
{
    return enc == ENC_LATIN1 ? "Latin-1" : "UTF-8";
}

static Atom A_RUNNING, A_GO, A_OPEN, A_WIN;   /* the windows' handing over (below) */
static void reload_state(void);
static void tab_act(SxMenu *m, int item, void *data);
static void tab_dropped(SxWidget *w, int i, int to, int root_x, int root_y, void *data);

static int doc_dirty(int i)
{
    return sx_code_modified(E.doc[i].code) || E.doc[i].fmt_dirty;
}

static char *read_file(const char *path, size_t *len)
{
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64L * 1024 * 1024) {
        fclose(f);
        errno = EFBIG;
        return NULL;
    }
    char *b = malloc((size_t) n + 1);
    size_t got = fread(b, 1, (size_t) n, f);
    fclose(f);
    b[got] = 0;
    *len = got;
    return b;
}

static void status(const char *msg);
static void status_at(int k, const char *msg);
static void count_in(int ms);
static void show_doc(int i);
static void fill_tabs(void);
static int doc_with(const SxWidget *code);
static void scope_drop(void);
static void close_now(int i);
static void quit_continue(void);

static void cols_show(void);

static void set_title(void)
{
    char t[PATH_MAX + 32];
    cols_show();                        /* another file is the one meant now */
    if (E.n_doc) {
        snprintf(t, sizeof t, _("%s%s — slynxedit"), doc_dirty(E.cur) ? "• " : "", doc_name(E.cur));
    } else {
        snprintf(t, sizeof t, "slynxedit");
    }
    sx_set_title(E.app, E.win->win, t);
}

static void compare_soon(void);
static void cols_show(void);

static void on_code(SxWidget *w, void *d)
{
    (void) d;
    int idx = doc_with(w);
    if (idx >= 0)
        E.doc[idx].edit_gen++;
    if (E.scope_code == w && !E.scope_ours)
        scope_drop();                   /* its lines may be others now */
    if (E.bar == 6)
        cols_show();                    /* All lines: there may be more now */
    if (E.cmp[0] && (w == E.cmp[0] || w == E.cmp[1]))
        compare_soon();
    E.count_typed = 1;                  /* the words: counted once the typing stops (shown as they were till then) */
    count_in(2000);
    if (E.tabs)
        for (int i = 0; i < E.n_doc; i++)
            sx_tabs_mark(E.tabs, i, doc_dirty(i));
    set_title();
    status(NULL);
}

static int open_file(const char *path)
{
    char real[PATH_MAX];
    if (!realpath(path, real))
        snprintf(real, sizeof real, "%s", path);
    for (int i = 0; i < E.n_doc; i++)
        if (!strcmp(E.doc[i].path, real)) {
            show_doc(i);
            return 1;
        }
    if (E.n_doc >= MAX_OPEN) {
        status(_("Too many files open: close one first (Ctrl+W)."));
        return 0;
    }
    size_t len = 0;
    char *text = read_file(real, &len);
    if (!text) {
        if (errno != ENOENT) {
            char m[PATH_MAX + 64];
            snprintf(m, sizeof m, _("Can't open %s."), real);
            status(m);
            return 0;
        }
        text = strdup("");          /* a new file: made on Ctrl+S */
    }
    if (memchr(text, 0, len)) {
        free(text);
        status(_("That's not a text file."));
        return 0;
    }
    Doc *d = &E.doc[E.n_doc];
    memset(d, 0, sizeof *d);
    snprintf(d->path, sizeof d->path, "%s", real);
    d->pane = E.split && E.cur >= 0 && E.cur < E.n_doc ? E.doc[E.cur].pane : 0;
    d->hand_lang = 0;
    d->hand_indent = 0;
    d->enc = ENC_UTF8, d->fmt_dirty = 0;
    char *u = from_disk(d, text, len, 0);
    free(text);
    text = u;
    d->code = sx_code_new(E.win);
    sx_code_set(d->code, text);
    {                                   /* ntp.conf.new: coloured as ntp.conf */
        char name[PATH_MAX];
        size_t l = (size_t) snprintf(name, sizeof name, "%s", real);
        if (l > 4 && !strcmp(name + l - 4, ".new"))
            name[l - 4] = 0;
        sx_code_lang(d->code, name);
    }
    setup_code(d);
    sx_widget_on_change(d->code, on_code, NULL);
    free(text);
    stamp(d);
    show_doc(E.n_doc++);
    save_state();
    return 1;
}

static void bar_show(int what);

static void pick(const char *mode);

/* the umask, for a new file's mode (mkstemp makes 0600) */
static mode_t current_umask(void)
{
    mode_t m = umask(0);
    umask(m);
    return m;
}

/* ---- saving root-owned files: one private slynx-roothelper pipe per tab, 5 min idle ---- */
struct RootSave {
    SxWidget *code;                 /* tab this pipe belongs to (found via doc_with) */
    char path[PATH_MAX];            /* exact path locked by the running helper */
    pid_t pid;                      /* pkexec child */
    int to_fd, from_fd;             /* pipes to helper stdin and from helper stdout */
    int ready;                      /* 1 once helper printed READY */
    int busy;                       /* 1 while waiting for OK/ERR */
    int had_ok;                     /* 1 after at least one OK (EOF later = idle timeout) */
    int after;                      /* 0 none, 1 close tab after save, 2 continue quit save-all */
    int save_as_mode;               /* 1 triggered from Save as (d->path updates on OK) */
    unsigned save_gen;              /* d->edit_gen at snapshot time */
    int resave;                     /* Ctrl+S pressed again after edits while busy */
    char *pending;                  /* "SAVE N\n<bytes>" being pumped to to_fd */
    size_t pend_len, pend_off;
    int pump_timer;                 /* sx_after id when to_fd hit EAGAIN */
    char reply[256];
    size_t reply_len;
    long long last_use;             /* for evicting oldest idle pipe if sx_watch is full */
};

static int save_doc_opts(int i, int after, const char *target_path);

static void reap_later(pid_t pid)
{
    if (pid <= 0)
        return;
    if (waitpid(pid, NULL, WNOHANG) == pid)
        return;
    if (E.n_reap < (int) (sizeof E.reap_pids / sizeof E.reap_pids[0]))
        E.reap_pids[E.n_reap++] = pid;
}

static void reap_poll(void)
{
    for (int i = 0; i < E.n_reap;) {
        if (waitpid(E.reap_pids[i], NULL, WNOHANG) != 0)
            E.reap_pids[i] = E.reap_pids[--E.n_reap];
        else
            i++;
    }
}

static void root_save_free(RootSave *rs, int reap)
{
    if (!rs)
        return;
    if (rs->pump_timer)
        sx_after_cancel(E.app, rs->pump_timer);
    free(rs->pending);
    if (rs->from_fd >= 0) {
        sx_unwatch(E.app, rs->from_fd);
        close(rs->from_fd);
    }
    if (rs->to_fd >= 0)
        close(rs->to_fd);
    if (reap && rs->pid > 0)
        reap_later(rs->pid);
    free(rs);
}

static void root_save_stop(Doc *d)
{
    if (!d || !d->rs)
        return;
    RootSave *rs = d->rs;
    d->rs = NULL;
    root_save_free(rs, 1);
}

static void root_save_pump(RootSave *rs);

static void root_save_pump_cb(SxApp *app, void *data)
{
    (void) app;
    RootSave *rs = data;
    rs->pump_timer = 0;
    root_save_pump(rs);
}

static void root_save_pump(RootSave *rs)
{
    while (rs->pending && rs->pend_off < rs->pend_len) {
        ssize_t k = write(rs->to_fd, rs->pending + rs->pend_off, rs->pend_len - rs->pend_off);
        if (k > 0) {
            rs->pend_off += (size_t) k;
        } else if (k < 0 && errno == EINTR) {
            continue;
        } else if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!rs->pump_timer)
                rs->pump_timer = sx_after(E.app, 5, root_save_pump_cb, rs);
            return;
        } else {
            /* pipe broke (helper timed out or exited); EOF on from_fd cleans up or retries */
            free(rs->pending);
            rs->pending = NULL;
            rs->pend_len = rs->pend_off = 0;
            return;
        }
    }
    free(rs->pending);
    rs->pending = NULL;
    rs->pend_len = rs->pend_off = 0;
}

static int root_save_queue(RootSave *rs, const char *disk, size_t dl)
{
    char hdr[64];
    int hl = snprintf(hdr, sizeof hdr, "SAVE %zu\n", dl);
    if (hl <= 0 || hl >= (int) sizeof hdr)
        return 0;
    char *buf = malloc((size_t) hl + dl);
    if (!buf)
        return 0;
    memcpy(buf, hdr, (size_t) hl);
    if (dl)
        memcpy(buf + hl, disk, dl);
    free(rs->pending);
    rs->pending = buf;
    rs->pend_len = (size_t) hl + dl;
    rs->pend_off = 0;
    rs->busy = 1;
    rs->last_use = sx_now_ms();
    return 1;
}

static void root_save_ready(SxApp *app, void *data)
{
    (void) app;
    RootSave *rs = data;
    for (;;) {
        if (rs->reply_len + 1 >= sizeof rs->reply)
            rs->reply_len = 0;
        ssize_t k = read(rs->from_fd, rs->reply + rs->reply_len, sizeof rs->reply - 1 - rs->reply_len);
        if (k > 0) {
            rs->reply_len += (size_t) k;
            rs->reply[rs->reply_len] = 0;
            char *nl;
            while ((nl = strchr(rs->reply, '\n'))) {
                /* take the line out of the buffer first: acting on it may return early or free rs */
                char line[sizeof rs->reply];
                size_t ll = (size_t) (nl - rs->reply);
                memcpy(line, rs->reply, ll);
                line[ll] = 0;
                rs->reply_len -= ll + 1;
                memmove(rs->reply, nl + 1, rs->reply_len + 1);
                int i = doc_with(rs->code);
                if (!strcmp(line, "READY")) {
                    rs->ready = 1;
                    if (i >= 0)
                        status_at(i, _("Saving as root…"));
                    root_save_pump(rs);
                } else if (!strcmp(line, "OK")) {
                    rs->busy = 0;
                    rs->had_ok = 1;
                    rs->last_use = sx_now_ms();
                    if (i >= 0) {
                        Doc *d = &E.doc[i];
                        if (rs->save_as_mode) {
                            snprintf(d->path, sizeof d->path, "%s", rs->path);
                            if (!d->hand_lang)
                                sx_code_lang(d->code, d->path);
                            bar_show(0);
                            fill_tree();
                            save_state();
                            rs->save_as_mode = 0;
                        }
                        stamp(d);
                        int edited = d->edit_gen != rs->save_gen;
                        int want_resave = rs->resave;
                        int after = rs->after;
                        rs->resave = 0;
                        rs->after = 0;
                        if (!edited) {
                            sx_code_saved(d->code);
                            d->fmt_dirty = 0;
                            char m[PATH_MAX + 64];
                            snprintf(m, sizeof m, _("Saved %s (root)."), doc_name(i));
                            status_at(i, m);
                            fill_tabs();
                            set_title();
                            if (after == 1) {
                                close_now(i);       /* frees rs */
                                return;
                            }
                            if (after == 2) {
                                quit_continue();
                                return;
                            }
                        } else {
                            fill_tabs();
                            set_title();
                            if (want_resave) {
                                save_doc_opts(i, after, NULL);
                                return;
                            }
                            char m[PATH_MAX + 96];
                            snprintf(m, sizeof m, _("Saved %s (root); newer changes not saved yet."), doc_name(i));
                            status_at(i, m);
                        }
                    }
                } else if (!strncmp(line, "ERR ", 4)) {
                    rs->busy = 0;
                    rs->resave = 0;
                    rs->after = 0;
                    rs->save_as_mode = 0;
                    if (i >= 0) {
                        char m[PATH_MAX + 200];
                        snprintf(m, sizeof m, _("Couldn't save %s: %s."), rs->path, line + 4);
                        status_at(i, m);
                    }
                }
            }
            continue;
        }
        if (k < 0 && errno == EINTR)
            continue;
        if (k < 0 && (errno == EAGAIN || errno == EWOULDBLOCK))
            return;
        /* EOF or hard read error: helper or pkexec exited */
        int st = 0, code = -1;
        pid_t r = 0;
        for (int tries = 0; tries < 20; tries++) {
            r = waitpid(rs->pid, &st, WNOHANG);
            if (r != 0)
                break;
            struct timespec ts = { 0, 5000000 };     /* 5 ms */
            nanosleep(&ts, NULL);
        }
        if (r == rs->pid && WIFEXITED(st))
            code = WEXITSTATUS(st);
        int i = doc_with(rs->code);
        int was_busy = rs->busy, was_ready = rs->ready, had_ok = rs->had_ok;
        int after = rs->after, save_as_mode = rs->save_as_mode;
        char target[PATH_MAX];
        snprintf(target, sizeof target, "%s", rs->path);
        if (i >= 0 && E.doc[i].rs == rs)
            E.doc[i].rs = NULL;
        root_save_free(rs, r != rs->pid);
        if (i < 0 || !was_busy)
            return;
        if (had_ok) {
            /* helper timed out right as Ctrl+S fired: start a fresh root prompt */
            save_doc_opts(i, after, save_as_mode ? target : NULL);
            return;
        }
        char m[PATH_MAX + 80];
        if (!was_ready && code == 126)
            snprintf(m, sizeof m, "%s", _("Root save cancelled."));
        else if (!was_ready && code == 127)
            snprintf(m, sizeof m, "%s", _("Root save not allowed (or no polkit agent is running)."));
        else
            snprintf(m, sizeof m, _("Couldn't save %s as root."), target);
        status_at(i, m);
        return;
    }
}

static void root_save_evict_idle(void)
{
    int pick_i = -1;
    long long oldest = 0;
    for (int i = 0; i < E.n_doc; i++)
        if (E.doc[i].rs && !E.doc[i].rs->busy && (pick_i < 0 || E.doc[i].rs->last_use < oldest))
            pick_i = i, oldest = E.doc[i].rs->last_use;
    if (pick_i >= 0)
        root_save_stop(&E.doc[pick_i]);
}

/* 2: root save in flight; 0: couldn't start */
static int root_save_start(int i, const char *dest, const char *disk, size_t dl, unsigned gen,
                           int after, int save_as_mode)
{
    Doc *d = &E.doc[i];
    if (d->rs && d->rs->busy) {
        if (!strcmp(d->rs->path, dest)) {
            if (gen != d->rs->save_gen)
                d->rs->resave = 1;
            if (after)
                d->rs->after = after;
            status_at(i, d->rs->ready ? _("Saving as root…") : _("Root password needed…"));
            return 2;
        }
        status_at(i, _("Wait for the current root save to finish."));
        return 0;
    }
    if (d->rs && strcmp(d->rs->path, dest) != 0)
        root_save_stop(d);
    if (d->rs && d->rs->ready) {
        d->rs->after = after;
        d->rs->save_as_mode = save_as_mode;
        d->rs->save_gen = gen;
        d->rs->resave = 0;
        if (!root_save_queue(d->rs, disk, dl))
            return 0;
        status_at(i, _("Saving as root…"));
        root_save_pump(d->rs);
        return 2;
    }
    char helper[PATH_MAX], pkexec[PATH_MAX];
    snprintf(helper, sizeof helper, "%s/slynx-roothelper", LIBEXECDIR);
    if (!sx_which("pkexec", pkexec, sizeof pkexec)) {
        status_at(i, _("Saving as root needs polkit (pkexec), which isn't installed."));
        return 0;
    }
    if (access("/usr/share/polkit-1/actions/org.slynx.root.policy", R_OK) != 0) {
        status_at(i, _("Saving as root needs slynx's polkit rule (org.slynx.root.policy): install slynx."));
        return 0;
    }
    if (access(helper, X_OK) != 0) {
        status_at(i, _("Saving as root needs slynx installed (meson install)."));
        return 0;
    }
    int in[2], out[2];
    if (pipe2(in, O_CLOEXEC) != 0)
        return 0;
    if (pipe2(out, O_CLOEXEC) != 0) {
        close(in[0]), close(in[1]);
        return 0;
    }
    RootSave *rs = calloc(1, sizeof *rs);
    if (!rs) {
        close(in[0]), close(in[1]), close(out[0]), close(out[1]);
        return 0;
    }
    rs->code = d->code;
    snprintf(rs->path, sizeof rs->path, "%s", dest);
    rs->to_fd = in[1];
    rs->from_fd = out[0];
    rs->after = after;
    rs->save_as_mode = save_as_mode;
    rs->save_gen = gen;
    if (!root_save_queue(rs, disk, dl)) {
        close(in[0]), close(out[1]);
        root_save_free(rs, 0);
        return 0;
    }
    pid_t pid = fork();
    if (pid < 0) {
        close(in[0]), close(out[1]);
        root_save_free(rs, 0);
        return 0;
    }
    if (pid == 0) {
        dup2(in[0], 0);
        dup2(out[1], 1);
        sx_close_from(3);
        char *argv[] = { pkexec, helper, "file-save", (char *) dest, NULL };
        execv(pkexec, argv);
        _exit(127);
    }
    close(in[0]);
    close(out[1]);
    rs->pid = pid;
    fcntl(rs->to_fd, F_SETFL, fcntl(rs->to_fd, F_GETFL) | O_NONBLOCK);
    fcntl(rs->from_fd, F_SETFL, fcntl(rs->from_fd, F_GETFL) | O_NONBLOCK);
    if (!sx_watch(E.app, rs->from_fd, root_save_ready, rs)) {
        root_save_evict_idle();
        if (!sx_watch(E.app, rs->from_fd, root_save_ready, rs)) {
            root_save_free(rs, 1);
            return 0;
        }
    }
    d->rs = rs;
    status_at(i, _("Root password needed…"));
    return 2;
}

/* 1: saved; 2: root save started asynchronously; 0: not saved */
static int save_doc_opts(int i, int after, const char *target_path)
{
    Doc *d = &E.doc[i];
    const char *dest = target_path ? target_path : d->path;
    if (!*dest) {                           /* a new one: where to, first (millerSX chooses) */
        show_doc(i);
        if (sx_in_path("millersx"))
            pick("save");
        else
            bar_show(3);
        return 0;
    }
    size_t pl = strlen(dest);           /* trailing spaces away (Markdown keeps them: two are a break) */
    if (E.trim && !(pl > 3 && !strcmp(dest + pl - 3, ".md")))
        sx_code_trim(d->code);
    unsigned gen = d->edit_gen;
    char *text = sx_code_get(d->code), tmp[PATH_MAX + 32];
    size_t dl = 0;
    {                                   /* as the file wants it: its encoding, its line endings, a last line end */
        size_t tl = strlen(text);
        if (tl && text[tl - 1] != '\n') {
            char *t2 = realloc(text, tl + 2);
            if (t2) {
                text = t2;
                text[tl] = '\n', text[tl + 1] = 0;
            }
        }
        char *disk = to_disk(d, text, &dl);
        free(text);
        if (!disk) {
            char m[300];
            snprintf(m, sizeof m, _("Not saved: it has characters %s can't hold (Text → Encoding → UTF-8)."),
                     enc_name(d->enc));
            status(m);
            return 0;
        }
        text = disk;
    }
    if (geteuid() != 0 && d->rs && (d->rs->busy || !strcmp(d->rs->path, dest))) {
        int r = root_save_start(i, dest, text, dl, gen, after, target_path != NULL);
        free(text);
        return r;
    }
    /* a new file of its own beside it (mkstemp: O_EXCL, a name nobody could plant a link at;
     * security review: "x.slynxedit~" made in advance as a link to ~/.bashrc was written through) */
    snprintf(tmp, sizeof tmp, "%s.slynxedit~XXXXXX", dest);
    struct stat st;
    int had = stat(dest, &st) == 0;
    errno = 0;
    int fd = mkostemp(tmp, O_CLOEXEC), kept = 1, err = fd < 0 ? errno : 0;
    struct stat now;
    if (fd >= 0 && had && fstat(fd, &now) == 0 && (now.st_uid != st.st_uid || now.st_gid != st.st_gid)) {
        /* its owner and group as they were (root editing somebody's file); not allowed: the group alone */
        if (fchown(fd, st.st_uid, st.st_gid) != 0 && fchown(fd, (uid_t) -1, st.st_gid) != 0)
            kept = 0;
        kept = kept && fstat(fd, &now) == 0 && now.st_uid == st.st_uid && now.st_gid == st.st_gid;
    }
    /* (another owner's setuid or setgid bit isn't taken along) */
    if (fd >= 0 && fchmod(fd, had ? (st.st_mode & (kept ? 07777 : 0777)) : (0666 & ~current_umask())) != 0) {
        err = errno;
        close(fd);
        unlink(tmp);
        fd = -1;
    }
    int ok = fd >= 0 && write(fd, text, dl) == (ssize_t) dl;
    if (fd >= 0 && !ok)
        err = errno;
    if (fd >= 0) {
        int f_ok = fsync(fd) == 0;
        int c_ok = close(fd) == 0;
        if (ok && (!f_ok || !c_ok)) {
            ok = 0;
            err = errno;
        }
    }
    if (ok && rename(tmp, dest) != 0) {
        ok = 0;
        err = errno;
    }
    if (!ok)
        unlink(tmp);
    if (!ok && geteuid() != 0 && (err == EACCES || err == EPERM)) {
        int r = root_save_start(i, dest, text, dl, gen, after, target_path != NULL);
        free(text);
        return r;
    }
    free(text);
    char m[PATH_MAX + 64];
    if (ok) {
        if (target_path)
            snprintf(d->path, sizeof d->path, "%s", target_path);
        sx_code_saved(d->code);
        d->fmt_dirty = 0;
        stamp(d);
        if (kept)
            snprintf(m, sizeof m, _("Saved %s."), doc_name(i));
        else
            snprintf(m, sizeof m, "%s", _("Saved, but the file's owner or group couldn't be kept."));
    } else {
        snprintf(m, sizeof m, _("Couldn't save %s."), dest);
    }
    status(m);
    fill_tabs();
    set_title();
    return ok;
}

static int save_doc(int i)
{
    return save_doc_opts(i, 0, NULL) == 1;
}

/* the disk's version into the editor; 0 it can't be read */
static int reload_doc(int i)
{
    Doc *d = &E.doc[i];
    size_t len = 0;
    char *text = read_file(d->path, &len);
    if (!text || memchr(text, 0, len)) {
        free(text);
        return 0;
    }
    char *u = from_disk(d, text, len, 1);
    free(text);
    text = u;
    d->fmt_dirty = 0;
    sx_code_reload(d->code, text);
    free(text);
    stamp(d);
    return 1;
}

/* every second: what changed on the disk */
static void watch(SxApp *app, void *data)
{
    (void) data;
    reap_poll();
    int any = 0;
    for (int i = 0; i < E.n_doc; i++) {
        Doc *d = &E.doc[i];
        struct stat st;
        if (!*d->path || (d->rs && d->rs->busy) || stat(d->path, &st) != 0)
            continue;               /* new, gone, or being replaced: next time */
        if (st.st_mtim.tv_sec == d->mtime && st.st_mtim.tv_nsec == d->mtime_ns && st.st_size == d->size)
            continue;
        if (!sx_code_modified(d->code)) {
            if (reload_doc(i) && i == E.cur) {
                char m[PATH_MAX + 64];
                snprintf(m, sizeof m, _("%s changed on the disk: reloaded."), doc_name(i));
                status(m);
            }
        } else if (!d->stale) {
            d->stale = 1;
            d->mtime = st.st_mtim.tv_sec, d->mtime_ns = st.st_mtim.tv_nsec, d->size = st.st_size;
            any = 1;
        }
    }
    if (any) {
        status(_("Changed on the disk too, and here not saved: Reload takes the disk's version, Save keeps yours."));
        reload_state();
    }
    if (XGetSelectionOwner(app->dpy, A_RUNNING) == None) {   /* the first window went: this one is it now */
        XSetSelectionOwner(app->dpy, A_RUNNING, E.win->win, CurrentTime);
        E.secondary = 0;                    /* and keeps what's open, for next time */
    }
    sx_after(app, 1000, watch, NULL);
}

static void on_reload(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!E.n_doc)
        return;
    if (reload_doc(E.cur)) {
        fill_tabs();
        set_title();
        status(_("Reloaded from the disk."));
    } else {
        status(_("Can't read it from the disk."));
    }
}

/* Reload: usable when it's needed, the file changed on the disk while yours isn't saved
 * (unchanged ones are reloaded by themselves); Ctrl+R and File → Reload any time */
static void reload_state(void)
{
    sx_widget_disable(E.b_reload, !(E.n_doc && E.cur >= 0 && E.cur < E.n_doc && E.doc[E.cur].stale));
}

static void close_doc(int i);
static int bar_doc(SxWidget *w, int i);
static void tab_close(SxWidget *w, int i, void *d)
{
    (void) d;
    close_doc(bar_doc(w, i));
}

/* the folder field: a folder becomes the left side; a file is opened (its folder on the left) */
/* the folder's name over the tree (all of it in the status line's path) */
static void folder_label(void)
{
    const char *b = strrchr(E.root, '/');
    sx_label_set(E.folder, b && b[1] ? b + 1 : E.root);
}

static void use_path(const char *t)
{
    char p[PATH_MAX], real[PATH_MAX];
    if (t[0] == '~')
        snprintf(p, sizeof p, "%s%s", getenv("HOME") ? getenv("HOME") : "", t + 1);
    else
        snprintf(p, sizeof p, "%s", t);
    if (!*p)
        return;
    struct stat st;
    if (!realpath(p, real) || stat(real, &st) != 0) {
        status(_("There's no such folder or file."));
        return;
    }
    if (S_ISDIR(st.st_mode)) {
        snprintf(E.root, sizeof E.root, "%s", real);
    } else {
        snprintf(E.root, sizeof E.root, "%s", real);
        *strrchr(E.root, '/') = 0;
        if (!*E.root)
            snprintf(E.root, sizeof E.root, "/");
        open_file(real);
    }
    E.chosen = 1;
    E.n_open_dirs = 0;
    {                                   /* to the top of the recent folders */
        int k = 0;
        char keep[8][PATH_MAX];
        snprintf(keep[k++], sizeof keep[0], "%s", E.root);
        for (int i = 0; i < E.n_recent && k < 8; i++)
            if (strcmp(E.recent[i], E.root))
                snprintf(keep[k++], sizeof keep[0], "%s", E.recent[i]);
        memcpy(E.recent, keep, sizeof keep);
        E.n_recent = k;
    }
    folder_label();
    fill_tree();
    fill_tabs();                        /* the left side: the tree now, not the two buttons */
    save_state();
    status("");
}

/* which tab a text is in now (tabs move and close while a window asks); -1 closed */
static int doc_with(const SxWidget *code)
{
    for (int i = 0; i < E.n_doc; i++)
        if (E.doc[i].code == code)
            return i;
    return -1;
}

/* ---- Open…: millerSX chooses ("why do we have it else"), its answer on a pipe ---- */
static int PICK_SAVE;                   /* the answer is where to save (Save as), not what to open */
static SxWidget *PICK_FOR;              /* … this text, whatever tab is in front by then */
static void save_as(const char *typed);

/* its folder isn't yours to write in: root is asked (unless that file has root open already) */
static int needs_root(const Doc *d)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", d->path);
    char *slash = strrchr(dir, '/');
    if (!slash || geteuid() == 0 || d->rs)
        return 0;
    slash[slash == dir] = 0;
    return access(dir, W_OK) != 0;
}

/* the next new file that has no name yet is asked about (millerSX, one at a time); 0: none left */
static int save_all_unnamed(void)
{
    for (int i = 0; i < E.n_doc; i++)
        if (!*E.doc[i].path && doc_dirty(i)) {
            save_doc_opts(i, 0, NULL);
            return 1;
        }
    return 0;
}

static char NOT_ALL[600];               /* Save all: what stayed unsaved, said once the new files are through too */

/* Ctrl+Shift+A: every file with changes. Not one that somebody changed on the disk meanwhile (Save on it alone
 * keeps yours, knowingly), and one password at a time */
static void save_all(void)
{
    int done = 0, stale = 0, root = 0, asked = 0, failed = -1, open = 0;
    for (int i = 0; i < E.n_doc; i++) {
        Doc *d = &E.doc[i];
        if (!doc_dirty(i))
            continue;
        open++;
        if (!*d->path)
            continue;
        if (d->stale) {
            stale++;
            continue;
        }
        if (needs_root(d) && asked++) {
            root++;
            continue;
        }
        int r = save_doc_opts(i, 0, NULL);
        if (r == 1)
            done++;
        else if (!r && failed < 0)
            failed = i;
    }
    char m[PATH_MAX + 400] = "";
    if (!open)
        snprintf(m, sizeof m, "%s", _("Everything is saved already."));
    else if (failed >= 0)
        snprintf(m, sizeof m, _("Couldn't save %s."), doc_name(failed));
    else if (done)
        snprintf(m, sizeof m, ngettext("%d file saved.", "%d files saved.", (unsigned long) done), done);
    if (stale)
        snprintf(m + strlen(m), sizeof m - strlen(m), "%s", *m ? "  " : ""),
        snprintf(m + strlen(m), sizeof m - strlen(m), ngettext("%d changed on the disk too: not saved.",
                                                               "%d changed on the disk too: not saved.",
                                                               (unsigned long) stale), stale);
    if (root)
        snprintf(m + strlen(m), sizeof m - strlen(m), "%s", *m ? "  " : ""),
        snprintf(m + strlen(m), sizeof m - strlen(m), ngettext("%d more needs root: save it on its own.",
                                                               "%d more need root: save them one by one.",
                                                               (unsigned long) root), root);
    snprintf(NOT_ALL, sizeof NOT_ALL, "%.599s", stale || root || failed >= 0 ? m : "");
    if (*m)
        status(m);
    E.saving_all = save_all_unnamed();
}

/* Ctrl+T: a terminal window in the folder of the file (a new one: in the folder on the left, else at home) */
static void terminal_here(void)
{
    char dir[PATH_MAX] = "";
    if (E.n_doc)
        snprintf(dir, sizeof dir, "%s", E.doc[E.cur].path);
    char *slash = strrchr(dir, '/');
    if (slash)
        slash[slash == dir] = 0;
    const char *home = getenv("HOME");
    sx_spawn_terminal(NULL, *dir ? dir : *E.root ? E.root : home ? home : "/");
}

static void picked(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) data;
    E.picking = 0;
    char buf[PATH_MAX + 2];
    snprintf(buf, sizeof buf, "%.*s", (int) strcspn(out, "\n"), out);   /* nothing: cancelled */
    int all = E.saving_all;
    E.saving_all = 0;
    if (!*buf) {
        if (all && *NOT_ALL)
            status(NOT_ALL);
        return;
    }
    if (!PICK_SAVE) {
        use_path(buf);
        return;
    }
    int i = doc_with(PICK_FOR);
    if (i < 0)
        return;                         /* closed meanwhile */
    if (i != E.cur)
        show_doc(i);
    snprintf(E.save_armed, sizeof E.save_armed, "%.*s", (int) sizeof E.save_armed - 1, buf);    /* there already: millerSX asked */
    save_as(buf);
    if (all && !doc_dirty(E.cur)) {         /* Save all: the next new one */
        E.saving_all = save_all_unnamed();
        if (!E.saving_all && *NOT_ALL)
            status(NOT_ALL);
    }
}

/* mode: "file", "folder", "any" or "save" (then with the file's name); millerSX starts in the
 * folder on the left (or home; saving: the file's own folder) */
static void pick(const char *mode)
{
    if (E.picking)
        return;
    PICK_SAVE = !strcmp(mode, "save");
    char name[NAME_MAX + 1] = "", dir[PATH_MAX] = "";
    PICK_FOR = PICK_SAVE && E.n_doc ? E.doc[E.cur].code : NULL;
    if (PICK_SAVE && E.n_doc) {
        const char *p = E.doc[E.cur].path, *b = strrchr(p, '/');
        snprintf(name, sizeof name, "%s", *p && b ? b + 1 : _("new file.txt"));
        if (*p && b)
            snprintf(dir, sizeof dir, "%.*s", (int) (b - p) > 0 ? (int) (b - p) : 1, p);
    }
    const char *home = getenv("HOME");
    char *in = *dir ? dir : *E.root ? E.root : home ? (char *) home : "/";
    char *save[] = { "millersx", "--choose", "save", name, in, NULL };
    char *open[] = { "millersx", "--choose", (char *) mode, in, NULL };
    if (sx_run_async(E.app, PICK_SAVE ? save : open, NULL, NULL, 0, picked, NULL) >= 0)
        E.picking = 1;
}

static void menu_free(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void open_chosen(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    pick(d);
}

/* File → Recent files: inside the folder on the left, its tab; elsewhere, with its folder */
static void open_rfile(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", E.rfile[(intptr_t) d]);
    size_t rl = strlen(E.root);
    if (E.chosen && rl && !strncmp(p, E.root, rl) && (p[rl] == '/' || !strcmp(E.root, "/")))
        open_file(p);
    else
        use_path(p);
}

static void open_recent(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", E.recent[(intptr_t) d]);
    use_path(p);
}

/* Open…: a folder, a file (millerSX chooses), or one of the recent folders */
static void on_open(SxWidget *w, void *d)
{
    if (strcmp(d, "any")) {             /* the big buttons when nothing is open yet */
        pick(d);
        return;
    }
    SxMenu *m = sx_menu_new(E.app);
    sx_menu_add(m, _("Open a folder…"), open_chosen, "folder");
    sx_menu_add(m, _("Open a file…\tCtrl+O"), open_chosen, "file");
    if (E.n_recent > 1 || (E.n_recent == 1 && strcmp(E.recent[0], E.root))) {
        sx_menu_add_separator(m);
        const char *home = getenv("HOME");
        size_t hl = home ? strlen(home) : 0;
        for (int i = 0; i < E.n_recent; i++) {
            if (!strcmp(E.recent[i], E.root))
                continue;               /* the one open now */
            char l[PATH_MAX + 4];
            if (hl > 1 && !strncmp(E.recent[i], home, hl) && E.recent[i][hl] == '/')
                snprintf(l, sizeof l, "~%s", E.recent[i] + hl);
            else
                snprintf(l, sizeof l, "%s", E.recent[i]);
            sx_menu_add(m, l, open_recent, (void *) (intptr_t) i);
        }
    }
    sx_menu_on_done(m, menu_free, NULL);
    Window child;
    int rx, ry;
    XTranslateCoordinates(E.app->dpy, E.win->win, E.app->root, w->x, w->y + w->h, &rx, &ry, &child);
    sx_menu_popup(m, rx, ry, 1);
}

/* ---- tabs and the status line ---- */
static void on_tab(SxWidget *w, void *d)
{
    (void) d;
    show_doc(bar_doc(w, sx_tabs_get(w)));
}

/* a right click on a file's tab: its colours, by its name or chosen by hand (BBCode in a .txt,
 * Markdown in a file without an ending …); kept while it's open */
static void on_colours(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    intptr_t v = (intptr_t) data;
    int i = (int) (v >> 8), lang = (int) (v & 0xff) - 1;   /* lang -1: by its name again */
    if (i < 0 || i >= E.n_doc)
        return;
    Doc *d = &E.doc[i];
    d->hand_lang = lang + 1;
    if (lang < 0)
        sx_code_lang(d->code, d->path);
    else
        sx_code_set_lang(d->code, lang);
}

/* Encoding ▸ / Line endings ▸: how the file is saved from now on (it shows as ● until it is) */
static void on_format(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    intptr_t v = (intptr_t) data;
    int i = (int) (v >> 8), what = (int) (v & 0xff);    /* 0, 1: UTF-8, Latin-1; 2, 3: LF, CRLF */
    if (i < 0 || i >= E.n_doc)
        return;
    Doc *d = &E.doc[i];
    int was_enc = d->enc, was_crlf = d->crlf;
    if (what < 2)
        d->enc = what ? ENC_LATIN1 : ENC_UTF8;
    else
        d->crlf = what == 3;
    if (d->enc == was_enc && d->crlf == was_crlf)
        return;
    d->fmt_dirty = 1;
    d->edit_gen++;
    char m2[200];
    if (what < 2)
        snprintf(m2, sizeof m2, _("Saved as %s from now on (Ctrl+S)."), enc_name(d->enc));
    else
        snprintf(m2, sizeof m2, d->crlf ? _("Saved with Windows line endings (CRLF) from now on (Ctrl+S).")
                                        : _("Saved with Linux line endings (LF) from now on (Ctrl+S)."));
    status(m2);
    fill_tabs();
    set_title();
}

/* Indent, or none at all: the selection's lines, or the whole file */
static void indent_now(int i, int none)
{
    if (!sx_code_can_indent(E.doc[i].code, none))
        return;
    int line, n = sx_code_indent(E.doc[i].code, none, &line);
    char m2[200];
    if (n == SX_INDENT_BRACKETS)
        snprintf(m2, sizeof m2, _("Line %d: a bracket has no partner. Nothing changed."), line);
    else if (n == SX_INDENT_HTML)
        snprintf(m2, sizeof m2, _("Line %d: HTML in the code. Nothing changed."), line);
    else if (n < 0)
        snprintf(m2, sizeof m2, "%s", _("Nothing changed."));
    else if (!n)
        snprintf(m2, sizeof m2, "%s", none ? _("There is no indentation.") : _("Indented already."));
    else
        snprintf(m2, sizeof m2, ngettext("%d line changed (Ctrl+Z takes it back).",
                                         "%d lines changed (Ctrl+Z takes them back).", (unsigned long) n), n);
    status_at(i, m2);
}

/* Indentation ▸: for this file, while it's open (the settings are for the others) */
static void on_indentation(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    intptr_t v = (intptr_t) data;
    int i = (int) (v >> 8);
    if (i < 0 || i >= E.n_doc)
        return;
    Doc *d = &E.doc[i];
    int what = (int) (v & 0xff);
    if (what >= 2) {
        indent_now(i, what == 3);
    } else {
        d->hand_indent = !doc_indent(d) + 1;
        sx_code_autoindent(d->code, doc_indent(d));
    }
}

/* file i's Colours, Indentation, Encoding and Line endings: the tab's right click and the Text menu */
static void doc_subs(SxMenu *m, int i)
{
    Doc *d = &E.doc[i];
    SxMenu *sub = sx_menu_new(E.app);
    sx_menu_add_check(sub, _("By its name"), !d->hand_lang, on_colours, (void *) (((intptr_t) i << 8) | 0));
    sx_menu_add_separator(sub);
    int now = sx_code_get_lang(d->code);
    for (int k = 0; k < sx_code_lang_count(); k++)
        sx_menu_add_check(sub, sx_code_lang_name(k), d->hand_lang && k == now, on_colours,
                          (void *) (((intptr_t) i << 8) | (k + 1)));
    sx_menu_add_sub(m, _("Colours"), sub);
    SxMenu *ind = sx_menu_new(E.app);
    sx_menu_add_check(ind, _("Indent new lines"), doc_indent(d), on_indentation, (void *) (((intptr_t) i << 8) | 1));
    sx_menu_add_separator(ind);
    sx_menu_add(ind, _("Indent"), on_indentation, (void *) (((intptr_t) i << 8) | 2));
    if (!sx_code_can_indent(d->code, 0))
        sx_menu_disable(ind, sx_menu_count(ind) - 1);
    sx_menu_add(ind, _("Remove indentation"), on_indentation, (void *) (((intptr_t) i << 8) | 3));
    if (!sx_code_can_indent(d->code, 1))
        sx_menu_disable(ind, sx_menu_count(ind) - 1);
    sx_menu_add_sub(m, _("Indentation"), ind);
    SxMenu *enc = sx_menu_new(E.app);
    sx_menu_add_check(enc, "UTF-8", d->enc == ENC_UTF8, on_format, (void *) (((intptr_t) i << 8) | 0));
    sx_menu_add_check(enc, "Latin-1 (ISO-8859-1)", d->enc == ENC_LATIN1, on_format, (void *) (((intptr_t) i << 8) | 1));
    sx_menu_add_sub(m, _("Encoding"), enc);
    SxMenu *eol = sx_menu_new(E.app);
    sx_menu_add_check(eol, _("Linux (LF)"), !d->crlf, on_format, (void *) (((intptr_t) i << 8) | 2));
    sx_menu_add_check(eol, _("Windows (CRLF)"), d->crlf, on_format, (void *) (((intptr_t) i << 8) | 3));
    sx_menu_add_sub(m, _("Line endings"), eol);
}

static int pane_docs(int p, int *out);

static void tab_menu(SxWidget *w, int i, void *data)
{
    (void) data;
    i = bar_doc(w, i);
    if (i < 0 || i >= E.n_doc)
        return;
    SxMenu *m = sx_menu_new(E.app);
    sx_menu_add(m, _("Own window"), tab_act, (void *) (((intptr_t) i << 8) | 0));
    /* what it does, said where it's clicked (brobr: one "Column view" meant "to the right" on the
     * left, nothing on the right, and back to tabs when the left had only this one) */
    if (!E.split) {
        sx_menu_add(m, _("Column view"), tab_act, (void *) (((intptr_t) i << 8) | 1));
        if (E.n_doc < 2)
            sx_menu_disable(m, sx_menu_count(m) - 1);
    } else {
        int ix[MAX_OPEN], left = E.doc[i].pane == 0;
        /* TRANSLATORS: a tab's right click in column view: this file into the other column */
        sx_menu_add(m, left ? _("Move to the right column") : _("Move to the left column"), tab_act,
                    (void *) (((intptr_t) i << 8) | (left ? 1 : 3)));
        if (pane_docs(E.doc[i].pane, ix) < 2)      /* its column would be empty: Back to tabs does that */
            sx_menu_disable(m, sx_menu_count(m) - 1);
        sx_menu_add(m, _("Back to tabs"), tab_act, (void *) (((intptr_t) i << 8) | 2));
    }
    sx_menu_add_separator(m);
    doc_subs(m, i);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- side by side: each file in a column, each column its tabs ---- */
static int pane_of(int k)
{
    return E.split ? E.doc[k].pane : 0;
}

static int pane_docs(int p, int *out)          /* column p's files, in the row's order */
{
    int n = 0;
    for (int k = 0; k < E.n_doc; k++)
        if (pane_of(k) == p)
            out[n++] = k;
    return n;
}

static int bar_doc(SxWidget *w, int i)          /* tab i of a row: which file */
{
    int ix[MAX_OPEN], n = pane_docs(w && w == E.tabs2 ? 1 : 0, ix);
    return i >= 0 && i < n ? ix[i] : -1;
}

/* the columns as they should be: one emptied: one column again; each shows one of its own */
static void normalize(void)
{
    if (E.split) {
        int a = 0, b = 0;
        for (int k = 0; k < E.n_doc; k++)
            E.doc[k].pane ? b++ : a++;
        if (!a || !b)
            E.split = 0;
    }
    if (!E.split) {
        for (int k = 0; k < E.n_doc; k++)
            E.doc[k].pane = 0;
        E.left = E.right = E.cur;
        return;
    }
    int ix[MAX_OPEN];
    if (E.left < 0 || E.left >= E.n_doc || E.doc[E.left].pane != 0)
        E.left = pane_docs(0, ix) ? ix[0] : 0;
    if (E.right < 0 || E.right >= E.n_doc || E.doc[E.right].pane != 1)
        E.right = pane_docs(1, ix) ? ix[0] : 0;
    if (E.cur >= 0 && E.cur < E.n_doc && E.cur != E.left && E.cur != E.right)
        E.cur = E.doc[E.cur].pane ? E.right : E.left;
}

/* a row of tabs for files ix: made anew when the names changed (a tab being dragged stays) */
static void make_bar(SxWidget **bar, char *had, size_t hn, const int *ix, int n, int sel)
{
    static char text[2][MAX_OPEN][120];
    int which = bar == &E.tabs2;
    const char *names[MAX_OPEN];
    char now[MAX_OPEN * 64];
    size_t k = 0;
    now[0] = 0;
    for (int i = 0; i < n; i++) {
        snprintf(text[which][i], sizeof text[0][0], "%s", doc_name(ix[i]));
        names[i] = text[which][i];
        if (k < sizeof now - 1)
            k += (size_t) snprintf(now + k, sizeof now - k, "%s/", names[i]);
    }
    if (*bar && n && !strcmp(now, had)) {
        sx_tabs_set(*bar, sel);
    } else {
        snprintf(had, hn, "%s", now);
        if (*bar)
            sx_widget_destroy(*bar);
        *bar = NULL;
        if (!n)
            return;
        *bar = sx_tabs_new(E.win, names, n, sel);
        sx_widget_on_change(*bar, on_tab, NULL);
        sx_tabs_closable(*bar, tab_close, NULL);
        sx_tabs_on_menu(*bar, tab_menu, NULL);
        sx_tabs_on_drop(*bar, tab_dropped, NULL);
    }
    for (int i = 0; i < n; i++)
        sx_tabs_mark(*bar, i, doc_dirty(ix[i]));
}

static void fill_tabs(void)
{
    static char had0[MAX_OPEN * 64], had1[MAX_OPEN * 64];
    for (int i = 0; i < E.n_doc; i++) {         /* (the names, as before, for whoever reads them) */
        snprintf(E.tab_text[i], sizeof E.tab_text[0], "%s", doc_name(i));
        E.tab_names[i] = E.tab_text[i];
    }
    normalize();
    int ix[MAX_OPEN], n = pane_docs(0, ix), sel = 0;
    for (int i = 0; i < n; i++)
        if (ix[i] == (E.split ? E.left : E.cur))
            sel = i;
    make_bar(&E.tabs, had0, sizeof had0, ix, n, sel);
    n = E.split ? pane_docs(1, ix) : 0;
    sel = 0;
    for (int i = 0; i < n; i++)
        if (ix[i] == E.right)
            sel = i;
    make_bar(&E.tabs2, had1, sizeof had1, ix, n, sel);
    sx_widget_show(E.b_reload, E.n_doc > 0);
    reload_state();
    if (!E.chosen)                      /* nothing chosen: said where the folder's name goes (File opens one) */
        sx_label_set(E.folder, _("No folder open"));
    sx_widget_show(E.side, E.chosen);
    sx_window_relayout(E.win);
}

/* ---- the words at the bottom: counted 2 s after the typing stops (each key puts it off), at once
 * for a selection or another file; one pass over the text, nothing while you type ---- */

/* the files shown: the current one, or both halves side by side */
static int shown_docs(int *k)
{
    if (E.split && E.left < E.n_doc && E.right < E.n_doc && E.left != E.right) {
        k[0] = E.left, k[1] = E.right;
        return 2;
    }
    if (E.n_doc && E.cur >= 0 && E.cur < E.n_doc) {
        k[0] = E.cur;
        return 1;
    }
    return 0;
}

static void count_now(SxApp *a, void *data)
{
    (void) a; (void) data;
    E.count_timer = 0;
    E.count_typed = 0;
    int k[2], n = shown_docs(k);
    for (int i = 0; i < n; i++) {
        Doc *d = &E.doc[k[i]];
        int l, c;
        sx_code_selection(d->code, &d->sel_from, &d->sel_to);
        d->words_sel = sx_code_count(d->code, &l, &d->words, &c);
        d->counted = 1;
    }
    status(NULL);
}

static void count_in(int ms)
{
    if (E.count_timer)
        sx_after_cancel(E.app, E.count_timer);
    E.count_timer = sx_after(E.app, ms, count_now, NULL);
}

/* every redraw: the cursor moved without a change (arrows, a click, a search): the bottom line says where */
static int POS_TIMER;
static void pos_now(SxApp *a, void *d)
{
    (void) a; (void) d;
    POS_TIMER = 0;
    status(NULL);
}

static void pos_check(void)
{
    int k[2], n = shown_docs(k), moved = 0;
    for (int i = 0; i < n; i++) {
        Doc *d = &E.doc[k[i]];
        int l, c;
        sx_code_cursor(d->code, &l, &c);
        if (l != d->at_line || c != d->at_col) {
            d->at_line = l, d->at_col = c;
            moved = 1;
        }
    }
    if (moved && !POS_TIMER)            /* not in the middle of painting */
        POS_TIMER = sx_after(E.app, 1, pos_now, NULL);
}

/* every redraw: a file shown not counted yet, or a selection moved (not by typing): at once */
static void count_check(void)
{
    if (E.count_timer && !E.count_typed)
        return;                         /* a count at once is coming anyway */
    int k[2], n = shown_docs(k);
    for (int i = 0; i < n; i++) {
        Doc *d = &E.doc[k[i]];
        if (!d->counted) {
            count_in(1);
            return;
        }
        if (E.count_typed)              /* typing: its count comes after the pause */
            continue;
        size_t from, to;
        int sel = sx_code_selection(d->code, &from, &to);
        if (sel != d->words_sel || (sel && (from != d->sel_from || to != d->sel_to))) {
            count_in(1);
            return;
        }
    }
}

/* the bottom line for file k: what just happened first (Saved, Couldn't save, close again …),
 * the path last: a long one is what gets cut, never the message ("slynxedit cannot save, cannot
 * close") */
static void bottom_line(int k, const char *msg, char *t, size_t tn)
{
    const Doc *cd = &E.doc[k];
    int l, c;
    sx_code_cursor(cd->code, &l, &c);
    const char *home = getenv("HOME"), *p = cd->path;
    char shown[PATH_MAX + 2];
    size_t hl = home ? strlen(home) : 0;
    if (hl > 1 && !strncmp(p, home, hl) && p[hl] == '/')
        snprintf(shown, sizeof shown, "~%s", p + hl);
    else
        snprintf(shown, sizeof shown, "%s", p);
    if (cd->enc != ENC_UTF8 || cd->crlf) {   /* not the usual: said, before the path */
        char fmt[PATH_MAX + 64];
        snprintf(fmt, sizeof fmt, "%s%s%s   ·   %.3900s", cd->enc != ENC_UTF8 ? enc_name(cd->enc) : "",
                 cd->enc != ENC_UTF8 && cd->crlf ? ", " : "", cd->crlf ? "CRLF" : "", shown);
        snprintf(shown, sizeof shown, "%.4000s", fmt);
    }
    char more[200] = "";                /* the words, then "not saved" */
    if (cd->counted) {
        char wd[120];
        snprintf(wd, sizeof wd, cd->words_sel ? ngettext("%d word selected", "%d words selected", (unsigned long) cd->words)
                                              : ngettext("%d word", "%d words", (unsigned long) cd->words), cd->words);
        snprintf(more, sizeof more, "   ·   %s", wd);
    }
    if (doc_dirty(k))
        snprintf(more + strlen(more), sizeof more - strlen(more), "%s", _("   ·   not saved"));
    snprintf(t, tn, _("%.300s%sline %d, column %d of %d%s   ·   %.2000s"), msg, *msg ? "   ·   " : "", l, c,
             sx_code_lines(cd->code), more, shown);
}

/* what just happened: in the half of the file it's about (side by side), else across */
static char LAST[PATH_MAX + 200];
static int LAST_DOC = -1;

static void status_at(int k, const char *msg)
{
    if (msg) {
        snprintf(LAST, sizeof LAST, "%s", msg);
        LAST_DOC = k;
    }
    char t[PATH_MAX + 400], t2[PATH_MAX + 400];
    int ks[2], n = shown_docs(ks);
    if (n == 2) {
        bottom_line(ks[0], LAST_DOC == ks[0] ? LAST : "", t, sizeof t);
        bottom_line(ks[1], LAST_DOC == ks[1] ? LAST : "", t2, sizeof t2);
        sx_label_set(E.status2, t2);
    } else if (n == 1) {
        bottom_line(ks[0], LAST, t, sizeof t);
    } else {
        snprintf(t, sizeof t, "%s", *LAST ? LAST : E.chosen ? _("Open a file on the left.") : _("Open a folder to work in, or a file (Ctrl+O)."));
    }
    sx_label_set(E.status, t);
    if (n != 2 && E.status2->visible)
        sx_window_relayout(E.win);      /* one column again: one line across */
    else if (n == 2 && !E.status2->visible)
        sx_window_relayout(E.win);
    if (msg)
        LAST[0] = msg[0] ? LAST[0] : 0;
}

static void status(const char *msg)
{
    status_at(E.cur, msg);
}

static void show_doc(int i)
{
    if (i < 0 || i >= E.n_doc)
        return;
    if (E.split) {                      /* into its own column */
        if (E.doc[i].pane)
            E.right = i;
        else
            E.left = i;
    }
    E.cur = i;
    for (int k = 0; k < E.n_doc; k++)
        sx_widget_show(E.doc[k].code, E.split ? (k == E.left || k == E.right) : k == i);
    sx_window_focus(E.win, E.doc[i].code);
    sx_window_relayout(E.win);
    fill_tabs();
    fill_tree();
    set_title();
    status("");
    save_state();
    reload_state();             /* this file's own: changed on the disk or not */
}

/* the keyboard went into one half: that file is the current one (its tab, its name above) */
static void on_focus(SxWindow *w, SxWidget *wd, void *d)
{
    (void) w; (void) d;
    if (!E.split)
        return;
    for (int k = 0; k < E.n_doc; k++)
        if (E.doc[k].code == wd && k != E.cur) {
            E.cur = k;
            fill_tabs();
            fill_tree();                /* the tree marks it too */
            set_title();
            status("");
        }
}

/* Ctrl+\: two files side by side (the one before beside this one), or one again */
static void toggle_split(void)
{
    if (!E.split && E.n_doc < 2)        /* one file: nothing to put beside it */
        return;
    if (E.split) {                      /* one column again: all the files in it */
        E.split = 0;
    } else {                            /* the one before beside this one, in a column of its own */
        int other = E.cur > 0 ? E.cur - 1 : E.cur + 1;
        for (int k = 0; k < E.n_doc; k++)
            E.doc[k].pane = 0;
        E.doc[other].pane = 1;
        E.split = 1;
        E.left = E.cur, E.right = other;
    }
    normalize();
    show_doc(E.cur);
}

/* F4 (as in Kate): a terminal under the file, in the folder on the left; hidden again it goes on
 * running (F4 shows it as it was); `exit` in it ends it, F4 then starts a new one */
static int term_alive(void)
{
    Window r, par, *kids;
    unsigned nk = 0;
    if (!E.term_holder || !XQueryTree(E.app->dpy, E.term_holder, &r, &par, &kids, &nk))
        return 0;
    if (kids)
        XFree(kids);
    return nk > 0 && E.term_pid > 0 && kill(E.term_pid, 0) == 0;
}

/* ---- the left side's grip ---- */
static int side_part(SxWidget *f)       /* one of the side's own parts (out of sight when it's shut) */
{
    return f && (f == E.side || f == E.folder || f == E.b_open);
}

static void side_after(void)            /* shut: the keys go to the file you're in, not the hidden list */
{
    if (E.side_shut && side_part(E.win->focus) && E.n_doc)
        sx_window_focus(E.win, E.doc[E.cur].code);
    save_state();
    sx_window_relayout(E.win);
}

static void side_drag(SxWidget *w, int moved, int phase, void *d)
{
    (void) w; (void) d;
    SxApp *a = E.app;
    if (phase == SX_GRIP_START) {
        E.side_from = E.side_shut ? 0 : sx_pt(a, E.side_w * SX_STORED);
        E.side_was = E.side_w;
        return;
    }
    int px = E.side_from + moved, most = E.win->w - sx_pt(a, 225);
    if (px < sx_pt(a, SIDE_SHUT)) {     /* nearly shut: shut, and it opens again as wide as before */
        E.side_shut = 1;
        E.side_w = E.side_was;
    } else {
        E.side_shut = 0;
        if (px > most)
            px = most;
        if (px < sx_pt(a, SIDE_MIN))
            px = sx_pt(a, SIDE_MIN);
        E.side_w = (int) (sx_to_pt(a, px) / SX_STORED + 0.5);
    }
    if (phase == SX_GRIP_DONE) {
        side_after();
    } else {
        sx_window_relayout(E.win);
    }
}

static void side_toggle(SxWidget *w, void *d)   /* a double click on the grip, Ctrl+B */
{
    (void) w; (void) d;
    E.side_shut = !E.side_shut;
    side_after();
}

static void toggle_terminal(void)
{
    SxApp *a = E.app;
    if (!E.term_holder)
        E.term_holder = XCreateSimpleWindow(a->dpy, E.win->win, 0, 0, 1, 1, 0, 0, a->theme.sidebar.pixel);
    E.term_on = !E.term_on;
    if (E.term_on) {
        if (!term_alive()) {
            char id[32];
            snprintf(id, sizeof id, "0x%lx", (unsigned long) E.term_holder);
            const char *home = getenv("HOME");
            const char *dir = *E.root ? E.root : home ? home : "/";
            pid_t p = fork();
            if (p == 0) {
                setsid();
                execlp("slynxterm", "slynxterm", "--into", id, "-d", dir, (char *) NULL);
                _exit(127);
            }
            E.term_pid = p;
        }
        XMapWindow(a->dpy, E.term_holder);
        status(_("The terminal: F4 hides it (it goes on running), a click goes into it."));
    } else {
        XUnmapWindow(a->dpy, E.term_holder);
        XSetInputFocus(a->dpy, E.win->win, RevertToParent, CurrentTime);   /* the keys back to the file */
        status("");
    }
    sx_window_relayout(E.win);
}

/* Ctrl+N: a new, empty file; its first Save asks where (in the folder on the left) */
static void new_doc(void)
{
    if (E.n_doc >= MAX_OPEN) {
        status(_("Too many files open: close one first (Ctrl+W)."));
        return;
    }
    Doc *d = &E.doc[E.n_doc];
    memset(d, 0, sizeof *d);
    d->pane = E.split && E.cur >= 0 && E.cur < E.n_doc ? E.doc[E.cur].pane : 0;
    d->code = sx_code_new(E.win);
    setup_code(d);
    sx_code_set(d->code, "");
    sx_widget_on_change(d->code, on_code, NULL);
    E.n_doc++;
    show_doc(E.n_doc - 1);
    status(_("A new file: Ctrl+S asks where it goes."));
}

/* Save as: the path in the bar (~ for home; a bare name goes into the folder on the left) */
static void save_as(const char *typed)
{
    if (!E.n_doc || !*typed)
        return;
    char path[PATH_MAX];
    const char *home = getenv("HOME");
    if (typed[0] == '~' && (typed[1] == '/' || !typed[1]))
        snprintf(path, sizeof path, "%s%s", home ? home : "", typed + 1);
    else if (typed[0] != '/') {
        if (!sx_fits(path, "%s/%s", *E.root ? E.root : (home ? home : "."), typed)) {
            status(_("That path is too long."));
            return;
        }
    } else {
        snprintf(path, sizeof path, "%s", typed);
    }
    size_t n = strlen(path);
    if (!n || path[n - 1] == '/') {
        status(_("A file's name is needed, not a folder."));
        return;
    }
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", path);
    *strrchr(dir, '/') = 0;
    struct stat st;
    if (stat(*dir ? dir : "/", &st) != 0 || !S_ISDIR(st.st_mode)) {
        status(_("That folder isn't there."));
        return;
    }
    for (int i = 0; i < E.n_doc; i++)
        if (i != E.cur && !strcmp(E.doc[i].path, path)) {
            status(_("That file is open in another tab."));
            return;
        }
    if (strcmp(path, E.doc[E.cur].path) && access(path, F_OK) == 0 && strcmp(E.save_armed, path)) {
        snprintf(E.save_armed, sizeof E.save_armed, "%s", path);
        status(_("That file is there already: Enter again replaces it."));
        return;
    }
    E.save_armed[0] = 0;
    Doc *d = &E.doc[E.cur];
    int r = save_doc_opts(E.cur, 0, path);
    if (r == 1) {
        if (d->rs && strcmp(d->rs->path, path) != 0)
            root_save_stop(d);
        if (!d->hand_lang)
            sx_code_lang(d->code, path);    /* colours for its (new) kind, unless chosen by hand */
        bar_show(0);
        fill_tree();
        save_state();
    }
}

/* Close asks on the button itself (a message alone went unseen): "Close without saving?" */
static SxWidget *ASKING;                    /* the text the question is about (tabs move meanwhile; new ones have no path) */

static void close_answer(int button, void *data)
{
    (void) data;
    E.closing_armed = 0;
    int i = doc_with(ASKING);
    if (i < 0)
        return;
    if (button == 1)                        /* Close without saving */
        close_now(i);
    else if (button == 2 && save_doc_opts(i, 1, NULL) == 1)    /* Save (a new file: asks where; root save closes on OK) */
        close_now(i);
}

/* a tab's ×, Ctrl+W, a middle click: closed, or asked first when it isn't saved */
static void close_doc(int i)
{
    if (i < 0 || i >= E.n_doc)
        return;
    if (doc_dirty(i)) {
        if (E.closing_armed)
            return;                         /* asked already */
        E.closing_armed = 1;
        ASKING = E.doc[i].code;
        char text[NAME_MAX + 80];
        snprintf(text, sizeof text, _("%s has changes that aren't saved."), doc_name(i));
        const char *const B[] = { _("Cancel"), _("Close without saving"), _("Save") };
        sx_ask(E.app, E.win, _("Not saved"), text, B, 3, close_answer, NULL);
        return;
    }
    close_now(i);
}

static void close_now(int i)
{
    root_save_stop(&E.doc[i]);
    if (E.scope_code == E.doc[i].code)
        scope_drop();
    for (int k = 0; k < E.n_hits; k++)      /* Find all's lines in it: opened again by its path, a new file's lead nowhere */
        if (E.hit_code[k] == E.doc[i].code)
            E.hit_code[k] = *E.doc[i].path ? NULL : E.side;
    sx_widget_destroy(E.doc[i].code);
    memmove(&E.doc[i], &E.doc[i + 1], sizeof E.doc[0] * (size_t) (E.n_doc - i - 1));
    E.n_doc--;
    memset(&E.doc[E.n_doc], 0, sizeof E.doc[0]);
    int *ixs[] = { &E.cur, &E.left, &E.right };   /* the files after it moved up by one */
    for (int k = 0; k < 3; k++)
        *ixs[k] = *ixs[k] > i ? *ixs[k] - 1 : *ixs[k] == i ? -1 : *ixs[k];
    normalize();                        /* a column emptied: one again */
    if (E.n_doc)
        show_doc(i < E.n_doc ? i : E.n_doc - 1);
    else {
        fill_tabs();
        set_title();
        status("");
        save_state();
    }
}

/* ---- the bar at the bottom: find, go to a line ---- */
static void scope_drop(void)
{
    E.scope_code = NULL;
    sx_check_set(E.c_sel, 0);
    if (E.c_sel->visible) {
        sx_widget_show(E.c_sel, 0);
        sx_window_relayout(E.win);
    }
}

/* ---- Columns: a rectangle by its numbers, for 5 lines or 50000. What is meant is coloured in the text ---- */
static int num(SxWidget *w)
{
    long v = strtol(sx_entry_get(w), NULL, 10);
    return v < 0 ? 0 : v > 1 << 30 ? 1 << 30 : (int) v;
}

/* what the bar's numbers say; 0: no rectangle */
static int cols_block(SxCodeBlock *b)
{
    int from = num(E.col[0]), to = num(E.col[1]), all = sx_check_get(E.col_all), l1 = num(E.col[2]), l2 = num(E.col[3]);
    int open = !*sx_entry_get(E.col[1]);            /* no last column: to the lines' ends */
    if (!E.n_doc || from < 1 || (!open && to < from) || (!all && (l1 < 1 || l2 < l1)))
        return 0;
    int n = sx_code_lines(E.doc[E.cur].code);
    if (!all && l1 > n)
        return 0;
    *b = (SxCodeBlock) { all ? 0 : l1 - 1, all || l2 > n ? n - 1 : l2 - 1, from - 1, open ? -1 : to };
    return 1;
}

static void cols_show(void)
{
    SxCodeBlock b;
    int on = E.bar == 6 && cols_block(&b);
    for (int i = 0; i < E.n_doc; i++)
        sx_code_block(E.doc[i].code, on && i == E.cur ? &b : NULL);
}

static void on_cols(SxWidget *w, void *d)       /* a number, or All lines */
{
    (void) w; (void) d;
    int all = sx_check_get(E.col_all);
    sx_widget_disable(E.col[2], all);
    sx_widget_disable(E.col[3], all);
    cols_show();
}

static void cols_set(int i, int v)
{
    char t[16];
    snprintf(t, sizeof t, "%d", v);
    sx_entry_set(E.col[i], t);
}

/* the mouse selects while the bar is open: its columns; over several lines, those lines too */
static void on_pick(SxWidget *w, void *d)
{
    (void) d;
    SxCodeBlock b;
    int sel = E.bar == 6 && w == E.doc[E.cur].code ? sx_code_block_sel(w, &b) : 0;
    if (!sel)
        return;
    static char was[2][16];             /* the columns before the last pick: three clicks choose a line, and the */
    static struct timespec at;          /* second of them had taken a word's columns: those go back */
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    int soon = (now.tv_sec - at.tv_sec) * 1000 + (now.tv_nsec - at.tv_nsec) / 1000000 < 800;
    at = now;
    for (int i = 0; i < 2; i++)
        if (sel == 2 && soon)
            sx_entry_set(E.col[i], was[i]);
        else if (!soon)
            snprintf(was[i], sizeof was[i], "%.15s", sx_entry_get(E.col[i]));
    if (sel == 1) {                     /* (whole lines say nothing about columns) */
        cols_set(0, b.c1 + 1);
        cols_set(1, b.c2 > b.c1 ? b.c2 : b.c1 + 1);
    }
    if (b.l2 > b.l1 || sel == 2) {
        cols_set(2, b.l1 + 1);
        cols_set(3, b.l2 + 1);
        sx_check_set(E.col_all, 0);
    }
    on_cols(NULL, NULL);
}

/* the numbers from the selection's corners; within one line, or no selection: its columns in all lines */
static void cols_fill(void)
{
    SxCodeBlock b;
    SxWidget *code = E.doc[E.cur].code;
    int sel = sx_code_block_sel(code, &b), several = b.l2 > b.l1 || sel == 2;
    int v[4] = { b.c1 + 1, sel && b.c2 > b.c1 ? b.c2 : b.c1 + 1, several ? b.l1 + 1 : 1, several ? b.l2 + 1 : sx_code_lines(code) };
    for (int i = 0; i < 4; i++)
        cols_set(i, v[i]);
    if (sel == 2)                       /* whole lines: to their ends */
        sx_entry_set(E.col[1], "");
    sx_check_set(E.col_all, !several);
    if (sel) {                          /* the rectangle is what's coloured now, not the selection */
        size_t from, to;
        sx_code_selection(code, &from, &to);
        int top = sx_code_top(code);
        sx_code_select_bytes(code, from, from);
        sx_code_set_top(code, top);
    }
    on_cols(NULL, NULL);
}

/* 0 Copy, 1 Cut, 2 Delete, 3 Insert, 4 Sort ↑, 5 Sort ↓ */
static void on_cols_do(SxWidget *w, void *data)
{
    (void) w;
    int what = (int) (intptr_t) data, n = 0;
    SxCodeBlock b;
    char m[160];
    if (!cols_block(&b)) {
        status(_("These numbers don't fit: from 1 on, the smaller one first."));
        return;
    }
    SxWidget *code = E.doc[E.cur].code;
    if (what == 3 && !*sx_entry_get(E.ins)) {
        sx_window_focus(E.win, E.ins);
        status(_("The text to insert is missing."));
        return;
    }
    if (what >= 4) {
        int numbers;
        n = sx_code_block_sort(code, &b, what == 5, &numbers);
        if (!n)
            snprintf(m, sizeof m, "%s", _("In order already."));
        else
            snprintf(m, sizeof m, numbers ? _("%d lines sorted, as numbers (Ctrl+Z takes it back).")
                                          : _("%d lines sorted, as text (Ctrl+Z takes it back)."), n);
        status(m);
        return;
    }
    if (what < 2) {
        char *t = sx_code_block_text(code, &b, &n);
        if (n && t)
            sx_clip_set(E.app, t, 0);
        free(t);
    }
    if (n || what >= 2)
        n = what == 1 || what == 2 ? sx_code_block_delete(code, &b) : what == 3 ? sx_code_block_insert(code, &b, sx_entry_get(E.ins)) : n;
    if (!n)
        snprintf(m, sizeof m, "%s", _("No line reaches these columns."));
    else if (what == 0)
        snprintf(m, sizeof m, ngettext("Copied from %d line.", "Copied from %d lines.", (unsigned long) n), n);
    else
        snprintf(m, sizeof m, ngettext("%d line changed (Ctrl+Z takes it back).",
                                       "%d lines changed (Ctrl+Z takes them back).", (unsigned long) n), n);
    status(m);
}

static void bar_show(int what)
{
    E.bar = what;
    int cols = what == 6;
    for (int i = 0; i < 4; i++)
        sx_widget_show(E.col[i], cols);
    for (int i = 0; i < 6; i++)
        sx_widget_show(E.b_col[i], cols);
    for (int i = 0; i < 5; i++)
        sx_widget_show(E.col_text[i], cols);
    sx_widget_show(E.col_all, cols);
    sx_widget_show(E.ins, cols);
    E.save_armed[0] = 0;
    sx_entry_paths_on(E.bar_paths, what == 3);     /* paths under it only for Save as, not for Find */
    sx_widget_show(E.bar_entry, what && !cols);
    sx_widget_show(E.bar_label, what && !cols);
    sx_widget_show(E.rep_label, what == 4);
    sx_widget_show(E.rep_entry, what == 4);
    sx_widget_show(E.b_rep, what == 4);
    sx_widget_show(E.b_all, what == 4);
    sx_widget_show(E.b_bar_x, what != 0);
    sx_widget_show(E.b_to_rep, what == 1);
    int finds = what == 1 || what == 4;
    if (finds && E.n_doc) {                 /* a selection over several lines: it can be the only place */
        SxCodeRange r;
        if (sx_code_range(E.doc[E.cur].code, &r))
            E.scope_code = E.doc[E.cur].code, E.scope = r;
    } else if (!what) {
        E.scope_code = NULL;
        sx_check_set(E.c_sel, 0);
    }
    sx_widget_show(E.c_wild, finds || what == 5);
    sx_widget_show(E.c_regex, finds || what == 5);
    sx_widget_show(E.c_open, finds && E.n_doc > 1);
    sx_widget_show(E.c_sel, finds && E.scope_code != NULL);
    sx_widget_show(E.b_list, finds);
    sx_entry_search(E.bar_entry, what == 1 || what == 4 || what == 5);     /* the lupe only when it finds */
    if (cols) {
        cols_fill();
        sx_window_focus(E.win, E.col[0]);
        sx_entry_select(E.col[0], 0, -1);       /* another number: just typed */
    } else if (what) {
        sx_label_set(E.bar_label, what == 1 || what == 4 ? _("Find") : what == 2 ? _("Line")
                                  : what == 5 ? _("Search the folder") : _("Save as"));
        if (what == 3 && E.n_doc) {         /* the path it has, or the folder on the left */
            char t[PATH_MAX + 2];
            if (*E.doc[E.cur].path)
                snprintf(t, sizeof t, "%s", E.doc[E.cur].path);
            else
                snprintf(t, sizeof t, "%s/", *E.root ? E.root : getenv("HOME") ? getenv("HOME") : "");
            sx_entry_set(E.bar_entry, t);
        } else {
            sx_entry_set(E.bar_entry, "");
        }
        sx_window_focus(E.win, E.bar_entry);
    } else if (E.n_doc) {
        sx_window_focus(E.win, E.doc[E.cur].code);
    }
    if (!cols)
        cols_show();                    /* its colour goes */
    if (what == 5 && *E.hits_for)       /* again: what was searched for last time, to change */
        sx_entry_set(E.bar_entry, E.hits_for);
    sx_window_relayout(E.win);
}

/* ---- Ctrl+Shift+F: every line in the folder's files with the text in it (grep, in a child) ---- */
#define MAX_HITS 1000

static void hits_clear(void)
{
    for (int i = 0; i < E.n_hits; i++) {
        free(E.hit_path[i]);
        free(E.hit_rows[i]);
    }
    free(E.hit_code);
    E.hit_code = NULL;
    sx_find_free(E.hits_find);
    E.hits_find = NULL;
    free(E.hit_path);
    free(E.hit_rows);
    free(E.hit_line);
    E.hit_path = E.hit_rows = NULL;
    E.hit_line = NULL;
    E.n_hits = 0;
}

static void hits_fill(void)
{
    sx_list_set_items(E.hits, (const char *const *) E.hit_rows, E.n_hits, -1);
}

static void hit_add(const char *l, int line, const char *t, SxWidget *code)
{
    if (E.n_hits >= MAX_HITS)
        return;
    E.hit_code = realloc(E.hit_code, sizeof *E.hit_code * (size_t) (E.n_hits + 1));
    E.hit_code[E.n_hits] = code;
    E.hit_path = realloc(E.hit_path, sizeof *E.hit_path * (size_t) (E.n_hits + 1));
    E.hit_rows = realloc(E.hit_rows, sizeof *E.hit_rows * (size_t) (E.n_hits + 1));
    E.hit_line = realloc(E.hit_line, sizeof *E.hit_line * (size_t) (E.n_hits + 1));
    E.hit_path[E.n_hits] = strdup(l);
    E.hit_line[E.n_hits] = line;
    const char *rel = l;                /* the path from the folder on the left */
    size_t rl = strlen(E.root);
    if (rl && !strncmp(l, E.root, rl) && l[rl] == '/')
        rel = l + rl + 1;
    while (*t == ' ' || *t == '\t')
        t++;
    char row[700];
    snprintf(row, sizeof row, "%.200s:%d\t%.400s", rel, E.hit_line[E.n_hits], t);
    for (char *q = row; *q; q++)
        if ((unsigned char) *q < ' ' && *q != '\t')
            *q = ' ';
    E.hit_rows[E.n_hits] = strdup(row);
    E.n_hits++;
}

static void hit_line(char *l)           /* grep's: path:line:text */
{
    char *c1 = strchr(l, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;
    if (!c2)
        return;
    *c1 = 0;
    *c2 = 0;
    hit_add(l, atoi(c1 + 1), c2 + 1, NULL);
}

static void hits_ready(SxApp *a, void *d)
{
    (void) d;
    ssize_t k = read(E.hits_fd, E.hits_buf + E.hits_len, sizeof E.hits_buf - 1 - E.hits_len);
    if (k > 0) {
        E.hits_len += (size_t) k;
        E.hits_buf[E.hits_len] = 0;
        char *start = E.hits_buf, *nl;
        while ((nl = strchr(start, '\n'))) {
            *nl = 0;
            hit_line(start);
            start = nl + 1;
        }
        E.hits_len = strlen(start);
        memmove(E.hits_buf, start, E.hits_len + 1);
        if (E.hits_len >= sizeof E.hits_buf - 2)    /* one line too long: dropped */
            E.hits_len = 0;
        return;
    }
    sx_unwatch(a, E.hits_fd);
    close(E.hits_fd);
    E.hits_fd = -1;
    hits_fill();
    char m[400];
    if (!E.n_hits)
        snprintf(m, sizeof m, _("Nothing with \u201c%s\u201d in the folder."), E.hits_for);
    else if (E.n_hits >= MAX_HITS)
        snprintf(m, sizeof m, _("The first %d lines with \u201c%s\u201d (click one; Esc closes)."), E.n_hits, E.hits_for);
    else
        snprintf(m, sizeof m, ngettext("%d line with \u201c%s\u201d (click one; Esc closes).",
                                       "%d lines with \u201c%s\u201d (click one; Esc closes).", (unsigned long) E.n_hits),
                 E.n_hits, E.hits_for);
    status(m);
}

/* what the bar looks for, its way too; NULL: nothing typed, or no regular expression (said) */
static SxFind *bar_find(void)
{
    char why[200], m[300];
    SxFind *f = sx_find_new(sx_entry_get(E.bar_entry), sx_check_get(E.c_regex) ? SX_FIND_REGEX
                            : sx_check_get(E.c_wild) ? SX_FIND_WILD : SX_FIND_TEXT, why, sizeof why);
    if (!f && *why) {
        snprintf(m, sizeof m, _("Not a regular expression: %s"), why);
        status(m);
    }
    return f;
}

static void search_folder(const char *text)
{
    if (!*text || !*E.root) {
        status(*E.root ? _("Type what to look for.") : _("Open a folder first."));
        return;
    }
    if (E.hits_fd >= 0) {
        sx_unwatch(E.app, E.hits_fd);
        close(E.hits_fd);
        E.hits_fd = -1;
    }
    SxFind *f = bar_find();
    if (!f)
        return;
    hits_clear();
    E.hits_find = f;
    snprintf(E.hits_for, sizeof E.hits_for, "%s", text);
    E.hits_len = 0;
    const char *ere = sx_find_ere(f);
    int pp[2];
    if (pipe(pp))
        return;
    pid_t p = fork();
    if (p == 0) {
        close(pp[0]);
        dup2(pp[1], 1);
        int nul = open("/dev/null", O_WRONLY);
        if (nul >= 0)
            dup2(nul, 2);
        /* text files only (-I), not in .git and the like; a fixed string, case as typed; a pattern as in the files */
        execlp("grep", "grep", ere ? "-rnIiE" : "-rnIF", "--exclude-dir=.git", "--exclude-dir=node_modules", "--exclude-dir=build",
               "-m", "50", "--", ere ? ere : text, E.root, (char *) NULL);
        _exit(127);
    }
    close(pp[1]);
    if (p < 0) {
        close(pp[0]);
        return;
    }
    fcntl(pp[0], F_SETFD, FD_CLOEXEC);
    E.hits_fd = pp[0];
    E.hits_shown = 1;
    hits_fill();
    sx_widget_show(E.hits, 1);
    sx_watch(E.app, E.hits_fd, hits_ready, NULL);
    status(_("Searching…"));
    sx_window_relayout(E.win);
}

static void hits_close(void)
{
    E.hits_shown = 0;
    sx_widget_show(E.hits, 0);
    sx_window_relayout(E.win);
}

static void on_hit(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
    if (i < 0 || i >= E.n_hits)
        return;
    int at = -1;
    if (E.hit_code[i])                  /* Find all's: an open file (closed meanwhile: nothing) */
        at = doc_with(E.hit_code[i]);
    for (int k = 0; k < E.n_doc && !E.hit_code[i]; k++)
        if (!strcmp(E.doc[k].path, E.hit_path[i]))
            at = k;
    if (at < 0 && !E.hit_code[i] && open_file(E.hit_path[i]))
        at = E.n_doc - 1;
    if (at < 0)
        return;
    show_doc(at);
    sx_code_goto(E.doc[at].code, E.hit_line[i]);
    if (E.hits_find)
        sx_code_find(E.doc[at].code, E.hits_find, NULL, 0, 0);     /* the text itself, selected */
    sx_window_focus(E.win, w);          /* the list keeps the keys: ↓ to the next hit */
}

/* the selection the bar began with, when Selection only is ticked and this is its file */
static SxCodeRange *bar_scope(void)
{
    return sx_check_get(E.c_sel) && E.scope_code && E.n_doc && E.scope_code == E.doc[E.cur].code ? &E.scope : NULL;
}

static int bar_all_files(void)
{
    return E.c_open->visible && sx_check_get(E.c_open) && !bar_scope();
}

/* the next one (back: the one before): in this file, or on through the open ones; 0: none anywhere */
static int find_next(SxFind *f, int back)
{
    if (!bar_all_files())
        return sx_code_find(E.doc[E.cur].code, f, bar_scope(), back, 1);
    if (sx_code_find(E.doc[E.cur].code, f, NULL, back, 0))
        return 1;
    for (int k = 1; k <= E.n_doc; k++) {    /* this one last again, from its start */
        int i = ((E.cur + (back ? -k : k)) % E.n_doc + E.n_doc) % E.n_doc;
        if (!sx_code_find_edge(E.doc[i].code, f, back))
            continue;
        if (i != E.cur) {
            SxWidget *had = E.win->focus;
            show_doc(i);
            if (had == E.bar_entry || had == E.rep_entry)
                sx_window_focus(E.win, had);        /* the bar keeps the keys */
        }
        return 1;
    }
    return 0;
}

static void bar_go(int back)
{
    if (!E.n_doc && E.bar != 5)
        return;
    const char *t = sx_entry_get(E.bar_entry);
    if (E.bar == 1 || E.bar == 4) {         /* Enter in the find field: the next one */
        SxFind *f = bar_find();
        if (f)
            status(find_next(f, back) ? "" : _("Not found."));
        sx_find_free(f);
    } else if (E.bar == 2) {
        sx_code_goto(E.doc[E.cur].code, atoi(t));
        bar_show(0);
    } else if (E.bar == 3) {
        save_as(t);
    } else if (E.bar == 5) {
        search_folder(t);
        if (*t && *E.root && !E.hits_find)  /* no regular expression: said, and still there to change */
            return;
        bar_show(0);
        if (E.hits_shown)
            sx_window_focus(E.win, E.hits);
    }
}

static void on_bar(SxWidget *w, void *d)
{
    (void) w; (void) d;
    bar_go(0);
}

static void on_replace(SxWidget *w, void *d)
{
    (void) w; (void) d;
    SxFind *f = E.n_doc ? bar_find() : NULL;
    if (!f)
        return;
    E.scope_ours = 1;
    int did = sx_code_replace(E.doc[E.cur].code, f, sx_entry_get(E.rep_entry));
    E.scope_ours = 0;
    int more = find_next(f, 0);
    if (!did)
        status(more ? _("Not found here: Replace again takes the next one.") : _("Not found."));
    sx_find_free(f);
}

static void replace_all_said(int n, int files)
{
    char m[160];
    if (!n)
        snprintf(m, sizeof m, "%s", _("Not found."));
    else if (files > 1)
        snprintf(m, sizeof m, _("%d replaced in %d files (Ctrl+Z takes them back, in each file)."), n, files);
    else
        snprintf(m, sizeof m, ngettext("%d replaced (Ctrl+Z takes them all back).", "%d replaced (Ctrl+Z takes them all back).",
                                       (unsigned long) n), n);
    status(m);
}

static void replace_all_files(int button, void *d)
{
    (void) d;
    SxFind *f = button == 1 ? bar_find() : NULL;
    int n = 0, files = 0;
    if (!f)
        return;
    for (int i = 0; i < E.n_doc; i++) {
        int k = sx_code_replace_all(E.doc[i].code, f, sx_entry_get(E.rep_entry), NULL);
        n += k, files += k > 0;
    }
    sx_find_free(f);
    replace_all_said(n, files);
}

static void on_replace_all(SxWidget *w, void *d)
{
    (void) w; (void) d;
    SxFind *f = E.n_doc ? bar_find() : NULL;
    if (!f)
        return;
    if (bar_all_files()) {                  /* files you don't see: asked first */
        int n = 0, files = 0;
        for (int i = 0; i < E.n_doc; i++) {
            int k = sx_code_hits(E.doc[i].code, f, NULL, NULL, NULL);
            n += k, files += k > 0;
        }
        if (files > 1) {
            const char *const B[] = { _("Cancel"), _("Replace") };
            char m[200];
            snprintf(m, sizeof m, _("%d places in %d open files. Nothing is saved yet, and Ctrl+Z works in each file."), n, files);
            sx_ask(E.app, E.win, _("Replace in all open files"), m, B, 2, replace_all_files, NULL);
        } else {
            replace_all_files(1, NULL);
        }
        sx_find_free(f);
        return;
    }
    E.scope_ours = 1;                       /* the selection's end moves along */
    int n = sx_code_replace_all(E.doc[E.cur].code, f, sx_entry_get(E.rep_entry), bar_scope());
    E.scope_ours = 0;
    if (n && E.scope_code == E.doc[E.cur].code && !bar_scope())
        scope_drop();
    sx_find_free(f);
    replace_all_said(n, 1);
}

/* Find all: every line with one, in the list the folder's search has too */
static int LIST_DOC;
static void list_line(int line, const char *text, void *d)
{
    (void) d;
    hit_add(*E.doc[LIST_DOC].path ? E.doc[LIST_DOC].path : doc_name(LIST_DOC), line, text, E.doc[LIST_DOC].code);
}

static void on_list(SxWidget *w, void *d)
{
    (void) w; (void) d;
    SxFind *f = E.n_doc ? bar_find() : NULL;
    if (!f)
        return;
    if (E.hits_fd >= 0) {                   /* the folder's search still going: this one now */
        sx_unwatch(E.app, E.hits_fd);
        close(E.hits_fd);
        E.hits_fd = -1;
    }
    hits_clear();
    E.hits_find = f;
    snprintf(E.hits_for, sizeof E.hits_for, "%s", sx_find_text(f));
    int n = 0, all = bar_all_files();
    for (LIST_DOC = all ? 0 : E.cur; LIST_DOC < (all ? E.n_doc : E.cur + 1); LIST_DOC++)
        n += sx_code_hits(E.doc[LIST_DOC].code, f, bar_scope(), list_line, NULL);
    hits_fill();
    E.hits_shown = n > 0;
    sx_widget_show(E.hits, n > 0);
    char m[200];
    if (!n)
        snprintf(m, sizeof m, "%s", _("Not found."));
    else
        snprintf(m, sizeof m, ngettext("%d found (click a line; Esc closes the list).", "%d found (click a line; Esc closes the list).",
                                       (unsigned long) n), n);
    status(m);
    sx_window_relayout(E.win);
}

static void on_way(SxWidget *w, void *d)     /* wildcards or regex: one of them at most */
{
    (void) d;
    if (sx_check_get(w))
        sx_check_set(w == E.c_wild ? E.c_regex : E.c_wild, 0);
    sx_window_focus(E.win, E.bar_entry);
}

static void on_where(SxWidget *w, void *d)   /* all open files or the selection */
{
    (void) d;
    if (sx_check_get(w))
        sx_check_set(w == E.c_open ? E.c_sel : E.c_open, 0);
    sx_window_focus(E.win, E.bar_entry);
}

/* ---- the folder on the left ---- */
static int SIDE_KEY;                    /* on_side comes from Enter or Space, not from a click (on_key) */

static void on_side(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w), by_key = SIDE_KEY;
    SIDE_KEY = 0;
    if (i < 0 || i >= E.n_tree)
        return;
    Entry *x = &E.tree[i];
    if (x->dir) {
        int k = dir_open(x->path);
        if (k >= 0) {
            memmove(&E.open_dirs[k], &E.open_dirs[k + 1], sizeof E.open_dirs[0] * (size_t) (E.n_open_dirs - k - 1));
            E.n_open_dirs--;
        } else if (E.n_open_dirs < MAX_OPENDIRS) {
            char p[sizeof E.open_dirs[0]];   /* x is in E too: through a copy */
            snprintf(p, sizeof p, "%s", x->path);
            memcpy(E.open_dirs[E.n_open_dirs++], p, sizeof p);
        }
        fill_tree();
        if (by_key)                     /* the keyboard stays on the folder */
            sx_list_set(w, i);
        return;
    }
    char p[PATH_MAX];
    snprintf(p, sizeof p, "%s", x->path);
    open_file(p);
}

/* ---- the tree's right click: new file, new folder, rename, trash … ---- */
static char T_PATH[PATH_MAX], T_DIR[PATH_MAX];    /* the row's path; the folder new things go into */
enum { TM_NEWFILE, TM_NEWDIR, TM_RENAME, TM_TRASH, TM_PATH, TM_MILLER, TM_TERMINAL };

static void tree_reread(const char *pick_path)
{
    fill_tree();
    for (int i = 0; i < E.n_tree; i++)
        if (pick_path && !strcmp(E.tree[i].path, pick_path))
            sx_list_set(E.side, i);
}

static void new_answer(int button, const char *text, void *data)
{
    int dir = (int) (intptr_t) data;
    if (button != 1 || !*text)
        return;
    if (strchr(text, '/')) {
        status(_("A name without / is needed."));
        return;
    }
    char p[PATH_MAX];
    if (!sx_fits(p, "%s/%s", T_DIR, text)) {
        status(_("That path is too long."));
        return;
    }
    if (access(p, F_OK) == 0) {
        status(_("That name is taken there."));
        return;
    }
    int fd = -1;
    if (dir ? mkdir(p, 0755) != 0 : (fd = open(p, O_WRONLY | O_CREAT | O_EXCL, 0644)) < 0) {
        char m[PATH_MAX + 80];
        snprintf(m, sizeof m, _("Couldn't make it: %s."), strerror(errno));
        status(m);
        return;
    }
    if (fd >= 0)
        close(fd);
    if (strcmp(T_DIR, E.root) && dir_open(T_DIR) < 0 && E.n_open_dirs < MAX_OPENDIRS)
        snprintf(E.open_dirs[E.n_open_dirs++], sizeof E.open_dirs[0], "%s", T_DIR);   /* its folder opens */
    tree_reread(p);
    if (!dir)
        open_file(p);                   /* a new file: open, to write in */
}

static void rename_answer(int button, const char *text, void *data)
{
    (void) data;
    if (button != 1 || !*text)
        return;
    if (strchr(text, '/')) {
        status(_("A name without / is needed."));
        return;
    }
    char to[PATH_MAX], dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", T_PATH);
    char *sl = strrchr(dir, '/');
    if (sl)
        *(sl == dir ? sl + 1 : sl) = 0;
    if (!sx_fits(to, "%s/%s", dir, text)) {
        status(_("That path is too long."));
        return;
    }
    if (access(to, F_OK) == 0) {
        status(_("That name is taken there."));
        return;
    }
    if (rename(T_PATH, to) != 0) {
        char m[PATH_MAX + 80];
        snprintf(m, sizeof m, _("Couldn't rename it: %s."), strerror(errno));
        status(m);
        return;
    }
    size_t ol = strlen(T_PATH);         /* open tabs inside it (or it) follow the new name */
    for (int i = 0; i < E.n_doc; i++)
        if (!strncmp(E.doc[i].path, T_PATH, ol) && (E.doc[i].path[ol] == '/' || !E.doc[i].path[ol])) {
            root_save_stop(&E.doc[i]);
            char np[PATH_MAX];
            snprintf(np, sizeof np, "%s%s", to, E.doc[i].path + ol);
            snprintf(E.doc[i].path, sizeof E.doc[i].path, "%s", np);
            if (!E.doc[i].hand_lang)
                sx_code_lang(E.doc[i].code, np);
        }
    fill_tabs();
    set_title();
    save_state();
    tree_reread(to);
}

static void trash_answer(int button, void *data)
{
    (void) data;
    if (button != 1)
        return;
    if (sx_trash(T_PATH) != 0) {
        char m[PATH_MAX + 80];
        snprintf(m, sizeof m, _("Couldn't move it to the trash: %s."), strerror(errno));
        status(m);
        return;
    }
    size_t ol = strlen(T_PATH);         /* its tabs close (the changed ones stay, to save elsewhere) */
    for (int i = E.n_doc - 1; i >= 0; i--)
        if (!strncmp(E.doc[i].path, T_PATH, ol) && (E.doc[i].path[ol] == '/' || !E.doc[i].path[ol]) &&
            !sx_code_modified(E.doc[i].code))
            close_doc(i);
    status(_("In the trash (millerSX's ★ → Trash puts it back)."));
    fill_tree();
}

static void tree_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    const char *b = strrchr(T_PATH, '/');
    switch ((int) (intptr_t) d) {
    case TM_NEWFILE:
    case TM_NEWDIR: {
        int dir = (int) (intptr_t) d == TM_NEWDIR;
        const char *const B[] = { _("Cancel"), _("Make") };
        sx_ask_text(E.app, E.win, dir ? _("New folder") : _("New file"), dir ? _("The new folder's name:") : _("The new file's name:"),
                    dir ? _("New folder") : "new.txt", dir ? -1 : 3, B, 2, new_answer, (void *) (intptr_t) dir);
        break;
    }
    case TM_RENAME: {
        const char *const B[] = { _("Cancel"), _("Rename") };
        const char *name = b ? b + 1 : T_PATH, *dot = strrchr(name, '.');
        sx_ask_text(E.app, E.win, _("Rename"), _("New name:"), name, dot && dot != name ? (int) (dot - name) : -1, B, 2,
                    rename_answer, NULL);
        break;
    }
    case TM_TRASH: {
        char q[PATH_MAX + 80];
        snprintf(q, sizeof q, _("Move \u201c%s\u201d to the trash?"), b ? b + 1 : T_PATH);
        const char *const B[] = { _("Cancel"), _("Move to trash") };
        sx_ask(E.app, E.win, _("Trash"), q, B, 2, trash_answer, NULL);
        break;
    }
    case TM_PATH:
        sx_clip_set(E.app, T_PATH, 0);
        status(_("Path copied."));
        break;
    case TM_MILLER: {
        char *argv[] = { "millersx", T_PATH, NULL };
        sx_spawn(argv, NULL);
        break;
    }
    case TM_TERMINAL:
        sx_spawn_terminal(NULL, T_DIR);
        break;
    }
}

static void on_tree_menu(SxWidget *w, int row, void *d)
{
    (void) w; (void) d;
    if (!E.chosen)
        return;
    int dir = row >= 0 && row < E.n_tree && E.tree[row].dir;
    snprintf(T_PATH, sizeof T_PATH, "%s", row >= 0 && row < E.n_tree ? E.tree[row].path : E.root);
    snprintf(T_DIR, sizeof T_DIR, "%s", row < 0 || dir ? T_PATH : E.root);
    if (row >= 0 && !dir) {             /* a file: new things go beside it */
        snprintf(T_DIR, sizeof T_DIR, "%s", T_PATH);
        *strrchr(T_DIR, '/') = 0;
    }
    SxMenu *m = sx_menu_new(E.app);
#define TMI(label, code) sx_menu_add(m, label, tree_do, (void *) (intptr_t) (code))
    TMI(_("New file…"), TM_NEWFILE);
    TMI(_("New folder…"), TM_NEWDIR);
    if (row >= 0) {
        sx_menu_add_separator(m);
        TMI(_("Rename…"), TM_RENAME);
        TMI(_("Move to trash"), TM_TRASH);
        sx_menu_add_separator(m);
        TMI(_("Copy path"), TM_PATH);
    }
    sx_menu_add_separator(m);
    TMI(_("Show in millerSX"), TM_MILLER);
    TMI(_("Open terminal here"), TM_TERMINAL);
#undef TMI
    sx_menu_on_done(m, menu_free, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* ---- keys for the whole window ---- */
static void on_replace(SxWidget *w, void *d);

static void on_bar_x(SxWidget *w, void *d)      /* the bar's ×: gone, as with Escape */
{
    (void) w; (void) d;
    bar_show(0);
}

/* Replace… in the find bar: the same bar with "Replace with" (as Ctrl+H), what you looked for kept */
static void on_to_rep(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char *was = strdup(sx_entry_get(E.bar_entry));
    bar_show(4);
    sx_entry_set(E.bar_entry, was ? was : "");
    free(was);
    sx_window_focus(E.win, E.rep_entry);
}

static void on_close(SxWindow *w, void *d);

static void change_step(int down);
static void change_take(int to);

static void command(const char *what);

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w; (void) d;
    int ctrl = state & ControlMask, shift = state & ShiftMask;
    SIDE_KEY = E.win->focus == E.side && (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space);
    if (E.bar && (ks == XK_Escape)) {
        bar_show(0);
        return 1;
    }
    if (!E.bar && E.hits_shown && ks == XK_Escape) {   /* the hits' list goes */
        hits_close();
        return 1;
    }
    /* Enter is the bar's (the next hit, go, save as) only while you're in its field; back in the
     * text it's a new line, the bar stays open but quiet */
    if (E.bar && (ks == XK_Return || ks == XK_KP_Enter) &&
        (E.win->focus == E.bar_entry || (E.bar == 4 && E.win->focus == E.rep_entry))) {
        if (E.bar == 4 && E.win->focus == E.rep_entry)
            on_replace(NULL, NULL);         /* Enter in "Replace with": replace this one */
        else
            bar_go(shift);
        return 1;
    }
    if (E.bar == 6 && (ks == XK_Return || ks == XK_KP_Enter)) {
        if (E.win->focus == E.ins) {
            on_cols_do(NULL, (void *) (intptr_t) 3);
            return 1;
        }
        for (int i = 0; i < 4; i++)
            if (E.win->focus == E.col[i])
                return 1;
    }
    int cmd = key_command(ks, state);
    if (cmd >= 0 && (!EDIT_KEYS[cmd].text || (E.n_doc && E.win->focus == E.doc[E.cur].code))) {
        command(EDIT_KEYS[cmd].k.id + 4);
        return 1;
    }
    if (E.cmp[0] && !ctrl && !shift) {      /* while compared: from change to change, taken over */
        if (ks == XK_F7 || ks == XK_F8) {
            change_step(ks == XK_F8);
            return 1;
        }
        if ((state & Mod1Mask) && (ks == XK_Left || ks == XK_Right)) {
            change_take(ks == XK_Right);
            return 1;
        }
    }
    if (!ctrl)
        return 0;
    switch (ks) {
    case XK_plus:
    case XK_equal:
    case XK_KP_Add:
    case XK_minus:
    case XK_KP_Subtract:
    case XK_0:
    case XK_KP_0:                       /* zoom: every open file alike, kept for next time */
        E.zoom = ks == XK_0 || ks == XK_KP_0 ? 0 : E.zoom + (ks == XK_minus || ks == XK_KP_Subtract ? -1 : 1);
        if (E.zoom < -5)
            E.zoom = -5;
        if (E.zoom > 24)
            E.zoom = 24;
        for (int i = 0; i < E.n_doc; i++)
            sx_code_zoom(E.doc[i].code, E.zoom);
        save_state();
        sx_window_relayout(E.win);
        return 1;
    case XK_Tab:
    case XK_ISO_Left_Tab:
        if (E.n_doc > 1)
            show_doc((E.cur + (shift || ks == XK_ISO_Left_Tab ? E.n_doc - 1 : 1)) % E.n_doc);
        return 1;
    }
    return 0;
}

static void quit_continue(void)
{
    for (int i = 0; i < E.n_doc; i++)
        if (doc_dirty(i)) {
            int r = save_doc_opts(i, 2, NULL);
            if (r != 1)
                return;
        }
    save_state();
    sx_window_close(E.win);
}

static void quit_answer(int button, void *data)
{
    (void) data;
    E.closing_armed = 0;
    if (button == 2) {                      /* Save all: those that can be (a new one asks where; root save resumes) */
        quit_continue();
        return;
    }
    if (button == 0)
        return;
    save_state();
    sx_window_close(E.win);
}

static void on_close(SxWindow *w, void *d)
{
    (void) d;
    int unsaved = 0;
    for (int i = 0; i < E.n_doc; i++)
        unsaved += doc_dirty(i);
    if (unsaved) {
        if (E.closing_armed)
            return;
        E.closing_armed = 1;
        char text[200];
        snprintf(text, sizeof text, ngettext("A file has changes that aren't saved (● on its tab).",
                                             "%d files have changes that aren't saved (● on their tabs).",
                                             (unsigned long) unsaved), unsaved);
        const char *const B[] = { _("Cancel"), _("Close without saving"), _("Save all") };
        sx_ask(E.app, E.win, _("Not saved"), text, B, 3, quit_answer, NULL);
        return;
    }
    save_state();
    sx_window_close(w);
}

/* ---- the window ---- */
/* ---- Compare: the two side by side, line by line (the longest run of lines both have in common;
 * what's not in it differs), marked in the editors: the current file's (yours, where you are) as
 * new, the other's as old (the one it's compared against) ---- */
typedef struct {
    const char *s;
    int len;
    unsigned h;
    size_t at;                          /* its first byte in the text */
} CmpLine;

#define CMP_MAX_CELLS (16u << 20)       /* lines × lines worked out (a byte each); more: all of it marked */

static int cmp_lines(const char *t, CmpLine **out)
{
    int n = 1;
    for (const char *p = t; *p; p++)
        n += *p == '\n';
    CmpLine *v = calloc((size_t) n, sizeof *v);
    if (!v)
        return -1;
    const char *p = t;
    for (int i = 0; i < n; i++) {
        const char *e = strchr(p, '\n');
        int len = e ? (int) (e - p) : (int) strlen(p);
        unsigned h = 2166136261u;
        for (int k = 0; k < len; k++)
            h = (h ^ (unsigned char) p[k]) * 16777619u;
        v[i] = (CmpLine) { p, len, h, (size_t) (p - t) };
        p = e ? e + 1 : p + len;
    }
    *out = v;
    return n;
}

static int cmp_same(const CmpLine *a, const CmpLine *b)
{
    return a->h == b->h && a->len == b->len && !memcmp(a->s, b->s, (size_t) a->len);
}

/* the marks off both (as long as they're still open), and they scroll each on its own again */
static void compare_off(void)
{
    for (int s2 = 0; s2 < 2; s2++)
        for (int k = 0; k < E.n_doc && E.cmp[s2]; k++)
            if (E.doc[k].code == E.cmp[s2]) {
                sx_code_marks(E.cmp[s2], NULL, 0);
                sx_code_folding(E.cmp[s2], 1);
                sx_code_on_scroll(E.cmp[s2], NULL, NULL);
            }
    E.cmp[0] = E.cmp[1] = NULL;
    free(E.pair[0]);
    free(E.pair[1]);
    E.pair[0] = E.pair[1] = NULL;
    E.n_pair = 0;
    free(E.change);
    E.change = NULL;
    E.n_change = 0;
    E.change_at = -1;
    if (E.cmp_timer)
        sx_after_cancel(E.app, E.cmp_timer);
    E.cmp_timer = 0;
}

/* scrolled together while compared: line t (from 0) on side s is which line on the other? The lines
 * both have stay level; where one side has lines the other hasn't, the other waits */
static int cmp_other_line(int s, int t)
{
    const int *x = E.pair[s], *y = E.pair[!s];
    int n = E.n_pair;
    if (!n)
        return t;
    int lo = 0, hi = n - 1, k = -1;         /* the last pair at or above t */
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (x[mid] <= t)
            k = mid, lo = mid + 1;
        else
            hi = mid - 1;
    }
    if (k < 0)                              /* above the first line in common */
        return y[0] - (x[0] - t) < 0 ? 0 : y[0] - (x[0] - t);
    int d = t - x[k];
    if (k + 1 < n && d > y[k + 1] - y[k] - 1)
        d = y[k + 1] - y[k] - 1;
    return y[k] + d;
}

static void cmp_scrolled(SxWidget *w, void *data)
{
    int s = (int) (intptr_t) data;
    if (!E.cmp[0] || !E.cmp[1] || w != E.cmp[s])
        return;
    sx_code_set_top(E.cmp[!s], cmp_other_line(s, sx_code_top(w) - 1) + 1);
}

/* many lines from i on marked (of n): from the end of the line before (an empty line is markable that
 * way) to the start of the next */
static SxCodeMark cmp_mark(const CmpLine *v, int n, int i, int many, int kind)
{
    SxCodeMark m;
    int e = i + many - 1;
    m.from = i > 0 ? v[i].at - 1 : v[i].at;
    m.to = v[e].at + (size_t) v[e].len + (e < n - 1 ? 1 : 0);
    m.kind = kind;
    return m;
}

/* the two in the halves compared (again): the marks, the lines in common, the changes; 0: no memory */
static int compare_now(void)
{
    int done = 0;
    char *ta = sx_code_get(E.doc[E.left].code), *tb = sx_code_get(E.doc[E.right].code);
    CmpLine *a = NULL, *b = NULL;
    int na = cmp_lines(ta, &a), nb = cmp_lines(tb, &b);
    char *da = na > 0 ? calloc((size_t) na, 1) : NULL, *db = nb > 0 ? calloc((size_t) nb, 1) : NULL;
    if (!da || !db)
        goto done;
    int p = 0, q = 0;                   /* the same at the start and at the end: not worked out */
    while (p < na && p < nb && cmp_same(&a[p], &b[p]))
        p++;
    while (q < na - p && q < nb - p && cmp_same(&a[na - 1 - q], &b[nb - 1 - q]))
        q++;
    int n = na - p - q, m = nb - p - q, rough = 0;
    unsigned char *dir = n && m && (size_t) n * (size_t) m <= CMP_MAX_CELLS ? malloc((size_t) n * (size_t) m) : NULL;
    int *row = dir ? calloc((size_t) (m + 1) * 2, sizeof *row) : NULL;
    if (n && m && (!dir || !row)) {     /* too many lines between to work out: all of them differ */
        memset(da + p, 1, (size_t) n);
        memset(db + p, 1, (size_t) m);
        rough = 1;
    } else if (n && m) {
        int *now = row, *below = row + m + 1;   /* the row worked out last is the one under this */
        for (int i = n - 1; i >= 0; i--) {
            now[m] = 0;
            for (int j = m - 1; j >= 0; j--) {
                unsigned char d;
                int v;
                if (cmp_same(&a[p + i], &b[p + j]))
                    d = 0, v = below[j + 1] + 1;
                else if (below[j] >= now[j + 1])
                    d = 1, v = below[j];        /* the left's line differs */
                else
                    d = 2, v = now[j + 1];      /* the right's line differs */
                dir[(size_t) i * (size_t) m + (size_t) j] = d;
                now[j] = v;
            }
            int *t = now;
            now = below, below = t;
        }
        int i = 0, j = 0;
        while (i < n && j < m) {
            unsigned char d = dir[(size_t) i * (size_t) m + (size_t) j];
            if (d == 0)
                i++, j++;
            else if (d == 1)
                da[p + i++] = 1;
            else
                db[p + j++] = 1;
        }
        while (i < n)
            da[p + i++] = 1;
        while (j < m)
            db[p + j++] = 1;
    } else {                            /* only lines added on one side */
        memset(da + p, 1, (size_t) n);
        memset(db + p, 1, (size_t) m);
    }
    free(dir);
    free(row);
    /* the changes: lines only one side has, between lines both have; each a mark on its side */
    struct Change *ch = calloc((size_t) (na + nb) + 1, sizeof *ch);
    SxCodeMark *ma = calloc((size_t) na + 1, sizeof *ma), *mb = calloc((size_t) nb + 1, sizeof *mb);
    int *pa = malloc(sizeof(int) * (size_t) ((na < nb ? na : nb) + 1)), *pb = malloc(sizeof(int) * (size_t) ((na < nb ? na : nb) + 1));
    if (!ch || !ma || !mb || !pa || !pb) {
        free(ch), free(ma), free(mb), free(pa), free(pb);
        goto done;
    }
    int nc = 0, ka = 0, kb = 0, np = 0;
    for (int i = 0, j = 0; i < na || j < nb;) {
        struct Change c = { { i, j }, { 0, 0 } };
        while (i < na && da[i])
            i++, c.n[0]++;
        while (j < nb && db[j])
            j++, c.n[1]++;
        if (c.n[0] || c.n[1]) {
            if (c.n[0])
                ma[ka++] = cmp_mark(a, na, c.at[0], c.n[0], E.cmp_new != 1 ? SX_MARK_LINE : SX_MARK_OLD);
            if (c.n[1])
                mb[kb++] = cmp_mark(b, nb, c.at[1], c.n[1], E.cmp_new != 0 ? SX_MARK_LINE : SX_MARK_OLD);
            ch[nc++] = c;
        } else if (i < na && j < nb) {
            pa[np] = i++, pb[np++] = j++;
        } else {
            break;
        }
    }
    sx_code_marks(E.doc[E.left].code, ma, ka);
    sx_code_marks(E.doc[E.right].code, mb, kb);
    free(ma);
    free(mb);
    free(E.change);
    free(E.pair[0]);
    free(E.pair[1]);
    E.change = ch, E.n_change = nc, E.change_at = -1;
    E.pair[0] = pa, E.pair[1] = pb, E.n_pair = np;  /* in order: scrolled together by them */
    E.cmp_rough = rough;
    E.cmp[0] = E.doc[E.left].code, E.cmp[1] = E.doc[E.right].code;
    sx_code_on_scroll(E.cmp[0], cmp_scrolled, (void *) (intptr_t) 0);
    sx_code_on_scroll(E.cmp[1], cmp_scrolled, (void *) (intptr_t) 1);
    for (int i = 0; i < 4; i++)
        sx_widget_disable(E.b_cmp[i], !nc || (i > 1 && rough));
    done = 1;
done:
    free(a);
    free(b);
    free(da);
    free(db);
    free(ta);
    free(tb);
    return done;
}

static int cmp_side(void)                   /* the half you're in: 0 left, 1 right */
{
    return E.cur == E.right && E.left != E.right;
}

static void compare_start(int new_side)     /* new_side: whose lines are marked as new (2: both) */
{
    if (!E.split || E.left >= E.n_doc || E.right >= E.n_doc || E.left == E.right)
        return;
    E.cmp_new = new_side;
    if (!compare_now()) {
        status(_("Couldn't compare: not enough memory."));
        return;
    }
    sx_code_folding(E.cmp[0], 0);           /* every line is needed, to go level */
    sx_code_folding(E.cmp[1], 0);
    int s = cmp_side();                     /* yours stays; the other comes level with it */
    cmp_scrolled(E.cmp[s], (void *) (intptr_t) s);
    char msg[200];
    if (!E.n_change)
        status(_("The two are the same."));
    else if (E.cmp_rough)
        status(_("Too much differs to go line by line: everything between the same start and end is marked."));
    else {
        snprintf(msg, sizeof msg, ngettext("%d change against %s (Compare again: the marks go).",
                                           "%d changes against %s (Compare again: the marks go).",
                                           (unsigned long) E.n_change), E.n_change, doc_name(s ? E.left : E.right));
        status(msg);
    }
    sx_window_relayout(E.win);              /* ↑ ↓ ← → beside Compare */
}

static void on_compare(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (E.cmp[0]) {                         /* pressed again: the marks go */
        compare_off();
        status_at(E.cur, "");
        sx_window_relayout(E.win);
        return;
    }
    compare_start(cmp_side());
}

/* typed in one of the two: what differs is worked out anew once you pause */
static void compare_again(SxApp *a, void *data)
{
    (void) a; (void) data;
    E.cmp_timer = 0;
    if (E.cmp[0])
        compare_now();
}

static void compare_soon(void)
{
    if (E.cmp_timer)
        sx_after_cancel(E.app, E.cmp_timer);
    E.cmp_timer = sx_after(E.app, 400, compare_again, NULL);
}

/* the change the cursor is at, in your half; -1 none. Lines only the other side has: the line they
 * would come before */
static int change_here(void)
{
    int s = cmp_side(), line, col, last = sx_code_lines(E.cmp[s]) - 1;
    sx_code_cursor(E.cmp[s], &line, &col);
    line--;
    for (int i = 0; i < E.n_change; i++) {
        const struct Change *c = &E.change[i];
        int from = c->at[s] < last ? c->at[s] : last;
        if (line >= from && line < (c->n[s] ? c->at[s] + c->n[s] : from + 1))
            return i;
    }
    return -1;
}

static void change_light(int k)             /* it's the one ← and → are about */
{
    for (int s = 0; s < 2; s++) {
        int mark = -1;
        for (int i = 0; i <= k && k < E.n_change; i++)
            mark += E.change[i].n[s] > 0;
        sx_code_mark_current(E.cmp[s], k >= 0 && k < E.n_change && E.change[k].n[s] ? mark : -1);
    }
    E.change_at = k;
}

static void change_show(int k)              /* there, on both sides */
{
    int s = cmp_side();
    for (int i = 0; i < 2; i++)
        sx_code_goto(E.cmp[i], E.change[k].at[i] + 1);
    cmp_scrolled(E.cmp[s], (void *) (intptr_t) s);
    change_light(k);
    char msg[200];
    snprintf(msg, sizeof msg, _("Change %d of %d   ·   ← takes the right side's, → the left side's"), k + 1, E.n_change);
    status(msg);
}

static void change_step(int down)
{
    if (!E.cmp[0])
        return;
    if (E.cmp_timer)                        /* typed just now: as it is now */
        compare_now();
    int s = cmp_side(), here = change_here(), k = -1, line, col;
    sx_code_cursor(E.cmp[s], &line, &col);
    if (here >= 0 && here != E.change_at)
        k = here;                           /* at one already, only not lit */
    else if (here >= 0)
        k = down ? here + 1 : here - 1;
    else if (down)
        for (k = 0; k < E.n_change && E.change[k].at[s] < line - 1;)
            k++;
    else
        for (k = E.n_change - 1; k >= 0 && E.change[k].at[s] > line - 1;)
            k--;
    if (!E.n_change)
        status(_("The two are the same."));
    else if (k < 0 || k >= E.n_change)
        status(down ? _("No more changes below.") : _("No more changes above."));
    else
        change_show(k);
    sx_window_focus(E.win, E.doc[E.cur].code);
}

/* the change you're at: side `to` gets the other's lines for it (one undo step), then the next one */
static void change_take(int to)
{
    if (!E.cmp[0] || E.cmp_rough)
        return;
    if (E.cmp_timer)
        compare_now();
    int k = change_here(), from = !to, s = cmp_side();
    if (k < 0 || (k != E.change_at && !E.change[k].n[s])) {     /* not at one you can see: there first */
        if (k >= 0)
            change_show(k);
        else
            change_step(1);
        return;
    }
    struct Change c = E.change[k];
    char *tt = sx_code_get(E.cmp[to]), *tf = sx_code_get(E.cmp[from]);
    CmpLine *lt = NULL, *lf = NULL;
    int nt = cmp_lines(tt, &lt), nf = cmp_lines(tf, &lf);
    size_t a, b, len = 0;
    char *put = NULL;
    if (nt > 0 && nf > 0 && c.at[to] + c.n[to] <= nt && c.at[from] + c.n[from] <= nf) {
        const char *src = tf;
        if (c.n[from]) {
            const CmpLine *l = &lf[c.at[from] + c.n[from] - 1];
            src = tf + lf[c.at[from]].at;
            len = l->at + (size_t) l->len - lf[c.at[from]].at;
        }
        put = malloc(len + 2);
        if (put) {
            size_t n = 0;
            if (c.n[to]) {                  /* its lines for mine; none: mine go, with a line's end */
                a = lt[c.at[to]].at;
                b = lt[c.at[to] + c.n[to] - 1].at + (size_t) lt[c.at[to] + c.n[to] - 1].len;
                if (!c.n[from] && c.at[to] + c.n[to] < nt)
                    b++;
                else if (!c.n[from] && a)
                    a--;
            } else if (c.at[to] < nt) {     /* before that line */
                a = b = lt[c.at[to]].at;
            } else {                        /* after the last one */
                a = b = strlen(tt);
                put[n++] = '\n';
            }
            memcpy(put + n, src, len);
            n += len;
            if (!c.n[to] && c.at[to] < nt)
                put[n++] = '\n';
            put[n] = 0;
            sx_code_replace_bytes(E.cmp[to], a, b, put);
        }
    }
    free(put), free(tt), free(tf), free(lt), free(lf);
    if (E.cmp_timer) {
        sx_after_cancel(E.app, E.cmp_timer);
        E.cmp_timer = 0;
    }
    int doc = to ? E.right : E.left;
    if (doc != E.cur)                       /* the one that changed is yours now: Ctrl+S saves it */
        sx_window_focus(E.win, E.doc[doc].code);
    compare_now();
    if (k < E.n_change)
        change_show(k);
    else if (E.n_change)
        status(_("That was the last one. Ctrl+S saves."));
    else
        status(_("The two are the same now. Ctrl+S saves."));
    sx_window_focus(E.win, E.doc[E.cur].code);
}

static void on_change_button(SxWidget *w, void *data)
{
    (void) w;
    int what = (int) (intptr_t) data;
    if (what < 2)
        change_step(what);
    else
        change_take(what - 2);
}

/* Text → Swap the two sides: the columns the other way round (what was new is old) */
static void swap_sides(void)
{
    int cmp = E.cmp[0] != NULL, new_side = E.cmp_new == 2 ? 2 : !E.cmp_new, l = E.left;
    if (!E.split)
        return;
    compare_off();
    for (int k = 0; k < E.n_doc; k++)
        E.doc[k].pane = !E.doc[k].pane;
    E.left = E.right;
    E.right = l;
    show_doc(E.cur);
    if (cmp)
        compare_start(new_side);
}

/* Text → Differences as a .diff: diff -u of the two as they are in the editors, left to right, in a window
 * of its own; Ctrl+S there saves it */
typedef struct {
    char tmp[2][PATH_MAX], name[PATH_MAX];
} Patch;

static void patch_done(SxApp *app, int code, const char *out, void *data)
{
    (void) app;
    Patch *p = data;
    unlink(p->tmp[0]);
    unlink(p->tmp[1]);
    if (code == 1 && *out) {
        char t[] = "/tmp/slynxedit-moving-XXXXXX";
        int fd = mkostemp(t, O_CLOEXEC);
        size_t n = strlen(out);
        if (fd >= 0 && write(fd, out, n) == (ssize_t) n) {
            char *argv[] = { "slynxedit", "--new-window", "--text", t, "0", "0", p->name, NULL };
            sx_spawn(argv, NULL);
        } else {
            status(_("Couldn't write the differences."));
        }
        if (fd >= 0)
            close(fd);
    } else {
        status(code ? _("Couldn't compare: diff isn't installed.") : _("The two are the same."));
    }
    free(p);
}

static void patch_make(void)
{
    if (!E.split || E.left == E.right)
        return;
    Patch *p = calloc(1, sizeof *p);
    int ok = p != NULL;
    for (int s = 0; s < 2 && ok; s++) {
        char *t = sx_code_get(E.doc[s ? E.right : E.left].code);
        snprintf(p->tmp[s], sizeof p->tmp[s], "/tmp/slynxedit-moving-XXXXXX");
        int fd = mkostemp(p->tmp[s], O_CLOEXEC);
        size_t n = strlen(t);
        ok = fd >= 0 && write(fd, t, n) == (ssize_t) n && (!n || t[n - 1] == '\n' || write(fd, "\n", 1) == 1);
        if (fd >= 0)
            close(fd);
        free(t);
    }
    const char *l = E.doc[E.left].path, *r = E.doc[E.right].path;
    for (int i = 0; ok && i < 100; i++) {       /* a name nobody has yet */
        char no[16] = "";
        if (i)
            snprintf(no, sizeof no, ".%d", i);
        if (!*l || !sx_fits(p->name, "%s%s.diff", l, no) || access(p->name, F_OK) != 0)
            break;
    }
    char *argv[] = { "diff", "-u", "--label", *l ? (char *) l : "a", "--label", *r ? (char *) r : "b", "--",
                     ok ? p->tmp[0] : "", ok ? p->tmp[1] : "", NULL };
    if (!ok || sx_run_async(E.app, argv, NULL, NULL, SX_RUN_QUIET, patch_done, p) < 0) {
        status(_("Couldn't write the differences."));
        if (p) {
            unlink(p->tmp[0]);
            unlink(p->tmp[1]);
        }
        free(p);
    }
}

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 6), ch = sx_control_height(a), sw, sh;
    /* the left side: as wide as you dragged it (never so wide the files get less than 300 px);
     * shut, its parts lie out of sight and only the grip is left, at the window's edge */
    int side = sx_pt(a, E.side_w * SX_STORED), most = w->w - sx_pt(a, 225), gw = sx_pt(a, 6);
    if (side > most)
        side = most > sx_pt(a, SIDE_MIN) ? most : sx_pt(a, SIDE_MIN);
    int lx = E.side_shut ? -side - sx_pt(a, 1500) : 0;
    int edge = E.side_shut ? 0 : side;
    int mw, mh, top;                    /* the menu bar on top, across: everything else under it */
    sx_widget_size(E.menubar, &mw, &mh);
    sx_widget_place(E.menubar, pad / 2, 0, mw, mh);
    top = E.top = mh + 1;
    sx_widget_place(E.grip, edge, top, gw, w->h - top);
    E.side_x = edge + gw;
    int x = E.side_x + 1, right = w->w;
    int ow, oh, lw, lh;
    sx_widget_size(E.b_open, &ow, &oh);
    sx_widget_place(E.b_open, lx + side - pad - ow, top + pad, ow, ch);
    sx_widget_size(E.folder, &lw, &lh);
    sx_widget_place(E.folder, lx + pad, top + pad + (ch - lh) / 2, side - 3 * pad - ow, lh);
    sx_widget_place(E.side, lx, top + ch + 2 * pad, side, w->h - top - ch - 2 * pad);
    int y = top;
    /* Reload at the right end of the tabs' line (Save, Side by side: in the menus) */
    int bx = right - pad, bw;
    if (E.n_doc) {
        sx_widget_size(E.b_reload, &bw, &sh);
        bx -= bw;
        sx_widget_place(E.b_reload, bx, top + pad / 2, bw, ch);
        bx -= pad / 2;
    }
    int both = E.split && E.n_doc >= 2 && E.left < E.n_doc && E.right < E.n_doc;
    if (E.cmp[0] && !(both && E.doc[E.left].code == E.cmp[0] && E.doc[E.right].code == E.cmp[1]))
        compare_off();                  /* one column again, or other files in the halves */
    if (both != E.b_compare->visible)
        sx_widget_show(E.b_compare, both);   /* Compare: only while two are side by side */
    for (int i = 3; i >= 0; i--) {      /* ↑ ↓ ← → while compared */
        if ((both && E.cmp[0] != NULL) != E.b_cmp[i]->visible)
            sx_widget_show(E.b_cmp[i], both && E.cmp[0]);
        if (both && E.cmp[0]) {
            sx_widget_size(E.b_cmp[i], &bw, &sh);
            bx -= bw;
            sx_widget_place(E.b_cmp[i], bx, top + pad / 2, bw, ch);
            bx -= i == 2 ? pad : pad / 4;
        }
    }
    if (both) {
        sx_widget_size(E.b_compare, &bw, &sh);
        bx -= bw;
        sx_widget_place(E.b_compare, bx, top + pad / 2, bw, ch);
        bx -= pad / 2;
    }
    if (E.tabs) {                       /* side by side: each column's tabs above it */
        sx_widget_size(E.tabs, &sw, &sh);
        int mid = x + (right - x) / 2;
        if (E.split && E.tabs2) {
            sx_widget_place(E.tabs, x + pad, top + pad / 2, mid - x - 2 * pad, sh);
            sx_widget_place(E.tabs2, mid + pad, top + pad / 2, bx - mid - 2 * pad, sh);
        } else {
            sx_widget_place(E.tabs, x + pad, top + pad / 2, bx - x - 2 * pad, sh);
        }
        y = top + (sh > ch ? sh : ch) + pad;
    }
    sx_widget_size(E.status, &sw, &sh);
    int bottom = w->h - sh - pad;
    int halves = E.split && E.n_doc >= 2 && E.left < E.n_doc && E.right < E.n_doc && E.left != E.right;
    if (halves != E.status2->visible)
        sx_widget_show(E.status2, halves);
    if (halves) {                       /* side by side: each file's line under it */
        int half = (right - x) / 2;
        sx_widget_place(E.status, x + pad, bottom + pad / 2, half - 2 * pad, sh);
        sx_widget_place(E.status2, x + half + 1 + pad, bottom + pad / 2, right - x - half - 1 - 2 * pad, sh);
    } else {
        sx_widget_place(E.status, x + pad, bottom + pad / 2, right - x - 2 * pad, sh);
    }
    if (E.bar == 6) {                       /* Columns 11 to 15, lines 1 to 50; what to do with them below */
        SxWidget *const first[] = { E.col_text[0], E.col[0], E.col_text[1], E.col[1], E.col_text[2], E.col[2], E.col_text[3], E.col[3], E.col_all },
                 *const second[] = { E.b_col[0], E.b_col[1], E.b_col[2], E.b_col[4], E.b_col[5], E.col_text[4], E.ins, E.b_col[3] };
        int end = right - 2 * pad - ch, step = ch + pad / 2, wide[17], high[17], xs[17], ys[17], cx = x + pad, cy = 0;
        for (int i = 0; i < 17; i++) {      /* as many rows as they need */
            SxWidget *it = i < 9 ? first[i] : second[i - 9];
            sx_widget_size(it, &wide[i], &high[i]);
            int before = i == 4 || i == 8 || i == 14 ? 2 * pad : 0, with = i == 0 || i == 2 || i == 4 || i == 6 || i == 14;
            int need = wide[i];
            if (with) {                     /* a word stays with its field */
                int w2, h2;
                sx_widget_size(i < 9 ? first[i + 1] : second[i - 8], &w2, &h2);
                need += pad + w2;
            }
            if (i == 9 || (cx > x + pad && cx + before + need > end))
                cx = x + pad, cy += step, before = 0;
            xs[i] = cx + before, ys[i] = cy;
            cx += before + wide[i] + pad;
        }
        bottom -= cy + step - pad / 2 + pad;
        sx_widget_place(E.b_bar_x, right - pad - ch, bottom, ch, ch);
        for (int i = 0; i < 17; i++) {
            SxWidget *it = i < 9 ? first[i] : second[i - 9];
            int text = it == E.col_all || it == E.col_text[0] || it == E.col_text[1] || it == E.col_text[2] || it == E.col_text[3] || it == E.col_text[4];
            sx_widget_place(it, xs[i], bottom + ys[i] + (text ? (ch - high[i]) / 2 : 0), wide[i], text ? high[i] : ch);
        }
        bottom -= pad / 2;
    } else if (E.bar) {                     /* its widgets from left to right, in as many rows as they need; the × right */
        int lw, lh2, rw = 0, rh = 0, two = E.bar == 4, left = x + pad, end = right - 2 * pad - ch;
        sx_widget_size(E.bar_label, &lw, &lh2);
        if (two) {                          /* the two fields below each other */
            sx_widget_size(E.rep_label, &rw, &rh);
            if (rw > lw)
                lw = rw;
        }
        int fx = left + lw + pad, ew = E.bar == 3 ? sx_pt(a, 480) : sx_pt(a, 225);
        if (fx + ew > end - pad)            /* save as: never past the window (nor the ×) */
            ew = end - pad - fx;
        SxWidget *const buttons[] = { E.b_list, E.b_to_rep }, *const ways[] = { E.c_wild, E.c_regex, E.c_open, E.c_sel };
        int bw = 0, ww = 0, w1, h1, step = ch + pad / 2;
        for (int i = 0; i < 2; i++)
            if (buttons[i]->visible)
                sx_widget_size(buttons[i], &w1, &h1), bw += w1 + pad / 2;
        for (int i = 0; i < 4; i++)
            if (ways[i]->visible)
                sx_widget_size(ways[i], &w1, &h1), ww += w1 + 2 * pad;
        int beside = ww && fx + ew + pad + bw + 2 * pad + ww <= end;    /* the boxes: behind the buttons, else a row of their own */
        int rows = 1 + two + (ww && !beside);
        bottom -= rows * step - pad / 2 + pad;
        int y0 = bottom, bx = fx + ew + pad;
        sx_widget_place(E.b_bar_x, right - pad - ch, y0, ch, ch);
        sx_widget_size(E.bar_label, &w1, &lh2);
        sx_widget_place(E.bar_label, left, y0 + (ch - lh2) / 2, w1, lh2);
        sx_widget_place(E.bar_entry, fx, y0, ew, ch);
        for (int i = 0; i < 2; i++)
            if (buttons[i]->visible) {
                sx_widget_size(buttons[i], &w1, &h1);
                sx_widget_place(buttons[i], bx, y0, w1, ch);
                bx += w1 + pad / 2;
            }
        int wx = beside ? bx + 2 * pad : fx, wy = beside ? y0 : y0 + (rows - 1) * step;
        for (int i = 0; i < 4; i++)
            if (ways[i]->visible) {
                sx_widget_size(ways[i], &w1, &h1);
                sx_widget_place(ways[i], wx, wy + (ch - h1) / 2, w1, h1);
                wx += w1 + 2 * pad;
            }
        if (two) {
            SxWidget *const second[] = { E.b_rep, E.b_all };
            int y1 = y0 + step;
            bx = fx + ew + pad;
            sx_widget_size(E.rep_label, &rw, &rh);
            sx_widget_place(E.rep_label, left, y1 + (ch - rh) / 2, rw, rh);
            sx_widget_place(E.rep_entry, fx, y1, ew, ch);
            for (int i = 0; i < 2; i++) {
                sx_widget_size(second[i], &w1, &h1);
                sx_widget_place(second[i], bx, y1, w1, ch);
                bx += w1 + pad / 2;
            }
        }
        bottom -= pad / 2;
    }
    if (E.term_on && E.term_holder) {   /* the terminal: a third at the very bottom */
        int th = (bottom - y) / 3;
        bottom -= th;
        XMoveResizeWindow(a->dpy, E.term_holder, x, bottom, (unsigned) (right - x), (unsigned) th);
        Window r, par, *kids;           /* slynxterm inside: as big as its place */
        unsigned nk;
        if (XQueryTree(a->dpy, E.term_holder, &r, &par, &kids, &nk)) {
            for (unsigned k = 0; k < nk; k++)
                XMoveResizeWindow(a->dpy, kids[k], 0, 0, (unsigned) (right - x), (unsigned) th);
            if (kids)
                XFree(kids);
        }
        bottom -= pad / 2;
    }
    if (E.hits_shown) {                 /* the folder's hits: a third under the file */
        int hh = (bottom - y) / 3;
        bottom -= hh;
        sx_widget_place(E.hits, x, bottom, right - x, hh);
        bottom -= pad / 2;
    }
    if (E.split && E.left < E.n_doc && E.right < E.n_doc) {   /* side by side, a line between */
        int half = (right - x) / 2;
        sx_widget_place(E.doc[E.left].code, x, y, half - 1, bottom - y);
        sx_widget_place(E.doc[E.right].code, x + half + 1, y, right - x - half - 1, bottom - y);
        E.split_x = x + half;
        E.split_y = top, E.split_h = bottom - top;     /* the line between the columns, their tabs too */
    } else {
        for (int i = 0; i < E.n_doc; i++)
            sx_widget_place(E.doc[i].code, x, y, right - x, bottom - y);
    }
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    pos_check();
    count_check();                      /* another file, or the selection moved: the words */
    SxTheme *t = &w->app->theme;
    sx_fill(c, &t->bg, 0, 0, w->w, w->h);
    sx_fill(c, &t->border, 0, E.top - 1, w->w, 1);     /* under the menu bar */
    sx_fill(c, &t->border, E.side_x, E.top, 1, w->h - E.top);   /* between the side (and its grip) and the files */
    if (E.split)                        /* between the two halves */
        sx_fill(c, &t->border, E.split_x - 1, E.split_y, sx_line_px(w->app, 2), E.split_h);
}

/* Reopen: what was open last time; the empty new document goes if nothing was written in it */
static void on_reopen(SxWidget *w, void *d)
{
    (void) w; (void) d;
    int empty = -1;
    for (int i = 0; i < E.n_doc; i++)
        if (!*E.doc[i].path && !sx_code_modified(E.doc[i].code))
            empty = i;
    if (*E.last_root && access(E.last_root, R_OK) == 0) {
        snprintf(E.root, sizeof E.root, "%s", E.last_root);
        E.chosen = 1;
        folder_label();
    }
    int current = -1;
    for (int i = 0; i < E.n_last; i++)
        if (access(E.last_files[i], R_OK) == 0 && open_file(E.last_files[i]) && i == E.last_cur)
            current = E.n_doc - 1;
    if (empty >= 0 && E.n_doc > 1) {
        close_doc(empty);
        if (current > empty)
            current--;
    }
    E.n_last = 0;
    E.last_root[0] = 0;
    if (current >= 0)
        show_doc(current);
    fill_tree();
    fill_tabs();
    set_title();
    save_state();
}

/* ---- windows: one by default; a file moves to another one (or its own) with what isn't saved ----
 * The first window owns SLYNXEDIT_RUNNING: another slynxedit started then hands its files over
 * (lines in _SLYNXEDIT_OPEN on that window, then _SLYNXEDIT_GO) and ends. Every window says it's
 * slynxedit's (_SLYNXEDIT_WIN), so a tab dropped on one is moved there. A file that isn't saved
 * travels as a private copy (0600, in $XDG_RUNTIME_DIR) that the other side reads and removes. */
static void atoms(Display *d)
{
    A_RUNNING = XInternAtom(d, "SLYNXEDIT_RUNNING", False);
    A_GO = XInternAtom(d, "_SLYNXEDIT_GO", False);
    A_OPEN = XInternAtom(d, "_SLYNXEDIT_OPEN", False);
    A_WIN = XInternAtom(d, "_SLYNXEDIT_WIN", False);
}

static void activate(Display *d, Window root, Window w)
{
    XEvent act = { .xclient = { .type = ClientMessage, .window = w,
                                .message_type = XInternAtom(d, "_NET_ACTIVE_WINDOW", False),
                                .format = 32, .data.l = { 2, CurrentTime, 0 } } };
    XSendEvent(d, root, False, SubstructureRedirectMask | SubstructureNotifyMask, &act);
}

/* lines for another window: "open\tPATH", "folder\tPATH", "text\tCOPY\tENC\tCRLF\tPATH" */
static void hand_over(Display *d, Window root, Window to, const char *lines)
{
    XChangeProperty(d, to, A_OPEN, XA_STRING, 8, PropModeAppend, (const unsigned char *) lines, (int) strlen(lines));
    XEvent ev = { .xclient = { .type = ClientMessage, .window = to, .message_type = A_GO, .format = 32 } };
    XSendEvent(d, to, False, NoEventMask, &ev);
    activate(d, root, to);
    XSync(d, False);
}

/* file i as a line: its path, or (not saved, or new) a private copy of its text too */
static int doc_line(int i, char *out, size_t n)
{
    Doc *d = &E.doc[i];
    if (*d->path && !doc_dirty(i))
        return snprintf(out, n, "open\t%s\n", d->path) < (int) n;
    const char *rt = getenv("XDG_RUNTIME_DIR");
    char tmp[PATH_MAX];
    snprintf(tmp, sizeof tmp, "%s/slynxedit-moving-XXXXXX", rt && *rt == '/' ? rt : "/tmp");
    int fd = mkostemp(tmp, O_CLOEXEC);          /* 0600: yours only */
    if (fd < 0)
        return 0;
    char *text = sx_code_get(d->code);
    size_t len = strlen(text);
    int ok = write(fd, text, len) == (ssize_t) len;
    ok &= close(fd) == 0;
    free(text);
    if (!ok) {
        unlink(tmp);
        return 0;
    }
    return snprintf(out, n, "text\t%s\t%d\t%d\t%s\n", tmp, d->enc, d->crlf, d->path) < (int) n;
}

/* a copy's text into file `path` (or a new one), not saved, as it was over there. No room here, or the
 * file can't be opened: never into the tab in front, a window of its own gets it */
static void take_text(const char *copy, int enc, int crlf, const char *path)
{
    size_t len = 0;
    char *text = NULL;
    const char *rt = getenv("XDG_RUNTIME_DIR");     /* only our own copies: slynxedit-moving-… */
    const char *base = strrchr(copy, '/');
    if (base && !strncmp(base + 1, "slynxedit-moving-", 17))
        text = read_file(copy, &len);
    (void) rt;
    if (!text)
        return;
    int had = E.n_doc, ok;
    if (*path)
        ok = open_file(path);
    else
        new_doc(), ok = E.n_doc > had;
    if (!ok && had && sx_in_path("slynxedit")) {
        char e[16], c[16];
        snprintf(e, sizeof e, "%d", enc);
        snprintf(c, sizeof c, "%d", crlf);
        char *argv[] = { "slynxedit", "--new-window", "--text", (char *) copy, e, c, (char *) path, NULL };
        sx_spawn(argv, NULL);
        free(text);
        return;
    }
    if (!ok && !had)                        /* a window of its own, and the file can't be opened: as a new one */
        new_doc(), ok = E.n_doc > had;
    if (!ok) {
        free(text);
        return;                             /* (its copy stays) */
    }
    unlink(copy);
    if (E.n_doc && E.cur >= 0) {
        Doc *d = &E.doc[E.cur];
        char *now = sx_code_get(d->code);
        sx_code_replace_bytes(d->code, 0, strlen(now), text);   /* one undo step: not saved */
        free(now);
        d->enc = enc == ENC_LATIN1 ? ENC_LATIN1 : ENC_UTF8;
        d->crlf = crlf != 0;
    }
    free(text);
}

/* what another slynxedit handed over */
static void take_over(void)
{
    Display *d = E.app->dpy;
    Atom type;
    int fmt;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(d, E.win->win, A_OPEN, 0, 1 << 20, True, AnyPropertyType, &type, &fmt, &n, &after,
                           &data) != Success || !data)
        return;
    char *all = strndup((char *) data, n), *save = NULL;
    XFree(data);
    for (char *line = strtok_r(all, "\n", &save); line; line = strtok_r(NULL, "\n", &save)) {
        char *f[6] = { 0 };
        int k = 0;
        for (char *p = line; k < 6 && p; k++) {
            f[k] = p;
            p = strchr(p, '\t');
            if (p)
                *p++ = 0;
        }
        if (!strcmp(f[0], "open") && f[1])
            open_file(f[1]);
        else if (!strcmp(f[0], "folder") && f[1] && access(f[1], R_OK) == 0) {
            snprintf(E.root, sizeof E.root, "%s", f[1]);
            E.chosen = 1;
            folder_label();
            fill_tree();
        } else if (!strcmp(f[0], "text") && k >= 5)
            take_text(f[1], atoi(f[2]), atoi(f[3]), f[4] ? f[4] : "");
    }
    free(all);
    fill_tabs();
    set_title();
    activate(d, E.app->root, E.win->win);
}

static void on_xevent(SxWindow *w, XEvent *ev, void *data)
{
    (void) w; (void) data;
    if (ev->type == ClientMessage && ev->xclient.message_type == A_GO)
        take_over();
}

/* file i into a window of its own (a new slynxedit), out of this one */
static void own_window(int i)
{
    char line[2 * PATH_MAX + 64];
    if (i < 0 || i >= E.n_doc)
        return;
    if (!sx_in_path("slynxedit")) {         /* nobody to start: the file stays here */
        status(_("Can't open another window: slynxedit isn't in the PATH."));
        return;
    }
    if (!doc_line(i, line, sizeof line))
        return;
    char *f[6] = { 0 };
    int k = 0;
    line[strcspn(line, "\n")] = 0;
    for (char *p = line; k < 6 && p; k++) {
        f[k] = p;
        p = strchr(p, '\t');
        if (p)
            *p++ = 0;
    }
    char *argv[10];
    int n = 0;
    argv[n++] = "slynxedit";
    argv[n++] = "--new-window";
    if (!strcmp(f[0], "open"))
        argv[n++] = f[1];
    else {
        argv[n++] = "--text";
        for (int j = 1; j <= 4; j++)
            argv[n++] = f[j] ? f[j] : "";
    }
    argv[n] = NULL;
    sx_spawn(argv, NULL);
    close_now(i);                           /* it's over there now (its text too, if not saved) */
    if (!E.n_doc)                           /* the last one: this window goes */
        sx_window_close(E.win);
}

/* file i into the right (1) or left (0) column; from one column: it and the current one side by side */
static void side_by_side(int i, int right)
{
    if (i < 0 || i >= E.n_doc || E.n_doc < 2)
        return;
    if (!E.split) {
        int other = E.cur != i && E.cur >= 0 ? E.cur : (i ? 0 : 1);
        for (int k = 0; k < E.n_doc; k++)
            E.doc[k].pane = 0;
        E.split = 1;
        if (right)
            E.doc[i].pane = 1, E.left = other;
        else
            E.doc[other].pane = 1, E.right = other;
    } else {
        E.doc[i].pane = right;
    }
    if (right)
        E.right = i;
    else
        E.left = i;
    normalize();
    E.cur = i;
    show_doc(i);
    sx_window_relayout(E.win);
}

/* file `from` to place `to` in the row (the columns' files follow) */
static void move_doc(int from, int to)
{
    if (from == to || from < 0 || to < 0 || from >= E.n_doc || to >= E.n_doc)
        return;
    Doc t = E.doc[from];
    if (from < to)
        memmove(&E.doc[from], &E.doc[from + 1], sizeof t * (size_t) (to - from));
    else
        memmove(&E.doc[to + 1], &E.doc[to], sizeof t * (size_t) (from - to));
    E.doc[to] = t;
    int *ix[] = { &E.cur, &E.left, &E.right };
    for (int k = 0; k < 3; k++) {
        int v = *ix[k];
        if (v == from)
            v = to;
        else if (from < to && v > from && v <= to)
            v--;
        else if (from > to && v >= to && v < from)
            v++;
        *ix[k] = v;
    }
    fill_tabs();
    save_state();
}

/* the slynxedit window at a point of the screen, if one is there */
static Window slynxedit_at(int rx, int ry)
{
    Display *d = E.app->dpy;
    Window from = E.app->root, child = None;
    int x, y;
    for (int depth = 0; depth < 8; depth++) {
        if (!XTranslateCoordinates(d, E.app->root, from, rx, ry, &x, &y, &child) || child == None)
            break;
        Atom type;
        int fmt;
        unsigned long n, after;
        unsigned char *data = NULL;
        if (XGetWindowProperty(d, child, A_WIN, 0, 1, False, AnyPropertyType, &type, &fmt, &n, &after, &data) ==
                Success && data) {
            XFree(data);
            return child;
        }
        from = child;
    }
    return None;
}

/* a tab dragged and let go: another place in the row, a column, another window, or its own */
/* every file moved away: this window goes too (what was open last time stays as it was) */
static void gone_if_empty(void)
{
    if (!E.n_doc)
        sx_window_close(E.win);
}

static void tab_dropped(SxWidget *w, int i, int to, int rx, int ry, void *data)
{
    (void) data;
    int pane = w == E.tabs2 ? 1 : 0;
    i = bar_doc(w, i);
    if (i < 0)
        return;
    if (E.split) {                          /* over the other column's tabs: into that column (the row
                                             * calls a point left of it its first tab, so asked first) */
        SxWidget *other = pane ? E.tabs : E.tabs2;
        int x, y;
        Window c;
        XTranslateCoordinates(E.app->dpy, E.app->root, E.win->win, rx, ry, &x, &y, &c);
        if (other && x >= other->x && x < other->x + other->w && y >= other->y && y < other->y + other->h) {
            side_by_side(i, !pane);
            return;
        }
    }
    if (to >= 0) {                          /* in its row: there */
        move_doc(i, bar_doc(w, to));
        return;
    }
    Window at = slynxedit_at(rx, ry);
    if (at == E.win->win) {                 /* this window: the other row, or the editor's left or right half */
        int x, y;
        Window c;
        XTranslateCoordinates(E.app->dpy, E.app->root, E.win->win, rx, ry, &x, &y, &c);
        SxWidget *other = pane ? E.tabs : E.tabs2;
        if (E.split && other && x >= other->x && x < other->x + other->w && y >= other->y && y < other->y + other->h)
            side_by_side(i, !pane);
        else if (y >= w->y && y < w->y + w->h) {    /* its own row, past the last tab: to the end (brobr) */
            int ix[MAX_OPEN], n = pane_docs(pane, ix);
            if (n)
                move_doc(i, ix[n - 1]);
        } else if (x > E.side_x && y > w->y + w->h)   /* the text, below the tabs: a column */
            side_by_side(i, x > E.side_x + (E.win->w - E.side_x) / 2);
        return;
    }
    if (at != None) {                       /* another slynxedit: it goes there */
        char line[2 * PATH_MAX + 64];
        if (doc_line(i, line, sizeof line)) {
            hand_over(E.app->dpy, E.app->root, at, line);
            close_now(i);
            gone_if_empty();
        }
        return;
    }
    own_window(i);                          /* the desktop: a window of its own */
}

/* one column again, file i the one shown (Text → Column view off does the same) */
static void tabs_again(int i)
{
    if (!E.split)
        return;
    E.split = 0;
    normalize();
    if (i >= 0 && i < E.n_doc)
        E.cur = i;
    show_doc(E.cur);
    sx_window_relayout(E.win);
}

static void tab_act(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    intptr_t v = (intptr_t) data;
    int i = (int) (v >> 8), what = (int) (v & 0xff);
    if (what == 0)
        own_window(i);
    else if (what == 2)
        tabs_again(i);
    else
        side_by_side(i, what == 1);     /* 1: into the right column, 3: into the left */
}

static void new_window(void)
{
    char *argv[] = { "slynxedit", "--new-window", NULL };
    sx_spawn(argv, NULL);
}

/* ---- the menu bar: File and Text, what the keys do, to find ---- */
/* what a menu entry or a key does (its name in keys.h, without "key-") */
static void command(const char *what)
{
    int *flag = !strcmp(what, "numbers") ? &E.numbers : !strcmp(what, "wrap") ? &E.wrap
              : !strcmp(what, "spaces") ? &E.show_ws : !strcmp(what, "guides") ? &E.guides : NULL;
    if (flag) {                             /* what is seen: every open file, until the window closes (else slynxsys) */
        *flag = !*flag;
        for (int i = 0; i < E.n_doc; i++)
            setup_code(&E.doc[i]);
    } else if (!strcmp(what, "quit"))
        on_close(E.win, NULL);
    else if (!strcmp(what, "new"))
        new_doc();
    else if (!strcmp(what, "window"))
        new_window();
    else if (!strcmp(what, "reopen"))
        on_reopen(NULL, NULL);
    else if (!strcmp(what, "save") && E.n_doc)
        save_doc(E.cur);
    else if (!strcmp(what, "save-all"))
        save_all();
    else if (!strcmp(what, "terminal-here"))
        terminal_here();
    else if (!strcmp(what, "save-as") && E.n_doc)     /* millerSX chooses where */
        sx_in_path("millersx") ? pick("save") : bar_show(3);
    else if (!strcmp(what, "reload") && E.n_doc)
        on_reload(NULL, NULL);
    else if (!strcmp(what, "close") && E.n_doc)
        close_doc(E.cur);
    else if (!strcmp(what, "find") && E.n_doc)
        bar_show(1);
    else if (!strcmp(what, "replace") && E.n_doc)
        bar_show(4);
    else if (!strcmp(what, "find-folder") && *E.root)
        bar_show(5);
    else if (!strcmp(what, "columns") && E.n_doc)
        bar_show(6);
    else if (!strcmp(what, "goto") && E.n_doc)
        bar_show(2);
    else if (!strcmp(what, "comment") && E.n_doc) {
        if (!sx_code_toggle_comment(E.doc[E.cur].code))
            status(_("This kind of file has no comments."));
    } else if (!strcmp(what, "duplicate") && E.n_doc) {
        sx_code_duplicate(E.doc[E.cur].code);
    } else if (!strcmp(what, "join") && E.n_doc) {
        sx_code_join(E.doc[E.cur].code);
    } else if (!strcmp(what, "upper") && E.n_doc) {
        sx_code_case(E.doc[E.cur].code, SX_CASE_UPPER);
    } else if (!strcmp(what, "lower") && E.n_doc) {
        sx_code_case(E.doc[E.cur].code, SX_CASE_LOWER);
    } else if (!strcmp(what, "title") && E.n_doc) {
        sx_code_case(E.doc[E.cur].code, SX_CASE_TITLE);
    } else if (!strcmp(what, "count") && E.n_doc) {
        int l, w, c, sel = sx_code_count(E.doc[E.cur].code, &l, &w, &c);
        char m2[200];
        snprintf(m2, sizeof m2, sel ? _("Selected   ·   lines: %d   ·   words: %d   ·   characters: %d")
                                    : _("Lines: %d   ·   words: %d   ·   characters: %d"), l, w, c);
        status(m2);
    } else if (!strcmp(what, "split"))
        toggle_split();
    else if (!strcmp(what, "swap"))
        swap_sides();
    else if (!strcmp(what, "diff"))
        patch_make();
    else if (!strcmp(what, "open"))
        pick("file");
    else if (!strcmp(what, "close-all") || !strcmp(what, "open-all")) {
        if (E.n_doc && !E.cmp[0])
            sx_code_fold_all(E.doc[E.cur].code, !strcmp(what, "close-all"));
    } else if (!strcmp(what, "full"))
        sx_window_full(E.win, -1);
    else if (!strcmp(what, "folder"))
        side_toggle(NULL, NULL);
    else if (!strcmp(what, "terminal"))
        toggle_terminal();
    else if ((!strcmp(what, "indent") || !strcmp(what, "unindent")) && E.n_doc)
        indent_now(E.cur, *what == 'u');
    else if (!strcmp(what, "settings") || !strcmp(what, "keys")) {
        char *argv[] = { "slynxsys", "--page", *what == 'k' ? "desktop/programs/slynxedit/Keys" : "desktop/programs/slynxedit", NULL };
        sx_spawn(argv, NULL);
    }
}

static void act(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    command(data);
}

/* a command's entry: its name and key (keys.h); check: -1 no tick, else ticked or not; can: 0 greyed out */
static void entry(SxMenu *m, const char *id, int check, int can)
{
    int c = command_named(id);
    char l[200];
    snprintf(l, sizeof l, "%s%s%s", _(EDIT_KEYS[c].k.name), KEY_SHOWN[c][0] ? "\t" : "", KEY_SHOWN[c]);
    if (check < 0)
        sx_menu_add(m, l, act, (void *) (EDIT_KEYS[c].k.id + 4));
    else
        sx_menu_add_check(m, l, check, act, (void *) (EDIT_KEYS[c].k.id + 4));
    if (!can)
        sx_menu_disable(m, sx_menu_count(m) - 1);
}

static SxMenu *file_menu(SxWidget *w, void *data)
{
    (void) w; (void) data;
    SxMenu *m = sx_menu_new(E.app);
    int doc = E.n_doc > 0;
    entry(m, "new", -1, 1);
    entry(m, "window", -1, 1);
    sx_menu_add(m, _("Open a folder…"), open_chosen, "folder");
    entry(m, "open", -1, 1);
    sx_menu_add(m, _("Reopen last time"), act, "reopen");
    if (!E.n_last && !*E.last_root)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    {                                   /* the last 10 files, those still there; the folder after a tab */
        SxMenu *rm = sx_menu_new(E.app);
        const char *home = getenv("HOME");
        size_t hl = home ? strlen(home) : 0;
        for (int i = 0; i < E.n_rfile; i++) {
            if (access(E.rfile[i], F_OK) != 0)
                continue;
            const char *b = strrchr(E.rfile[i], '/');
            char dir[PATH_MAX], l[PATH_MAX + 300];
            snprintf(dir, sizeof dir, "%.*s", b ? (int) (b - E.rfile[i]) : 0, E.rfile[i]);
            if (hl > 1 && !strncmp(dir, home, hl) && (dir[hl] == '/' || !dir[hl]))
                snprintf(l, sizeof l, "%.250s\t~%s", b ? b + 1 : E.rfile[i], dir + hl);
            else
                snprintf(l, sizeof l, "%.250s\t%s", b ? b + 1 : E.rfile[i], *dir ? dir : "/");
            sx_menu_add(rm, l, open_rfile, (void *) (intptr_t) i);
        }
        if (sx_menu_count(rm)) {
            sx_menu_add_sub(m, _("Recent files"), rm);
        } else {
            sx_menu_free(rm);
            sx_menu_add(m, _("Recent files"), NULL, NULL);
            sx_menu_disable(m, sx_menu_count(m) - 1);
        }
    }
    sx_menu_add_separator(m);
    entry(m, "save", -1, doc);
    entry(m, "save-as", -1, doc);
    entry(m, "save-all", -1, doc);
    entry(m, "reload", -1, doc && *E.doc[E.cur].path);
    sx_menu_add_separator(m);
    entry(m, "close", -1, doc);
    entry(m, "quit", -1, 1);
    return m;
}

static SxMenu *view_menu(SxWidget *w, void *data)
{
    (void) w; (void) data;
    SxMenu *m = sx_menu_new(E.app);
    sx_menu_add_check(m, _("Full screen\tF11"), sx_window_is_full(E.win), act, "full");
    sx_menu_add_separator(m);
    entry(m, "numbers", E.numbers, 1);
    entry(m, "wrap", E.wrap, 1);
    entry(m, "spaces", E.show_ws, 1);
    entry(m, "guides", E.guides, 1);
    sx_menu_add_separator(m);
    entry(m, "close-all", -1, E.n_doc && !E.cmp[0]);
    entry(m, "open-all", -1, E.n_doc && sx_code_folded(E.doc[E.cur].code));
    sx_menu_add_separator(m);
    entry(m, "split", E.split, E.n_doc > 1);
    entry(m, "folder", !E.side_shut, 1);
    entry(m, "terminal", E.term_on, 1);
    entry(m, "terminal-here", -1, 1);
    sx_menu_add_separator(m);
    entry(m, "settings", -1, 1);
    sx_menu_add(m, _("Edit keys…"), act, "keys");
    return m;
}

static SxMenu *text_menu(SxWidget *w, void *data)
{
    (void) w; (void) data;
    SxMenu *m = sx_menu_new(E.app);
    int doc = E.n_doc > 0;
    entry(m, "find", -1, doc);
    entry(m, "replace", -1, doc);
    entry(m, "find-folder", -1, *E.root != 0);
    entry(m, "goto", -1, doc);
    entry(m, "columns", -1, doc);
    sx_menu_add_separator(m);
    entry(m, "comment", -1, doc);
    entry(m, "duplicate", -1, doc);
    entry(m, "join", -1, doc);
    entry(m, "upper", -1, doc);
    entry(m, "lower", -1, doc);
    entry(m, "title", -1, doc);
    entry(m, "count", -1, doc);
    if (E.split) {
        sx_menu_add(m, _("Swap the two sides"), act, "swap");
        sx_menu_add(m, _("Differences as a .diff"), act, "diff");
    }
    if (E.n_doc) {
        sx_menu_add_separator(m);
        doc_subs(m, E.cur);
    }
    return m;
}

int main(int argc, char **argv)
{
    /* --new-window: a window of its own; --compare A B: one with those two side by side, compared; --text COPY ENC CRLF PATH: a file moved here with its text */
    int new_win = 0, compare = 0;
    char *moved[4] = { NULL, NULL, NULL, NULL };
    {
        int k = 1;
        for (int i = 1; i < argc; i++) {
            if (!strcmp(argv[i], "--new-window"))
                new_win = 1;
            else if (!strcmp(argv[i], "--compare"))
                new_win = compare = 1;
            else if (!strcmp(argv[i], "--text") && i + 4 < argc) {
                for (int j = 0; j < 4; j++)
                    moved[j] = argv[i + 1 + j];
                i += 4;
            } else
                argv[k++] = argv[i];
        }
        argc = k;
        argv[argc] = NULL;
    }
    if (compare && argc != 3) {
        fprintf(stderr, "usage: slynxedit --compare FILE FILE\n");
        return 1;
    }
    SxApp *a = sx_open();
    if (!a) {
        fprintf(stderr, "slynxedit: no X display\n");
        return 1;
    }
    atoms(a->dpy);
    Window first = new_win ? None : XGetSelectionOwner(a->dpy, A_RUNNING);
    if (first != None) {                    /* one is open: it takes the files (or comes to the front) */
        char *lines = calloc(1, (size_t) argc * (PATH_MAX + 16) + 1);
        size_t at = 0;
        for (int i = 1; i < argc; i++) {
            char real[PATH_MAX];
            struct stat st;
            if (!realpath(argv[i], real)) {     /* a new file: its folder's real path, its name */
                char dir[PATH_MAX], r2[PATH_MAX];
                snprintf(dir, sizeof dir, "%s", argv[i]);
                char *sl = strrchr(dir, '/');
                const char *name = sl ? sl + 1 : argv[i];
                if (sl)
                    *sl = 0;
                if (!realpath(sl ? (*dir ? dir : "/") : ".", r2))
                    continue;
                snprintf(real, sizeof real, "%.2000s/%.1000s", r2, name);
            }
            int dir = stat(real, &st) == 0 && S_ISDIR(st.st_mode);
            at += (size_t) sprintf(lines + at, "%s\t%s\n", dir ? "folder" : "open", real);
        }
        if (at)
            hand_over(a->dpy, a->root, first, lines);
        else
            activate(a->dpy, a->root, first);
        free(lines);
        XSync(a->dpy, False);
        sx_close(a);
        return 0;
    }
    E.secondary = new_win;
    E.app = a;
    E.side_w = SIDE_W;
    load_side();
    if (compare)
        E.side_shut = 1;                    /* all the room for the two (Ctrl+B: the folder) */
    read_settings();
    a->on_settings = settings_saved;
    E.win = sx_window_new(a, _("slynxedit"), 900, 600, 450, 300, paint, NULL, NULL);
    sx_window_main(E.win);
    E.win->on_key = on_key;
    E.win->on_close = on_close;
    E.win->on_xevent = on_xevent;           /* files handed over by another slynxedit */
    {
        long one = 1;                       /* "a slynxedit window": a tab dropped here moves here */
        XChangeProperty(a->dpy, E.win->win, A_WIN, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &one, 1);
        if (XGetSelectionOwner(a->dpy, A_RUNNING) == None)
            XSetSelectionOwner(a->dpy, A_RUNNING, E.win->win, CurrentTime);   /* the first: others hand over to it */
    }
    E.folder = sx_label_new(E.win, "", SX_LABEL_BOLD);
    E.b_open = sx_button_new(E.win, _("Open…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_open, on_open, "any");
    E.menubar = sx_menubar_new(E.win);
    sx_menubar_add(E.menubar, N_("File"), file_menu, NULL);
    sx_menubar_add(E.menubar, N_("View"), view_menu, NULL);
    sx_menubar_add(E.menubar, N_("Text"), text_menu, NULL);
    E.b_reload = sx_button_new(E.win, _("Reload"), SX_BUTTON_NORMAL);
    E.b_compare = sx_button_new(E.win, _("Compare"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_compare, on_compare, NULL);
    sx_widget_tip(E.b_compare, _("Mark differences"));
    sx_widget_show(E.b_compare, 0);     /* only while two files are side by side */
    static const char *const CMP[] = { "↑", "↓", "←", "→" };
    static const char *const CMP_TIP[] = { N_("The change before (F7)"), N_("The next change (F8)"),
                                           N_("Copy from the right (Alt+←)"),
                                           N_("Copy from the left (Alt+→)") };
    for (int i = 0; i < 4; i++) {
        E.b_cmp[i] = sx_button_new(E.win, CMP[i], SX_BUTTON_NORMAL);
        sx_widget_tip(E.b_cmp[i], _(CMP_TIP[i]));
        sx_widget_on_change(E.b_cmp[i], on_change_button, (void *) (intptr_t) i);
        sx_widget_show(E.b_cmp[i], 0);
    }
    E.win->on_focus = on_focus;
    sx_widget_on_change(E.b_reload, on_reload, NULL);
    E.hits = sx_list_new(E.win, NULL, 0, -1);
    sx_widget_on_change(E.hits, on_hit, NULL);
    sx_widget_show(E.hits, 0);
    E.hits_fd = -1;
    E.side = sx_list_new(E.win, NULL, 0, -1);
    sx_widget_on_change(E.side, on_side, NULL);
    sx_list_choose_only(E.side, 1);     /* the arrows only move: a click, Enter or Space opens */
    sx_list_on_menu(E.side, on_tree_menu, NULL);
    E.grip = sx_grip_new(E.win, 1);
    sx_grip_on_drag(E.grip, side_drag, NULL);
    sx_grip_on_double(E.grip, side_toggle, NULL);
    sx_widget_tip(E.grip, _("Drag: wider or narrower. Double click or Ctrl+B: hide or show"));
    E.status = sx_label_new(E.win, "", SX_LABEL_DIM);
    E.status2 = sx_label_new(E.win, "", SX_LABEL_DIM);
    sx_widget_show(E.status2, 0);       /* side by side: the right file's */
    E.bar_label = sx_label_new(E.win, _("Find"), SX_LABEL_NORMAL);
    E.bar_entry = sx_entry_new(E.win, "", "");
    E.bar_paths = sx_entry_paths(E.bar_entry, 0);
    sx_entry_paths_on(E.bar_paths, 0);
    sx_widget_on_change(E.bar_entry, on_bar, NULL);
    sx_widget_show(E.bar_label, 0);
    sx_widget_show(E.bar_entry, 0);
    E.rep_label = sx_label_new(E.win, _("Replace with"), SX_LABEL_NORMAL);
    E.rep_entry = sx_entry_new(E.win, "", "");
    sx_widget_on_change(E.rep_entry, on_replace, NULL);
    E.b_rep = sx_button_new(E.win, _("Replace"), SX_BUTTON_NORMAL);
    E.b_all = sx_button_new(E.win, _("All"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_rep, on_replace, NULL);
    sx_widget_on_change(E.b_all, on_replace_all, NULL);
    sx_widget_show(E.rep_label, 0);
    sx_widget_show(E.rep_entry, 0);
    sx_widget_show(E.b_rep, 0);
    sx_widget_show(E.b_all, 0);
    E.c_wild = sx_check_new(E.win, _("Wildcards"), 0);
    E.c_regex = sx_check_new(E.win, _("Regex"), 0);
    E.c_open = sx_check_new(E.win, _("All open files"), 0);
    E.c_sel = sx_check_new(E.win, _("Selection only"), 0);
    E.b_list = sx_button_new(E.win, _("Find all"), SX_BUTTON_NORMAL);
    sx_widget_tip(E.c_wild, _("* any characters, ? one; neither a space"));
    sx_widget_tip(E.c_regex, _("As grep -E. In Replace with: \\1 the first ( ), \\0 all of it, \\n a new line"));
    sx_widget_on_change(E.c_wild, on_way, NULL);
    sx_widget_on_change(E.c_regex, on_way, NULL);
    sx_widget_on_change(E.c_open, on_where, NULL);
    sx_widget_on_change(E.c_sel, on_where, NULL);
    sx_widget_on_change(E.b_list, on_list, NULL);
    SxWidget *const ways[] = { E.c_wild, E.c_regex, E.c_open, E.c_sel, E.b_list };
    for (int i = 0; i < 5; i++)
        sx_widget_show(ways[i], 0);
    E.b_to_rep = sx_button_new(E.win, _("Replace…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_to_rep, on_to_rep, NULL);
    sx_widget_show(E.b_to_rep, 0);
    const char *const words[] = { _("Columns"), _("to"), _("Lines"), _("to"), _("Insert before") },
               *const dos[] = { _("Copy"), _("Cut"), _("Delete"), _("Insert"), _("Sort ↑"), _("Sort ↓") };
    for (int i = 0; i < 5; i++) {
        E.col_text[i] = sx_label_new(E.win, words[i], SX_LABEL_NORMAL);
        sx_widget_show(E.col_text[i], 0);
    }
    for (int i = 0; i < 4; i++) {
        E.col[i] = sx_entry_new(E.win, "", "");
        sx_entry_digits(E.col[i], 1);
        sx_entry_chars(E.col[i], i < 2 ? 5 : 8);
        sx_entry_live(E.col[i], 1);
        sx_widget_on_change(E.col[i], on_cols, NULL);
        sx_widget_show(E.col[i], 0);
    }
    sx_widget_tip(E.col[1], _("Empty: to the end of each line"));
    E.col_all = sx_check_new(E.win, _("All lines"), 0);
    sx_widget_on_change(E.col_all, on_cols, NULL);
    sx_widget_show(E.col_all, 0);
    for (int i = 0; i < 3; i++)
        E.b_col[i] = sx_button_new(E.win, dos[i], SX_BUTTON_NORMAL);
    E.ins = sx_entry_new(E.win, "", "");
    sx_entry_chars(E.ins, 18);
    sx_widget_show(E.ins, 0);
    for (int i = 3; i < 6; i++)
        E.b_col[i] = sx_button_new(E.win, dos[i], SX_BUTTON_NORMAL);
    sx_widget_tip(E.b_col[4], _("The lines in the order of this column: A to Z, 1 to 9"));
    sx_widget_tip(E.b_col[5], _("The lines in the order of this column: Z to A, 9 to 1"));
    for (int i = 0; i < 6; i++) {
        sx_widget_on_change(E.b_col[i], on_cols_do, (void *) (intptr_t) i);
        sx_widget_show(E.b_col[i], 0);
    }
    E.b_bar_x = sx_button_new(E.win, "×", SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_bar_x, on_bar_x, NULL);
    sx_widget_show(E.b_bar_x, 0);
    E.win->layout = layout;
    /* what to open: the arguments, or what was open last time */
    char *files[64];
    int n_files = 0;
    for (int i = 1; i < argc && n_files < 64; i++) {
        struct stat st;
        char real[PATH_MAX];
        if (stat(argv[i], &st) == 0 && S_ISDIR(st.st_mode)) {
            if (realpath(argv[i], real))
                snprintf(E.root, sizeof E.root, "%s", real), E.chosen = 1;
        } else {
            files[n_files++] = argv[i];
            if (!*E.root) {
                snprintf(real, sizeof real, "%s", argv[i]);
                char *slash = strrchr(real, '/');
                if (slash) {
                    *slash = 0;
                    char r2[PATH_MAX];
                    if (realpath(*real ? real : "/", r2))
                        snprintf(E.root, sizeof E.root, "%s", r2), E.chosen = 1;
                }
            }
        }
    }
    int current = -1;
    if (argc < 2 && !E.secondary) {        /* a second window starts empty: last time is the first's */
        char p[PATH_MAX];
        state_path(p, sizeof p);
        FILE *f = fopen(p, "r");
        if (f) {
            char l[PATH_MAX + 16];
            while (fgets(l, sizeof l, f)) {
                l[strcspn(l, "\n")] = 0;
                if (!strncmp(l, "zoom ", 5))
                    E.zoom = atoi(l + 5);
                else if (!strncmp(l, "recent ", 7) && E.n_recent < 8 && access(l + 7, R_OK) == 0)
                    E.n_recent += sx_fits(E.recent[E.n_recent], "%s", l + 7);   /* a cut one: left out */
                else if (!strncmp(l, "folder ", 7) && access(l + 7, R_OK) == 0) {
                    if (E.start_last)
                    {
                        if (!(E.chosen = sx_fits(E.root, "%s", l + 7)))
                            *E.root = 0;
                    }
                    else
                        snprintf(E.last_root, sizeof E.last_root, "%.4095s", l + 7);
                } else if (!strncmp(l, "file ", 5) || !strncmp(l, "current ", 8)) {
                    const char *fp = strchr(l, ' ') + 1;
                    if (access(fp, R_OK) != 0)
                        continue;
                    if (E.start_last) {
                        if (open_file(fp) && l[0] == 'c')
                            current = E.n_doc - 1;
                    } else if (E.n_last < 16) {     /* kept for Reopen */
                        if (l[0] == 'c')
                            E.last_cur = E.n_last;
                        snprintf(E.last_files[E.n_last++], sizeof E.last_files[0], "%s", fp);
                    }
                }
            }
            fclose(f);
        }
        if (!E.start_last) {                /* a fresh start: a new document, last time's kept */
            E.keep_state = 1;
        }
    }
    if (E.chosen)
        folder_label();
    for (int i = 0; i < n_files; i++)
        open_file(files[i]);
    if (current >= 0)
        show_doc(current);
    if (moved[0]) {                         /* a file moved here from another window, with its text */
        if (*moved[3] && !E.chosen) {       /* its folder on the left */
            char dir[PATH_MAX];
            snprintf(dir, sizeof dir, "%s", moved[3]);
            char *sl = strrchr(dir, '/');
            if (sl && sl != dir) {
                *sl = 0;
                snprintf(E.root, sizeof E.root, "%s", dir);
                E.chosen = 1;
                folder_label();
            }
        }
        take_text(moved[0], atoi(moved[1]), atoi(moved[2]), moved[3]);
    }
    if (!E.n_doc && !n_files && !E.chosen)
        new_doc();                          /* nothing to open: write at once */
    fill_tree();
    fill_tabs();
    set_title();
    status("");
    sx_after(a, 1000, watch, NULL);
    if (E.n_doc && !E.chosen && E.cur >= 0)
        sx_window_focus(E.win, E.doc[E.cur].code);     /* the new document: type straight away */
    sx_window_relayout(E.win);
    if (compare && E.n_doc == 2) {          /* A on the left, yours; B, the newer one, on the right */
        side_by_side(1, 1);
        show_doc(0);
        compare_start(2);
        if (E.n_change && !E.cmp_rough)
            change_show(0);
    }
    signal(SIGPIPE, SIG_IGN);
    sx_main(a);
    for (int i = 0; i < E.n_doc; i++)
        root_save_stop(&E.doc[i]);
    if (E.term_pid > 0)                     /* its terminal ends with it */
        kill(E.term_pid, SIGTERM);
    sx_close(a);
    return 0;
}
