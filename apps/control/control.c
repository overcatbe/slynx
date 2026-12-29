/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxcontrol: everything at once, on the Super key (or the touch handle), over the whole desktop.
 *
 * slynx has no panels: the desktop stays free. Tap Super (slynx-wm starts us) and this takes the
 * whole screen, the desktop darkened behind it: the PC's name top left, date and
 * time top right with the system (battery, sound, network, tray) and the last messages under it;
 * under the name your pinned programs, big enough for fingers, with All apps (every program, page
 * by page) and Settings (slynxsys); under them every open window as a live picture, whichever
 * workspace it is on (a small W2 says where, when there is more than one). No search: programs
 * are in the menu. Super again, Esc or a tap on empty space closes it; choosing something too.
 * Everything is drawn from the theme, like every slynx program.
 *
 * The windows come from the window manager's _NET_CLIENT_LIST; their pictures are the ones the
 * compositor keeps (sx_draw_window). Choosing one sends _NET_ACTIVE_WINDOW: slynx-wm brings it
 * back, minimised or not.
 *
 * The tray's icons (tray.c) sit at the top right: what programs gave slynx's watcher. A click opens
 * the program, a middle click does its second thing, a right click asks for its menu. */
#include "slynx.h"
#include "nav.h"
#include "tray.h"
#include "launchers.h"
#include "status.h"                     /* the bar's: network and sound, told, not asked */
#include "sysinfo.h"                    /* the meters: the same code as slynxsys → Monitor */
#include "gpu.h"
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <stdint.h>
#include <X11/keysym.h>
#include <ctype.h>
#include <dirent.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <sys/wait.h>
#include <unistd.h>

#define MAX_WIN (MAX_ROWS * PER_ROW)
#define MAX_ROWS 9                      /* with workspaces: a row each (8 at most), and one for those on all */
#define PER_ROW 8                       /* cards in a workspace's row (without workspaces: in all); more: the last says how many */
#define MAX_PROG 60                     /* tiles on one page (pinned, or a page of All apps) */

typedef struct {
    SxWidget base;
    Window win;
    char title[256];
    int minimized, active;
    int ws;                             /* its workspace, 0-based; -1: on all of them */
    int more;                           /* the last card of a row with more windows: how many more */
} Card;

/* a program to start, or a thing on the desktop to open: its icon (slynx's, or its letter), its
 * name small under it */
typedef struct {
    SxWidget base;
    SxProgram *app;                       /* a program, or NULL: a file */
    char label[256];
    SxImage *img;
    char letter[2];                 /* no picture: the letter, written */
} Tile;
static void tile_set(Tile *t, SxProgram *app);

static struct {
    SxApp *app;
    SxWindow *win;
    SxWidget *backdrop, *host, *clock, *date, *meters, *battery, *volume, *net, *tray;
    HwLive live;                        /* the meters' last reading */
    Gpu gpu;                            /* the first graphics card that says how busy it is */
    int has_gpu;
    TrayItem tray_items[MAX_TRAY];
    SxWidget *tray_cells[MAX_TRAY];
    int n_tray, tray_tip_y, tray_right;
    SxWidget *h_win, *h_pin, *h_sys, *h_note, *quiet, *note, *hints, *none;
    SxWidget *all, *settings, *prev, *next, *page_label;
    SxWidget *h_clip, *clip;            /* slynxclip's history, when it keeps one */
    Window clip_owner;                  /* slynxclip's window */
    char clip_texts[8][130];
    const char *clip_rows[8];
    int n_clip;
    Card *cards[MAX_WIN];
    int n_cards;
    /* with two workspaces or more: the cards a row per workspace (those on all of them first), each
     * row in the order its windows came; a crowded row makes its cards smaller (layout) */
    SxWidget *row_label[MAX_ROWS];
    int n_rows, row_first[MAX_ROWS], row_n[MAX_ROWS];
    Tile *prog[MAX_PROG];               /* the tiles shown now */
    SxProgram *prog_app[MAX_PROG];
    int n_prog;
    SxProgram **list;                   /* what the tiles go through: the pinned ones, or all */
    int n_list, all_mode, page, per_page;
    SxProgram **apps;
    int n_apps;
    Conf conf;
    char pins[MAX_LAUNCHERS][256];          /* pinned here (control.conf), in their order */
    int n_pins;
    SxWidget *no_pins;
    Window all_windows[256];
    int n_all;
    int n_ws, ws;                           /* how many workspaces; the one we are on */
} C;

static void close_all(void)
{
    sx_window_close(C.win);
}

/* ---- starting things ---- */

/* ---- the windows, from the window manager ---- */
static Atom atom(const char *name)
{
    return XInternAtom(C.app->dpy, name, False);
}

static unsigned char *prop(Window w, Atom name, Atom type, unsigned long *n)
{
    Atom t;
    int fmt;
    unsigned long after;
    unsigned char *v = NULL;
    *n = 0;
    if (XGetWindowProperty(C.app->dpy, w, name, 0, 1024, False, type, &t, &fmt, n, &after, &v) != Success)
        return NULL;
    return v;
}

static void title_of(Window w, char *out, size_t size)
{
    sx_title_of(C.app->dpy, w, out, size);
    if (!*out)
        snprintf(out, size, _("(no title)"));
}

static int is_minimized(Window w)
{
    unsigned long n;
    Atom *st = (Atom *) prop(w, atom("_NET_WM_STATE"), XA_ATOM, &n);
    int hidden = 0;
    for (unsigned long i = 0; st && i < n; i++)
        hidden |= st[i] == atom("_NET_WM_STATE_HIDDEN");
    if (st)
        XFree(st);
    return hidden;
}

static void read_windows(void)
{
    unsigned long n;
    Window *list = (Window *) prop(C.app->root, atom("_NET_CLIENT_LIST"), XA_WINDOW, &n);
    C.n_all = 0;
    for (unsigned long i = 0; list && i < n && C.n_all < 256; i++)
        C.all_windows[C.n_all++] = list[i];         /* in the order they came (slynx-wm keeps them so) */
    if (list)
        XFree(list);
}

/* ---- workspaces (slynx-wm's, EWMH): which there are, which a window is on ---- */
static long card_prop(Window w, const char *name, long dflt)
{
    unsigned long n;
    long *v = (long *) prop(w, atom(name), XA_CARDINAL, &n);
    long r = v && n ? v[0] : dflt;
    if (v)
        XFree(v);
    return r;
}

static void read_ws(void)
{
    C.n_ws = (int) card_prop(C.app->root, "_NET_NUMBER_OF_DESKTOPS", 1);
    C.ws = (int) card_prop(C.app->root, "_NET_CURRENT_DESKTOP", 0);
    if (C.n_ws < 1)
        C.n_ws = 1;
}

static void fill(void);

