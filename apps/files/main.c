/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* millerSX: the slynx file manager, Miller columns on libslynx (millerX's way, without GTK).
 *
 * Every folder from / down to where you are sits in its own column; what's picked in the last one
 * is previewed on the right (preview.c). The columns follow changes on the disk (inotify).
 * Its settings: ~/.config/slynx/miller, set in slynxsys → Programs → millerSX (no window of its own).
 *
 * Along the top: Up, Home, the root, Bookmarks (and the trash: places.c, trash.c), the location (type a path, Enter), Search, the menu.
 * More columns than fit: the older ones scroll off to the left (the bar under them, Shift+wheel,
 * the wheel's sideways tilt); picking something brings the newest back.
 *
 *   millerSX [FOLDER | FILE]     opens there (a file: picked in its folder); nothing: your home
 *   millerSX --choose file|folder|any [FOLDER]   --choose save NAME [FOLDER]
 *                                   choosing for another program (slynxedit's Open…): a bar at the
 *                                   bottom, Cancel / Open; a file opened (double click, Enter)
 *                                   is the choice. The path goes to stdout; nothing when cancelled
 *
 *   ← →, Backspace, Alt+↑       the column before / the next one, up one level
 *   ↑ ↓, PgUp PgDn, Home End     move in the column
 *   Enter, double click         a folder: into it; a file: open it (xdg-open)
 *   Space, Insert               mark this one (or not any more), one down; these marks stay while moving in the
 *                                column, as in mc: what is done is done to them, not to the row the keyboard is on
 *   + - *                       mark by name (*.jpg), unmark by name, turn the marks round
 *   typing                      jump to the name starting so (again: the next one)
 *   Ctrl+H hidden files   F5 reload   Ctrl+N, middle click on a folder: a new window
 *   Alt+Home your home   Alt+/, the / button: Computer (disks, sticks, shares: computer.c)
 *   Ctrl+W, Ctrl+Q close
 *   Ctrl+L type a location   Ctrl+F search here (search.c)   Ctrl+D bookmark this folder (places.c)
 *   (ops.c: copy, cut, paste, trash, delete, rename, new folder) */
#define _GNU_SOURCE
#include "files.h"
#include "tiles.h"
#include "ops.h"
#include "trust.h"
#include "actions.h"
#include <math.h>
#include <dirent.h>
#include <errno.h>
#include <fnmatch.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/inotify.h>
#include <sys/statvfs.h>
#include <sys/time.h>
#include <unistd.h>
#include <X11/keysym.h>
#include <X11/cursorfont.h>

#define MAXCOL 64

/* choosing for another program (--choose): what is asked for */
enum { CH_NONE, CH_FILE, CH_FOLDER, CH_ANY, CH_SAVE };
static int CHOOSE;
static SxWidget *CH_NAME;               /* choosing where to save: the file's name */

typedef struct {
    char *name;
    int dir, link;
    int dead;                       /* a link to nothing (its target gone or moved): greyed (brobr) */
    int mark;                       /* one of several picked (Ctrl/Shift+click, Ctrl+A, Space) */
    int was;                        /* Shift+arrows: marked before the range began */
    off_t size;
    time_t mtime;
    Disk *disk;                     /* in the Computer column (its path is ""): the disk, else NULL */
    TrashItem *ti;                  /* in the trash column (its path is TRASH_COL): what it was, else NULL */
    char git;                       /* Git colours: 0, 1 new (green), 2 changed (red) */
} Ent;

#define TRASH_COL "trash:"
static int TRASH_SORT = TRASH_NAME;     /* the trash's order: TRASH_NEWEST … (millerX: the name first) */
static int TRASHWIN;                    /* millersx --trash: the trash in a window of its own */
static SxWidget *T_LABEL, *T_SORT[4], *T_EMPTY;

/* a column that isn't a folder: Computer (""), the trash; its names are full paths */
static int virtual_col(const char *path)
{
    return !*path || !strcmp(path, TRASH_COL);
}

typedef struct {
    SxWidget base;
    char path[PATH_MAX];
    Ent *e;
    int n, sel, top;
    int wd;                         /* its inotify watch, -1 none */
    int dirty;                      /* changed on the disk: read again soon */
    struct timeval last_click;
    int last_row;
    int sizing, size_from_w;        /* its right edge is being dragged */
    int follow;                     /* the view keeps the picked row in sight (0: scrolled by hand) */
    int vgrab;                      /* its scroll bar is being dragged: where in the thumb, -1 not */
    struct timeval edge_click;
    int pressed, press_row, press_x, press_y;   /* button 1 down on a row: a drag may start */
    int left_wait;                  /* Unleashed: a left press on an unselected row; a click on release */
    int git_fd;                     /* Git colours: the status child's pipe (-1: none running) */
    pid_t git_pid;
    char *git_buf;
    size_t git_len;
    int press_keep;                 /* it was on a marked one: the marks stay if it becomes a drag */
    int anchor;                     /* Shift+arrows: where the range began (-1: not yet) */
    int sel_mode;                   /* 1: rubber-band from empty space; 2: Shift+drag range */
    int sel_active;                 /* 1: past the 6 pt threshold */
    int sel_add;                    /* 1: Ctrl held at press (add to previous marks) */
    int sel_x0, sel_y0, sel_x1, sel_y1; /* rubber-band corners in content coordinates */
} Col;

static struct {
    SxApp *app;
    SxWindow *win;
    Col *col[MAXCOL];
    int n, ac;                      /* the columns; the one the keyboard is in */
    int xoff;                       /* pixels the columns are scrolled to the left */
    int total, area;                /* all columns' width; how much of it is shown */
    int scrolled;                   /* scrolled by hand: layout leaves xoff as it is */
    struct { char *path; int w; } widths[256];   /* folders whose column was dragged wider/narrower */
    int n_widths;
    SxWidget *up, *home, *root, *marks, *where, *find, *menu, *preview, *status, *hbar;
    SxWidget *trash;                /* the toolbar's trash (slynxsys → millerSX → Trash; brobr) */
    int trash_wd, trash_timer;      /* the home trash watched for it; one look after many changes */
    char trash_icon[32], trash_tip[96];
    SxWidget *jobbar, *jobcancel;   /* a copy, a move … running: how far, and Cancel (ops.c) */
    int folded;                     /* F9: the columns left of the keyboard's folded into a strip */
    SxWidget *strip;                /* that strip in front of the columns ("‹ 5"); a click unfolds */
    SxWidget *foldbtn;              /* the toolbar's toggle for the same, between Search and Menu: lit while folded */
    int hidden, folders_first;
    int ino;                        /* inotify */
    int reload_timer, message_timer;
    char typed[64];
    struct timeval typed_at;
    const char *argv0;
} M;

static int folded_n(void);           /* F9's fold (below the columns bar) */
static void fold(int on);

/* ---- settings: its own file (~/.config/slynx/miller), set in slynxsys → Programs → millerSX ---- */
MillerSettings SET = { .column_width = 172, .thumbs = 0, .sizes = 1, .tile = 150, .names = 1, .ffmpeg = 1, .pdftoppm = 1,
                       .folder_details = 0, .trash_button = 1, .trash_bookmark = 1, .trash_cat = 1 };

static int TILE_SAVED;                  /* we hear that ourselves too: nothing to do then (settings_saved) */

void files_tile_save(void)
{
    char v[16];
    snprintf(v, sizeof v, "%d", SET.tile);
    sx_setting_put("miller", "thumbnail-size-pt", v);
    sx_setting_put("miller", "thumbnail-size", TILES[tile_nearest(SET.tile)].name);
    TILE_SAVED = sx_settings_save(M.app, "miller");
}

static void read_settings(void)
{
    M.hidden = sx_setting_bool("miller", "hidden", 0);
    M.folders_first = sx_setting_bool("miller", "folders-first", 1);
    SET.column_width = sx_setting_int("miller", "column-width-pt", (int) lround(sx_setting_int("miller", "column-width", 230, 120, 600) * 0.75), 90, 450);     /* (px until 0.5.4) */
    const char *th = sx_setting_get("miller", "thumbnails"), *sz = sx_setting_get("miller", "thumbnail-size");
    SET.thumbs = th && !strcmp(th, "never") ? 2 : th && !strcmp(th, "always") ? 0 : 1;   /* millerX: local */
    const char *fz = sx_setting_get("miller", "folder-sizes");
    SET.sizes = fz && !strcmp(fz, "never") ? 2 : fz && !strcmp(fz, "always") ? 0 : 1;   /* not on network disks */
    int size = tile_named(sz);
    int zoom = sx_setting_int("miller", "thumbnail-size-pt", 0, 1, 1000);  /* Ctrl+wheel; another size chosen since: that one */
    SET.tile_zoomed = zoom && tile_nearest(zoom) == size;
    SET.tile = SET.tile_zoomed ? zoom : TILES[size].pt;
    SET.names = sx_setting_bool("miller", "thumbnail-names", 1);
    SET.folder_details = sx_setting_bool("miller", "folder-details", 0);
    SET.trash_button = sx_setting_bool("miller", "trash-button", 1);
    SET.trash_bookmark = sx_setting_bool("miller", "trash-bookmark", 1);
    const char *ti = sx_setting_get("miller", "trash-icon");
    SET.trash_cat = !ti || strcmp(ti, "bin");    /* the cat unless asked for the bin */
    SET.ffmpeg = sx_setting_bool("miller", "use-ffmpeg", 1);
    SET.pdftoppm = sx_setting_bool("miller", "use-pdftoppm", 1);
    sx_pic_helpers(SET.ffmpeg, SET.pdftoppm);  /* the picture reader (libslynx) may use them */
    sx_pic_blender(sx_setting_bool("miller", "use-blender", 1));
    {   /* Recognise files: by name (as other file managers), or by content too (millerX 0.8.6) */
        const char *r = sx_setting_get("miller", "recognise");
        sx_mime_content(r && !strcmp(r, "content"));
    }
}

/* ---- the toolbar's trash (brobr, LQ: one click away, not only among the bookmarks): a click opens
 * it in its own window, a right click offers Empty trash…; its icon follows the trash: a cat asleep
 * while it's empty, being sick when it's full (or the bin, slynxsys → millerSX → Trash) ---- */
static void trash_button_update(void)
{
    if (!M.trash)
        return;
    int show = SET.trash_button && !TRASHWIN && !CHOOSE;
    if (M.trash->visible != show) {
        sx_widget_show(M.trash, show);
        sx_window_relayout(M.win);
    }
    if (!show)
        return;
    int n = trash_count();
    char icon[32], tip[96];
    snprintf(icon, sizeof icon, "%s", SET.trash_cat ? (n ? "fun-puking-cat" : "fun-lying-cat")
                                                    : (n ? "user-trash-full" : "user-trash"));
    if (n)
        snprintf(tip, sizeof tip, ngettext("Trash: %d item (right click: Empty trash…)",
                                           "Trash: %d items (right click: Empty trash…)", (unsigned long) n), n);
    else
        snprintf(tip, sizeof tip, "%s", _("Trash: empty"));
    if (strcmp(icon, M.trash_icon) || strcmp(tip, M.trash_tip)) {
        snprintf(M.trash_icon, sizeof M.trash_icon, "%s", icon);
        snprintf(M.trash_tip, sizeof M.trash_tip, "%s", tip);
        sx_button_icon_fill(M.trash, SET.trash_cat);   /* the cats are wide: as big as the button lets them */
        sx_button_set_icon(M.trash, icon, tip);
    }
}

static void trash_look(SxApp *a, void *d)
{
    (void) a; (void) d;
    M.trash_timer = 0;
    trash_button_update();
}

static void on_trash_button(SxWidget *w, void *d)
{
    (void) w; (void) d;
    trash_open(M.app);
}

static void trash_button_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    if (d)
        trash_empty();
    else
        trash_open(M.app);
}

static void trash_button_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static void on_trash_button_menu(SxWidget *w, void *d)
{
    (void) w; (void) d;
    SxMenu *m = sx_menu_new(M.app);
    sx_menu_add(m, _("Open the trash"), trash_button_do, NULL);
    sx_menu_add(m, _("Empty trash…"), trash_button_do, (void *) 1);
    if (!trash_count())
        sx_menu_disable(m, 1);
    sx_menu_on_done(m, trash_button_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* its settings were saved (slynxsys Apply): taken over at once; hidden files as now (Ctrl+H) */
static void settings_saved(SxApp *a, const char *prog, void *d)
{
    (void) a; (void) d;
    if (strcmp(prog, "miller"))
        return;
    if (TILE_SAVED) {
        TILE_SAVED = 0;
        return;
    }
    int hidden = M.hidden;              /* hidden files: as they are now (Ctrl+H), not as they start */
    int first = M.folders_first;
    MillerSettings was = SET;
    read_settings();
    M.hidden = hidden;
    MillerSettings now = SET;
    now.tile = was.tile, now.tile_zoomed = was.tile_zoomed;
    if ((SET.tile != was.tile || SET.tile_zoomed != was.tile_zoomed) && first == M.folders_first && !memcmp(&now, &was, sizeof now)) {
        preview_zoomed(M.preview);      /* only the pictures' size (Ctrl+wheel in another window) */
        return;
    }
    files_reload_all();                 /* the order, the column widths */
    char p[PATH_MAX];
    files_selected_path(p, sizeof p);
    preview_show(M.preview, p);         /* the gallery: its size, names, thumbnails */
    M.trash_icon[0] = 0;                /* the cat or the bin, shown or not: looked at again */
    trash_button_update();
    sx_window_relayout(M.win);
}

/* ---- Clicks and drags (slynxsys → Programs → millerSX): Classic or Unleashed (millerX 0.9.0) ----
 * Classic: a right click selects (and opens) what it is on, a drag carries the selection.
 * Unleashed: a right click on something not selected only holds it (bold, underlined): its menu acts
 * on it and the columns stay; a drag carries what it picked up without selecting it; a folder held
 * still under a drag opens. "As touch mode" (the default): Classic with touch mode (a finger has no
 * hover, a long press is the right click), Unleashed with the mouse. */
static int unleashed(void)
{
    const char *v = sx_setting_get("miller", "clicks");
    if (v && !strcmp(v, "classic"))
        return 0;
    if (v && !strcmp(v, "unleashed"))
        return 1;
    return !sx_setting_bool("touch", "mode", 0);
}

/* the held one: while its menu is open the selection helpers answer with it, and only it */
static struct {
    void *col;                          /* its column (Col *), NULL: nothing held */
    int row, dir;
    char path[PATH_MAX];
} HELD;

static void held_clear(void);
static void hold(Col *c, int row);
static int DRAG_FROM = -1;              /* the column a drag from this window started in, -1: none */
static char *const *DRAGGING;           /* what a drag from this window carries (DRAG_FROM >= 0) */
static int NDRAGGING;
/* where files dragged over us would land, framed in the accent: a folder's row (row), or the column's
 * folder (row -1); col NULL: nowhere */
static struct {
    void *col;
    int row;
} DROPHL = { NULL, -1 };

/* ---- paths ---- */
static void join(char *out, size_t n, const char *dir, const char *name)
{
    int fits = virtual_col(dir)         /* Computer, the trash: their names are full paths already */
                   ? sx_fitsn(out, n, "%s", name)
                   : sx_fitsn(out, n, "%s%s%s", dir, strcmp(dir, "/") ? "/" : "", name);
    if (!fits)
        *out = 0;                       /* too long: no path at all, never a cut one (another file) */
}

void files_selected_path(char *out, size_t n)
{
    if (HELD.col) {                     /* a held one's menu: it */
        snprintf(out, n, "%s", HELD.path);
        return;
    }
    Col *c = M.col[M.ac];
    if (c->sel >= 0 && c->sel < c->n)
        join(out, n, c->path, c->e[c->sel].name);
    else
        snprintf(out, n, "%s", c->path);
}

/* how many are marked in the keyboard's column */
static int marked_count(void)
{
    if (HELD.col)                       /* a held one: alone */
        return 0;
    Col *c = M.col[M.ac];
    int n = 0;
    for (int i = 0; i < c->n; i++)
        n += c->e[i].mark;
    return n;
}

/* what the file operations act on: the marked ones, else the picked one, else the folder */
int files_selected_paths(char ***out)
{
    Col *c = M.col[M.ac];
    int n = 0;
    char **v = NULL;
    for (int i = 0; !HELD.col && i < c->n; i++)
        if (c->e[i].mark) {
            char p[PATH_MAX];
            join(p, sizeof p, c->path, c->e[i].name);
            if (!*p)
                continue;
            v = realloc(v, sizeof *v * (size_t) (n + 1));
            v[n++] = strdup(p);
        }
    if (!n) {
        char p[PATH_MAX];
        files_selected_path(p, sizeof p);
        v = malloc(sizeof *v);
        v[n++] = strdup(p);
    }
    *out = v;
    return n;
}

void files_free_paths(char **v, int n)
{
    for (int i = 0; i < n; i++)
        free(v[i]);
    free(v);
}

/* marks made with Space: they stay while the keyboard moves on in the column. The others (Ctrl/Shift+click,
 * Shift+arrows, Ctrl+A) go with the next arrow */
static int KEEP;

static int keeping(void)
{
    return KEEP && marked_count() > 0;
}

static void clear_marks(void)
{
    KEEP = 0;
    for (int k = 0; k < M.n; k++)
        for (int i = 0; i < M.col[k]->n; i++)
            if (M.col[k]->e[i].mark) {
                M.col[k]->e[i].mark = 0;
                sx_widget_redraw(&M.col[k]->base);
            }
}

int files_hidden_shown(void)
{
    return M.hidden;
}

void files_preview(const char *path)
{
    preview_show(M.preview, path);
}

int files_choosing(void)
{
    return CHOOSE != 0;
}

/* the preview's double click on a file: as a double click on it in its column */
static void open_path(const char *p);
static void choose_path(const char *p);
void files_open_path(const char *path)
{
    if (CHOOSE && CHOOSE != CH_FOLDER)
        choose_path(path);              /* choosing: that's the choice */
    else
        open_path(path);
}

void files_current_folder(char *out, size_t n)
{
    snprintf(out, n, "%s", M.col[M.ac]->path);
}

/* ---- column widths: dragged ones are kept for the folder while millerSX runs (as millerX) ---- */
static int default_width(void)
{
    return sx_pt(M.app, SET.column_width);  /* slynxsys → Programs → millerSX */
}

static int col_width(const char *path)
{
    for (int i = 0; i < M.n_widths; i++)
        if (!strcmp(M.widths[i].path, path))
            return M.widths[i].w;
    if (virtual_col(path))              /* Computer, the trash: a name and more side by side */
        return default_width() * 3 / 2;
    return default_width();
}

static void set_width(const char *path, int w)      /* 0: back to the default */
{
    for (int i = 0; i < M.n_widths; i++)
        if (!strcmp(M.widths[i].path, path)) {
            if (w) {
                M.widths[i].w = w;
            } else {
                free(M.widths[i].path);
                M.widths[i] = M.widths[--M.n_widths];
            }
            return;
        }
    if (w && M.n_widths < (int) (sizeof M.widths / sizeof M.widths[0])) {
        M.widths[M.n_widths].path = strdup(path);
        M.widths[M.n_widths++].w = w;
    }
}

/* ---- a column's contents ---- */
static FolderSort SORTING;              /* the folder being sorted now (qsort has no data pointer) */

static const char *ext_of(const char *name)
{
    const char *d = strrchr(name, '.');
    return d && d != name && d[1] ? d + 1 : "";
}

/* millerX's order: folders first (if set), then the field in its natural direction (newest,
 * largest first), turned round if reversed, then by name */
static int ent_cmp(const void *a, const void *b)
{
    const Ent *x = a, *y = b;
    if (M.folders_first && x->dir != y->dir)
        return y->dir - x->dir;
    int r = 0;
    switch (SORTING.by) {
    case SORT_DATE: r = x->mtime > y->mtime ? -1 : x->mtime < y->mtime; break;
    case SORT_SIZE: r = x->size > y->size ? -1 : x->size < y->size; break;
    case SORT_TYPE: r = strcasecmp(ext_of(x->name), ext_of(y->name)); break;
    default: r = nat_cmp(x->name, y->name); break;
    }
    if (SORTING.reverse)
        r = -r;
    return r ? r : nat_cmp(x->name, y->name);
}

static void free_ents(Col *c)
{
    for (int i = 0; i < c->n; i++) {
        free(c->e[i].name);
        free(c->e[i].disk);
        free(c->e[i].ti);
    }
    free(c->e);
    c->e = NULL;
    c->n = 0;
}

/* read the folder again; the picked name stays picked if it's still there */
static void load_now(Col *c);
static void git_start(Col *c);

/* a folder read (again): then its Git colours, asked in the background */
static void load(Col *c)
{
    load_now(c);
    if (*c->path && !virtual_col(c->path))
        git_start(c);
}

/* ---- Git colours: a child asks git (git.c), its answer colours the rows ---- */
static void git_stop(Col *c)
{
    if (c->git_fd < 0)
        return;
    sx_unwatch(M.app, c->git_fd);
    close(c->git_fd);
    c->git_fd = -1;
    if (c->git_pid > 0)
        kill(c->git_pid, SIGTERM);      /* nobody waits for it: SIGCHLD is ignored, it goes by itself */
    free(c->git_buf);
    c->git_buf = NULL;
    c->git_len = 0;
}

static void git_ready(SxApp *a, void *d)
{
    (void) a;
    Col *c = d;
    char buf[8192];
    ssize_t r;
    while ((r = read(c->git_fd, buf, sizeof buf)) > 0) {
        char *g = realloc(c->git_buf, c->git_len + (size_t) r);
        if (!g)
            break;
        c->git_buf = g;
        memcpy(g + c->git_len, buf, (size_t) r);
        c->git_len += (size_t) r;
    }
    if (r < 0 && errno == EAGAIN)
        return;                         /* more to come */
    /* the child is done: "N\0name\0", "C\0name\0", "A\0\0" (all new here) */
    for (int i = 0; i < c->n; i++)
        c->e[i].git = 0;
    const char *p = c->git_buf, *end = c->git_buf + c->git_len;
    while (p && p < end) {
        const char *k = p, *z = memchr(p, 0, (size_t) (end - p));
        if (!z || z + 1 >= end)
            break;
        const char *name = z + 1, *z2 = memchr(name, 0, (size_t) (end - name));
        if (!z2)
            break;
        p = z2 + 1;
        int s = *k == 'N' ? 1 : *k == 'C' ? 2 : *k == 'A' ? 1 : 0;
        for (int i = 0; s && i < c->n; i++)
            if (*k == 'A' || !strcmp(c->e[i].name, name))
                if (s > c->e[i].git)    /* a folder: changed wins over new */
                    c->e[i].git = (char) s;
    }
    git_stop(c);
    sx_widget_redraw(&c->base);
}

static void git_start(Col *c)
{
    git_stop(c);
    for (int i = 0; i < c->n; i++)
        c->e[i].git = 0;
    pid_t pid = 0;
    int fd = git_status_start(c->path, &pid);
    if (fd < 0)
        return;
    c->git_fd = fd;
    c->git_pid = pid;
    if (!sx_watch(M.app, fd, git_ready, c)) {
        close(fd);
        c->git_fd = -1;
    }
}

static void load_now(Col *c)
{
    char keep[NAME_MAX + 1] = "";
    if (c->sel >= 0 && c->sel < c->n)
        snprintf(keep, sizeof keep, "%s", c->e[c->sel].name);
    char **marked = NULL;               /* the marked names, marked again if still there */
    int nm = 0;
    for (int i = 0; i < c->n; i++)
        if (c->e[i].mark) {
            marked = realloc(marked, sizeof *marked * (size_t) (nm + 1));
            marked[nm++] = strdup(c->e[i].name);
        }
    free_ents(c);
    if (!strcmp(c->path, TRASH_COL)) {  /* the trash: what's in it, the newest first (or as chosen) */
        TrashItem *v;
        int nt = trash_list(&v, TRASH_SORT);
        c->e = calloc((size_t) (nt ? nt : 1), sizeof *c->e);
        for (int i = 0; i < nt; i++) {
            Ent *x = &c->e[c->n++];
            char file[PATH_MAX * 2], info[PATH_MAX * 2];
            trash_paths(&v[i], file, sizeof file, info, sizeof info);
            x->name = strdup(file);
            struct stat st;
            x->dir = stat(file, &st) == 0 && S_ISDIR(st.st_mode);
            x->ti = malloc(sizeof *x->ti);
            *x->ti = v[i];
            for (int k = 0; k < nm; k++)
                if (!strcmp(marked[k], file))
                    x->mark = x->was = 1;
        }
        free(v);
        for (int k = 0; k < nm; k++)
            free(marked[k]);
        free(marked);
        c->sel = -1;
        for (int i = 0; *keep && i < c->n; i++)
            if (!strcmp(c->e[i].name, keep))
                c->sel = i;
        if (c->top > c->n - 1)
            c->top = c->n > 0 ? c->n - 1 : 0;
        c->dirty = 0;
        sx_widget_redraw(&c->base);
        return;
    }
    if (!*c->path) {                    /* the Computer column: the disks, in their own order */
        Disk *v;
        int nd = computer_list(&v);
        c->e = calloc((size_t) (nd ? nd : 1), sizeof *c->e);
        for (int i = 0; i < nd; i++) {
            Ent *x = &c->e[c->n++];
            x->name = strdup(v[i].path);
            x->dir = v[i].kind != DISK_UNMOUNTED && v[i].kind != DISK_LOCKED && v[i].kind != DISK_SERVER;
            x->disk = malloc(sizeof *x->disk);
            *x->disk = v[i];
        }
        free(v);
        for (int k = 0; k < nm; k++)
            free(marked[k]);
        free(marked);
        c->sel = -1;
        for (int i = 0; *keep && i < c->n; i++)
            if (!strcmp(c->e[i].name, keep))
                c->sel = i;
        c->dirty = 0;
        sx_widget_redraw(&c->base);
        return;
    }
    DIR *d = opendir(c->path);
    int cap = 0;
    if (d) {
        struct dirent *e;
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, ".."))
                continue;
            if (e->d_name[0] == '.' && !M.hidden)
                continue;
            if (c->n == cap) {
                cap = cap ? cap * 2 : 64;
                c->e = realloc(c->e, sizeof *c->e * (size_t) cap);
            }
            Ent *x = &c->e[c->n++];
            x->name = strdup(e->d_name);
            x->mark = x->was = 0;
            x->disk = NULL;                 /* (a folder's entries are neither disks nor trashed) */
            x->ti = NULL;
            for (int k = 0; k < nm; k++)
                if (!strcmp(marked[k], e->d_name))
                    x->mark = x->was = 1;
            char p[PATH_MAX];
            join(p, sizeof p, c->path, e->d_name);
            struct stat st, ls;
            x->link = lstat(p, &ls) == 0 && S_ISLNK(ls.st_mode);
            int got = stat(p, &st) == 0;
            x->dead = x->link && !got;
            x->dir = got && S_ISDIR(st.st_mode);
            x->size = x->dir || !got ? 0 : st.st_size;
            x->mtime = got ? st.st_mtime : 0;
        }
        closedir(d);
    }
    for (int k = 0; k < nm; k++)
        free(marked[k]);
    free(marked);
    SORTING = sort_get(c->path);
    if (c->n > 1)                       /* an empty folder has no list at all (NULL) */
        qsort(c->e, (size_t) c->n, sizeof *c->e, ent_cmp);
    c->sel = -1;
    for (int i = 0; *keep && i < c->n; i++)
        if (!strcmp(c->e[i].name, keep))
            c->sel = i;
    if (c->top > c->n - 1)
        c->top = c->n > 0 ? c->n - 1 : 0;
    c->dirty = 0;
    sx_widget_redraw(&c->base);
}

/* ---- the column widget ---- */
static int row_h(SxApp *a)
{
    return sx_font_height(a->font) + 2 * sx_space(a, SX_ROW);
}

/* a folder sorted its own way: a bar on top says how, its ✕ sorts it by name again (millerX) */
static int sorted_own(const char *path)
{
    FolderSort s = sort_get(path);
    return *path && (s.by != SORT_NAME || s.reverse);
}

static int bar_h(Col *c)
{
    return sorted_own(c->path) ? row_h(c->base.win->app) : 0;
}

static int rows_fit(Col *c)
{
    int rh = row_h(c->base.win->app);
    return rh ? (c->base.h - bar_h(c)) / rh : 1;
}

static int edge_grip(void);

/* the scroll bar along a column's right side, left of the edge that sizes it */
static int vbar_w(void)
{
    return sx_pt(M.app, 9);
}

static int vbar_shown(Col *c)
{
    return c->n > rows_fit(c);
}

static int vbar_x(Col *c)                   /* its left, inside the column */
{
    return c->base.w - edge_grip() - vbar_w();
}

static void vbar_thumb(Col *c, int *y, int *th)
{
    int h = c->base.h, r = rows_fit(c), n = c->n > 0 ? c->n : 1;
    *th = (int) ((long) h * r / n);
    if (*th < sx_pt(M.app, 18))
        *th = sx_pt(M.app, 18);
    int span = c->n - r;
    *y = span > 0 ? (int) ((long) (h - *th) * c->top / span) : 0;
}

static void clamp_top(Col *c)
{
    int max = c->n - rows_fit(c);
    if (c->top > max)
        c->top = max;
    if (c->top < 0)
        c->top = 0;
}

static void keep_in_view(Col *c)
{
    c->follow = 1;
    int r = rows_fit(c);
    if (c->sel < 0)
        return;
    if (c->sel < c->top)
        c->top = c->sel;
    if (c->sel >= c->top + r)
        c->top = c->sel - r + 1;
    if (c->top < 0)
        c->top = 0;
}

static int col_index(Col *c)
{
    for (int i = 0; i < M.n; i++)
        if (M.col[i] == c)
            return i;
    return -1;
}

/* a row's icon: kept per name and size, read once */
static SxImage *row_icon(SxApp *a, const char *name, int px)
{
    static struct { char name[64]; int px; SxImage *im; } cache[128];
    static int n;
    for (int i = 0; i < n; i++)
        if (cache[i].px == px && !strcmp(cache[i].name, name))
            return cache[i].im;
    if (n == (int) (sizeof cache / sizeof cache[0])) {     /* full (sizes changed often): start over */
        for (int i = 0; i < n; i++)
            sx_image_free(cache[i].im);
        n = 0;
    }
    SxImage *im = sx_icon_load(a, name, px);
    snprintf(cache[n].name, sizeof cache[n].name, "%s", name);
    cache[n].px = px;
    cache[n++].im = im;
    return im;
}

/* which icon a row gets: folders by what they hold (your Documents, Downloads…), files by type */
static int connecting(const char *name);     /* a server ssh is still trying to reach */

static const char *icon_of(const Col *c, const Ent *e)
{
    if (e->ti) {                        /* trashed: by what it was called */
        if (e->dir)
            return "folder";
        const char *b = strrchr(e->ti->from, '/');
        const char *i = icon_by_name(b ? b + 1 : e->ti->from);
        return i ? i : "text-x-generic";
    }
    if (e->disk)
        return e->disk->kind == DISK_NET || e->disk->kind == DISK_SERVER ? "folder-remote"
             : e->disk->kind == DISK_FIXED ? "drive-harddisk" : "drive-removable-media";
    if (e->dir) {
        static const struct { const char *name, *icon; } SPECIAL[] = {
            { "Desktop", "user-desktop" }, { "Documents", "folder-documents" }, { "Downloads", "folder-download" },
            { "Music", "folder-music" }, { "Pictures", "folder-pictures" }, { "Videos", "folder-videos" },
            { "Templates", "folder-templates" }, { "Public", "folder-publicshare" },
        };
        const char *home = getenv("HOME");
        char full[PATH_MAX];
        if (!sx_fits(full, "%s/%s", strcmp(c->path, "/") ? c->path : "", e->name))
            *full = 0;                          /* too long: not home, whatever it is */
        if (home && !strcmp(full, home))
            return "user-home";
        if (home && !strcmp(c->path, home))
            for (size_t i = 0; i < sizeof SPECIAL / sizeof SPECIAL[0]; i++)
                if (!strcmp(e->name, SPECIAL[i].name))
                    return SPECIAL[i].icon;
        return "folder";
    }
    const char *i = icon_by_name(e->name);
    return i ? i : "text-x-generic";
}

static XftFont *italic_font(SxApp *a)
{
    static XftFont *f;
    static unsigned seen;               /* the fonts_serial it was opened at */
    if (!f || seen != a->fonts_serial) {
        char spec[300];
        if (f)
            XftFontClose(a->dpy, f);
        seen = a->fonts_serial;
        snprintf(spec, sizeof spec, "%s:slant=italic", a->theme.font);
        f = sx_font_open(a, spec);
    }
    return f ? f : a->font;
}

/* the drop's place: a frame in the accent, 2 px, inside the box (on the picked row's accent: in its
 * text colour, else it wouldn't show) */
static void drop_frame(SxCanvas *cv, SxApp *a, int x, int y, int w, int h, int on_accent)
{
    const XftColor *ac = on_accent ? &a->theme.accent_text : &a->theme.accent;
    int b = sx_pt(a, 1.5) > 1 ? sx_pt(a, 1.5) : 2;
    sx_fill(cv, ac, x, y, w, b);
    sx_fill(cv, ac, x, y + h - b, w, b);
    sx_fill(cv, ac, x, y, b, h);
    sx_fill(cv, ac, x + w - b, y, b, h);
}

static void col_paint(SxWidget *w, SxCanvas *cv)
{
    Col *c = (Col *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_canvas_clip(cv, 0, w->y, M.area, w->h);     /* scrolled half out: not over the preview */
    sx_fill(cv, &t->sidebar, w->x, w->y, w->w, w->h);
    sx_fill(cv, c->sizing ? &t->accent : &t->border, w->x + w->w - 1, w->y, 1, w->h);
    int rh = row_h(a), pad = sx_pt(a, 7.5), active = col_index(c) == M.ac;
    XftColor quiet;
    sx_color_mix(a, &t->sidebar, &t->accent, 22, &quiet);
    if (!c->n) {
        sx_text(cv, a->font, &t->dim, w->x + pad, w->y + sx_space(a, SX_ROW),
                /* TRANSLATORS: shown in a column whose folder has nothing in it */
                strcmp(c->path, TRASH_COL) && access(c->path, R_OK | X_OK) ? _("No permission") : _("Empty"));
        if (DROPHL.col == c)
            drop_frame(cv, a, w->x, w->y, w->w - 1, w->h, 0);
        sx_canvas_unclip(cv);
        return;
    }
    sx_canvas_clip(cv, w->x, w->y, w->w - 1, w->h);
    int arrow = sx_text_width(a, a->font, "›"), bar = vbar_shown(c) ? vbar_w() : 0, sb = bar_h(c);
    if (sb) {                           /* "sorted by date, newest first   ✕" */
        XftColor band;
        sx_color_mix(a, &t->sidebar, &t->fg, 8, &band);
        sx_fill(cv, &band, w->x, w->y, w->w - 1, sb);
        XftFont *sf = a->font_small ? a->font_small : a->font;
        char s[160], fit[160];
        FolderSort fs = sort_get(c->path);
        *s = 0;
        if (fs.by != SORT_NAME || fs.reverse)
            snprintf(s, sizeof s, _("sorted by %s"), sort_describe(fs));
        int xw = sx_text_width(a, a->font, "✕");
        sx_text_fit(a, sf, s, w->w - 3 * pad - xw, fit, sizeof fit);
        sx_text(cv, sf, &t->dim, w->x + pad, w->y + (sb - sx_font_height(sf)) / 2, fit);
        sx_text(cv, a->font, &t->fg, w->x + w->w - pad - xw, w->y + (sb - sx_font_height(a->font)) / 2, "✕");
    }
    for (int i = c->top; i < c->n && (i - c->top) * rh < w->h - sb; i++) {
        int y = w->y + sb + (i - c->top) * rh;
        const XftColor *fg = c->e[i].name[0] == '.' ? &t->dim : &t->fg;
        if (c->e[i].git)                /* Git colours: new green, changed red (the theme's own) */
            fg = c->e[i].git == 1 ? &t->ok : &t->danger;
        if (c->e[i].dead)               /* a link to nothing: greyed (the preview says where it pointed) */
            fg = &t->disabled;
        if (i == c->sel) {
            sx_fill(cv, active ? &t->accent : &quiet, w->x, y, w->w - 1, rh);
            if (active)
                fg = &t->accent_text;
        } else if (c->e[i].mark) {
            sx_fill(cv, &quiet, w->x, y, w->w - 1, rh);
        }
        if (c->e[i].mark)               /* marked, also where the keyboard is: a bar at its edge */
            sx_fill(cv, i == c->sel && active ? &t->accent_text : &t->accent, w->x + sx_pt(a, 1.5), y + sx_pt(a, 1.5),
                    sx_pt(a, 3), rh - 2 * sx_pt(a, 1.5));
        /* its icon, the link emblem in its corner for a link */
        int ipx = sx_font_height(a->font), ix = w->x + pad, iy = y + (rh - ipx) / 2;
        SxImage *ic = row_icon(a, icon_of(c, &c->e[i]), ipx);
        if (ic)
            sx_image_draw(cv, ic, ix, iy, ipx, ipx);
        if (c->e[i].link) {
            int epx = ipx * 2 / 3;
            SxImage *em = row_icon(a, "emblem-symbolic-link", epx);
            if (em) {
                XftColor warn;          /* a dead one's emblem on the warning colour (the alert line's yellow) */
                if (c->e[i].dead)
                    sx_color_mix(a, &t->ok, &t->danger, 50, &warn);
                sx_fill(cv, c->e[i].dead ? &warn : i == c->sel ? (active ? &t->accent : &quiet) : &t->sidebar,
                        ix + ipx - epx, iy + ipx - epx, epx, epx);
                sx_image_draw(cv, em, ix + ipx - epx, iy + ipx - epx, epx, epx);
                if (c->e[i].dead)
                    XftColorFree(a->dpy, a->visual, a->cmap, &warn);
            }
        }
        int tx = ix + ipx + sx_pt(a, 4.5);
        XftFont *font = c->e[i].link ? italic_font(a) : a->font;
        char fit[NAME_MAX + 8];
        int room = w->w - (tx - w->x) - pad - bar - (c->e[i].dir ? arrow + pad / 2 : 0);
        int ty = y + (rh - sx_font_height(a->font)) / 2;
        Disk *dk = c->e[i].disk;
        if (dk) {                       /* a disk: its name, its free space, how full (a thin bar) */
            char fr[48] = "";
            if (dk->kind == DISK_UNMOUNTED)
                snprintf(fr, sizeof fr, "%s", _("not mounted"));
            else if (dk->kind == DISK_LOCKED)
                snprintf(fr, sizeof fr, "%s", _("encrypted"));
            else if ((dk->kind == DISK_NET && strstr(dk->path, "/slynx/net/") && connecting(strrchr(dk->path, '/') + 1)) ||
                     (dk->kind == DISK_SERVER && connecting(dk->label)))
                /* TRANSLATORS: a server in the Computer column while ssh still tries to reach it */
                snprintf(fr, sizeof fr, "%s", _("connecting\u2026"));
            else if (dk->kind == DISK_NET && strstr(dk->path, "/slynx/net/"))
                /* TRANSLATORS: a server in the Computer column that slynx-mount has connected */
                snprintf(fr, sizeof fr, "%s", _("\u25cf connected"));
            else if (dk->kind == DISK_NET)
                /* TRANSLATORS: a disk in the Computer column that is a network share */
                snprintf(fr, sizeof fr, "%s", _("network"));
            else if (dk->kind == DISK_SERVER)  /* a server from ~/.ssh/config, a click connects */
                snprintf(fr, sizeof fr, "%s", _("not connected"));
            else if (dk->total > 0) {
                char hs[32];
                human_size(hs, sizeof hs, dk->avail);
                /* TRANSLATORS: free space on a disk, e.g. "12.3 GB free" */
                snprintf(fr, sizeof fr, _("%s free"), hs);
            }
            XftFont *sf = a->font_small ? a->font_small : a->font;
            int fw = sx_text_width(a, sf, fr);
            const XftColor *quietfg = i == c->sel && active ? fg : &t->dim;
            if (dk->kind == DISK_NET && strstr(dk->path, "/slynx/net/") && !connecting(strrchr(dk->path, '/') + 1) &&
                !(i == c->sel && active))
                quietfg = &t->ok;       /* connected: the theme's green, seen at a glance */
            sx_text(cv, sf, quietfg, tx + room - fw, y + (rh - sx_font_height(sf)) / 2, fr);
            sx_text_fit(a, font, dk->label, room - fw - pad, fit, sizeof fit);
            sx_text(cv, font, fg, tx, ty, fit);
            if (dk->total > 0) {
                int bw = room, bh = sx_pt(a, 2.25) > 1 ? sx_pt(a, 2.25) : 2, by = y + rh - bh - sx_pt(a, 1.5);
                double used = 1.0 - (double) dk->avail / (double) dk->total;
                sx_fill(cv, &t->border, tx, by, bw, bh);
                sx_fill(cv, used > 0.9 ? &t->danger : &t->accent, tx, by, (int) (bw * used), bh);
            }
        } else if (c->e[i].ti) {        /* trashed: its old name, when it went (dim, on the right) */
            TrashItem *ti = c->e[i].ti;
            const char *b = strrchr(ti->from, '/');
            char when[24];
            snprintf(when, sizeof when, "%.10s", ti->when);
            XftFont *sf = a->font_small ? a->font_small : a->font;
            int fw = sx_text_width(a, sf, when);
            sx_text(cv, sf, i == c->sel && active ? fg : &t->dim, tx + room - fw, y + (rh - sx_font_height(sf)) / 2,
                    when);
            sx_text_fit(a, font, b ? b + 1 : ti->from, room - fw - pad, fit, sizeof fit);
            sx_text(cv, font, fg, tx, ty, fit);
        } else if (HELD.col == c && HELD.row == i) {   /* held (Unleashed): bold, underlined */
            XftFont *bf = a->font_bold ? a->font_bold : font;
            sx_text_fit(a, bf, c->e[i].name, room, fit, sizeof fit);
            sx_text(cv, bf, fg, tx, ty, fit);
            sx_fill(cv, fg, tx, ty + sx_font_height(bf) - sx_pt(a, 0.75), sx_text_width(a, bf, fit), sx_pt(a, 0.75));
        } else {
            sx_text_fit(a, font, c->e[i].name, room, fit, sizeof fit);
            sx_text(cv, font, fg, tx, ty, fit);
        }
        if (c->e[i].dir) {
            sx_text(cv, a->font, i == c->sel && active ? fg : &t->dim, w->x + w->w - pad - bar - arrow, ty, "›");
            char full[PATH_MAX];
            join(full, sizeof full, c->path, c->e[i].name);
            if (!c->e[i].disk && sorted_own(full)) {     /* sorted its own way: ⇅ before the › */
                int sw = sx_text_width(a, a->font, "⇅");
                sx_text(cv, a->font, i == c->sel && active ? fg : &t->dim, w->x + w->w - pad - bar - arrow - sw - pad / 2,
                        ty, "⇅");
            }
        }
        if (DROPHL.col == c && DROPHL.row == i)
            drop_frame(cv, a, w->x, y, w->w - 1, rh, i == c->sel && active);
    }
    if (DROPHL.col == c && DROPHL.row < 0)
        drop_frame(cv, a, w->x, w->y, w->w - 1, w->h, 0);
    if (c->sel_mode == 1 && c->sel_active) {
        int rx0 = w->x + (c->sel_x0 < c->sel_x1 ? c->sel_x0 : c->sel_x1);
        int rx1 = w->x + (c->sel_x0 > c->sel_x1 ? c->sel_x0 : c->sel_x1);
        int cy0 = c->sel_y0 < c->sel_y1 ? c->sel_y0 : c->sel_y1;
        int cy1 = c->sel_y0 > c->sel_y1 ? c->sel_y0 : c->sel_y1;
        int ry0 = w->y + sb + cy0 - c->top * rh;
        int ry1 = w->y + sb + cy1 - c->top * rh;
        if (rx0 < w->x) rx0 = w->x;
        if (rx1 > w->x + w->w - 2) rx1 = w->x + w->w - 2;
        if (ry0 < w->y + sb) ry0 = w->y + sb;
        if (ry1 > w->y + w->h - 1) ry1 = w->y + w->h - 1;
        int rw = rx1 - rx0 + 1, rh_box = ry1 - ry0 + 1, bpx = sx_pt(a, 1) > 1 ? sx_pt(a, 1) : 1;
        if (rw > 1 && rh_box > 1) {
            sx_fill(cv, &t->accent, rx0, ry0, rw, bpx);
            sx_fill(cv, &t->accent, rx0, ry1 - bpx + 1, rw, bpx);
            sx_fill(cv, &t->accent, rx0, ry0, bpx, rh_box);
            sx_fill(cv, &t->accent, rx1 - bpx + 1, ry0, bpx, rh_box);
        }
    }
    if (bar) {                              /* the thumb: a thin rounded line */
        int ty, th, tw = sx_pt(a, 3.75);
        vbar_thumb(c, &ty, &th);
        sx_rrect(cv, c->vgrab >= 0 || w->hover ? &t->dim : &t->border, w->x + vbar_x(c) + (bar - tw) / 2,
                 w->y + ty, tw, th, tw / 2);
    }
    sx_canvas_unclip(cv);
    sx_canvas_unclip(cv);
}

/* the thumb's top to y: the rows follow */
static void vbar_to(Col *c, int y)
{
    int ty, th, span = c->n - rows_fit(c);
    vbar_thumb(c, &ty, &th);
    if (span <= 0 || c->base.h <= th)
        return;
    c->follow = 0;
    c->top = (int) ((long) y * span / (c->base.h - th));
    clamp_top(c);
    sx_widget_redraw(&c->base);
}

static void pick(int ci, int row);
static void scroll_columns(int by);

static int edge_grip(void)
{
    return sx_pt(M.app, 4.5);
}
static void open_entry(int ci);


static void new_window(const char *path)
{
    char *argv[] = { (char *) M.argv0, (char *) path, NULL };
    sx_spawn(argv, NULL);
}

/* the trash in a window of its own; in the trash window itself: there it is already */
void files_trash_window(void)
{
    if (TRASHWIN)
        files_open_trash();
    else
        new_window("--trash");
}

/* the trash window's order buttons: name, deleted (newest first), original place, size */
static const int T_ORDER[4] = { TRASH_NAME, TRASH_NEWEST, TRASH_PLACE, TRASH_SIZE };

static void on_trash_sort(SxWidget *w, void *d)
{
    if (!sx_check_get(w))
        return;
    TRASH_SORT = T_ORDER[(int) (intptr_t) d];
    files_trash_changed();
}

static void on_trash_empty(SxWidget *w, void *d)
{
    (void) w; (void) d;
    trash_empty();
}

/* ---- the right-click menu: what millerX's has, as far as millerSX can do it yet ---- */
/* ---- Extract to…: a folder picked with ourselves (--choose folder, starting where the archive
 * is), in the background; all the archives go there (millerX 0.8.5) ---- */
static struct {
    char **paths;
    int n;
} XT;

static void extract_to_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    char folder[PATH_MAX] = "";
    if (code == 0 && out)
        snprintf(folder, sizeof folder, "%.*s", (int) strcspn(out, "\n"), out);
    struct stat st;
    if (*folder && stat(folder, &st) == 0 && S_ISDIR(st.st_mode))
        arc_extract_into(XT.paths, XT.n, folder);
    files_free_paths(XT.paths, XT.n);
    XT.paths = NULL, XT.n = 0;
}

static void extract_to(char **paths, int n)
{
    if (n <= 0 || XT.paths) {           /* one picker at a time */
        files_free_paths(paths, n);
        return;
    }
    XT.paths = paths, XT.n = n;
    char start[PATH_MAX], self[PATH_MAX];
    snprintf(start, sizeof start, "%s", paths[0]);
    char *sl = strrchr(start, '/');
    if (sl)
        *(sl == start ? sl + 1 : sl) = 0;
    ssize_t k = readlink("/proc/self/exe", self, sizeof self - 1);
    self[k > 0 ? k : 0] = 0;
    char *argv[] = { k > 0 ? self : "millersx", "--choose", "folder", start, NULL };
    if (sx_run_async(M.app, argv, NULL, NULL, SX_RUN_QUIET, extract_to_done, NULL) < 0) {
        files_free_paths(XT.paths, XT.n);
        XT.paths = NULL, XT.n = 0;
    }
}

enum { CM_OPEN, CM_WINDOW, CM_CUT, CM_COPY, CM_PASTE, CM_PASTE_LINK, CM_RENAME, CM_TRASH, CM_DELETE, CM_NEWDIR, CM_NEWFILE,
       CM_PATH, CM_TERMINAL, CM_BOOKMARK, CM_PROPS, CM_COMPARE, CM_EXTRACT, CM_EXTRACT_DIR, CM_EXTRACT_TO, CM_COMPRESS, CM_ROOT, CM_SUMS,
       CM_WALLPAPER, CM_DISK, CM_BTSEND, CM_SPACE };


/* ---- your own actions (slynxsys → Programs → millerSX → Actions; actions.c): at the bottom of the
 * menu, the ones that fit every file picked; run in their folder, or in a terminal until Enter ---- */
static FileAction ACTS[ACTION_MAX];
static int N_ACTS;

static void action_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    int i = (int) (intptr_t) d;
    if (i < 0 || i >= N_ACTS)
        return;
    char **v;
    int n = files_selected_paths(&v);
    char script[12288], dir[PATH_MAX];
    char **av = n > 0 ? calloc((size_t) n + 6, sizeof *av) : NULL;
    if (av && action_script(&ACTS[i], script, sizeof script)) {
        action_folder(v[0], dir, sizeof dir);
        av[0] = "/bin/sh", av[1] = "-c", av[2] = script, av[3] = "sh", av[4] = dir;
        for (int j = 0; j < n; j++)
            av[5 + j] = v[j];
        if (ACTS[i].terminal)
            sx_spawn_terminal(av, dir);
        else
            sx_spawn(av, dir);
    }
    free(av);
    files_free_paths(v, n);
}

