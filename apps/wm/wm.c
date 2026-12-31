/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynx-wm: the slynx window manager.
 *
 * Every window gets a frame: a 1 px border and a title bar, drawn from the slynx theme. Drag the
 * title to move, the invisible edge just outside the frame to resize (or Alt + left / right drag
 * anywhere), double-click the title or use □ to maximise (□ with the middle button: only tall, with
 * the right one: only wide), × to close. Click to focus.
 * Fullscreen for games and videos, no frame for docks, splashes and windows that ask for none.
 * A right-click on the empty desktop opens slynxnav, the menu. Alt+Tab, Alt+F4.
 * The desktop's colour: "desktop" in the theme. kill -HUP restarts it in place (for updates).
 *
 * How a window manager works, in short: it asks X to send it every "map", "move", "resize"
 * request of every window (SubstructureRedirect on the root window). Only one program may do that,
 * so starting a second window manager fails. When a program wants its window shown, X asks us
 * instead; we build a frame, put the window inside it (reparenting) and show both.
 *
 * slynx-wm is also the compositor (comp.c): it puts the screen together from all windows and shows
 * whole frames at the screen's refresh. */
#include "comp.h"
#include "media.h"
#include "keys.h"
#include "tiling.h"
#include "plug.h"
#include "devices.h"
#include "../bridges/bridges.h"
#include "slynx.h"
#include "pointer.h"
#include <X11/Xatom.h>
#include <X11/cursorfont.h>
#include <X11/keysym.h>
#include <X11/XKBlib.h>
#include <signal.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xrandr.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <unistd.h>

static SxApp *A;
static Display *D;
static Window ROOT;

/* ---- the atoms: names X programs use to talk about windows (ICCCM, EWMH) ---- */
enum {
    WM_PROTOCOLS, WM_DELETE, WM_TAKE_FOCUS, WM_STATE, UTF8, NET_SUPPORTED, NET_CHECK, NET_WM_NAME,
    NET_ACTIVE, NET_CLIENT_LIST, NET_STATE, NET_FULLSCREEN, NET_MAX_V, NET_MAX_H, NET_TYPE, NET_TYPE_DOCK,
    NET_TYPE_DESKTOP, NET_TYPE_SPLASH, NET_TYPE_NOTIFICATION, NET_TYPE_TOOLTIP, NET_TYPE_DROPDOWN,
    NET_TYPE_POPUP, NET_TYPE_DIALOG, NET_CLOSE, NET_EXTENTS, MOTIF_HINTS, WM_CHANGE, NET_HIDDEN, NET_WM_ICON,
    NET_STRUT, NET_STRUT_PARTIAL, NET_WORKAREA, NET_N_DESKTOPS, NET_CUR_DESKTOP, NET_WM_DESKTOP,
    NET_DESKTOP_NAMES, NET_ABOVE, NET_MODAL, NET_SKIP_TASKBAR, NET_SKIP_PAGER, NET_STICKY, NET_BELOW, N_ATOMS
};
static const char *ATOM_NAMES[N_ATOMS] = {
    "WM_PROTOCOLS", "WM_DELETE_WINDOW", "WM_TAKE_FOCUS", "WM_STATE", "UTF8_STRING", "_NET_SUPPORTED",
    "_NET_SUPPORTING_WM_CHECK", "_NET_WM_NAME", "_NET_ACTIVE_WINDOW", "_NET_CLIENT_LIST", "_NET_WM_STATE",
    "_NET_WM_STATE_FULLSCREEN", "_NET_WM_STATE_MAXIMIZED_VERT", "_NET_WM_STATE_MAXIMIZED_HORZ",
    "_NET_WM_WINDOW_TYPE", "_NET_WM_WINDOW_TYPE_DOCK", "_NET_WM_WINDOW_TYPE_DESKTOP",
    "_NET_WM_WINDOW_TYPE_SPLASH", "_NET_WM_WINDOW_TYPE_NOTIFICATION", "_NET_WM_WINDOW_TYPE_TOOLTIP",
    "_NET_WM_WINDOW_TYPE_DROPDOWN_MENU", "_NET_WM_WINDOW_TYPE_POPUP_MENU", "_NET_WM_WINDOW_TYPE_DIALOG",
    "_NET_CLOSE_WINDOW", "_NET_FRAME_EXTENTS", "_MOTIF_WM_HINTS", "WM_CHANGE_STATE", "_NET_WM_STATE_HIDDEN", "_NET_WM_ICON",
    "_NET_WM_STRUT", "_NET_WM_STRUT_PARTIAL", "_NET_WORKAREA", "_NET_NUMBER_OF_DESKTOPS",
    "_NET_CURRENT_DESKTOP", "_NET_WM_DESKTOP", "_NET_DESKTOP_NAMES", "_NET_WM_STATE_ABOVE", "_NET_WM_STATE_MODAL",
    "_NET_WM_STATE_SKIP_TASKBAR", "_NET_WM_STATE_SKIP_PAGER", "_NET_WM_STATE_STICKY", "_NET_WM_STATE_BELOW",
};
static Atom AT[N_ATOMS];

/* ---- a managed window ---- */
enum { MAX_V = 1, MAX_H = 2, MAX_BOTH = 3 };    /* maximised: tall, wide, both (Client.maximized) */

typedef struct Client {
    Window win;                 /* the program's window */
    Window frame;               /* ours: border + title bar, the program's window inside */
    Window grip;                /* invisible, a little bigger than the frame and just below it: the resize edge */
    unsigned long born;         /* when it came, in the order windows come: _NET_CLIENT_LIST goes by it */
    SxCanvas canvas;
    int x, y, w, h;             /* the frame, on the screen */
    int b, t;                   /* border width and title height for this one (0 when it has no frame) */
    char title[256];
    SxImage *icon;              /* its own icon (_NET_WM_ICON), for the title bar if the theme wants it */
    char letter[2];             /* "slynx icons only" and none drawn yet: its letter, written */
    int decorated, fullscreen, minimized;
    int maximized;              /* MAX_V (tall), MAX_H (wide), MAX_BOTH (maximised) or 0 */
    int above;                  /* pinned: always on top of the others (the pin, _NET_WM_STATE_ABOVE) */
    Window owner;               /* the window it belongs to (WM_TRANSIENT_FOR: a dialog's program), None */
    int modal;                  /* the program can't go on until it's answered (_NET_WM_STATE_MODAL) */
    int skip_bar;               /* the program wants no button on a bar (conky; _NET_WM_STATE_SKIP_TASKBAR):
                                 * none on slynxbar, not in Alt+Tab; slynxcontrol still shows it */
    int below;                  /* always under the others (a widget on the desktop: _NET_WM_STATE_BELOW) */
    int sunk;                   /* … and it is down there: a click doesn't shuffle it among its like */
    int skip_pager;             /* _NET_WM_STATE_SKIP_PAGER: only kept for the programs that ask */
    int sx, sy, sw, sh;         /* where it was before maximising / fullscreen */
    int min_w, min_h;
    int ignore_unmap;           /* unmaps we caused ourselves (reparenting) */
    int hot, down;              /* title button under the mouse / pressed: 0 none, 1 close, 2 maximise, 3 minimise, 4 pin */
    unsigned down_btn;          /* the mouse button that pressed it (□: Button1 both ways, 2 tall, 3 wide) */
    int can_delete, take_focus, wants_input;
    int argb;                   /* a see-through program: its frame is 32 bits too, so the alpha survives */
    int desk;                   /* its workspace (0 …), -1 on all of them */
    int away;                   /* hidden because its workspace isn't the one shown */
    int tiled;                  /* put on a half with Super+← / → : … */
    int ux, uy, uw, uh;         /* … where it was before (Super+↓ brings it back) */
    int zone;                   /* in a zone of its workspace's template (tiling.c), -1 free */
    int behind;                 /* in a stack (2+ in one zone), not the one shown */
    unsigned long zseq;         /* when it came into its zone: the stack's tabs in this order */
    int zx, zy, zw, zh;         /* where it was before its zone */
    int loose;                  /* never in a zone: a dialog, a fixed size, a game, slynx's own */
    int for_desktop;            /* minimised by "show the desktop": it comes back with the next press */
    int fx_note;                /* slynxsys trying out shadows (1) and fades (2) unsaved; -1 none */
    unsigned fps;               /* the frame budget it has (_SLYNX_FPS, for slynxcap); 0 none */
    struct Client *next;        /* most recently focused first */
} Client;

static Client *CLIENTS;
static Client *FOCUS;
static Cursor CUR_NORMAL, CUR_MOVE, CUR_SIZE[9];

/* ---- dragging ---- */
enum { DRAG_NONE, DRAG_MOVE, DRAG_RESIZE };
enum { E_LEFT = 1, E_RIGHT = 2, E_TOP = 4, E_BOTTOM = 8 };
static struct {
    int mode, edges;
    Client *c;
    int px, py;                 /* where the pointer started */
    int x, y, w, h;             /* the frame when it started */
    int keys;                   /* started from the keyboard (Alt+F7 / F8): no button held; a click
                                 * or Enter ends it, Escape cancels, the arrows move the pointer */
    int moved;                  /* a window in a zone: really moved (past a few pixels), so it's
                                 * dropped into the zone under the pointer when let go */
    int max;                    /* it was maximised (MAX_…), its own size then: Escape gives both back */
    int ox, oy, ow, oh;
    /* held at the left or right edge of the screen: the workspace before or after comes, the window
     * in hand (slynxsys → Workspaces, off by default) */
    int edge;                   /* switched on, and more than one workspace */
    int off;                    /* the pointer was away from the edge since the start, or the last change */
    long since;                 /* at the edge since then (ms), 0: not there */
    int carried;                /* the workspace has changed in this drag */
    int wx, wy;                 /* where the pointer was put then */
    int shown, desk, zone;      /* before: the workspace shown, the window's own, its zone */
    long zseq;
} DRAG;

static Time LAST_TITLE_CLICK;
static Client *LAST_TITLE_CLIENT;

/* ---- sizes from the theme ---- */
static int border_px(void)
{
    int b = sx_line_px(A, A->theme.border_width);
    return b > 0 ? b : (A->theme.border_width > 0);
}

/* the title bars: Normal, Bigger or Biggest (theme "title-size", slynxsys → Appearance → Fonts;
 * the same in every theme, like the fonts). Bigger: the bar, its text, the buttons and the little
 * icon all grow, for eyes that want them bigger. */
static XftFont *TFONT;                  /* the title's font when it's bigger; NULL: the normal one */
static int TSTEP = -1;                  /* the step TFONT was made for; -1: make it again */

static int title_step(void)
{
    const char *v = sx_theme_get("title-size");
    return v && !strcmp(v, "biggest") ? 2 : v && !strcmp(v, "bigger") ? 1 : 0;
}

static double title_factor(void)
{
    static const double F[] = { 1.0, 1.3, 1.6 };
    return F[title_step()];
}

/* the normal font at the title's size: the same family and drawing, its pixel size grown (a
 * bitmap font like Terminus gets its nearest size) */
static XftFont *title_font(void)
{
    int step = title_step();
    if (step == TSTEP)
        return TFONT ? TFONT : A->font;
    if (TFONT)
        XftFontClose(D, TFONT);
    TFONT = NULL;
    TSTEP = step;
    if (!step || !A->font)
        return A->font;
    FcPattern *p = FcPatternDuplicate(A->font->pattern);
    double px = A->font->height;
    FcPatternGetDouble(p, FC_PIXEL_SIZE, 0, &px);
    FcPatternDel(p, FC_PIXEL_SIZE);
    FcPatternDel(p, FC_SIZE);
    FcPatternDel(p, FC_FILE);
    FcPatternDel(p, FC_INDEX);
    FcPatternAddDouble(p, FC_PIXEL_SIZE, px * title_factor());
    FcResult r;
    FcPattern *m = XftFontMatch(D, DefaultScreen(D), p, &r);
    FcPatternDestroy(p);
    if (m && !(TFONT = XftFontOpenPattern(D, m)))
        FcPatternDestroy(m);
    return TFONT ? TFONT : A->font;
}

static int title_px(void)
{
    return sx_font_height(title_font()) + 2 * sx_space(A, SX_ROW) - sx_pt(A, 3);
}

/* touch mode (slynxsys → Appearance → Touch): the edge you resize by is wide enough for a finger.
 * The title bar and its buttons grow by themselves: they come from the theme's spacing, which
 * touch mode doubles (lib/theme.c). A double-tap on the title is the double-click that maximises. */
static int TOUCH;
/* snapping (Appearance → Touch, off unless switched on): a window let go at
 * the left or right edge takes that half of the screen, at the top the whole of it */
static int SNAP;

static int grip_px(void)
{
    return TOUCH ? sx_pt_fixed(A, 18) : sx_pt(A, 4.5);
}

/* ---- X errors: windows vanish while we talk about them; that's normal for a WM ---- */
static int OTHER_WM;
static int on_error_start(Display *d, XErrorEvent *e)
{
    (void) d;
    if (e->error_code == BadAccess)
        OTHER_WM = 1;
    return 0;
}

static int on_error(Display *d, XErrorEvent *e)
{
    (void) d;
    comp_x_error(e);
    return 0;
}

static Client *find(Window w)
{
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->win == w || c->frame == w || c->grip == w)
            return c;
    return NULL;
}

/* ---- tiling, part 1: who shares a zone (the rest after the workspaces) ----
 * A workspace may have a template (tiling.c): its windows sit in zones. Several in one zone are a
 * stack: one shown, the others "behind" (their frames unmapped, as minimised ones), tabs in the
 * shown one's title bar. */
#define MAX_STACK 16
/* a zone's number: the monitor it's on × TILE_MAX_ZONES + the template's zone (each monitor has
 * the workspace's template; one zone on one monitor is one stack). A monitor gone: the main one */
#define ZONE_ID(m, z) ((m) * TILE_MAX_ZONES + (z))
#define ZONE_OF(id) ((id) % TILE_MAX_ZONES)
#define ZONE_MON(id) ((id) / TILE_MAX_ZONES < N_MON ? (id) / TILE_MAX_ZONES : MON_MAIN)
static int same_zone(const Client *a, const Client *b)
{
    return a->zone >= 0 && a->zone == b->zone && a->desk == b->desk;
}

/* the stack c is in, in the order they came (its tabs); minimised ones aren't in it */
static int stack_of(const Client *c, Client **out)
{
    int n = 0;
    if (c->zone < 0)
        return 0;
    for (Client *o = CLIENTS; o && n < MAX_STACK; o = o->next)
        if (same_zone(o, c) && !o->minimized)
            out[n++] = o;
    for (int i = 1; i < n; i++)          /* a few at most: insertion sort by when they came */
        for (int j = i; j > 0 && out[j]->zseq < out[j - 1]->zseq; j--) {
            Client *t = out[j];
            out[j] = out[j - 1];
            out[j - 1] = t;
        }
    return n;
}

/* the WM's own settings (~/.config/slynx/wm, slynxsys → Appearance): what it does, not the
 * theme's look; a theme from before that still says it counts while the file says nothing */
static int fs_setting(const char *key)
{
    return sx_setting_bool("wm", key, sx_theme_bool(key, 1));
}

/* ---- properties ---- */
/* _NET_WM_ICON: sizes one after another, each width, height, then its pixels as 0xAARRGGBB in
 * 32-bit CARDINALs (which Xlib hands out as longs); we keep the one nearest the title's height */
/* slynx icons only: ours for its class, else our letter for it, else the letter written */
static void read_our_icon(Client *c)
{
    int want = sx_font_height(title_font());
    XClassHint ch = { 0 };
    char name[128] = "";
    if (XGetClassHint(D, c->win, &ch)) {
        const char *tries[] = { ch.res_name, ch.res_class };
        for (int k = 0; k < 2 && !c->icon; k++) {
            if (!tries[k] || strchr(tries[k], '/') || tries[k][0] == '.')   /* a name, never a path */
                continue;
            snprintf(name, sizeof name, "%s", tries[k]);
            for (char *p = name; *p; p++)
                *p = (char) tolower((unsigned char) *p);
            c->icon = sx_icon_load(A, name, want);
        }
        if (ch.res_class)                       /* the letter: the program's name, not its window's */
            snprintf(name, sizeof name, "%s", ch.res_class);
        XFree(ch.res_name);
        XFree(ch.res_class);
    }
    if (!c->icon)
        c->icon = sx_icon_letter(A, *name ? name : c->title, want, c->letter);
}

static void read_icon(Client *c)
{
    sx_image_free(c->icon);
    c->icon = NULL;
    c->letter[0] = 0;
    XClassHint mine = { 0 };            /* the one you chose for this program comes before all others */
    if (XGetClassHint(D, c->win, &mine)) {
        c->icon = sx_icon_load_chosen(A, mine.res_class && *mine.res_class ? mine.res_class : mine.res_name,
                                      sx_font_height(title_font()));
        XFree(mine.res_name);
        XFree(mine.res_class);
        if (c->icon)
            return;
    }
    if (sx_icons_ours_only()) {
        read_our_icon(c);
        return;
    }
    {                               /* ours first (slynx draws it): the program's own picture only after */
        XClassHint ch = { 0 };
        if (XGetClassHint(D, c->win, &ch)) {
            const char *tries[] = { ch.res_name, ch.res_class };
            for (int k = 0; k < 2 && !c->icon; k++)
                if (tries[k] && !strchr(tries[k], '/') && tries[k][0] != '.')
                    c->icon = sx_icon_load_ours(A, tries[k], sx_font_height(title_font()));
            XFree(ch.res_name);
            XFree(ch.res_class);
        }
        if (c->icon)
            return;
    }
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(D, c->win, AT[NET_WM_ICON], 0, 4 << 20, False, XA_CARDINAL, &type, &format, &n, &after,
                           &data) != Success || !data || format != 32 || n < 3) {
        if (data)
            XFree(data);
        data = NULL;
        n = 0;
    }
    long *v = data ? (long *) data : NULL;
    int want = sx_font_height(title_font()), bw = 0, bh = 0;
    long *best = NULL;
    for (unsigned long i = 0; i + 2 < n;) {
        long w = v[i] & 0xffffffff, h = v[i + 1] & 0xffffffff;
        if (w < 1 || h < 1 || w > 1024 || h > 1024 || (unsigned long) (w * h) > n - i - 2)
            break;
        /* better: none yet; or it reaches `want` and is smaller; or the best is too small and it's bigger */
        if (!best || (w >= want && (bw < want || w < bw)) || (bw < want && w > bw))
            best = v + i + 2, bw = (int) w, bh = (int) h;
        i += 2 + (unsigned long) (w * h);
    }
    if (!best) {                    /* none of its own: its class's icon from the icon theme (firefox, steam) */
        if (data)
            XFree(data);
        XClassHint ch = { 0 };
        if (XGetClassHint(D, c->win, &ch)) {
            char name[128];
            const char *tries[] = { ch.res_name, ch.res_class };
            for (int k = 0; k < 2 && !c->icon; k++) {
                if (!tries[k] || strchr(tries[k], '/') || tries[k][0] == '.')   /* a name, never a path */
                    continue;
                snprintf(name, sizeof name, "%s", tries[k]);
                for (char *p = name; *p; p++)
                    *p = (char) tolower((unsigned char) *p);
                c->icon = sx_icon_load(A, name, want);
            }
            XFree(ch.res_name);
            XFree(ch.res_class);
        }
        return;
    }
    if (best) {
        uint32_t *px = malloc((size_t) bw * (size_t) bh * 4);
        for (int i = 0; px && i < bw * bh; i++)
            px[i] = (uint32_t) best[i];
        if (px)
            c->icon = sx_image_new(A, px, bw, bh);
        free(px);
    }
    XFree(data);
}

static int icons_in_titles(void)
{
    const char *v = sx_theme_get("window-icons");
    return v && (!strcmp(v, "on") || !strcmp(v, "yes") || !strcmp(v, "true") || !strcmp(v, "1"));
}

static void read_title(Client *c)
{
    XTextProperty tp;
    c->title[0] = 0;
    if ((XGetTextProperty(D, c->win, &tp, AT[NET_WM_NAME]) && tp.nitems) ||
        (XGetWMName(D, c->win, &tp) && tp.nitems)) {
        char **list = NULL;
        int n = 0;
        if (Xutf8TextPropertyToTextList(D, &tp, &list, &n) >= Success && n > 0 && list) {
            snprintf(c->title, sizeof c->title, "%s", list[0]);
            XFreeStringList(list);
        } else {
            snprintf(c->title, sizeof c->title, "%s", (char *) tp.value);
        }
        XFree(tp.value);
    }
}

static void read_hints(Client *c)
{
    XSizeHints sh;
    long supplied;
    c->min_w = c->min_h = sx_pt(A, 45);
    if (XGetWMNormalHints(D, c->win, &sh, &supplied) && (sh.flags & PMinSize)) {
        if (sh.min_width > c->min_w)
            c->min_w = sh.min_width;
        if (sh.min_height > c->min_h)
            c->min_h = sh.min_height;
    }
    Atom *protos;
    int n;
    c->can_delete = c->take_focus = 0;
    if (XGetWMProtocols(D, c->win, &protos, &n)) {
        for (int i = 0; i < n; i++) {
            if (protos[i] == AT[WM_DELETE])
                c->can_delete = 1;
            if (protos[i] == AT[WM_TAKE_FOCUS])
                c->take_focus = 1;
        }
        XFree(protos);
    }
    c->wants_input = 1;
    XWMHints *wh = XGetWMHints(D, c->win);
    if (wh) {
        if (wh->flags & InputHint)
            c->wants_input = wh->input;
        XFree(wh);
    }
}

static Atom window_type(Window w)
{
    Atom type, *val = NULL;
    int fmt;
    unsigned long n, after;
    Atom result = None;
    if (XGetWindowProperty(D, w, AT[NET_TYPE], 0, 8, False, XA_ATOM, &type, &fmt, &n, &after,
                           (unsigned char **) &val) == Success && val) {
        if (n)
            result = val[0];
        XFree(val);
    }
    return result;
}

/* Motif's old way to say "no frame, please": games and splash screens still use it */
static int wants_frame(Window w)
{
    Atom type;
    int fmt;
    unsigned long n, after;
    long *val = NULL;
    int yes = 1;
    if (XGetWindowProperty(D, w, AT[MOTIF_HINTS], 0, 5, False, AT[MOTIF_HINTS], &type, &fmt, &n, &after,
                           (unsigned char **) &val) == Success && val) {
        if (n >= 3 && (val[0] & 2) && val[2] == 0)     /* flags has DECORATIONS, decorations = none */
            yes = 0;
        XFree(val);
    }
    return yes;
}

static void set_wm_state(Window w, long state)
{
    long data[2] = { state, None };
    XChangeProperty(D, w, AT[WM_STATE], AT[WM_STATE], 32, PropModeReplace, (unsigned char *) data, 2);
}

/* _NET_CLIENT_LIST in the order the windows came, as EWMH says (CLIENTS goes by last use: Alt+Tab's):
 * a list that doesn't change at every click, for slynxcontrol and the bar */
static int by_born(const void *a, const void *b)
{
    unsigned long x = (*(Client *const *) a)->born, y = (*(Client *const *) b)->born;
    return x < y ? -1 : x > y;
}

static void update_client_list(void)
{
    Client *cl[512];
    Window list[512];
    int n = 0;
    for (Client *c = CLIENTS; c && n < 512; c = c->next)
        cl[n++] = c;
    qsort(cl, (size_t) n, sizeof cl[0], by_born);
    for (int i = 0; i < n; i++)
        list[i] = cl[i]->win;
    XChangeProperty(D, ROOT, AT[NET_CLIENT_LIST], XA_WINDOW, 32, PropModeReplace, (unsigned char *) list, n);
}

static void set_net_state(Client *c)
{
    Atom s[10];                 /* every one of them at once */
    int n = 0;
    if (c->minimized)
        s[n++] = AT[NET_HIDDEN];
    if (c->fullscreen)
        s[n++] = AT[NET_FULLSCREEN];
    if (c->maximized & MAX_V)
        s[n++] = AT[NET_MAX_V];
    if (c->maximized & MAX_H)
        s[n++] = AT[NET_MAX_H];
    if (c->above)
        s[n++] = AT[NET_ABOVE];
    if (c->modal)
        s[n++] = AT[NET_MODAL];
    if (c->skip_bar)
        s[n++] = AT[NET_SKIP_TASKBAR];
    if (c->skip_pager)
        s[n++] = AT[NET_SKIP_PAGER];
    if (c->desk < 0)
        s[n++] = AT[NET_STICKY];
    if (c->below)
        s[n++] = AT[NET_BELOW];
    XChangeProperty(D, c->win, AT[NET_STATE], XA_ATOM, 32, PropModeReplace, (unsigned char *) s, n);
}

/* ---- drawing the frame ---- */
#define N_BUTTONS 4                     /* × close, □ maximise, – minimise, the pin (always on top) */

/* the pin: a pushpin's round head and its needle, slanted; pinned: filled in the accent */
static void draw_pin(SxCanvas *cv, const XftColor *ink, const XftColor *fill, const XftColor *bar, double cx,
                     double cy, double s, double lw)
{
    double hx = cx + s * 0.35, hy = cy - s * 0.35, r = s * 0.55;
    sx_line(cv, fill ? fill : ink, hx - r * 0.7, hy + r * 0.7, cx - s, cy + s, lw * 1.3);   /* the needle */
    sx_circle(cv, fill ? fill : ink, hx, hy, r);
    if (!fill)                          /* not pinned: the head a ring */
        sx_circle(cv, bar, hx, hy, r - lw * 1.3);
}
static void button_box(Client *c, int which, int *x, int *y, int *w, int *h)
{
    int s = c->t;
    *w = s + sx_pt(A, 6);
    *h = s;
    *x = c->w - c->b - which * *w;
    *y = c->b;
}