static void activate(Window w)
{
    XEvent ev = { .xclient = { .type = ClientMessage, .window = w, .message_type = atom("_NET_ACTIVE_WINDOW"),
                               .format = 32, .data.l = { 2, CurrentTime, 0 } } };
    XSendEvent(C.app->dpy, C.app->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(C.app->dpy);
    close_all();
}

/* ---- a window card: its picture, its title ---- */
static void card_paint(SxWidget *w, SxCanvas *c)
{
    Card *k = (Card *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    int r = sx_line_px(a, t->radius), pad = sx_pt(a, 6), bw = sx_pt(a, 1.5) > 1 ? sx_pt(a, 1.5) : 2;
    const XftColor *ring = w->focus || w->hover || k->active ? &t->accent : &t->border;
    sx_rrect_border(c, &t->surface, ring, w->x, w->y, w->w, w->h, r, w->focus || w->hover || k->active ? bw : 1);
    if (k->more) {                      /* the windows that didn't get a card: "+12", "more windows" */
        char num[16];
        snprintf(num, sizeof num, "+%d", k->more);
        const char *sub = _("more windows");
        int nh = sx_font_height(a->font_heading), sh = sx_font_height(a->font_small);
        int y0 = w->y + (w->h - nh - sh) / 2;
        sx_text(c, a->font_heading, &t->fg, w->x + (w->w - sx_text_width(a, a->font_heading, num)) / 2, y0, num);
        sx_text(c, a->font_small, &t->dim, w->x + (w->w - sx_text_width(a, a->font_small, sub)) / 2, y0 + nh, sub);
        return;
    }
    int th = w->h - 2 * pad - sx_font_height(a->font) - sx_font_height(a->font_small) - pad;
    int ix = w->x + pad, iy = w->y + pad, iw = w->w - 2 * pad;
    sx_fill(c, &t->sidebar, ix, iy, iw, th);
    if (k->minimized || !sx_draw_window(c, k->win, ix, iy, iw, th)) {
        const char *m = k->minimized ? _("minimised") : _("no picture");
        int mw = sx_text_width(a, a->font_small, m);
        sx_text(c, a->font_small, &t->dim, ix + (iw - mw) / 2, iy + (th - sx_font_height(a->font_small)) / 2, m);
    }
    if (C.n_ws > 1 && k->ws >= 0 && !C.n_rows) {    /* which workspace it lives on: a small W2 (rows say it themselves) */
        char ws[16];
        /* TRANSLATORS: a small badge on a window card: workspace number (W2 = workspace 2) */
        snprintf(ws, sizeof ws, _("W%d"), k->ws + 1);
        int bw2 = sx_text_width(a, a->font_small, ws) + sx_pt(a, 7.5), bh2 = sx_font_height(a->font_small) + sx_pt(a, 3);
        sx_rrect(c, &t->accent, ix + sx_pt(a, 4.5), iy + sx_pt(a, 4.5), bw2, bh2, sx_pt(a, 3));
        sx_text(c, a->font_small, &t->accent_text, ix + sx_pt(a, 8.25), iy + sx_pt(a, 6), ws);
    }
    int ty = iy + th + pad / 2;
    sx_canvas_clip(c, ix, ty, iw, sx_font_height(a->font) + sx_font_height(a->font_small));
    sx_text(c, a->font, &t->fg, ix, ty, k->title);
    if (k->active || k->minimized)
        sx_text(c, a->font_small, &t->dim, ix, ty + sx_font_height(a->font),
                k->active ? _("the one you used last") : _("minimised"));
    sx_canvas_unclip(c);
}

static void card_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    Card *k = (Card *) w;
    if (button == Button1 && !k->more)
        activate(k->win);
}

static int card_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    Card *k = (Card *) w;
    if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space) {
        if (!k->more)
            activate(k->win);
        return 1;
    }
    return 0;
}

/* the title by the pointer: a small card cuts it short */
static void card_motion(SxWidget *w, int x, int y)
{
    (void) x; (void) y;
    Card *k = (Card *) w;
    if (!k->more && k->title[0])
        sx_tip(w, w->x, w->y, w->w, w->h, k->title);
}

static const SxClass CARD = { .name = "window card", .paint = card_paint, .press = card_press, .key = card_key,
                              .motion = card_motion };

/* ---- a tray icon: its picture, or its first letter until icon themes come ---- */
static void tray_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    TrayItem *it = &C.tray_items[(long) w->data];
    int attention = !strcmp(it->status, "NeedsAttention");
    int ring = w->focus || w->hover || attention;
    sx_rrect_border(c, w->pressed ? &t->sidebar : &t->surface, ring ? &t->accent : &t->border, w->x, w->y, w->w,
                    w->h, sx_line_px(a, t->radius), ring ? sx_line_px(a, 2) : 1);
    int pad = sx_pt(a, 3.75);
    if (it->img) {
        sx_image_draw(c, it->img, w->x + pad, w->y + pad, w->w - 2 * pad, w->h - 2 * pad);
        return;
    }
    char letter[8] = "?";
    const char *name = tray_label(it);
    int k = 0;
    while (name[k] && !isalnum((unsigned char) name[k]))
        k++;
    if (name[k])
        snprintf(letter, sizeof letter, "%c", toupper((unsigned char) name[k]));
    int lw = sx_text_width(a, a->font_heading, letter);
    sx_text(c, a->font_heading, &t->fg, w->x + (w->w - lw) / 2, w->y + (w->h - sx_font_height(a->font_heading)) / 2,
            letter);
}

/* its own menu, under the icon; choosing in it closes us too (dismissing it doesn't) */
static int tray_show_menu(SxWidget *w, TrayItem *it)
{
    static SxMenu *last;                /* the one before is closed by now: it goes */
    if (last)
        sx_menu_free(last);
    last = tray_menu(w->win->app, it, close_all);
    if (!last)
        return 0;
    /* our window covers the screen from 0,0: its coordinates are the screen's */
    sx_menu_popup(last, w->x, w->y + w->h + sx_pt(w->win->app, 3), 1);
    return 1;
}

static void tray_press(SxWidget *w, int x, int y, int button)
{
    TrayItem *it = &C.tray_items[(long) w->data];
    (void) x; (void) y;
    /* where the program may put its own window or menu: under the icon (the panel fills the screen) */
    int ax = w->x + w->w / 2, ay = w->y + w->h;
    if (button == Button1) {
        if (it->is_menu && tray_show_menu(w, it))
            return;
        close_all();
        if (it->is_menu)
            tray_context(it, ax, ay);
        else
            tray_activate(it, ax, ay);
    } else if (button == Button2) {
        close_all();
        tray_secondary(it, ax, ay);
    } else if (button == Button3) {
        if (tray_show_menu(w, it))      /* ours, drawn in the theme */
            return;
        close_all();                    /* the program draws its own */
        tray_context(it, ax, ay);
    }
}

static int tray_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space) {
        tray_press(w, 0, 0, Button1);
        return 1;
    }
    if (ks == XK_Menu) {
        tray_press(w, 0, 0, Button3);
        return 1;
    }
    return 0;
}

static const SxClass TRAY = { .name = "tray icon", .paint = tray_paint, .press = tray_press, .key = tray_key };

/* ---- the backdrop: a click beside the panel closes ---- */
static void backdrop_press(SxWidget *w, int x, int y, int button)
{
    (void) w; (void) x; (void) y; (void) button;
    close_all();                        /* a tap on empty space */
}

static const SxClass BACKDROP = { .name = "backdrop", .press = backdrop_press };

/* ---- what is shown: every window, the pinned programs (or all of them, page by page) ---- */
static int pinned_list(SxProgram **out, int max)
{
    int k = 0;
    for (int p = 0; p < C.n_pins && k < max; p++)
        for (int i = 0; i < C.n_apps; i++)
            if (!strcmp(C.apps[i]->id, C.pins[p]) && k < max)
                out[k++] = C.apps[i];
    return k;
}