static void context_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    char p[PATH_MAX];
    files_selected_path(p, sizeof p);
    switch ((int) (intptr_t) d) {
    case CM_OPEN:
        if (HELD.col) {                     /* a held one: picked now, then opened (Open means it) */
            Col *hc = HELD.col;
            int hr = HELD.row;
            held_clear();
            pick(col_index(hc), hr);
        }
        open_entry(M.ac);
        break;
    case CM_WINDOW: new_window(p); break;
    case CM_CUT: ops_key(XK_x, ControlMask); break;
    case CM_COPY: ops_key(XK_c, ControlMask); break;
    case CM_PASTE: ops_key(XK_v, ControlMask); break;
    case CM_PASTE_LINK: ops_key(XK_V, ControlMask | ShiftMask); break;
    case CM_RENAME: ops_key(XK_F2, 0); break;
    case CM_TRASH: ops_key(XK_Delete, 0); break;
    case CM_DELETE: ops_key(XK_Delete, ShiftMask); break;
    case CM_NEWDIR: ops_key(XK_N, ControlMask | ShiftMask); break;
    case CM_NEWFILE: ops_new_file(); break;
    case CM_PATH: {
        char **v, all[16384] = "";
        int n = files_selected_paths(&v);
        for (int i = 0; i < n; i++)
            snprintf(all + strlen(all), sizeof all - strlen(all), "%s%s", i ? "\n" : "", v[i]);
        files_free_paths(v, n);
        sx_clip_set(M.app, all, 0);
        files_message(n > 1 ? _("Paths copied.") : _("Path copied."));
        break;
    }
    case CM_TERMINAL: {
        char dir[PATH_MAX];
        if (files_selected_is_dir())
            snprintf(dir, sizeof dir, "%s", p);
        else
            files_current_folder(dir, sizeof dir);
        sx_spawn_terminal(NULL, dir);
        break;
    }
    case CM_BOOKMARK: places_add_here(); break;
    case CM_ROOT: {                         /* the folder picked, else the one it's in */
        char dir[PATH_MAX];
        if (files_selected_is_dir())
            snprintf(dir, sizeof dir, "%s", p);
        else
            files_current_folder(dir, sizeof dir);
        root_open(M.app, dir);
        break;
    }
    case CM_EXTRACT:
    case CM_EXTRACT_DIR: {
        char **v;
        int n = files_selected_paths(&v);
        arc_extract(v, n, (int) (intptr_t) d == CM_EXTRACT_DIR);
        files_free_paths(v, n);
        break;
    }
    case CM_EXTRACT_TO: {
        char **v;
        int n = files_selected_paths(&v);
        extract_to(v, n);                   /* takes the paths */
        break;
    }
    case CM_COMPRESS: {
        char **v;
        int n = files_selected_paths(&v);
        arc_compress(v, n);                 /* takes the paths */
        break;
    }
    case CM_COMPARE: {
        char **v;
        int n = files_selected_paths(&v);
        if (n == 2)
            compare_open(M.app, v[0], v[1]);
        files_free_paths(v, n);
        break;
    }
    case CM_SUMS: sums_open(M.app, p); break;
    case CM_DISK: {                     /* slynxdisk, with the image filled in */
        char *argv[] = { "slynxdisk", p, NULL };
        sx_spawn(argv, NULL);
        break;
    }
    case CM_SPACE: {                    /* its sizes as a cake: slynxsys → System → Disks, at this folder */
        char page[PATH_MAX + 16];
        snprintf(page, sizeof page, "system/disks/%s", p);
        char *argv[] = { "slynxsys", "--page", page, NULL };
        sx_spawn(argv, NULL);
        break;
    }
    case CM_BTSEND: {                   /* slynx-btsend, with the marked files (it picks the device) */
        char **v;
        int n = files_selected_paths(&v);
        char **argv = calloc((size_t) n + 2, sizeof *argv);
        if (argv) {
            argv[0] = "slynx-btsend";
            for (int i = 0; i < n; i++)
                argv[i + 1] = v[i];
            sx_spawn(argv, NULL);
            free(argv);
        }
        files_free_paths(v, n);
        break;
    }
    case CM_WALLPAPER: {                /* handed to slynxsys (settings are its): a note with the
                                         * picture, and Appearance → Edit, where you see it and Save */
        char note[PATH_MAX];
        const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
        if (xdg && *xdg == '/')
            snprintf(note, sizeof note, "%s/slynx/wallpaper-set", xdg);
        else
            snprintf(note, sizeof note, "%s/.cache/slynx/wallpaper-set", home ? home : "");
        sx_mkdirs_for(note, 0755);
        FILE *f = fopen(note, "w");
        if (f) {
            fprintf(f, "%s\n", p);
            fclose(f);
            char *argv[] = { "slynxsys", "--page", "desktop/appearance/Edit", NULL };
            sx_spawn(argv, NULL);
        }
        break;
    }
    case CM_PROPS: {
        char **v;
        int n = files_selected_paths(&v);
        props_open(M.app, v, n);
        break;
    }
    }
}