static void draw_frame(Client *c)
{
    if (!c->b && !c->t)
        return;
    SxTheme *t = &A->theme;
    SxCanvas *cv = &c->canvas;
    XftFont *tf = title_font();         /* Bigger title bars: their text, icon and buttons too */
    double grow = title_factor();
    sx_canvas_resize(cv, A, c->frame, c->w, c->t + 2 * c->b);
    int focused = c == FOCUS;
    sx_fill(cv, &t->border, 0, 0, c->w, cv->h);
    const XftColor *bar = focused ? &t->surface : &t->bg;
    sx_fill(cv, bar, c->b, c->b, c->w - 2 * c->b, c->t);
    sx_bevel(cv, A, bar, c->b, c->b, c->w - 2 * c->b, c->t, 0, 0);   /* 3D (theme "bevel"): a soft gradient */
    if (c->t) {
        /* the buttons on the right: × close, □ maximise, – minimise (to slynxcontrol), the pin */
        for (int which = 1; which <= N_BUTTONS; which++) {
            int bx, by, bw, bh;
            button_box(c, which, &bx, &by, &bw, &bh);
            if (c->hot == which) {
                XftColor hl;
                if (which == 1)
                    hl = t->danger;
                else
                    sx_color_mix(A, bar, &t->fg, c->down == which ? t->pressed : t->hover, &hl);
                sx_fill(cv, &hl, bx, by, bw, bh);
            }
            const XftColor *ink = c->hot == which && which == 1 ? &t->fg : focused ? &t->fg : &t->dim;
            double cx = bx + bw / 2.0, cy = by + bh / 2.0, s = sx_pt(A, 3.75) * grow,
                   lw = sx_stroke(sx_pt(A, 3.75), 0.2) * (grow > 1 ? grow * 0.9 : 1);
            if (which == 1) {
                sx_line(cv, ink, cx - s, cy - s, cx + s, cy + s, lw * 1.2);
                sx_line(cv, ink, cx - s, cy + s, cx + s, cy - s, lw * 1.2);
            } else if (which == 3) {
                double h = s * 0.9;
                sx_fill(cv, ink, (int) (cx - h), (int) (cy + h - lw), (int) (2 * h), (int) (lw * 1.2 + 0.5));
            } else if (which == 4) {
                draw_pin(cv, ink, c->above ? &t->accent : NULL, bar, cx, cy, s * 0.9, lw);
            } else {
                double h = s * 0.9;
                sx_fill(cv, ink, (int) (cx - h), (int) (cy - h), (int) (2 * h), (int) lw);
                sx_fill(cv, ink, (int) (cx - h), (int) (cy + h - lw), (int) (2 * h), (int) lw);
                sx_fill(cv, ink, (int) (cx - h), (int) (cy - h), (int) lw, (int) (2 * h));
                sx_fill(cv, ink, (int) (cx + h - lw), (int) (cy - h), (int) lw, (int) (2 * h));
                if (c->maximized == MAX_BOTH)   /* a second square behind: "restore" (tall or wide: □ makes it both) */
                    sx_fill(cv, ink, (int) (cx - h + 2 * lw), (int) (cy - h - 2 * lw), (int) (2 * h), (int) lw);
            }
        }
        /* the title, cut short before the buttons */
        int bx, by, bw, bh;
        button_box(c, N_BUTTONS, &bx, &by, &bw, &bh);
        int pad = sx_space(A, SX_TO_LABEL), tx = c->b + pad;
        Client *st[MAX_STACK];
        int ns = stack_of(c, st);
        if ((c->icon || c->letter[0]) && icons_in_titles() && ns < 2) {   /* tiny: as tall as the title's letters */
            int is = sx_font_height(tf);
            if (c->icon)
                sx_image_draw(cv, c->icon, tx, c->b + (c->t - is) / 2, is, is);
            else                                /* our letter isn't drawn yet: written, in the text colour */
                sx_text(cv, tf, focused ? &t->fg : &t->dim, tx + (is - sx_text_width(A, tf, c->letter)) / 2,
                        c->b + (c->t - is) / 2, c->letter);
            tx += is + sx_pt(A, 4.5);
        }
        int room = bx - pad - tx;
        if (ns > 1) {                   /* a stack: a tab for each, this one's marked */
            int tx0 = c->b, tw = (bx - c->b) / ns;
            for (int i = 0; i < ns; i++) {
                int x0 = tx0 + i * tw, me = st[i] == c;
                if (!me)
                    sx_fill(cv, &t->bg, x0, c->b, tw, c->t);
                if (i)
                    sx_fill(cv, &t->border, x0, c->b, sx_pt(A, 0.75) > 0 ? sx_pt(A, 0.75) : 1, c->t);
                if (me)                 /* the shown one: a line in the accent under it */
                    sx_fill(cv, &t->accent, x0, c->b + c->t - sx_pt(A, 1.5), tw, sx_pt(A, 1.5));
                int r = tw - 2 * pad;
                XRectangle cl = { (short) (x0 + pad), (short) c->b, (unsigned short) (r > 0 ? r : 0), (unsigned short) c->t };
                XftDrawSetClipRectangles(cv->xft, 0, 0, &cl, 1);
                sx_text(cv, tf, me && focused ? &t->fg : &t->dim, x0 + pad,
                        c->b + (c->t - sx_font_height(tf)) / 2, st[i]->title);
                XftDrawSetClip(cv->xft, None);
            }
        } else {
            XRectangle clip = { (short) tx, (short) c->b, (unsigned short) (room > 0 ? room : 0), (unsigned short) c->t };
            XftDrawSetClipRectangles(cv->xft, 0, 0, &clip, 1);
            sx_text(cv, tf, focused ? &t->fg : &t->dim, tx, c->b + (c->t - sx_font_height(tf)) / 2, c->title);
            XftDrawSetClip(cv->xft, None);
        }
    }
    /* the canvas covers the top; the sides and bottom are just the border colour */
    sx_canvas_show(cv, c->frame);
    XSetWindowBackground(D, c->frame, c->argb ? sx_argb_pixel(&t->border) : t->border.pixel);
}

/* ---- geometry ---- */
static void send_configure(Client *c)
{
    /* tell the program where its window really is on the screen (ICCCM wants this) */
    XConfigureEvent ce = {
        .type = ConfigureNotify, .display = D, .event = c->win, .window = c->win,
        .x = c->x + c->b, .y = c->y + c->b + c->t, .width = c->w - 2 * c->b, .height = c->h - 2 * c->b - c->t,
        .border_width = 0, .above = None, .override_redirect = False,
    };
    XSendEvent(D, c->win, False, StructureNotifyMask, (XEvent *) &ce);
}

/* the resize strip just outside a window; none where its size isn't yours to drag: fullscreen,
 * maximised, or in a zone (there it would lie over the neighbour's edge and take its clicks); and
 * none while the window isn't shown (minimised, on another workspace, behind in its stack): a
 * hidden window that resizes itself (Chromium does) left an invisible strip where it had been,
 * and a click there began a resize (the "bottom right" arrow on the empty desktop, 5 + 6 Dec) */
static void place_grip(Client *c)
{
    int g = c->fullscreen || c->maximized || c->zone >= 0 || c->minimized || c->away || c->behind ? 0 : grip_px();
    if (!g) {
        XUnmapWindow(D, c->grip);
        return;
    }
    XMoveResizeWindow(D, c->grip, c->x - g, c->y - g, c->w + 2 * g, c->h + 2 * g);
    XMapWindow(D, c->grip);
    Window order[2] = { c->frame, c->grip };      /* the grip right below its frame */
    XRestackWindows(D, order, 2);
}

static void work_area(int *x, int *y, int *w, int *h);
enum { M_LEFT, M_RIGHT, M_TOP, M_BOTTOM };     /* a monitor's edges (and a strut's, in this order) */
static int mon_at(int x, int y);
static int mon_edge_free(int m, int side);
static void mon_area(int m, int *x, int *y, int *w, int *h);

/* A window's title bar always within reach: never above the work area's top (the screen's, or under
 * a bar there), never below its bottom, and some of the window on the screen at either side. A
 * program placing itself at 0,0 lands just under; a drag stops at the edge. Not a fullscreen one.
 * Up and down by the monitor its title is on, where no other monitor lies beyond (a drag goes on
 * to one below or above); sideways by the whole screen */
static void keep_reachable(Client *c)
{
    if (c->fullscreen)
        return;
    int ax, ay, aw, ah, keep = sx_pt(A, 60);
    work_area(&ax, &ay, &aw, &ah);
    if (c->x + c->w < ax + keep)
        c->x = ax + keep - c->w;
    if (c->x > ax + aw - keep)
        c->x = ax + aw - keep;
    int m = mon_at(c->x + c->w / 2, c->y + c->b + c->t / 2);
    mon_area(m, &ax, &ay, &aw, &ah);
    if (mon_edge_free(m, M_BOTTOM) && c->y > ay + ah - c->b - c->t)
        c->y = ay + ah - c->b - c->t;
    if (mon_edge_free(m, M_TOP) && c->y < ay)
        c->y = ay;
}

static void apply_geometry(Client *c)
{
    keep_reachable(c);
    int cw = c->w - 2 * c->b, ch = c->h - 2 * c->b - c->t;
    if (cw < 1)
        cw = 1;
    if (ch < 1)
        ch = 1;
    XMoveResizeWindow(D, c->frame, c->x, c->y, c->w, c->h);
    XMoveResizeWindow(D, c->win, c->b, c->b + c->t, cw, ch);
    place_grip(c);
    long ext[4] = { c->b, c->b, c->b + c->t, c->b };   /* left, right, top, bottom */
    XChangeProperty(D, c->win, AT[NET_EXTENTS], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) ext, 4);
    send_configure(c);
    draw_frame(c);
}

static void screen_size(int *w, int *h)
{
    *w = DisplayWidth(D, A->screen);
    *h = DisplayHeight(D, A->screen);
}

/* ---- the monitors (XRandR), kept: read at the start and when they change (xrandr, a plug).
 * One workspace spans them all; a window is maximised, halved, put in a zone and opened on one
 * of them. A zone number says which: monitor × TILE_MAX_ZONES + the template's zone ---- */
#define MAX_MON 8
static XRectangle MON[MAX_MON];
static Atom MON_NAME[MAX_MON];          /* its output's name (eDP, HDMI-1): which one moved where */
static int N_MON, MON_MAIN;             /* how many; the primary one (the bar's) */

static void mons_read(void)
{
    int n = 0, ev, er;
    N_MON = MON_MAIN = 0;
    if (XRRQueryExtension(D, &ev, &er)) {
        XRRMonitorInfo *m = XRRGetMonitors(D, ROOT, True, &n);
        for (int i = 0; m && i < n && N_MON < MAX_MON; i++) {
            if (m[i].width <= 0 || m[i].height <= 0)
                continue;
            if (m[i].primary)
                MON_MAIN = N_MON;
            MON_NAME[N_MON] = m[i].name;
            MON[N_MON++] = (XRectangle) { (short) m[i].x, (short) m[i].y, (unsigned short) m[i].width,
                                          (unsigned short) m[i].height };
        }
        if (m)
            XRRFreeMonitors(m);
    }
    if (!N_MON) {
        int sw, sh;
        screen_size(&sw, &sh);
        MON[0] = (XRectangle) { 0, 0, (unsigned short) sw, (unsigned short) sh };
        N_MON = 1;
    }
    /* word for the bars (they sit on the main one): the main monitor, then every one */
    long v[4 * (MAX_MON + 1)];
    const XRectangle *order[MAX_MON + 1] = { &MON[MON_MAIN] };
    for (int i = 0; i < N_MON; i++)
        order[i + 1] = &MON[i];
    for (int i = 0; i <= N_MON; i++)
        v[4 * i] = order[i]->x, v[4 * i + 1] = order[i]->y, v[4 * i + 2] = order[i]->width, v[4 * i + 3] = order[i]->height;
    XChangeProperty(D, ROOT, XInternAtom(D, "_SLYNX_MONITORS", False), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) v, 4 * (N_MON + 1));
}

/* the monitor a point is on, else the nearest (a dead corner of unequal ones) */
static int mon_at(int x, int y)
{
    int best = 0;
    long dist = -1;
    for (int i = 0; i < N_MON; i++) {
        const XRectangle *r = &MON[i];
        long dx = x < r->x ? r->x - x : x >= r->x + r->width ? x - (r->x + r->width - 1) : 0;
        long dy = y < r->y ? r->y - y : y >= r->y + r->height ? y - (r->y + r->height - 1) : 0;
        if (dist < 0 || dx * dx + dy * dy < dist)
            dist = dx * dx + dy * dy, best = i;
    }
    return best;
}

/* the monitor a window is on: where its middle is */
static int mon_of(const Client *c)
{
    return mon_at(c->x + c->w / 2, c->y + c->h / 2);
}

/* the monitor under the pointer */
static int mon_pointer(void)
{
    Window r, ch;
    int rx = 0, ry = 0, wx, wy;
    unsigned mask;
    XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    return mon_at(rx, ry);
}

/* no other monitor beside this edge of m: the pointer stops there (a snap), a window stops there */
static int mon_edge_free(int m, int side)
{
    const XRectangle *a = &MON[m];
    for (int i = 0; i < N_MON; i++) {
        const XRectangle *b = &MON[i];
        if (i == m)
            continue;
        int across_x = b->x < a->x + a->width && b->x + b->width > a->x;
        int across_y = b->y < a->y + a->height && b->y + b->height > a->y;
        if ((side == M_LEFT && across_y && b->x + b->width == a->x) ||
            (side == M_RIGHT && across_y && b->x == a->x + a->width) ||
            (side == M_TOP && across_x && b->y + b->height == a->y) ||
            (side == M_BOTTOM && across_x && b->y == a->y + a->height))
            return 0;
    }
    return 1;
}

/* ---- docks (a bar, a panel): no frame, on top, and the room they keep at an edge ---- */
#define MAX_DOCKS 8
static struct {
    Window w;
    long left, right, top, bottom;      /* the room it keeps (_NET_WM_STRUT_PARTIAL / _STRUT) */
    long span[4][2];                    /* along which part of each edge (from … to): the PARTIAL's */
} DOCKS[MAX_DOCKS];
static int N_DOCKS;

static void read_strut(int i)
{
    Atom type;
    int format, sw, sh;
    unsigned long n, after;
    unsigned char *data = NULL;
    screen_size(&sw, &sh);
    DOCKS[i].left = DOCKS[i].right = DOCKS[i].top = DOCKS[i].bottom = 0;
    for (int e = 0; e < 4; e++) {       /* no PARTIAL: the whole edge */
        DOCKS[i].span[e][0] = 0;
        DOCKS[i].span[e][1] = (e < 2 ? sh : sw) - 1;
    }
    Atom names[2] = { AT[NET_STRUT_PARTIAL], AT[NET_STRUT] };
    for (int k = 0; k < 2; k++) {
        if (XGetWindowProperty(D, DOCKS[i].w, names[k], 0, 12, False, XA_CARDINAL, &type, &format, &n, &after,
                               &data) == Success && data && n >= 4 && format == 32) {
            long *v = (long *) data;
            DOCKS[i].left = v[0], DOCKS[i].right = v[1], DOCKS[i].top = v[2], DOCKS[i].bottom = v[3];
            if (n >= 12)
                for (int e = 0; e < 4; e++)
                    DOCKS[i].span[e][0] = v[4 + 2 * e], DOCKS[i].span[e][1] = v[5 + 2 * e];
            XFree(data);
            return;
        }
        if (data)
            XFree(data);
        data = NULL;
    }
}

/* monitor m without the docks' room on it: where windows are maximised, halved, zoned and put.
 * A dock's room counts on a monitor when its inner edge lies in it, along a part of the edge
 * the monitor has (a bar on the left monitor leaves the right one whole) */
static void mon_area(int m, int *x, int *y, int *w, int *h)
{
    int sw, sh;
    screen_size(&sw, &sh);
    const XRectangle *r = &MON[m];
    long l = r->x, t = r->y, rt = r->x + r->width, b = r->y + r->height;
    for (int i = 0; i < N_DOCKS; i++) {
        long (*s)[2] = DOCKS[i].span;
        int along_y = s[M_LEFT][0] < r->y + r->height && s[M_LEFT][1] >= r->y;
        if (DOCKS[i].left > 0 && along_y && DOCKS[i].left > l && DOCKS[i].left < rt)
            l = DOCKS[i].left;
        along_y = s[M_RIGHT][0] < r->y + r->height && s[M_RIGHT][1] >= r->y;
        if (DOCKS[i].right > 0 && along_y && sw - DOCKS[i].right < rt && sw - DOCKS[i].right > l)
            rt = sw - DOCKS[i].right;
        int along_x = s[M_TOP][0] < r->x + r->width && s[M_TOP][1] >= r->x;
        if (DOCKS[i].top > 0 && along_x && DOCKS[i].top > t && DOCKS[i].top < b)
            t = DOCKS[i].top;
        along_x = s[M_BOTTOM][0] < r->x + r->width && s[M_BOTTOM][1] >= r->x;
        if (DOCKS[i].bottom > 0 && along_x && sh - DOCKS[i].bottom < b && sh - DOCKS[i].bottom > t)
            b = sh - DOCKS[i].bottom;
    }
    *x = (int) l, *y = (int) t, *w = (int) (rt - l), *h = (int) (b - t);
}

/* the whole screen without the docks' room (_NET_WORKAREA, one rectangle for all monitors) */
static void work_area(int *x, int *y, int *w, int *h)
{
    int sw, sh;
    screen_size(&sw, &sh);
    long l = 0, r = 0, t = 0, b = 0;
    for (int i = 0; i < N_DOCKS; i++) {
        if (DOCKS[i].left > l) l = DOCKS[i].left;
        if (DOCKS[i].right > r) r = DOCKS[i].right;
        if (DOCKS[i].top > t) t = DOCKS[i].top;
        if (DOCKS[i].bottom > b) b = DOCKS[i].bottom;
    }
    *x = (int) l, *y = (int) t, *w = sw - (int) (l + r), *h = sh - (int) (t + b);
}

static void publish_workarea(void)
{
    int x, y, w, h;
    work_area(&x, &y, &w, &h);
    long v[4] = { x, y, w, h };
    XChangeProperty(D, ROOT, AT[NET_WORKAREA], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) v, 4);
}

static int dock_index(Window w)
{
    for (int i = 0; i < N_DOCKS; i++)
        if (DOCKS[i].w == w)
            return i;
    return -1;
}

static void docks_on_top(void);
static void refit_maximized(void);

static void add_dock(Window w)
{
    if (dock_index(w) >= 0 || N_DOCKS == MAX_DOCKS)
        return;
    DOCKS[N_DOCKS].w = w;
    XSelectInput(D, w, PropertyChangeMask | StructureNotifyMask);
    read_strut(N_DOCKS++);
    publish_workarea();
    refit_maximized();
    docks_on_top();
}

static void remove_dock(Window w)
{
    int i = dock_index(w);
    if (i < 0)
        return;
    DOCKS[i] = DOCKS[--N_DOCKS];
    publish_workarea();
    refit_maximized();
}

/* ---- focus and stacking ---- */
/* whose dialog it is: the program's window it says it belongs to (WM_TRANSIENT_FOR), when we frame
 * that one; None for the root or itself (GTK's "the whole program") */
static void read_owner(Client *c)
{
    Window o = None;
    c->owner = XGetTransientForHint(D, c->win, &o) && o != ROOT && o != c->win ? o : None;
}

static Client *owner_of(Client *c)
{
    Client *o = c->owner ? find(c->owner) : NULL;
    return o && o->win == c->owner ? o : NULL;
}

/* a question that belongs to no window of ours (a tool in the background asks): over everything
 * until it's answered, as a pinned one */
static int on_top(Client *c)
{
    return c->above || (c->modal && !owner_of(c));
}

/* its dialogs over it, theirs over them (a loop of owners stops after a few) */
static void raise_owned(Client *c, int depth)
{
    if (depth > 8)
        return;
    for (Client *p = CLIENTS; p; p = p->next)
        if (p != c && p->owner == c->win && !p->minimized && !p->away && !p->below) {
            XRaiseWindow(D, p->frame);
            place_grip(p);
            raise_owned(p, depth + 1);
        }
}

static void raise_client(Client *c)
{
    if (c->below && !c->fullscreen) {   /* never up: to the bottom once, its dialogs over the others */
        if (!c->sunk) {
            XLowerWindow(D, c->frame);
            c->sunk = 1;
        }
        place_grip(c);
        raise_owned(c, 0);
        docks_on_top();
        return;
    }
    c->sunk = 0;
    XRaiseWindow(D, c->frame);
    place_grip(c);
    raise_owned(c, 0);              /* a program's question never slips behind it */
    if (c->fullscreen)
        return;                     /* a fullscreen game stays over everything (its own dialogs too) */
    /* the pinned ones, and questions without a window, stay over the others: up again, unless this
     * is one of them */
    if (!on_top(c))
        for (Client *p = CLIENTS; p; p = p->next)
            if (on_top(p) && p != c && !p->minimized && !p->away) {
                XRaiseWindow(D, p->frame);
                place_grip(p);
                raise_owned(p, 0);
            }
    docks_on_top();                 /* a bar stays over windows */
}

/* pinned or not: on top of the others from now on (several may be) */
static void set_above(Client *c, int on)
{
    if (c->above == !!on)
        return;
    c->above = !!on;
    if (on)
        c->below = 0;
    set_net_state(c);
    draw_frame(c);
    raise_client(c);
}

/* under all the others from now on, or like any other again */
static void set_below(Client *c, int on)
{
    if (c->below == !!on)
        return;
    c->below = !!on;
    c->sunk = 0;
    if (on)
        c->above = 0;
    set_net_state(c);
    draw_frame(c);
    raise_client(c);
}

/* programs that redraw nonstop doing nothing (Steam: its whole window 60 times a second) are
 * shown less often: wm → slow (WM_CLASS names; default steam, "none" for none), slow-fps while
 * focused (30), slow-fps-behind while not (10) */
static void slow_setting(void)
{
    const char *list = sx_setting_get("wm", "slow");
    if (!list)
        list = "steam";
    else if (!strcmp(list, "none"))
        list = "";
    comp_set_slow(list, sx_setting_int("wm", "slow-fps", 30, 1, 240), sx_setting_int("wm", "slow-fps-behind", 10, 1, 240));
    comp_set_direct_list(sx_setting_get("wm", "direct"));   /* games straight to the screen, windowed too */
}

/* ---- the frame rate limit (slynxsys → Appearance → Screen; the work is done by slynxcap, an Xorg
 * module that holds a window's frames back to its budget before they're drawn) ----
 * wm: framecap = off (the default) / on, framecap-fps (the focused window, 60), framecap-behind
 * (every other window, 20), framecap-games = off (fullscreen windows and the direct = list keep no
 * limit). Each program's window gets _SLYNX_FPS; switched off, they all lose it at once. */
static Atom FPS_ATOM;

static void budgets(void)
{
    if (!FPS_ATOM)
        FPS_ATOM = XInternAtom(D, "_SLYNX_FPS", False);
    int on = sx_setting_bool("wm", "framecap", 0), games = sx_setting_bool("wm", "framecap-games", 0);
    unsigned front = (unsigned) sx_setting_int("wm", "framecap-fps", 60, 5, 500),
             behind = (unsigned) sx_setting_int("wm", "framecap-behind", 20, 1, 500);
    for (Client *c = CLIENTS; c; c = c->next) {
        unsigned want = !on ? 0 : !games && (c->fullscreen || comp_is_direct(c->win)) ? 0
                      : c == FOCUS ? front : behind;
        if (want == c->fps)
            continue;
        if (want) {
            long v = want;
            XChangeProperty(D, c->win, FPS_ATOM, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &v, 1);
        } else {
            XDeleteProperty(D, c->win, FPS_ATOM);
        }
        c->fps = want;
    }
}

static void focus(Client *c)
{
    /* a program waiting on its question: the keys go to the question (Enter, Escape answer it) */
    for (int k = 0; c && k < 8; k++) {
        Client *q = NULL;
        for (Client *p = CLIENTS; p && !q; p = p->next)
            if (p != c && p->owner == c->win && p->modal && !p->minimized && !p->away)
                q = p;
        if (!q)
            break;
        c = q;
    }
    Client *old = FOCUS;
    FOCUS = c;
    comp_set_focus(c ? c->frame : None);
    if (c) {
        /* most recently focused first in the list: that's the Alt+Tab order */
        Client **pp = &CLIENTS;
        while (*pp && *pp != c)
            pp = &(*pp)->next;
        if (*pp) {
            *pp = c->next;
            c->next = CLIENTS;
            CLIENTS = c;
        }
        if (c->wants_input)
            XSetInputFocus(D, c->win, RevertToPointerRoot, CurrentTime);
        if (c->take_focus) {
            XEvent ev = { .xclient = { .type = ClientMessage, .window = c->win, .message_type = AT[WM_PROTOCOLS],
                                       .format = 32, .data.l = { (long) AT[WM_TAKE_FOCUS], CurrentTime } } };
            XSendEvent(D, c->win, False, NoEventMask, &ev);
        }
        XChangeProperty(D, ROOT, AT[NET_ACTIVE], XA_WINDOW, 32, PropModeReplace, (unsigned char *) &c->win, 1);
        draw_frame(c);
    } else {
        XSetInputFocus(D, PointerRoot, RevertToPointerRoot, CurrentTime);
        XDeleteProperty(D, ROOT, AT[NET_ACTIVE]);
    }
    if (old && old != c)
        draw_frame(old);
    update_client_list();
    budgets();                  /* the focused one gets the front budget at once */
}

static void close_client(Client *c)
{
    if (c->can_delete) {        /* ask nicely: the program may want to save first */
        XEvent ev = { .xclient = { .type = ClientMessage, .window = c->win, .message_type = AT[WM_PROTOCOLS],
                                   .format = 32, .data.l = { (long) AT[WM_DELETE], CurrentTime } } };
        XSendEvent(D, c->win, False, NoEventMask, &ev);
    } else {
        XKillClient(D, c->win);
    }
}

static int on_this_desk(const struct Client *c);
static void read_n_desks(void);

static Client *zone_refill(int desk, int zone);
static void zone_front(Client *c);
static void zone_leave(Client *c, int back);
static void zone_join(Client *c, int z);
static int zone_pick(Client *c, int d, int m);

/* ---- minimised: no panel to go to; the window waits in slynxcontrol (Super) ---- */
static void end_drag(int cancel, Time t, const char *why);

static void minimize(Client *c)
{
    if (c->minimized)
        return;
    /* being dragged (Chromium minimised itself mid-resize, 26 + 29 Nov): the drag ends with it,
     * else the mouse stays held for a window no one sees */
    if (DRAG.c == c && DRAG.mode)
        end_drag(0, CurrentTime, "its window was minimised");
    c->minimized = 1;
    c->hot = c->down = 0;
    XUnmapWindow(D, c->grip);
    XUnmapWindow(D, c->frame);          /* the program's window stays mapped inside: no Unmap for it */
    set_wm_state(c->win, IconicState);
    set_net_state(c);
    Client *front = c->zone >= 0 && !c->behind ? zone_refill(c->desk, c->zone) : NULL;   /* its stack's next */
    if (FOCUS == c) {                   /* the focus goes to the one used before that is still there */
        Client *next = front;
        for (Client *o = CLIENTS; o && !next; o = o->next)
            if (o != c && !o->minimized && !o->behind && on_this_desk(o))
                next = o;
        FOCUS = NULL;
        focus(next);
        if (next)
            raise_client(next);
    }
}

static void restore(Client *c)
{
    if (!c->minimized)
        return;
    c->minimized = 0;
    if (c->zone >= 0) {                 /* back in its stack: the one shown */
        c->behind = 1;                  /* (zone_front maps it, below) */
        zone_front(c);
        set_wm_state(c->win, NormalState);
        set_net_state(c);
        return;
    }
    if (!on_this_desk(c)) {             /* its workspace isn't shown: it comes when that one does */
        c->away = 1;
        set_wm_state(c->win, NormalState);
        set_net_state(c);
        return;
    }
    XMapWindow(D, c->frame);
    place_grip(c);
    set_wm_state(c->win, NormalState);
    set_net_state(c);
}

