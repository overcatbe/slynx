/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxedit: a code editor. A folder on the left, the open files as tabs, the editor (libslynx's
 * code widget: colours by language, from the theme), a line at the bottom. No menu, no settings of
 * its own window: ~/.config/slynx/edit, set in slynxsys → Programs → slynxedit.
 *
 *   slynxedit [FOLDER | FILE …]    a folder: on the left; files: opened (their folder on the left);
 *                                  nothing: a new, empty document to write in at once; the folder comes after, with Open a folder…, or
 *                                  Reopen brings back what was open last time (slynxsys →
 *                                  slynxedit → At start: "what was open last time" does that
 *                                  by itself, as it used to)
 *
 *   On the left: the folder you work in, as a tree (a click opens a folder or a file); its name
 *   on top, and Open… next to it: millerSX comes up to choose one (millerSX --choose), a
 *   folder or a file. Each file is a tab with its ×; ● instead of the × when it isn't saved, and
 *   closing one of those asks (Save, Close without saving, Cancel). Save and Reload next to the
 *   tabs. A file changed on the disk (an AI, another program): reloaded by itself if you haven't
 *   changed it here; if you have, it's said and Reload (Ctrl+R) takes the disk's version.
 *
 *   Ctrl+S save   Ctrl+F find (Enter: the next, Shift+Enter: the one before, Esc or ×: done; back in
 *   the text the bar stays open but quiet: Enter is a new line there)
 *   Ctrl+H find and replace (Replace: this one, then the next; All: every one, one undo step)
 *   Ctrl+N a new file (its first Save asks where)   Ctrl+Shift+S save as (the bar at the bottom)
 *   Ctrl+G go to a line   Ctrl+W close the tab   Ctrl+Tab / Ctrl+Shift+Tab the next / the one before
 *   Ctrl+O open (millerSX chooses)   a middle click on a tab closes it too
 *   Ctrl+\\ (or Split) two files side by side: a click into a half makes it the current one, a tab
 *   goes into the current half
 *   F4 a terminal under the file (slynxterm --into), in the folder on the left; F4 hides it again
 *   F10 long lines wrap (or go on to the right); Ctrl+plus / minus / 0 bigger, smaller, as it was
 *   a right click on a tab: Colours, by its name or chosen by hand (BBCode in a .txt …), while it is open
 *   Ctrl+B the folder on the left hidden or shown (a double click on its grip too); the grip,
 *   dragged: the folder wider or narrower, nearly shut it hides (kept in the state file)
 *   Ctrl+Shift+F every line in the folder with the text (grep): a list under the file, a click (or
 *   Enter, ↑↓) goes there; Esc closes it
 *
 * What was open is kept in ~/.local/state/slynx/edit. */
#define _GNU_SOURCE
#include "slynx.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <X11/keysym.h>

#define MAX_OPEN 24
#define MAX_TREE 4000
#define MAX_OPENDIRS 256

typedef struct {
    char path[PATH_MAX];
    SxWidget *code;
    time_t mtime;                   /* the file on the disk as we last read or wrote it */
    long mtime_ns;
    off_t size;
    int stale;                      /* changed on the disk while changed here too */
    int hand_lang;                  /* its colours chosen by hand (a right click on its tab) + 1; 0: by its name */
} Doc;

typedef struct {
    char path[PATH_MAX];
    int depth, dir;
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
    SxWidget *grip;                 /* between the left side and the files: dragged, the side's width */
    int side_w, side_shut;          /* its width (px at scale 1) and whether it's shut (Ctrl+B) */
    int side_from;                  /* the width when a drag began (px on the screen) */
    int side_was;                   /* side_w then: shut by a drag, it opens again at that */
    int side_x;                     /* where the line between the side and the files is (paint) */
    SxWidget *rep_label, *rep_entry, *b_rep, *b_all;   /* the bar's second half: replace */
    SxWidget *b_bar_x;                  /* × at the bar's right end: it goes (as Escape) */
    char save_armed[PATH_MAX];      /* save as onto a file that's there: asked once */
    SxWidget *folder, *b_open, *b_save, *b_reload;   /* folder: its name, over the tree */
    SxWidget *b_open_dir, *b_open_file;                /* nothing chosen yet: the two, big */
    int chosen;                     /* a folder was chosen: the left shows it */
    int start_last;                 /* setting: at start, what was open last time (not a new document) */
    char last_root[PATH_MAX];       /* what was open last time, kept for Reopen */
    char last_files[16][PATH_MAX];
    int n_last, last_cur;
    int keep_state;                 /* a fresh start: last time's list stays saved until something is opened */
    SxWidget *last_label, *b_reopen;
    int picking;                    /* millerSX is up, choosing */
    int bar;                        /* 0 none, 1 find, 2 go to line, 3 save as, 4 find and replace,
                                     * 5 search the folder */
    int closing_armed;              /* the tab or the window was asked once */
    int tab_w;                      /* tab width */
    int spaces;
    int show_ws, trim;              /* spaces and tabs shown; trailing ones away when saving */
    int wrap;                       /* long lines wrap (F10, and its setting) */
    int zoom;                       /* Ctrl+plus / minus: points more or less (kept with what's open) */
    SxWidget *hits;                 /* Ctrl+Shift+F: the folder searched, a row per line found */
    char **hit_path, **hit_rows;
    int *hit_line, n_hits, hits_fd, hits_shown;
    char hits_for[256];             /* what was searched for */
    char hits_buf[8192];
    size_t hits_len;
    char recent[8][PATH_MAX];       /* folders worked in, the newest first (Open… lists them) */
    int n_recent;
    int split, left, right;         /* two files side by side (Ctrl+\): which is in which half */
    int split_x, split_y, split_h;  /* where the line between them is */
    Window term_holder;             /* F4: slynxterm runs inside this, under the file */
    int term_on;
    pid_t term_pid;
    SxWidget *b_split;
} E;