static void menu_done(SxMenu *m, void *d);
static void menu_hidden(SxMenu *m, int item, void *d);
static void load(Col *c);
static void show_state(void);

static char SORT_FOLDER[PATH_MAX];

/* a folder's order or view changed (the menu, the bar, a header of the Details list): its columns
 * and the preview showing it follow */
void files_sorting_changed(const char *folder)
{
    char f[PATH_MAX];
    snprintf(f, sizeof f, "%s", folder);
    for (int i = 0; i < M.n; i++)
        if (!strcmp(M.col[i]->path, f))
            load(M.col[i]);
    show_state();
    if (!preview_resort(M.preview))     /* only the files again, the pane stays */
        preview_redo(M.preview);
}

static void sort_chosen(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    int code = (int) (intptr_t) d;
    FolderSort s = sort_get(SORT_FOLDER);
    s.by = code / 2, s.reverse = code % 2;
    sort_set(SORT_FOLDER, s);
    files_sorting_changed(SORT_FOLDER);
}



/* "Sort “folder” ▸": its order, back to by name */
static SxMenu *sort_menu(const char *folder)
{
    snprintf(SORT_FOLDER, sizeof SORT_FOLDER, "%s", folder);
    FolderSort now = sort_get(SORT_FOLDER);
    SxMenu *sub = sx_menu_new(M.app);
    static const struct { const char *label; int by, rev; } O[] = {
        /* TRANSLATORS: entries of the Sort submenu: how a folder is sorted */
        { N_("Name"), SORT_NAME, 0 }, { N_("Name, Z to A"), SORT_NAME, 1 },
        { N_("Date, newest first"), SORT_DATE, 0 }, { N_("Date, oldest first"), SORT_DATE, 1 },
        { N_("Size, largest first"), SORT_SIZE, 0 }, { N_("Size, smallest first"), SORT_SIZE, 1 },
        { N_("Type"), SORT_TYPE, 0 },
    };
    for (size_t i = 0; i < sizeof O / sizeof O[0]; i++)
        sx_menu_add_check(sub, _(O[i].label), now.by == O[i].by && now.reverse == O[i].rev, sort_chosen,
                          (void *) (intptr_t) (O[i].by * 2 + O[i].rev));
    return sub;
}
static void cut_after(int ci);
static void computer_open(void);
static Col *col_new(const char *path);
static void show_state(void);
static void open_settings(void);

/* on a row (on_item) or on the empty space under the rows */
/* a menu opened by the keyboard (the Menu key, Shift+F10) comes up at the picked row, not at the mouse */
static int MENU_BY_KEY;

static int MENU_ON_RELEASE;             /* the right button is already up (the menu opens on release) */

static void popup(SxMenu *m)
{
    Col *c = M.col[M.ac];
    if (!MENU_BY_KEY) {
        sx_menu_popup_at_pointer(m, !MENU_ON_RELEASE);
        MENU_ON_RELEASE = 0;
        return;
    }
    MENU_BY_KEY = 0;
    int rh = row_h(M.app), x = c->base.x + sx_pt(M.app, 22.5),
        y = c->base.y + bar_h(c) + ((c->sel >= 0 ? c->sel : 0) - c->top + 1) * rh, rx, ry;
    Window child;
    XTranslateCoordinates(M.app->dpy, M.win->win, M.app->root, x, y, &rx, &ry, &child);
    sx_menu_popup(m, rx, ry, 0);
}

/* the Computer column's right click: open, mount, safely remove, a terminal there */
enum { DM_OPEN, DM_MOUNT, DM_UNMOUNT, DM_REMOVE, DM_TERMINAL, DM_PATH, DM_CONNECT, DM_DISCONNECT, DM_SERVER, DM_HIDE };
static void connect_ask(void);
static void disconnected(SxApp *a, int code, const char *out, void *d);

static void disk_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    if ((int) (intptr_t) d == DM_CONNECT) {
        connect_ask();
        return;
    }
    Col *c = M.col[M.ac];
    if (c->sel < 0 || c->sel >= c->n || !c->e[c->sel].disk)
        return;
    Disk *k = c->e[c->sel].disk;
    switch ((int) (intptr_t) d) {
    case DM_OPEN: pick(M.ac, c->sel); open_entry(M.ac); break;
    case DM_MOUNT: computer_mount(k); break;
    case DM_UNMOUNT:
    case DM_REMOVE:
        if (M.n > 1)
            cut_after(0);               /* our own columns mustn't hold it open */
        computer_unmount(k, (int) (intptr_t) d == DM_REMOVE);
        break;
    case DM_TERMINAL: sx_spawn_terminal(NULL, k->path); break;
    case DM_PATH: sx_clip_set(M.app, k->path, 0); files_message(_("Path copied.")); break;
    case DM_SERVER: files_connect(k->path); break;
    case DM_HIDE: {
        sx_server_set_hidden(k->label, 1);
        char m[300];
        /* TRANSLATORS: %s is a server's name */
        snprintf(m, sizeof m, _("%.120s is hidden (slynxsys \u2192 millerSX \u2192 Hidden servers shows it again)."), k->label);
        computer_reload(NULL);
        files_message(m);
        break;
    }
    case DM_DISCONNECT: {
        if (M.n > 1)
            cut_after(0);               /* our own columns mustn't hold it open */
        char *argv[] = { (char *) "slynx-mount", (char *) "--unmount", k->path, NULL };
        sx_run_async(M.app, argv, NULL, NULL, SX_RUN_STDERR, disconnected, NULL);
        break;
    }
    }
}

static void menu_done(SxMenu *m, void *d);

static void disk_menu(void)
{
    Col *c = M.col[M.ac];
    if (c->sel < 0 || c->sel >= c->n || !c->e[c->sel].disk)
        return;
    Disk *k = c->e[c->sel].disk;
    SxMenu *m = sx_menu_new(M.app);
#define DM(label, code) sx_menu_add(m, label, disk_do, (void *) (intptr_t) (code))
    if (k->kind == DISK_SERVER) {
        DM(_("Connect"), DM_SERVER);
        /* TRANSLATORS: a server in the Computer column: not listed any more (slynxsys shows it again) */
        DM(_("Hide"), DM_HIDE);
    } else if (k->kind == DISK_UNMOUNTED) {
        DM(_("Mount"), DM_MOUNT);
    } else if (k->kind == DISK_LOCKED) {
        DM(_("Unlock…"), DM_MOUNT);
    } else {
        DM(_("Open\tEnter"), DM_OPEN);
        DM(_("Open terminal here"), DM_TERMINAL);
        DM(_("Copy path"), DM_PATH);
    }
    if (k->kind == DISK_REMOVABLE && *k->obj) {      /* udisks2's: unmount without switching off */
        sx_menu_add_separator(m);
        DM(_("Unmount"), DM_UNMOUNT);
    }
    if (k->safe_remove && k->kind != DISK_NET) {
        if (!(k->kind == DISK_REMOVABLE && *k->obj))
            sx_menu_add_separator(m);
        DM(_("Safe to remove"), DM_REMOVE);
    }
    if (k->kind == DISK_NET && strstr(k->path, "/slynx/net/")) {   /* slynx-mount's: let go of it */
        sx_menu_add_separator(m);
        DM(_("Disconnect"), DM_DISCONNECT);
    }
    sx_menu_add_separator(m);
    DM(_("Connect to server…"), DM_CONNECT);
#undef DM
    sx_menu_on_done(m, menu_done, NULL);
    popup(m);
}

/* ---- the trash as a column ---- */
static int trash_marked(TrashItem **out)
{
    Col *c = M.col[M.ac];
    int n = 0;
    *out = malloc(sizeof **out * (size_t) (c->n ? c->n : 1));
    for (int i = 0; i < c->n; i++)
        if (c->e[i].mark && c->e[i].ti)
            (*out)[n++] = *c->e[i].ti;
    if (!n && c->sel >= 0 && c->sel < c->n && c->e[c->sel].ti)
        (*out)[n++] = *c->e[c->sel].ti;
    return n;
}

static void trash_selected(int del)
{
    TrashItem *v;
    int n = trash_marked(&v);
    if (del)
        trash_delete(v, n);
    else
        trash_put_back(v, n);
    free(v);
}

enum { TM_BACK, TM_DELETE, TM_EMPTY, TM_NEWEST, TM_OLDEST, TM_NAME, TM_SIZE, TM_PLACE };

static void trash_do(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    int what = (int) (intptr_t) d;
    if (what == TM_BACK || what == TM_DELETE)
        trash_selected(what == TM_DELETE);
    else if (what == TM_EMPTY)
        trash_empty();
    else {
        TRASH_SORT = what == TM_NEWEST ? TRASH_NEWEST : what == TM_OLDEST ? TRASH_OLDEST
                   : what == TM_NAME ? TRASH_NAME : what == TM_PLACE ? TRASH_PLACE : TRASH_SIZE;
        files_trash_changed();
    }
}

static void menu_done(SxMenu *m, void *d);

static void trash_menu(int on_item)
{
    SxMenu *m = sx_menu_new(M.app);
#define TM(label, code) sx_menu_add(m, label, trash_do, (void *) (intptr_t) (code))
    if (on_item) {
        TM(_("Put back"), TM_BACK);
        TM(_("Delete permanently…\tDelete"), TM_DELETE);
        sx_menu_add_separator(m);
    }
    TM(_("Empty trash…"), TM_EMPTY);
    sx_menu_add_separator(m);
    SxMenu *s = sx_menu_new(M.app);
    /* TRANSLATORS: entries of the trash's Sort submenu */
    static const char *const SORTS[] = { N_("Newest first"), N_("Oldest first"), N_("Name"), N_("Size"), N_("Original place") };
    for (int i = 0; i < 5; i++)
        sx_menu_add_check(s, _(SORTS[i]), TRASH_SORT == i, trash_do, (void *) (intptr_t) (TM_NEWEST + i));
    /* TRANSLATORS: a menu entry (a submenu): sort the trash */
    sx_menu_add_sub(m, _("Sort"), s);
#undef TM
    sx_menu_on_done(m, menu_done, NULL);
    popup(m);
}