static int by_program_name(const void *a, const void *b)
{
    return strcasecmp((*(SxProgram *const *) a)->name, (*(SxProgram *const *) b)->name);
}

static void fill(void)
{
    Window active = None;
    unsigned long n;
    Window *aw = (Window *) prop(C.app->root, atom("_NET_ACTIVE_WINDOW"), XA_WINDOW, &n);
    if (aw && n)
        active = aw[0];
    if (aw)
        XFree(aw);
    /* windows: all of them, in the order they came (slynx-wm's _NET_CLIENT_LIST); with workspaces a
     * row each, those on all of them first */
    Window order[256];
    int no = 0;
    C.n_rows = 0;
    if (C.n_ws > 1) {
        for (int g = -1; g < C.n_ws && g < MAX_ROWS - 1; g++) {
            int first = no;
            for (int i = 0; i < C.n_all; i++) {
                long d = card_prop(C.all_windows[i], "_NET_WM_DESKTOP", C.ws);
                int ws = (unsigned long) d == 0xFFFFFFFFUL ? -1 : (int) d;
                if (ws == g)
                    order[no++] = C.all_windows[i];
            }
            if (no > first && C.n_rows < MAX_ROWS) {
                C.row_first[C.n_rows] = first;
                C.row_n[C.n_rows] = no - first;
                char t[32];
                if (g < 0)
                    snprintf(t, sizeof t, "%s", _("All"));
                else
                    snprintf(t, sizeof t, _("W%d"), g + 1);
                sx_label_set(C.row_label[C.n_rows++], t);
            }
        }
    } else {
        for (int i = 0; i < C.n_all; i++)
            order[no++] = C.all_windows[i];
    }
    /* a row's cards: at most PER_ROW; more windows: the last card says how many (nothing to click) */
    int k = 0, rows = C.n_rows ? C.n_rows : 1;
    for (int r = 0; r < rows; r++) {
        int first = C.n_rows ? C.row_first[r] : 0, n = C.n_rows ? C.row_n[r] : no;
        int shown = n > PER_ROW ? PER_ROW - 1 : n, from = k;
        for (int j = 0; j < shown; j++) {
            Card *c = C.cards[k++];
            c->more = 0;
            c->base.focusable = 1;
            c->win = order[first + j];
            title_of(c->win, c->title, sizeof c->title);
            c->minimized = is_minimized(c->win);
            c->active = c->win == active;
            long d = card_prop(c->win, "_NET_WM_DESKTOP", C.ws);
            c->ws = (unsigned long) d == 0xFFFFFFFFUL ? -1 : (int) d;
            sx_widget_show(&c->base, 1);
        }
        if (n > PER_ROW) {
            Card *c = C.cards[k++];
            c->more = n - shown;
            c->base.focusable = 0;      /* nothing to choose on it */
            c->win = None;
            c->active = c->minimized = 0;
            c->ws = -1;
            sx_widget_show(&c->base, 1);
        }
        if (C.n_rows) {                 /* the row's cards from here on */
            C.row_first[r] = from;
            C.row_n[r] = k - from;
        }
    }
    C.n_cards = k;
    for (; k < MAX_WIN; k++)
        sx_widget_show(&C.cards[k]->base, 0);
    sx_widget_show(C.none, C.n_cards == 0);
    /* programs: the pinned ones, or a page of every installed program (not only the menu's choice) */
    free(C.list);
    C.list = malloc((size_t) (C.n_apps + 1) * sizeof *C.list);
    C.n_list = 0;
    if (C.all_mode) {
        for (int i = 0; i < C.n_apps; i++)
            C.list[C.n_list++] = C.apps[i];
        qsort(C.list, (size_t) C.n_list, sizeof *C.list, by_program_name);   /* A to Z */
    } else {
        C.n_list = pinned_list(C.list, C.n_apps);
    }
    sx_label_set(C.h_pin, C.all_mode ? _("ALL PROGRAMS") : _("PINNED"));
    sx_button_set_text(C.all, C.all_mode ? _("Pinned") : _("All apps"));
    sx_widget_show(C.no_pins, !C.all_mode && C.n_list == 0);
    sx_window_relayout(C.win);          /* the layout says how many fit a page; then the tiles */
}

/* the tiles for the page shown (after the layout knows how many fit) */
static void fill_tiles(void)
{
    int per = C.per_page > 0 ? C.per_page : 1, pages = (C.n_list + per - 1) / per;
    if (pages < 1)
        pages = 1;
    if (C.page >= pages)
        C.page = pages - 1;
    int k = 0;
    for (int i = C.page * per; i < C.n_list && k < per && k < MAX_PROG; i++)
        C.prog_app[k++] = C.list[i];
    C.n_prog = k;
    for (int i = 0; i < MAX_PROG; i++) {
        if (i < k && C.prog[i]->app != C.prog_app[i])
            tile_set(C.prog[i], C.prog_app[i]);
        sx_widget_show(&C.prog[i]->base, i < k);
    }
    char pl[32];
    snprintf(pl, sizeof pl, "%d / %d", C.page + 1, pages);
    sx_label_set(C.page_label, pl);
    sx_widget_show(C.prev, pages > 1);
    sx_widget_show(C.next, pages > 1);
    sx_widget_show(C.page_label, pages > 1);
}

static void on_all(SxWidget *w, void *data)
{
    (void) w; (void) data;
    C.all_mode = !C.all_mode;
    C.page = 0;
    fill();
}

static void on_settings(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "slynxsys", NULL };
    sx_spawn(argv, NULL);
    close_all();
}

static void on_page(SxWidget *w, void *data)
{
    (void) w;
    C.page += (int) (long) data;
    if (C.page < 0)
        C.page = 0;
    sx_window_relayout(C.win);
}

static int on_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) state; (void) data;
    if (ks == XK_Super_L || ks == XK_Super_R) {     /* Super again: closed */
        close_all();
        return 1;
    }
    if (ks == XK_Page_Down || ks == XK_Page_Up) {    /* All apps: the pages */
        on_page(NULL, (void *) (long) (ks == XK_Page_Down ? 1 : -1));
        return 1;
    }
    return 0;
}

static void on_prog(SxWidget *w, void *data)
{
    (void) w;
    int i = (int) (long) data;
    if (i >= C.n_prog)
        return;
    sx_program_run(C.prog_app[i], NULL);
    close_all();
}

/* ---- a program tile ---- */
static int tile_icon_px(SxApp *a)
{
    int ch = sx_control_height(a);     /* grows with touch mode: fingers */
    return ch * 3 / 2 > sx_pt(a, 30) ? ch * 3 / 2 : sx_pt(a, 30);
}

/* its picture: the icon its .desktop names (only slynx's own, if the theme says so), else its
 * letter from slynx's alphabet, else the letter written */