/* ---- workspaces: 1 to start, up to 8 (~/.config/slynx/wm: workspaces, set in
 * slynxsys). A window belongs to one; switching hides the others' windows as minimising does (the
 * frame unmapped, the program notices nothing). EWMH, so pagers and tools understand them:
 * _NET_NUMBER_OF_DESKTOPS, _NET_CURRENT_DESKTOP, _NET_WM_DESKTOP; asked by message, they switch.
 * Keys: Ctrl+Alt+←/→ the one before / after (they wrap around), Ctrl+Alt+1 … 8 that one, with Shift the active
 * window goes along. Alt+Tab stays on the workspace shown. ---- */
#define MAX_DESKS 8
static int N_DESKS = 1, CUR_DESK;

static int on_this_desk(const Client *c)
{
    return c->desk < 0 || c->desk == CUR_DESK;
}

static void set_wm_desktop(Client *c)
{
    long d = c->desk < 0 ? 0xFFFFFFFFL : c->desk;
    XChangeProperty(D, c->win, AT[NET_WM_DESKTOP], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &d, 1);
}

static void publish_desks(void)
{
    long n = N_DESKS, cur = CUR_DESK;
    XChangeProperty(D, ROOT, AT[NET_N_DESKTOPS], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &n, 1);
    XChangeProperty(D, ROOT, AT[NET_CUR_DESKTOP], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &cur, 1);
    char names[64];
    int len = 0;
    for (int i = 0; i < N_DESKS; i++)
        len += snprintf(names + len, sizeof names - (size_t) len, "%d", i + 1) + 1;   /* "1\0" "2\0" … */
    XChangeProperty(D, ROOT, AT[NET_DESKTOP_NAMES], AT[UTF8], 8, PropModeReplace, (unsigned char *) names, len);
}

/* each window shown or hidden as its workspace is the one shown or not */
static void show_desk(void)
{
    for (Client *c = CLIENTS; c; c = c->next) {
        int here = on_this_desk(c);
        if (!here && !c->away && !c->minimized) {
            c->away = 1;
            XUnmapWindow(D, c->grip);
            XUnmapWindow(D, c->frame);
        } else if (here && c->away) {
            c->away = 0;
            if (!c->minimized && !c->behind) {
                XMapWindow(D, c->frame);
                place_grip(c);
            }
        } else if (!here) {
            c->away = 1;
        }
    }
}

static void go_desk(int d)
{
    if (d < 0 || d >= N_DESKS || d == CUR_DESK)
        return;
    CUR_DESK = d;
    show_desk();
    publish_desks();
    Client *next = NULL;                /* the one last used there */
    for (Client *c = CLIENTS; c && !next; c = c->next)
        if (on_this_desk(c) && !c->minimized && !c->behind)
            next = c;
    FOCUS = NULL;
    focus(next);                        /* not raised: the stacking is as it was there, and slynxcontrol
                                         * (open while you pick a workspace) stays on top */
}

/* the active window isn't shown (closed, moved to another workspace): the one used last on this one is
 * active then, or none; never one you can't see, where the keys would go (SCerovec) */
static void focus_here(void)
{
    if (FOCUS && on_this_desk(FOCUS) && !FOCUS->minimized && !FOCUS->behind)
        return;
    Client *n = NULL;
    for (Client *o = CLIENTS; o && !n; o = o->next)
        if (on_this_desk(o) && !o->minimized && !o->behind)
            n = o;
    if (!n && !FOCUS)
        return;
    FOCUS = NULL;
    focus(n);
}

/* c the one used last on its own workspace (not the one shown): on top and active when you go there */
static void first_there(Client *c)
{
    Client **pp = &CLIENTS;
    while (*pp && *pp != c)
        pp = &(*pp)->next;
    if (!*pp)
        return;
    *pp = c->next;
    for (pp = &CLIENTS; *pp && (*pp)->desk != c->desk;)
        pp = &(*pp)->next;
    c->next = *pp;
    *pp = c;
    update_client_list();
    raise_client(c);
}

static void move_to_desk(Client *c, int d)
{
    if (!c || d < -1 || d >= N_DESKS)   /* -1: on every workspace (a window's menu, a pager) */
        return;
    if (c->desk != d)
        zone_leave(c, 0);               /* its zone was the old workspace's */
    c->desk = d;
    set_wm_desktop(c);
    set_net_state(c);                   /* on every workspace is a state too */
    if (d >= 0 && tiling_zones(d) && !c->loose && !c->below && !c->fullscreen && c->zone < 0)
        zone_join(c, zone_pick(c, d, mon_of(c)));  /* a template workspace: no floating there */
    show_desk();
    focus_here();
}

/* how many there are (the setting; fewer: the windows of those gone come to the last one left) */
static void set_n_desks(int n)
{
    if (n < 1)
        n = 1;
    if (n > MAX_DESKS)
        n = MAX_DESKS;
    N_DESKS = n;
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->desk >= N_DESKS) {
            zone_leave(c, 0);
            c->desk = N_DESKS - 1;
            set_wm_desktop(c);
        }
    if (CUR_DESK >= N_DESKS)
        CUR_DESK = N_DESKS - 1;
    show_desk();
    focus_here();
    publish_desks();
}

static void read_n_desks(void)
{
    set_n_desks(sx_setting_int("wm", "workspaces", 1, 1, MAX_DESKS));
}

/* you go to another window (Alt+Tab, slynxcontrol): a fullscreen one you leave is minimised, as
 * it covers the whole desktop (and the right click on it); going back brings it back fullscreen.
 * Only when you switch: a game opening a window of its own keeps its place. */
static void switch_to(Client *c)
{
    Client *from = FOCUS;
    if (!on_this_desk(c))               /* on another workspace: we go there */
        go_desk(c->desk);
    restore(c);
    if (c->behind)                      /* in a stack: it's the one shown now */
        zone_front(c);
    focus(c);
    raise_client(c);
    if (from && from != c && from->fullscreen && !from->minimized &&
        fs_setting("fullscreen-minimise"))
        minimize(from);
}

/* round corners (the theme's radius; the compositor cuts them): a framed window, not maximised or
 * fullscreen, where a round corner would only look broken; and what a slynx program marks
 * _SLYNX_ROUND (its menus, lists, notes: the value is their border's width) */
/* the program in one of our frames (comp: shows a new frame once that has drawn) */
static Window client_of(Window frame)
{
    Client *c = find(frame);
    return c && c->frame == frame ? c->win : None;
}

static int wants_round(Window id, int *ring)
{
    *ring = 0;
    Client *c = find(id);
    if (c) {
        *ring = c->b;
        return c->frame == id && c->decorated && !c->maximized && !c->fullscreen;
    }
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    int on = 0;
    if (XGetWindowProperty(D, id, XInternAtom(D, "_SLYNX_ROUND", False), 0, 1, False, XA_CARDINAL, &type, &format,
                           &n, &after, &data) == Success && data && n == 1 && format == 32) {
        on = 1;
        *ring = (int) *(long *) data;
    }
    if (data)
        XFree(data);
    return on;
}

static void update_round(Client *c)
{
    int ring;
    int on = wants_round(c->frame, &ring);
    comp_set_round(c->frame, on, ring);
}

/* the border's colour for the compositor's rings round the corners */
static void border_to_comp(void)
{
    XRenderColor rc = A->theme.border.color;
    comp_set_border_color(rc);

}

/* a maximised window's place: the work area's height (MAX_V) and/or width (MAX_H), its own size
 * (sx … sh) in the other direction */
static void max_geometry(Client *c)
{
    int x, y, w, h;
    mon_area(mon_of(c), &x, &y, &w, &h);
    c->x = c->maximized & MAX_H ? x : c->sx;
    c->w = c->maximized & MAX_H ? w : c->sw;
    c->y = c->maximized & MAX_V ? y : c->sy;
    c->h = c->maximized & MAX_V ? h : c->sh;
}

/* the frame's border and title bar as they are now: none fullscreen; none maximised both ways when
 * slynxsys → Appearance → Screen says so (wm: max-hide-title, off by default). sx … sh, its own
 * size, are always with them */
static void frame_parts(Client *c)
{
    int bare = !c->decorated || c->fullscreen ||
               (c->maximized == MAX_BOTH && sx_setting_bool("wm", "max-hide-title", 0));
    c->b = bare ? 0 : border_px();
    c->t = bare ? 0 : title_px();
}

/* m: MAX_V, MAX_H, both (MAX_BOTH, the usual maximise) or 0 (its own size again). Only tall or
 * only wide counts as maximised everywhere else too: pulled by its title it comes back to its own
 * size, its edges wait until then, so sx … sh stay right for both directions */
static void set_max(Client *c, int m)
{
    if (c->fullscreen || m == c->maximized)
        return;
    if (!c->maximized)
        c->sx = c->x, c->sy = c->y, c->sw = c->w, c->sh = c->h;
    c->maximized = m;
    frame_parts(c);
    if (m)
        max_geometry(c);
    else
        c->x = c->sx, c->y = c->sy, c->w = c->sw, c->h = c->sh;
    set_net_state(c);
    apply_geometry(c);
    update_round(c);
}

/* maximised (both ways) or its own size */
static void set_maximized(Client *c, int on)
{
    set_max(c, on ? MAX_BOTH : 0);
}

/* □, a double-click on the title, the key: maximised both ways, or its own size if it is; only
 * tall or only wide becomes both */
static void toggle_maximized(Client *c)
{
    set_max(c, c->maximized == MAX_BOTH ? 0 : MAX_BOTH);
}

/* □ with the middle (MAX_V) or right (MAX_H) button: that direction on or off, the other kept */
static void toggle_max_dir(Client *c, int dir)
{
    set_max(c, c->maximized ^ dir);
}

static void set_fullscreen(Client *c, int on)
{
    if (on == c->fullscreen)
        return;
    c->fullscreen = on;                 /* first: raise_client asks it (over the bars or not) */
    if (on) {
        if (!c->maximized)
            c->sx = c->x, c->sy = c->y, c->sw = c->w, c->sh = c->h;
        const XRectangle *m = &MON[mon_of(c)];   /* its monitor, all of it */
        frame_parts(c);
        c->x = m->x, c->y = m->y, c->w = m->width, c->h = m->height;
        raise_client(c);                /* over everything, the bars too (SCerovec's Alt+F11) */
    } else {
        frame_parts(c);
        if (c->maximized) {
            max_geometry(c);
        } else {
            c->x = c->sx, c->y = c->sy, c->w = c->sw, c->h = c->sh;
        }
        if (c->below)
            raise_client(c);            /* down again */
        docks_on_top();                 /* back from fullscreen: the bars over it again */
    }
    set_net_state(c);
    apply_geometry(c);
    update_round(c);
    budgets();                  /* a fullscreen game: no limit unless "games too" */
}

/* docks over the windows; but a fullscreen window in front (a game) stays over everything */
static void docks_on_top(void)
{
    for (Client *c = CLIENTS; c; c = c->next)
        if (c == FOCUS && c->fullscreen && !c->minimized)
            return;
    for (int i = 0; i < N_DOCKS; i++)
        XRaiseWindow(D, DOCKS[i].w);
}

static void zone_place(Client *c);

/* it wants a frame now, or none any more: a game says so when it goes from fullscreen to a window (SWTOR through
 * Proton: taken in fullscreen without one). What's inside stays where it is and as big; the frame goes around it */
static void frame_again(Client *c)
{
    int want = wants_frame(c->win);
    if (want == c->decorated)
        return;
    int db = want ? border_px() : -border_px(), dt = want ? title_px() : -title_px();
    c->decorated = want;
    c->sx -= db, c->sy -= db + dt, c->sw += 2 * db, c->sh += 2 * db + dt;   /* its own size, for later */
    if (c->fullscreen)
        return;                         /* no frame now either way; when it comes back (set_fullscreen) */
    frame_parts(c);
    if (c->zone >= 0 && !c->maximized) {
        zone_place(c);
        return;
    }
    if (c->maximized)
        max_geometry(c);
    else
        c->x -= db, c->y -= db + dt, c->w += 2 * db, c->h += 2 * db + dt;
    apply_geometry(c);
    update_round(c);
}

/* a dock came, went or changed its room: maximised windows fit what is left, zones too */
static void refit_maximized(void)
{
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->maximized && !c->fullscreen) {
            max_geometry(c);
            apply_geometry(c);
        } else if (c->zone >= 0) {
            zone_place(c);
        }
}

/* max-hide-title switched (slynxsys): the maximised ones take it over at once */
static void max_title_setting(void)
{
    for (Client *c = CLIENTS; c; c = c->next) {
        int b = c->b, t = c->t;
        if (c->maximized != MAX_BOTH || c->fullscreen)
            continue;
        frame_parts(c);
        if (c->b != b || c->t != t) {
            max_geometry(c);
            apply_geometry(c);
        }
    }
}

/* ---- tiling, part 2: putting windows into zones ----
 * A workspace with a template has no floating windows: every window there is in
 * a zone (zone_pick: its program's zone, else an empty zone, else a tab in the zone you work in);
 * a drag moves it to the zone it's let go over (they stack as tabs). Dialogs, fixed sizes,
 * fullscreen games and slynx's own little windows stay loose. _SLYNX_ZONE on its window keeps the
 * zone over a restart. */
static Atom ZONE_ATOM;
static unsigned long ZSEQ;

static void set_behind(Client *c, int on)
{
    if (c->behind == on)
        return;
    c->behind = on;
    if (c->minimized || c->away)
        return;                         /* hidden anyway; shown again by restore / show_desk */
    if (on) {
        XUnmapWindow(D, c->grip);
        XUnmapWindow(D, c->frame);
    } else {
        XMapWindow(D, c->frame);
        place_grip(c);
    }
}

/* c's place: its zone in the work area (a maximised or fullscreen one stays so) */
static void zone_place(Client *c)
{
    if (c->zone < 0 || c->maximized || c->fullscreen)
        return;
    int ax, ay, aw, ah;
    mon_area(ZONE_MON(c->zone), &ax, &ay, &aw, &ah);
    tiling_rect(c->desk, ZONE_OF(c->zone), ax, ay, aw, ah, &c->x, &c->y, &c->w, &c->h);
    apply_geometry(c);
    update_round(c);
}

/* every one in c's stack drawn again (the tabs change) */
static void stack_redraw(Client *c)
{
    Client *st[MAX_STACK];
    int n = stack_of(c, st);
    for (int i = 0; i < n; i++)
        draw_frame(st[i]);
}

/* c the one shown in its stack, the others behind */
static void zone_front(Client *c)
{
    if (c->zone < 0)
        return;
    for (Client *o = CLIENTS; o; o = o->next)
        if (o != c && same_zone(o, c) && !o->minimized)
            set_behind(o, 1);
    set_behind(c, 0);
    stack_redraw(c);
}

/* a stack lost its shown one: the one used last comes forward. Returns the one shown, NULL: empty */
static Client *zone_refill(int desk, int zone)
{
    Client *first = NULL;
    for (Client *o = CLIENTS; o; o = o->next)
        if (o->zone == zone && o->desk == desk && !o->minimized) {
            if (!o->behind) {
                stack_redraw(o);
                return o;
            }
            if (!first)
                first = o;              /* the list is most recently used first */
        }
    if (first)
        zone_front(first);
    return first;
}

/* c into zone z of its workspace, shown there (the others in it behind) */
static void zone_join(Client *c, int z)
{
    if (c->zone == z)
        return;
    if (c->zone < 0 && !c->tiled)
        c->zx = c->x, c->zy = c->y, c->zw = c->w, c->zh = c->h;
    else if (c->zone >= 0) {            /* from another zone: that stack goes on without it */
        int old = c->zone;
        c->zone = -1;
        zone_refill(c->desk, old);
    }
    c->tiled = 0;
    if (c->maximized)
        set_maximized(c, 0);
    c->zone = z;
    c->zseq = ++ZSEQ;
    long v = z;
    XChangeProperty(D, c->win, ZONE_ATOM, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &v, 1);
    zone_place(c);
    c->behind = 1;
    zone_front(c);
}

/* c out of its zone; back: where it was before (else it stays where it is) */
static void zone_leave(Client *c, int back)
{
    if (c->zone < 0)
        return;
    int old = c->zone;
    c->zone = -1;
    set_behind(c, 0);
    XDeleteProperty(D, c->win, ZONE_ATOM);
    if (back && c->zw > 0) {
        c->x = c->zx, c->y = c->zy, c->w = c->zw, c->h = c->zh;
        apply_geometry(c);
        update_round(c);
    } else {
        draw_frame(c);                  /* no tabs any more */
        place_grip(c);                  /* its resize strip back */
    }
    zone_refill(c->desk, old);
}

/* the stack's next (dir 1) or previous (-1) one shown: Super+PgDn / PgUp */
static void zone_flip(Client *c, int dir)
{
    Client *st[MAX_STACK];
    int n = stack_of(c, st);
    if (n < 2)
        return;
    int i = 0;
    while (i < n && st[i] != c)
        i++;
    Client *to = st[((i + dir) % n + n) % n];
    zone_front(to);
    focus(to);
    raise_client(to);
}

/* ---- drag and drop between zones: the zone under the pointer lights up (a frame in the accent
 * colour, four thin strips), the window goes there when let go ---- */
static Window ZONE_HINT[4];

static int zone_at(int desk, int rx, int ry)
{
    int ax, ay, aw, ah, m = mon_at(rx, ry);
    mon_area(m, &ax, &ay, &aw, &ah);
    for (int z = 0; z < tiling_zones(desk); z++) {
        int x, y, w, h;
        tiling_rect(desk, z, ax, ay, aw, ah, &x, &y, &w, &h);
        if (rx >= x && rx < x + w && ry >= y && ry < y + h)
            return ZONE_ID(m, z);
    }
    return -1;
}

static void zone_hint_hide(void)
{
    for (int i = 0; i < 4; i++)
        if (ZONE_HINT[i])
            XUnmapWindow(D, ZONE_HINT[i]);
}

static void zone_hint(Client *c, int rx, int ry)
{
    int z = zone_at(c->desk, rx, ry);
    if (z < 0) {
        zone_hint_hide();
        return;
    }
    int ax, ay, aw, ah, x, y, w, h, t = sx_pt(A, 2.25) > 2 ? sx_pt(A, 2.25) : 3;
    mon_area(ZONE_MON(z), &ax, &ay, &aw, &ah);
    tiling_rect(c->desk, ZONE_OF(z), ax, ay, aw, ah, &x, &y, &w, &h);
    int r[4][4] = { { x, y, w, t }, { x, y + h - t, w, t }, { x, y, t, h }, { x + w - t, y, t, h } };
    for (int i = 0; i < 4; i++) {
        if (!ZONE_HINT[i]) {
            XSetWindowAttributes at = { .override_redirect = True, .background_pixel = A->theme.accent.pixel };
            ZONE_HINT[i] = XCreateWindow(D, ROOT, 0, 0, 1, 1, 0, CopyFromParent, InputOutput, CopyFromParent,
                                         CWOverrideRedirect | CWBackPixel, &at);
        }
        XSetWindowBackground(D, ZONE_HINT[i], A->theme.accent.pixel);   /* the theme may have changed */
        XMoveResizeWindow(D, ZONE_HINT[i], r[i][0], r[i][1], (unsigned) r[i][2], (unsigned) r[i][3]);
        XMapRaised(D, ZONE_HINT[i]);
        XClearWindow(D, ZONE_HINT[i]);
    }
}

/* a window that never goes into a zone */
static int floats(Client *c, Window parent, Atom type)
{
    if (c->below)
        return 1;                       /* a widget on the desktop takes no zone */
    if (parent || (type && type != XInternAtom(D, "_NET_WM_WINDOW_TYPE_NORMAL", False)))
        return 1;                       /* dialogs, utilities, anything not a plain window */
    XSizeHints h;
    long supplied;
    if (XGetWMNormalHints(D, c->win, &h, &supplied) && (h.flags & PMinSize) && (h.flags & PMaxSize) &&
        h.min_width == h.max_width && h.min_height == h.max_height)
        return 1;                       /* a fixed size */
    Atom t;
    int fmt;
    unsigned long n, after;
    Atom *st = NULL;
    int fs = 0;
    if (XGetWindowProperty(D, c->win, AT[NET_STATE], 0, 32, False, XA_ATOM, &t, &fmt, &n, &after,
                           (unsigned char **) &st) == Success && st) {
        for (unsigned long i = 0; i < n; i++)
            if (st[i] == AT[NET_FULLSCREEN])
                fs = 1;                 /* a game */
        XFree(st);
    }
    if (fs)
        return 1;
    static const char *OURS[] = { "slynxcontrol", "slynxnav", "slynxlock", "slynx-power", "slynxhandle",
                                  "slynxshot", "slynxnote", "slynx-keyring" };
    XClassHint ch = { 0 };
    int ours = 0;
    if (XGetClassHint(D, c->win, &ch)) {
        for (size_t i = 0; i < sizeof OURS / sizeof *OURS; i++)
            if (ch.res_name && !strcmp(ch.res_name, OURS[i]))
                ours = 1;
        XFree(ch.res_name);
        XFree(ch.res_class);
    }
    return ours;
}

/* ---- the zones' programs at login: started once per X session (_SLYNX_TILES_STARTED on the
 * root window, so a restart or a crash of slynx-wm doesn't start them twice). Each one waits for
 * its window a minute: the next window of that program goes into its zone, on its workspace,
 * wherever you are (you're not taken there). ---- */
#define MAX_PENDING (TILE_MAX_DESKS * TILE_MAX_ZONES)
static struct {
    int desk, zone;
    time_t until;
} PENDING[MAX_PENDING];
static int N_PENDING;

static void tiling_autostart(void)
{
    Atom mark = XInternAtom(D, "_SLYNX_TILES_STARTED", False), type;
    int fmt;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(D, ROOT, mark, 0, 1, False, XA_CARDINAL, &type, &fmt, &n, &after, &data) == Success &&
        data) {
        XFree(data);
        return;                         /* done already in this X session */
    }
    long one = 1;
    XChangeProperty(D, ROOT, mark, XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &one, 1);
    const char *home = getenv("HOME");
    for (int d = 0; d < N_DESKS && d < TILE_MAX_DESKS; d++)
        for (int z = 0; z < tiling_zones(d); z++) {
            SxProgram *p = TILES[d].prog[z];
            if (!p || N_PENDING == MAX_PENDING)
                continue;
            char dir[1024];
            const char *dz = TILES[d].dir[z];
            if (dz[0] == '~' && home)
                snprintf(dir, sizeof dir, "%s%s", home, dz + 1);
            else
                snprintf(dir, sizeof dir, "%s", dz);
            char **argv = sx_program_argv(p, NULL);
            if (!argv)
                continue;
            fprintf(stderr, "slynx-wm: workspace %d, zone %d: starting %s\n", d + 1, z + 1, p->id);
            char mark_v[16];                /* its window says where it belongs (pending_for) */
            snprintf(mark_v, sizeof mark_v, "%d:%d", d, z);
            setenv("SLYNX_ZONE", mark_v, 1);
            sx_spawn(argv, dir[0] ? dir : NULL);
            unsetenv("SLYNX_ZONE");
            sx_strv_free(argv);
            PENDING[N_PENDING].desk = d;
            PENDING[N_PENDING].zone = z;
            PENDING[N_PENDING].until = time(NULL) + 60;
            N_PENDING++;
        }
}

/* SLYNX_ZONE=d:z in the environment of the window's process (_NET_WM_PID): -1 none */
static int zone_mark(Window w, int *zone)
{
    Atom type;
    int fmt, d = -1;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(D, w, XInternAtom(D, "_NET_WM_PID", False), 0, 1, False, XA_CARDINAL, &type, &fmt, &n,
                           &after, &data) != Success || !data)
        return -1;
    long pid = n == 1 ? *(long *) data : 0;
    XFree(data);
    char path[64], env[16384];
    snprintf(path, sizeof path, "/proc/%ld/environ", pid);
    FILE *f = pid > 0 ? fopen(path, "r") : NULL;
    if (!f)
        return -1;
    size_t len = fread(env, 1, sizeof env - 1, f);
    fclose(f);
    env[len] = 0;
    for (size_t i = 0; i < len; i += strlen(env + i) + 1)
        if (!strncmp(env + i, "SLYNX_ZONE=", 11) && sscanf(env + i + 11, "%d:%d", &d, zone) == 2)
            return d;
    return -1;
}

static void pending_drop(int i)
{
    memmove(&PENDING[i], &PENDING[i + 1], sizeof PENDING[0] * (size_t) (N_PENDING - i - 1));
    N_PENDING--;
}

/* a new window one of them is waiting for: its workspace and zone (the entry used up), else -1.
 * By its process's mark first; a program that hands its window to one already running (a
 * browser) has none: then by its program, the first still waiting */
static int pending_for(Window w, const char *cls, const char *inst, int *zone)
{
    time_t now = time(NULL);
    int md, mz;
    if ((md = zone_mark(w, &mz)) >= 0)
        for (int i = 0; i < N_PENDING; i++)
            if (PENDING[i].desk == md && PENDING[i].zone == mz) {
                pending_drop(i);
                *zone = mz;
                return md;
            }
    for (int i = 0; i < N_PENDING; i++) {
        int d = PENDING[i].desk, z = PENDING[i].zone;
        if (PENDING[i].until < now || z >= tiling_zones(d) ||
            !sx_program_is_class(TILES[d].prog[z], cls, inst))
            continue;
        pending_drop(i);
        *zone = z;
        return d;
    }
    return -1;
}

static int zone_empty(int desk, int z, const Client *but)     /* z: a zone's number (monitor and zone) */
{
    for (Client *o = CLIENTS; o; o = o->next)
        if (o != but && o->zone == z && o->desk == desk && !o->minimized)
            return 0;
    return 1;
}

/* where c goes on template workspace d, on monitor m: its program's zone (empty first, else onto
 * its stack), else an empty zone without a program of its own, else a tab in the zone of the
 * window you work in (zone 1 if none). A zone kept for a program stays free for it. */
static int zone_pick(Client *c, int d, int m)
{
    XClassHint ch = { 0 };
    XGetClassHint(D, c->win, &ch);
    int z = -1, first = -1;
    for (int k = tiling_zone_for(d, ch.res_class, ch.res_name, 0); k >= 0;
         k = tiling_zone_for(d, ch.res_class, ch.res_name, k + 1)) {
        if (first < 0)
            first = k;
        if (zone_empty(d, ZONE_ID(m, k), c)) {
            z = ZONE_ID(m, k);
            break;
        }
    }
    if (ch.res_name)
        XFree(ch.res_name);
    if (ch.res_class)
        XFree(ch.res_class);
    if (z < 0 && first >= 0)
        z = ZONE_ID(m, first);
    for (int k = 0; z < 0 && k < tiling_zones(d); k++)
        if (!TILES[d].prog[k] && zone_empty(d, ZONE_ID(m, k), c))
            z = ZONE_ID(m, k);
    if (z < 0 && FOCUS && FOCUS != c && FOCUS->desk == d && FOCUS->zone >= 0 && ZONE_MON(FOCUS->zone) == m)
        z = FOCUS->zone;
    return z < 0 ? ZONE_ID(m, 0) : z;
}