void files_open_trash(void)
{
    search_close();
    cut_after(-1);
    M.n = 0;
    M.scrolled = 0;
    Col *c = col_new(TRASH_COL);
    char home[PATH_MAX], info[PATH_MAX + 8];
    trash_home(home, sizeof home);
    snprintf(info, sizeof info, "%s/info", home);
    if (M.ino >= 0)                     /* the home's trash changes: read again */
        c->wd = inotify_add_watch(M.ino, info, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
    M.col[M.n++] = c;
    M.ac = 0;
    preview_show(M.preview, NULL);
    sx_window_focus(M.win, &c->base);
    show_state();
    files_message(c->n ? _("Trash: right click to put back or delete; folders open to the right.")
                       : _("The trash is empty."));
    sx_window_relayout(M.win);
}

void files_trash_changed(void)
{
    trash_net_look();                   /* something on a network disk: its own trash, looked at */
    files_trash_shown();
}

void files_trash_shown(void)
{
    trash_button_update();
    for (int i = 0; i < M.n; i++)
        if (!strcmp(M.col[i]->path, TRASH_COL)) {
            Col *c = M.col[i];
            load(c);
            if (c->sel < 0) {           /* the picked one went: nothing to the right of it */
                cut_after(i);
                if (M.ac > i)
                    M.ac = i;
                preview_show(M.preview, NULL);
            }
            show_state();
            sx_window_relayout(M.win);
        }
}

/* a Bluetooth adapter in this machine (the kernel's list; whether it's on is BlueZ's, slynx-btsend says) */
static int has_bluetooth(void)
{
    DIR *d = opendir("/sys/class/bluetooth");
    struct dirent *e;
    int any = 0;
    while (d && !any && (e = readdir(d)))
        any = e->d_name[0] != '.';
    if (d)
        closedir(d);
    return any;
}

static void context_menu(int on_item)
{
    if (!*M.col[M.ac]->path) {          /* the Computer column: what disks can do */
        if (on_item) {
            disk_menu();
        } else {                        /* below the disks: a server */
            SxMenu *m = sx_menu_new(M.app);
            sx_menu_add(m, _("Connect to server…"), disk_do, (void *) (intptr_t) DM_CONNECT);
            sx_menu_on_done(m, menu_done, NULL);
            popup(m);
        }
        return;
    }
    if (!strcmp(M.col[M.ac]->path, TRASH_COL)) {   /* the trash: put back, delete, empty */
        trash_menu(on_item);
        return;
    }
    SxMenu *m = sx_menu_new(M.app);
#define CM(label, code) sx_menu_add(m, label, context_do, (void *) (intptr_t) (code))
    if (on_item) {
        int dir = files_selected_is_dir();
        CM(_("Open\tEnter"), CM_OPEN);
        if (dir) {
            CM(_("Open in new window\tMiddle click"), CM_WINDOW);
            char sp[PATH_MAX];
            files_selected_path(sp, sizeof sp);
            if (marked_count() <= 1 && !sx_path_on_network(sp))
                CM(_("Disk usage"), CM_SPACE);
            if (marked_count() <= 1)        /* what opens folders, here and in other programs */
                sx_menu_add_sub(m, _("Set default"), setdefault_menu(M.app, sp));
        } else {
            char p[PATH_MAX];
            files_selected_path(p, sizeof p);
            sx_menu_add_sub(m, _("Open with"), openwith_menu(M.app, p));
            if (marked_count() <= 1)
                sx_menu_add_sub(m, _("Set default"), setdefault_menu(M.app, p));
            /* a picture of this machine (never one on a server: slynx-wm would wait for it) */
            if (marked_count() <= 1 && sx_pic_is_picture(p) && !sx_path_on_network(p))
                CM(_("Set as wallpaper…"), CM_WALLPAPER);
            const char *dot = strrchr(p, '.');
            if (marked_count() <= 1 && dot && (!strcasecmp(dot, ".iso") || !strcasecmp(dot, ".img")))
                CM(_("Write to USB stick…"), CM_DISK);
            if (has_bluetooth())
                CM(_("Send to a device…"), CM_BTSEND);
        }
        sx_menu_add_separator(m);
        CM(_("Cut\tCtrl+X"), CM_CUT);
        CM(_("Copy\tCtrl+C"), CM_COPY);
        if (dir) {                      /* "Paste into “name”": where it goes, said */
            char pl[NAME_MAX + 40], sp[PATH_MAX];
            files_selected_path(sp, sizeof sp);
            const char *bn = strrchr(sp, '/');
            snprintf(pl, sizeof pl, _("Paste into \u201c%.60s\u201d\tCtrl+V"), bn ? bn + 1 : sp);
            CM(pl, CM_PASTE);
            snprintf(pl, sizeof pl, _("Paste as link into \u201c%.60s\u201d\tCtrl+Shift+V"), bn ? bn + 1 : sp);
            CM(pl, CM_PASTE_LINK);
        } else {
            CM(_("Paste\tCtrl+V"), CM_PASTE);
            CM(_("Paste as link\tCtrl+Shift+V"), CM_PASTE_LINK);
        }
        sx_menu_add_separator(m);
        {                               /* archives: extract; anything: compress; two: Compare (as millerX) */
            char **v;
            int n = files_selected_paths(&v), all_arc = n > 0;
            for (int i = 0; i < n; i++)
                all_arc &= arc_is(v[i]);
            if (all_arc) {
                CM(_("Extract here"), CM_EXTRACT);
                if (n == 1) {
                    const char *b = strrchr(v[0], '/');
                    char l[NAME_MAX + 32], st[NAME_MAX + 1];
                    snprintf(st, sizeof st, "%s", b ? b + 1 : v[0]);
                    for (const char *const *e = (const char *const[]) { ".tar.gz", ".tar.bz2", ".tar.xz", ".tar.zst", ".tgz", ".tar", ".zip", ".7z", ".rar", NULL }; *e; e++) {
                        size_t sl = strlen(st), el = strlen(*e);
                        if (sl > el && !strcasecmp(st + sl - el, *e)) {
                            st[sl - el] = 0;
                            break;
                        }
                    }
                    snprintf(l, sizeof l, _("Extract to \u201c%s/\u201d"), st);
                    CM(l, CM_EXTRACT_DIR);
                } else {
                    CM(_("Extract each to its own folder"), CM_EXTRACT_DIR);
                }
                CM(_("Extract to\u2026"), CM_EXTRACT_TO);
            }
            CM(_("Compress\u2026"), CM_COMPRESS);
            if (n == 2)
                CM(_("Compare"), CM_COMPARE);
            if (n == 1 && !dir)
                CM(_("Checksums\u2026"), CM_SUMS);
            files_free_paths(v, n);
            sx_menu_add_separator(m);
        }
        CM(_("Rename…\tF2"), CM_RENAME);
        if (marked_count() > 1)         /* one at a time */
            sx_menu_disable(m, sx_menu_count(m) - 1);
        CM(_("Move to trash\tDelete"), CM_TRASH);
        CM(_("Delete permanently…\tShift+Delete"), CM_DELETE);
        sx_menu_add_separator(m);
    } else {
        CM(_("Paste\tCtrl+V"), CM_PASTE);
        CM(_("Paste as link\tCtrl+Shift+V"), CM_PASTE_LINK);
        sx_menu_add_separator(m);
    }
    CM(_("New folder…\tCtrl+Shift+N"), CM_NEWDIR);
    CM(_("New file…"), CM_NEWFILE);
    sx_menu_add_separator(m);
    CM(_("Open terminal here"), CM_TERMINAL);
    if (on_item)
        CM(_("Copy path"), CM_PATH);
    CM(_("Add to bookmarks\tCtrl+D"), CM_BOOKMARK);
    if (root_offered())
        CM(_("Open as root\u2026"), CM_ROOT);
    sx_menu_add_separator(m);
    {
        char f[PATH_MAX], l[NAME_MAX + 32];
        if (on_item && files_selected_is_dir())    /* the folder clicked, else this column's own (as millerX) */
            files_selected_path(f, sizeof f);
        else
            files_current_folder(f, sizeof f);
        const char *b = strrchr(f, '/');
        /* TRANSLATORS: a submenu: how this folder is sorted, %s is its name */
        snprintf(l, sizeof l, _("Sort \u201c%s\u201d"), b && b[1] ? b + 1 : "/");
        sx_menu_add_sub(m, l, sort_menu(f));
    }
    sx_menu_add_check(m, _("Hidden files\tCtrl+H"), M.hidden, menu_hidden, NULL);
    if (git_actions_on()) {             /* Git ▸, inside a repository (slynxsys, off by default) */
        char **gv;
        int gn = on_item ? files_selected_paths(&gv) : 0;
        if (!on_item)
            gv = NULL;
        git_menu_add(m, gv, gn, M.col[M.ac]->path);
        files_free_paths(gv, gn);
    }
    sx_menu_add_separator(m);
    CM(_("Properties…\tAlt+Return"), CM_PROPS);
#undef CM
    if (on_item) {                      /* your own actions that fit them, under a line */
        char **v;
        int n = files_selected_paths(&v), first = 1;
        N_ACTS = actions_load(ACTS, ACTION_MAX);
        for (int i = 0; i < N_ACTS; i++)
            if (action_fits(&ACTS[i], v, n)) {
                if (first)
                    sx_menu_add_separator(m);
                first = 0;
                sx_menu_add(m, ACTS[i].name, action_do, (void *) (intptr_t) i);
            }
        files_free_paths(v, n);
    }
    sx_menu_on_done(m, menu_done, NULL);
    popup(m);
}

/* ---- the gallery marking several: the marks are the folder's column's ---- */
static Col *col_of(const char *folder)
{
    for (int i = 0; i < M.n; i++)
        if (!strcmp(M.col[i]->path, folder))
            return M.col[i];
    return NULL;
}

static int cmp_str_ptr(const void *a, const void *b)
{
    return strcmp(*(const char *const *) a, *(const char *const *) b);
}

void files_mark_set(const char *folder, char *const *names, int n)
{
    Col *c = col_of(folder);
    if (!c)
        return;
    KEEP = 0;
    const char **sorted = NULL;
    if (n > 0) {
        sorted = malloc(sizeof *sorted * (size_t) n);
        if (sorted) {
            for (int i = 0; i < n; i++)
                sorted[i] = names[i];
            qsort(sorted, (size_t) n, sizeof *sorted, cmp_str_ptr);
        }
    }
    for (int i = 0; i < c->n; i++) {
        int hit = 0;
        if (sorted && n > 0) {
            const char *key = c->e[i].name;
            hit = bsearch(&key, sorted, (size_t) n, sizeof *sorted, cmp_str_ptr) != NULL;
        }
        c->e[i].mark = hit;
    }
    free(sorted);
    sx_widget_redraw(&c->base);
    show_state();
}

void files_mark_name(const char *folder, const char *name, int how)
{
    Col *c = col_of(folder);
    if (!c)
        return;
    for (int i = 0; i < c->n; i++)
        if (!strcmp(c->e[i].name, name)) {
            c->e[i].mark = how < 0 ? !c->e[i].mark : how;
            sx_widget_redraw(&c->base);
            show_state();
            return;
        }
}

void files_clear_marks_in(const char *folder)
{
    KEEP = 0;
    Col *c = col_of(folder);
    for (int i = 0; c && i < c->n; i++)
        if (c->e[i].mark) {
            c->e[i].mark = 0;
            sx_widget_redraw(&c->base);
        }
    show_state();
}

int files_marked_names(const char *folder, char ***out)
{
    Col *c = col_of(folder);
    int n = 0;
    *out = NULL;
    for (int i = 0; c && i < c->n; i++)
        if (c->e[i].mark) {
            *out = realloc(*out, sizeof **out * (size_t) (n + 1));
            (*out)[n++] = strdup(c->e[i].name);
        }
    return n;
}

static struct {
    int on, ac, ci, sel;
} GAL;

/* the gallery's tile picked in its column for a while (a menu, a key): the gallery stays; the
 * columns go back as they were once it's done (gallery_restore) */
static int gal_select(const char *folder, const char *name)
{
    int ci = -1;
    for (int i = 0; i < M.n; i++)
        if (!strcmp(M.col[i]->path, folder))
            ci = i;
    if (ci < 0)
        return -1;
    Col *c = M.col[ci];
    int row = -1;
    for (int i = 0; name && i < c->n; i++)
        if (!strcmp(c->e[i].name, name))
            row = i;
    if (name && row < 0)
        return -1;
    if (row >= 0 && !c->e[row].mark)   /* on one not marked: it alone, as in the columns */
        for (int i = 0; i < c->n; i++)
            c->e[i].mark = 0;
    GAL.on = 1, GAL.ac = M.ac, GAL.ci = ci, GAL.sel = c->sel;
    c->sel = row;
    M.ac = ci;
    if (row >= 0)
        keep_in_view(c);
    for (int i = 0; i < M.n; i++)
        sx_widget_redraw(&M.col[i]->base);
    show_state();
    return row;
}

static void gallery_restore(SxApp *a, void *d);

void files_gallery_menu(const char *folder, const char *name)
{
    int row = gal_select(folder, name);
    if (row < 0 && name)
        return;
    context_menu(row >= 0);
}

/* a key in the gallery on its tile: what the same key does in the columns (Delete, F2, Ctrl+C …) */
int files_gallery_key(const char *folder, const char *name, KeySym ks, unsigned state)
{
    if (gal_select(folder, name) < 0)
        return 0;
    int done = 1;
    if (ks == XK_Menu || (ks == XK_F10 && (state & ShiftMask))) {
        context_menu(1);                /* its done restores */
        return 1;
    }
    if ((state & Mod1Mask) && (ks == XK_Return || ks == XK_KP_Enter)) {
        char **v;
        int n = files_selected_paths(&v);
        props_open(M.app, v, n);
    } else {
        done = ops_key(ks, state);
    }
    sx_after(M.app, 0, gallery_restore, NULL);
    return done;
}

/* a tile clicked: picked in its column too, quietly (the gallery stays), as millerX lights it up. "": none */
void files_gallery_pick(const char *folder, const char *name)
{
    char p[PATH_MAX];
    struct stat st;
    join(p, sizeof p, folder, name);
    if (CHOOSE == CH_SAVE && *name && *p && !(stat(p, &st) == 0 && S_ISDIR(st.st_mode)))
        sx_entry_set(CH_NAME, name);    /* saving over this one, as in the columns */
    for (int k = 0; k < M.n; k++)
        if (!strcmp(M.col[k]->path, folder)) {
            Col *c = M.col[k];
            if (!*name) {
                c->sel = -1;
                sx_widget_redraw(&c->base);
            }
            for (int i = 0; i < c->n; i++)
                if (!strcmp(c->e[i].name, name)) {
                    c->sel = i;
                    keep_in_view(c);
                    sx_widget_redraw(&c->base);
                }
        }
}

static void col_press(SxWidget *w, int x, int y, int button)
{
    (void) x;
    Col *c = (Col *) w;
    if (button == 6 || button == 7) {   /* the wheel tilted: sideways */
        scroll_columns(button == 6 ? -1 : 1);
        return;
    }
    /* the right edge: drag it for the width, a double click puts the width back */
    if (button == 1 && x >= w->w - edge_grip()) {
        struct timeval now;
        gettimeofday(&now, NULL);
        long ems = (now.tv_sec - c->edge_click.tv_sec) * 1000 + (now.tv_usec - c->edge_click.tv_usec) / 1000;
        c->edge_click = now;
        if (ems < 400) {
            set_width(c->path, 0);
            sx_window_relayout(M.win);
            return;
        }
        c->sizing = 1;
        c->size_from_w = w->w - x;      /* where in the edge it was taken */
        M.scrolled = 1;                 /* the columns stay where they are: the edge follows the mouse */
        return;
    }
    if (button == 1 && vbar_shown(c) && x >= vbar_x(c) && x < vbar_x(c) + vbar_w()) {
        int ty, th;
        vbar_thumb(c, &ty, &th);
        if (y < ty || y >= ty + th) {       /* on the track: the thumb jumps there */
            vbar_to(c, y - th / 2);
            vbar_thumb(c, &ty, &th);
        }
        c->vgrab = y - ty;
        return;
    }
    if (y < bar_h(c)) {                 /* the bar: a click goes back to normal (by name, gallery) */
        if (button == 1) {
            char path[PATH_MAX];
            snprintf(path, sizeof path, "%s", c->path);
            sort_set(path, (FolderSort) { SORT_NAME, 0, 0 });
            files_sorting_changed(path);
            files_message(_("Back to normal: by name, as a gallery."));
            sx_window_relayout(M.win);
        }
        return;
    }
    int wy = y, sb = bar_h(c), rh = row_h(w->win->app);
    y -= sb;
    int ci = col_index(c), row = c->top + y / rh;
    if (ci >= 0 && row >= c->n && button == 3) {   /* the empty space: this folder's menu */
        c->sel = -1;
        M.ac = ci;
        cut_after(ci);
        preview_show(M.preview, c->path);
        for (int i = 0; i < M.n; i++)
            sx_widget_redraw(&M.col[i]->base);
        show_state();
        sx_window_relayout(M.win);
        context_menu(0);
        return;
    }
    if (ci >= 0 && row >= c->n && button == 1) {   /* empty space: click clears marks, drag draws a frame */
        unsigned mods = sx_pointer_mods(M.win);
        int ctrl = (mods & ControlMask) != 0;
        held_clear();
        if (ci != M.ac)
            clear_marks();
        M.ac = ci;
        sx_window_focus(M.win, w);
        if (!c->n) {
            if (!ctrl)
                clear_marks();
            show_state();
            return;
        }
        for (int i = 0; i < c->n; i++)
            c->e[i].was = c->e[i].mark;
        c->sel_mode = 1;
        c->sel_active = 0;
        c->sel_add = ctrl;
        c->press_x = x;
        c->press_y = wy;
        c->sel_x0 = c->sel_x1 = x;
        c->sel_y0 = c->sel_y1 = y + c->top * rh;
        return;
    }
    if (ci < 0 || row >= c->n)
        return;
    if (button == 2) {                  /* middle click on a folder: a new window there */
        if (c->e[row].dir) {
            char p[PATH_MAX];
            join(p, sizeof p, c->path, c->e[row].name);
            if (*p)
                new_window(p);
        }
        return;
    }
    if (button != 1 && button != 3)
        return;
    unsigned mods = sx_pointer_mods(M.win);
    if (button == 1 && (mods & ShiftMask)) {
        /* Shift+click acts on release (avoids shifting columns under the pointer); dragging >= 6 pt
         * marks the range from the pressed row to the row under the pointer. */
        held_clear();
        int ctrl = (mods & ControlMask) != 0;
        for (int i = 0; i < c->n; i++)
            c->e[i].was = ci == M.ac ? c->e[i].mark : 0;
        c->sel_mode = 2;
        c->sel_active = 0;
        c->sel_add = ctrl;
        c->press_row = row;
        c->press_x = x;
        c->press_y = wy;
        sx_window_focus(M.win, w);
        return;
    }
    if (button == 1 && (mods & ControlMask)) {
        if (ci != M.ac)                 /* several only within one column */
            clear_marks();
        if (c->sel >= 0 && c->sel != row && !marked_count())
            c->e[c->sel].mark = 1;
        c->e[row].mark = !c->e[row].mark;
        pick(ci, row);
        return;
    }
    held_clear();                       /* a new press lets go of what was held */
    c->left_wait = 0;
    if (unleashed() && row != c->sel && !c->e[row].mark && !virtual_col(c->path)) {
        /* Unleashed: an unselected row isn't selected by the press. The right button holds it (its menu
         * on release acts on it, the columns stay); the left one waits: let go without moving and it's a
         * click (selected and opened, as always), move and it's a drag that carries this row alone */
        c->pressed = button, c->press_row = row, c->press_x = x, c->press_y = y, c->press_keep = 0;
        M.ac = ci;
        if (button == 3) {
            hold(c, row);
        } else {
            c->left_wait = 1;
            struct timeval now;         /* a second click on it (selected by then) opens it */
            gettimeofday(&now, NULL);
            c->last_click = now;
            c->last_row = row;
        }
        return;
    }
    if (button == 1 || button == 3) {   /* a drag may start from here (col_drag); right: it asks on drop */
        c->pressed = button, c->press_row = row, c->press_x = x, c->press_y = y;
        c->press_keep = c->e[row].mark && marked_count() > 1;
    }
    if (c->press_keep && button == 1) {   /* on a marked one: they stay for a drag; a click alone clears (release) */
        pick(ci, row);
        return;
    }
    if (button == 1 || !c->e[row].mark)   /* a plain click starts over (a right click on a marked one keeps them) */
        clear_marks();
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (now.tv_sec - c->last_click.tv_sec) * 1000 + (now.tv_usec - c->last_click.tv_usec) / 1000;
    int twice = button == 1 && ms < 400 && row == c->last_row;
    c->last_click = now;
    c->last_row = twice ? -1 : row;
    pick(ci, row);
    if (button == 1 && !twice && c->e[row].disk && c->e[row].disk->kind == DISK_SERVER)
        open_entry(ci);                 /* a server: one click connects, as a folder opens with one */
    if (twice)
        open_entry(ci);
    /* the right button: its menu when it comes up without a drag (col_release), so a right-button
     * drag can ask Copy / Move / Link on drop (millerX, Thunar) */
}

static void held_clear(void)
{
    Col *c = HELD.col;
    HELD.col = NULL;
    for (int i = 0; c && i < M.n; i++)
        if (M.col[i] == c)              /* still there: drawn plain again */
            sx_widget_redraw(&c->base);
}

static void hold(Col *c, int row)
{
    held_clear();
    HELD.col = c;
    HELD.row = row;
    HELD.dir = c->e[row].dir;
    join(HELD.path, sizeof HELD.path, c->path, c->e[row].name);
    sx_widget_redraw(&c->base);
}

/* Shift held: the window is asked (the wheel brings no modifiers along) */
static int shift_held(void)
{
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    XQueryPointer(M.app->dpy, M.win->win, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    return (mask & ShiftMask) != 0;
}

static void col_drag(SxWidget *w, int x, int y)
{
    Col *c = (Col *) w;
    if (c->vgrab >= 0) {
        vbar_to(c, y - c->vgrab);
        return;
    }
    if (c->sel_mode && c->n > 0) {
        int sb = bar_h(c), rh = row_h(M.app);
        if (!c->sel_active) {
            if (abs(x - c->press_x) + abs(y - c->press_y) < sx_pt(M.app, 6))
                return;
            c->sel_active = 1;
            int ci = col_index(c);
            if (ci >= 0 && ci != M.ac) {
                clear_marks();
                M.ac = ci;
            }
            sx_drag_repeat(w, sb, w->h);
        }
        int vis = (w->h - sb) / (rh > 0 ? rh : 1);
        if (vis < 1)
            vis = 1;
        int max_top = c->n > vis ? c->n - vis : 0;
        if (y < sb && c->top > 0) {
            int step = 1 + (sb - y) / (rh * 2 > 0 ? rh * 2 : 1);
            c->top = c->top > step ? c->top - step : 0;
            c->follow = 0;
        } else if (y >= w->h && c->top < max_top) {
            int step = 1 + (y - w->h) / (rh * 2 > 0 ? rh * 2 : 1);
            c->top = c->top + step < max_top ? c->top + step : max_top;
            c->follow = 0;
        }
        int cy = y;
        if (cy < sb)
            cy = sb;
        if (w->h > sb && cy >= w->h)
            cy = w->h - 1;
        if (c->sel_mode == 1) {
            c->sel_x1 = x;
            c->sel_y1 = (cy - sb) + c->top * rh;
            int y0 = c->sel_y0 < c->sel_y1 ? c->sel_y0 : c->sel_y1;
            int y1 = c->sel_y0 > c->sel_y1 ? c->sel_y0 : c->sel_y1;
            for (int i = 0; i < c->n; i++) {
                int in = (i + 1) * rh > y0 && i * rh < y1;
                c->e[i].mark = c->sel_add ? (c->e[i].was || in) : in;
            }
        } else {
            int dy = cy - sb;
            int row = c->top + (dy < 0 ? 0 : dy / (rh > 0 ? rh : 1));
            if (row < 0)
                row = 0;
            if (row >= c->n)
                row = c->n - 1;
            int prow = c->press_row < c->n ? c->press_row : c->n - 1;
            if (prow < 0)
                prow = 0;
            int a = prow < row ? prow : row, b = prow < row ? row : prow;
            for (int i = 0; i < c->n; i++) {
                int in = i >= a && i <= b;
                c->e[i].mark = c->sel_add ? (c->e[i].was || in) : in;
            }
        }
        sx_widget_redraw(w);
        show_state();
        return;
    }
    if (c->pressed && !c->sizing) {     /* far enough from where it went down: the files go along */
        if (abs(x - c->press_x) + abs(y - c->press_y) < sx_pt(M.app, 6))
            return;
        c->pressed = c->press_keep = 0;
        if (c->left_wait || (HELD.col == c && HELD.row == c->press_row)) {
            /* Unleashed: this row alone goes along, held (bold) while it does; the selection stays */
            c->left_wait = 0;
            hold(c, c->press_row);
            char *one[1] = { HELD.path };
            DRAG_FROM = col_index(c);
            DRAGGING = one, NDRAGGING = 1;
            sx_drag_files(M.win, one, 1);   /* till it is dropped (or Escape) */
            DRAG_FROM = -1;
            DRAGGING = NULL, NDRAGGING = 0;
            held_clear();
            return;
        }
        char **v;
        int n = files_selected_paths(&v);
        DRAG_FROM = col_index(c);
        DRAGGING = v, NDRAGGING = n;
        if (n > 0)
            sx_drag_files(M.win, v, n);
        DRAG_FROM = -1;
        DRAGGING = NULL, NDRAGGING = 0;
        files_free_paths(v, n);
        return;
    }
    if (!c->sizing)
        return;
    int nw = x + c->size_from_w, min = sx_pt(M.app, 75), max = sx_pt(M.app, 675);
    nw = nw < min ? min : nw > max ? max : nw;
    if (nw != w->w) {
        set_width(c->path, nw);
        sx_window_relayout(M.win);
    }
}

static void col_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    Col *c = (Col *) w;
    sx_drag_repeat_stop(w);
    if (c->sel_mode) {
        int mode = c->sel_mode, active = c->sel_active, add = c->sel_add, prow = c->press_row;
        c->sel_mode = c->sel_active = 0;
        if (!active) {
            if (mode == 1) {
                if (!add)
                    clear_marks();
                sx_widget_redraw(w);
                show_state();
            } else if (mode == 2 && inside) {
                int ci = col_index(c);
                if (ci >= 0 && prow >= 0 && prow < c->n) {
                    if (ci != M.ac)
                        clear_marks();
                    int from = c->sel >= 0 ? c->sel : prow;
                    int a = from < prow ? from : prow, b = from < prow ? prow : from;
                    for (int i = a; i <= b; i++)
                        c->e[i].mark = 1;
                    pick(ci, prow);
                }
            }
        } else {
            sx_widget_redraw(w);
            show_state();
        }
        return;
    }
    if (c->left_wait) {                 /* Unleashed: no drag came of it, so it was a click */
        c->left_wait = 0;
        c->pressed = c->press_keep = 0;
        if (inside) {
            int ci = col_index(c);
            pick(ci, c->press_row);
            if (c->press_row >= 0 && c->press_row < c->n && c->e[c->press_row].disk &&
                c->e[c->press_row].disk->kind == DISK_SERVER)
                open_entry(ci);         /* a server: the click connects, as in Classic */
        }
        return;
    }
    if (c->pressed == 3) {              /* the right button up, no drag: its menu */
        c->pressed = c->press_keep = 0;
        if (inside) {
            MENU_ON_RELEASE = 1;
            context_menu(1);
        }
        return;
    }
    if (c->pressed && c->press_keep) {  /* a click on a marked one, no drag: it alone, as any click */
        clear_marks();
        pick(col_index(c), c->press_row);
    }
    c->pressed = c->press_keep = 0;
    if (c->sizing || c->vgrab >= 0) {
        c->sizing = 0;
        c->vgrab = -1;
        sx_widget_redraw(w);
    }
}

/* the mouse over a right edge: the ↔ pointer (checked again a moment later, as leaving a column
 * for the preview tells the column nothing) */
static Cursor SIZER;
static int SIZER_ON;

static int over_edge(void)
{
    Window r, ch;
    int rx, ry, x, y;
    unsigned mask;
    if (!XQueryPointer(M.app->dpy, M.win->win, &r, &ch, &rx, &ry, &x, &y, &mask))
        return 0;
    for (int i = 0; i < M.n; i++) {
        SxWidget *w = &M.col[i]->base;
        if (M.col[i]->sizing)
            return 1;
        if (w->visible && y >= w->y && y < w->y + w->h && x < M.area && x >= w->x + w->w - edge_grip() &&
            x < w->x + w->w)
            return 1;
    }
    return 0;
}

static void sizer_set(int on)
{
    if (on == SIZER_ON)
        return;
    SIZER_ON = on;
    if (!SIZER)
        SIZER = XCreateFontCursor(M.app->dpy, XC_sb_h_double_arrow);
    if (on)
        XDefineCursor(M.app->dpy, M.win->win, SIZER);
    else
        XUndefineCursor(M.app->dpy, M.win->win);
}

static void sizer_check(SxApp *a, void *d)
{
    (void) d;
    sizer_set(over_edge());
    if (SIZER_ON)
        sx_after(a, 150, sizer_check, NULL);
}

static void col_motion(SxWidget *w, int x, int y)
{
    (void) y;
    int on = x >= w->w - edge_grip() && w->x + x < M.area;
    if (on && !SIZER_ON)
        sx_after(M.app, 150, sizer_check, NULL);
    sizer_set(on);
}

static int col_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) x; (void) y;
    Col *c = (Col *) w;
    if (shift_held()) {
        scroll_columns(dir);
        return 1;
    }
    int was = c->top, max = c->n - rows_fit(c);
    c->follow = 0;
    c->top += dir * 3;
    if (c->top > max)
        c->top = max;
    if (c->top < 0)
        c->top = 0;
    sx_widget_redraw(w);
    return c->top != was;
}

static void git_stop(Col *c);

static void col_destroy(SxWidget *w)
{
    Col *c = (Col *) w;
    git_stop(c);
    if (c->wd >= 0)
        inotify_rm_watch(M.ino, c->wd);
    free_ents(c);
}

static int col_key(SxWidget *w, KeySym ks, const char *text, unsigned state);
static const SxClass COLUMN = { .name = "column", .paint = col_paint, .press = col_press, .key = col_key,
                                .drag = col_drag, .release = col_release, .motion = col_motion,
                                .scroll = col_scroll, .destroy = col_destroy, .swipe = 1 };

static Col *col_new(const char *path)
{
    Col *c = calloc(1, sizeof *c);
    c->base.cls = &COLUMN;
    c->base.visible = 1;
    c->base.focusable = 1;
    c->sel = -1;
    c->last_row = -1;
    c->vgrab = -1;
    c->follow = 1;
    c->anchor = -1;
    snprintf(c->path, sizeof c->path, "%s", path);
    c->git_fd = -1;
    c->wd = M.ino >= 0 ? inotify_add_watch(M.ino, path, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO |
                                                          IN_ATTRIB | IN_CLOSE_WRITE | IN_DELETE_SELF | IN_MOVE_SELF)
                       : -1;
    sx_window_add(M.win, &c->base);
    preview_raise(M.preview);           /* a column scrolled half under it: the preview gets the mouse */
    load(c);
    return c;
}

/* ---- what's shown around the columns ---- */
static void show_state_now(void);

/* the location and the title follow the selection, never a held one (Unleashed) */
static void show_state(void)
{
    void *held = HELD.col;
    HELD.col = NULL;
    show_state_now();
    HELD.col = held;
}