static void tile_set(Tile *t, SxProgram *app)
{
    SxApp *a = t->base.win->app;
    sx_image_free(t->img);
    t->img = NULL;
    t->app = app;
    t->letter[0] = 0;
    if (!app)
        return;
    snprintf(t->label, sizeof t->label, "%s", app->name);
    int px = tile_icon_px(a);
    const char *icon = sx_program_icon(app);    /* the one you chose for it, else its own */
    if (icon)
        t->img = sx_icon_load(a, icon, px);
    if (!t->img) {                  /* by its file's name: steam.desktop → steam */
        char id[256];
        snprintf(id, sizeof id, "%s", app->id);
        char *dot = strrchr(id, '.');
        if (dot && !strcmp(dot, ".desktop"))
            *dot = 0;
        t->img = sx_icon_load(a, id, px);
    }
    if (!t->img)
        t->img = sx_icon_letter(a, app->name, px, t->letter);
}

static void tile_paint(SxWidget *w, SxCanvas *c)
{
    Tile *t = (Tile *) w;
    SxApp *a = w->win->app;
    SxTheme *th = &a->theme;
    int ring = w->focus || w->hover;
    if (ring || w->pressed)
        sx_rrect_border(c, w->pressed ? &th->sidebar : &th->surface, &th->accent, w->x, w->y, w->w, w->h,
                        sx_line_px(a, th->radius), 1);
    int px = tile_icon_px(a), iy = w->y + sx_pt(a, 6), ix = w->x + (w->w - px) / 2;
    if (t->img)
        sx_image_draw(c, t->img, ix, iy, px, px);
    else if (t->letter[0]) {
        int lw = sx_text_width(a, a->font_heading, t->letter);
        sx_text(c, a->font_heading, &th->fg, w->x + (w->w - lw) / 2, iy + (px - sx_font_height(a->font_heading)) / 2,
                t->letter);
    }
    if (!t->label[0])
        return;
    /* the name, small, under it, on two lines if it needs them; still too long: "…" at the end */
    const char *name = t->label;
    const XftColor *ink = ring ? &th->fg : &th->dim;
    int ny = iy + px + sx_pt(a, 4.5), room = w->w - sx_pt(a, 6), lh = sx_font_height(a->font_small);
    int len = (int) strlen(name), first = len;
    while (first > 0 && sx_text_width_n(a, a->font_small, name, first) > room) {   /* what fits the first line */
        first--;
        while (first > 0 && ((unsigned char) name[first] & 0xC0) == 0x80)
            first--;
    }
    for (int k = first; k > first / 2 && first < len; k--)       /* break at a space, - or _ if there is one */
        if (name[k - 1] == ' ' || name[k - 1] == '-' || name[k - 1] == '_') {
            first = k;
            break;
        }
    int w1 = sx_text_width_n(a, a->font_small, name, first);
    sx_text_n(c, a->font_small, ink, w->x + (w->w - w1) / 2, ny, name, first);
    if (first < len) {
        char second[256];               /* still too long: cut, with … */
        sx_text_fit(a, a->font_small, name + first, room, second, sizeof second);
        int w2 = sx_text_width(a, a->font_small, second);
        sx_text(c, a->font_small, ink, w->x + (w->w - w2) / 2, ny + lh, second);
    }
}

static void tile_press(SxWidget *w, int x, int y, int button)
{
    (void) x; (void) y;
    if (button == Button1)
        sx_widget_changed(w);
}

static int tile_key(SxWidget *w, KeySym ks, const char *text, unsigned state)
{
    (void) text; (void) state;
    if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space) {
        sx_widget_changed(w);
        return 1;
    }
    return 0;
}

static void tile_destroy(SxWidget *w)
{
    sx_image_free(((Tile *) w)->img);
}

static const SxClass TILE = { .name = "program tile", .paint = tile_paint, .press = tile_press, .key = tile_key,
                              .destroy = tile_destroy };

/* ---- the status: clock, battery, volume, network ---- */
static void read_first_line(const char *path, char *out, size_t n)
{
    out[0] = 0;
    FILE *f = fopen(path, "r");
    if (f) {
        if (fgets(out, (int) n, f))
            out[strcspn(out, "\n")] = 0;
        fclose(f);
    }
}