/* ---- settings: its own file (~/.config/slynx/edit), set in slynxsys → Programs → slynxedit ---- */
static void read_settings(void)
{
    E.tab_w = sx_setting_int("edit", "tab-width", 4, 1, 16);
    E.spaces = sx_setting_bool("edit", "spaces", 1);
    E.show_ws = sx_setting_bool("edit", "show-spaces", 0);
    E.trim = sx_setting_bool("edit", "trim-trailing", 1);
    E.wrap = sx_setting_bool("edit", "wrap", 1);
    const char *st = sx_setting_get("edit", "start");
    E.start_last = st && !strcmp(st, "last");
}

/* a file's editor as the settings and the zoom say */
static void setup_code(SxWidget *code)
{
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
        setup_code(E.doc[i].code);
}

/* ---- what was open ---- */
#define SIDE_W 260                      /* the left side's width at first, px at scale 1 */
#define SIDE_MIN 160                    /* open, never narrower */
#define SIDE_SHUT 100                   /* dragged narrower than this, it shuts */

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
        } else if (!strncmp(l, "side-shut", 9))
            E.side_shut = 1;
    }
    fclose(f);
}

static void save_state(void)
{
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
        struct stat st;
        x->dir = stat(x->path, &st) == 0 && S_ISDIR(st.st_mode);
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
        snprintf(E.tree_text[i], sizeof E.tree_text[0], "%s%s%s", ind,
                 x->dir ? (dir_open(x->path) >= 0 ? "▾ " : "▸ ") : "  ", name);
        E.tree_rows[i] = E.tree_text[i];
        if (E.n_doc && !strcmp(x->path, E.doc[E.cur].path))
            sel = i;
    }
    sx_list_set_items(E.side, E.tree_rows, E.n_tree, sel);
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
static void show_doc(int i);
static void fill_tabs(void);

static void set_title(void)
{
    char t[PATH_MAX + 32];
    if (E.n_doc) {
        snprintf(t, sizeof t, _("%s%s — slynxedit"), sx_code_modified(E.doc[E.cur].code) ? "• " : "", doc_name(E.cur));
    } else {
        snprintf(t, sizeof t, "slynxedit");
    }
    sx_set_title(E.app, E.win->win, t);
}