static void show_state_now(void)
{
    char p[PATH_MAX], t[PATH_MAX + 64];
    files_selected_path(p, sizeof p);
    char addr[PATH_MAX];
    if (net_address(p, addr, sizeof addr))     /* on a server: its address, not the mount folder */
        snprintf(p, sizeof p, "%s", addr);
    if (!M.where->focus)                /* not while a path is being typed into it */
        sx_entry_set(M.where, !strcmp(M.col[M.ac]->path, TRASH_COL) && M.col[M.ac]->sel < 0 ? _("Trash")
                              : *p && strncmp(p, "mount:", 6) ? p : _("Computer"));
    /* TRANSLATORS: "/Trash" and "/Computer" go into the window title; keep the leading slash */
    const char *folder = !strcmp(M.col[M.ac]->path, TRASH_COL) ? _("/Trash")
                       : *M.col[M.ac]->path ? strrchr(M.col[M.ac]->path, '/') : _("/Computer");
    char server[160] = "", here_addr[PATH_MAX];
    if (net_address(M.col[M.ac]->path, here_addr, sizeof here_addr)) {   /* on a server: its name too */
        const char *h = strstr(here_addr, "://") + 3, *slash = strchr(h, '/');
        int hl = (int) strcspn(h, "/");
        static char top[200];
        if (!strncmp(here_addr, "smb://", 6) && slash) {    /* "music — nas", "folder — nas" */
            const char *sh = slash + 1;
            int sl = (int) strcspn(sh, "/");
            snprintf(server, sizeof server, " — %.*s", hl, h);
            if (!(sh[sl] == '/' && sh[sl + 1])) {          /* the share's top: its name, not smb:nas:music */
                snprintf(top, sizeof top, "/%.*s", sl, sh);
                folder = top;
            }
        } else if (slash && slash[1]) {   /* "share — testbox" */
            snprintf(server, sizeof server, " — %.*s", hl, h);
        } else {                        /* the server's top: just "testbox" (the folder's name already) */
            server[0] = 0;
            if (!strncmp(here_addr, "rsh://", 6)) {     /* its folder is rsh:somehost: the name alone */
                snprintf(top, sizeof top, "/%.*s", hl, h);
                folder = top;
            }
        }
    }
    snprintf(t, sizeof t, "%s%s%s%s — millerSX", geteuid() == 0 ? _("root: ") : "",   /* never mixed up */
             CHOOSE == CH_FILE ? _("Choose a file: ") : CHOOSE == CH_FOLDER ? _("Choose a folder: ")
             : CHOOSE == CH_SAVE ? _("Save as: ") : CHOOSE ? _("Open: ") : "",
             folder && folder[1] ? folder + 1 : "/", server);
    sx_set_title(M.app, M.win->win, t);
    Col *c = M.col[M.ac];
    struct statvfs vf;
    char free_s[32] = "", s[300];
    if (statvfs(c->path, &vf) == 0)
        human_size(free_s, sizeof free_s, (long long) vf.f_bavail * (long long) vf.f_frsize);
    snprintf(s, sizeof s, ngettext("%d item", "%d items", c->n), c->n);
    if (*free_s)
        snprintf(s + strlen(s), sizeof s - strlen(s), _("   ·   %s free"), free_s);
    FolderSort fs = sort_get(c->path);
    if (fs.by != SORT_NAME || fs.reverse)
        snprintf(s + strlen(s), sizeof s - strlen(s), _("   ·   sorted by %s"), sort_describe(fs));
    int nm = marked_count();
    for (int i = 0; !nm && M.ac + 1 < M.n && i < M.col[M.ac + 1]->n; i++)
        nm += M.col[M.ac + 1]->e[i].mark;   /* marked in the gallery (the next column's) */
    if (nm)
        snprintf(s + strlen(s), sizeof s - strlen(s), ngettext("   ·   %d selected", "   ·   %d selected", nm), nm);
    if (M.hidden)
        snprintf(s + strlen(s), sizeof s - strlen(s), _("   ·   hidden files shown"));
    if (!M.message_timer)
        sx_label_set(M.status, s);
}

/* the columns after ci go; ci's picked folder opens as the next one */
static void cut_after(int ci)
{
    for (int i = ci + 1; i < M.n; i++)
        sx_widget_destroy(&M.col[i]->base);
    M.n = ci + 1;
}

static void pick(int ci, int row)
{
    Col *c = M.col[ci];
    if (row < 0 || row >= c->n)
        return;
    char tile[PATH_MAX];
    if (CHOOSE && preview_tile(M.preview, tile, sizeof tile)) {    /* the choice is here now, no longer in the gallery */
        preview_tile_clear(M.preview);
        if (ci + 2 == M.n)
            M.col[ci + 1]->sel = -1;
    }
    if (ci != M.ac && KEEP)             /* into another column, whatever the way: Space's marks are only ever in one */
        clear_marks();
    if (c->e[row].disk && c->e[row].disk->kind == DISK_SERVER) {   /* a server: only selected here (↑↓, a
                                                                     * right click); a click, Enter or → connect */
        c->sel = row;
        M.ac = ci;
        cut_after(ci);
        show_state();
        sx_widget_redraw(&c->base);
        return;
    }
    if (c->e[row].disk && (c->e[row].disk->kind == DISK_UNMOUNTED || c->e[row].disk->kind == DISK_LOCKED)) {
        c->sel = row;                   /* a stick: mounted first (unlocked first, if it is encrypted) */
        M.ac = ci;
        cut_after(ci);
        computer_mount(c->e[row].disk);
        sx_widget_redraw(&c->base);
        sx_window_relayout(M.win);
        return;
    }
    c->sel = row;
    M.ac = ci;
    M.scrolled = 0;
    keep_in_view(c);
    char p[PATH_MAX];
    join(p, sizeof p, c->path, c->e[row].name);
    if (!*p)
        return;
    /* the next column: kept if it already is this folder, else made anew */
    if (!(ci + 1 < M.n && !strcmp(M.col[ci + 1]->path, p))) {
        cut_after(ci);
        if (c->e[row].dir && M.n < MAXCOL)
            M.col[M.n++] = col_new(p);
    }
    if (CHOOSE == CH_SAVE && !c->e[row].dir && !c->e[row].disk && !c->e[row].ti)
        sx_entry_set(CH_NAME, c->e[row].name);     /* saving over this one: its name (asked later) */
    if (marked_count() > 1 && !keeping()) {     /* several picked: how many, how big together */
        char **v;
        int n = files_selected_paths(&v);
        preview_many(M.preview, v, n);
        files_free_paths(v, n);
    } else {
        preview_show(M.preview, p);
        if (c->e[row].ti) {             /* trashed: where from, and when */
            char dir[PATH_MAX];
            snprintf(dir, sizeof dir, "%s", c->e[row].ti->from);
            char *sl = strrchr(dir, '/');
            if (sl)
                *(sl == dir ? sl + 1 : sl) = 0;
            preview_detail(M.preview, _("Deleted from"), dir);
            char when[40];
            snprintf(when, sizeof when, "%.10s %.5s", c->e[row].ti->when,
                     strlen(c->e[row].ti->when) > 11 ? c->e[row].ti->when + 11 : "");
            /* TRANSLATORS: a detail label in the preview: when it went to the trash */
            preview_detail(M.preview, _("Deleted"), when);
        }
    }
    sx_window_focus(M.win, &c->base);
    for (int i = 0; i < M.n; i++)
        sx_widget_redraw(&M.col[i]->base);
    show_state();
    sx_window_relayout(M.win);
}

/* a folder: into it; a file: opened by its program */
/* ---- choosing for another program (--choose) ---- */
static SxWidget *CH_LABEL, *CH_CANCEL, *CH_OK;

static void choose_done(const char *path)
{
    if (path) {
        printf("%s\n", path);
        fflush(stdout);
    }
    M.app->quit = 1;
}

static char CH_TAKEN[PATH_MAX];             /* Save as: there already, asked about */

static void choose_replace(int button, const char *text, void *d)
{
    (void) text; (void) d;
    if (button == 1)
        choose_done(CH_TAKEN);
}

/* p, if it's the kind asked for (a file while a folder is asked for: its folder); has 0: nothing is
 * picked, p is the folder itself */
static void choose(const char *p, const char *folder, int has, int dir)
{
    if (CHOOSE == CH_SAVE) {            /* into the picked folder, else the column's; under the typed name */
        const char *name = sx_entry_get(CH_NAME);
        if (!*name || strchr(name, '/')) {
            files_message(_("A name without / is needed."));
            return;
        }
        char to[PATH_MAX];
        join(to, sizeof to, has && dir ? p : folder, name);
        struct stat st;
        if (stat(to, &st) == 0 && S_ISDIR(st.st_mode)) {
            char m[NAME_MAX + 80];
            snprintf(m, sizeof m, _("%s is there already: another name?"), name);
            files_message(m);
            return;
        }
        if (lstat(to, &st) == 0) {      /* asked here, once, for every program that saves */
            char q[NAME_MAX + 80];
            snprintf(q, sizeof q, _("\u201c%s\u201d is there already. Replace it?"), name);
            snprintf(CH_TAKEN, sizeof CH_TAKEN, "%s", to);
            static const char *const B[] = { N_("Cancel"), N_("Replace") };
            ops_ask_danger(_("Save as"), q, B, 2, choose_replace, NULL);   /* Enter alone replaces nothing */
            return;
        }
        choose_done(to);
    } else if (CHOOSE == CH_FOLDER) {
        choose_done(has && !dir ? folder : p);
    } else if (CHOOSE == CH_FILE && (!has || dir)) {
        files_message(_("Choose a file (a folder opens with a click)."));
    } else {
        choose_done(p);
    }
}

/* the folder a path is in */
static void folder_of(char *out, size_t n, const char *p)
{
    snprintf(out, n, "%s", p);
    char *sl = strrchr(out, '/');
    if (sl)
        *(sl == out ? sl + 1 : sl) = 0;
}

/* a file from the preview: double clicked there, or Enter */
static void choose_path(const char *p)
{
    char folder[PATH_MAX];
    folder_of(folder, sizeof folder, p);
    if (CHOOSE == CH_SAVE)
        sx_entry_set(CH_NAME, strrchr(p, '/') + 1);
    choose(p, folder, 1, 0);
}

/* Open: the one selected in the preview's gallery, else in the columns */
static void on_choose_ok(SxWidget *w, void *d)
{
    (void) w; (void) d;
    char p[PATH_MAX], folder[PATH_MAX];
    if (preview_tile(M.preview, p, sizeof p)) {
        struct stat st;
        folder_of(folder, sizeof folder, p);
        choose(p, folder, 1, stat(p, &st) == 0 && S_ISDIR(st.st_mode));
        return;
    }
    Col *c = M.col[M.ac];
    int has = c->sel >= 0 && c->sel < c->n;
    files_selected_path(p, sizeof p);
    choose(p, c->path, has, has && c->e[c->sel].dir);
}

static void on_choose_cancel(SxWidget *w, void *d)
{
    (void) w; (void) d;
    choose_done(NULL);
}

/* What a file you may run really is, by its first bytes: the x bit alone says little (on FAT and
 * NTFS sticks every file has it). As millerX 0.8.6 (rizitis' review, issue #5): nothing runs
 * without asking. A program says it is one and asks (Cancel the default: its name can say
 * "holiday.jpg"); a launcher (.desktop with the x bit) shows the command it would run and asks
 * (Open as text the default); a script asks; everything else opens by type. */
enum { EXEC_NO, EXEC_PROGRAM, EXEC_SCRIPT };

static int exec_kind(const char *path)
{
    struct stat st;
    if (stat(path, &st) != 0 || !S_ISREG(st.st_mode) || access(path, X_OK))
        return EXEC_NO;
    unsigned char head[4] = { 0 };
    FILE *f = fopen(path, "rb");
    if (!f)
        return EXEC_NO;
    size_t n = fread(head, 1, sizeof head, f);
    fclose(f);
    if (n >= 4 && !memcmp(head, "\177ELF", 4))
        return EXEC_PROGRAM;
    if (n >= 2 && head[0] == '#' && head[1] == '!')
        return EXEC_SCRIPT;
    return EXEC_NO;
}

static void open_by_type(const char *p)
{
    const char *r = sx_setting_get("miller", "recognise");
    if (r && !strcmp(r, "content")) {   /* by content: your program for what it really is */
        char real[128], byname[128], id[256];
        sx_mime_type(p, real, sizeof real);
        sx_mime_by_name(p, byname, sizeof byname);
        if (*real && strcmp(real, byname)) {
            sx_default_program(real, id, sizeof id);
            int n = 0;
            SxProgram **all = sx_programs_load(&n), *use = NULL, **for_it = NULL;
            for (int i = 0; i < n && *id && !use; i++)
                if (!strcmp(all[i]->id, id))
                    use = all[i];
            if (!use && sx_programs_for(all, n, real, &for_it) > 0)
                use = for_it[0];
            free(for_it);
            if (use) {
                sx_program_run(use, p);
                sx_programs_free(all, n);
                return;
            }
            sx_programs_free(all, n);
        }
    }
    char *argv[] = { "xdg-open", (char *) p, NULL };
    sx_spawn(argv, NULL);
}

static void run_here(const char *p, int terminal)
{
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", p);
    char *s = strrchr(dir, '/');
    if (s)
        *(s == dir ? s + 1 : s) = 0;
    char *argv[] = { (char *) p, NULL };
    if (terminal)
        sx_spawn_terminal(argv, dir);
    else
        sx_spawn(argv, dir);
}

static char SCRIPT[PATH_MAX];

/* in your program for plain text, whatever the file's own type (to read a launcher) */
static void open_as_text(const char *p)
{
    char id[256];
    sx_default_program("text/plain", id, sizeof id);
    int n = 0;
    SxProgram **all = sx_programs_load(&n), *use = NULL;
    for (int i = 0; i < n && *id && !use; i++)
        if (!strcmp(all[i]->id, id))
            use = all[i];
    if (use) {
        sx_program_run(use, p);
    } else {                            /* none set: ours */
        char *argv[] = { "slynxedit", (char *) p, NULL };
        sx_spawn(argv, NULL);
    }
    sx_programs_free(all, n);
}

/* ---- trusted programs (trust.c; millerX 0.8.8/0.9.0, SCerovec's wish) ----
 * Every question before something runs has a Trusted button: it runs, and from then on without the
 * question, as long as it is the same file. slynxsys → Programs → millerSX: Ask before running
 * (on), Trust system programs (on: what your distribution installed doesn't ask), the list with ✕. */
static int TRUST_WAS_CHANGED;           /* the question says "it changed since you trusted it" */

/* 1: no question needed */
static int runs_unasked(const char *p)
{
    TRUST_WAS_CHANGED = 0;
    if (!sx_setting_bool("miller", "ask-programs", 1))
        return 1;
    int t = trust_check(p);
    if (t == TRUST_YES)
        return 1;
    TRUST_WAS_CHANGED = t == TRUST_CHANGED;
    return t == TRUST_NO && sx_setting_bool("miller", "trust-system", 1) && trust_is_system(p);
}

/* the question's text, with "changed since you trusted it" in front when it is so */
static void trust_note(char *q, size_t n)
{
    if (!TRUST_WAS_CHANGED)
        return;
    char was[4096];
    snprintf(was, sizeof was, "%.*s", (int) sizeof was - 1, q);   /* shown */
    const char *note = _("You trusted this file, but it has changed since then (another file, or an update).");
    int room = (int) n - (int) strlen(note) - 3;
    snprintf(q, n, "%s\n\n%.*s", note, room > 0 ? room : 0, was);
}

static void trust_it(void)
{
    if (!trust_add(SCRIPT))
        files_message(_("It couldn't be added to the trusted programs."));
}

/* a program (ELF): Cancel / Trusted / Run, Cancel focused */
static void program_answer(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1)
        trust_it();
    if (button == 1 || button == 2)
        run_here(SCRIPT, 0);
}

static void ask_program(const char *p)
{
    snprintf(SCRIPT, sizeof SCRIPT, "%s", p);
    const char *b = strrchr(p, '/');
    char q[NAME_MAX + 600];
    snprintf(q, sizeof q, _("\u201c%s\u201d is a program. Whatever its name says, this file is a program. It runs with "
             "your rights and can do anything you can. Run it only if you trust where it came from."), b ? b + 1 : p);
    trust_note(q, sizeof q);
    /* TRANSLATORS: a button: run it, and from now on without asking (while it is the same file) */
    static const char *const B[] = { N_("Cancel"), N_("Trusted"), N_("Run") };     /* ops_ask translates them */
    ops_ask_danger(_("A program"), q, B, 3, program_answer, NULL);
}

/* a launcher (.desktop with the x bit): what it calls itself and the command it runs;
 * Cancel / Run / Open as text, Enter: Open as text */
static char SHOWN_EXEC[4096];           /* the command the question showed */
static void ask_launcher(const char *p, const SxProgram *prog);

static void launcher_answer(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1 || button == 2) {
        SxProgram *prog = sx_program_read(SCRIPT);
        if (!prog)
            return;
        /* the file was changed while you read the question: asked again, with what it says now */
        if (strcmp(prog->exec ? prog->exec : "", SHOWN_EXEC)) {
            ask_launcher(SCRIPT, prog);
            sx_program_free(prog);
            return;
        }
        if (button == 1)
            trust_it();
        sx_program_run(prog, NULL);
        sx_program_free(prog);
    } else if (button == 3) {
        open_as_text(SCRIPT);
    }
}

/* the command didn't fit in the question: Cancel / Open as text */
static void launcher_answer_cut(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1)
        open_as_text(SCRIPT);
}

static void ask_launcher(const char *p, const SxProgram *prog)
{
    if (p != SCRIPT)                    /* asked again (launcher_answer): it is SCRIPT already */
        snprintf(SCRIPT, sizeof SCRIPT, "%s", p);
    const char *b = strrchr(p, '/');
    /* the whole command, always: a long word is broken every 44 characters (on a character's
     * start), else its tail would run off the window, and the tail is where a trick hides */
    char cmd[1100];
    const char *src = prog->exec && *prog->exec ? prog->exec : _("(no command given)");
    /* what is shown is what runs: launcher_answer runs it only if the file still says exactly this */
    int cut = snprintf(SHOWN_EXEC, sizeof SHOWN_EXEC, "%s", prog->exec ? prog->exec : "") >= (int) sizeof SHOWN_EXEC;
    size_t k = 0;
    int run = 0, blank = 0;
    const char *c = src;
    for (; *c && k + 4 < sizeof cmd; c++) {
        /* spaces, tabs and line breaks in a row: one space (blank lines would push the tail out of
         * sight) */
        if (*c == ' ' || *c == '\n' || *c == '\t' || *c == '\r') {
            if (!blank)
                cmd[k++] = ' ';
            blank = 1;
            run = 0;
            continue;
        }
        blank = 0;
        int start = ((unsigned char) *c & 0xC0) != 0x80;
        if (start && ++run > 44) {
            cmd[k++] = '\n';
            run = 1;
        }
        cmd[k++] = *c;
    }
    cmd[k] = 0;
    cut |= *c != 0;                     /* not all of it fits: never run unseen */
    /* its own name, 200 bytes at most (cut on a character's start) */
    char name[210];
    snprintf(name, sizeof name, "%s", prog->name ? prog->name : "");
    if (strlen(name) > 200) {
        size_t e = 200;
        while (e > 0 && ((unsigned char) name[e] & 0xC0) == 0x80)
            e--;
        snprintf(name + e, sizeof name - e, "\u2026");
    }
    char q[NAME_MAX + 4096];
    snprintf(q, sizeof q, _("\u201c%s\u201d is a launcher. It calls itself \u201c%s\u201d and runs:\n\n%s\n\n"
             "Run it only if you trust where it came from."), b ? b + 1 : p, name, cmd);
    if (cut) {
        size_t l = strlen(q);
        snprintf(q + l, sizeof q - l, "\n\n%s", _("Its command is too long to show in full, so it isn't run from here: "
                                                    "open it as text to read all of it."));
        static const char *const BC[] = { N_("Cancel"), N_("Open as text") };
        ops_ask(_("A launcher"), q, NULL, 0, BC, 2, launcher_answer_cut, NULL);
        return;
    }
    trust_note(q, sizeof q);
    static const char *const B[] = { N_("Cancel"), N_("Trusted"), N_("Run"), N_("Open as text") };
    ops_ask(_("A launcher"), q, NULL, 0, B, 4, launcher_answer, NULL);
}

static void script_answer(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1)
        trust_it();
    if (button == 1 || button == 2)
        run_here(SCRIPT, 0);
    else if (button == 3)
        run_here(SCRIPT, 1);
    else if (button == 4)
        open_by_type(SCRIPT);
}

/* a Windows or Java program: opening it by its type runs it (Wine, Java) when they're installed,
 * with your rights, so it is asked first like any other program (security review). By the name or
 * by what it really is (a renamed .exe starts with MZ): either way. 0: not one */
enum { FOREIGN_NO, FOREIGN_WINDOWS, FOREIGN_JAVA };
static int foreign_kind(const char *p)
{
    struct stat st;
    if (stat(p, &st) != 0 || !S_ISREG(st.st_mode))
        return FOREIGN_NO;
    static const char *const WIN[] = { "application/x-ms-dos-executable", "application/x-msdownload",
                                       "application/x-dosexec", "application/vnd.microsoft.portable-executable",
                                       "application/x-msi", "application/x-ms-shortcut", "application/x-bat",
                                       "application/x-ms-ne-executable", "application/x-ms-installer", NULL };
    static const char *const JAVA[] = { "application/x-java-archive", "application/java-archive",
                                        "application/x-java-jnlp-file", NULL };
    char by[2][128];
    sx_mime_by_name(p, by[0], sizeof by[0]);
    sx_mime_type(p, by[1], sizeof by[1]);
    for (int k = 0; k < 2; k++) {
        for (int i = 0; WIN[i]; i++)
            if (!strcmp(by[k], WIN[i]))
                return FOREIGN_WINDOWS;
        for (int i = 0; JAVA[i]; i++)
            if (!strcmp(by[k], JAVA[i]))
                return FOREIGN_JAVA;
    }
    static const char *const EXT_WIN[] = { "exe", "com", "scr", "pif", "msi", "msp", "bat", "cmd", "lnk", NULL },
                             *const EXT_JAVA[] = { "jar", "jnlp", NULL };
    const char *dot = strrchr(p, '.'), *slash = strrchr(p, '/');
    if (dot && (!slash || dot > slash)) {
        for (int i = 0; EXT_WIN[i]; i++)
            if (!strcasecmp(dot + 1, EXT_WIN[i]))
                return FOREIGN_WINDOWS;
        for (int i = 0; EXT_JAVA[i]; i++)
            if (!strcasecmp(dot + 1, EXT_JAVA[i]))
                return FOREIGN_JAVA;
    }
    unsigned char head[2] = { 0 };
    FILE *f = fopen(p, "rb");
    if (f) {
        size_t n = fread(head, 1, 2, f);
        fclose(f);
        if (n == 2 && head[0] == 'M' && head[1] == 'Z')
            return FOREIGN_WINDOWS;
    }
    return FOREIGN_NO;
}

/* Cancel / Trusted / Open, Cancel focused */
static void foreign_answer(int button, const char *text, void *data)
{
    (void) text; (void) data;
    if (button == 1)
        trust_it();
    if (button == 1 || button == 2)
        open_by_type(SCRIPT);
}

static void ask_foreign(const char *p, int kind)
{
    snprintf(SCRIPT, sizeof SCRIPT, "%s", p);
    const char *b = strrchr(p, '/');
    char q[NAME_MAX + 600];
    if (kind == FOREIGN_JAVA)
        snprintf(q, sizeof q, _("“%s” is a Java program. Opening it runs it (through Java, when it's installed) "
                 "with your rights, and it can do anything you can. Open it only if you trust where it came from."),
                 b ? b + 1 : p);
    else
        snprintf(q, sizeof q, _("“%s” is a Windows program. Opening it runs it (through Wine, when it's installed) "
                 "with your rights, and it can do anything you can. Open it only if you trust where it came from."),
                 b ? b + 1 : p);
    trust_note(q, sizeof q);
    /* TRANSLATORS: buttons: don't open it; open it, and from now on without asking (while it is the
     * same file); open it this once */
    static const char *const B[] = { N_("Cancel"), N_("Trusted"), N_("Open") };
    ops_ask_danger(kind == FOREIGN_JAVA ? _("A Java program") : _("A Windows program"), q, B, 3, foreign_answer, NULL);
}

static void open_path(const char *p)
{
    size_t len = strlen(p);
    if (len > 8 && !strcmp(p + len - 8, ".desktop") && !access(p, X_OK)) {
        SxProgram *prog = sx_program_read(p);
        if (prog) {
            if (runs_unasked(p))        /* trusted (and the same file), or the system's own */
                sx_program_run(prog, NULL);
            else
                ask_launcher(p, prog);  /* never started blind: it says what it runs */
            sx_program_free(prog);
            return;
        }
    }
    int kind = exec_kind(p);
    if ((kind == EXEC_PROGRAM || kind == EXEC_SCRIPT) && runs_unasked(p)) {
        snprintf(SCRIPT, sizeof SCRIPT, "%s", p);
        run_here(SCRIPT, 0);
    } else if (kind == EXEC_PROGRAM) {
        ask_program(p);
    } else if (kind == EXEC_SCRIPT) {      /* run it blindly, or read it first? Enter: Open */
        snprintf(SCRIPT, sizeof SCRIPT, "%s", p);
        const char *b = strrchr(p, '/');
        char q[NAME_MAX + 400];
        snprintf(q, sizeof q, _("\u201c%s\u201d is a script. Run it, or open it to read what it does?"), b ? b + 1 : p);
        trust_note(q, sizeof q);
        /* TRANSLATORS: a button: open the script (to read it), not run it */
        static const char *const B[] = { N_("Cancel"), N_("Trusted"), N_("Run"), N_("Run in terminal"), N_("Open") };
        ops_ask(_("A script"), q, NULL, 0, B, 5, script_answer, NULL);
    } else if ((kind = foreign_kind(p)) != FOREIGN_NO && !runs_unasked(p)) {
        ask_foreign(p, kind);           /* .exe, .msi, .jar …: Wine or Java would run it */
    } else {
        open_by_type(p);
    }
}