/* a new window (fresh) or one found at a restart: its zone on a template workspace */
static void tile_new(Client *c, int fresh, Window parent, Atom type)
{
    if (!ZONE_ATOM)
        ZONE_ATOM = XInternAtom(D, "_SLYNX_ZONE", False);
    if (fresh && N_PENDING && !floats(c, parent, type)) {   /* one of the login's programs */
        XClassHint pc = { 0 };
        XGetClassHint(D, c->win, &pc);
        int z, d = pending_for(c->win, pc.res_class, pc.res_name, &z);
        if (pc.res_name)
            XFree(pc.res_name);
        if (pc.res_class)
            XFree(pc.res_class);
        if (d >= 0) {                   /* the login's programs: on the main monitor */
            c->desk = d;
            set_wm_desktop(c);
            zone_join(c, ZONE_ID(MON_MAIN, z));
            return;
        }
    }
    c->loose = floats(c, parent, type);
    if (!tiling_zones(c->desk) || c->loose)
        return;
    if (!fresh) {                       /* a restart: the zone it had */
        Atom t;
        int fmt;
        unsigned long n, after;
        long *v = NULL;
        if (XGetWindowProperty(D, c->win, ZONE_ATOM, 0, 1, False, XA_CARDINAL, &t, &fmt, &n, &after,
                               (unsigned char **) &v) == Success && v) {
            if (n == 1 && v[0] >= 0 && ZONE_OF(v[0]) < tiling_zones(c->desk) && v[0] / TILE_MAX_ZONES < N_MON)
                zone_join(c, (int) v[0]);
            XFree(v);
        }
        if (c->zone < 0)                /* none kept: as a new one */
            zone_join(c, zone_pick(c, c->desk, mon_of(c)));
        return;
    }
    zone_join(c, zone_pick(c, c->desk, mon_of(c)));
    return;
}

/* slynxsys saved the templates: zones anew. A workspace without one now: its windows stay where
 * they are, free. One with a template: every window into a zone (a zone gone: picked anew) */
static void tiling_saved(void)
{
    tiling_load(A);
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->zone >= 0 && !tiling_zones(c->desk))
            zone_leave(c, 0);
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->desk >= 0 && tiling_zones(c->desk) && !c->loose && !c->fullscreen &&
            (c->zone < 0 || ZONE_OF(c->zone) >= tiling_zones(c->desk) || c->zone / TILE_MAX_ZONES >= N_MON))
            zone_join(c, zone_pick(c, c->desk, mon_of(c)));
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->zone >= 0)
            zone_place(c);
}

/* the window menu's "To workspace → N → Zone M" (slynxnav: _SLYNX_ZONE to the window, l[0] the
 * workspace, l[1] the zone): there, shown, and we go along */
static void to_zone(Client *c, int d, int z)
{
    if (d < 0 || d >= N_DESKS || z < 0 || z >= tiling_zones(d) || c->fullscreen)
        return;
    if (c->zone >= 0 && c->desk != d)
        zone_leave(c, 0);
    c->desk = d;
    set_wm_desktop(c);
    restore(c);
    zone_join(c, ZONE_ID(mon_of(c), z));       /* on the monitor it's on */
    go_desk(d);
    show_desk();
    focus(c);
    raise_client(c);
}

/* ---- taking a window in, letting it go ---- */
static Atom PREVIEW_FX_ATOM;
static void read_fx_note(Client *c);
static void effects_now(void);

/* a line in the session log for each window taken in (or left alone): which one, what kind,
 * how big, so a strange one is explained at once (once: a frame round
 * xdg-desktop-portal-gtk's hidden window that nothing could close) */
static void manage_log(Window w, const XWindowAttributes *wa, const char *title, const char *what)
{
    char when[16];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
    XClassHint ch = { NULL, NULL };
    XGetClassHint(D, w, &ch);
    fprintf(stderr, "slynx-wm %s: %s 0x%lx \"%s\" (%s, %s, %dx%d)\n", when, what, (unsigned long) w,
            title ? title : "", ch.res_class ? ch.res_class : "?", wa->class == InputOnly ? "InputOnly" : "InputOutput",
            wa->width, wa->height);
    if (ch.res_name)
        XFree(ch.res_name);
    if (ch.res_class)
        XFree(ch.res_class);
}

static void manage(Window w)
{
    XWindowAttributes wa;
    if (find(w) || !XGetWindowAttributes(D, w, &wa) || wa.override_redirect)
        return;
    if (wa.class == InputOnly) {    /* nothing to see (GTK's hidden client leader): mapped as asked, never framed */
        XMapWindow(D, w);
        manage_log(w, &wa, NULL, "left alone (it has nothing to show)");
        return;
    }
    Atom type = window_type(w);
    if (type == AT[NET_TYPE_DOCK] || type == AT[NET_TYPE_DESKTOP] || type == AT[NET_TYPE_SPLASH] ||
        type == AT[NET_TYPE_NOTIFICATION] || type == AT[NET_TYPE_TOOLTIP] || type == AT[NET_TYPE_DROPDOWN] ||
        type == AT[NET_TYPE_POPUP]) {
        XMapWindow(D, w);       /* these keep no frame and aren't ours to move */
        if (type == AT[NET_TYPE_DOCK])
            add_dock(w);        /* a bar: the room it keeps, and on top */
        return;
    }
    Client *c = calloc(1, sizeof *c);
    static unsigned long BORN;
    if (!c)
        return;
    c->born = ++BORN;
    c->win = w;
    c->fx_note = -1;
    c->zone = -1;
    if (PREVIEW_FX_ATOM)
        read_fx_note(c);        /* after a restart: slynxsys may be trying effects out */
    c->decorated = wants_frame(w);
    c->b = c->decorated ? border_px() : 0;
    c->t = c->decorated ? title_px() : 0;
    read_title(c);
    manage_log(w, &wa, c->title, "took in");
    read_icon(c);
    read_hints(c);
    read_owner(c);
    int sticky = 0;
    {                                   /* a question the program waits on: known before it's raised;
                                         * no button on a bar: before we write the states ourselves */
        Atom ty;
        int fm;
        unsigned long nn, af;
        Atom *sv = NULL;
        if (XGetWindowProperty(D, w, AT[NET_STATE], 0, 32, False, XA_ATOM, &ty, &fm, &nn, &af,
                               (unsigned char **) &sv) == Success && sv) {
            for (unsigned long i = 0; i < nn; i++) {
                c->modal |= sv[i] == AT[NET_MODAL];
                c->skip_bar |= sv[i] == AT[NET_SKIP_TASKBAR];
                c->skip_pager |= sv[i] == AT[NET_SKIP_PAGER];
                c->below |= sv[i] == AT[NET_BELOW];
                sticky |= sv[i] == AT[NET_STICKY];
            }
            XFree(sv);
        }
    }

    /* where: where it asked, or in the middle (over its parent, for a dialog) */
    int sw, sh;
    screen_size(&sw, &sh);
    c->w = wa.width + 2 * c->b;
    c->h = wa.height + 2 * c->b + c->t;
    Window parent = None;
    XGetTransientForHint(D, w, &parent);
    Client *pc = parent ? find(parent) : NULL;
    XSizeHints sh_hints;
    long supplied;
    int asked = XGetWMNormalHints(D, w, &sh_hints, &supplied) && (sh_hints.flags & (USPosition | PPosition));
    if (wa.map_state == IsViewable) {
        /* already on the screen (we just started, or restarted): the frame goes around it, so the
         * window itself stays exactly where it is */
        c->x = wa.x - c->b;
        c->y = wa.y - c->b - c->t;
    } else if (pc) {
        c->x = pc->x + (pc->w - c->w) / 2;
        c->y = pc->y + (pc->h - c->h) / 2;
    } else if (asked && (wa.x || wa.y)) {
        c->x = wa.x;
        c->y = wa.y;
    } else {                        /* in the middle of what the docks leave, on the pointer's monitor */
        int ax, ay, aw, ah;
        mon_area(mon_pointer(), &ax, &ay, &aw, &ah);
        c->x = ax + (aw - c->w) / 2;
        c->y = ay + (ah - c->h) / 2;
        (void) sw, (void) sh;
    }
    if (c->x < 0)
        c->x = 0;
    if (c->y < 0)
        c->y = 0;

    XSetWindowAttributes at = {
        .background_pixel = A->theme.border.pixel,
        .event_mask = SubstructureRedirectMask | SubstructureNotifyMask | ExposureMask | ButtonPressMask |
                      ButtonReleaseMask | PointerMotionMask | LeaveWindowMask,
        .cursor = CUR_NORMAL,
    };
    /* a see-through program (32 bits with alpha) gets a 32-bit frame: in a 24-bit one its alpha
     * would be lost. The frame itself stays solid (alpha all on). */
    c->argb = wa.depth == 32 && sx_argb_visual(A) && comp_active();
    if (c->argb) {
        at.background_pixel = sx_argb_pixel(&A->theme.border);
        at.border_pixel = 0;
        at.colormap = A->argb_cmap;
        c->canvas.argb = 1;
        c->frame = XCreateWindow(D, ROOT, c->x, c->y, c->w, c->h, 0, 32, InputOutput, A->argb_visual,
                                 CWBackPixel | CWBorderPixel | CWColormap | CWEventMask | CWCursor, &at);
    } else {
        c->frame = XCreateWindow(D, ROOT, c->x, c->y, c->w, c->h, 0, A->depth, InputOutput, A->visual,
                                 CWBackPixel | CWEventMask | CWCursor, &at);
    }
    /* Enter too: a window that comes to a still mouse (a workspace, back from minimised, a hidden one
     * showing itself) gets its arrow then, not the one it had last time (SCerovec's stray
     * bottom-right arrow, there from the start) */
    XSetWindowAttributes ga = { .event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask | EnterWindowMask,
                                .cursor = CUR_SIZE[8] };
    c->grip = XCreateWindow(D, ROOT, 0, 0, 1, 1, 0, 0, InputOnly, CopyFromParent, CWEventMask | CWCursor, &ga);

    XAddToSaveSet(D, w);                /* if we crash, X puts the window back on the root */
    XSetWindowBorderWidth(D, w, 0);
    if (wa.map_state == IsViewable)
        c->ignore_unmap++;              /* reparenting a shown window unmaps it once */
    XReparentWindow(D, w, c->frame, c->b, c->b + c->t);
    XSelectInput(D, w, PropertyChangeMask);
    /* clicks on the window come to us first (to focus and raise), then go on to the program */
    XGrabButton(D, AnyButton, AnyModifier, w, False, ButtonPressMask, GrabModeSync, GrabModeAsync, None, None);

    c->desk = CUR_DESK;                 /* a new window: on the workspace shown; after a restart: its own */
    {
        Atom ty;
        int fm;
        unsigned long nn, af;
        long *dv = NULL;
        if (XGetWindowProperty(D, w, AT[NET_WM_DESKTOP], 0, 1, False, XA_CARDINAL, &ty, &fm, &nn, &af,
                               (unsigned char **) &dv) == Success && dv) {
            if (nn == 1)
                c->desk = (unsigned long) dv[0] == 0xFFFFFFFFUL ? -1 : dv[0] < N_DESKS ? (int) dv[0] : N_DESKS - 1;
            XFree(dv);
        }
    }
    if (sticky)
        c->desk = -1;
    set_wm_desktop(c);
    c->next = CLIENTS;
    CLIENTS = c;
    tile_new(c, wa.map_state != IsViewable, parent, type);   /* a template workspace: its zone */
    apply_geometry(c);
    XMapWindow(D, w);
    XMapWindow(D, c->frame);
    set_wm_state(w, NormalState);
    focus(c);                           /* first: raise_client puts the bars over it, by the focus */
    raise_client(c);

    /* a window that starts out fullscreen or maximised (games, video players) */
    Atom t2;
    int fmt;
    unsigned long n, after;
    Atom *st = NULL;
    if (XGetWindowProperty(D, w, AT[NET_STATE], 0, 32, False, XA_ATOM, &t2, &fmt, &n, &after,
                           (unsigned char **) &st) == Success && st) {
        int max = 0, full = 0;
        for (unsigned long i = 0; i < n; i++) {
            if (st[i] == AT[NET_FULLSCREEN])
                full = 1;
            if (st[i] == AT[NET_MAX_V])
                max |= MAX_V;
            if (st[i] == AT[NET_MAX_H])
                max |= MAX_H;
            if (st[i] == AT[NET_ABOVE])
                set_above(c, 1);
        }
        XFree(st);
        set_max(c, max);                /* first: back from fullscreen it is maximised again */
        if (full)
            set_fullscreen(c, 1);
    }
    if (c->desk >= 0 && c->desk != CUR_DESK) {
        /* on another workspace (a login program for its zone): hidden there, the focus stays here */
        show_desk();
        Client *n = NULL;
        for (Client *o = CLIENTS; o && !n; o = o->next)
            if (on_this_desk(o) && !o->minimized && !o->behind)
                n = o;
        FOCUS = NULL;
        focus(n);
    }
}

static void end_drag(int cancel, Time t, const char *why);

static void sw_forget(Client *c);

static void unmanage(Client *c, int destroyed)
{
    sw_forget(c);
    if (!destroyed) {
        XGrabServer(D);
        XUngrabButton(D, AnyButton, AnyModifier, c->win);
        XReparentWindow(D, c->win, ROOT, c->x + c->b, c->y + c->b + c->t);
        XRemoveFromSaveSet(D, c->win);
        set_wm_state(c->win, WithdrawnState);
        XUngrabServer(D);
    }
    sx_canvas_free(&c->canvas);
    sx_image_free(c->icon);
    XDestroyWindow(D, c->frame);
    XDestroyWindow(D, c->grip);
    Client **pp = &CLIENTS;
    while (*pp && *pp != c)
        pp = &(*pp)->next;
    if (*pp)
        *pp = c->next;
    if (DRAG.c == c && DRAG.mode)
        end_drag(0, CurrentTime, "its window went away");
    Client *front = c->zone >= 0 ? zone_refill(c->desk, c->zone) : NULL;   /* its stack's next */
    if (FOCUS == c) {
        FOCUS = NULL;
        if (front && !c->behind && on_this_desk(front))
            focus(front);
        else
            focus_here();               /* else the one used before it, of those shown */
        if (FOCUS)
            raise_client(FOCUS);
        else
            focus(NULL);
    }
    int had_note = c->fx_note >= 0;
    free(c);
    update_client_list();
    if (had_note)
        effects_now();          /* slynxsys closed while trying effects out: the theme's again */
}

/* ---- the root menu: a right-click on the empty desktop ---- */
static char MENU[4096] = "slynxnav";
static char CONTROL[4096] = "slynxcontrol";   /* the same way: next to us, else from PATH */

/* slynxnav from the same folder as this program (the build folder while developing), else from PATH */
static void find_menu(void)
{
    char self[3900];
    ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
    if (n <= 0)
        return;
    self[n] = 0;
    char *slash = strrchr(self, '/');
    if (!slash)
        return;
    *slash = 0;
    char path[4000];
    snprintf(path, sizeof path, "%s/slynxnav", self);
    if (access(path, X_OK) == 0)
        sx_sh_quote(path, MENU, sizeof MENU);
    snprintf(path, sizeof path, "%s/slynxcontrol", self);
    snprintf(CONTROL, sizeof CONTROL, "%s", access(path, X_OK) == 0 ? path : "slynxcontrol");
}


/* ---- dragging ---- */
static int edges_at(Client *c, int rx, int ry)
{
    int e = 0, g = grip_px() + sx_pt(A, 7.5);    /* corners are generous */
    if (rx < c->x + g)
        e |= E_LEFT;
    else if (rx >= c->x + c->w - g)
        e |= E_RIGHT;
    if (ry < c->y + g)
        e |= E_TOP;
    else if (ry >= c->y + c->h - g)
        e |= E_BOTTOM;
    return e ? e : E_RIGHT | E_BOTTOM;
}

static Cursor cursor_for(int e)
{
    int i = (e & E_LEFT ? 0 : e & E_RIGHT ? 2 : 1) + 3 * (e & E_TOP ? 0 : e & E_BOTTOM ? 2 : 1);
    return CUR_SIZE[i];
}

static void start_drag(Client *c, int mode, int edges, int rx, int ry, Time t)
{
    if (c->fullscreen || (c->maximized && mode == DRAG_RESIZE))
        return;
    if (c->zone >= 0 && mode == DRAG_RESIZE)
        return;                         /* in a zone its size is the zone's (slynxsys: the lines) */
    /* the mouse is ours until it's let go; if another program holds it (a menu just closing),
     * there is no drag: we'd never hear the release */
    if (XGrabPointer(D, ROOT, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, None,
                     mode == DRAG_MOVE ? CUR_MOVE : cursor_for(edges), t) != GrabSuccess)
        return;
    DRAG = (typeof(DRAG)) { .mode = mode, .edges = edges, .c = c, .px = rx, .py = ry,
                            .x = c->x, .y = c->y, .w = c->w, .h = c->h,
                            .max = c->maximized, .ox = c->sx, .oy = c->sy, .ow = c->sw, .oh = c->sh,
                            .edge = mode == DRAG_MOVE && N_DESKS > 1 && sx_setting_bool("wm", "desk-edge", 0),
                            .shown = CUR_DESK, .desk = c->desk, .zone = c->zone, .zseq = c->zseq };
    c->tiled = 0;                       /* moved by hand: Super+↓ no longer takes it back */
    /* when and where it began, for a drag that won't end (26 Nov: a resize held mouse and keyboard
     * after Chromium was minimised, and the log only said that it ended) */
    char when[16];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
    fprintf(stderr, "slynx-wm %s: a %s began on \"%s\" (%s%s%s%s at %d,%d)\n", when,
            mode == DRAG_MOVE ? "move" : "resize", c->title, mode == DRAG_MOVE ? "title bar" : "edge",
            edges & E_LEFT ? " left" : edges & E_RIGHT ? " right" : "", edges & E_TOP ? " top" : edges & E_BOTTOM ? " bottom" : "",
            "", rx, ry);
    /* the keyboard too, for Escape: a drag can always be ended from the keyboard */
    XGrabKeyboard(D, ROOT, False, GrabModeAsync, GrabModeAsync, t);
}

static void apply_geometry(Client *c);

/* ---- a dragged window held at the left or right edge of the screen: the next workspace ---- */
#define EDGE_HOLD 500                   /* ms */

static long mono_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return t.tv_sec * 1000L + t.tv_nsec / 1000000;
}

/* how near an edge counts as at it, for snapping too: a finger stops a little short of it */
static int edge_px(void)
{
    return sx_pt_fixed(A, TOUCH ? 9 : 1.5);
}

/* -1 at a left edge with no monitor beyond, 1 at a right one, else 0 */
static int edge_side(int rx, int ry)
{
    int m = mon_at(rx, ry);
    const XRectangle *r = &MON[m];
    if (rx <= r->x + edge_px() && mon_edge_free(m, M_LEFT))
        return -1;
    return rx >= r->x + r->width - 1 - edge_px() && mon_edge_free(m, M_RIGHT);
}

/* the pointer moved: does the time at the edge begin, go on or end? It has to come from inside the
 * screen: a title bar gripped at the edge, or a finger still there after a change, begins nothing */
static void edge_motion(int rx, int ry)
{
    if (!DRAG.edge || DRAG.keys || (DRAG.carried && rx == DRAG.wx && ry == DRAG.wy))
        return;                         /* (the last: our own move of the pointer) */
    if (!edge_side(rx, ry))
        DRAG.off = 1, DRAG.since = 0;
    else if (!DRAG.off || (!DRAG.carried && abs(rx - DRAG.px) < sx_pt(A, 6) && abs(ry - DRAG.py) < sx_pt(A, 6)))
        DRAG.since = 0;
    else if (!DRAG.since)
        DRAG.since = mono_ms();
}

/* would c get a zone on the workspace shown? Not one that floats, nor one on every workspace */
static int takes_zone(const Client *c)
{
    return c->desk >= 0 && tiling_zones(c->desk) && !c->loose && !c->below && !c->fullscreen;
}

/* c and the workspace shown changed together: c stays mapped all the time */
static void show_with(Client *c, int shown, int desk)
{
    if (c->desk != desk) {
        zone_leave(c, 0);               /* its zone was the old workspace's */
        c->desk = desk;
        set_wm_desktop(c);
    }
    CUR_DESK = shown;
    show_desk();
    publish_desks();
}

static void drag_to(int rx, int ry);

/* the workspace on that side, after the last the first; the pointer goes to the other side of the
 * screen, a little inside, and the window with it. All monitors change together */
static void edge_go(int dir, int ry)
{
    Client *c = DRAG.c;
    int d = (CUR_DESK + dir + N_DESKS) % N_DESKS, sw, sh, in = edge_px() + sx_pt(A, 24);
    zone_hint_hide();
    show_with(c, d, c->desk < 0 ? c->desk : d);
    focus(c);
    raise_client(c);
    screen_size(&sw, &sh);
    const XRectangle *r = &MON[mon_at(dir > 0 ? 0 : sw - 1, ry)];     /* unequal ones: a spot you can see */
    DRAG.wx = dir > 0 ? r->x + in : r->x + r->width - 1 - in;
    DRAG.wy = ry < r->y ? r->y : ry >= r->y + r->height ? r->y + r->height - 1 : ry;
    DRAG.carried = 1;
    DRAG.off = 0;
    DRAG.since = 0;
    XWarpPointer(D, None, ROOT, 0, 0, 0, 0, DRAG.wx, DRAG.wy);
    drag_to(DRAG.wx, DRAG.wy);
}

/* ms until the workspace changes, -1: the pointer isn't held at an edge */
static long edge_ms_left(void)
{
    if (!DRAG.mode || !DRAG.since)
        return -1;
    long left = DRAG.since + EDGE_HOLD - mono_ms();
    return left > 0 ? left : 0;
}

static void edge_due(void)
{
    Window r, ch;
    int rx, ry, wx, wy, dir;
    unsigned mask = 0;
    DRAG.since = 0;
    if (XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask) &&
        (mask & (Button1Mask | Button2Mask | Button3Mask)) && (dir = edge_side(rx, ry)))
        edge_go(dir, ry);
}

/* cancelled: c where it was, a maximised one maximised again (with its own size under that) */
static void drag_back(Client *c)
{
    if (DRAG.max && !c->maximized) {
        c->x = DRAG.ox, c->y = DRAG.oy, c->w = DRAG.ow, c->h = DRAG.oh;
        set_max(c, DRAG.max);
        return;
    }
    c->x = DRAG.x, c->y = DRAG.y, c->w = DRAG.w, c->h = DRAG.h;
    apply_geometry(c);
}

/* the end of a drag that changed the workspace: let go, it stays on this one (in a zone, if there
 * are any); cancelled, the workspace, the window and its zone are as they were */
static void carried_end(Client *c, int cancel)
{
    zone_hint_hide();
    int z = -1;
    if (cancel) {
        show_with(c, DRAG.shown < N_DESKS ? DRAG.shown : N_DESKS - 1, DRAG.desk < N_DESKS ? DRAG.desk : N_DESKS - 1);
        if (DRAG.zone >= 0 && takes_zone(c) && ZONE_OF(DRAG.zone) < tiling_zones(c->desk) && ZONE_MON(DRAG.zone) < N_MON)
            z = DRAG.zone;
    } else if (takes_zone(c)) {
        Window r, ch;
        int rx, ry, wx, wy;
        unsigned mask;
        if (XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask))
            z = zone_at(c->desk, rx, ry);
        if (z < 0)
            z = zone_pick(c, c->desk, mon_of(c));
    }
    if (z >= 0) {
        if (DRAG.zone >= 0 && c->zw > 0)        /* from a zone: its own size is still the one before that */
            c->x = c->zx, c->y = c->zy, c->w = c->zw, c->h = c->zh;
        zone_join(c, z);
        if (cancel) {
            c->zseq = DRAG.zseq;        /* its tab where it was */
            stack_redraw(c);
            if (DRAG.max)
                set_max(c, DRAG.max);
        }
    } else if (cancel) {
        drag_back(c);
    }
    focus(c);
    raise_client(c);
}

/* the drag is over: let go of the mouse and the keyboard; cancelled (Escape): back where it was */
static void end_drag(int cancel, Time t, const char *why)
{
    if (!DRAG.mode)
        return;
    if (why)
    {
        char when[16];
        time_t now = time(NULL);
        strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
        fprintf(stderr, "slynx-wm %s: a %s ended: %s\n", when, DRAG.mode == DRAG_MOVE ? "move" : "resize", why);
    }
    /* its window went away (unmanage: off the list, its picture freed): nothing to put anywhere,
     * only the mouse and the keyboard to let go of */
    Client *there = CLIENTS;
    while (there && there != DRAG.c)
        there = there->next;
    if (!there) {
        DRAG.c = NULL;
        zone_hint_hide();
    }
    if (DRAG.c && DRAG.carried) {
        carried_end(DRAG.c, cancel);
    } else if (DRAG.c && DRAG.c->zone >= 0 && DRAG.mode == DRAG_MOVE) {
        /* a template workspace: dropped into the zone under the pointer (back into its own when
         * cancelled, not really moved, or let go outside every zone) */
        Client *c = DRAG.c;
        zone_hint_hide();
        int z = -1;
        if (!cancel && DRAG.moved) {
            Window r, ch;
            int rx, ry, wx, wy;
            unsigned mask;
            if (XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask))
                z = zone_at(c->desk, rx, ry);
        }
        if (z >= 0 && z != c->zone) {
            zone_join(c, z);
            focus(c);
            raise_client(c);
        } else {
            zone_place(c);
            if (cancel && DRAG.max)
                set_max(c, DRAG.max);
        }
    } else if (cancel && DRAG.c) {
        drag_back(DRAG.c);
    }
    DRAG.mode = DRAG_NONE;
    XUngrabPointer(D, t);
    XUngrabKeyboard(D, t);
}