static void read_status(void)
{
    char t[128], day[48];
    time_t now = time(NULL);
    struct tm *tm = localtime(&now);
    strftime(t, sizeof t, "%H:%M", tm);
    sx_label_set(C.clock, t);
    sx_date_format(day, sizeof day, SX_DATE_LONG);
    strftime(t, sizeof t, day, tm);
    sx_label_set(C.date, t);

    /* the battery: the first power supply that is one */
    char text[160], path[300], v[64];
    snprintf(text, sizeof text, "%s", _("No battery"));
    DIR *d = opendir("/sys/class/power_supply");
    struct dirent *e;
    while (d && (e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/type", e->d_name);
        read_first_line(path, v, sizeof v);
        if (strcmp(v, "Battery"))
            continue;
        char cap[16], st[32];
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/capacity", e->d_name);
        read_first_line(path, cap, sizeof cap);
        snprintf(path, sizeof path, "/sys/class/power_supply/%s/status", e->d_name);
        read_first_line(path, st, sizeof st);
        /* the kernel's words, as in slynxsys → Power */
        const char *say = !strcmp(st, "Full") ? _("full") : !strcmp(st, "Charging") ? _("charging")
                          : !strcmp(st, "Not charging") ? _("plugged in, not charging")
                          : !strcmp(st, "Discharging") ? _("on battery") : "?";
        snprintf(text, sizeof text, _("Battery %s %%, %s"), cap, say);
        break;
    }
    if (d)
        closedir(d);
    sx_button_set_text(C.battery, text);
}

/* the network and the sound: status.c (the bar's) is told when they change, nothing is asked */
static void show_net_sound(void)
{
    char text[200];
    const BarSound *s = status_sound();
    if (!s->ok)
        snprintf(text, sizeof text, _("No sound server"));
    else
        snprintf(text, sizeof text, _("Volume %d %%%s"), s->percent, s->mute ? _(", muted") : "");
    sx_button_set_text(C.volume, text);
    const BarNet *n = status_net();
    if (!n->nm)
        snprintf(text, sizeof text, _("Network: NetworkManager isn't running"));
    else if (n->kind == NET_WIFI)
        snprintf(text, sizeof text, _("Wi-Fi %.100s, %d %%%s"), n->name, n->strength, n->vpn ? _(", VPN") : "");
    else if (n->kind == NET_CABLE || n->kind == NET_OTHER)
        snprintf(text, sizeof text, "%.100s%s", *n->name ? n->name : n->iface, n->vpn ? _(", VPN") : "");
    else if (n->kind == NET_CONNECTING)
        snprintf(text, sizeof text, _("Connecting …"));
    else
        snprintf(text, sizeof text, _("No network"));
    sx_button_set_text(C.net, text);
}

static void on_status(void)
{
    show_net_sound();
    sx_window_relayout(C.win);
    sx_window_redraw(C.win);
}

/* no bubbles, critical ones aside; for a time: the bell on slynxbar */
static void on_quiet(SxWidget *w, void *data)
{
    (void) data;
    sx_quiet_set(C.app, sx_check_get(w) ? 1 : 0);
}

/* the recent notifications, from slynxnote's history (~/.cache/slynx/notifications), newest first */
static void read_notes(void)
{
    sx_check_set(C.quiet, sx_quiet() != 0);     /* also switched on the bar, or over by itself */
    const char *xdg = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    char path[1100], lines[50][1600];
    if (xdg && *xdg)
        snprintf(path, sizeof path, "%s/slynx/notifications", xdg);
    else
        snprintf(path, sizeof path, "%s/.cache/slynx/notifications", home ? home : ".");
    int n = 0;
    FILE *f = fopen(path, "r");
    while (f && n < 50 && fgets(lines[n], sizeof lines[0], f))
        n++;
    if (f)
        fclose(f);
    if (!n) {
        sx_para_set(C.note, _("None yet."));
        return;
    }
    char text[2400] = "";
    size_t len = 0;
    for (int i = n - 1; i >= 0 && i >= n - 3; i--) {      /* the last three */
        char *fields[4] = { 0 }, *p = lines[i];
        p[strcspn(p, "\n")] = 0;
        for (int k = 0; k < 4 && p; k++) {
            fields[k] = p;
            p = strchr(p, '\t');
            if (p)
                *p++ = 0;
        }
        if (!fields[2])
            continue;
        char when[16] = "";
        time_t t = (time_t) atol(fields[0]);
        strftime(when, sizeof when, "%H:%M", localtime(&t));
        len += (size_t) snprintf(text + len, sizeof text - len, "%s%s  %s: %s%s%s", len ? "\n\n" : "", when,
                                 fields[1], fields[2], fields[3] && *fields[3] ? "\n" : "", fields[3] ? fields[3] : "");
        if (len >= sizeof text)
            break;
    }
    sx_para_set(C.note, text);
}

/* slynxclip's history (only when switched on in slynxsys): the first words of the last copied
 * texts, newest first; a click copies that one again */
#define CLIP_SHOWN 5

static void read_clip(void)
{
    C.n_clip = 0;
    Display *d = C.app->dpy;
    C.clip_owner = XGetSelectionOwner(d, XInternAtom(d, "CLIPBOARD_MANAGER", False));
    if (C.clip_owner) {
        Atom type;
        int format;
        unsigned long n, left;
        unsigned char *got = NULL;
        if (XGetWindowProperty(d, C.clip_owner, XInternAtom(d, "_SLYNX_CLIP_HISTORY", False), 0, 65536, False,
                               AnyPropertyType, &type, &format, &n, &left, &got) == Success && got && format == 8)
            for (unsigned long o = 0; o < n && C.n_clip < CLIP_SHOWN;) {
                snprintf(C.clip_texts[C.n_clip], sizeof C.clip_texts[0], "%s", (char *) got + o);
                C.clip_rows[C.n_clip] = C.clip_texts[C.n_clip];
                C.n_clip++;
                o += strlen((char *) got + o) + 1;
            }
        if (got)
            XFree(got);
    }
    sx_list_set_items(C.clip, C.clip_rows, C.n_clip, -1);
    sx_widget_show(C.h_clip, C.n_clip > 0);
    sx_widget_show(C.clip, C.n_clip > 0);
}

static void on_clip(SxWidget *w, void *data)
{
    (void) data;
    int i = sx_list_get(w);
    if (i < 0 || i >= C.n_clip || !C.clip_owner)
        return;
    Display *d = C.app->dpy;
    XEvent ev = { .xclient = { .type = ClientMessage, .window = C.clip_owner, .format = 32,
                               .message_type = XInternAtom(d, "_SLYNX_CLIP_PICK", False), .data.l = { i } } };
    XSendEvent(d, C.clip_owner, False, NoEventMask, &ev);
    XFlush(d);
    close_all();
}

/* the status chips open their page in slynxsys: sound, network */
static void on_chip(SxWidget *w, void *data)
{
    (void) w;
    char *argv[] = { "slynxsys", "--page", (char *) data, NULL };
    sx_spawn(argv, NULL);
    close_all();
}

/* the pictures are live; the clock moves */
/* the first card with a load figure (AMD, NVIDIA; Intel's has none): a fifth meter */
static void read_gpu(void)
{
    Gpu all[GPU_MAX];
    int n = gpu_live(all, GPU_MAX), had = C.has_gpu;
    C.has_gpu = 0;
    for (int i = 0; i < n && !C.has_gpu; i++)
        if (all[i].busy >= 0) {
            C.gpu = all[i];
            C.has_gpu = 1;
        }
    if (had != C.has_gpu)
        sx_window_relayout(C.win);
}

static void tick(SxApp *app, void *data)
{
    (void) data;
    read_status();                      /* the clock and the battery: files, nothing started */
    hw_live(&C.live);
    read_gpu();
    sx_window_redraw(C.win);
    sx_after(app, 1000, tick, NULL);
}

/* ---- the meters under the clock: CPU, memory, the disk / is on, the hottest; a tap: Monitor ---- */
static void meters_paint(SxWidget *w, SxCanvas *c)
{
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    HwLive *l = &C.live;
    int ring = w->hover || w->focus;
    sx_rrect_border(c, w->pressed ? &t->sidebar : &t->surface, ring ? &t->accent : &t->border, w->x, w->y, w->w, w->h,
                    sx_line_px(a, t->radius), 1);
    int rows = C.has_gpu ? 5 : 4;
    int pad = sx_pt(a, 7.5), lh = sx_font_height(a->font_small), row = (w->h - 2 * pad) / rows;
    const char *const LABEL[] = { _("CPU"), _("Memory"), _("Disk"), _("Heat"), _("GPU") };
    int labw = 0;
    for (int i = 0; i < rows; i++) {
        int tw = sx_text_width(a, a->font_small, LABEL[i]) + pad;
        labw = tw > labw ? tw : labw;
    }
    int valw = sx_text_width(a, a->font_small, "100 %") + pad;
    char val[32];
    for (int i = 0; i < rows; i++) {
        const char *name = LABEL[i];
        double frac = -1;
        if (i == 0 && l->cpu >= 0)
            frac = l->cpu / 100.0;
        else if (i == 1 && l->mem_total)
            frac = (double) (l->mem_total - l->mem_avail) / (double) l->mem_total;
        else if (i == 2 && l->root_size)
            frac = 1.0 - (double) l->root_free / (double) l->root_size;
        else if (i == 3 && l->hottest >= 0)
            frac = l->hottest / 100.0;
        else if (i == 4)
            frac = C.gpu.busy / 100.0;
        if (frac < 0)
            snprintf(val, sizeof val, "…");
        else if (i == 3)
            snprintf(val, sizeof val, "%d °C", l->hottest);
        else
            snprintf(val, sizeof val, "%d %%", (int) (frac * 100 + 0.5));
        int y = w->y + pad + i * row, ty = y + (row - lh) / 2;
        sx_text(c, a->font_small, &t->dim, w->x + pad, ty, name);
        int bx = w->x + pad + labw, bw = w->w - 2 * pad - labw - valw, bh = sx_pt(a, 4.5), by = y + (row - bh) / 2;
        sx_rrect(c, &t->sidebar, bx, by, bw, bh, bh / 2);
        if (frac > 0) {
            if (frac > 1)
                frac = 1;
            const XftColor *ink = frac > 0.9 ? &t->danger : &t->accent;
            sx_rrect(c, ink, bx, by, (int) (bw * frac) > bh ? (int) (bw * frac) : bh, bh, bh / 2);
        }
        int vw = sx_text_width(a, a->font_small, val);
        sx_text(c, a->font_small, &t->fg, w->x + w->w - pad - vw, ty, val);
    }
}

static void meters_press(SxWidget *w, int x, int y, int button)
{
    (void) w; (void) x; (void) y;
    if (button != Button1)
        return;
    char *argv[] = { "slynxsys", "--page", "system/monitor", NULL };
    sx_spawn(argv, NULL);
    close_all();
}

static const SxClass METERS = { .name = "meters", .paint = meters_paint, .press = meters_press };

static void on_other(SxApp *a, XEvent *ev, void *data)
{
    (void) data;
    status_xevent(a, ev);               /* XFixes: slynxclip came or went (status.c) */
}

/* ---- glass: the screen as it was when Super was pressed, blurred, under a veil of the theme ----
 * One picture, taken before our own window shows (not live: what moves behind it stays still,
 * which nobody minds for the few seconds this is open). Read at a quarter of the size, blurred
 * there (three box passes each way look like a soft Gaussian), drawn stretched back over the
 * screen; Xrender's bilinear filter smooths the rest. Fails quietly: then the plain dark veil. */
#define GLASS_STEP 4                    /* read every 4th pixel each way: a sixteenth of the work */
#define GLASS_RADIUS 6                  /* in quarter pixels: about 24 on the screen */
static SxImage *GLASS;

static void box_pass(uint32_t *src, uint32_t *dst, int w, int h, int r, int horizontal)
{
    int n = horizontal ? w : h, lines = horizontal ? h : w;
    for (int l = 0; l < lines; l++) {
        unsigned sum[3] = { 0, 0, 0 };
        #define PX(i) src[horizontal ? (size_t) l * (size_t) w + (size_t) (i) : (size_t) (i) * (size_t) w + (size_t) l]
        #define OUT(i) dst[horizontal ? (size_t) l * (size_t) w + (size_t) (i) : (size_t) (i) * (size_t) w + (size_t) l]
        for (int i = -r; i <= r; i++) {
            uint32_t p = PX(i < 0 ? 0 : i >= n ? n - 1 : i);
            sum[0] += (p >> 16) & 0xff, sum[1] += (p >> 8) & 0xff, sum[2] += p & 0xff;
        }
        unsigned d = (unsigned) (2 * r + 1);
        for (int i = 0; i < n; i++) {
            OUT(i) = 0xff000000u | (sum[0] / d) << 16 | (sum[1] / d) << 8 | sum[2] / d;
            uint32_t in = PX(i + r + 1 >= n ? n - 1 : i + r + 1), out = PX(i - r < 0 ? 0 : i - r);
            sum[0] += ((in >> 16) & 0xff) - ((out >> 16) & 0xff);
            sum[1] += ((in >> 8) & 0xff) - ((out >> 8) & 0xff);
            sum[2] += (in & 0xff) - (out & 0xff);
        }
        #undef PX
        #undef OUT
    }
}

static void glass_take(SxApp *a, int X, int Y, int W, int H)
{
    XImage *im = XGetImage(a->dpy, a->root, X, Y, (unsigned) W, (unsigned) H, AllPlanes, ZPixmap);
    if (!im)
        return;
    int w = W / GLASS_STEP, h = H / GLASS_STEP;
    uint32_t *px = w > 0 && h > 0 ? malloc((size_t) w * (size_t) h * 4) : NULL;
    uint32_t *tmp = px ? malloc((size_t) w * (size_t) h * 4) : NULL;
    if (px && tmp) {
        /* the usual 24/32-bit TrueColor read straight from the bytes; anything else through XGetPixel */
        int fast = im->bits_per_pixel == 32 && im->red_mask == 0xff0000 && im->green_mask == 0xff00
                   && im->blue_mask == 0xff && im->byte_order == LSBFirst;
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                int sx = x * GLASS_STEP + GLASS_STEP / 2, sy = y * GLASS_STEP + GLASS_STEP / 2;
                uint32_t p = fast ? *(uint32_t *) (im->data + (size_t) sy * (size_t) im->bytes_per_line + (size_t) sx * 4)
                                  : (uint32_t) XGetPixel(im, sx, sy);
                px[(size_t) y * (size_t) w + (size_t) x] = 0xff000000u | (p & 0xffffff);
            }
        for (int k = 0; k < 3; k++) {
            box_pass(px, tmp, w, h, GLASS_RADIUS, 1);
            box_pass(tmp, px, w, h, GLASS_RADIUS, 0);
        }
        GLASS = sx_image_new(a, px, w, h);
    }
    free(px);
    free(tmp);
    XDestroyImage(im);
}