static void open_entry(int ci)
{
    Col *c = M.col[ci];
    if (c->sel < 0)
        return;
    if (c->e[c->sel].disk && c->e[c->sel].disk->kind == DISK_SERVER) {    /* Enter, a double click */
        files_connect(c->e[c->sel].disk->path);
        return;
    }
    if (CHOOSE == CH_SAVE && !c->e[c->sel].dir) {   /* saving: a file opened is the name, then Save */
        on_choose_ok(NULL, NULL);
        return;
    }
    if (CHOOSE && CHOOSE != CH_FOLDER && !c->e[c->sel].dir) {     /* a file opened: that's the choice */
        char p[PATH_MAX];
        join(p, sizeof p, c->path, c->e[c->sel].name);
        choose_done(p);
        return;
    }
    if (c->e[c->sel].dir) {
        if (ci + 1 < M.n && M.col[ci + 1]->n)
            pick(ci + 1, M.col[ci + 1]->sel >= 0 ? M.col[ci + 1]->sel : 0);
        return;
    }
    char p[PATH_MAX];
    join(p, sizeof p, c->path, c->e[c->sel].name);
    if (*p)
        open_path(p);
}

/* columns from / down to path; a file is picked in its folder */
void files_go(const char *path)
{
    char real[PATH_MAX];
    if (!path || !realpath(path, real))
        snprintf(real, sizeof real, "%s", getenv("HOME") ? getenv("HOME") : "/");
    cut_after(-1);
    M.n = 0;
    M.scrolled = 0;
    M.col[M.n++] = col_new("/");
    M.ac = 0;
    if (strcmp(real, "/")) {
        char part[PATH_MAX];
        const char *s = real + 1;
        while (*s) {
            const char *e = strchr(s, '/');
            int k = e ? (int) (e - s) : (int) strlen(s);
            snprintf(part, sizeof part, "%.*s", k, s);
            Col *c = M.col[M.n - 1];
            int row = -1;
            for (int i = 0; i < c->n; i++)
                if (!strcmp(c->e[i].name, part))
                    row = i;
            if (row < 0 && part[0] == '.' && !M.hidden) {   /* inside a hidden folder: show them */
                M.hidden = 1;
                load(c);
                for (int i = 0; i < c->n; i++)
                    if (!strcmp(c->e[i].name, part))
                        row = i;
            }
            if (row < 0)
                break;
            pick(M.n - 1, row);
            if (!e)
                break;
            s = e + 1;
        }
    }
    /* a folder: the keyboard goes into it */
    if (M.col[M.ac]->sel >= 0 && M.col[M.ac]->e[M.col[M.ac]->sel].dir && M.ac + 1 < M.n)
        M.ac++;
    sx_window_focus(M.win, &M.col[M.ac]->base);
    show_state();
    sx_window_relayout(M.win);
}

void files_reload_all(void)
{
    for (int i = 0; i < M.n; i++)
        load(M.col[i]);
    /* a picked folder that went away takes its column with it */
    for (int i = 0; i < M.n - 1; i++) {
        Col *c = M.col[i];
        char p[PATH_MAX] = "";
        if (c->sel >= 0)
            join(p, sizeof p, c->path, c->e[c->sel].name);
        if (strcmp(p, M.col[i + 1]->path)) {
            cut_after(i);
            break;
        }
    }
    if (M.ac >= M.n)
        M.ac = M.n - 1;
    /* what you look at stays: a folder's list, though one of its files is picked in the column too (a click
     * or the menu in the list); several picked. Read again because of any change, it never jumps */
    if (preview_is_folder(M.preview, M.col[M.ac]->path)) {
        preview_show(M.preview, M.col[M.ac]->path);
    } else if (marked_count() > 1 && !keeping()) {
        char **v;
        int n = files_selected_paths(&v);
        if (preview_how_many(M.preview) != n)
            preview_many(M.preview, v, n);
        files_free_paths(v, n);
    } else {
        char sel[PATH_MAX];
        files_selected_path(sel, sizeof sel);
        preview_show(M.preview, sel);  /* nothing picked: the folder itself */
    }
    show_state();
    sx_window_relayout(M.win);
}

/* pick a name in the keyboard's column (after a rename, a new folder, a paste) */
void files_pick_name(const char *name)
{
    Col *c = M.col[M.ac];
    load(c);
    for (int i = 0; i < c->n; i++)
        if (!strcmp(c->e[i].name, name)) {
            pick(M.ac, i);
            return;
        }
}

SxWindow *files_window(void)
{
    return M.win;
}

int files_selected_is_dir(void)
{
    if (HELD.col)
        return HELD.dir;
    Col *c = M.col[M.ac];
    return c->sel >= 0 && c->sel < c->n && c->e[c->sel].dir;
}

/* a message in the bottom line; after a while the line shows the folder again */
static void message_over(SxApp *a, void *d)
{
    (void) a; (void) d;
    M.message_timer = 0;
    show_state();
}

void files_message(const char *text)
{
    sx_label_set(M.status, text);
    if (M.message_timer)
        sx_after_cancel(M.app, M.message_timer);
    M.message_timer = sx_after(M.app, 6000, message_over, NULL);
}

/* ---- the disk changed ---- */
static void reload_dirty(SxApp *a, void *d)
{
    (void) a; (void) d;
    M.reload_timer = 0;
    int any = 0;
    for (int i = 0; i < M.n; i++)
        any |= M.col[i]->dirty;
    if (any)
        files_reload_all();
}

static void on_inotify(SxApp *a, void *d)
{
    (void) d;
    char buf[8192] __attribute__((aligned(__alignof__(struct inotify_event))));
    ssize_t k = read(M.ino, buf, sizeof buf);
    for (char *p = buf; k > 0 && p < buf + k;) {
        struct inotify_event *e = (struct inotify_event *) p;
        for (int i = 0; i < M.n; i++)
            if (M.col[i]->wd == e->wd)
                M.col[i]->dirty = 1;
        if (e->wd == M.trash_wd && M.trash_wd >= 0 && !M.trash_timer)   /* the toolbar's trash: its icon */
            M.trash_timer = sx_after(a, 300, trash_look, NULL);
        p += sizeof *e + e->len;
    }
    if (!M.reload_timer)                /* many changes at once (a copy): read once, a moment later */
        M.reload_timer = sx_after(a, 200, reload_dirty, NULL);
}

/* ---- keys ---- */
static void type_jump(const char *text)
{
    struct timeval now;
    gettimeofday(&now, NULL);
    long ms = (now.tv_sec - M.typed_at.tv_sec) * 1000 + (now.tv_usec - M.typed_at.tv_usec) / 1000;
    M.typed_at = now;
    size_t k = strlen(M.typed);
    if (ms > 1000)
        k = 0, M.typed[0] = 0;
    int same = k && sx_fold_prefix(M.typed, text) && sx_fold_prefix(text, M.typed);   /* the same letter again: the next one */
    if (!same && k + strlen(text) < sizeof M.typed)
        strcat(M.typed, text);
    Col *c = M.col[M.ac];
    int from = same || k == 0 ? c->sel + 1 : (c->sel >= 0 ? c->sel : 0);
    char msg[96];
    for (int n = 0; n < c->n; n++) {
        int i = (from + n) % c->n;
        if (sx_fold_prefix(c->e[i].name, M.typed)) {
            pick(M.ac, i);
            snprintf(msg, sizeof msg, _("Jump: %s"), M.typed);
            files_message(msg);
            return;
        }
    }
    snprintf(msg, sizeof msg, _("Jump: %s (no match)"), M.typed);
    files_message(msg);
}

static int in_columns(void)
{
    for (int i = 0; i < M.n; i++)
        if (M.win->focus == &M.col[i]->base)
            return 1;
    return 0;
}

static void find_here(void)
{
    char p[PATH_MAX];
    files_current_folder(p, sizeof p);
    search_open(p);
}

void files_search_closed(void)
{
    char sel[PATH_MAX];
    files_selected_path(sel, sizeof sel);
    preview_show(M.preview, sel);      /* nothing picked: the folder itself */
    sx_window_focus(M.win, &M.col[M.ac]->base);
    sx_window_relayout(M.win);
}

/* the window's keys: what works wherever the keyboard is */
static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) data;
    int ctrl = state & ControlMask, alt = state & Mod1Mask;
    if (ks == XK_Escape) {
        if (M.preview && preview_cancel_drag(M.preview))
            return 1;
        for (int i = 0; i < M.n; i++) {
            Col *c = M.col[i];
            if (!c->sel_mode)
                continue;
            for (int k = 0; k < c->n; k++)
                c->e[k].mark = c->e[k].was;
            c->sel_mode = c->sel_active = 0;
            sx_drag_repeat_stop(&c->base);
            sx_widget_redraw(&c->base);
            show_state();
            return 1;
        }
    }
    if (search_key(ks, state))
        return 1;
    if (M.win->focus == M.where && ks == XK_Escape) {   /* the location: back to the columns */
        sx_window_focus(M.win, &M.col[M.ac]->base);
        show_state();
        return 1;
    }
    if (CHOOSE && ks == XK_Escape) {    /* choosing: Escape is Cancel */
        choose_done(NULL);
        return 1;
    }
    /* copy, paste, delete… are for files only while the keyboard is in the columns (a text field
     * has its own) */
    if (in_columns() && !strcmp(M.col[M.ac]->path, TRASH_COL) && M.col[M.ac]->sel >= 0) {
        if (ks == XK_Delete || ks == XK_KP_Delete) {   /* in the trash: for good, after asking */
            trash_selected(1);
            return 1;
        }
        if (ks == XK_x || ks == XK_X || ks == XK_v || ks == XK_V || ks == XK_F2)
            if (state & ControlMask || ks == XK_F2) {
                files_message(_("In the trash: Put back first (right click)."));
                return 1;
            }
    }
    if (in_columns() && ops_key(ks, state))
        return 1;
    if (ctrl && ks == XK_comma) {           /* Ctrl+, : the settings, as in most programs */
        open_settings();
        return 1;
    }
    if (in_columns() && alt && (ks == XK_Return || ks == XK_KP_Enter)) {
        char **v;
        int n = files_selected_paths(&v);
        props_open(M.app, v, n);
        return 1;
    }
    if (in_columns() && ctrl && (ks == XK_a || ks == XK_A)) {   /* all in this column */
        Col *c = M.col[M.ac];
        KEEP = 0;
        for (int i = 0; i < c->n; i++)
            c->e[i].mark = 1;
        sx_widget_redraw(&c->base);
        show_state();
        return 1;
    }
    if (in_columns() && !ctrl && ks == XK_Escape && marked_count()) {
        clear_marks();
        show_state();
        return 1;
    }
    if (ctrl) {
        switch (ks) {
        case XK_f:
        case XK_F:
            find_here();
            return 1;
        case XK_d:
        case XK_D:
            places_add_here();
            return 1;
        case XK_l:
        case XK_L:
            sx_window_focus(M.win, M.where);
            sx_entry_select(M.where, 0, -1);
            return 1;
        case XK_h:
        case XK_H:
            M.hidden = !M.hidden;
            files_reload_all();
            return 1;
        case XK_n:
        case XK_N: {
            char p[PATH_MAX];
            files_current_folder(p, sizeof p);
            new_window(p);
            return 1;
        }
        case XK_w:
        case XK_W:
        case XK_q:
        case XK_Q:
            sx_window_close(M.win);
            return 1;
        }
        return 0;
    }
    if (alt) {
        if (ks == XK_Up) {
            if (M.ac > 0)
                pick(M.ac - 1, M.col[M.ac - 1]->sel);
            return 1;
        }
        if (ks == XK_Home && !TRASHWIN) {
            files_go(getenv("HOME") ? getenv("HOME") : "/");
            return 1;
        }
        if (ks == XK_slash && !TRASHWIN) {
            computer_open();
            return 1;
        }
        return 0;
    }
    if (ks == XK_F5) {
        files_reload_all();
        return 1;
    }
    if (ks == XK_F9 && !(state & (ControlMask | ShiftMask | Mod1Mask))) {    /* fold the way here */
        fold(!M.folded);
        return 1;
    }
    return 0;
}

/* ---- + - *: many marked at once, as in mc. They stay as Space's do ---- */
static char BY_NAME_IN[PATH_MAX];       /* the folder it was asked in */
static int BY_NAME_ON;                  /* + mark, - unmark */

static void marks_made(Col *c)
{
    KEEP = marked_count() > 0;
    c->anchor = -1;
    sx_widget_redraw(&c->base);
    if (c->sel >= 0)
        pick(M.ac, c->sel);             /* the preview: this one again, not "several" */
    show_state();
}

static void by_name_answer(int button, const char *text, void *data)
{
    (void) data;
    Col *c = M.col[M.ac];
    if (button < 1 || !text || !*text || strcmp(c->path, BY_NAME_IN))
        return;
    char pat[NAME_MAX * 2 + 8];         /* no * ? [ in it: a part of the name is enough */
    snprintf(pat, sizeof pat, strpbrk(text, "*?[") ? "%s" : "*%s*", text);
    int hits = 0;
    for (int i = 0; i < c->n; i++) {
        const char *name = c->e[i].ti ? sx_base_name(c->e[i].ti->from) : c->e[i].name;
        if ((c->e[i].dir && button == 2) || fnmatch(pat, name, FNM_CASEFOLD) != 0)
            continue;
        c->e[i].mark = BY_NAME_ON;
        hits++;
    }
    marks_made(c);
    if (!hits)
        files_message(_("Nothing found."));
}

/* 1: the key was one of the three */
static int marks_key(char k)
{
    Col *c = M.col[M.ac];
    if (CHOOSE || !*c->path || !c->n)   /* one is chosen there; Computer's disks aren't files */
        return 0;
    if (k == '*') {
        for (int i = 0; i < c->n; i++)
            c->e[i].mark = !c->e[i].mark;
        marks_made(c);
        return 1;
    }
    /* what is asked for first: the ending of the one the keyboard is on */
    const char *dot = c->sel >= 0 && !c->e[c->sel].dir && !c->e[c->sel].ti ? strrchr(c->e[c->sel].name, '.') : NULL;
    char first[NAME_MAX + 8];
    snprintf(first, sizeof first, "*%s", dot && dot != c->e[c->sel].name ? dot : "");
    snprintf(BY_NAME_IN, sizeof BY_NAME_IN, "%s", c->path);
    BY_NAME_ON = k == '+';
    static const char *const B[] = { N_("Cancel"), N_("Files and folders"), N_("Files") };
    ops_ask(BY_NAME_ON ? _("Mark by name") : _("Unmark by name"), _("Which ones? * stands for anything."), first, -1, B, 3,
            by_name_answer, NULL);
    return 1;
}

/* the column the keyboard is in: moving, opening, typing a name */
static int col_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) w;
    if (state & (ControlMask | Mod1Mask))
        return 0;
    Col *c = M.col[M.ac];
    int r = rows_fit(c);
    if (ks == XK_Menu || (ks == XK_F10 && (state & ShiftMask))) {   /* the right-click menu, by keyboard */
        if (keeping() && (c->sel < 0 || !c->e[c->sel].mark))
            clear_marks();              /* on one not marked: it alone, as a right click there */
        MENU_BY_KEY = 1;
        context_menu(c->sel >= 0);
        MENU_BY_KEY = 0;
        return 1;
    }
    if (ks == XK_space || ks == XK_Insert || ks == XK_KP_Insert) {
        struct timeval now;
        gettimeofday(&now, NULL);
        long ms = (now.tv_sec - M.typed_at.tv_sec) * 1000 + (now.tv_usec - M.typed_at.tv_usec) / 1000;
        if (ks == XK_space && *M.typed && ms <= 1000) {     /* in the middle of a name being typed */
            type_jump(" ");
            return 1;
        }
        if (CHOOSE || c->sel < 0 || c->sel >= c->n || c->e[c->sel].disk)
            return 1;                   /* one is chosen there; a disk isn't a file */
        c->e[c->sel].mark = !c->e[c->sel].mark;
        KEEP = marked_count() > 0;
        c->anchor = -1;
        pick(M.ac, c->sel < c->n - 1 ? c->sel + 1 : c->sel);
        sx_widget_redraw(&c->base);
        show_state();
        return 1;
    }
    int range = (state & ShiftMask) && (ks == XK_Up || ks == XK_Down || ks == XK_Page_Up || ks == XK_Page_Down ||
                                        ks == XK_Home || ks == XK_End);
    if (range && c->n) {                /* Shift+arrows: from where it began to the new row, marked */
        int kept = keeping();           /* beside those of Space */
        if (c->anchor < 0 || !marked_count()) {
            c->anchor = c->sel >= 0 ? c->sel : 0;
            for (int i = 0; i < c->n; i++)
                c->e[i].was = kept && c->e[i].mark;
        }
        int to = ks == XK_Up ? c->sel - 1 : ks == XK_Down ? c->sel + 1 : ks == XK_Page_Up ? c->sel - r
               : ks == XK_Page_Down ? c->sel + r : ks == XK_Home ? 0 : c->n - 1;
        to = to < 0 ? 0 : to >= c->n ? c->n - 1 : to;
        int a = c->anchor < to ? c->anchor : to, b = c->anchor < to ? to : c->anchor;
        for (int i = 0; i < c->n; i++)
            c->e[i].mark = (i >= a && i <= b) || (kept && c->e[i].was);
        int keep = c->anchor;
        pick(M.ac, to);
        c->anchor = keep;
        return 1;
    }
    if (ks == XK_Up || ks == XK_Down || ks == XK_Page_Up || ks == XK_Page_Down || ks == XK_Home || ks == XK_End ||
        ks == XK_Left || ks == XK_BackSpace || ks == XK_Right) {
        int into = ks == XK_Right && c->sel >= 0 && c->e[c->sel].dir;
        if (!keeping() || into || ((ks == XK_Left || ks == XK_BackSpace) && M.ac > 0))
            clear_marks();              /* another column: marks are only ever in one */
        c->anchor = -1;
    }
    switch (ks) {
    case XK_Up:
        pick(M.ac, c->sel > 0 ? c->sel - 1 : 0);
        return 1;
    case XK_Down:
        pick(M.ac, c->sel < c->n - 1 ? c->sel + 1 : c->n - 1);
        return 1;
    case XK_Page_Up:
        pick(M.ac, c->sel - r > 0 ? c->sel - r : 0);
        return 1;
    case XK_Page_Down:
        pick(M.ac, c->sel + r < c->n ? c->sel + r : c->n - 1);
        return 1;
    case XK_Home:
        pick(M.ac, 0);
        return 1;
    case XK_End:
        pick(M.ac, c->n - 1);
        return 1;
    case XK_Right:
        if (c->sel >= 0 && (c->e[c->sel].dir || (c->e[c->sel].disk && c->e[c->sel].disk->kind == DISK_SERVER)))
            open_entry(M.ac);
        return 1;
    case XK_Left:
    case XK_BackSpace:
        if (M.ac > 0 && folded_n())     /* out of the first column shown: all back */
            fold(0);
        if (M.ac > 0)
            pick(M.ac - 1, M.col[M.ac - 1]->sel);
        return 1;
    case XK_Return:
    case XK_KP_Enter:
        if (keeping() && c->sel >= 0 && c->e[c->sel].dir)
            clear_marks();
        open_entry(M.ac);
        return 1;
    case XK_Tab:
    case XK_ISO_Left_Tab:
        return 1;                       /* the keyboard stays in the columns */
    }
    if (text && strchr("+-*", text[0]) && text[0] && !text[1]) {
        struct timeval now;             /* not in the middle of a name being typed: my-file */
        gettimeofday(&now, NULL);
        long ms = (now.tv_sec - M.typed_at.tv_sec) * 1000 + (now.tv_usec - M.typed_at.tv_usec) / 1000;
        if ((!*M.typed || ms > 1000) && marks_key(text[0]))
            return 1;
    }
    if (text && (unsigned char) text[0] > ' ' && text[0] != 0x7f) {
        type_jump(text);
        return 1;
    }
    return 0;
}

/* ---- the columns scrolled sideways, by pixels ---- */
static int max_xoff(void)
{
    return M.total > M.area ? M.total - M.area : 0;
}

static void scroll_to(int x)
{
    int max = max_xoff();
    x = x < 0 ? 0 : x > max ? max : x;
    if (x == M.xoff)
        return;
    M.xoff = x;
    M.scrolled = 1;
    sx_window_relayout(M.win);
}

/* the wheel: by notches (dir -1 left, 1 right) */
static void scroll_columns(int dir)
{
    scroll_to(M.xoff + dir * sx_pt(M.app, 60));
}

/* the bar under the columns: where the shown part is among all; click or drag it */
typedef struct {
    SxWidget base;
    int grab_dx;                    /* where in the thumb it was taken, -1: not dragging */
} HBar;

static void hbar_thumb(SxWidget *w, int *x, int *tw)
{
    int total = M.total > 0 ? M.total : 1, max = max_xoff();
    *tw = (int) ((long) w->w * M.area / total);
    if (*tw < sx_pt(w->win->app, 18))
        *tw = sx_pt(w->win->app, 18);
    *x = max > 0 ? (int) ((long) (w->w - *tw) * M.xoff / max) : 0;
}

static void hbar_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_fill(c, &t->sidebar, w->x, w->y, w->w, w->h);
    int x, tw, m = sx_pt(a, 1.5);
    hbar_thumb(w, &x, &tw);
    sx_rrect(c, w->hover || w->pressed ? &t->dim : &t->border, w->x + x, w->y + m, tw, w->h - 2 * m,
             (w->h - 2 * m) / 2);
}

/* the thumb's left edge to x: the columns follow, pixel by pixel */
static void hbar_to(SxWidget *w, int x)
{
    int tx, tw;
    hbar_thumb(w, &tx, &tw);
    if (w->w <= tw)
        return;
    scroll_to((int) ((long) x * max_xoff() / (w->w - tw)));
}

static void hbar_press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    HBar *b = (HBar *) w;
    if (button == 4 || button == 6) {
        scroll_columns(-1);
        return;
    }
    if (button == 5 || button == 7) {
        scroll_columns(1);
        return;
    }
    if (button != 1)
        return;
    int tx, tw;
    hbar_thumb(w, &tx, &tw);
    if (x < tx || x >= tx + tw) {       /* on the track: the thumb jumps there */
        hbar_to(w, x - tw / 2);
        hbar_thumb(w, &tx, &tw);
    }
    b->grab_dx = x - tx;
}

static void hbar_drag(SxWidget *w, int x, int y)
{
    (void) y;
    HBar *b = (HBar *) w;
    if (b->grab_dx >= 0)
        hbar_to(w, x - b->grab_dx);
}

static void hbar_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    ((HBar *) w)->grab_dx = -1;
}

static int hbar_scroll(SxWidget *w, int x, int y, int dir)
{
    (void) w; (void) x; (void) y;
    scroll_columns(dir);
    return 1;
}

static const SxClass HBAR = { .name = "columns-bar", .paint = hbar_paint, .press = hbar_press,
                              .drag = hbar_drag, .release = hbar_release, .scroll = hbar_scroll };

/* ---- folding (random_guy, LQ): working deep down, the columns on the way there out of sight ----
 * F9 folds every column left of the keyboard's into a narrow strip in front ("‹" and how many);
 * the fold follows as you go deeper. F9 again, a click on the strip, or Left out of the first
 * column shown: all back. Off unless pressed; each window starts unfolded. */
static int folded_n(void) { return M.folded && !search_is_open() ? M.ac : 0; }

static void strip_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    XftColor fill;
    sx_color_mix(a, &t->bg, &t->accent, w->hover ? 18 : 8, &fill);
    sx_fill(c, &fill, w->x, w->y, w->w, w->h);
    sx_fill(c, &t->border, w->x + w->w - 1, w->y, 1, w->h);
    char n[16];
    snprintf(n, sizeof n, "%d", folded_n());
    int fh = sx_font_height(a->font), y = w->y + sx_pt(a, 7.5);
    sx_text(c, a->font, &t->fg, w->x + (w->w - sx_text_width(a, a->font, "‹")) / 2, y, "‹");
    sx_text(c, a->font, &t->dim, w->x + (w->w - sx_text_width(a, a->font, n)) / 2, y + fh + sx_pt(a, 3), n);
}