static void drag_to(int rx, int ry)
{
    Client *c = DRAG.c;
    int dx = rx - DRAG.px, dy = ry - DRAG.py;
    if (c->zone >= 0 && DRAG.mode == DRAG_MOVE) {   /* in a zone: it follows, the target lights up */
        if (!DRAG.moved && abs(dx) < sx_pt(A, 6) && abs(dy) < sx_pt(A, 6))
            return;
        if (!DRAG.moved && c->maximized) {   /* back to its zone's size first, under the pointer */
            double f = (double) (DRAG.px - c->x) / c->w;
            set_maximized(c, 0);
            DRAG.x = DRAG.px - (int) (f * c->w);
            DRAG.y = DRAG.py - c->t / 2 - c->b;
        }
        DRAG.moved = 1;
        c->x = DRAG.x + dx;
        c->y = DRAG.y + dy;
        XMoveWindow(D, c->frame, c->x, c->y);
        place_grip(c);
        zone_hint(c, rx, ry);
        return;
    }
    if (DRAG.mode == DRAG_MOVE && c->maximized) {
        /* pulling a maximised window away: once the pointer has really moved, it comes back to
         * its own size, under the pointer at the same spot of the title */
        if (abs(dx) < sx_pt(A, 6) && abs(dy) < sx_pt(A, 6))
            return;
        double f = (double) (DRAG.px - c->x) / c->w;
        set_maximized(c, 0);
        DRAG.x = DRAG.px - (int) (f * c->w);
        DRAG.y = DRAG.py - c->t / 2 - c->b;
    }
    if (DRAG.mode == DRAG_MOVE) {
        c->x = DRAG.x + dx;
        c->y = DRAG.y + dy;
        keep_reachable(c);              /* it stops at the top: the title bar stays on the screen */
        XMoveWindow(D, c->frame, c->x, c->y);
        place_grip(c);
        send_configure(c);
        if (DRAG.carried && takes_zone(c))
            zone_hint(c, rx, ry);       /* it goes in there when let go */
        return;
    }
    int x = DRAG.x, y = DRAG.y, w = DRAG.w, h = DRAG.h;
    int minw = c->min_w + 2 * c->b, minh = c->min_h + 2 * c->b + c->t;
    if (DRAG.edges & E_RIGHT)
        w = DRAG.w + dx;
    if (DRAG.edges & E_BOTTOM)
        h = DRAG.h + dy;
    if (DRAG.edges & E_LEFT) {
        w = DRAG.w - dx;
        if (w < minw)
            w = minw;
        x = DRAG.x + DRAG.w - w;
    }
    if (DRAG.edges & E_TOP) {
        h = DRAG.h - dy;
        if (h < minh)
            h = minh;
        y = DRAG.y + DRAG.h - h;
        int ax, ay, aw, ah;             /* the top edge stops at the top: it grows no further */
        mon_area(mon_of(c), &ax, &ay, &aw, &ah);
        if (y < ay && !c->fullscreen) {
            h -= ay - y;
            y = ay;
        }
    }
    c->x = x, c->y = y;
    c->w = w < minw ? minw : w;
    c->h = h < minh ? minh : h;
    apply_geometry(c);
}

/* ---- events ---- */
static int sw_click(XButtonEvent *e);

static void start_menu_with(const char *args);

static void on_button_press(XButtonEvent *e)
{
    if (sw_click(e))                    /* a click on Alt+Tab's strip: that window */
        return;
    if (DRAG.mode) {                    /* a click while dragging: ends a keyboard one (Alt+F7 / F8) */
        if (DRAG.keys)
            end_drag(0, e->time, "a click");
        return;
    }
    Client *c = find(e->window);
    if (!c) {
        if (e->window == ROOT && e->button == Button3) {
            sx_spawn_sh(MENU, NULL);
            XUngrabPointer(D, e->time);         /* the menu takes the mouse; let go of it */
        } else if (e->window == ROOT && (e->button == Button4 || e->button == Button5)) {
            /* the wheel on the bare desktop: the workspace before or after, the last one before the first
             * (slynxsys → Workspaces, off by default; read from the file, so it stays as saved) */
            if (sx_setting_bool("wm", "desk-scroll", 0))
                go_desk((CUR_DESK + (e->button == Button4 ? -1 : 1) + N_DESKS) % N_DESKS);
        }
        else
            XAllowEvents(D, ReplayPointer, e->time);    /* never leave the pointer frozen */
        return;
    }
    if (e->window == c->win) {
        /* a click into a program's window: focus and raise it, and with Alt: move / resize,
         * unless that is switched off (slynxsys → Keys): then programs such as Blender get every
         * Alt+click; read from the file only when Alt is held, so it changes at once */
        int alt = (e->state & Mod1Mask) && sx_setting_bool("wm", "alt-drag", 1);
        if (c != FOCUS) {
            /* a first click that gets lost shows up here: did it reach us, and was it passed on? */
            fprintf(stderr, "slynx-wm: first click into \"%s\" (button %u): focused, passed on to it\n",
                    c->title, e->button);
            focus(c);
        }
        raise_client(c);
        if (alt && (e->button == Button1 || e->button == Button3)) {
            XAllowEvents(D, AsyncPointer, e->time);
            start_drag(c, e->button == Button1 ? DRAG_MOVE : DRAG_RESIZE, edges_at(c, e->x_root, e->y_root),
                       e->x_root, e->y_root, e->time);
        } else {
            XAllowEvents(D, ReplayPointer, e->time);    /* the program gets its click */
        }
        return;
    }
    if (e->window == c->grip && e->button != Button1) {
        /* the edge just outside a window is the desktop for any other button: the right click
         * there opens the menu, as anywhere on the desktop */
        if (e->button == Button3)
            sx_spawn_sh(MENU, NULL);
        return;
    }
    /* the strip is only reachable outside the frame; a click inside the window's own area means
     * the frame isn't there (hidden): the strip goes, nothing is focused or resized */
    if (e->window == c->grip && e->x_root >= c->x && e->x_root < c->x + c->w && e->y_root >= c->y &&
        e->y_root < c->y + c->h) {
        XUnmapWindow(D, c->grip);
        return;
    }
    focus(c);
    raise_client(c);
    if (e->window == c->grip) {
        start_drag(c, DRAG_RESIZE, edges_at(c, e->x_root, e->y_root), e->x_root, e->y_root, e->time);
        return;
    }
    /* the title button under the mouse: any of them with the left button, □ with the middle one
     * too (only tall) and the right one (only wide); done when it's let go over the same one */
    if (c->t)
        for (int which = 1; which <= N_BUTTONS; which++) {
            int bx, by, bw, bh;
            button_box(c, which, &bx, &by, &bw, &bh);
            if (e->x < bx || e->x >= bx + bw || e->y < by || e->y >= by + bh)
                continue;
            if (e->button == Button1 || (which == 2 && (e->button == Button2 || e->button == Button3))) {
                c->down = which;
                c->down_btn = e->button;
                draw_frame(c);
                return;
            }
            break;
        }
    /* the frame: a right click is the window's menu, at the mouse (slynxnav, as Alt+Space) */
    if (e->button == Button3) {
        char args[96];
        snprintf(args, sizeof args, "--window %lu %d %d", (unsigned long) c->win, e->x_root, e->y_root);
        start_menu_with(args);
        XUngrabPointer(D, e->time);     /* the menu takes the mouse; let go of it */
        return;
    }
    /* the title bar to drag */
    if (e->button != Button1)
        return;
    Client *st[MAX_STACK];
    int ns = stack_of(c, st);
    if (ns > 1) {                       /* a stack: another one's tab shows that one */
        int bx, by, bw, bh;
        button_box(c, N_BUTTONS, &bx, &by, &bw, &bh);
        int tw = (bx - c->b) / ns, i = tw > 0 ? (e->x - c->b) / tw : -1;
        if (i >= 0 && i < ns && st[i] != c) {   /* shown; held and pulled: dragged to another zone */
            zone_front(st[i]);
            focus(st[i]);
            raise_client(st[i]);
            start_drag(st[i], DRAG_MOVE, 0, e->x_root, e->y_root, e->time);
            return;
        }
    }
    if (c == LAST_TITLE_CLIENT && e->time - LAST_TITLE_CLICK < 400) {    /* double-click */
        LAST_TITLE_CLIENT = NULL;
        toggle_maximized(c);
        return;
    }
    LAST_TITLE_CLICK = e->time;
    LAST_TITLE_CLIENT = c;
    start_drag(c, DRAG_MOVE, 0, e->x_root, e->y_root, e->time);
}

/* let go at an edge of the pointer's monitor where no other monitor lies beyond (the seam
 * between two is crossed, not snapped at): the top maximises there, a side is its half */
static void snap(Client *c, int rx, int ry)
{
    int edge = edge_px();
    if (c->fullscreen || c->maximized || c->zone >= 0)
        return;
    if (DRAG.carried && (!DRAG.off || takes_zone(c)))
        return;                         /* let go as the workspace changed; or it goes into a zone */
    int m = mon_at(rx, ry);
    const XRectangle *r = &MON[m];
    if (ry <= r->y + edge && mon_edge_free(m, M_TOP)) {
        if (mon_of(c) != m)             /* its middle onto this monitor first: maximised here */
            c->x = rx - c->w / 2, c->y = r->y;
        set_maximized(c, 1);
        return;
    }
    int left = rx <= r->x + edge && mon_edge_free(m, M_LEFT);
    int right = rx >= r->x + r->width - 1 - edge && mon_edge_free(m, M_RIGHT);
    if (!left && !right)
        return;
    int x, y, w, h;
    mon_area(m, &x, &y, &w, &h);
    c->x = left ? x : x + w - w / 2;
    c->y = y;
    c->w = w / 2;
    c->h = h;
    apply_geometry(c);
    update_round(c);
}

static void on_button_release(XButtonEvent *e)
{
    if (DRAG.mode && DRAG.keys)
        return;
    if (DRAG.mode) {
        if (DRAG.mode == DRAG_MOVE && SNAP && DRAG.c)
            snap(DRAG.c, e->x_root, e->y_root);
        end_drag(0, e->time, "the button was let go");     /* logged too: a drag that never ends shows */
        return;
    }
    Client *c = find(e->window);
    if (!c || !c->down || e->button != c->down_btn)
        return;                         /* another button let go: the one that pressed it decides */
    int which = c->down;
    c->down = 0;
    if (c->hot == which) {
        if (which == 1)
            close_client(c);
        else if (which == 4)
            set_above(c, !c->above);        /* the pin */
        else if (which == 2 && e->button == Button2)
            toggle_max_dir(c, MAX_V);       /* only tall */
        else if (which == 2 && e->button == Button3)
            toggle_max_dir(c, MAX_H);       /* only wide */
        else if (which == 2)
            toggle_maximized(c);
        else {
            minimize(c);
            return;
        }
    }
    draw_frame(c);
}

static void on_motion(XMotionEvent *e)
{
    if (DRAG.mode && !DRAG.keys) {
        /* is a button really still held? Asked of X itself, not taken from the event (a mouse
         * with extra buttons, a release that went elsewhere): none held, the drag is over */
        Window r, ch;
        int rx, ry, wx, wy;
        unsigned mask = 0;
        XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask);
        if (!(mask & (Button1Mask | Button2Mask | Button3Mask)) ||
            !(e->state & (Button1Mask | Button2Mask | Button3Mask))) {
            char why[96];
            snprintf(why, sizeof why, "no button held (event state %#x, pointer %#x)", e->state, mask);
            if (DRAG.mode == DRAG_MOVE && SNAP && DRAG.c)    /* let go: the release came first */
                snap(DRAG.c, rx, ry);
            end_drag(0, e->time, why);
            return;
        }
    }
    /* only the newest position matters */
    XEvent next;
    while (XCheckTypedEvent(D, MotionNotify, &next))
        e = &next.xmotion;
    if (DRAG.mode) {
        edge_motion(e->x_root, e->y_root);
        drag_to(e->x_root, e->y_root);
        return;
    }
    Client *c = find(e->window);
    if (!c)
        return;
    if (e->window == c->grip) {
        XDefineCursor(D, c->grip, cursor_for(edges_at(c, e->x_root, e->y_root)));
        return;
    }
    if (e->window != c->frame)
        return;
    int hot = 0;
    for (int which = 1; which <= N_BUTTONS; which++) {
        int bx, by, bw, bh;
        button_box(c, which, &bx, &by, &bw, &bh);
        if (e->x >= bx && e->x < bx + bw && e->y >= by && e->y < by + bh)
            hot = which;
    }
    if (hot != c->hot) {
        c->hot = hot;
        draw_frame(c);
    }
}

static void on_configure_request(XConfigureRequestEvent *e)
{
    Client *c = find(e->window);
    if (!c || c->win != e->window) {
        /* not ours (yet): just do what it asks; but a bar doesn't put itself over a fullscreen
         * window in front (an autohidden one, the mouse at the edge in a game) */
        unsigned long mask = e->value_mask;
        if ((mask & CWStackMode) && FOCUS && FOCUS->fullscreen && !FOCUS->minimized &&
            window_type(e->window) == AT[NET_TYPE_DOCK])
            mask &= ~(unsigned long) (CWStackMode | CWSibling);
        XWindowChanges wc = { e->x, e->y, e->width, e->height, e->border_width, e->above, e->detail };
        XConfigureWindow(D, e->window, (unsigned) mask, &wc);
        return;
    }
    if (c->fullscreen || c->maximized || c->zone >= 0) {
        send_configure(c);      /* it stays as it is (its zone too), but it hears where it is */
        return;
    }
    if (e->value_mask & CWWidth)
        c->w = e->width + 2 * c->b;
    if (e->value_mask & CWHeight)
        c->h = e->height + 2 * c->b + c->t;
    if (e->value_mask & CWX)
        c->x = e->x - c->b;
    if (e->value_mask & CWY)
        c->y = e->y - c->b - c->t;
    apply_geometry(c);
}

static void start_control(void);
static void key_drag(Client *c, int mode);

static void on_client_message(XClientMessageEvent *e)
{
    if (e->window == ROOT) {            /* a pager, slynxcontrol: another workspace, or how many */
        if (e->message_type == XInternAtom(D, "_SLYNX_CONTROL", False))   /* slynxhandle's tap: as Super */
            start_control();
        else if (e->message_type == AT[NET_CUR_DESKTOP])
            go_desk((int) e->data.l[0]);
        else if (e->message_type == AT[NET_N_DESKTOPS])
            set_n_desks((int) e->data.l[0]);
        return;
    }
    Client *c = find(e->window);
    if (!c)
        return;
    if (e->message_type == XInternAtom(D, "_SLYNX_ZONE", False)) {   /* slynxnav: To workspace → Zone */
        to_zone(c, (int) e->data.l[0], (int) e->data.l[1]);
        return;
    }
    if (e->message_type == AT[NET_WM_DESKTOP]) {
        move_to_desk(c, (unsigned long) e->data.l[0] == 0xFFFFFFFFUL ? -1 : (int) e->data.l[0]);
        if (c->desk < 0)
            show_desk();
        return;
    }
    if (e->message_type == AT[NET_STATE]) {
        /* data.l[0]: 0 remove, 1 add, 2 toggle; l[1], l[2]: which states */
        int act = (int) e->data.l[0], dirs = 0;
        for (int i = 1; i <= 2; i++) {
            Atom s = (Atom) e->data.l[i];
            if (s == AT[NET_FULLSCREEN])
                set_fullscreen(c, act == 2 ? !c->fullscreen : act);
            else if (s == AT[NET_MAX_V])
                dirs |= MAX_V;
            else if (s == AT[NET_MAX_H])
                dirs |= MAX_H;
            else if (s == AT[NET_ABOVE])     /* a program pins itself (a video's picture-in-picture), or a menu */
                set_above(c, act == 2 ? !c->above : act);
            else if (s == AT[NET_MODAL]) {   /* a question now, or not any more */
                c->modal = act == 2 ? !c->modal : !!act;
                set_net_state(c);
                raise_client(c);
            } else if (s == AT[NET_SKIP_TASKBAR] || s == AT[NET_SKIP_PAGER]) {
                int *skip = s == AT[NET_SKIP_PAGER] ? &c->skip_pager : &c->skip_bar;
                *skip = act == 2 ? !*skip : !!act;
                set_net_state(c);
            } else if (s == AT[NET_BELOW])
                set_below(c, act == 2 ? !c->below : act);
            else if (s == AT[NET_STICKY]) {
                int on = act == 2 ? c->desk >= 0 : !!act;
                if (on != (c->desk < 0))
                    move_to_desk(c, on ? -1 : CUR_DESK);
            }
        }
        /* tall, wide or both (as programs mostly ask) in one change; toggled: off if all it names
         * are on, else on */
        if (dirs) {
            int on = act == 2 ? (c->maximized & dirs) != dirs : act;
            set_max(c, on ? c->maximized | dirs : c->maximized & ~dirs);
        }
    } else if (e->message_type == AT[NET_ACTIVE]) {
        if (e->data.l[0] == 2)          /* you chose it (slynxcontrol, a pager) */
            switch_to(c);
        else {                          /* the program itself asks */
            restore(c);
            if (c->behind)
                zone_front(c);
            if (on_this_desk(c)) {
                focus(c);
                raise_client(c);
            } else {                    /* on another workspace: the keys stay with what you see */
                first_there(c);
            }
        }
    } else if (e->message_type == AT[WM_CHANGE] && e->data.l[0] == IconicState) {
        minimize(c);                    /* the program asks (ICCCM) */
    } else if (e->message_type == AT[NET_CLOSE]) {
        close_client(c);
    } else if (e->message_type == XInternAtom(D, "_NET_WM_MOVERESIZE", False)) {
        long dir = e->data.l[2];
        if (dir == 10)                  /* from the keyboard (EWMH 10 move, 9 size): slynxnav's */
            key_drag(c, DRAG_MOVE);     /* window menu, Move and Resize */
        else if (dir == 9)
            key_drag(c, DRAG_RESIZE);
        else if (dir == 11)             /* the program changed its mind (button let go early) */
            end_drag(0, CurrentTime, "the program cancelled it");
        else if (dir >= 0 && dir <= 8 && !DRAG.mode) {
            /* With the mouse: a program that draws its own header (Steam, CSD) is dragged there and
             * asks us to take over: 8 move, 0-7 resize from a corner/edge, clockwise from top
             * left. Only while that button is really still held: a late or stray message must not
             * start a drag that nothing ends (the 26 Nov stuck resize). */
            static const int EDGES[8] = { E_LEFT | E_TOP, E_TOP, E_RIGHT | E_TOP, E_RIGHT,
                                          E_RIGHT | E_BOTTOM, E_BOTTOM, E_LEFT | E_BOTTOM, E_LEFT };
            Window r, ch;
            int rx, ry, wx, wy;
            unsigned mask;
            long button = e->data.l[3];
            unsigned held = button >= 1 && button <= 5 ? (Button1Mask << (button - 1))
                                                       : (Button1Mask | Button2Mask | Button3Mask);
            if (XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask) && (mask & held))
                start_drag(c, dir == 8 ? DRAG_MOVE : DRAG_RESIZE, dir == 8 ? 0 : EDGES[dir], rx, ry, CurrentTime);
        }
    }
}

/* ---- Alt+Tab: the windows of this workspace side by side, each its picture as it is now (the
 * compositor's, scaled down once) and its title under it; most recently used first. Held: Tab and
 * Shift+Tab (or ← →) move, letting go of Alt switches, Escape stays, a click picks. A quick
 * Alt+Tab shows nothing (the strip only after 150 ms): it just goes to the window before. Nothing
 * runs while it isn't open. ---- */
#define SW_TILES 16                     /* this workspace's windows: live pictures, in one row */
#define SW_MAX 64                       /* with "all workspaces": the others' too, as chips under them */
#define SW_DELAY_MS 150
static struct {
    int active, shown, n, nt, sel;      /* nt: the first nt are tiles (this workspace), the rest chips */
    Client *c[SW_MAX];
    struct timespec at;                 /* when the strip shows */
    Window win;
    SxCanvas cv;
    int w, h, tw, th, gap, title_h;
    int sep;                            /* the line between tiles and chips (0: none) */
    int tx0;                            /* where the tiles start: centred when the chips are wider */
    int cx[SW_MAX], cy[SW_MAX], cw, ch; /* the chips: where; all the same size */
    int n_lab, lab_y[MAX_DESKS], lab_d[MAX_DESKS], lab_w;   /* a "W2" before each workspace's chips */
} SW;

static long sw_ms_left(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (SW.at.tv_sec - now.tv_sec) * 1000 + (SW.at.tv_nsec - now.tv_nsec) / 1000000;
}

/* a title on two lines at most: broken at a space, the rest cut with "…" */
static void sw_two_lines(XftFont *f, const char *s, int room, char *l1, char *l2, size_t n)
{
    *l2 = 0;
    if (sx_text_width(A, f, s) <= room) {
        sx_text_fit(A, f, s, room, l1, n);
        return;
    }
    int cut = -1;
    for (int i = 0; s[i]; i++)                  /* the last space where the first line still fits */
        if (s[i] == ' ' && sx_text_width_n(A, f, s, i) <= room)
            cut = i;
    if (cut <= 0) {                             /* one long word: one line, cut */
        sx_text_fit(A, f, s, room, l1, n);
        return;
    }
    snprintf(l1, n, "%.*s", cut, s);
    sx_text_fit(A, f, s + cut + 1, room, l2, n);
}

static void sw_draw(void)
{
    SxTheme *t = &A->theme;
    SxCanvas *cv = &SW.cv;
    sx_canvas_resize(cv, A, SW.win, SW.w, SW.h);
    sx_rrect_border(cv, &t->bg, &t->border, 0, 0, SW.w, SW.h, sx_line_px(A, t->radius), 1);
    XftFont *f = A->font_small ? A->font_small : A->font;
    for (int i = 0; i < SW.nt; i++) {
        Client *c = SW.c[i];
        int x = SW.tx0 + i * (SW.tw + SW.gap), y = SW.gap, lw = sx_pt(A, 2.25) > 2 ? sx_pt(A, 2.25) : 3;
        if (i == SW.sel)
            sx_rrect(cv, &t->accent, x - lw, y - lw, SW.tw + 2 * lw, SW.th + SW.title_h + 2 * lw, sx_line_px(A, t->radius));
        XftColor tile;
        sx_color_mix(A, &t->bg, &t->fg, 8, &tile);
        sx_fill(cv, &tile, x, y, SW.tw, SW.th);
        int in = sx_pt(A, 1.5);
        if (c->minimized || !comp_thumbnail(c->frame, cv->pic, x + in, y + in, SW.tw - 2 * in, SW.th - 2 * in)) {
            int is = SW.th / 2;         /* no picture (minimised): its icon, or its letter */
            if (c->icon)
                sx_image_draw(cv, c->icon, x + (SW.tw - is) / 2, y + (SW.th - is) / 2, is, is);
            else if (c->letter[0])
                sx_text(cv, A->font, &t->dim, x + (SW.tw - sx_text_width(A, A->font, c->letter)) / 2,
                        y + (SW.th - sx_font_height(A->font)) / 2, c->letter);
        }
        char fit[256];
        sx_text_fit(A, f, c->title[0] ? c->title : "…", SW.tw, fit, sizeof fit);
        sx_text(cv, f, i == SW.sel ? &t->accent_text : &t->dim, x + (SW.tw - sx_text_width(A, f, fit)) / 2,
                y + SW.th + (SW.title_h - sx_font_height(f)) / 2, fit);
    }
    if (SW.sep)
        sx_fill(cv, &t->border, SW.gap, SW.sep, SW.w - 2 * SW.gap, 1);
    int fh = sx_font_height(f), pad = sx_pt(A, 6), is = 2 * fh;
    for (int k = 0; k < SW.n_lab; k++) {        /* which workspace: a small W2, as in slynxcontrol */
        char ws[16];
        snprintf(ws, sizeof ws, _("W%d"), SW.lab_d[k] + 1);
        int bh = fh + sx_pt(A, 3);
        sx_rrect(cv, &t->accent, SW.gap, SW.lab_y[k] + (SW.ch - bh) / 2, SW.lab_w, bh, sx_pt(A, 3));
        sx_text(cv, f, &t->accent_text, SW.gap + (SW.lab_w - sx_text_width(A, f, ws)) / 2,
                SW.lab_y[k] + (SW.ch - fh) / 2, ws);
    }
    for (int i = SW.nt; i < SW.n; i++) {        /* elsewhere: no picture, so its icon and its title */
        Client *c = SW.c[i];
        int x = SW.cx[i], y = SW.cy[i], sel = i == SW.sel;
        XftColor chip;
        sx_color_mix(A, &t->bg, &t->fg, 8, &chip);
        sx_rrect(cv, sel ? &t->accent : &chip, x, y, SW.cw, SW.ch, sx_line_px(A, t->radius));
        if (c->icon)
            sx_image_draw(cv, c->icon, x + pad, y + (SW.ch - is) / 2, is, is);
        else if (c->letter[0])
            sx_text(cv, A->font, &t->dim, x + pad + (is - sx_text_width(A, A->font, c->letter)) / 2,
                    y + (SW.ch - sx_font_height(A->font)) / 2, c->letter);
        char l1[256], l2[256];
        sw_two_lines(f, c->title[0] ? c->title : "…", SW.cw - is - 3 * pad, l1, l2, sizeof l1);
        const XftColor *ink = sel ? &t->accent_text : c->minimized ? &t->dim : &t->fg;
        int tx = x + pad + is + pad, ty = y + (SW.ch - (*l2 ? 2 : 1) * fh) / 2;
        sx_text(cv, f, ink, tx, ty, l1);
        if (*l2)
            sx_text(cv, f, ink, tx, ty + fh, l2);
    }
    sx_canvas_show(cv, SW.win);
}