/* ---- drawing and placing ---- */
static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxApp *a = w->app;
    SxTheme *t = &a->theme;
    /* glass: the blurred screen, the theme's window colour over it half see-through; without it the
     * desktop darkened, the theme's window colour mostly covering (premultiplied) */
    double al = 0.95;
    if (GLASS) {
        XRenderColor clear = { 0, 0, 0, 0 };
        XRenderFillRectangle(a->dpy, PictOpSrc, c->pic, &clear, 0, 0, (unsigned) w->w, (unsigned) w->h);
        sx_image_draw(c, GLASS, 0, 0, w->w, w->h);
        al = 0.62;
    }
    XRenderColor dim = { (unsigned short) (t->bg.color.red * al), (unsigned short) (t->bg.color.green * al),
                         (unsigned short) (t->bg.color.blue * al), (unsigned short) (0xffff * al) };
    XRenderFillRectangle(a->dpy, GLASS ? PictOpOver : PictOpSrc, c->pic, &dim, 0, 0, (unsigned) w->w, (unsigned) w->h);
    /* the tray icon under the mouse (or chosen with Tab): its name, under the row */
    for (int i = 0; i < C.n_tray; i++)
        if (C.tray_cells[i]->hover || C.tray_cells[i]->focus) {
            const char *name = tray_label(&C.tray_items[i]);
            int nw = sx_text_width(a, a->font_small, name);
            sx_text(c, a->font_small, &t->dim, C.tray_right - nw, C.tray_tip_y, name);
            break;
        }
}