static void strip_motion(SxWidget *w, int x, int y)
{
    (void) x; (void) y;
    char tip[120];
    snprintf(tip, sizeof tip, ngettext("%d folder on the way here, folded (F9). Click: all back",
                                       "%d folders on the way here, folded (F9). Click: all back",
                                       (unsigned long) folded_n()), folded_n());
    sx_tip(w, w->x, w->y, w->w, w->h, tip);
}

static void fold(int on)
{
    M.folded = on;
    if (M.foldbtn)
        sx_button_set_kind(M.foldbtn, on ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    M.scrolled = 0;                 /* the keyboard's column in view again */
    sx_window_relayout(M.win);
}

static void on_fold_button(SxWidget *w, void *d)
{
    (void) w;
    (void) d;
    fold(!M.folded);
    if (M.ac >= 0 && M.ac < M.n)    /* the keys back to the columns, not left on the button */
        sx_window_focus(M.win, &M.col[M.ac]->base);
}

static void strip_press(SxWidget *w, int x, int y, int button)
{
    (void) w; (void) x; (void) y;
    if (button == 1)
        fold(0);
}

static const SxClass STRIP = { .name = "fold-strip", .paint = strip_paint, .motion = strip_motion,
                               .press = strip_press };

/* ---- the row along the top ---- */
/* Up: the folder above, the one we came from picked in it (as Backspace) */
static void on_up(SxWidget *w, void *d)
{
    (void) w; (void) d;
    search_close();
    if (M.ac > 0)
        pick(M.ac - 1, M.col[M.ac - 1]->sel);
}

static void on_home(SxWidget *w, void *d)
{
    (void) w; (void) d;
    search_close();
    files_go(getenv("HOME") ? getenv("HOME") : "/");
}

/* ---- our own program file replaced (an update) while we run: offer a restart (millerX 0.9.0) ----
 * The folder it lives in is watched (a package tool puts a new file in its place: another inode);
 * a moment after the last change it is looked at. slynxsys → Programs → millerSX → "Offer a restart
 * when millerSX was updated", on by default. The restart starts the new file in this folder. */
static void size_save(SxWindow *w, void *d);
static char SELF_EXE[PATH_MAX];
static struct stat SELF_ST;
static int SELF_FD = -1, SELF_TIMER, SELF_UPDATED, SELF_ASKED;

static void self_restart(void)
{
    char label[200];
    double frac;
    if (ops_jobs(label, sizeof label, &frac)) {
        files_message(_("Not now: files are still being copied, moved or packed. Restart when that is done."));
        return;
    }
    char here[PATH_MAX];
    if (TRASHWIN)
        snprintf(here, sizeof here, "--trash");
    else if (M.n && *M.col[M.ac]->path && strcmp(M.col[M.ac]->path, TRASH_COL))
        files_current_folder(here, sizeof here);
    else
        snprintf(here, sizeof here, "%s", getenv("HOME") ? getenv("HOME") : "/");
    size_save(M.win, NULL);             /* the new one opens as big as this one */
    char *argv[] = { SELF_EXE, here, NULL };
    execv(SELF_EXE, argv);
    files_message(_("The new millerSX couldn't be started: close this window and open it again."));
}

static void self_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked; (void) data;
    SELF_ASKED = 0;
    if (button == 1)
        self_restart();
}

static void self_notice(void)
{
    if (!SELF_UPDATED || SELF_ASKED || CHOOSE || !sx_setting_bool("miller", "update-notice", 1))
        return;
    SELF_ASKED = 1;
    const char *b[2] = { _("Later"), _("Restart now") };
    SxAskOpts o = { 0 };
    sx_ask_full(M.app, M.win, _("millerSX was updated"),
                _("millerSX was updated. Restart to use the new version (this window comes back where it is)."),
                b, 2, &o, self_answer, NULL);
}

static void self_check(SxApp *a, void *d)
{
    (void) a; (void) d;
    SELF_TIMER = 0;
    struct stat st;
    if (SELF_UPDATED || stat(SELF_EXE, &st) != 0)
        return;
    if (st.st_dev == SELF_ST.st_dev && st.st_ino == SELF_ST.st_ino && st.st_mtime == SELF_ST.st_mtime &&
        st.st_size == SELF_ST.st_size)
        return;                         /* touched, not replaced */
    SELF_UPDATED = 1;
    self_notice();
}

static void self_event(SxApp *a, void *d)
{
    (void) d;
    char buf[4096] __attribute__((aligned(__alignof__(struct inotify_event))));
    const char *base = strrchr(SELF_EXE, '/') + 1;
    int ours = 0;
    ssize_t k;
    while ((k = read(SELF_FD, buf, sizeof buf)) > 0)
        for (char *p = buf; p < buf + k;) {
            struct inotify_event *e = (struct inotify_event *) p;
            if (e->len && !strcmp(e->name, base))
                ours = 1;
            p += sizeof *e + e->len;
        }
    if (ours) {                         /* let the package tool finish first */
        if (SELF_TIMER)
            sx_after_cancel(a, SELF_TIMER);
        SELF_TIMER = sx_after(a, 2000, self_check, NULL);
    }
}

static void self_watch(SxApp *a)
{
    ssize_t n = readlink("/proc/self/exe", SELF_EXE, sizeof SELF_EXE - 1);
    if (n <= 0 || (size_t) n >= sizeof SELF_EXE - 1)
        return;
    SELF_EXE[n] = 0;
    if (strstr(SELF_EXE, " (deleted)") || stat(SELF_EXE, &SELF_ST) != 0 || !strrchr(SELF_EXE, '/'))
        return;
    char dir[PATH_MAX];
    snprintf(dir, sizeof dir, "%s", SELF_EXE);
    *strrchr(dir, '/') = 0;
    SELF_FD = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    if (SELF_FD < 0)
        return;
    if (inotify_add_watch(SELF_FD, *dir ? dir : "/", IN_CREATE | IN_MOVED_TO | IN_CLOSE_WRITE | IN_ATTRIB) < 0 ||
        !sx_watch(a, SELF_FD, self_event, NULL)) {
        close(SELF_FD);
        SELF_FD = -1;
    }
}

/* ---- a stick plugged in: tell (Automount off), or mount it and open a window (on) ----
 * As millerX 0.9.0: a notice with what arrived (name, device, file system, size) and Mount, then where
 * it was mounted; Safe to remove at the end (SCerovec's stick-shift way). slynxsys → Programs →
 * millerSX → Automount (off by default): it mounts itself and opens in a new window. */
static void devices_changed(void)
{
    computer_reload(NULL);              /* only when the Computer column is shown */
}

static void automounted(const char *mount, const char *err, void *d)
{
    (void) d;
    if (!err && mount && *mount)
        new_window(mount);
    else if (err && *err)
        files_message(err);
}

typedef struct {
    char obj[192];
    int state;
} Arrived;

static void computer_open(void);

static void arrived_answer(int button, const char *text, int ticked, void *data)
{
    (void) text; (void) ticked;
    Arrived *x = data;
    UdRow r;
    if (button == 1) {                  /* Show: its row in the Computer column */
        computer_open();
        Col *c = M.col[0];
        for (int i = 0; ud_row(x->obj, &r) && i < c->n; i++)
            if (c->e[i].disk && !strcmp(c->e[i].disk->obj, x->obj)) {
                c->sel = i;
                sx_widget_redraw(&c->base);
            }
    } else if (button == 2 && ud_row(x->obj, &r)) {
        if (r.state == UD_MOUNTED) {    /* Open */
            files_go(r.mount);
        } else {                        /* Mount / Unlock… */
            Disk k = { 0 };
            snprintf(k.obj, sizeof k.obj, "%s", x->obj);
            snprintf(k.dev, sizeof k.dev, "%s", r.dev);
            k.kind = r.state == UD_LOCKED ? DISK_LOCKED : DISK_UNMOUNTED;
            computer_open();
            computer_mount(&k);
        }
    }
    free(x);
}

static void device_arrived(const UdRow *r)
{
    if (CHOOSE || TRASHWIN || geteuid() == 0 || !ud_devices_ours())
        return;                         /* a picker, the trash, root, or another window takes it */
    if (r->state == UD_UNMOUNTED && r->automount && sx_setting_bool("miller", "automount", 0)) {
        ud_mount(M.win, r->obj, automounted, NULL);
        return;
    }
    Arrived *x = calloc(1, sizeof *x);
    if (!x)
        return;
    snprintf(x->obj, sizeof x->obj, "%s", r->obj);
    char what[256], text[600];
    snprintf(what, sizeof what, "%s, %s, %s", r->dev, *r->fs ? r->fs : "?", r->size);
    const char *third;
    if (r->state == UD_MOUNTED) {
        snprintf(text, sizeof text, _("%s (%s) is mounted at %s"), r->name, what, r->mount);
        third = _("Open");
    } else if (r->state == UD_LOCKED) {
        snprintf(text, sizeof text, _("%s plugged in (%s). It is encrypted."), r->name, what);
        third = _("Unlock…");
    } else {
        snprintf(text, sizeof text, _("%s plugged in (%s)."), r->name, what);
        third = _("Mount");
    }
    const char *b[3] = { _("Close"), _("Show"), third };
    SxAskOpts o = { 0 };
    sx_ask_full(M.app, M.win, _("A stick was plugged in"), text, b, 3, &o, arrived_answer, x);
}

/* ---- the Computer column: alone on the left, a disk opens to the right ---- */
static unsigned long COMPUTER_SIG;
static int COMPUTER_TIMER;

static void computer_watch(SxApp *a, void *d)
{
    (void) d;
    COMPUTER_TIMER = 0;
    if (!M.n || *M.col[0]->path)
        return;                         /* not shown any more */
    unsigned long sig = computer_signature();
    if (sig != COMPUTER_SIG)
        computer_reload(NULL);          /* a stick came or went, something was mounted */
    COMPUTER_TIMER = sx_after(a, 2000, computer_watch, NULL);
}

static void computer_open(void)
{
    search_close();
    cut_after(-1);
    M.n = 0;
    M.scrolled = 0;
    COMPUTER_SIG = computer_signature();
    M.col[M.n++] = col_new("");
    M.ac = 0;
    preview_show(M.preview, NULL);
    sx_window_focus(M.win, &M.col[0]->base);
    show_state();
    files_message(_("Computer: click a disk to open it; a stick mounts with a click, right click removes it safely."));
    sx_window_relayout(M.win);
    if (!COMPUTER_TIMER)
        COMPUTER_TIMER = sx_after(M.app, 2000, computer_watch, NULL);
}

void computer_reload(const char *go_to)
{
    if (!M.n || *M.col[0]->path)
        return;
    Col *c = M.col[0];
    COMPUTER_SIG = computer_signature();
    load(c);
    int row = -1;
    for (int i = 0; go_to && i < c->n; i++)
        if (!strcmp(c->e[i].name, go_to))
            row = i;
    if (row >= 0) {                     /* just mounted: open it */
        pick(0, row);
        if (M.n > 1)
            M.ac = 1;
        sx_window_focus(M.win, &M.col[M.ac]->base);
    } else if (c->sel < 0 || (c->e[c->sel].disk && (c->e[c->sel].disk->kind == DISK_UNMOUNTED ||
                                                     c->e[c->sel].disk->kind == DISK_LOCKED ||
                                                     c->e[c->sel].disk->kind == DISK_SERVER))) {
        cut_after(0);                   /* the open one is gone (unplugged, removed) */
        M.ac = 0;
        preview_show(M.preview, NULL);
    }
    show_state();
    sx_window_relayout(M.win);
}

static void on_root(SxWidget *w, void *d)
{
    (void) w; (void) d;
    computer_open();
}

/* Enter in the location: there, if it exists (~ is your home) */
/* ---- network places through slynx-mount (sftp://; it asks what ssh asks, in its own windows) ---- */
/* servers being connected right now (the mount is already listed while ssh still tries): their
 * rows say "connecting…" until slynx-mount answers */
static char CONNECTING[8][160];

static int connecting(const char *name)
{
    for (int i = 0; i < 8; i++)
        if (CONNECTING[i][0] && !strcmp(CONNECTING[i], name))
            return 1;
    return 0;
}

static void net_connected(SxApp *a, int code, const char *out, void *d)
{
    (void) a;
    char *slot = d;
    if (slot)
        slot[0] = 0;                    /* answered: no longer connecting */
    if (!*M.col[0]->path)
        computer_reload(NULL);
    char line[PATH_MAX + 200];
    snprintf(line, sizeof line, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (code == 0 && line[0] == '/') {
        files_message("");
        files_go(line);                 /* the server's folder, like any other */
    } else if (code == 127) {
        files_message(_("Network places need slynx-mount, which isn't installed."));
    } else {
        files_message(*line ? line : _("It couldn't be connected."));
    }
}

static void net_connect(const char *url)
{
    char m[600];
    snprintf(m, sizeof m, _("Connecting to %s…"), url);
    files_message(m);
    char *slot = NULL;                  /* the server's name, as its mount folder is called */
    int rsh = !strncmp(url, "rsh://", 6);
    const char *h = !strncmp(url, "sftp://", 7) ? url + 7 : rsh ? url + 6 : NULL;
    for (int i = 0; h && i < 8 && !slot; i++)
        if (!CONNECTING[i][0]) {
            slot = CONNECTING[i];
            snprintf(slot, sizeof CONNECTING[0], "%s%.*s", rsh ? "rsh:" : "", (int) strcspn(h, "/"), h);
        }
    if (!strncmp(url, "smb://", 6)) {   /* smb://[user@]nas/music → smb:nas:music */
        const char *s = url + 6, *at = strchr(s, '@'), *sl = strchr(s, '/');
        if (at && (!sl || at < sl))
            s = at + 1;
        sl = strchr(s, '/');
        const char *share = sl ? sl + 1 : "";
        for (int i = 0; sl && i < 8 && !slot; i++)
            if (!CONNECTING[i][0]) {
                slot = CONNECTING[i];
                snprintf(slot, sizeof CONNECTING[0], "smb:%.*s:%.*s", (int) (sl - s), s, (int) strcspn(share, "/"), share);
            }
    }
    if (slot && !*M.col[0]->path)
        sx_widget_redraw(&M.col[0]->base);
    char *argv[] = { (char *) "slynx-mount", (char *) url, NULL };
    if (sx_run_async(M.app, argv, NULL, NULL, SX_RUN_STDERR, net_connected, slot) < 0) {
        if (slot)
            slot[0] = 0;
        files_message(_("Network places need slynx-mount, which isn't installed."));
    }
}

void files_connect(const char *url)
{
    net_connect(url);
}

static void connect_answer(int button, const char *text, void *d)
{
    (void) d;
    if (button == 1 && text && *text)
        net_connect(text);
}

static void connect_ask_answer(int button, const char *text, int ticked, void *d)
{
    (void) ticked;
    connect_answer(button, text, d);
}

/* Computer → Connect to server…: an address, then the server's folder opens */
static void connect_ask(void)
{
    static const char *const B[] = { N_("Cancel"), N_("Connect") };
    const char *b[2] = { _(B[0]), _(B[1]) };
    /* your servers from ~/.ssh/config, offered as you type */
    static char names[64][128], where[64][256], urls[64][140];
    const char *words[64];
    int all = sx_ssh_servers(names, where, 64), ns = 0;
    for (int i = 0; i < all; i++) {
        if (sx_server_hidden(names[i], where[i]))
            continue;
        snprintf(urls[ns], sizeof urls[ns], "sftp://%.127s/", names[i]);
        words[ns] = urls[ns];
        ns++;
    }
    SxAskOpts o = { .value = "sftp://", .select_to = -1, .suggest = words, .n_suggest = ns };
    sx_ask_full(M.app, M.win, _("Connect to server"),
                _("The address: sftp://you@server/folder (your ssh keys and ~/.ssh/config work as they are), "
                  "smb://server/share, or rsh://server (no encryption: only on networks you trust)."),
                b, 2, &o, connect_ask_answer, NULL);
}

static void disconnected(SxApp *a, int code, const char *out, void *d)
{
    (void) a; (void) d;
    char line[600];
    snprintf(line, sizeof line, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    files_message(code == 0 ? _("Disconnected.") : *line ? line : _("It couldn't be disconnected."));
    computer_reload(NULL);
}

static void on_where(SxWidget *w, void *d)
{
    (void) d;
    const char *t = sx_entry_get(w);
    if (net_url(t)) {                   /* a server: slynx-mount connects */
        search_close();
        net_connect(t);
        return;
    }
    char p[PATH_MAX];
    if (t[0] == '~' && (t[1] == '/' || !t[1]))
        snprintf(p, sizeof p, "%s%s", getenv("HOME") ? getenv("HOME") : "", t + 1);
    else
        snprintf(p, sizeof p, "%s", t);
    struct stat st;
    if (!*p)
        return;
    if (stat(p, &st) != 0) {
        char m[PATH_MAX + 40];
        snprintf(m, sizeof m, _("There's no %s."), p);
        files_message(m);
        return;
    }
    search_close();
    files_go(p);
}

static void on_marks(SxWidget *w, void *d)
{
    (void) d;
    places_menu(w);
}

static void on_find(SxWidget *w, void *d)
{
    (void) w; (void) d;
    if (search_is_open())
        search_close();
    else
        find_here();
}

static void menu_new_window(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    char p[PATH_MAX];
    files_current_folder(p, sizeof p);
    new_window(p);
}

/* its settings live in slynxsys (the rule): open it there, on millerSX's tab */
static void open_settings(void)
{
    char *argv[] = { "slynxsys", "--page", "desktop/programs/millersx", NULL };
    sx_spawn(argv, NULL);
}

static void menu_settings(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    open_settings();
}

static void menu_find(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    find_here();
}

static void menu_hidden(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    M.hidden = !M.hidden;
    files_reload_all();
}

/* a menu from the gallery is over (its action done): the columns as they were */
static void gallery_restore(SxApp *a, void *d)
{
    (void) a; (void) d;
    if (!GAL.on)
        return;
    GAL.on = 0;
    if (GAL.ci < M.n && GAL.ac < M.n) {
        M.col[GAL.ci]->sel = GAL.sel < M.col[GAL.ci]->n ? GAL.sel : -1;
        M.ac = GAL.ac;
        for (int i = 0; i < M.n; i++)
            sx_widget_redraw(&M.col[i]->base);
        show_state();
    }
}

/* Unleashed: a folder held still under a drag for a moment opens (its column comes to the right), so
 * the drop can go down into it. Not the dragged folder itself, not left of the column the drag came
 * from in this window (that column would go away under it). Timed by the drag's own position updates
 * (they come again every 100 ms while the mouse is still): our timers don't run inside a drag. */
#define SPRING_MS 700
static struct {
    void *col;
    int row;
    struct timeval since;
} SPRING;

static void drop_mark(void *col, int row)
{
    if (DROPHL.col == col && DROPHL.row == row)
        return;
    DROPHL.col = col, DROPHL.row = row;
    sx_window_redraw(M.win);
    sx_window_flush(M.win);             /* seen now: inside our own drag nothing else paints */
}

static int dragged(const char *path)
{
    for (int i = 0; i < NDRAGGING; i++)
        if (!strcmp(DRAGGING[i], path))
            return 1;
    return 0;
}

/* where a drop at x, y would go, as dropped() decides it: a folder's row, else the column's folder;
 * the trash column as a whole; nowhere in Computer, or onto a dragged folder itself */
static void drop_target(int x, int y)
{
    for (int i = 0; i < M.n; i++) {
        Col *c = M.col[i];
        SxWidget *cw = &c->base;
        if (!cw->visible || x < cw->x || x >= cw->x + cw->w || y < cw->y || y >= cw->y + cw->h)
            continue;
        if (!*c->path) {
            drop_mark(NULL, -1);
            return;
        }
        if (!strcmp(c->path, TRASH_COL)) {
            drop_mark(c, -1);
            return;
        }
        int row = c->top + (y - cw->y - bar_h(c)) / row_h(M.app);
        if (y - cw->y >= bar_h(c) && row >= 0 && row < c->n && c->e[row].dir) {
            char p[PATH_MAX];
            join(p, sizeof p, c->path, c->e[row].name);
            drop_mark(dragged(p) ? NULL : c, dragged(p) ? -1 : row);
            return;
        }
        drop_mark(c, -1);
        return;
    }
    drop_mark(NULL, -1);
}

static void drop_over(SxWindow *win, int x, int y, int gone, void *data)
{
    (void) win; (void) data;
    if (gone) {
        SPRING.col = NULL;
        drop_mark(NULL, -1);
        return;
    }
    drop_target(x, y);                  /* where it would land: framed */
    if (!unleashed()) {
        SPRING.col = NULL;
        return;
    }
    Col *c = NULL;
    int ci = -1;
    for (int i = 0; i < M.n; i++) {
        SxWidget *w = &M.col[i]->base;
        if (w->visible && x >= w->x && x < w->x + w->w && y >= w->y + bar_h(M.col[i]) && y < w->y + w->h)
            c = M.col[i], ci = i;
    }
    int row = c ? c->top + (y - c->base.y - bar_h(c)) / row_h(M.app) : -1;
    if (!c || row < 0 || row >= c->n || !c->e[row].dir || virtual_col(c->path) ||
        (DRAG_FROM >= 0 && ci < DRAG_FROM) || (row == c->sel && M.n > ci + 1)) {
        SPRING.col = NULL;              /* not a folder, not allowed, or open already */
        return;
    }
    char p[PATH_MAX];
    join(p, sizeof p, c->path, c->e[row].name);
    if (HELD.col && !strcmp(p, HELD.path)) {   /* the dragged folder itself: never */
        SPRING.col = NULL;
        return;
    }
    struct timeval now;
    gettimeofday(&now, NULL);
    if (SPRING.col != c || SPRING.row != row) {
        SPRING.col = c, SPRING.row = row, SPRING.since = now;
        return;
    }
    long ms = (now.tv_sec - SPRING.since.tv_sec) * 1000 + (now.tv_usec - SPRING.since.tv_usec) / 1000;
    if (ms < SPRING_MS)
        return;
    SPRING.col = NULL;
    pick(ci, row);                      /* its column comes to the right, as a click does */
    sx_window_flush(M.win);             /* seen now: inside our own drag nothing else paints */
}

static void held_over(SxApp *a, void *d)
{
    (void) a; (void) d;
    held_clear();
}

static void menu_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
    if (GAL.on)                         /* the menu says "done" before its action runs: after it */
        sx_after(M.app, 0, gallery_restore, NULL);
    if (HELD.col)                       /* a held one's menu: let go after its action, too */
        sx_after(M.app, 0, held_over, NULL);
}

static void menu_root(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    char f[PATH_MAX];
    files_current_folder(f, sizeof f);
    root_open(M.app, *f ? f : "/");
}

static void about_answer(int button, void *data)
{
    (void) button; (void) data;
}

static void menu_about(SxMenu *m, int item, void *d)
{
    (void) m; (void) item; (void) d;
    const char *const B[] = { _("Close") };
    sx_ask(M.app, M.win, _("About millerSX"),
           _("millerSX: the file manager of slynx, Miller columns from / to where you are. millerX's way, "
           "on slynx's own toolkit, without GTK.\n\nGPL-3.0-or-later · overcatbe"), B, 1, about_answer, NULL);
}

static void on_menu(SxWidget *w, void *d)
{
    (void) d;
    SxMenu *m = sx_menu_new(M.app);
    sx_menu_add(m, _("New window\tCtrl+N"), menu_new_window, NULL);
    sx_menu_add(m, _("Settings…\tCtrl+,"), menu_settings, NULL);
    sx_menu_add(m, _("Search here…\tCtrl+F"), menu_find, NULL);
    if (root_offered())
        sx_menu_add(m, _("Open this folder as root…"), menu_root, NULL);
    sx_menu_add_separator(m);
    sx_menu_add_check(m, _("Hidden files\tCtrl+H"), M.hidden, menu_hidden, NULL);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("About millerSX"), menu_about, NULL);
    sx_menu_on_done(m, menu_done, NULL);
    Window child;
    int rx, ry;
    XTranslateCoordinates(M.app->dpy, M.win->win, DefaultRootWindow(M.app->dpy), w->x, w->y + w->h, &rx, &ry,
                          &child);
    sx_menu_popup(m, rx, ry, 0);
}