static void sw_show(void)
{
    if (SW.shown || !SW.active)
        return;
    int ax, ay, aw, ah;
    mon_area(mon_pointer(), &ax, &ay, &aw, &ah);       /* on the monitor you're looking at */
    XftFont *f = A->font_small ? A->font_small : A->font;
    int fh = sx_font_height(f);
    SW.gap = sx_pt(A, 10.5);
    SW.title_h = fh + sx_pt(A, 6);
    int room = aw * 9 / 10;
    SW.w = SW.h = SW.sep = 0;
    if (SW.nt) {
        SW.th = ah / 6 < sx_pt(A, 150) ? ah / 6 : sx_pt(A, 150);
        SW.tw = SW.th * 16 / 10;
        if (SW.nt * (SW.tw + SW.gap) + SW.gap > room) {     /* many: smaller tiles, all in one row */
            SW.tw = (room - SW.gap) / SW.nt - SW.gap;
            SW.th = SW.tw * 10 / 16;
        }
        SW.w = SW.nt * (SW.tw + SW.gap) + SW.gap;
        SW.h = SW.th + SW.title_h + 2 * SW.gap;
    }
    SW.n_lab = 0;
    if (SW.n > SW.nt) {
        /* the other workspaces: a line each, "W2" and then its windows as chips, all one size (two
         * lines of title); a full line goes on under it; no more than half the screen high */
        int cg = sx_pt(A, 4.5), pad = sx_pt(A, 6);
        SW.ch = 2 * fh + 2 * pad;
        SW.cw = sx_pt(A, 165);
        char ws[16];
        snprintf(ws, sizeof ws, _("W%d"), N_DESKS);
        SW.lab_w = sx_text_width(A, f, ws) + sx_pt(A, 7.5);
        int x0 = SW.gap + SW.lab_w + SW.gap, most = 0;
        for (int i = SW.nt, run = 0; i < SW.n; i++) {          /* the most chips one workspace has */
            run = i > SW.nt && SW.c[i]->desk == SW.c[i - 1]->desk ? run + 1 : 1;
            if (run > most)
                most = run;
        }
        int want = x0 + most * (SW.cw + cg) - cg + SW.gap;
        if (want > room)
            want = room;
        if (want < x0 + SW.cw + SW.gap)
            want = x0 + SW.cw + SW.gap;
        if (want > SW.w)
            SW.w = want;
        int per = (SW.w - SW.gap - x0 + cg) / (SW.cw + cg);
        if (per < 1)
            per = 1;
        int top = SW.nt ? SW.h : SW.gap, y = top, col = 0, last = -2;
        if (SW.nt)
            SW.sep = SW.h - SW.gap / 2;
        for (int i = SW.nt; i < SW.n; i++) {
            int d = SW.c[i]->desk, ny = y, ncol = col;
            if (d != last) {
                ny = last == -2 ? top : y + SW.ch + cg;
                ncol = 0;
            } else if (col == per) {
                ny = y + SW.ch + cg;
                ncol = 0;
            }
            if (ny + SW.ch + SW.gap > ah / 2 && i > SW.nt) {    /* no more room: the rest left out */
                SW.n = i;
                break;
            }
            if (d != last) {
                SW.lab_y[SW.n_lab] = ny;
                SW.lab_d[SW.n_lab++] = d;
                last = d;
            }
            SW.cx[i] = x0 + ncol * (SW.cw + cg);
            SW.cy[i] = ny;
            y = ny;
            col = ncol + 1;
        }
        SW.h = y + SW.ch + SW.gap;
        if (SW.sel >= SW.n)
            SW.sel = SW.n - 1;
    }
    SW.tx0 = SW.nt ? (SW.w - (SW.nt * (SW.tw + SW.gap) - SW.gap)) / 2 : SW.gap;
    XSetWindowAttributes at = { .override_redirect = True, .event_mask = ButtonPressMask | ExposureMask };
    SW.win = XCreateWindow(D, ROOT, ax + (aw - SW.w) / 2, ay + (ah - SW.h) / 2, (unsigned) SW.w, (unsigned) SW.h, 0,
                           A->depth, InputOutput, A->visual, CWOverrideRedirect | CWEventMask, &at);
    XMapRaised(D, SW.win);
    SW.shown = 1;
    sw_draw();
}

/* over: let go of the keyboard; switched to the one picked (commit), or nothing (Escape) */
static void sw_end(int commit)
{
    if (!SW.active)
        return;
    Client *to = commit && SW.sel >= 0 && SW.sel < SW.n ? SW.c[SW.sel] : NULL;
    SW.active = 0;
    XUngrabKeyboard(D, CurrentTime);
    if (SW.shown) {
        sx_canvas_free(&SW.cv);
        memset(&SW.cv, 0, sizeof SW.cv);
        XDestroyWindow(D, SW.win);
        SW.shown = 0;
    }
    SW.win = None;
    if (to)
        switch_to(to);
}

/* a click on the strip: the window clicked; 1 if it was the strip's */
static int sw_click(XButtonEvent *e)
{
    if (!SW.shown || e->window != SW.win)
        return 0;
    for (int i = 0; i < SW.n; i++) {
        int x = i < SW.nt ? SW.tx0 - SW.gap / 2 + i * (SW.tw + SW.gap) : SW.cx[i];
        int y = i < SW.nt ? 0 : SW.cy[i];
        int w = i < SW.nt ? SW.tw + SW.gap : SW.cw, h = i < SW.nt ? SW.sep ? SW.sep : SW.h : SW.ch;
        if (e->x >= x && e->x < x + w && e->y >= y && e->y < y + h) {
            SW.sel = i;
            break;
        }
    }
    sw_end(1);
    return 1;
}

static void sw_step(int dir)
{
    SW.sel = ((SW.sel + dir) % SW.n + SW.n) % SW.n;
    if (SW.shown)
        sw_draw();
}

/* a window going while the strip is open: out of it */
static void sw_forget(Client *c)
{
    if (!SW.active)
        return;
    for (int i = 0; i < SW.n; i++)
        if (SW.c[i] == c) {
            memmove(&SW.c[i], &SW.c[i + 1], sizeof SW.c[0] * (size_t) (SW.n - i - 1));
            SW.n--;
            if (i < SW.nt)
                SW.nt--;
            if (SW.sel > i || SW.sel >= SW.n)
                SW.sel = SW.sel > 0 ? SW.sel - 1 : 0;
            break;
        }
    if (SW.n < (SW.nt ? 2 : 1))
        sw_end(0);
    else if (SW.shown) {
        XDestroyWindow(D, SW.win);      /* fewer: the strip anew, narrower */
        sx_canvas_free(&SW.cv);
        memset(&SW.cv, 0, sizeof SW.cv);
        SW.shown = 0;
        sw_show();
    }
}

static void sw_start(int back)
{
    if (SW.active) {
        sw_step(back ? -1 : 1);
        return;
    }
    SW.n = 0;
    for (Client *o = CLIENTS; o && SW.n < SW_TILES; o = o->next)    /* most recently used first */
        if (on_this_desk(o) && !o->skip_bar)
            SW.c[SW.n++] = o;
    SW.nt = SW.n;
    /* slynxsys → Workspaces, "Alt+Tab: windows of all workspaces" (off by default): the others'
     * after them, workspace by workspace. Read now, from the file; nothing kept. */
    if (N_DESKS > 1 && sx_setting_bool("wm", "alttab-all", 0))
        for (int d = 0; d < N_DESKS; d++)
            for (Client *o = CLIENTS; o && SW.n < SW_MAX; o = o->next)
                if (o->desk == d && d != CUR_DESK && !o->skip_bar)
                    SW.c[SW.n++] = o;
    int off = FOCUS && FOCUS->skip_bar; /* yours now isn't in the row: the first is already another */
    if (SW.n < (SW.nt && !off ? 2 : 1)) /* nothing to go to */
        return;
    /* the one before here (the first is yours now); Shift: the last here. An empty workspace: the
     * first elsewhere */
    SW.sel = back ? (SW.nt >= 2 ? SW.nt - 1 : SW.n - 1) : (SW.nt && !off ? 1 : 0);
    if (XGrabKeyboard(D, ROOT, True, GrabModeAsync, GrabModeAsync, CurrentTime) != GrabSuccess) {
        switch_to(SW.c[SW.sel]);        /* someone holds the keyboard: as before, no strip */
        return;
    }
    SW.active = 1;
    clock_gettime(CLOCK_MONOTONIC, &SW.at);
    SW.at.tv_nsec += SW_DELAY_MS * 1000000L;
    if (SW.at.tv_nsec >= 1000000000L)
        SW.at.tv_sec++, SW.at.tv_nsec -= 1000000000L;
    /* Alt already let go (a quick tap): switch now */
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask);
    if (!(mask & Mod1Mask))
        sw_end(1);
}

/* ---- slynxcontrol, on the Super key: a tap alone opens it ----
 * Super is grabbed passively, so while it is held the keyboard is ours and we see whether another
 * key comes along (Super + something: kept for shortcuts). Released alone: slynxcontrol starts;
 * it takes the keyboard itself and closes on Super or Esc. */
static int SUPER_DOWN, SUPER_OTHER;
static int SUPER_TAP = 1;               /* the tap opens it (slynxsys → Keys: "Super" among its keys) */
static pid_t CONTROL_PID;

static void start_control(void)
{
    if (CONTROL_PID > 0 && kill(CONTROL_PID, 0) == 0)
        return;                         /* it's open: it closes itself */
    pid_t p = fork();
    if (p == 0) {
        setsid();
        signal(SIGCHLD, SIG_DFL);
        execlp(CONTROL, CONTROL, (char *) NULL);
        _exit(127);
    }
    CONTROL_PID = p;
}

/* touch mode (slynxsys → Appearance → Touch): its handle, slynxhandle, is there; it leaves by itself
 * when touch mode goes off, and only one runs */
static void start_handle(void)
{
    if (!sx_setting_bool("touch", "mode", 0))
        return;
    char path[4096];
    snprintf(path, sizeof path, "%s", CONTROL);
    char *slash = strrchr(path, '/');
    if (slash)
        snprintf(slash + 1, sizeof path - (size_t) (slash + 1 - path), "slynxhandle");
    else
        snprintf(path, sizeof path, "slynxhandle");
    pid_t p = fork();
    if (p == 0) {
        setsid();
        signal(SIGCHLD, SIG_DFL);
        execlp(path, path, (char *) NULL);
        _exit(127);
    }
}

/* slynxshot (a picture of the screen) */
static void start_shot(const char *how)
{
    sx_spawn((char *const[]) { "slynxshot", (char *) how, NULL }, NULL);
}

static void on_key_release(XKeyEvent *e)
{
    KeySym ks = XLookupKeysym(e, 0);
    if (SW.active && (ks == XK_Alt_L || ks == XK_Alt_R || ks == XK_Meta_L || ks == XK_Meta_R)) {
        sw_end(1);                      /* Alt let go: to the one picked */
        return;
    }
    if ((ks == XK_Super_L || ks == XK_Super_R) && SUPER_DOWN) {
        SUPER_DOWN = 0;
        if (!SUPER_OTHER && SUPER_TAP)
            start_control();
    }
}

/* the real slynxlock: its program file (not only its name, which any program can give itself
 * with prctl and so keep the grab breaker away) is slynxlock, root's, writable only by root */
static int is_our_locker(int pid)
{
    char link[64], exe[PATH_MAX];
    snprintf(link, sizeof link, "/proc/%d/exe", pid);
    ssize_t k = readlink(link, exe, sizeof exe - 1);
    if (k <= 0)
        return 0;
    exe[k] = 0;
    const char *b = strrchr(exe, '/');
    struct stat st;
    return b && !strcmp(b + 1, "slynxlock") && stat(exe, &st) == 0 && st.st_uid == 0 && !(st.st_mode & 022);
}

/* ---- Ctrl+Alt+Escape: the mouse or the keyboard is held by someone and won't let go ----
 * X knows who: with the keyboard option grab:debug (slynxsys sets it), Ctrl+Alt+KP_Multiply makes
 * it write the active grabs into its log, with the holder's pid. We press that (XTest: there's no
 * number pad on a laptop), read the log, and end the holder; never slynxlock (holding them is its
 * job), and when it's us (a stuck move), we let go ourselves. What happened goes in the session
 * log, so the next time we know who did it. The bare "break all grabs" X also has stays off: it
 * would open a locked screen too. */
static void xorg_log(char *out, size_t n)
{
    const char *disp = getenv("DISPLAY"), *home = getenv("HOME"), *st = getenv("XDG_STATE_HOME");
    int num = disp && strchr(disp, ':') ? atoi(strchr(disp, ':') + 1) : 0;
    char cand[4][600];
    snprintf(cand[0], sizeof cand[0], "%s/xorg/Xorg.%d.log", st && *st ? st : "", num);
    snprintf(cand[1], sizeof cand[1], "%s/.local/state/xorg/Xorg.%d.log", home ? home : "", num);
    snprintf(cand[2], sizeof cand[2], "%s/.local/share/xorg/Xorg.%d.log", home ? home : "", num);
    snprintf(cand[3], sizeof cand[3], "/var/log/Xorg.%d.log", num);
    time_t best = 0;
    *out = 0;
    for (int i = 0; i < 4; i++) {
        struct stat sb;
        if ((i || (st && *st)) && stat(cand[i], &sb) == 0 && sb.st_mtime >= best && sx_fitsn(out, n, "%s", cand[i]))
            best = sb.st_mtime;             /* only a path that fits whole */
    }
}

static void press(KeySym ks, int down)
{
    KeyCode kc = XKeysymToKeycode(D, ks);
    if (kc)
        XTestFakeKeyEvent(D, kc, down, CurrentTime);
}

static void rescue(void)
{
    if (DRAG.mode) {                    /* it's us: a move or resize that never ended */
        end_drag(1, CurrentTime, "Ctrl+Alt+Escape");
        return;
    }
    char log[600];
    xorg_log(log, sizeof log);
    struct stat sb;
    off_t from = *log && stat(log, &sb) == 0 ? sb.st_size : 0;
    /* Ctrl+Alt+the number pad's star: pressed whole by us (the real Ctrl and Alt may be up by now) */
    press(XK_Control_L, True);
    press(XK_Alt_L, True);
    press(XK_KP_Multiply, True);
    press(XK_KP_Multiply, False);
    press(XK_Alt_L, False);
    press(XK_Control_L, False);
    XSync(D, False);
    usleep(300000);                     /* X writes its log */
    FILE *f = *log ? fopen(log, "r") : NULL;
    int ended = 0, seen = 0;
    if (f) {
        fseek(f, from, SEEK_SET);
        /* whole lines (getline): X logs the holder's command line after its pid, and a long one
         * read in 512-byte pieces could bring a "client pid N" of its own choosing */
        char *line = NULL;
        size_t cap = 0;
        while (getline(&line, &cap, f) >= 0) {
            char *c = strstr(line, "client pid ");
            if (!c)
                continue;
            seen = 1;
            int pid = atoi(c + 11);
            char comm[64] = "?", path[64];
            snprintf(path, sizeof path, "/proc/%d/comm", pid);
            FILE *cf = fopen(path, "r");
            if (cf) {
                if (fgets(comm, sizeof comm, cf))
                    comm[strcspn(comm, "\n")] = 0;
                fclose(cf);
            }
            if (pid <= 1 || pid == getpid()) {
                fprintf(stderr, "slynx-wm: Ctrl+Alt+Escape: slynx-wm held it; let go\n");
                XUngrabPointer(D, CurrentTime);
                XUngrabKeyboard(D, CurrentTime);
            } else if (is_our_locker(pid)) {
                fprintf(stderr, "slynx-wm: Ctrl+Alt+Escape: slynxlock holds it (the screen is locked); left alone\n");
            } else {
                fprintf(stderr, "slynx-wm: Ctrl+Alt+Escape: %s (pid %d) held the mouse or keyboard; ended it\n",
                        comm, pid);
                kill(pid, SIGTERM);
                ended = 1;
            }
        }
        free(line);
        fclose(f);
    }
    if (!seen)
        fprintf(stderr, "slynx-wm: Ctrl+Alt+Escape: X's log names nobody (%s; is the keyboard option grab:debug "
                        "on?)\n", *log ? log : "no X log found");
    (void) ended;
    XFlush(D);
}

/* ---- the keys of ~/.config/slynx/keys (keys.h: the list, the defaults, slynxsys → Keys) ----
 * Keys with Super come to us anyway (Super is grabbed: while it is held, the keyboard is ours);
 * the others are grabbed one by one, with Caps and Num Lock too. Saved in slynxsys: again. */
#define MAX_BINDS 96
static struct {
    int action;                 /* index into SLYNX_KEYS; from SLYNX_N_KEYS on: your own (OWN_CMD) */
    KeySym ks;
    unsigned mods;
    KeyCode kc;                 /* grabbed (0: a Super key, not grabbed by itself) */
} BIND[MAX_BINDS];
static int N_BIND;
static const unsigned LOCKS[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };
static char OWN_CMD[SLYNX_MAX_OWN][256];  /* your own keys' commands (own-N-cmd) */

static void ungrab_binds(void)
{
    for (int i = 0; i < N_BIND; i++)
        if (BIND[i].kc)
            for (size_t m = 0; m < 4; m++)
                XUngrabKey(D, BIND[i].kc, BIND[i].mods | LOCKS[m], ROOT);
    N_BIND = 0;
}

static void load_keys(void)
{
    ungrab_binds();
    SUPER_TAP = 0;                      /* on when "Super" is among slynxcontrol's keys */
    for (int a = 0; a < SLYNX_N_KEYS + SLYNX_MAX_OWN; a++) {
        const char *v;
        char name[48];
        if (a < SLYNX_N_KEYS) {
            v = sx_setting_get("keys", SLYNX_KEYS[a].id);
            if (!v)
                v = SLYNX_KEYS[a].dflt;
            snprintf(name, sizeof name, "%s", SLYNX_KEYS[a].id);
        } else {                        /* your own: a key and a command, both there */
            int o = a - SLYNX_N_KEYS;
            char k[32];
            snprintf(k, sizeof k, "own-%d-cmd", o + 1);
            const char *cmd = sx_setting_get("keys", k);
            snprintf(OWN_CMD[o], sizeof OWN_CMD[o], "%s", cmd ? cmd : "");
            snprintf(k, sizeof k, "own-%d-key", o + 1);
            v = sx_setting_get("keys", k);
            if (!v || !*OWN_CMD[o])
                continue;
            snprintf(name, sizeof name, "own-%d", o + 1);
        }
        char list[512];
        snprintf(list, sizeof list, "%s", v);
        for (char *one = list, *next; one && *one; one = next) {
            next = strchr(one, ',');
            if (next)
                *next++ = 0;
            KeySym ks;
            unsigned mods;
            if (a < SLYNX_N_KEYS && !strcmp(SLYNX_KEYS[a].id, "control")) {
                char t[32];             /* "Super" alone: the tap (Super stays grabbed anyway) */
                if (sscanf(one, " %31s", t) == 1 && (!strcasecmp(t, "Super") || !strcasecmp(t, "Win"))) {
                    SUPER_TAP = 1;
                    continue;
                }
            }
            if (!slynx_key_parse(one, &ks, &mods)) {
                while (*one == ' ')
                    one++;
                if (*one && strcasecmp(one, "none"))
                    fprintf(stderr, "slynx-wm: keys: \"%s\" for %s isn't a key I know\n", one, name);
                continue;
            }
            int taken = 0;                  /* slynx's own actions come first and keep their keys */
            KeySym lo, up;
            XConvertCase(ks, &lo, &up);
            for (int b = 0; b < N_BIND && !taken; b++)
                taken = BIND[b].ks == lo && BIND[b].mods == mods;
            if (taken) {
                fprintf(stderr, "slynx-wm: keys: %s for %s is taken already\n", one, name);
                continue;
            }
            if (N_BIND == MAX_BINDS)
                return;
            KeyCode kc = XKeysymToKeycode(D, ks);
            if (!kc)
                continue;               /* this keyboard hasn't got it */
            BIND[N_BIND] = (typeof(BIND[0])) { a, ks, mods, 0 };
            if (!(mods & Mod4Mask)) {
                BIND[N_BIND].kc = kc;
                for (size_t m = 0; m < 4; m++)
                    XGrabKey(D, kc, mods | LOCKS[m], ROOT, True, GrabModeAsync, GrabModeAsync);
            }
            N_BIND++;
        }
    }
}

static void start_menu_with(const char *args)
{
    char cmd[4200];
    snprintf(cmd, sizeof cmd, "%s %s", MENU, args);
    sx_spawn_sh(cmd, NULL);
}

/* Super+← / →: the left or right half of the work area; Super+↓ brings it back */
static void tile(Client *c, int right)
{
    if (c->fullscreen || c->zone >= 0)
        return;                         /* in a zone: zones are moved between by dragging */
    if (c->maximized)
        set_maximized(c, 0);
    if (!c->tiled)
        c->ux = c->x, c->uy = c->y, c->uw = c->w, c->uh = c->h;
    c->tiled = right ? 2 : 1;
    int x, y, w, h;
    mon_area(mon_of(c), &x, &y, &w, &h);
    c->x = right ? x + w - w / 2 : x;
    c->y = y;
    c->w = w / 2;
    c->h = h;
    apply_geometry(c);
    update_round(c);
}

static void untile(Client *c)
{
    c->tiled = 0;
    c->x = c->ux, c->y = c->uy, c->w = c->uw, c->h = c->uh;
    apply_geometry(c);
    update_round(c);
}

/* Super+D: every window of this workspace away; again: the same ones back. Which ones is settled first:
 * minimize and restore may give the focus on, and that changes the list's order */
static void show_desktop(void)
{
    int n = 0, k = 0, back = 0;
    for (Client *c = CLIENTS; c; c = c->next) {
        n++;
        if (c->for_desktop && c->minimized && on_this_desk(c))
            back = 1;
    }
    Client **set = n ? malloc((size_t) n * sizeof *set) : NULL;
    if (!set)
        return;
    for (Client *c = CLIENTS; c; c = c->next) {
        if (back ? c->for_desktop && c->minimized && on_this_desk(c) : on_this_desk(c) && !c->minimized)
            set[k++] = c;
        c->for_desktop = 0;
    }
    if (back) {                         /* the list is newest first: the one used last comes last, */
        for (int i = k - 1; i >= 0; i--)    /* in front of its stack */
            restore(set[i]);
        focus(set[0]);
        raise_client(set[0]);
    } else {
        Client *front = FOCUS;          /* it goes last: until then the focus stays where it is; */
        for (int pass = 0; pass < 2; pass++)    /* those behind in a stack first: none comes up on the way */
            for (int i = 0; i < k; i++)
                if (set[i] != front && (pass || set[i]->behind)) {
                    set[i]->for_desktop = 1;
                    minimize(set[i]);
                }
        for (int i = 0; i < k; i++)
            if (set[i] == front) {
                front->for_desktop = 1;
                minimize(front);
            }
    }
    free(set);
}

/* Alt+F7 / Alt+F8: the pointer goes to the title (or the bottom right corner) and the window
 * follows it until a click, Enter or Escape (back where it was) */
static void key_drag(Client *c, int mode)
{
    if (!c || c->fullscreen)
        return;
    if (c->maximized)
        set_maximized(c, 0);
    c->tiled = 0;
    int px = mode == DRAG_MOVE ? c->x + c->w / 2 : c->x + c->w - 1;
    int py = mode == DRAG_MOVE ? c->y + c->b + c->t / 2 : c->y + c->h - 1;
    XWarpPointer(D, None, ROOT, 0, 0, 0, 0, px, py);
    start_drag(c, mode, E_RIGHT | E_BOTTOM, px, py, CurrentTime);
    if (DRAG.mode)
        DRAG.keys = 1;
}

static void key_action(int a)
{
    const char *id = SLYNX_KEYS[a].id;
    Client *c = FOCUS && !FOCUS->minimized ? FOCUS : NULL;
    fprintf(stderr, "slynx-wm: key: %s\n", id);
    if (!strcmp(id, "run"))
        start_menu_with("--run");
    else if (!strcmp(id, "menu"))
        start_menu_with("");
    else if (!strcmp(id, "control"))
        start_control();                /* its own key (no Super key on that keyboard) */
    else if (!strcmp(id, "terminal"))
        sx_spawn_terminal(NULL, NULL);  /* no folder: slynxterm's Start in (home, as it comes) */
    else if (!strcmp(id, "files"))
        start_menu_with("--files");
    else if (!strcmp(id, "lock"))
        start_menu_with("--lock");
    else if (!strcmp(id, "session"))
        start_menu_with("--session");
    else if (!strcmp(id, "tasks")) {    /* slynxsys → System → Task manager */
        char *argv[] = { "slynxsys", "--page", "system/tasks", NULL };
        sx_spawn(argv, NULL);
    }
    else if (!strcmp(id, "desktop"))
        show_desktop();
    else if (!c)
        return;                         /* the rest is for the active window */
    else if (!strcmp(id, "close"))
        close_client(c);
    else if (!strcmp(id, "window-menu")) {
        char args[96];
        snprintf(args, sizeof args, "--window %lu %d %d", (unsigned long) c->win, c->x + c->b, c->y + c->b + c->t);
        start_menu_with(args);
    } else if (!strcmp(id, "maximize"))
        set_maximized(c, 1);
    else if (!strcmp(id, "restore")) {
        if (c->fullscreen)
            set_fullscreen(c, 0);
        else if (c->maximized)
            set_maximized(c, 0);
        else if (c->tiled)
            untile(c);
        else
            minimize(c);
    } else if (!strcmp(id, "left") || !strcmp(id, "right")) {
        int right = id[0] == 'r';
        if (c->tiled == (right ? 1 : 2))
            untile(c);                  /* the other half: back first, as Windows does */
        else
            tile(c, right);
    } else if (!strcmp(id, "zone-next") || !strcmp(id, "zone-prev"))
        zone_flip(c, id[5] == 'n' ? 1 : -1);
    else if (!strcmp(id, "max-toggle"))
        toggle_maximized(c);
    else if (!strcmp(id, "fullscreen"))
        set_fullscreen(c, !c->fullscreen);
    else if (!strcmp(id, "move"))
        key_drag(c, DRAG_MOVE);
    else if (!strcmp(id, "resize"))
        key_drag(c, DRAG_RESIZE);
}

/* a key of the list? Then done (1) */
static int bound_key(KeySym ks, unsigned state)
{
    KeySym lower, upper;
    XConvertCase(ks, &lower, &upper);
    unsigned mods = state & SLYNX_KEY_MODS;
    for (int i = 0; i < N_BIND; i++)
        if (BIND[i].ks == lower && BIND[i].mods == mods) {
            if (BIND[i].action >= SLYNX_N_KEYS) {   /* your own: its command, in your home */
                fprintf(stderr, "slynx-wm: key: own-%d: %s\n", BIND[i].action - SLYNX_N_KEYS + 1,
                        OWN_CMD[BIND[i].action - SLYNX_N_KEYS]);
                sx_spawn_sh(OWN_CMD[BIND[i].action - SLYNX_N_KEYS], getenv("HOME"));
            } else {
                key_action(BIND[i].action);
            }
            return 1;
        }
    return 0;
}