static void layout(SxWindow *w, void *data)
{
    (void) data;
    SxApp *a = w->app;
    int m = sx_pt(a, 36), gap = sx_pt(a, 12), ch = sx_control_height(a), rw, rh;
    int lh = sx_font_height(a->font_small) + gap / 2;
    sx_widget_place(C.backdrop, 0, 0, w->w, w->h);

    /* the right column: date and time, the system under it, then the messages */
    int colw = w->w / 4 > sx_pt(a, 240) ? w->w / 4 : sx_pt(a, 240);
    if (colw > sx_pt(a, 345))
        colw = sx_pt(a, 345);
    int rx = w->w - m - colw, ry = m;
    int cw, chh, dw, dh;
    sx_widget_size(C.clock, &cw, &chh);
    sx_widget_size(C.date, &dw, &dh);
    sx_widget_place(C.clock, rx + colw - cw, ry, cw, chh);
    ry += chh;
    sx_widget_place(C.date, rx + colw - dw, ry, dw, dh);
    ry += dh + gap;
    int mh = (C.has_gpu ? 5 : 4) * (sx_font_height(a->font_small) + sx_pt(a, 7.5)) + sx_pt(a, 15);
    sx_widget_place(C.meters, rx, ry, colw, mh);          /* the system monitor's few, a tap: all of it */
    ry += mh + 2 * gap;
    sx_widget_place(C.h_sys, rx, ry, colw, lh);
    ry += lh;
    SxWidget *chips[] = { C.battery, C.volume, C.net };
    for (int i = 0; i < 3; i++) {               /* one under the other, the column's width */
        sx_widget_place(chips[i], rx, ry, colw, ch);
        ry += ch + gap / 2;
    }
    if (C.n_tray) {                     /* the tray's icons in a row; their names show under them */
        for (int i = 0; i < C.n_tray; i++)
            sx_widget_place(C.tray_cells[i], rx + i * (ch + gap / 2), ry, ch, ch);
        C.tray_tip_y = ry + ch + gap / 4;
        C.tray_right = rx + colw;
        ry += ch + lh + gap / 2;
    } else {
        sx_widget_size(C.tray, &rw, &rh);
        sx_widget_place(C.tray, rx, ry, colw, rh);
        ry += rh + gap;
    }
    ry += gap;
    sx_widget_place(C.h_note, rx, ry, colw, lh);
    ry += lh;
    sx_widget_size(C.quiet, &rw, &rh);
    sx_widget_place(C.quiet, rx, ry, colw, rh);
    ry += rh + gap / 2;
    int nh = sx_para_height(C.note, colw);
    sx_widget_place(C.note, rx, ry, colw, nh);
    ry += nh + 2 * gap;
    if (C.n_clip) {                     /* the clipboard's history, under the messages */
        sx_widget_place(C.h_clip, rx, ry, colw, lh);
        ry += lh;
        int crh = sx_font_height(a->font) + 2 * sx_space(a, SX_ROW);
        sx_widget_place(C.clip, rx, ry, colw, C.n_clip * crh);
    }

    /* the left, the rest of the width: the PC's name, the programs, the windows */
    int x = m, inner = rx - 2 * gap - m, y = m;
    sx_widget_size(C.host, &rw, &rh);
    sx_widget_place(C.host, x, y, inner, rh);
    y += rh + 2 * gap;
    /* the programs' heading, and All apps / Settings at its right end */
    int bw, bh, sw2, sh2;
    sx_widget_size(C.all, &bw, &bh);
    sx_widget_size(C.settings, &sw2, &sh2);
    sx_widget_place(C.settings, x + inner - sw2, y, sw2, ch);
    sx_widget_place(C.all, x + inner - sw2 - gap / 2 - bw, y, bw, ch);
    int pw2, ph2, nw2, nh2, lw2, lh2;
    sx_widget_size(C.prev, &pw2, &ph2);
    sx_widget_size(C.next, &nw2, &nh2);
    sx_widget_size(C.page_label, &lw2, &lh2);
    int px0 = x + inner - sw2 - gap / 2 - bw - gap - nw2;
    sx_widget_place(C.next, px0, y, nw2, ch);
    sx_widget_place(C.page_label, px0 - gap / 2 - lw2, y + (ch - lh2) / 2, lw2, lh2);
    sx_widget_place(C.prev, px0 - gap - lw2 - pw2, y, pw2, ch);
    sx_widget_place(C.h_pin, x, y + ch - lh, inner / 2, lh);
    y += ch + gap / 2;
    /* the tiles: as many to a row as fit; pinned: two rows at most, All apps: down to the bottom */
    int tilew = tile_icon_px(a) * 2 + sx_pt(a, 12);
    int tht = sx_pt(a, 6) + tile_icon_px(a) + sx_pt(a, 4.5) + 2 * sx_font_height(a->font_small) + sx_pt(a, 6);
    int pc = inner / tilew > 0 ? inner / tilew : 1;
    int bottom = w->h - m - lh;
    int rows = C.all_mode ? (bottom - y) / tht : 2;
    if (rows < 1)
        rows = 1;
    C.per_page = pc * rows < MAX_PROG ? pc * rows : MAX_PROG;
    fill_tiles();
    for (int i = 0; i < MAX_PROG; i++)
        sx_widget_place(&C.prog[i]->base, x + (i % pc) * tilew, y + (i / pc) * tht, tilew - sx_pt(a, 3), tht);
    sx_widget_place(C.no_pins, x, y, inner, ch);
    int used = (C.n_prog + pc - 1) / pc;
    y += (used > 0 ? used : 1) * (C.n_prog ? tht : ch) + 2 * gap;

    /* every window, as big pictures, in what is left (none while All apps fills it) */
    sx_widget_show(C.h_win, !C.all_mode);
    sx_widget_place(C.h_win, x, y, inner, lh);
    y += lh;
    int cols = inner / sx_pt(a, 225) > 2 ? inner / sx_pt(a, 225) : 2;
    if (cols > 5)
        cols = 5;
    int text = sx_font_height(a->font) * 2 + sx_pt(a, 18);   /* a card's title lines and padding */
    for (int r = 0; r < MAX_ROWS; r++)
        sx_widget_show(C.row_label[r], !C.all_mode && r < C.n_rows);
    if (C.n_rows) {                     /* a row per workspace: its label left, its cards in a line */
        int labw = 0;
        for (int r = 0; r < C.n_rows; r++) {
            int lw, lhh;
            sx_widget_size(C.row_label[r], &lw, &lhh);
            if (lw > labw)
                labw = lw;
        }
        labw += gap;
        int avail = inner - labw, rowh = (bottom - y - (C.n_rows - 1) * gap) / C.n_rows;
        int cw0 = (avail - (cols - 1) * gap) / cols, ch0 = cw0 * 3 / 4 + text;
        if (ch0 > rowh) {               /* many rows: every card smaller, the same shape */
            cw0 = (int) ((long) cw0 * (rowh > text ? rowh - text : 1) / (ch0 - text));
            ch0 = rowh;
        }
        for (int r = 0; r < C.n_rows; r++) {
            int ry0 = y + r * (rowh < ch0 ? ch0 : (ch0 + gap)), n = C.row_n[r], cw = cw0, chh = ch0;
            if (n * cw + (n - 1) * gap > avail) {  /* a crowded row: its cards smaller, all of them shown */
                cw = (avail - (n - 1) * gap) / n;
                chh = cw * 3 / 4 + text < ch0 ? cw * 3 / 4 + text : ch0;
            }
            int lw, lhh;
            sx_widget_size(C.row_label[r], &lw, &lhh);
            sx_widget_place(C.row_label[r], x, ry0 + (ch0 - lhh) / 2, labw, lhh);
            for (int j = 0; j < n && C.row_first[r] + j < C.n_cards; j++)
                sx_widget_place(&C.cards[C.row_first[r] + j]->base, x + labw + j * (cw + gap), ry0 + (ch0 - chh) / 2, cw, chh);
        }
        for (int i = 0; i < MAX_WIN; i++)
            sx_widget_show(&C.cards[i]->base, !C.all_mode && i < C.n_cards);
    } else {
        int cardw = (inner - (cols - 1) * gap) / cols;
        int wrows = (C.n_cards + cols - 1) / cols;
        if (wrows < 1)
            wrows = 1;
        int cardh = (bottom - y - (wrows - 1) * gap) / wrows;
        int best = cardw * 3 / 4 + text;
        if (cardh > best)
            cardh = best;
        for (int i = 0; i < MAX_WIN; i++) {
            if (C.all_mode)
                sx_widget_show(&C.cards[i]->base, 0);
            else if (i < C.n_cards)
                sx_widget_show(&C.cards[i]->base, 1);
            sx_widget_place(&C.cards[i]->base, x + (i % cols) * (cardw + gap), y + (i / cols) * (cardh + gap), cardw, cardh);
        }
    }
    sx_widget_show(C.none, !C.all_mode && C.n_cards == 0);
    sx_widget_place(C.none, x, y, inner, ch);

    /* the keys, at the bottom */
    sx_widget_size(C.hints, &rw, &rh);
    sx_widget_place(C.hints, x, w->h - m + gap / 2, inner, rh);
}