/* ---- a job's bar: how far a copy has come, its text on it ---- */
static void jobbar_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    char l[300];
    double f;
    if (!ops_jobs(l, sizeof l, &f))
        return;
    int r = sx_line_px(a, t->radius);
    sx_rrect(c, &t->surface, w->x, w->y, w->w, w->h, r);
    if (f >= 0) {
        int fw = (int) (w->w * f);
        if (fw > 0)
            sx_rrect(c, &t->accent, w->x, w->y, fw < 2 * r ? 2 * r : fw, w->h, r);
    }
    char fit[300];
    sx_text_fit(a, a->font, l, w->w - sx_pt(a, 12), fit, sizeof fit);
    int tx = w->x + sx_pt(a, 6), ty = w->y + (w->h - sx_font_height(a->font)) / 2;
    sx_text(c, a->font, &t->fg, tx, ty, fit);
    if (f > 0) {                        /* over the filled part: the text in the accent's own colour */
        sx_canvas_clip(c, w->x, w->y, (int) (w->w * f), w->h);
        sx_text(c, a->font, &t->accent_text, tx, ty, fit);
        sx_canvas_unclip(c);
    }
}

static const SxClass JOBBAR = { .name = "jobbar", .paint = jobbar_paint };

static void on_job_cancel(SxWidget *w, void *d)
{
    (void) w; (void) d;
    ops_job_cancel();
}

static int JOBS_SHOWN;

void files_jobs_changed(void)
{
    char l[300];
    double f;
    int n = ops_jobs(l, sizeof l, &f);
    if (!!n != JOBS_SHOWN) {            /* it comes or goes: the status line makes room */
        JOBS_SHOWN = !!n;
        sx_window_relayout(M.win);
    }
    if (M.jobbar)
        sx_widget_redraw(M.jobbar);
}

/* ---- the preview's width: dragged at its left edge (preview.c), double click: as it was ---- */
static int PREV_W;                      /* 1 = SX_STORED pt; 0: a third of the window */

void files_preview_width(int real_px)
{
    PREV_W = real_px > 0 ? (int) (sx_to_pt(M.app, real_px) / SX_STORED) : 0;
    sx_window_relayout(M.win);
}

int files_window_width(void)
{
    return M.win->w;
}

/* ---- the window ---- */
static SxWidget *ROOTBAR;               /* running as root: a red bar over everything says so (millerX) */
static int ROOTBAR_H;

static void layout(SxWindow *w, void *d)
{
    (void) d;
    SxApp *a = w->app;
    int pad = sx_pt(a, 6), gap = sx_pt(a, 4.5), sw, sh, y0 = pad;
    if (ROOTBAR) {
        sx_widget_size(ROOTBAR, &sw, &sh);
        ROOTBAR_H = sh + 2 * pad;
        sx_widget_place(ROOTBAR, pad, pad, w->w - 2 * pad, sh);
        y0 = ROOTBAR_H + pad;
    }
    /* the top: Up Home /  [ location ]  Search Menu; the trash window: Trash, its order, Empty, Menu */
    int bh = 0, x = pad;
    if (TRASHWIN) {
        SxWidget *hide[] = { M.up, M.home, M.root, M.marks, M.where, M.find, M.trash, M.foldbtn };
        for (int i = 0; i < 8; i++)
            sx_widget_show(hide[i], 0);
        bh = sx_control_height(a);
        sx_widget_size(T_LABEL, &sw, &sh);
        sx_widget_place(T_LABEL, x, y0 + (bh - sh) / 2, sw, sh);
        x += sw + 3 * gap;
        for (int i = 0; i < 4; i++) {
            sx_widget_size(T_SORT[i], &sw, &sh);
            sx_widget_place(T_SORT[i], x, y0 + (bh - sh) / 2, sw, sh);
            x += sw + 2 * gap;
        }
        int rx2 = w->w - pad;
        sx_widget_size(M.menu, &sw, &sh);
        rx2 -= sw;
        sx_widget_place(M.menu, rx2, y0, sw, bh);
        sx_widget_size(T_EMPTY, &sw, &sh);
        rx2 -= gap + sw;
        sx_widget_place(T_EMPTY, rx2, y0, sw, bh);
        goto top_done;
    }
    SxWidget *left[] = { M.up, M.home, M.root, M.marks, M.trash }, *right[] = { M.find, M.foldbtn, M.menu };
    for (int i = 0; i < 4; i++) {
        sx_widget_size(left[i], &sw, &sh);
        bh = sh > bh ? sh : bh;
    }
    for (int i = 0; i < 5; i++) {
        if (!left[i]->visible)          /* the trash: when slynxsys says so */
            continue;
        sx_widget_size(left[i], &sw, &sh);
        sx_widget_place(left[i], x, y0, sw, bh);
        x += sw + gap;
    }
    int rx = w->w - pad;
    for (int i = 2; i >= 0; i--) {
        sx_widget_size(right[i], &sw, &sh);
        rx -= sw;
        sx_widget_place(right[i], rx, y0, sw, bh);
        rx -= gap;
    }
    sx_widget_place(M.where, x + gap, y0, rx - x - 2 * gap, bh);
top_done:;
    int top = y0 + bh + pad;
    if (search_is_open())
        top += search_place_bar(pad, top, w->w - 2 * pad) + pad;
    sx_widget_size(M.status, &sw, &sh);
    int bottom = w->h - sh - 2 * pad;
    char jl[300];
    double jf;
    if (ops_jobs(jl, sizeof jl, &jf)) { /* on the right of the status line: the bar and Cancel */
        int cw, chh, ch = sx_control_height(a), bw = w->w / 3;
        sx_widget_size(M.jobcancel, &cw, &chh);
        sx_widget_place(M.jobcancel, w->w - pad - cw, bottom + pad + (sh - ch) / 2, cw, ch);
        sx_widget_place(M.jobbar, w->w - 2 * pad - cw - bw, bottom + pad + (sh - ch) / 2, bw, ch);
        sx_widget_show(M.jobbar, 1);
        sx_widget_show(M.jobcancel, 1);
        sx_widget_place(M.status, pad, bottom + pad, w->w - 4 * pad - cw - bw, sh);
    } else {
        sx_widget_show(M.jobbar, 0);
        sx_widget_show(M.jobcancel, 0);
        sx_widget_place(M.status, pad, bottom + pad, w->w - 2 * pad, sh);
    }
    if (CHOOSE) {                       /* the bar: what's asked for, Cancel, Open */
        int ch = sx_control_height(a), cx = w->w - pad, bw2, bh2;
        bottom -= ch + pad;
        SxWidget *bs[] = { CH_OK, CH_CANCEL };
        for (int i = 0; i < 2; i++) {
            sx_widget_size(bs[i], &bw2, &bh2);
            cx -= bw2;
            sx_widget_place(bs[i], cx, bottom + pad / 2, bw2, ch);
            cx -= gap;
        }
        sx_widget_size(CH_LABEL, &bw2, &bh2);
        sx_widget_place(CH_LABEL, pad, bottom + pad / 2 + (ch - bh2) / 2, bw2, bh2);
        if (CH_NAME) {                  /* saving: the name, from after the label to the buttons */
            int nx = pad + bw2 + gap;
            sx_widget_place(CH_NAME, nx, bottom + pad / 2, cx - nx, ch);
        }
        bottom -= pad / 2;
    }
    /* the columns get what the preview leaves (it keeps at least a third), each as wide as it was
     * dragged; more than fit scroll sideways. The newest are shown unless scrolled by hand. */
    /* its least width: slynxsys → Programs → millerSX (millerX's "Preview minimum width") */
    int pmin = sx_pt(a, sx_setting_int("miller", "preview-min-pt", (int) lround(sx_setting_int("miller", "preview-min", 280, 150, 900) * 0.75), 112, 675));
    int pw = w->w / 3 > pmin ? w->w / 3 : pmin;
    if (PREV_W > 0) {                   /* dragged wider or narrower at its edge: kept */
        pw = sx_pt(a, PREV_W * SX_STORED);
        if (pw < pmin)
            pw = pmin;
        if (pw > w->w - sx_pt(a, 225))
            pw = w->w - sx_pt(a, 225);
    }
    int searching = search_is_open(), left_ac = 0, right_ac = 0;
    int fold_n = folded_n(), strip = fold_n > 0 ? sx_pt(a, 22.5) : 0;     /* F9: the strip in front */
    int room = w->w - pw - strip;
    M.total = 0;
    for (int i = fold_n; i < M.n; i++) {
        if (i == M.ac)
            left_ac = M.total;
        M.total += col_width(M.col[i]->path);
        if (i == M.ac)
            right_ac = M.total;
    }
    M.area = M.total < room ? M.total : room;
    if (searching)
        M.area = room;
    if (!M.scrolled) {
        M.xoff = max_xoff();
        if (left_ac < M.xoff)           /* the keyboard's column stays in view */
            M.xoff = left_ac;
        (void) right_ac;
    }
    if (M.xoff > max_xoff())
        M.xoff = max_xoff();
    if (M.xoff < 0)
        M.xoff = 0;
    int bar = M.total > M.area && !searching ? sx_pt(a, 7.5) : 0;
    sx_widget_show(M.hbar, bar > 0);
    if (bar)
        sx_widget_place(M.hbar, strip, bottom - bar, M.area, bar);
    sx_widget_show(M.strip, strip > 0);
    if (strip)
        sx_widget_place(M.strip, 0, top, strip, bottom - top);
    x = strip - M.xoff;
    for (int i = 0; i < M.n; i++) {
        if (i < fold_n) {           /* folded into the strip */
            sx_widget_show(&M.col[i]->base, 0);
            continue;
        }
        int cw = col_width(M.col[i]->path);
        int on = !searching && x + cw > strip && x < strip + M.area;
        sx_widget_show(&M.col[i]->base, on);
        if (on) {
            sx_widget_place(&M.col[i]->base, x, top, cw, bottom - top - bar);
            if (M.col[i]->follow)           /* scrolled by hand: stays where it was put */
                keep_in_view(M.col[i]);
            clamp_top(M.col[i]);
        }
        x += cw;
    }
    x = strip + M.area;
    if (searching)
        search_place_list(0, top, x, bottom - top);
    sx_widget_place(M.preview, x, top, w->w - x, bottom - top);
}
static void paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    SxTheme *t = &w->app->theme;
    sx_fill(c, &t->bg, 0, 0, w->w, w->h);
    if (ROOTBAR)
        sx_fill(c, &t->danger, 0, 0, w->w, ROOTBAR_H);
}

/* the window's size, kept for the next start (~/.local/state/slynx/miller-window) */
static void size_file(char *out, size_t n)
{
    const char *st = getenv("XDG_STATE_HOME"), *h = getenv("HOME");
    if (st && *st)
        snprintf(out, n, "%s/slynx/miller-window", st);
    else
        snprintf(out, n, "%s/.local/state/slynx/miller-window", h ? h : "/tmp");
}

static void size_save(SxWindow *w, void *d)
{
    (void) d;
    if (CHOOSE)
        return;
    char p[PATH_MAX];
    size_file(p, sizeof p);
    sx_mkdirs_for(p, 0755);
    FILE *f = fopen(p, "w");
    if (f) {
        fprintf(f, "%d %d %d\n", (int) lround(sx_to_pt(w->app, w->w) / SX_STORED), (int) lround(sx_to_pt(w->app, w->h) / SX_STORED), PREV_W);
        fclose(f);
    }
}

/* ---- files dropped on us (from millerSX itself, millerX, Thunar, a browser …), as millerX:
 * onto a folder's row: into it, else into the column's folder; Ctrl copy, Shift move, both links,
 * Alt asks; none: moved on the same disk, else copied ---- */
static struct {
    char **paths;
    int n;
    char dest[PATH_MAX];
} DROPPED;

static void drop_choice(SxMenu *m, int item, void *d)
{
    (void) m; (void) item;
    int what = (int) (intptr_t) d;
    if (what == 2)
        ops_link_into(DROPPED.paths, DROPPED.n, DROPPED.dest);
    else
        ops_transfer(DROPPED.paths, DROPPED.n, DROPPED.dest, what == 1);
}

static void dropped(SxWindow *w, char **paths, int n, void *data)
{
    (void) data;
    int x, y;
    sx_drop_where(w, &x, &y);
    char dest[PATH_MAX] = "";
    for (int i = 0; i < M.n && !*dest; i++) {
        Col *c = M.col[i];
        SxWidget *cw = &c->base;
        if (!cw->visible || x < cw->x || x >= cw->x + cw->w || y < cw->y || y >= cw->y + cw->h)
            continue;
        int row = c->top + (y - cw->y - bar_h(c)) / row_h(M.app);
        if (y - cw->y >= bar_h(c) && row >= 0 && row < c->n && c->e[row].dir)
            join(dest, sizeof dest, c->path, c->e[row].name);
        else
            snprintf(dest, sizeof dest, "%s", c->path);
        if (!*dest)                     /* a folder whose path doesn't fit: its column then, never "" */
            snprintf(dest, sizeof dest, "%s", c->path);
    }
    if (!*dest)
        files_current_folder(dest, sizeof dest);
    if (!strcmp(dest, TRASH_COL) || !strncmp(dest, TRASH_COL, strlen(TRASH_COL))) {   /* onto the trash */
        int ok = 0;
        for (int i = 0; i < n; i++)
            ok += ops_to_trash(paths[i]) == 0;
        char msg[120];
        snprintf(msg, sizeof msg, ok == n ? ngettext("%d in the trash.", "%d in the trash.", ok)
                                       : ngettext("Only %d of them went to the trash.", "Only %d of them went to the trash.", ok), ok);
        files_message(msg);
        files_reload_all();
        files_trash_changed();
        return;
    }
    for (int i = 0; i < DROPPED.n; i++)
        free(DROPPED.paths[i]);
    free(DROPPED.paths);
    DROPPED.paths = calloc((size_t) n, sizeof *DROPPED.paths);
    DROPPED.n = n;
    for (int i = 0; i < n; i++)
        DROPPED.paths[i] = strdup(paths[i]);
    snprintf(DROPPED.dest, sizeof DROPPED.dest, "%s", dest);
    unsigned mods = sx_pointer_mods(M.win);
    if ((mods & Mod1Mask) || sx_drop_action(w) == 3) {   /* Alt, or a right-button drag: asked */
        SxMenu *m = sx_menu_new(M.app);
        static const char *const NAMES[3] = { N_("Copy here"), N_("Move here"), N_("Link here") };
        for (int k = 0; k < 3; k++)
            sx_menu_add(m, _(NAMES[k]), drop_choice, (void *) (intptr_t) k);
        sx_menu_add_separator(m);
        sx_menu_add(m, _("Cancel"), NULL, NULL);
        sx_menu_popup_at_pointer(m, 1);
        return;
    }
    if ((mods & (ControlMask | ShiftMask)) == (ControlMask | ShiftMask)) {
        ops_link_into(paths, n, dest);
        return;
    }
    int move;
    if (mods & ControlMask)
        move = 0;
    else if (mods & ShiftMask)
        move = 1;
    else {                              /* none: moved on the same disk, else copied */
        struct stat a, b;
        move = stat(paths[0], &a) == 0 && stat(dest, &b) == 0 && a.st_dev == b.st_dev;
    }
    ops_transfer(paths, n, dest, move);
}

int main(int argc, char **argv)
{
    sx_language_init();
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        printf("%s", _("usage: millersx [FOLDER | FILE]\n  the slynx file manager: Miller columns from / to there\n"
               "       millersx --choose file|folder|any [FOLDER]\n  choose one for another program: its path on stdout\n"));
        return 0;
    }
    if (argc > 1 && !strcmp(argv[1], "--dbus"))     /* "Show in folder" for other programs: fm1.c */
        return fm1_serve(argv[0][0] == '/' ? argv[0] : "millersx");
    const char *start = argc > 1 ? argv[1] : NULL;
    if (start && !strcmp(start, "--trash")) {      /* the trash in a window of its own */
        TRASHWIN = 1;
        start = NULL;
    }
    if (argc > 2 && !strcmp(argv[1], "--choose")) {
        CHOOSE = !strcmp(argv[2], "file") ? CH_FILE : !strcmp(argv[2], "folder") ? CH_FOLDER
               : !strcmp(argv[2], "save") ? CH_SAVE : CH_ANY;
        start = argc > 3 ? argv[3] : NULL;
        if (CHOOSE == CH_SAVE)          /* --choose save NAME [FOLDER] */
            start = argc > 4 ? argv[4] : NULL;
    }
    SxApp *a = sx_open();
    if (!a) {
        fprintf(stderr, "millersx: no X display\n");
        return 1;
    }
    signal(SIGCHLD, SIG_IGN);           /* programs we open are not ours to wait for (after sx_open,
                                         * which puts it back to the default) */
    M.app = a;
    M.argv0 = argv[0];
    read_settings();
    cache_auto_clean();                 /* the shared thumbnail cache tidied, at most once a day */
    a->on_settings = settings_saved;
    M.ino = inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
    M.trash_wd = -1;
    if (M.ino >= 0 && !CHOOSE) {        /* the home's trash, for the toolbar's trash (made by the first trashing) */
        char th[PATH_MAX], ti[PATH_MAX + 8];
        trash_home(th, sizeof th);
        snprintf(ti, sizeof ti, "%s/info", th);
        M.trash_wd = inotify_add_watch(M.ino, ti, IN_CREATE | IN_DELETE | IN_MOVED_FROM | IN_MOVED_TO);
    }
    int ww = 1200, wh = 720;            /* as big as it was last time */
    {
        char sp[PATH_MAX];
        size_file(sp, sizeof sp);
        FILE *f = CHOOSE ? NULL : fopen(sp, "r");
        int sw0, sh0, pw0 = 0;
        if (f && fscanf(f, "%d %d %d", &sw0, &sh0, &pw0) >= 2 && sw0 >= 640 && sh0 >= 360 && sw0 < 10000 && sh0 < 10000)
            ww = sw0, wh = sh0, PREV_W = pw0 > 0 && pw0 < 10000 ? pw0 : 0;
        if (f)
            fclose(f);
    }
    M.win = sx_window_new(a, CHOOSE == CH_FILE ? _("Choose a file") : CHOOSE == CH_FOLDER ? _("Choose a folder")
                             : CHOOSE ? _("Open") : "millerSX", ww * SX_STORED, wh * SX_STORED, 480, 270, paint, NULL, NULL);
    sx_window_main(M.win);
    M.win->on_destroy = size_save;
    if (geteuid() == 0)
        ROOTBAR = sx_label_new(M.win, _("You are root: every change here is made as root."), SX_LABEL_BOLD);
    if (CHOOSE) {
        CH_LABEL = sx_label_new(M.win, CHOOSE == CH_SAVE ? _("Save as") : CHOOSE == CH_FILE ? _("Choose a file: double click it, or Open")
                                       : CHOOSE == CH_FOLDER ? _("Choose a folder: pick it, then Open")
                                       : _("A folder or a file: pick it, then Open"), SX_LABEL_BOLD);
        CH_CANCEL = sx_button_new(M.win, _("Cancel"), SX_BUTTON_NORMAL);
        /* TRANSLATORS: a button: take the chosen file or folder */
        CH_OK = sx_button_new(M.win, CHOOSE == CH_SAVE ? _("Save") : _("Open"), SX_BUTTON_ACCENT);
        if (CHOOSE == CH_SAVE) {
            CH_NAME = sx_entry_new(M.win, argc > 3 ? argv[3] : "", _("the file's name"));
            sx_widget_on_change(CH_NAME, on_choose_ok, NULL);   /* Enter in it: Save */
        }
        sx_widget_on_change(CH_CANCEL, on_choose_cancel, NULL);
        sx_widget_on_change(CH_OK, on_choose_ok, NULL);
        M.win->on_close = NULL;
    }
    sx_window_take_drops(M.win, dropped, NULL);     /* files dragged here: copied, moved or linked */
    sx_window_drop_over(M.win, drop_over, NULL);    /* Unleashed: a folder held under a drag opens */
    M.win->on_key = on_key;
    M.win->layout = layout;
    M.up = sx_button_new(M.win, _("Up"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.up, on_up, NULL);
    M.home = sx_button_new(M.win, _("Home"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.home, on_home, NULL);
    M.root = sx_button_new(M.win, "/", SX_BUTTON_NORMAL);
    sx_widget_on_change(M.root, on_root, NULL);
    M.marks = sx_button_new(M.win, "★", SX_BUTTON_NORMAL);
    sx_widget_on_change(M.marks, on_marks, NULL);
    M.trash = sx_button_new(M.win, _("Trash"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.trash, on_trash_button, NULL);
    sx_button_on_menu(M.trash, on_trash_button_menu, NULL);
    sx_widget_show(M.trash, 0);         /* trash_button_update shows it, with its icon */
    M.where = sx_entry_new(M.win, "", _("A folder or file, then Enter"));
    sx_widget_on_change(M.where, on_where, NULL);
    sx_entry_paths(M.where, 0);         /* what's on disk under it as you type; Tab fills in */
    M.find = sx_button_new(M.win, _("Search"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.find, on_find, NULL);
    M.menu = sx_button_new(M.win, _("Menu"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.menu, on_menu, NULL);
    M.foldbtn = sx_button_new(M.win, _("Fold"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.foldbtn, on_fold_button, NULL);
    sx_button_set_icon(M.foldbtn, "view-left-close", _("Fold the columns on the way here (F9)"));
    /* icons like millerX, the words in their tips; an icon missing: the word */
    sx_button_set_icon(M.up, "go-up", _("Up: the folder above (Alt+Up)"));
    sx_button_set_icon(M.home, "user-home", _("Home (Alt+Home)"));
    sx_button_set_icon(M.root, "computer", _("Computer: disks, USB sticks (Alt+/)"));
    sx_button_set_icon(M.marks, "user-bookmarks", _("Places and bookmarks (Ctrl+D adds this folder)"));
    sx_button_set_icon(M.find, "edit-find", _("Search here (Ctrl+F)"));
    sx_button_set_icon(M.menu, "open-menu", _("Menu"));
    M.strip = calloc(1, sizeof(SxWidget));
    M.strip->cls = &STRIP;
    sx_window_add(M.win, M.strip);
    sx_widget_show(M.strip, 0);
    HBar *hb = calloc(1, sizeof *hb);
    hb->base.cls = &HBAR;
    hb->grab_dx = -1;
    sx_window_add(M.win, &hb->base);
    M.hbar = &hb->base;
    M.status = sx_label_new(M.win, "", SX_LABEL_DIM);
    M.jobbar = calloc(1, sizeof(SxWidget));
    M.jobbar->cls = &JOBBAR;
    sx_window_add(M.win, M.jobbar);
    M.jobcancel = sx_button_new(M.win, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(M.jobcancel, on_job_cancel, NULL);
    sx_widget_show(M.jobbar, 0);
    sx_widget_show(M.jobcancel, 0);
    M.preview = preview_new(M.win);
    ops_init(a);
    search_init(M.win);
    if (M.ino >= 0)
        sx_watch(a, M.ino, on_inotify, NULL);
    trash_button_update();              /* all widgets there: the toolbar's trash shown, its icon */
    trash_net_init(a);
    if (TRASHWIN) {                     /* Trash, its order along the top, Empty trash… */
        T_LABEL = sx_label_new(M.win, _("Trash"), SX_LABEL_HEADING);
        /* TRANSLATORS: the trash window's sort order choices */
        static const char *const ORDER[4] = { N_("Name"), N_("Deleted"), N_("Original place"), N_("Size") };
        for (int i = 0; i < 4; i++) {
            T_SORT[i] = sx_radio_new(M.win, _(ORDER[i]), 41, T_ORDER[i] == TRASH_SORT);
            sx_widget_on_change(T_SORT[i], on_trash_sort, (void *) (intptr_t) i);
        }
        T_EMPTY = sx_button_new(M.win, _("Empty trash…"), SX_BUTTON_NORMAL);
        sx_widget_on_change(T_EMPTY, on_trash_empty, NULL);
        files_open_trash();
    } else {
        files_go(start ? start : getenv("HOME") ? getenv("HOME") : "/");
    }
    if (CH_NAME) {                      /* saving: typing goes into the name, up to its ending selected */
        const char *nm = sx_entry_get(CH_NAME), *dot = strrchr(nm, '.');
        sx_window_focus(M.win, CH_NAME);
        sx_entry_select(CH_NAME, 0, dot && dot != nm ? (int) (dot - nm) : -1);
    }
    ud_start(a, devices_changed, device_arrived);     /* sticks and disks from udisks2 */
    if (!CHOOSE)
        self_watch(a);                  /* an update while we run: Restart now */
    sx_main(a);
    sx_close(a);
    return 0;
}