static void on_key(XKeyEvent *e)
{
    KeySym ks = XLookupKeysym(e, 0);
    if (SW.active) {                    /* Alt+Tab open: the keyboard is the switcher's */
        if (ks == XK_Tab || ks == XK_ISO_Left_Tab)
            sw_step(e->state & ShiftMask || ks == XK_ISO_Left_Tab ? -1 : 1);
        else if (ks == XK_Right || ks == XK_Left)
            sw_step(ks == XK_Right ? 1 : -1);
        else if (ks == XK_Escape)
            sw_end(0);
        else if (ks == XK_Return || ks == XK_KP_Enter)
            sw_end(1);
        return;
    }
    if (ks == XK_Escape && (e->state & ControlMask) && (e->state & Mod1Mask)) {
        rescue();                       /* Ctrl+Alt+Escape: whoever holds mouse or keyboard */
        return;
    }
    if (DRAG.mode) {                    /* during a drag the keyboard is ours: Escape cancels it */
        if (ks == XK_Escape)
            end_drag(1, e->time, "Escape");
        else if (DRAG.keys && (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space))
            end_drag(0, e->time, "Enter");
        else if (DRAG.keys && (ks == XK_Left || ks == XK_Right || ks == XK_Up || ks == XK_Down)) {
            int step = e->state & ShiftMask ? 1 : sx_pt(A, 7.5);      /* with Shift: a pixel at a time */
            XWarpPointer(D, None, None, 0, 0, 0, 0, ks == XK_Left ? -step : ks == XK_Right ? step : 0,
                         ks == XK_Up ? -step : ks == XK_Down ? step : 0);
        }
        return;
    }
    if (ks == XK_Super_L || ks == XK_Super_R) {
        if (!SUPER_DOWN)
            SUPER_OTHER = 0;
        SUPER_DOWN = 1;
        return;
    }
    if (media_key(ks))                  /* volume, microphone, touchpad: media.c */
        return;
    if (SUPER_DOWN) {                   /* Super + a key: a shortcut, not slynxcontrol */
        SUPER_OTHER = 1;
        if (bound_key(ks, e->state | Mod4Mask))
            return;
        if ((ks == XK_s || ks == XK_S) && (e->state & ShiftMask))
            start_shot("--snip");       /* Super+Shift+S: a laptop's snip key (TUF: Fn+F6) */
        return;
    }
    if (ks == XK_Print) {               /* Print: slynxshot, the part slynxsys says */
        start_shot("--print");
        return;
    }
    if (bound_key(ks, e->state))        /* ~/.config/slynx/keys */
        return;
    if ((e->state & ControlMask) && (e->state & Mod1Mask)) {   /* workspaces */
        int step = ks == XK_Left ? -1 : ks == XK_Right ? 1 : 0;
        int to = step && N_DESKS > 1 ? (CUR_DESK + step + N_DESKS) % N_DESKS    /* → on the last one: the first */
               : ks >= XK_1 && ks <= XK_8 ? (int) (ks - XK_1) : -1;
        if (to < 0 || to >= N_DESKS)
            return;
        if ((e->state & ShiftMask) && FOCUS)
            move_to_desk(FOCUS, to);    /* the active window goes along */
        go_desk(to);
        if (e->state & ShiftMask)
            for (Client *c = CLIENTS; c; c = c->next)
                if (c->desk == to && !c->minimized) {
                    switch_to(c);
                    break;
                }
        return;
    }
    if (ks == XK_Tab && CLIENTS && CLIENTS->next)
        sw_start(e->state & ShiftMask);     /* Alt+Tab: the window switcher */
}