static void on_theme(SxApp *app, void *data)
{
    (void) app; (void) data;
    for (int i = 0; i < MAX_PROG; i++)
        if (C.prog[i]->app)
            tile_set(C.prog[i], C.prog[i]->app);    /* the icons at the new size */
    sx_window_relayout(C.win);
    sx_window_redraw(C.win);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxcontrol"))
        return 0;
    signal(SIGPIPE, SIG_IGN);
    C.app = sx_open();
    if (!C.app)
        return 1;
    SxApp *a = C.app;
    sx_use_argb(a);                     /* see-through: the desktop shows, darkened */
    a->on_theme = on_theme;
    int X, Y, W, H;                     /* the monitor with the pointer: you see it where you look */
    sx_pointer_monitor(a, &X, &Y, &W, &H);
    glass_take(a, X, Y, W, H);          /* before our window is there: that monitor as it is now */
    C.win = sx_popup_new(a, X, Y, W, H, paint, NULL, NULL);
    if (!C.win)
        return 1;
    sx_window_move(C.win, X, Y, W, H);  /* all of it: the popup's margin from the edge isn't for this one */
    C.win->on_key = on_key;

    C.backdrop = calloc(1, sizeof *C.backdrop);
    C.backdrop->cls = &BACKDROP;
    C.backdrop->visible = 1;
    sx_window_add(C.win, C.backdrop);

    char host[256] = "";
    if (gethostname(host, sizeof host - 1) || !*host)
        snprintf(host, sizeof host, "slynx");
    char *dot = strchr(host, '.');
    if (dot)
        *dot = 0;
    C.host = sx_label_new(C.win, host, SX_LABEL_HEADING);
    C.clock = sx_label_new(C.win, _("00:00"), SX_LABEL_HEADING);
    C.date = sx_label_new(C.win, "", SX_LABEL_DIM);
    C.meters = calloc(1, sizeof *C.meters);
    C.meters->cls = &METERS;
    C.meters->visible = 1;
    C.meters->focusable = 1;
    sx_window_add(C.win, C.meters);
    hw_live(&C.live);                   /* the first: the rates come with the next */
    read_gpu();
    C.h_sys = sx_label_new(C.win, _("SYSTEM"), SX_LABEL_SMALL);
    C.battery = sx_button_new(C.win, "", SX_BUTTON_NORMAL);
    C.volume = sx_button_new(C.win, "", SX_BUTTON_NORMAL);
    sx_widget_on_change(C.volume, on_chip, "system/sound");
    C.net = sx_button_new(C.win, "", SX_BUTTON_NORMAL);
    sx_widget_on_change(C.net, on_chip, "system/network");
    C.tray = sx_label_new(C.win, _("No tray icons"), SX_LABEL_DIM);
    C.n_tray = tray_read(a, C.tray_items, MAX_TRAY, sx_control_height(a));
    for (int i = 0; i < C.n_tray; i++) {
        SxWidget *cell = calloc(1, sizeof *cell);
        cell->cls = &TRAY;
        cell->focusable = 1;
        cell->visible = 1;
        cell->data = (void *) (long) i;
        sx_window_add(C.win, cell);
        C.tray_cells[i] = cell;
    }
    sx_widget_show(C.tray, C.n_tray == 0);
    C.h_pin = sx_label_new(C.win, _("PINNED"), SX_LABEL_SMALL);
    C.all = sx_button_new(C.win, _("All apps"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.all, on_all, NULL);
    C.settings = sx_button_new(C.win, _("Settings"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.settings, on_settings, NULL);
    C.prev = sx_button_new(C.win, _("‹"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.prev, on_page, (void *) (long) -1);
    C.next = sx_button_new(C.win, _("›"), SX_BUTTON_NORMAL);
    sx_widget_on_change(C.next, on_page, (void *) (long) 1);
    C.page_label = sx_label_new(C.win, _("1 / 1"), SX_LABEL_DIM);
    C.no_pins = sx_label_new(C.win, _("Pin programs here: slynxsys → Programs → slynxcontrol"), SX_LABEL_DIM);
    for (int i = 0; i < MAX_PROG; i++) {
        C.prog[i] = calloc(1, sizeof *C.prog[i]);
        C.prog[i]->base.cls = &TILE;
        C.prog[i]->base.focusable = 1;
        sx_window_add(C.win, &C.prog[i]->base);
        sx_widget_on_change(&C.prog[i]->base, on_prog, (void *) (long) i);
    }
    C.h_win = sx_label_new(C.win, _("WINDOWS"), SX_LABEL_SMALL);
    C.none = sx_label_new(C.win, _("No windows."), SX_LABEL_DIM);
    for (int i = 0; i < MAX_WIN; i++) {
        C.cards[i] = calloc(1, sizeof *C.cards[i]);
        C.cards[i]->base.cls = &CARD;
        C.cards[i]->base.focusable = 1;
        sx_window_add(C.win, &C.cards[i]->base);
    }
    for (int r = 0; r < MAX_ROWS; r++)
        C.row_label[r] = sx_label_new(C.win, "", SX_LABEL_SMALL);
    C.h_clip = sx_label_new(C.win, _("CLIPBOARD"), SX_LABEL_SMALL);
    C.clip = sx_list_new(C.win, NULL, 0, -1);
    sx_widget_on_change(C.clip, on_clip, NULL);
    C.h_note = sx_label_new(C.win, _("MESSAGES"), SX_LABEL_SMALL);
    C.quiet = sx_toggle_new(C.win, _("Do not disturb"), sx_quiet() != 0);
    sx_widget_on_change(C.quiet, on_quiet, NULL);
    C.note = sx_para_new(C.win, "", SX_LABEL_DIM);
    C.hints = sx_label_new(C.win, _("Esc closes  ·  Tab moves  ·  Enter chooses"),
                           SX_LABEL_SMALL);

    conf_load(&C.conf);
    C.n_pins = launchers_load(C.pins, MAX_LAUNCHERS);
    C.apps = sx_programs_load(&C.n_apps);
    read_windows();
    read_ws();
    read_status();
    a->on_other = on_other;
    status_start(a, on_status);         /* network and sound: told when they change */
    show_net_sound();
    read_notes();
    read_clip();
    C.win->layout = layout;
    fill();
    if (C.n_cards)
        sx_window_focus(C.win, &C.cards[0]->base);
    sx_after(a, 1000, tick, NULL);
    sx_main(a);
    free(C.list);
    sx_programs_free(C.apps, C.n_apps);
    tray_free(C.tray_items, C.n_tray);
    sx_close(a);
    return 0;
}