static void on_code(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (E.tabs)
        for (int i = 0; i < E.n_doc; i++)
            sx_tabs_mark(E.tabs, i, sx_code_modified(E.doc[i].code));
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
    snprintf(d->path, sizeof d->path, "%s", real);
    d->hand_lang = 0;
    d->code = sx_code_new(E.win);
    sx_code_set(d->code, text);
    sx_code_lang(d->code, real);
    setup_code(d->code);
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

static int save_doc(int i)
{
    Doc *d = &E.doc[i];
    if (!*d->path) {                        /* a new one: where to, first (millerSX chooses) */
        show_doc(i);
        if (sx_in_path("millersx"))
            pick("save");
        else
            bar_show(3);
        return 0;
    }
    size_t pl = strlen(d->path);        /* trailing spaces away (Markdown keeps them: two are a break) */
    if (E.trim && !(pl > 3 && !strcmp(d->path + pl - 3, ".md")))
        sx_code_trim(d->code);
    char *text = sx_code_get(d->code), tmp[PATH_MAX + 32];
    /* a new file of its own beside it (mkstemp: O_EXCL, a name nobody could plant a link at;
     * security review: "x.slynxedit~" made in advance as a link to ~/.bashrc was written through) */
    snprintf(tmp, sizeof tmp, "%s.slynxedit~XXXXXX", d->path);
    struct stat st;
    int had = stat(d->path, &st) == 0;
    int fd = mkostemp(tmp, O_CLOEXEC);
    if (fd >= 0 && fchmod(fd, had ? (st.st_mode & 07777) : (0666 & ~current_umask())) != 0) {
        close(fd);
        unlink(tmp);
        fd = -1;
    }
    size_t n = strlen(text);
    int ok = fd >= 0 && write(fd, text, n) == (ssize_t) n && (n == 0 || text[n - 1] == '\n' || write(fd, "\n", 1) == 1);
    if (fd >= 0)
        ok &= fsync(fd) == 0 && close(fd) == 0;
    ok = ok && rename(tmp, d->path) == 0;
    if (!ok)
        unlink(tmp);
    free(text);
    char m[PATH_MAX + 64];
    if (ok) {
        sx_code_saved(d->code);
        stamp(d);
        snprintf(m, sizeof m, _("Saved %s."), doc_name(i));
    } else {
        snprintf(m, sizeof m, _("Couldn't save %s."), d->path);
    }
    status(m);
    fill_tabs();
    set_title();
    return ok;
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
    sx_code_reload(d->code, text);
    free(text);
    stamp(d);
    return 1;
}

/* every second: what changed on the disk */
static void watch(SxApp *app, void *data)
{
    (void) data;
    int any = 0;
    for (int i = 0; i < E.n_doc; i++) {
        Doc *d = &E.doc[i];
        struct stat st;
        if (!*d->path || stat(d->path, &st) != 0)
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
    if (any)
        status(_("Changed on the disk too, and here not saved: Reload takes the disk's version, Save keeps yours."));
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

static void on_save(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (E.n_doc)
        save_doc(E.cur);
}

static void close_doc(int i);
static void tab_close(SxWidget *w, int i, void *d)
{
    (void) w; (void) d;
    close_doc(i);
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

/* ---- Open…: millerSX chooses ("why do we have it else"), its answer on a pipe ---- */
static int PICK_SAVE;                   /* the answer is where to save (Save as), not what to open */
static void save_as(const char *typed);
static char REPLACE_AT[PATH_MAX];

static void replace_answer(int button, void *data)
{
    (void) data;
    if (button == 1) {                  /* replace it: as the bar's second Enter */
        snprintf(E.save_armed, sizeof E.save_armed, "%s", REPLACE_AT);
        save_as(REPLACE_AT);
    }
}

static void picked(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) data;
    E.picking = 0;
    char buf[PATH_MAX + 2];
    snprintf(buf, sizeof buf, "%.*s", (int) strcspn(out, "\n"), out);   /* nothing: cancelled */
    if (!*buf)
        return;
    if (!PICK_SAVE) {
        use_path(buf);
        return;
    }
    if (E.n_doc && strcmp(buf, E.doc[E.cur].path) && access(buf, F_OK) == 0) {   /* there already: asked */
        if (!sx_fits(REPLACE_AT, "%s", buf)) {
            status(_("That path is too long."));
            return;
        }
        const char *b = strrchr(buf, '/');
        char q[PATH_MAX + 80];
        snprintf(q, sizeof q, _("\u201c%s\u201d is there already. Replace it?"), b ? b + 1 : buf);
        const char *const B[] = { _("Cancel"), _("Replace") };
        sx_ask(E.app, E.win, _("Save as"), q, B, 2, replace_answer, NULL);
        return;
    }
    save_as(buf);
}

/* mode: "file", "folder", "any" or "save" (then with the file's name); millerSX starts in the
 * folder on the left (or home; saving: the file's own folder) */
static void pick(const char *mode)
{
    if (E.picking)
        return;
    PICK_SAVE = !strcmp(mode, "save");
    char name[NAME_MAX + 1] = "", dir[PATH_MAX] = "";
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
    show_doc(sx_tabs_get(w));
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

static void tab_menu(SxWidget *w, int i, void *data)
{
    (void) w; (void) data;
    if (i < 0 || i >= E.n_doc)
        return;
    Doc *d = &E.doc[i];
    SxMenu *m = sx_menu_new(E.app), *sub = sx_menu_new(E.app);
    sx_menu_add_check(sub, _("By its name"), !d->hand_lang, on_colours, (void *) (((intptr_t) i << 8) | 0));
    sx_menu_add_separator(sub);
    int now = sx_code_get_lang(d->code);
    for (int k = 0; k < sx_code_lang_count(); k++)
        sx_menu_add_check(sub, sx_code_lang_name(k), d->hand_lang && k == now, on_colours,
                          (void *) (((intptr_t) i << 8) | (k + 1)));
    sx_menu_add_sub(m, _("Colours"), sub);
    sx_menu_popup_at_pointer(m, 1);
}

static void fill_tabs(void)
{
    for (int i = 0; i < E.n_doc; i++) {
        snprintf(E.tab_text[i], sizeof E.tab_text[0], "%s", doc_name(i));
        E.tab_names[i] = E.tab_text[i];
    }
    /* a tab bar with these names: made anew (its names are fixed once made) */
    if (E.tabs)
        sx_widget_destroy(E.tabs);
    E.tabs = NULL;
    if (E.n_doc) {
        E.tabs = sx_tabs_new(E.win, E.tab_names, E.n_doc, E.cur);
        sx_widget_on_change(E.tabs, on_tab, NULL);
        sx_tabs_closable(E.tabs, tab_close, NULL);
        sx_tabs_on_menu(E.tabs, tab_menu, NULL);
        for (int i = 0; i < E.n_doc; i++)
            sx_tabs_mark(E.tabs, i, sx_code_modified(E.doc[i].code));
    }
    sx_widget_show(E.b_save, E.n_doc > 0);
    sx_widget_show(E.b_reload, E.n_doc > 0);
    sx_widget_show(E.b_split, E.n_doc > 1);
    sx_widget_show(E.folder, E.chosen);
    sx_widget_show(E.b_open, E.chosen);
    sx_widget_show(E.side, E.chosen);
    sx_widget_show(E.b_open_dir, !E.chosen);
    sx_widget_show(E.b_open_file, !E.chosen);
    sx_widget_show(E.last_label, !E.chosen && E.n_last + (*E.last_root != 0) > 0);
    sx_widget_show(E.b_reopen, !E.chosen && E.n_last + (*E.last_root != 0) > 0);
    sx_window_relayout(E.win);
}

static void status(const char *msg)
{
    static char last[PATH_MAX + 200];
    if (msg)
        snprintf(last, sizeof last, "%s", msg);
    char t[PATH_MAX + 400];
    if (E.n_doc) {
        /* what just happened first (Saved, Couldn't save, close again …), the path last: a long
         * one is what gets cut, never the message ("slynxedit cannot save, cannot close") */
        int l, c;
        sx_code_cursor(E.doc[E.cur].code, &l, &c);
        const char *home = getenv("HOME"), *p = E.doc[E.cur].path;
        char shown[PATH_MAX + 2];
        size_t hl = home ? strlen(home) : 0;
        if (hl > 1 && !strncmp(p, home, hl) && p[hl] == '/')
            snprintf(shown, sizeof shown, "~%s", p + hl);
        else
            snprintf(shown, sizeof shown, "%s", p);
        snprintf(t, sizeof t, _("%.300s%sline %d, column %d of %d%s   ·   %.2000s"), last, *last ? "   ·   " : "", l, c,
                 sx_code_lines(E.doc[E.cur].code), sx_code_modified(E.doc[E.cur].code) ? _("   ·   not saved") : "",
                 shown);
    } else {
        snprintf(t, sizeof t, "%s", *last ? last : E.chosen ? _("Open a file on the left.") : _("Open a folder to work in, or a file (Ctrl+O)."));
    }
    sx_label_set(E.status, t);
    if (msg)
        last[0] = msg[0] ? last[0] : 0;
}

static void show_doc(int i)
{
    if (i < 0 || i >= E.n_doc)
        return;
    if (E.split && i != E.left && i != E.right) {   /* into the half that has the keyboard */
        if (E.cur == E.right)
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
    if (!E.split && E.n_doc < 2) {
        status(_("Open a second file first: then they go side by side."));
        return;
    }
    E.split = !E.split;
    if (E.split) {
        E.left = E.cur;
        E.right = E.cur > 0 ? E.cur - 1 : E.cur + 1;
    }
    sx_button_set_text(E.b_split, E.split ? _("One") : _("Split"));
    show_doc(E.cur);
}

static void on_split(SxWidget *w, void *d)
{
    (void) w; (void) d;
    toggle_split();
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
    return f && (f == E.side || f == E.folder || f == E.b_open || f == E.b_open_dir || f == E.b_open_file ||
                 f == E.b_reopen);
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
        E.side_from = E.side_shut ? 0 : sx_px(a, E.side_w);
        E.side_was = E.side_w;
        return;
    }
    int px = E.side_from + moved, most = E.win->w - sx_px(a, 300);
    if (px < sx_px(a, SIDE_SHUT)) {     /* nearly shut: shut, and it opens again as wide as before */
        E.side_shut = 1;
        E.side_w = E.side_was;
    } else {
        E.side_shut = 0;
        if (px > most)
            px = most;
        if (px < sx_px(a, SIDE_MIN))
            px = sx_px(a, SIDE_MIN);
        E.side_w = (int) (px / a->scale + 0.5);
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
    d->code = sx_code_new(E.win);
    setup_code(d->code);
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
    char was[PATH_MAX];
    snprintf(was, sizeof was, "%s", d->path);
    snprintf(d->path, sizeof d->path, "%s", path);
    if (save_doc(E.cur)) {
        if (!d->hand_lang)
            sx_code_lang(d->code, path);    /* colours for its (new) kind, unless chosen by hand */
        bar_show(0);
        fill_tree();
        save_state();
    } else {
        snprintf(d->path, sizeof d->path, "%s", was);
    }
}

/* Close asks on the button itself (a message alone went unseen): "Close without saving?" */
static void close_now(int i);

static char ASKING[PATH_MAX];               /* the file the question is about (tabs move meanwhile) */

static int doc_of(const char *path)
{
    for (int i = 0; i < E.n_doc; i++)
        if (!strcmp(E.doc[i].path, path))
            return i;
    return -1;
}

static void close_answer(int button, void *data)
{
    (void) data;
    E.closing_armed = 0;
    int i = *ASKING ? doc_of(ASKING) : E.cur;
    if (i < 0 || i >= E.n_doc)
        return;
    if (button == 1)                        /* Close without saving */
        close_now(i);
    else if (button == 2 && save_doc(i))    /* Save (a new file: asks where first, stays open) */
        close_now(i);
}

/* a tab's ×, Ctrl+W, a middle click: closed, or asked first when it isn't saved */
static void close_doc(int i)
{
    if (i < 0 || i >= E.n_doc)
        return;
    if (sx_code_modified(E.doc[i].code)) {
        if (E.closing_armed)
            return;                         /* asked already */
        E.closing_armed = 1;
        snprintf(ASKING, sizeof ASKING, "%s", E.doc[i].path);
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
    sx_widget_destroy(E.doc[i].code);
    memmove(&E.doc[i], &E.doc[i + 1], sizeof E.doc[0] * (size_t) (E.n_doc - i - 1));
    E.n_doc--;
    if (E.split) {                      /* the halves: their files moved up by one; a closed one's half gets another */
        int other = i == E.left ? E.right : i == E.right ? E.left : -1;
        if (E.left > i)
            E.left--;
        if (E.right > i)
            E.right--;
        if (other > i)
            other--;
        if (E.n_doc < 2) {
            E.split = 0;
        } else if (other >= 0) {
            int pick = 0;
            while (pick == other && pick < E.n_doc - 1)
                pick++;
            if (i == E.left || E.left == other)
                E.left = other, E.right = pick;
            else
                E.right = pick;
            if (E.left == E.right)
                E.right = (E.left + 1) % E.n_doc;
        }
    }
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
static void bar_show(int what)
{
    E.bar = what;
    E.save_armed[0] = 0;
    sx_widget_show(E.bar_entry, what != 0);
    sx_widget_show(E.bar_label, what != 0);
    sx_widget_show(E.rep_label, what == 4);
    sx_widget_show(E.rep_entry, what == 4);
    sx_widget_show(E.b_rep, what == 4);
    sx_widget_show(E.b_all, what == 4);
    sx_widget_show(E.b_bar_x, what != 0);
    if (what) {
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

static void hit_line(char *l)
{
    if (E.n_hits >= MAX_HITS)
        return;
    char *c1 = strchr(l, ':'), *c2 = c1 ? strchr(c1 + 1, ':') : NULL;  /* path:line:text */
    if (!c2)
        return;
    *c1 = 0;
    *c2 = 0;
    E.hit_path = realloc(E.hit_path, sizeof *E.hit_path * (size_t) (E.n_hits + 1));
    E.hit_rows = realloc(E.hit_rows, sizeof *E.hit_rows * (size_t) (E.n_hits + 1));
    E.hit_line = realloc(E.hit_line, sizeof *E.hit_line * (size_t) (E.n_hits + 1));
    E.hit_path[E.n_hits] = strdup(l);
    E.hit_line[E.n_hits] = atoi(c1 + 1);
    const char *rel = l;                /* the path from the folder on the left */
    size_t rl = strlen(E.root);
    if (rl && !strncmp(l, E.root, rl) && l[rl] == '/')
        rel = l + rl + 1;
    char *t = c2 + 1;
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
    hits_clear();
    snprintf(E.hits_for, sizeof E.hits_for, "%s", text);
    E.hits_len = 0;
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
        /* text files only (-I), not in .git and the like; a fixed string, case as typed */
        execlp("grep", "grep", "-rnIF", "--exclude-dir=.git", "--exclude-dir=node_modules", "--exclude-dir=build",
               "-m", "50", "--", text, E.root, (char *) NULL);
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
    for (int k = 0; k < E.n_doc; k++)
        if (!strcmp(E.doc[k].path, E.hit_path[i]))
            at = k;
    if (at < 0 && open_file(E.hit_path[i]))
        at = E.n_doc - 1;
    if (at < 0)
        return;
    show_doc(at);
    sx_code_goto(E.doc[at].code, E.hit_line[i]);
    sx_code_find(E.doc[at].code, E.hits_for, 0);   /* the text itself, selected */
    sx_window_focus(E.win, w);          /* the list keeps the keys: ↓ to the next hit */
}

static void bar_go(int back)
{
    if (!E.n_doc && E.bar != 5)
        return;
    const char *t = sx_entry_get(E.bar_entry);
    if (E.bar == 1) {
        if (!sx_code_find(E.doc[E.cur].code, t, back))
            status(_("Not found."));
        else
            status("");
    } else if (E.bar == 2) {
        sx_code_goto(E.doc[E.cur].code, atoi(t));
        bar_show(0);
    } else if (E.bar == 3) {
        save_as(t);
    } else if (E.bar == 5) {
        search_folder(t);
        bar_show(0);
        if (E.hits_shown)
            sx_window_focus(E.win, E.hits);
    } else if (E.bar == 4) {                /* Enter in the find field: the next one */
        if (!sx_code_find(E.doc[E.cur].code, t, back))
            status(_("Not found."));
        else
            status("");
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
    if (!E.n_doc || !*sx_entry_get(E.bar_entry))
        return;
    if (!sx_code_replace(E.doc[E.cur].code, sx_entry_get(E.bar_entry), sx_entry_get(E.rep_entry)))
        status(_("Not found here: Replace again takes the next one."));
}

static void on_replace_all(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (!E.n_doc || !*sx_entry_get(E.bar_entry))
        return;
    int n = sx_code_replace_all(E.doc[E.cur].code, sx_entry_get(E.bar_entry), sx_entry_get(E.rep_entry));
    char m[64];
    snprintf(m, sizeof m, n ? ngettext("%d replaced (Ctrl+Z takes them all back).", "%d replaced (Ctrl+Z takes them all back).",
                                        (unsigned long) n) : _("Not found."), n);
    status(m);
}

/* ---- the folder on the left ---- */
static void on_side(SxWidget *w, void *d)
{
    (void) d;
    int i = sx_list_get(w);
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

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w; (void) d;
    int ctrl = state & ControlMask, shift = state & ShiftMask;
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
    if (ks == XK_F10 && !ctrl && !(state & ShiftMask)) {   /* long lines wrap, or scroll sideways (as Kate) */
        E.wrap = !E.wrap;
        for (int i = 0; i < E.n_doc; i++)
            sx_code_wrap(E.doc[i].code, E.wrap);
        status(E.wrap ? _("Long lines wrap (F10: they don't).") : _("Long lines go on to the right (F10: they wrap)."));
        return 1;
    }
    if (ctrl && !shift && (ks == XK_b || ks == XK_B)) {     /* the left side shut, or open again */
        side_toggle(NULL, NULL);
        return 1;
    }
    if (ks == XK_F4 && !ctrl) {             /* a terminal under the file */
        toggle_terminal();
        return 1;
    }
    if (ctrl && ks == XK_comma) {           /* Ctrl+, : its settings, in slynxsys (no menu of its own) */
        char *argv[] = { "slynxsys", "--page", "desktop/programs/slynxedit", NULL };
        sx_spawn(argv, NULL);
        return 1;
    }
    if (!ctrl)
        return 0;
    switch (ks) {
    case XK_s:
    case XK_S:
        if (E.n_doc && shift)               /* Ctrl+Shift+S: save as, millerSX chooses where */
            sx_in_path("millersx") ? pick("save") : bar_show(3);
        else if (E.n_doc)
            save_doc(E.cur);
        return 1;
    case XK_n:
    case XK_N:
        new_doc();
        return 1;
    case XK_o:
    case XK_O:
        pick("file");
        return 1;
    case XK_backslash:                  /* two files side by side, or one again */
        toggle_split();
        return 1;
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
    case XK_h:
    case XK_H:
        if (E.n_doc)
            bar_show(4);
        return 1;
    case XK_f:
    case XK_F:
        bar_show(shift ? 5 : 1);            /* Ctrl+Shift+F: the whole folder */
        return 1;
    case XK_g:
    case XK_G:
        bar_show(2);
        return 1;
    case XK_r:
    case XK_R:
        on_reload(NULL, NULL);
        return 1;
    case XK_w:
    case XK_W:
        if (E.n_doc)
            close_doc(E.cur);
        return 1;
    case XK_Tab:
    case XK_ISO_Left_Tab:
        if (E.n_doc > 1)
            show_doc((E.cur + (shift || ks == XK_ISO_Left_Tab ? E.n_doc - 1 : 1)) % E.n_doc);
        return 1;
    }
    return 0;
}

static void quit_answer(int button, void *data)
{
    (void) data;
    E.closing_armed = 0;
    if (button == 2)                        /* Save all: those that can be (a new one asks where) */
        for (int i = 0; i < E.n_doc; i++)
            if (sx_code_modified(E.doc[i].code) && !save_doc(i))
                return;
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
        unsaved += sx_code_modified(E.doc[i].code);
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
static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_px(a, 8), ch = sx_control_height(a), sw, sh;
    /* the left side: as wide as you dragged it (never so wide the files get less than 300 px);
     * shut, its parts lie out of sight and only the grip is left, at the window's edge */
    int side = sx_px(a, E.side_w), most = w->w - sx_px(a, 300), gw = sx_px(a, 8);
    if (side > most)
        side = most > sx_px(a, SIDE_MIN) ? most : sx_px(a, SIDE_MIN);
    int lx = E.side_shut ? -side - sx_px(a, 2000) : 0;
    int edge = E.side_shut ? 0 : side;
    sx_widget_place(E.grip, edge, 0, gw, w->h);
    E.side_x = edge + gw;
    int x = E.side_x + 1, right = w->w;
    int ow, oh, lw, lh;
    sx_widget_size(E.b_open, &ow, &oh);
    sx_widget_place(E.b_open, lx + side - pad - ow, pad, ow, ch);
    sx_widget_size(E.folder, &lw, &lh);
    sx_widget_place(E.folder, lx + pad, pad + (ch - lh) / 2, side - 3 * pad - ow, lh);
    sx_widget_place(E.side, lx, ch + 2 * pad, side, w->h - ch - 2 * pad);
    int bw0 = side - 4 * pad;               /* nothing chosen: two big buttons, up the middle */
    sx_widget_place(E.b_open_dir, lx + 2 * pad, w->h / 3, bw0, ch + pad);
    sx_widget_place(E.b_open_file, lx + 2 * pad, w->h / 3 + ch + 2 * pad, bw0, ch + pad);
    int lly = w->h / 3 + 2 * (ch + 2 * pad) + 2 * pad, llh = sx_para_height(E.last_label, bw0);
    sx_widget_place(E.last_label, lx + 2 * pad, lly, bw0, llh);  /* last time's, and Reopen */
    sx_widget_place(E.b_reopen, lx + 2 * pad, lly + llh + pad, bw0, ch + pad);
    int y = 0;
    /* Save, Reload, Close on the right of the tabs */
    int bx = right - pad, bw;
    SxWidget *btn[] = { E.b_split, E.b_reload, E.b_save };
    if (E.n_doc)
        for (int i = 0; i < 3; i++) {
            sx_widget_size(btn[i], &bw, &sh);
            bx -= bw;
            sx_widget_place(btn[i], bx, pad / 2, bw, ch);
            bx -= pad / 2;
        }
    if (E.tabs) {
        sx_widget_size(E.tabs, &sw, &sh);
        sx_widget_place(E.tabs, x + pad, pad / 2, bx - x - 2 * pad, sh);
        y = (sh > ch ? sh : ch) + pad;
    }
    sx_widget_size(E.status, &sw, &sh);
    int bottom = w->h - sh - pad;
    sx_widget_place(E.status, x + pad, bottom + pad / 2, right - x - 2 * pad, sh);
    if (E.bar) {
        int lw, lh2, xw, xh;
        sx_widget_size(E.bar_label, &lw, &lh2);
        bottom -= ch + pad;
        sx_widget_size(E.b_bar_x, &xw, &xh);     /* the × at the right end; the rest left of it */
        sx_widget_place(E.b_bar_x, right - pad - ch, bottom, ch, ch);
        int right_bar = right - 2 * pad - ch;
        (void) xw, (void) xh;
        sx_widget_place(E.bar_label, x + pad, bottom + (ch - lh2) / 2, lw, lh2);
        int ew = E.bar == 3 ? sx_px(a, 640) : sx_px(a, 300);
        int rw = 0, rh = 0, rb = 0, ab = 0, bh2;
        if (E.bar == 4) {                   /* both fields share what the labels and buttons leave */
            sx_widget_size(E.rep_label, &rw, &rh);
            sx_widget_size(E.b_rep, &rb, &bh2);
            sx_widget_size(E.b_all, &ab, &bh2);
            int room = (right_bar - x) - lw - rw - rb - ab - 7 * pad;
            ew = room / 2 < sx_px(a, 300) ? room / 2 : sx_px(a, 300);
            if (ew < sx_px(a, 80))
                ew = sx_px(a, 80);
        }
        if (x + 2 * pad + lw + ew > right_bar - pad)    /* save as: never past the window (nor the ×) */
            ew = right_bar - pad - x - 2 * pad - lw;
        int bx2 = x + 2 * pad + lw + ew + 2 * pad;
        sx_widget_place(E.bar_entry, x + 2 * pad + lw, bottom, ew, ch);
        if (E.bar == 4) {                   /* Replace with [ ] Replace All */
            int bw2;
            sx_widget_place(E.rep_label, bx2, bottom + (ch - rh) / 2, rw, rh);
            bx2 += rw + pad;
            sx_widget_place(E.rep_entry, bx2, bottom, ew, ch);
            bx2 += ew + pad;
            sx_widget_size(E.b_rep, &bw2, &bh2);
            sx_widget_place(E.b_rep, bx2, bottom, bw2, ch);
            bx2 += bw2 + pad / 2;
            sx_widget_size(E.b_all, &bw2, &bh2);
            sx_widget_place(E.b_all, bx2, bottom, bw2, ch);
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
        E.split_y = y, E.split_h = bottom - y;
    } else {
        for (int i = 0; i < E.n_doc; i++)
            sx_widget_place(E.doc[i].code, x, y, right - x, bottom - y);
    }
}

static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    SxTheme *t = &w->app->theme;
    sx_fill(c, &t->bg, 0, 0, w->w, w->h);
    sx_fill(c, &t->border, E.side_x, 0, 1, w->h);     /* between the side (and its grip) and the files */
    if (E.split)                        /* between the two halves */
        sx_fill(c, &t->border, E.split_x - 1, E.split_y, 2, E.split_h);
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

int main(int argc, char **argv)
{
    SxApp *a = sx_open();
    if (!a) {
        fprintf(stderr, "slynxedit: no X display\n");
        return 1;
    }
    E.app = a;
    E.side_w = SIDE_W;
    load_side();
    read_settings();
    a->on_settings = settings_saved;
    E.win = sx_window_new(a, _("slynxedit"), 1200, 800, 600, 400, paint, NULL, NULL);
    sx_window_main(E.win);
    E.win->on_key = on_key;
    E.win->on_close = on_close;
    E.folder = sx_label_new(E.win, "", SX_LABEL_BOLD);
    E.b_open = sx_button_new(E.win, _("Open…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_open, on_open, "any");
    E.b_open_dir = sx_button_new(E.win, _("Open a folder…"), SX_BUTTON_ACCENT);
    E.b_open_file = sx_button_new(E.win, _("Open a file…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_open_dir, on_open, "folder");
    sx_widget_on_change(E.b_open_file, on_open, "file");
    E.last_label = sx_para_new(E.win, "", SX_LABEL_DIM);
    E.b_reopen = sx_button_new(E.win, _("Reopen"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_reopen, on_reopen, NULL);
    E.b_save = sx_button_new(E.win, _("Save"), SX_BUTTON_ACCENT);
    E.b_reload = sx_button_new(E.win, _("Reload"), SX_BUTTON_NORMAL);
    E.b_split = sx_button_new(E.win, _("Split"), SX_BUTTON_NORMAL);
    sx_widget_on_change(E.b_split, on_split, NULL);
    E.win->on_focus = on_focus;
    sx_widget_on_change(E.b_save, on_save, NULL);
    sx_widget_on_change(E.b_reload, on_reload, NULL);
    E.hits = sx_list_new(E.win, NULL, 0, -1);
    sx_widget_on_change(E.hits, on_hit, NULL);
    sx_widget_show(E.hits, 0);
    E.hits_fd = -1;
    E.side = sx_list_new(E.win, NULL, 0, -1);
    sx_widget_on_change(E.side, on_side, NULL);
    sx_list_on_menu(E.side, on_tree_menu, NULL);
    E.grip = sx_grip_new(E.win, 1);
    sx_grip_on_drag(E.grip, side_drag, NULL);
    sx_grip_on_double(E.grip, side_toggle, NULL);
    sx_widget_tip(E.grip, _("Drag: wider or narrower. Double click or Ctrl+B: hide or show"));
    E.status = sx_label_new(E.win, "", SX_LABEL_DIM);
    E.bar_label = sx_label_new(E.win, _("Find"), SX_LABEL_NORMAL);
    E.bar_entry = sx_entry_new(E.win, "", "");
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
    if (argc < 2) {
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
            if (E.n_last || *E.last_root) {
                char where[PATH_MAX + 64], txt[2 * PATH_MAX + 256];
                const char *base = strrchr(E.last_root, '/');     /* the folder's name: the panel is narrow */
                snprintf(where, sizeof where, "%s", base && base[1] ? base + 1 : E.last_root);
                if (*where)
                    snprintf(txt, sizeof txt, ngettext("Last time: %s%s%d file", "Last time: %s%s%d files",
                                                       (unsigned long) E.n_last), where, E.n_last ? ", " : "", E.n_last);
                else
                    snprintf(txt, sizeof txt, ngettext("Last time: %d file", "Last time: %d files",
                                                       (unsigned long) E.n_last), E.n_last);
                if (*where && !E.n_last)
                    snprintf(txt, sizeof txt, _("Last time: %s"), where);
                sx_para_set(E.last_label, txt);
            }
        }
    }
    if (E.chosen)
        folder_label();
    for (int i = 0; i < n_files; i++)
        open_file(files[i]);
    if (current >= 0)
        show_doc(current);
    if (!E.n_doc && !n_files && !E.chosen)
        new_doc();                          /* nothing to open: write at once */
    fill_tree();
    fill_tabs();
    set_title();
    status("");
    sx_after(a, 1000, watch, NULL);
    if (!E.chosen && !E.n_doc)
        sx_window_focus(E.win, E.b_open_dir);
    else if (E.n_doc && !E.chosen && E.cur >= 0)
        sx_window_focus(E.win, E.doc[E.cur].code);     /* the new document: type straight away */
    sx_window_relayout(E.win);
    sx_main(a);
    if (E.term_pid > 0)                     /* its terminal ends with it */
        kill(E.term_pid, SIGTERM);
    sx_close(a);
    return 0;
}