static void grab_keys(void)
{
    unsigned mods[] = { 0, LockMask, Mod2Mask, LockMask | Mod2Mask };      /* with Caps / Num Lock too */
    /* Alt+Tab (with Shift: the other way); the rest of the keys: load_keys (keys.h) */
    KeyCode tab = XKeysymToKeycode(D, XK_Tab);
    for (size_t m = 0; m < 4; m++) {
        XGrabKey(D, tab, Mod1Mask | mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
        XGrabKey(D, tab, Mod1Mask | ShiftMask | mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
    }
    /* Ctrl+Alt (+Shift) ←, →, 1 … 8: workspaces */
    KeySym desk_keys[] = { XK_Left, XK_Right, XK_1, XK_2, XK_3, XK_4, XK_5, XK_6, XK_7, XK_8 };
    for (size_t k = 0; k < sizeof desk_keys / sizeof desk_keys[0]; k++)
        for (size_t m = 0; m < 4; m++) {
            KeyCode kc = XKeysymToKeycode(D, desk_keys[k]);
            XGrabKey(D, kc, ControlMask | Mod1Mask | mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
            XGrabKey(D, kc, ControlMask | Mod1Mask | ShiftMask | mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
        }
    /* Ctrl+Alt+Escape: the rescue when something holds the mouse */
    KeyCode esc = XKeysymToKeycode(D, XK_Escape);
    for (size_t m = 0; m < 4; m++)
        XGrabKey(D, esc, ControlMask | Mod1Mask | mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
    /* Print: slynxshot */
    KeyCode prt = XKeysymToKeycode(D, XK_Print);
    for (size_t m = 0; prt && m < 4; m++)
        XGrabKey(D, prt, mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
    /* Super alone: slynxcontrol */
    KeySym supers[] = { XK_Super_L, XK_Super_R };
    for (size_t k = 0; k < 2; k++)
        for (size_t m = 0; m < 4; m++) {
            KeyCode kc = XKeysymToKeycode(D, supers[k]);
            if (kc) {
                XGrabKey(D, kc, mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
                /* with Shift already down too: a laptop's snip key sends Shift first, then Super, S */
                XGrabKey(D, kc, ShiftMask | mods[m], ROOT, True, GrabModeAsync, GrabModeAsync);
            }
        }
    /* a held key repeats as press, release, press …: no, only presses (the release is real) */
    XkbSetDetectableAutoRepeat(D, True, NULL);
}

/* ---- the desktop's colour, from the theme ---- */
static XftColor desktop_color(void)
{
    const char *v = sx_theme_get("desktop");
    XftColor c;
    if (!v || !XftColorAllocName(D, A->visual, A->cmap, v, &c))
        c = A->theme.bg;
    return c;
}

static XRenderColor theme_render_color(const char *name, const XftColor *fallback)
{
    const char *v = sx_theme_get(name);
    XftColor c;
    if (!v || !XftColorAllocName(D, A->visual, A->cmap, v, &c))
        c = *fallback;
    XRenderColor rc = c.color;
    rc.alpha = 0xffff;
    return rc;
}

/* The desktop, painted once as a picture the size of the screen: one colour, or a gradient from
 * "desktop" to "desktop-to", top to bottom or left to right (desktop-mode, desktop-direction).
 * It is the root window's background (what X shows when nobody composites), it is announced as
 * _XROOTPMAP_ID (how X programs find the desktop picture), and the compositor puts it under the
 * windows. The wallpaper goes into the same picture, over the colour: desktop-picture fills each
 * screen (its shape kept, the overhang cut off evenly), desktop-picture-strength says how strongly
 * (100 covers; 60 lets the colour or gradient through). A picture that can't be read (moved, a
 * stick pulled out) leaves the colour. */
static Pixmap DESK_PIX;
static Picture DESK_PIC;

/* the screens (monitors) as rectangles, with their names (the output's: eDP, HDMI-A-0; "" when
 * unnamed); one, the whole screen, when XRandR doesn't say */
#define MAX_MONS 8
static int monitors(XRectangle *r, char (*name)[32], int sw, int sh)
{
    int n = 0, ev, er;
    if (XRRQueryExtension(D, &ev, &er)) {
        XRRMonitorInfo *m = XRRGetMonitors(D, ROOT, True, &n);
        if (m) {
            for (int i = 0; i < n && i < MAX_MONS; i++) {
                r[i] = (XRectangle) { (short) m[i].x, (short) m[i].y, (unsigned short) m[i].width, (unsigned short) m[i].height };
                char *nm = m[i].name ? XGetAtomName(D, m[i].name) : NULL;
                snprintf(name[i], 32, "%s", nm ? nm : "");
                if (nm)
                    XFree(nm);
            }
            XRRFreeMonitors(m);
        }
        if (n > MAX_MONS)
            n = MAX_MONS;
    }
    if (n < 1) {
        r[0] = (XRectangle) { 0, 0, (unsigned short) sw, (unsigned short) sh };
        name[0][0] = 0;
        n = 1;
    }
    return n;
}

/* the wallpapers, each read once for its size: again only when the file, its time, the size or
 * (in the theme's colours: desktop-picture-tint) those colours change; with a picture per monitor
 * one each, so a monitor's own picture costs no reading on the next paint */
static struct {
    char path[1024];
    time_t mtime;
    int w, h;
    uint64_t tint;                      /* 0 its own colours; else accent and focus, packed */
    SxImage *im;
} WALLS[MAX_MONS];
static unsigned long PAINTED;          /* which picture on which monitor the desktop has (a hash) */

/* in the theme's colours: accent → focus, packed into one number to see a change; 0 off */
static uint64_t wall_tint(void)
{
    const char *v = sx_theme_get("desktop-picture-tint");
    if (!v || (strcmp(v, "on") && strcmp(v, "yes") && strcmp(v, "true")))
        return 0;
    XRenderColor a = A->theme.accent.color, f = A->theme.focus.color;
    return 1 | (uint64_t) (a.red >> 8) << 8 | (uint64_t) (a.green >> 8) << 16 |
           (uint64_t) (a.blue >> 8) << 24 | (uint64_t) (f.red >> 8) << 32 |
           (uint64_t) (f.green >> 8) << 40 | (uint64_t) (f.blue >> 8) << 48;
}

/* ---- the slideshow (slynxsys → Appearance → Edit → Wallpaper: Slideshow): a folder's pictures, one
 * at random (never the same twice in a row), changed every slideshow-minutes. For all monitors
 * (wallpaper = slideshow, slideshow-folder, slideshow-minutes in ~/.config/slynx/wm) or, per monitor,
 * each its own (monitor-NAME-wallpaper = slideshow, monitor-NAME-slideshow, monitor-NAME-minutes) */
static struct {
    char folder[1024];
    char cur[1024];                     /* the picture shown now; "" none (an empty folder) */
    int used;                           /* the last paint took it */
    int minutes;                        /* how often it changes */
    time_t next;                        /* when its next picture comes; 0: counted from now */
} SHOWS[MAX_MONS + 1];                  /* [MAX_MONS]: the one for all monitors */

static int show_minutes(void)
{
    return sx_setting_int("wm", "slideshow-minutes", 30, 1, 1440);
}

static int picture_name(const char *n)
{
    const char *dot = strrchr(n, '.');
    return n[0] != '.' && dot && (!strcasecmp(dot, ".png") || !strcasecmp(dot, ".jpg") || !strcasecmp(dot, ".jpeg") ||
                                  !strcasecmp(dot, ".webp") || !strcasecmp(dot, ".svg"));
}

/* another picture from its folder, at random, not the one shown now (unless it's the only one) */
static void show_pick(int k)
{
    DIR *d = opendir(SHOWS[k].folder);
    if (!d) {
        SHOWS[k].cur[0] = 0;
        return;
    }
    char pick[1024] = "";
    int seen = 0, same = 0;
    struct dirent *e;
    while ((e = readdir(d))) {
        char p[1024];
        if (!picture_name(e->d_name) || !sx_fits(p, "%s/%s", SHOWS[k].folder, e->d_name))
            continue;
        if (!strcmp(p, SHOWS[k].cur)) {
            same = 1;
            continue;
        }
        if (rand() % ++seen == 0)       /* one of them, each as likely */
            memcpy(pick, p, sizeof pick);
    }
    closedir(d);
    if (*pick || !same)
        memcpy(SHOWS[k].cur, pick, sizeof pick);
}

/* slot k's picture now, from this folder (a new folder: a picture from it at once) */
static const char *show_current(int k, const char *folder, int minutes)
{
    if (sx_path_on_network(folder))     /* a server's folder could hang the desktop: no picture */
        return "";
    if (strcmp(SHOWS[k].folder, folder)) {
        snprintf(SHOWS[k].folder, sizeof SHOWS[k].folder, "%s", folder);
        SHOWS[k].cur[0] = 0;
        SHOWS[k].next = 0;
        show_pick(k);
    }
    if (SHOWS[k].minutes != minutes) {  /* another interval: counted from now, not from the old one */
        SHOWS[k].minutes = minutes;
        SHOWS[k].next = 0;
    }
    SHOWS[k].used = 1;
    return SHOWS[k].cur;
}

/* ms until the next picture of any slideshow; -1: no slideshow on */
static long show_ms_left(void)
{
    time_t now = time(NULL);
    long left = -1;
    for (int k = 0; k <= MAX_MONS; k++) {
        if (!SHOWS[k].used) {
            SHOWS[k].next = 0;
            continue;
        }
        if (!SHOWS[k].next)
            SHOWS[k].next = now + 60 * (SHOWS[k].minutes > 0 ? SHOWS[k].minutes : 30);
        long ms = SHOWS[k].next > now ? (long) (SHOWS[k].next - now) * 1000 : 0;
        if (left < 0 || ms < left)
            left = ms;
    }
    return left;
}

/* the slideshows whose time has come: their next picture */
static void show_next_due(void)
{
    time_t now = time(NULL);
    for (int k = 0; k <= MAX_MONS; k++)
        if (SHOWS[k].used && SHOWS[k].next && SHOWS[k].next <= now) {
            show_pick(k);
            SHOWS[k].next = now + 60 * (SHOWS[k].minutes > 0 ? SHOWS[k].minutes : 30);
        }
}

/* a monitor's own number setting (monitor-NAME-key), else the one for all */
static int mon_int(const char *name, const char *key, int dflt, int lo, int hi)
{
    char k[64];
    snprintf(k, sizeof k, "monitor-%s-%s", name, key);
    return sx_setting_int("wm", k, dflt, lo, hi);
}

static int on_word(const char *v)
{
    return v && (!strcmp(v, "on") || !strcmp(v, "yes") || !strcmp(v, "true"));
}

/* each monitor's picture as a file, how strong, in the theme's colours or not. Per monitor
 * (monitor-pictures in ~/.config/slynx/wm) each its own: monitor-NAME-wallpaper none, picture
 * (monitor-NAME-picture) or slideshow (monitor-NAME-slideshow, monitor-NAME-minutes; not set: its
 * picture if it has one), monitor-NAME-strength, monitor-NAME-tint. Else the one for all: the
 * slideshow's or the theme's picture, the theme's strength and tint. "" none: the gradient or colour
 * only (a slideshow without a folder, an empty one, one on a server).
 * Returns the hash of all of it, to see a change */
static unsigned long monitor_pictures(int n, char (*name)[32], char (*path)[1024], int *strength, int *tint)
{
    int own = sx_setting_bool("wm", "monitor-pictures", 0);
    unsigned long h = 1469598103934665603ul;
    for (int k = 0; k <= MAX_MONS; k++)
        SHOWS[k].used = 0;
    const char *gw = sx_setting_get("wm", "wallpaper"), *gf = sx_setting_get("wm", "slideshow-folder");
    int all_show = gw && !strcmp(gw, "slideshow");      /* a slideshow without a folder: no picture */
    const char *all = all_show ? (gf && *gf ? NULL : "") : sx_theme_get("desktop-picture");
    const char *sv = sx_theme_get("desktop-picture-strength");
    int all_strength = sv && *sv ? atoi(sv) : 100, all_tint = on_word(sx_theme_get("desktop-picture-tint"));
    if (all_strength < 0)
        all_strength = 0;
    if (all_strength > 100)
        all_strength = 100;
    for (int i = 0; i < n; i++) {
        const char *v = NULL;
        int mine = 0;
        strength[i] = all_strength, tint[i] = all_tint;
        if (own && name[i][0]) {
            char key[64];
            snprintf(key, sizeof key, "monitor-%s-wallpaper", name[i]);
            const char *mode = sx_setting_get("wm", key);
            if (mode && !strcmp(mode, "none")) {
                v = "", mine = 1;
            } else if (mode && !strcmp(mode, "slideshow")) {
                snprintf(key, sizeof key, "monitor-%s-slideshow", name[i]);
                const char *f = sx_setting_get("wm", key);
                v = f && *f ? show_current(i, f, mon_int(name[i], "minutes", show_minutes(), 1, 1440)) : "", mine = 1;
            } else {                    /* its picture (none kept: none, as slynxsys shows it) */
                snprintf(key, sizeof key, "monitor-%s-picture", name[i]);
                v = sx_setting_get("wm", key);
                mine = 1;
            }
            strength[i] = mon_int(name[i], "strength", all_strength, 0, 100);
            snprintf(key, sizeof key, "monitor-%s-tint", name[i]);
            const char *t = sx_setting_get("wm", key);
            tint[i] = t && *t ? on_word(t) : all_tint;
        }
        if (!mine && !(v && *v))
            v = all ? all : show_current(MAX_MONS, gf, show_minutes());
        sx_wallpaper_path(v, path[i], 1024);
        for (const char *s = name[i]; *s; s++)
            h = (h ^ (unsigned char) *s) * 1099511628211ul;
        h = (h ^ '\n') * 1099511628211ul;
        for (const char *s = path[i]; *s; s++)
            h = (h ^ (unsigned char) *s) * 1099511628211ul;
        h = (h ^ (unsigned long) (strength[i] * 2 + tint[i] + 7)) * 1099511628211ul;
    }
    return h;
}

static void paint_wallpaper(Picture pic, int sw, int sh)
{
    XRectangle mon[MAX_MONS];
    char name[MAX_MONS][32], path[MAX_MONS][1024];  /* a name only ("slynx.svg"): from a wallpapers folder */
    int n = monitors(mon, name, sw, sh), strength[MAX_MONS], tinted[MAX_MONS];
    PAINTED = monitor_pictures(n, name, path, strength, tinted);
    uint64_t theme_tint = wall_tint(), tint[MAX_MONS];
    for (int i = 0; i < n; i++)
        tint[i] = tinted[i] ? theme_tint : 0;
    /* one per different picture, read for the biggest monitor showing it; smaller ones shrink it
     * on the way. First the ones kept, then the rest read into the places nobody needs */
    int keep[MAX_MONS] = { 0 }, slot[MAX_MONS], of[MAX_MONS], bw[MAX_MONS] = { 0 }, bh[MAX_MONS] = { 0 };
    time_t mt[MAX_MONS] = { 0 };
    for (int i = 0; i < n; i++) {
        slot[i] = -2;                   /* -2 nothing to paint; -1 to read; else its place in WALLS */
        of[i] = i;                      /* the monitor whose picture it shows: itself or an earlier one */
        struct stat st;
        if (strength[i] <= 0 || !path[i][0] || stat(path[i], &st) != 0)
            continue;
        for (int j = 0; j < i; j++)
            if (slot[j] != -2 && !strcmp(path[j], path[i]) && tint[j] == tint[i]) {
                of[i] = j;              /* the same as an earlier one: painted with it */
                break;
            }
        if (of[i] != i)
            continue;
        for (int j = i; j < n && j < MAX_MONS; j++)
            if (!strcmp(path[j], path[i]) && tint[j] == tint[i]) {
                if (mon[j].width > bw[i])
                    bw[i] = mon[j].width;
                if (mon[j].height > bh[i])
                    bh[i] = mon[j].height;
            }
        mt[i] = st.st_mtime;
        slot[i] = -1;
        for (int k = 0; k < MAX_MONS; k++)
            if (!keep[k] && WALLS[k].im && !strcmp(WALLS[k].path, path[i]) && WALLS[k].mtime == mt[i] &&
                WALLS[k].w == bw[i] && WALLS[k].h == bh[i] && WALLS[k].tint == tint[i]) {
                keep[k] = 1;
                slot[i] = k;
                break;
            }
    }
    for (int k = 0; k < MAX_MONS; k++)  /* not needed any more: let it go */
        if (!keep[k] && WALLS[k].im) {
            sx_image_free(WALLS[k].im);
            memset(&WALLS[k], 0, sizeof WALLS[k]);
        }
    for (int i = 0; i < n; i++) {
        if (slot[i] != -1)
            continue;
        int k = 0;
        while (k < MAX_MONS && keep[k])
            k++;
        if (k == MAX_MONS)
            break;
        WALLS[k].im = tint[i] ? sx_image_load_cover_tinted(A, path[i], bw[i], bh[i], &A->theme.accent, &A->theme.focus)
                           : sx_image_load_cover(A, path[i], bw[i], bh[i]);
        if (!WALLS[k].im) {
            slot[i] = -2;
            continue;
        }
        memcpy(WALLS[k].path, path[i], sizeof WALLS[k].path);   /* both 1024 */
        WALLS[k].mtime = mt[i], WALLS[k].w = bw[i], WALLS[k].h = bh[i], WALLS[k].tint = tint[i];
        keep[k] = 1;
        slot[i] = k;
    }
    for (int i = 0; i < n; i++) {
        int s = slot[of[i]];
        if (s >= 0 && WALLS[s].im)
            sx_image_cover(WALLS[s].im, pic, mon[i].x, mon[i].y, mon[i].width, mon[i].height, strength[i]);
    }
}

/* ~/.config/slynx/wm saved: a monitor's picture chosen or the switch turned: paint again, only then */
static void paint_desktop(void);
static void monitor_pictures_check(void)
{
    int sw, sh;
    screen_size(&sw, &sh);
    XRectangle mon[MAX_MONS];
    char name[MAX_MONS][32], path[MAX_MONS][1024];
    int n = monitors(mon, name, sw, sh), strength[MAX_MONS], tint[MAX_MONS];
    if (monitor_pictures(n, name, path, strength, tint) != PAINTED)
        paint_desktop();
}

static void paint_desktop(void)
{
    int sw, sh;
    screen_size(&sw, &sh);
    Pixmap pix = XCreatePixmap(D, ROOT, (unsigned) sw, (unsigned) sh, (unsigned) A->depth);
    Picture pic = XRenderCreatePicture(D, pix, A->format, 0, NULL);
    XRenderColor from = theme_render_color("desktop", &A->theme.bg);
    const char *mode = sx_theme_get("desktop-mode");
    if (mode && !strcmp(mode, "gradient")) {
        XRenderColor to = theme_render_color("desktop-to", &A->theme.sidebar);
        const char *mv = sx_theme_get("desktop-mirror");
        Picture grad = sx_gradient_new(D, sw, sh, sx_gradient_angle(sx_theme_get("desktop-direction")),
                                       mv && !strcmp(mv, "on"), from, to);
        XRenderComposite(D, PictOpSrc, grad, None, pic, 0, 0, 0, 0, 0, 0, (unsigned) sw, (unsigned) sh);
        XRenderFreePicture(D, grad);
    } else {
        XRenderFillRectangle(D, PictOpSrc, pic, &from, 0, 0, (unsigned) sw, (unsigned) sh);
    }
    paint_wallpaper(pic, sw, sh);
    XSetWindowBackgroundPixmap(D, ROOT, pix);
    XClearWindow(D, ROOT);
    Atom xr = XInternAtom(D, "_XROOTPMAP_ID", False), es = XInternAtom(D, "ESETROOT_PMAP_ID", False);
    XChangeProperty(D, ROOT, xr, XA_PIXMAP, 32, PropModeReplace, (unsigned char *) &pix, 1);
    XChangeProperty(D, ROOT, es, XA_PIXMAP, 32, PropModeReplace, (unsigned char *) &pix, 1);
    comp_set_desktop_picture(pic);
    if (DESK_PIC)                   /* the old one: nobody uses it any more */
        XRenderFreePicture(D, DESK_PIC);
    if (DESK_PIX)
        XFreePixmap(D, DESK_PIX);
    DESK_PIX = pix;
    DESK_PIC = pic;
}

/* the theme was saved (slynxsys): new fonts, sizes, colours, at once */
/* Shadows and fades: the theme's, unless a window (slynxsys → Appearance → Edit, changed and not
 * saved yet) says how they'd be (_SLYNX_PREVIEW_EFFECTS). Its note goes when saved or dropped, or
 * with the window itself: then the theme's again. */

static void read_fx_note(Client *c)
{
    Atom type;
    int fmt;
    unsigned long n, after;
    long *v = NULL;
    c->fx_note = -1;
    if (XGetWindowProperty(D, c->win, PREVIEW_FX_ATOM, 0, 2, False, XA_CARDINAL, &type, &fmt, &n, &after,
                           (unsigned char **) &v) == Success && v) {
        if (n >= 2)
            c->fx_note = (v[0] ? 1 : 0) | (v[1] ? 2 : 0);
        XFree(v);
    }
}

static void effects_now(void)
{
    for (Client *c = CLIENTS; c; c = c->next)
        if (c->fx_note >= 0) {
            comp_set_effects(c->fx_note & 1, (c->fx_note & 2) != 0);
            return;
        }
    comp_set_effects(sx_theme_bool("shadows", 0), sx_theme_bool("fades", 0));   /* the theme's; off unless it says on */
}

static void theme_saved(void)
{
    sx_theme_reload(A);
    TSTEP = -1;                         /* the fonts may be new: the title's again */
    media_theme_changed();
    comp_set_radius(sx_line_px(A, A->theme.radius));
    effects_now();
    border_to_comp();
    for (Client *c = CLIENTS; c; c = c->next)
        read_icon(c);               /* our icons take the theme's colours as they're read; and the setting may have changed */
    comp_allow_direct(fs_setting("fullscreen-direct"));
    for (Client *c = CLIENTS; c; c = c->next) {
        if (c->maximized && !c->fullscreen) {
            frame_parts(c);
            max_geometry(c);            /* the work area, whatever the frame takes of it */
        } else if (c->decorated && !c->fullscreen) {
            /* the window's own size stays; the frame grows or shrinks around it */
            int cw = c->w - 2 * c->b, ch = c->h - 2 * c->b - c->t;
            c->b = border_px();
            c->t = title_px();
            c->w = cw + 2 * c->b;
            c->h = ch + 2 * c->b + c->t;
        }
        apply_geometry(c);
        update_round(c);                /* its border's width may be new: the corners' ring too */
        /* the sides and the bottom are the frame's background (only the title bar is drawn): it
         * takes the new border colour now, not at the next resize */
        XSetWindowBackground(D, c->frame, c->argb ? sx_argb_pixel(&A->theme.border) : A->theme.border.pixel);
        XClearWindow(D, c->frame);
        draw_frame(c);
    }
    static double em;                   /* another font or scale: the gap between the zones is another too */
    if (em != A->em)
        tiling_saved();
    em = A->em;
    paint_desktop();
    bridge_all(A);                      /* GTK, Qt, fontconfig, Xft follow the theme too */
}

/* ---- restarting in place: kill -HUP slynx-wm ----
 * The window manager is the session (when it ends, X ends), so it must never just quit for an
 * update. On SIGHUP it lets go of X (the windows go back to the desktop, unharmed) and starts its
 * own program file again, under the same process number: the session never notices. */
static volatile sig_atomic_t RESTART, REDRAW;

/* SIGUSR1: the compositor sets itself up again and draws everything (the screen looks wrong) */
static void on_usr1(int sig)
{
    (void) sig;
    REDRAW = 1;
}

static void on_hup(int sig)
{
    (void) sig;
    RESTART = 1;
}

/* our program file, noted at the start: after a rebuild /proc/self/exe reads ".../slynx-wm (deleted)"
 * (the running copy is the old file), but the new file is there under the same name */
static char SELF[4096];

static void note_self(void)
{
    ssize_t n = readlink("/proc/self/exe", SELF, sizeof SELF - 1);
    SELF[n > 0 ? n : 0] = 0;
    const char *tail = " (deleted)";
    size_t len = strlen(SELF), tl = strlen(tail);
    if (len > tl && strcmp(SELF + len - tl, tail) == 0)
        SELF[len - tl] = 0;
}

static void restart(void)
{
    RESTART = 0;
    /* look first, let go of X only then: a missing file must not end the session */
    if (!SELF[0] || access(SELF, X_OK) != 0) {
        fprintf(stderr, "slynx-wm: can't restart: %s is not there; carrying on\n", SELF[0] ? SELF : "my program file");
        return;
    }
    XCloseDisplay(D);
    char *argv[] = { SELF, NULL };
    execv(SELF, argv);
    _exit(1);                   /* only if exec fails after all; X is gone, nothing else is safe */
}

/* a drag, looked at while no events come: the release can get lost (a window minimised mid-drag),
 * and without a mouse move on_motion never asks. No button held: the drag is over */
static void drag_check(void)
{
    if (!DRAG.mode || DRAG.keys)        /* a keyboard drag holds no button */
        return;
    Window r, ch;
    int rx, ry, wx, wy;
    unsigned mask = 0;
    if (!XQueryPointer(D, ROOT, &r, &ch, &rx, &ry, &wx, &wy, &mask) ||
        (mask & (Button1Mask | Button2Mask | Button3Mask)))
        return;
    if (DRAG.mode == DRAG_MOVE && SNAP && DRAG.c)
        snap(DRAG.c, rx, ry);
    char why[64];
    snprintf(why, sizeof why, "no button held (pointer %#x, seen while waiting)", mask);
    end_drag(0, CurrentTime, why);
}

/* ---- the bars' "intelligent" hiding: is a window lying over one? ----
 * each slynxbar (up to 4) says how thick its strip is and at which edge (_SLYNX_BAR_ZONE on the
 * root for bar 1, _SLYNX_BAR_ZONE2 … 4 for the others: thickness, edge 0 bottom 1 top 2 left
 * 3 right; 0 or none when it doesn't ask); we say whether a window shown on this workspace reaches
 * into that strip (_SLYNX_BAR_COVERED, …2 … 4), only when that changes. Worked out from what we
 * know anyway, when the events are done: nothing asked of X, nothing polled. */
#define MAX_BARS 4
static Atom BAR_ZONE_ATOM[MAX_BARS], BAR_COVERED_ATOM[MAX_BARS];
static long BAR_ZONE[MAX_BARS], BAR_EDGE[MAX_BARS];
static int BAR_COVERED[MAX_BARS] = { -1, -1, -1, -1 };

static void bar_atoms(void)
{
    for (int i = 0; i < MAX_BARS; i++) {
        char z[40], c[40];
        snprintf(z, sizeof z, i ? "_SLYNX_BAR_ZONE%d" : "_SLYNX_BAR_ZONE", i + 1);
        snprintf(c, sizeof c, i ? "_SLYNX_BAR_COVERED%d" : "_SLYNX_BAR_COVERED", i + 1);
        BAR_ZONE_ATOM[i] = XInternAtom(D, z, False);
        BAR_COVERED_ATOM[i] = XInternAtom(D, c, False);
    }
}

static int bar_of_zone_atom(Atom a)
{
    for (int i = 0; i < MAX_BARS; i++)
        if (BAR_ZONE_ATOM[i] == a)
            return i;
    return -1;
}

static void read_bar_zone(int i)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    BAR_ZONE[i] = BAR_EDGE[i] = 0;
    if (XGetWindowProperty(D, ROOT, BAR_ZONE_ATOM[i], 0, 2, False, XA_CARDINAL, &type, &format, &n, &after,
                           &data) == Success && data && n >= 1 && format == 32) {
        BAR_ZONE[i] = ((long *) data)[0];
        BAR_EDGE[i] = n >= 2 ? ((long *) data)[1] : 0;    /* an older bar: at the bottom */
    }
    if (data)
        XFree(data);
}

static void bar_cover_check(void)
{
    const XRectangle *m = &MON[MON_MAIN];   /* the bars are on the main monitor */
    for (int i = 0; i < MAX_BARS; i++) {
        int covered = 0;
        long z = BAR_ZONE[i];
        int bx = m->x, by = m->y, bw = m->width, bh = m->height;     /* the strip the bar may take */
        switch (BAR_EDGE[i]) {
        case 1:  bh = (int) z;                              break;     /* top */
        case 2:  bw = (int) z;                              break;     /* left */
        case 3:  bx = m->x + m->width - (int) z, bw = (int) z; break;  /* right */
        default: by = m->y + m->height - (int) z, bh = (int) z; break; /* bottom */
        }
        if (z > 0)
            for (Client *c = CLIENTS; c && !covered; c = c->next) {
                if (!on_this_desk(c) || c->minimized || c->away)
                    continue;
                covered = c->x < bx + bw && c->x + c->w > bx && c->y < by + bh && c->y + c->h > by;
            }
        if (covered == BAR_COVERED[i])
            continue;
        BAR_COVERED[i] = covered;
        long v = covered;
        XChangeProperty(D, ROOT, BAR_COVERED_ATOM[i], XA_CARDINAL, 32, PropModeReplace, (unsigned char *) &v, 1);
    }
}

/* the monitors changed (xrandr, one plugged in or out): read again. A window left on none comes to
 * the main one, a zone on a monitor gone to the same zone there; maximised, fullscreen and zoned
 * ones fit their monitor anew */
static int RR_EV;                       /* XRandR's first event number, 0: none */

/* a place kept for later (its own size behind maximised, before a zone or a half) whose middle
 * is on no monitor now: the middle of the main one instead */
static void kept_onto_main(int *x, int *y, int w, int h)
{
    if (w <= 0 || h <= 0)
        return;
    int cx = *x + w / 2, cy = *y + h / 2;
    for (int i = 0; i < N_MON; i++)
        if (cx >= MON[i].x && cx < MON[i].x + MON[i].width && cy >= MON[i].y && cy < MON[i].y + MON[i].height)
            return;
    int ax, ay, aw, ah;
    mon_area(MON_MAIN, &ax, &ay, &aw, &ah);
    *x = ax + (aw - w) / 2, *y = ay + (ah - h) / 2;
}

/* a monitor moved (another one put left of it or above it: X counts from the top left again, the
 * main one gets new numbers): a window on it, and where it was kept before, moves the same way, so it
 * stays where you saw it. WAS: the monitors before; by their names */
static XRectangle WAS[MAX_MON];
static Atom WAS_NAME[MAX_MON];
static int N_WAS;

static void follow_monitor(int *x, int *y, int w, int h)
{
    int cx = *x + w / 2, cy = *y + h / 2;
    for (int i = 0; i < N_WAS; i++) {
        const XRectangle *o = &WAS[i];
        if (cx < o->x || cx >= o->x + o->width || cy < o->y || cy >= o->y + o->height)
            continue;
        for (int j = 0; j < N_MON; j++)
            if (WAS_NAME[i] && MON_NAME[j] == WAS_NAME[i]) {
                *x += MON[j].x - o->x;
                *y += MON[j].y - o->y;
                return;
            }
        return;                         /* its monitor is gone: kept_onto_main and the rest below */
    }
}

/* the screens' colour temperature, if one is set (lib/temperature.c); neutral: their tables stay as they are */
static void temperature_again(void)
{
    if (sx_temperature() < SX_KELVIN_NEUTRAL)
        sx_temperature_show(D, sx_temperature());
}

static void mons_changed(void)
{
    N_WAS = N_MON;
    memcpy(WAS, MON, sizeof WAS);
    memcpy(WAS_NAME, MON_NAME, sizeof WAS_NAME);
    mons_read();
    for (Client *c = CLIENTS; c; c = c->next) {
        int ox = c->x, oy = c->y;
        follow_monitor(&c->x, &c->y, c->w, c->h);
        follow_monitor(&c->sx, &c->sy, c->sw, c->sh);
        follow_monitor(&c->zx, &c->zy, c->zw, c->zh);
        follow_monitor(&c->ux, &c->uy, c->uw, c->uh);
        if ((c->x != ox || c->y != oy) && !c->fullscreen && !c->maximized && c->zone < 0) {
            apply_geometry(c);          /* moved with its monitor */
            update_round(c);
        }
        kept_onto_main(&c->sx, &c->sy, c->sw, c->sh);
        kept_onto_main(&c->zx, &c->zy, c->zw, c->zh);
        kept_onto_main(&c->ux, &c->uy, c->uw, c->uh);
        if (c->zone >= 0 && c->zone / TILE_MAX_ZONES >= N_MON)
            zone_join(c, ZONE_ID(MON_MAIN, ZONE_OF(c->zone)));
        int cx = c->x + c->w / 2, cy = c->y + c->h / 2, on = 0;
        for (int i = 0; i < N_MON; i++)
            on |= cx >= MON[i].x && cx < MON[i].x + MON[i].width && cy >= MON[i].y && cy < MON[i].y + MON[i].height;
        if (c->fullscreen) {
            const XRectangle *r = &MON[on ? mon_of(c) : MON_MAIN];
            c->x = r->x, c->y = r->y, c->w = r->width, c->h = r->height;
            apply_geometry(c);
        } else if (!on && !c->maximized && c->zone < 0) {
            int ax, ay, aw, ah;
            mon_area(MON_MAIN, &ax, &ay, &aw, &ah);
            c->x = ax + (aw - c->w) / 2, c->y = ay + (ah - c->h) / 2;
            if (c->tiled)               /* a half: the main monitor's */
                c->x = c->tiled == 2 ? ax + aw - aw / 2 : ax, c->y = ay, c->w = aw / 2, c->h = ah;
            apply_geometry(c);
            update_round(c);
        }
    }
    publish_workarea();
    refit_maximized();                  /* maximised ones and zones, on their monitor */
}

/* wait for the next X event, or a SIGHUP. When nothing is waiting, the compositor draws a
 * frame (if something changed): all events first, then the picture. */
static void next_event(XEvent *ev)
{
    while (!XPending(D)) {
        drag_check();
        if (edge_ms_left() == 0)
            edge_due();
        if (XPending(D))
            break;
        if (RESTART)
            restart();
        if (REDRAW) {
            REDRAW = 0;
            comp_redraw_all();
        }
        bar_cover_check();
        comp_paint();
        if (XPending(D))        /* this also sends what comp_paint asked X for */
            break;
        media_tick();
        fd_set rd;
        FD_ZERO(&rd);
        FD_SET(ConnectionNumber(D), &rd);
        int mfd = media_fd(), top = ConnectionNumber(D);
        if (mfd >= 0) {
            FD_SET(mfd, &rd);
            if (mfd > top)
                top = mfd;
        }
        int ms = comp_timeout_ms(), mms = media_timeout_ms(), pms = plug_timeout_ms(), dms = devices_timeout_ms();
        if (mms >= 0 && (ms < 0 || mms < ms))
            ms = mms;
        if (pms == 0) {                 /* a monitor plugged in or out: set them now */
            plug_tick();
            continue;
        }
        if (pms > 0 && (ms < 0 || pms < ms))
            ms = pms;
        if (dms == 0) {                 /* a keyboard, mouse or touchpad came: your settings for it */
            devices_tick();
            continue;
        }
        if (dms > 0 && (ms < 0 || dms < ms))
            ms = dms;
        long show = show_ms_left();     /* the slideshow: the next pictures when their time comes */
        if (show == 0) {
            show_next_due();
            paint_desktop();
            continue;
        }
        if (show > 0 && (ms < 0 || show < ms))
            ms = (int) show;
        if (SW.active && !SW.shown) {   /* Alt+Tab held: the strip when its time comes */
            long left = sw_ms_left();
            if (left <= 0) {
                sw_show();
                continue;
            }
            if (ms < 0 || left < ms)
                ms = (int) left;
        }
        if (DRAG.mode && (ms < 0 || ms > 250))     /* a drag: looked at again within 250 ms */
            ms = 250;
        long held = edge_ms_left();     /* held at an edge: the next workspace when its time comes */
        if (held >= 0 && held < ms)
            ms = (int) held;
        struct timeval tv = { ms / 1000, (ms % 1000) * 1000 };
        if (select(top + 1, &rd, NULL, NULL, ms < 0 ? NULL : &tv) > 0 && mfd >= 0 && FD_ISSET(mfd, &rd))
            media_ready();              /* a signal wakes it too */
    }
    XNextEvent(D, ev);
}

/* a window's WM_STATE (ICCCM): NormalState, IconicState, or -1 when it has none */
static long wm_state(Window w)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long st = -1;
    if (XGetWindowProperty(D, w, AT[WM_STATE], 0, 2, False, AT[WM_STATE], &type, &format, &n, &after, &data) ==
            Success && data && n >= 1 && format == 32)
        st = *(long *) data;
    if (data)
        XFree(data);
    return st;
}

/* the pointers as slynxsys has them; again when that changed: everything that shows one gets the new one */
static void pointers(void)
{
    static const unsigned SHAPES[9] = { XC_top_left_corner, XC_top_side, XC_top_right_corner, XC_left_side,
                                        XC_bottom_right_corner, XC_right_side, XC_bottom_left_corner,
                                        XC_bottom_side, XC_bottom_right_corner };
    char theme[80];
    int size;
    Cursor old[11] = { CUR_NORMAL, CUR_MOVE };
    memcpy(old + 2, CUR_SIZE, sizeof CUR_SIZE);
    sx_pointer_get(theme, sizeof theme, &size);
    sx_pointer_fill(theme, sizeof theme, &size);
    if (*theme || old[0])                       /* nothing chosen, at the start: X's own, untouched */
        sx_pointer_use(D, theme, size);
    CUR_NORMAL = XCreateFontCursor(D, XC_left_ptr);
    CUR_MOVE = XCreateFontCursor(D, XC_fleur);
    for (int i = 0; i < 9; i++)
        CUR_SIZE[i] = XCreateFontCursor(D, SHAPES[i]);
    XDefineCursor(D, ROOT, CUR_NORMAL);
    for (Client *c = CLIENTS; c; c = c->next) {
        XDefineCursor(D, c->frame, CUR_NORMAL);
        XDefineCursor(D, c->grip, CUR_SIZE[8]);
    }
    for (int i = 0; i < 11; i++)
        if (old[i])
            XFreeCursor(D, old[i]);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynx-wm"))
        return 0;
    srand((unsigned) time(NULL) ^ (unsigned) getpid());   /* the slideshow's pictures: another order each login */
    if (argc > 1 && !strcmp(argv[1], "--version")) {   /* which slynx: for a bug report */
        char v[512];
        sx_version_text(v, sizeof v);
        fputs(v, stdout);
        return 0;
    }
    A = sx_open();
    if (!A)
        return 1;
    D = A->dpy;
    ROOT = A->root;
    signal(SIGCHLD, SIG_IGN);           /* programs we start are not our children to wait for */
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;                               /* the session's helpers that ended before that: gone too */
    note_self();
    TOUCH = sx_setting_bool("touch", "mode", 0);   /* before the first frame: its sizes */
    SNAP = sx_setting_bool("touch", "snap", 0);
    find_menu();
    struct sigaction sa = { .sa_handler = on_hup };   /* no SA_RESTART: select must wake up */
    sigemptyset(&sa.sa_mask);
    sigaction(SIGHUP, &sa, NULL);
    struct sigaction su = { .sa_handler = on_usr1 };
    sigemptyset(&su.sa_mask);
    sigaction(SIGUSR1, &su, NULL);

    /* become the window manager, if nobody else is */
    XSetErrorHandler(on_error_start);
    XSelectInput(D, ROOT, SubstructureRedirectMask | SubstructureNotifyMask | StructureNotifyMask | ButtonPressMask |
                          PropertyChangeMask);
    XSync(D, False);
    if (OTHER_WM) {
        fprintf(stderr, "slynx-wm: another window manager is running on this display.\n"
                        "To try slynx-wm next to your desktop: Xephyr :2 & DISPLAY=:2 slynx-wm\n");
        return 1;
    }
    XSetErrorHandler(on_error);
    mons_read();                        /* the monitors, and word when they change */
    {
        int er;
        if (!XRRQueryExtension(D, &RR_EV, &er))
            RR_EV = 0;
        plug_start(D, RR_EV);           /* the screen changing, and a monitor plugged in or out */
    }
    devices_start(A);                   /* a keyboard, mouse or touchpad plugged in */

    for (int i = 0; i < N_ATOMS; i++)
        AT[i] = XInternAtom(D, ATOM_NAMES[i], False);
    pointers();

    /* say who we are (EWMH): a small hidden window carries our name */
    Window check = XCreateSimpleWindow(D, ROOT, -1, -1, 1, 1, 0, 0, 0);
    XChangeProperty(D, ROOT, AT[NET_CHECK], XA_WINDOW, 32, PropModeReplace, (unsigned char *) &check, 1);
    XChangeProperty(D, check, AT[NET_CHECK], XA_WINDOW, 32, PropModeReplace, (unsigned char *) &check, 1);
    XChangeProperty(D, check, AT[NET_WM_NAME], AT[UTF8], 8, PropModeReplace, (unsigned char *) "slynx", 5);
    Atom supported[] = { AT[NET_SUPPORTED], AT[NET_CHECK], AT[NET_WM_NAME], AT[NET_ACTIVE], AT[NET_CLIENT_LIST],
                         AT[NET_STATE], AT[NET_FULLSCREEN], AT[NET_MAX_V], AT[NET_MAX_H], AT[NET_TYPE],
                         AT[NET_CLOSE], AT[NET_EXTENTS], AT[NET_STRUT], AT[NET_STRUT_PARTIAL],
                         AT[NET_WORKAREA], AT[NET_N_DESKTOPS], AT[NET_CUR_DESKTOP], AT[NET_WM_DESKTOP],
                         AT[NET_DESKTOP_NAMES], AT[NET_HIDDEN], AT[NET_ABOVE], AT[NET_MODAL],
                         AT[NET_SKIP_TASKBAR], AT[NET_SKIP_PAGER], AT[NET_STICKY], AT[NET_BELOW],
                         XInternAtom(D, "_NET_WM_MOVERESIZE", False) };
    XChangeProperty(D, ROOT, AT[NET_SUPPORTED], XA_ATOM, 32, PropModeReplace, (unsigned char *) supported,
                    sizeof supported / sizeof supported[0]);
    publish_workarea();
    {                                   /* after a restart: the workspace you were on (still on the root) */
        Atom type;
        int fmt;
        unsigned long nn, after;
        unsigned char *cur = NULL;
        if (XGetWindowProperty(D, ROOT, AT[NET_CUR_DESKTOP], 0, 1, False, XA_CARDINAL, &type, &fmt, &nn, &after,
                               &cur) == Success && cur) {
            if (nn == 1 && *(long *) cur >= 0 && *(long *) cur < MAX_DESKS)
                CUR_DESK = (int) *(long *) cur;
            XFree(cur);
        }
    }
    read_n_desks();                     /* before the windows there are are taken in (fewer: the last) */
    tiling_load(A);                      /* the workspaces' templates, too */
    grab_keys();
    load_keys();
    media_start(A);
    bar_atoms();
    PREVIEW_FX_ATOM = XInternAtom(D, "_SLYNX_PREVIEW_EFFECTS", False);
    for (int i = 0; i < MAX_BARS; i++)
        read_bar_zone(i);

    /* the compositor first, so it knows every window from the start */
    comp_start(D, A->screen, desktop_color().color);
    comp_allow_direct(fs_setting("fullscreen-direct"));
    slow_setting();
    comp_round_query(wants_round);
    comp_client_query(client_of);
    comp_set_radius(sx_line_px(A, A->theme.radius));
    effects_now();
    border_to_comp();
    paint_desktop();                    /* after: the compositor takes the picture */
    bridge_xsettings_start(A);          /* GTK programs follow the theme live (unless another desktop's manager runs) */
    bridge_all(A);

    /* windows that were already there (after a restart, all of them: X shows every window again
     * when a window manager goes). One that was minimised says so in its WM_STATE (Iconic): it
     * stays minimised, not shown empty. */
    Window r, p, *kids;
    unsigned n;
    if (XQueryTree(D, ROOT, &r, &p, &kids, &n)) {
        for (unsigned i = 0; i < n; i++) {
            XWindowAttributes wa;
            if (!XGetWindowAttributes(D, kids[i], &wa) || wa.override_redirect || wa.class == InputOnly)
                continue;               /* nothing to see: never a frame round it */
            long state = wm_state(kids[i]);
            if (wa.map_state != IsViewable && state != IconicState)
                continue;
            manage(kids[i]);
            Client *c = find(kids[i]);
            if (c && state == IconicState)
                minimize(c);
        }
        /* every window is back on its own workspace: only the one you were on is shown */
        show_desk();
        Client *f = NULL;
        for (Client *c = CLIENTS; c && !f; c = c->next)
            if (on_this_desk(c) && !c->minimized && !c->behind)
                f = c;
        FOCUS = NULL;
        focus(f);
        XFree(kids);
    }
    effects_now();                      /* a slynxsys trying effects out, found just now */
    temperature_again();
    tiling_autostart();                 /* the zones' programs, once per X session */
    start_handle();                     /* touch mode: its handle (slynxhandle; nothing when it's off) */

    for (;;) {
        XEvent ev;
        next_event(&ev);
        comp_event(&ev);
        Client *c;
        if (plug_event(&ev) || devices_event(&ev))
            continue;
        if (RR_EV && ev.type == RR_EV + RRScreenChangeNotify) {
            XRRUpdateConfiguration(&ev);
            mons_changed();
            temperature_again();        /* a screen switched on has its own table */
            paint_desktop();            /* a picture per monitor: where they are now */
            continue;
        }
        switch (ev.type) {
        case MapRequest:
            if ((c = find(ev.xmaprequest.window)))
                XMapWindow(D, c->win);
            else
                manage(ev.xmaprequest.window);
            break;
        case UnmapNotify:
            remove_dock(ev.xunmap.window);
            c = find(ev.xunmap.window);
            if (c && c->win == ev.xunmap.window) {
                if (c->ignore_unmap > 0)
                    c->ignore_unmap--;
                else
                    unmanage(c, 0);
            }
            break;
        case DestroyNotify:
            remove_dock(ev.xdestroywindow.window);
            c = find(ev.xdestroywindow.window);
            if (c && c->win == ev.xdestroywindow.window)
                unmanage(c, 1);
            break;
        case ConfigureNotify:
            if (ev.xconfigure.window == ROOT) {
                mons_changed();         /* the screen changed size (xrandr): its monitors anew */
                paint_desktop();        /* and a desktop to fit */
            }
            break;
        case ConfigureRequest:
            on_configure_request(&ev.xconfigurerequest);
            break;
        case PropertyNotify:
            if (sx_theme_event(A, &ev)) {
                theme_saved();
                break;
            }
            char prog[64];
            if (sx_settings_event(A, &ev, prog, sizeof prog)) {   /* its own saved: fullscreen */
                if (!strcmp(prog, "touch")) {
                    TOUCH = sx_setting_bool("touch", "mode", 0);
                    SNAP = sx_setting_bool("touch", "snap", 0);
                    theme_saved();          /* titles, buttons and the resize edge: their sizes */
                    start_handle();         /* touch mode on: its handle (it leaves itself when off) */
                }
                if (!strcmp(prog, "temperature"))
                    sx_temperature_show(D, sx_temperature());
                if (!strcmp(prog, "input")) {   /* another pointer, or another size */
                    pointers();
                    bridge_xsettings_update(A);
                }
                if (!strcmp(prog, "keys"))
                    load_keys();            /* slynxsys → Keys saved */
                if (!strcmp(prog, SX_PROGRAM_ICONS))
                    for (c = CLIENTS; c; c = c->next) {     /* "Change icon…": the title bars */
                        read_icon(c);
                        draw_frame(c);
                    }
                if (!strcmp(prog, "wm")) {
                    comp_allow_direct(fs_setting("fullscreen-direct"));
                    slow_setting();
                    max_title_setting();
                    budgets();          /* the frame rate limit switched or changed */
                    read_n_desks();
                    tiling_saved();     /* the workspaces' templates */
                    monitor_pictures_check();
                }
                break;
            }
            if ((ev.xproperty.atom == AT[NET_STRUT] || ev.xproperty.atom == AT[NET_STRUT_PARTIAL]) &&
                dock_index(ev.xproperty.window) >= 0) {
                read_strut(dock_index(ev.xproperty.window));
                publish_workarea();
                refit_maximized();
                break;
            }
            if (ev.xproperty.window == ROOT && bar_of_zone_atom(ev.xproperty.atom) >= 0) {
                read_bar_zone(bar_of_zone_atom(ev.xproperty.atom));
                break;
            }
            if ((c = find(ev.xproperty.window)) && c->win == ev.xproperty.window) {
                if (ev.xproperty.atom == AT[NET_TYPE] && window_type(c->win) == AT[NET_TYPE_DOCK]) {
                    /* it said "a dock" only after we framed it (a bar that names itself late): the
                     * frame goes, it's a dock like any other */
                    Window w = c->win;
                    unmanage(c, 0);     /* back on the root; mapped stays mapped, hidden hidden */
                    add_dock(w);
                    break;
                }
                if (ev.xproperty.atom == PREVIEW_FX_ATOM) {
                    read_fx_note(c);    /* slynxsys trying shadows / fades out, or done */
                    effects_now();
                } else if (ev.xproperty.atom == XA_WM_NAME || ev.xproperty.atom == AT[NET_WM_NAME]) {
                    read_title(c);
                    draw_frame(c);
                } else if (ev.xproperty.atom == AT[NET_WM_ICON]) {
                    read_icon(c);
                    draw_frame(c);
                } else if (ev.xproperty.atom == AT[MOTIF_HINTS]) {
                    frame_again(c);
                } else if (ev.xproperty.atom == XA_WM_TRANSIENT_FOR) {
                    read_owner(c);  /* said only after it was shown: over its program from now on */
                    if (FOCUS == c)
                        raise_client(c);
                } else if (ev.xproperty.atom == XA_WM_NORMAL_HINTS || ev.xproperty.atom == XA_WM_HINTS ||
                           ev.xproperty.atom == AT[WM_PROTOCOLS]) {
                    read_hints(c);
                }
            }
            break;
        case Expose:
            if (ev.xexpose.count == 0 && (c = find(ev.xexpose.window)) && ev.xexpose.window == c->frame)
                draw_frame(c);
            break;
        case ButtonPress:
            on_button_press(&ev.xbutton);
            break;
        case ButtonRelease:
            on_button_release(&ev.xbutton);
            break;
        case MotionNotify:
            on_motion(&ev.xmotion);
            break;
        case EnterNotify:               /* into a grip, moving or not: the arrow for where it is */
            if ((c = find(ev.xcrossing.window)) && ev.xcrossing.window == c->grip && !DRAG.mode)
                XDefineCursor(D, c->grip, cursor_for(edges_at(c, ev.xcrossing.x_root, ev.xcrossing.y_root)));
            break;
        case LeaveNotify:
            if ((c = find(ev.xcrossing.window)) && ev.xcrossing.window == c->frame && c->hot && !c->down) {
                c->hot = 0;
                draw_frame(c);
            }
            break;
        case ClientMessage:
            if (!media_message(&ev.xclient))
                on_client_message(&ev.xclient);
            break;
        case KeyPress:
            on_key(&ev.xkey);
            break;
        case KeyRelease:
            on_key_release(&ev.xkey);
            break;
        }
    }
}
