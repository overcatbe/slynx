/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxbar: a bar at an edge of the screen, for who wants one (slynx doesn't need it: slynxcontrol
 * on the Super key has it all). Up to four, each its own process: slynxbar --bar N (1 … 4; none: 1).
 * They are all alike; bar 1 is only the one that is there from the start. Their settings, all in
 * slynxsys → Programs → slynxbar: ~/.config/slynx/bar (bar 1), bar2, bar3, bar4:
 *
 *   show = yes          the bar (bar 1: yes unless set; 2 … 4: no unless set)
 *   edge = bottom       bottom, top, left or right (left and right: a standing bar)
 *   size-pt = 0         how thick, in pt (its height, or its width standing); 0: as the
 *                       font asks
 *   autohide = yes      hidden until the mouse comes to its edge (5 px), gone again when it
 *                       leaves; it keeps no room then. "no": always there, and maximised windows
 *                       keep clear of it (_NET_WM_STRUT_PARTIAL, slynx-wm keeps it free). "smart":
 *                       there while no window lies over it, else as "yes" (slynx-wm tells us:
 *                       _SLYNX_BAR_ZONE / _SLYNX_BAR_COVERED, with the bar's number after them from
 *                       bar 2 on); it keeps no room either
 *   menu, launchers, windows, tray = yes            each shown or not
 *   workspaces, network, sound, clipboard = yes     each shown or not
 *   clock = date        "time" (14:05), "date" (Fri 27 Nov  14:05, as the locale writes it), "none"
 *   clock-seconds = on  14:05:09, with either (before: clock = seconds, the date and seconds)
 *
 * Changing the edge or the size starts the bar anew (every icon at its new size).
 *
 * Left to right (standing: top to bottom): the S (slynxnav's menu: programs, slynxsys, lock, log out, restart, shut down),
 * the programs pinned to slynxcontrol, the open windows of this workspace (a click brings one to
 * the front, a click on the one in front minimises it); on the right the tray, the
 * workspaces' numbers, the network (a lock on it while a VPN is up; right click: the VPNs, on or
 * off), the sound (the wheel louder, quieter; middle click mute), slynxclip's clipboard (a click:
 * its history), the keyboard layout (a click: the active ones, to pick; Desktop → Input sets them)
 * and the date and time. The status is told, never asked again and again (status.c).
 * Not over a fullscreen game. */
#define _GNU_SOURCE
#include "slynx.h"
#include "nav.h"
#include "launchers.h"
#include "layout.h"
#include "tray.h"
#include "status.h"
#include "music.h"
#include <X11/XF86keysym.h>
#include "net.h"
#include "bt.h"                         /* Bluetooth: slynxsys's own BlueZ code (apps/slynxsys/bt.c) */
#include "power.h"                      /* the battery (apps/power/battery.c, slynx-power's) */
#include <math.h>
#include <stdint.h>
#include <X11/Xatom.h>
#include <X11/XKBlib.h>
#include <signal.h>
#include <strings.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define MAX_TASKS 50                     /* open windows on one bar */
#define MAX_PINS 50                     /* launchers and drawers on one bar (past it: not shown; SCerovec had more than 32) */
#define EDGE 5                          /* px from the bottom that bring it up */
#define POLL_MS 200                     /* the mouse, for hiding (200 ms is fine) */

typedef struct {
    SxWidget base;
    SxImage *img;
    char letter[2];
    char text[160];
    int kind;                           /* K_* */
    int index;
    int active, minimized;
    int hot_x, on_x_press;              /* a window's ×: the mouse on it, pressed on it */
    int pressed_button;                 /* which one went down (a release doesn't say) */
    int count;                          /* a grouped window button: how many windows it stands for; a workspace: has it any */
    int ws;                             /* a window button: its workspace when it is another one, else -1 */
} Cell;

enum { K_S, K_PIN, K_TASK, K_TRAY, K_DESK, K_NET, K_SND, K_CLIP, K_DRAWER, K_CLOCK, K_MORE, K_BAT, K_KBD, K_MUSIC, K_OSK, K_BT,
       K_LOCKS, K_TEMP, K_QUIET };
enum { HIDE_NEVER, HIDE_MOUSE, HIDE_SMART };
enum { E_BOTTOM, E_TOP, E_LEFT, E_RIGHT };
#define MAX_DESKS 8
#define MAX_BARS 4

static struct {
    SxApp *a;
    SxWindow *win;
    int n;                              /* which bar: 1 … MAX_BARS */
    char prog[8];                       /* its settings: "bar", "bar2" … */
    int edge, size;                     /* E_*; how thick (pixels here), 0: as the font asks */
    int opacity;                        /* its background, 0 … 100 %: below 100 a see-through window (0: only what is on it) */
    int full;                           /* the whole length of its edge (bar 1 at first); else as long as
                                         * its items, centred on its edge, like a dock */
    int len;                            /* its length along the edge now */
    int bx, by, bw, bh;                 /* where it is on the screen (place) */
    int mx, my, mw, mh;                 /* the monitor it's on: the main one (main_monitor) */
    int show, hide, up;                 /* hide: HIDE_NEVER, HIDE_MOUSE, HIDE_SMART */
    int covered;                        /* slynx-wm: a window lies over our strip */
    LayoutEnt ent[LAYOUT_MAX];          /* what it shows, in its order (layout.c) */
    int sep[LAYOUT_MAX], n_sep;         /* where the separators are, along the bar */
    int n_ent;
    int sh_s, sh_tasks, sh_tray;        /* … so each is on it or not */
    int sh_desks, sh_net, sh_snd, sh_clip, sh_clock, sh_bat, sh_kbd, sh_music, sh_osk, sh_bt, sh_locks, sh_temp, sh_quiet;
    int grouping;                       /* the windows: one button per program */
    int music_buttons;                  /* the music: ⏮ ⏯ ⏹ ⏭ on the bar, beside its title */
    int music_width;                    /* its title's room: 0 none (the icon only), 1 narrow, 2 normal, 3 wide */
    int music_scroll;                   /* a title that doesn't fit runs through while it plays */
    int music_scrolling;                /* it does now: the timer keeps going */
    int desk_flyout;                    /* the mouse resting on a workspace's number: its windows, small */
    int all_desks;                      /* every bar: the other workspaces' windows too (bar 1's file) */
    char clock_mode[16];                /* time, date, none */
    int clock_secs;                     /* with seconds */
    char clock_fmt[64];                 /* lying: its strftime format now */
    int clock_timer;
    SxWidget *clock2;                   /* standing: the date under the time */
    int hours12;                        /* slynxsys → Programs → slynxcal: 12 hours (2:05 PM) */
    SxProgram **apps;
    int n_apps;
    Cell *s;
    Cell *pin[MAX_PINS];                /* launchers and drawers */
    SxProgram *pin_app[MAX_PINS];       /* a launcher's program; a drawer's face */
    int pin_ent[MAX_PINS];              /* its entry in ent */
    int n_pins;
    Cell *task[MAX_TASKS];
    Window task_win[MAX_TASKS];         /* grouped: the program's first window */
    char task_class[MAX_TASKS][64];     /* its program (WM_CLASS), for grouping */
    int n_tasks;
    /* when they don't all fit: the launchers and drawers shown (in their order, the rest behind a »),
     * the window buttons shown (the rest behind their own »), and the programs whose windows were
     * grouped for room (the Group switch off; gone again once there is room) */
    Cell *more_pins, *more_tasks;
    int pin_shown, task_shown;
    char auto_cls[MAX_TASKS][64];
    int n_auto;
    char win_cls[MAX_TASKS * 2][64];    /* every window on this workspace: its program, ungrouped */
    int n_wins;
    Cell *desk[MAX_DESKS];              /* the workspaces, when there are more than one */
    int n_desks, cur_desk;              /* n_desks: the numbers shown (0 without the widget) */
    int n_ws;                           /* how many workspaces there are: which windows are here, on every bar */
    Cell *tray[MAX_TRAY];
    TrayItem tray_items[MAX_TRAY];
    int n_tray;
    SxWidget *clock;
    Cell *clock_hit;             /* over the clock: a click opens slynxcal, a right click its settings */
    Cell *net, *snd, *clip;             /* the status, drawn by us (status.c tells what) */
    Cell *temp;                         /* the screens' colour temperature */
    Cell *quiet;                        /* the bell: do not disturb */
    int quiet_timer;
    Cell *osk;                          /* slynxkbd's button: the on-screen keyboard, shown or hidden */
    Cell *bat;                          /* the battery (shown only where there is one) */
    Cell *kbd;                          /* the keyboard layout: the active one's name */
    Cell *music;                        /* the music playing: its icon and "artist – title" */
    Cell *bt;                           /* Bluetooth (shown only while there is an adapter) */
    Cell *locks;                        /* Caps Lock and Num Lock, lit or dim (a bar entry you add) */
    unsigned locked, num_mask;          /* XKB's locked modifiers now; which one is Num Lock */
    int bt_on;                          /* BlueZ followed (only with the widget on this bar): 1, -1 no system bus */
    BtAdapter bt_ad;                    /* as BlueZ said last */
    BtDev bt_dev[BT_MAX];
    int bt_n;
    Window music_win;                   /* holds _SLYNX_MUSIC: slynxbar --music and the media keys come to it */
    int xkb_event;                      /* XKB's event number (0: no XKB) */
    char kbd_name[4][256];              /* the active layouts, whole (they go to setxkbmap: never cut) */
    int n_kbd, kbd_group;
    Battery battery;                    /* as read last (every 10 s) */
    int has_battery;
    SxMenu *menu;                       /* the VPNs' or the clipboard's, freed when the next opens */
    int left_at;                        /* ms the pointer has been off the bar (autohide) */
    int menu_open;
} B;

static Atom atom(const char *n)
{
    return XInternAtom(B.a->dpy, n, False);
}

static int standing(void)
{
    return B.edge == E_LEFT || B.edge == E_RIGHT;
}

/* how thick the bar is: its height, or standing its width. Size set: exactly that
 * (15 pt at least), everything on it follows; 0: as the font asks */
#define MIN_BAR sx_pt_fixed(B.a, 15)
static int bar_h(void)
{
    if (B.size > 0)
        return B.size < MIN_BAR ? MIN_BAR : B.size;
    return sx_control_height(B.a) + 2 * sx_pt(B.a, 3);
}

/* the room round the cells, across the bar: a tenth of its thickness when its size is set */
static int bar_pad(void)
{
    if (B.size > 0) {
        int p = bar_h() / 10;
        return p < 1 ? 1 : p;
    }
    return sx_pt(B.a, 3);
}

/* a cell's side across the bar (the bar less its padding) */
static int cell_px(void)
{
    return bar_h() - 2 * bar_pad();
}

/* an icon in a cell: a fifth of the cell round it (the auto size: as before) */
static int icon_px(void)
{
    if (B.size > 0) {
        int c = cell_px(), m = c / 5 < 2 ? 2 : c / 5;
        return c - m;
    }
    return cell_px() - sx_pt(B.a, 6);
}

/* the text on the bar: the normal font where it fits, else the small one */
static XftFont *bar_font(void)
{
    return sx_font_height(B.a->font) + sx_pt(B.a, 1.5) <= cell_px() ? B.a->font : B.a->font_small;
}

static int clock_room(void);

/* a window's ×, at its right: the room it takes, none when the button is too narrow for it */
static int x_room(SxWidget *w)
{
    Cell *k = (Cell *) w;
    int r = sx_pt(B.a, 16.5);
    return k->kind == K_TASK && k->count <= 1 && w->w >= icon_px() + sx_pt(B.a, 6) + r ? r : 0;
}

/* the music's buttons on the bar (music-buttons): ⏮ ⏯ ⏹ ⏭ at the cell's right end, lying bars only */
#define MUSIC_BUTTONS 4
static const char *const MUSIC_DO[MUSIC_BUTTONS] = { "Previous", "PlayPause", "Stop", "Next" };

static int music_btn_w(void)
{
    return B.music_buttons && !standing() ? cell_px() * 3 / 4 : 0;
}

/* the scrolling title: drawn again 25 times a second while it runs, nothing when it doesn't */
static void music_scroll_tick(SxApp *a, void *data)
{
    (void) a;
    SxWidget *w = data;
    if (!B.music_scrolling)
        return;
    B.music_scrolling = 0;              /* the paint says again whether it still runs */
    sx_widget_redraw(w);
}

static int music_title_px(void)         /* the room for "artist – title": the width setting */
{
    static const int W[] = { 0, 90, 165, 240 };
    return sx_pt(B.a, W[B.music_width < 0 || B.music_width > 3 ? 2 : B.music_width]);
}

static int music_btn_at(SxWidget *w, int x)    /* 1 … 4 for a button under x (inside the widget), 0 none */
{
    int bw = music_btn_w(), x0 = w->w - MUSIC_BUTTONS * bw;
    return bw && x >= x0 && x < w->w ? 1 + (x - x0) / bw : 0;
}

static int music_btn_can(int b)         /* what the player followed says it can do */
{
    const MusicPlayer *p = music_player(music_current());
    if (!p)
        return 0;
    switch (b) {
    case 1:  return p->can_prev;
    case 2:  return p->can_play || p->can_pause;
    case 4:  return p->can_next;
    default: return 1;
    }
}

static void music_btn_paint(SxWidget *w, SxCanvas *c, int hot)
{
    SxApp *a = B.a;
    SxTheme *t = &a->theme;
    const MusicPlayer *p = music_player(music_current());
    int bw = music_btn_w(), x0 = w->x + w->w - MUSIC_BUTTONS * bw;
    double s = icon_px() * 0.28, cy = w->y + w->h / 2.0;
    for (int b = 1; b <= MUSIC_BUTTONS; b++) {
        int bx = x0 + (b - 1) * bw, can = music_btn_can(b);
        if (hot == b && can) {
            XftColor h;
            sx_color_mix(a, &t->surface, &t->fg, t->hover * 2, &h);
            sx_rrect(c, &h, bx + 1, w->y + (w->h - bw) / 2 + 1, bw - 2, bw - 2, sx_line_px(a, t->radius));
        }
        const XftColor *col = can ? &t->fg : &t->dim;
        double cx = bx + bw / 2.0, bar = s * 0.35 > 1 ? s * 0.35 : 1;
        switch (b) {
        case 1:                         /* ⏮ a bar, a triangle to the left */
            sx_fill(c, col, (int) (cx - s), (int) (cy - s), (int) bar, (int) (2 * s));
            sx_triangle(c, col, cx + s, cy - s, cx + s, cy + s, cx - s + bar, cy);
            break;
        case 2:                         /* ⏸ while it plays, else ▶ */
            if (p && p->state == MUSIC_PLAYING) {
                sx_fill(c, col, (int) (cx - s * 0.8), (int) (cy - s), (int) (s * 0.6), (int) (2 * s));
                sx_fill(c, col, (int) (cx + s * 0.2), (int) (cy - s), (int) (s * 0.6), (int) (2 * s));
            } else {
                sx_triangle(c, col, cx - s * 0.7, cy - s, cx - s * 0.7, cy + s, cx + s, cy);
            }
            break;
        case 3:                         /* ⏹ */
            sx_fill(c, col, (int) (cx - s * 0.85), (int) (cy - s * 0.85), (int) (1.7 * s), (int) (1.7 * s));
            break;
        default:                        /* ⏭ a triangle to the right, a bar */
            sx_triangle(c, col, cx - s, cy - s, cx - s, cy + s, cx + s - bar, cy);
            sx_fill(c, col, (int) (cx + s - bar), (int) (cy - s), (int) bar, (int) (2 * s));
            break;
        }
    }
}

static int on_x(SxWidget *w, int x)     /* x inside the widget */
{
    int r = x_room(w);
    return r && x >= w->w - r && x < w->w;
}


/* ---- the settings ---- */
/* read at the start and when slynxsys says it saved them (on_settings), not looked at in between */

static void conf_read(void)
{
    const char *P = B.prog;
    B.show = sx_setting_bool(P, "show", B.n == 1);
    const char *e = sx_setting_get(P, "edge");
    B.edge = !e ? E_BOTTOM : !strcmp(e, "top") ? E_TOP : !strcmp(e, "left") ? E_LEFT
           : !strcmp(e, "right") ? E_RIGHT : E_BOTTOM;
    int pt = sx_setting_int(P, "size-pt", -1, -1, 150);
    if (pt < 0 && (pt = sx_setting_int(P, "size", 0, 0, 200)) > 0) {
        pt = (int) lround(pt * 0.75 / B.a->scale);  /* px until 0.5.4: as thick as it was, in pt from now on */
        char v[16];
        snprintf(v, sizeof v, "%d", pt);
        sx_setting_put(P, "size-pt", v);
        sx_setting_remove(P, "size");
        sx_settings_save(B.a, P);
    }
    B.size = sx_pt_fixed(B.a, pt);
    B.full = sx_setting_bool(P, "full", B.n == 1);
    B.opacity = sx_setting_int(P, "opacity", 100, 0, 100);
    const char *h = sx_setting_get(P, "autohide");
    B.hide = h && !strcasecmp(h, "smart") ? HIDE_SMART : sx_setting_bool(P, "autohide", 1) ? HIDE_MOUSE : HIDE_NEVER;
    /* what is on it: its layout (no layout line yet: one from the older switches, layout.c) */
    B.n_ent = layout_read(P, B.n, B.ent, LAYOUT_MAX);
    int has[L_KINDS] = { 0 };
    for (int i = 0; i < B.n_ent; i++)
        has[B.ent[i].kind] = 1;
    B.sh_s = has[L_MENU];
    B.sh_tasks = has[L_WINDOWS];
    B.sh_tray = has[L_TRAY];
    B.sh_desks = has[L_DESKS];
    B.sh_net = has[L_NET];
    B.sh_snd = has[L_SND];
    B.sh_clip = has[L_CLIP];
    B.sh_bat = has[L_BAT];
    B.sh_kbd = has[L_KBD];
    B.sh_music = has[L_MUSIC];
    B.sh_osk = has[L_OSK];
    B.sh_bt = has[L_BT];
    B.sh_locks = has[L_LOCKS];
    B.sh_temp = has[L_TEMP];
    B.sh_quiet = has[L_QUIET];
    B.sh_clock = has[L_CLOCK];
    /* the widgets' settings: one for all bars, in bar 1's file (slynxsys → slynxbar → Widgets) */
    B.grouping = sx_setting_bool("bar", "group", 0);
    B.desk_flyout = sx_setting_bool("bar", "desk-flyout", 0);
    B.all_desks = sx_setting_bool("bar", "all-desks", 0);
    music_prefer(sx_setting_get("bar", "music-prefer"));    /* the music: this player whenever it is there */
    B.music_buttons = sx_setting_bool("bar", "music-buttons", 0);
    {
        const char *mw = sx_setting_get("bar", "music-width");
        B.music_width = mw && !strcmp(mw, "icon") ? 0 : mw && !strcmp(mw, "narrow") ? 1 : mw && !strcmp(mw, "wide") ? 3 : 2;
    }
    B.music_scroll = sx_setting_bool("bar", "music-scroll", 0);
    if (B.a)                            /* MPD: only with the widget on this bar, only with an address */
        music_mpd(B.a, B.sh_music ? sx_setting_get("bar", "mpd") : "off", sx_setting_get("bar", "music-editor"));
    B.hours12 = sx_hours12();
    const char *c = sx_setting_get("bar", "clock");
    snprintf(B.clock_mode, sizeof B.clock_mode, "%s",
             c && !strcmp(c, "time") ? c : "date");                        /* whether there is a clock: the layout says */
    B.clock_secs = (c && !strcmp(c, "seconds")) || sx_setting_bool("bar", "clock-seconds", 0);
}

/* ---- the status icons: slynx's own (tools/icons/draw.py, status/slynxbar-*), in the theme's
 * colours, whatever icon theme is chosen; loaded once per size, again when the theme changes ---- */
static struct {
    char name[48];
    int px;
    SxImage *im;
} ICON[64];
static int N_ICON;

static SxImage *status_icon(const char *name)
{
    int px = icon_px();
    for (int i = 0; i < N_ICON; i++)
        if (ICON[i].px == px && !strcmp(ICON[i].name, name))
            return ICON[i].im;
    SxImage *im = sx_icon_load_ours(B.a, name, px);
    if (N_ICON < (int) (sizeof ICON / sizeof ICON[0])) {
        snprintf(ICON[N_ICON].name, sizeof ICON[0].name, "%s", name);
        ICON[N_ICON].px = px;
        ICON[N_ICON++].im = im;
    }
    return im;
}

static void status_icons_forget(void)
{
    for (int i = 0; i < N_ICON; i++)
        if (ICON[i].im)
            sx_image_free(ICON[i].im);
    N_ICON = 0;
}

static void status_paint(Cell *k, SxCanvas *c, const XftColor *bg)
{
    (void) bg;
    SxWidget *w = &k->base;
    int px = icon_px(), ix = w->x + (w->w - px) / 2, iy = w->y + (w->h - px) / 2;
    char name[48] = "";
    if (k->kind == K_NET) {
        const BarNet *n = status_net();
        if (n->kind == NET_WIFI || n->kind == NET_CONNECTING) {     /* connecting: no bar lit yet */
            int bars = n->kind == NET_CONNECTING ? 0 : n->strength >= 75 ? 4 : n->strength >= 50 ? 3
                     : n->strength >= 25 ? 2 : 1;
            snprintf(name, sizeof name, "slynxbar-wifi-%d%s", bars, n->vpn ? "-vpn" : "");
        } else if (n->kind == NET_CABLE || n->kind == NET_OTHER) {
            snprintf(name, sizeof name, "slynxbar-wired%s", n->vpn ? "-vpn" : "");
        } else {
            snprintf(name, sizeof name, "slynxbar-offline");
        }
    } else if (k->kind == K_SND) {
        const BarSound *s = status_sound();
        int waves = s->percent < 34 ? 1 : s->percent < 67 ? 2 : 3;
        if (!s->ok)
            snprintf(name, sizeof name, "slynxbar-sound-none");
        else if (s->mute || s->percent <= 0)
            snprintf(name, sizeof name, "slynxbar-sound-muted");
        else
            snprintf(name, sizeof name, "slynxbar-sound-%d", waves);
    } else if (k->kind == K_CLIP) {
        snprintf(name, sizeof name, "slynxbar-clipboard");
    } else if (k->kind == K_OSK) {
        snprintf(name, sizeof name, "slynxbar-keyboard");
    } else if (k->kind == K_TEMP) {     /* neutral: dim */
        snprintf(name, sizeof name, "slynxbar-temperature-%s", sx_temperature() < SX_KELVIN_NEUTRAL ? "warm" : "off");
    } else if (k->kind == K_QUIET) {
        snprintf(name, sizeof name, "slynxbar-bell-%s", sx_quiet() ? "off" : "on");
    } else if (k->kind == K_LOCKS) {    /* one icon, two halves, each lit when on */
        int caps = (B.locked & LockMask) != 0, num = B.num_mask && (B.locked & B.num_mask);
        snprintf(name, sizeof name, "slynxbar-locks-%s", caps && num ? "both" : caps ? "caps" : num ? "num" : "off");
    } else if (k->kind == K_BT) {
        int conn = 0;
        for (int i = 0; i < B.bt_n; i++)
            conn |= B.bt_dev[i].connected;
        snprintf(name, sizeof name, "slynxbar-bluetooth-%s", !B.bt_ad.powered ? "off" : conn ? "connected" : "on");
    } else if (k->kind == K_BAT) {      /* low on battery (slynx-power's warning level): the theme's red */
        const Battery *b = &B.battery;
        int low = sx_setting_int("power", "low-warn", 10, 0, 100);
        int cells = b->percent >= 88 ? 4 : b->percent >= 63 ? 3 : b->percent >= 38 ? 2 : b->percent >= 13 ? 1 : 0;
        if (!b->plugged && b->percent <= low)
            snprintf(name, sizeof name, "slynxbar-battery-low");
        else
            snprintf(name, sizeof name, "slynxbar-battery-%d%s", cells,
                     b->charging ? "-charging" : b->plugged ? "-plugged" : "");
    }
    SxImage *im = *name ? status_icon(name) : NULL;
    if (im)
        sx_image_draw(c, im, ix, iy, px, px);
    if (k->kind == K_QUIET && sx_quiet()) {     /* not to be forgotten: a line, and how many came */
        SxApp *a = w->win->app;
        long missed = sx_quiet_missed(a);
        sx_fill(c, &a->theme.accent, w->x + sx_pt(a, 3), w->y + w->h - sx_pt(a, 1.5), w->w - sx_pt(a, 6), sx_pt(a, 1.5));
        if (missed > 0) {
            char num[8];
            XftFont *f = a->font_small ? a->font_small : a->font;
            snprintf(num, sizeof num, missed > 99 ? "99+" : "%ld", missed);
            int tw = sx_text_width(a, f, num), th = sx_font_height(f), pad = sx_pt(a, 1.5), bw = tw + 2 * pad;
            int bx = w->x + w->w - bw - 1, by = w->y + 1;
            sx_rrect(c, &a->theme.accent, bx, by, bw, th, sx_line_px(a, a->theme.radius));
            sx_text(c, f, &a->theme.accent_text, bx + pad, by, num);
        }
    }
}

/* the status cells' words, by the pointer */
static void status_tip(Cell *k, char *out, size_t n)
{
    if (k->kind == K_NET) {
        const BarNet *v = status_net();
        char vpn[200] = "";
        if (v->vpn)
            snprintf(vpn, sizeof vpn, _(" · VPN: %s"), v->vpn_name);
        if (!v->nm)
            snprintf(out, n, _("NetworkManager isn't running."));
        else if (v->kind == NET_WIFI)
            snprintf(out, n, _("Wi-Fi: %s (%d %%)%s · right click: VPNs"), v->name, v->strength, vpn);
        else if (v->kind == NET_CABLE)
            snprintf(out, n, _("Cable: %s%s%s%s%s · right click: VPNs"), v->name, *v->iface ? " (" : "", v->iface,
                     *v->iface ? ")" : "", vpn);
        else if (v->kind == NET_OTHER)
            snprintf(out, n, _("Connected: %s%s · right click: VPNs"), v->name, vpn);
        else if (v->kind == NET_CONNECTING)
            snprintf(out, n, _("Connecting …"));
        else
            snprintf(out, n, _("No network. · right click: VPNs"));
    } else if (k->kind == K_SND) {
        const BarSound *s = status_sound();
        if (!s->ok)
            snprintf(out, n, _("No sound server."));
        else
            snprintf(out, n, _("%s%d %% · %s · click: volume · wheel: louder, quieter · middle click: mute"), s->mute ? _("Muted · ") : "",
                     s->percent, s->desc);
    } else if (k->kind == K_CLIP) {
        snprintf(out, n, _("slynxclip keeps what you copied · click: what you copied before"));
    } else if (k->kind == K_OSK) {
        snprintf(out, n, _("On-screen keyboard · click: show or hide"));
    } else if (k->kind == K_TEMP) {
        int v = sx_temperature();
        if (v < SX_KELVIN_NEUTRAL)
            snprintf(out, n, _("Colour temperature: %d K · click: slider · wheel: cooler, warmer · middle click: neutral"), v);
        else
            snprintf(out, n, _("Colour temperature: neutral · click: slider · wheel: cooler, warmer · middle click: %d K"),
                     sx_temperature_warm());
    } else if (k->kind == K_QUIET) {
        long until = sx_quiet();
        if (!until) {
            snprintf(out, n, _("Notifications · click: do not disturb · right click: for a time"));
        } else {
            char to[40] = "", when[24];
            if (until > 1) {
                time_t t = (time_t) until;
                sx_strftime(when, sizeof when, B.hours12 ? "%-I:%M %p" : "%H:%M", localtime(&t));
                snprintf(to, sizeof to, _(" until %s"), when);
            }
            snprintf(out, n, _("Do not disturb%s · missed: %ld · click: notifications again"), to, sx_quiet_missed(B.a));
        }
    } else if (k->kind == K_LOCKS) {
        snprintf(out, n, _("Caps Lock: %s · Num Lock: %s"), B.locked & LockMask ? _("on") : _("off"),
                 B.num_mask && (B.locked & B.num_mask) ? _("on") : _("off"));
    } else if (k->kind == K_BT) {
        char who[300] = "";
        size_t l = 0;
        for (int i = 0; i < B.bt_n && l < sizeof who - 1; i++) {
            const BtDev *d = &B.bt_dev[i];
            if (!d->connected)
                continue;
            char bat[32] = "";
            if (d->battery >= 0)
                snprintf(bat, sizeof bat, " (%d %%)", d->battery);
            l += (size_t) snprintf(who + l, sizeof who - l, "%s%s%s", l ? ", " : "", d->name, bat);
        }
        if (!B.bt_ad.powered)
            snprintf(out, n, "%s", _("Bluetooth off · click: devices · right click: menu"));
        else if (*who)
            snprintf(out, n, _("Connected: %s · click: devices · right click: menu"), who);
        else
            snprintf(out, n, "%s", _("Bluetooth on, nothing connected · click: devices · right click: menu"));
    } else if (k->kind == K_BAT) {
        const Battery *b = &B.battery;
        char when[64] = "";
        if (b->minutes >= 60)
            snprintf(when, sizeof when, _("%d h %02d min"), b->minutes / 60, b->minutes % 60);
        else if (b->minutes > 0)
            snprintf(when, sizeof when, _("%d min"), b->minutes);
        if (b->charging && b->limit > 0 && b->limit < 100 && *when)
            snprintf(out, n, _("Battery %d %% · charging, up to %d %% in about %s"), b->percent, b->limit, when);
        else if (b->charging)
            snprintf(out, n, *when ? _("Battery %d %% · charging, full in about %s") : _("Battery %d %% · charging"),
                     b->percent, when);
        else if (b->plugged && b->limit > 0 && b->limit < 100)
            snprintf(out, n, _("Battery %d %% · plugged in, held at %d %% (charge limit)"), b->percent, b->limit);
        else if (b->plugged)
            snprintf(out, n, _("Battery %d %% · plugged in"), b->percent);
        else
            snprintf(out, n, *when ? _("Battery %d %% · on battery, about %s left") : _("Battery %d %% · on battery"),
                     b->percent, when);
        size_t l = strlen(out);
        snprintf(out + l, n - l, "%s", _(" · click: Power"));
    } else if (k->kind == K_CLOCK) {
        snprintf(out, n, "%s", _("click: the calendar · right click: its settings"));
    } else {
        out[0] = 0;
    }
}

/* ---- a cell: an icon, maybe a name ---- */
static int desk_target(int i);

static void cell_paint(SxWidget *w, SxCanvas *c)
{
    Cell *k = (Cell *) w;
    if (k->kind == K_CLOCK)
        return;                         /* only a place to click: the clock's labels show */
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    XftColor bg;
    if (k->kind == K_NET || k->kind == K_SND || k->kind == K_CLIP || k->kind == K_BAT || k->kind == K_OSK || k->kind == K_BT ||
        k->kind == K_LOCKS || k->kind == K_TEMP || k->kind == K_QUIET) {
        bg = t->sidebar;
        if (w->hover || w->pressed) {
            sx_color_mix(a, &t->sidebar, &t->fg, w->pressed ? t->pressed : t->hover, &bg);
            sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
        }
        status_paint(k, c, &bg);
        return;
    }
    if (k->kind == K_MUSIC) {           /* the music: its icon, lying also "artist – title" */
        if ((w->hover || w->pressed) && !(music_btn_w() && k->hot_x)) {
            sx_color_mix(a, &t->surface, &t->fg, w->pressed ? t->pressed : t->hover, &bg);
            sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
        }
        int is = icon_px(), pad = sx_pt(a, 4.5);
        int ix = standing() || !k->text[0] ? w->x + (w->w - is) / 2 : w->x + pad;
        SxImage *note = status_icon(music_current() >= 0 ? "slynxbar-music" : "slynxbar-music-none");
        if (note)                       /* no player: the note faint */
            sx_image_draw(c, note, ix, w->y + (w->h - is) / 2, is, is);
        int room_end = w->x + w->w - MUSIC_BUTTONS * music_btn_w();
        int scrolling = 0;
        if (!standing() && k->text[0] && music_title_px() > 0) {
            char fit[300];
            XftFont *f = bar_font();
            int tx = ix + is + pad, room = room_end - pad - tx, tw = sx_text_width(a, f, k->text);
            int ty = w->y + (w->h - sx_font_height(f)) / 2;
            const XftColor *ink = k->active ? &t->fg : &t->dim;
            if (B.music_scroll && k->active && tw > room && room > 0) {
                /* it runs through: one copy after another with a gap, 30 px a second */
                struct timespec ts;
                clock_gettime(CLOCK_MONOTONIC, &ts);
                int gap = sx_pt(a, 30), loop = tw + gap;
                long ms = ts.tv_sec * 1000L + ts.tv_nsec / 1000000;
                int off = (int) ((ms * sx_pt(a, 22.5) / 1000) % loop);
                sx_canvas_clip(c, tx, w->y, room, w->h);
                sx_text(c, f, ink, tx - off, ty, k->text);
                sx_text(c, f, ink, tx - off + loop, ty, k->text);
                sx_canvas_unclip(c);
                scrolling = 1;
            } else {
                sx_text_fit(a, f, k->text, room, fit, sizeof fit);
                sx_text(c, f, ink, tx, ty, fit);
            }
        }
        if (scrolling && !B.music_scrolling) {
            B.music_scrolling = 1;
            sx_after(a, 40, music_scroll_tick, k);
        } else if (!scrolling)
            B.music_scrolling = 0;
        if (music_btn_w())
            music_btn_paint(w, c, w->hover ? k->hot_x : 0);
        return;
    }
    if (k->kind == K_KBD) {             /* the keyboard: the active layout's name */
        if (w->hover || w->pressed) {
            sx_color_mix(a, &t->surface, &t->fg, w->pressed ? t->pressed : t->hover, &bg);
            sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
        }
        char fit[80];
        XftFont *f = standing() ? a->font_small : bar_font();
        sx_text_fit(a, f, k->text, w->w - sx_pt(a, 3), fit, sizeof fit);
        int tw = sx_text_width(a, f, fit);
        sx_text(c, f, &t->fg, w->x + (w->w - tw) / 2, w->y + (w->h - sx_font_height(f)) / 2, fit);
        return;
    }
    if (k->kind == K_DESK) {            /* a workspace: its number, the current one in the accent; one with windows
                                         * bright, with the line an active program has */
        if (k->active)
            sx_rrect(c, &t->accent, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
        else if (desk_target(k->index)) {   /* a window button held over it: the window goes there */
            sx_color_mix(a, &t->surface, &t->accent, 35, &bg);
            sx_rrect_border(c, &bg, &t->accent, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius), 1);
        } else if (w->hover || w->pressed) {
            sx_color_mix(a, &t->surface, &t->fg, w->pressed ? t->pressed : t->hover, &bg);
            sx_rrect(c, &bg, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
        }
        int tw = sx_text_width(a, bar_font(), k->text);
        sx_text(c, bar_font(), k->active ? &t->accent_text : k->count || desk_target(k->index) ? &t->fg : &t->dim,
                w->x + (w->w - tw) / 2,
                w->y + (w->h - sx_font_height(bar_font())) / 2, k->text);
        if (k->count && !k->active)
            sx_fill(c, &t->accent, w->x + sx_pt(a, 3), w->y + w->h - sx_pt(a, 1.5), w->w - sx_pt(a, 6), sx_pt(a, 1.5));
        return;
    }
    if (k->active) {
        sx_color_mix(a, &t->surface, &t->accent, 22, &bg);
        sx_rrect_border(c, &bg, &t->border, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius), 1);
        sx_fill(c, &t->accent, w->x + sx_pt(a, 3), w->y + w->h - sx_pt(a, 1.5), w->w - sx_pt(a, 6), sx_pt(a, 1.5));
    } else if (w->hover || w->pressed) {
        sx_color_mix(a, &t->surface, &t->fg, w->pressed ? t->pressed : t->hover, &bg);
        sx_rrect_border(c, &bg, &bg, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius), 1);
    }
    if (k->kind == K_MORE) {            /* »: the ones that didn't fit, pointing along the bar */
        double s = icon_px() / 7.0, lw = sx_stroke(s, 0.53);
        double cx = w->x + w->w / 2.0, cy = w->y + w->h / 2.0;
        for (int i = -1; i <= 1; i += 2) {
            double o = i * s * 0.9;
            if (standing()) {
                sx_line(c, &t->fg, cx - s * 1.4, cy + o - s * 0.7, cx, cy + o + s * 0.7, lw);
                sx_line(c, &t->fg, cx, cy + o + s * 0.7, cx + s * 1.4, cy + o - s * 0.7, lw);
            } else {
                sx_line(c, &t->fg, cx + o - s * 0.7, cy - s * 1.4, cx + o + s * 0.7, cy, lw);
                sx_line(c, &t->fg, cx + o + s * 0.7, cy, cx + o - s * 0.7, cy + s * 1.4, lw);
            }
        }
        return;
    }
    int px = icon_px(), ix = w->x + (w->h - px) / 2, iy = w->y + (w->h - px) / 2;   /* as far in as down */
    if (k->img)
        sx_image_draw(c, k->img, ix, iy, px, px);
    else if (k->letter[0]) {
        int lw = sx_text_width(a, a->font_heading, k->letter);
        sx_text(c, a->font_heading, &t->fg, ix + (px - lw) / 2, w->y + (w->h - sx_font_height(a->font_heading)) / 2,
                k->letter);
    }
    if (k->kind == K_DRAWER) {          /* a drawer: a small triangle in the corner, pointing away from the edge */
        double s = w->w * 0.13, m = sx_pt(a, 1.5);
        double cx = w->x + w->w - m - s, cy = B.edge == E_TOP ? w->y + w->h - m - s : w->y + m + s;
        const XftColor *col = &t->fg;
        switch (B.edge) {
        case E_TOP:   sx_triangle(c, col, cx - s, cy - s / 2, cx + s, cy - s / 2, cx, cy + s / 2); break;
        case E_LEFT:  sx_triangle(c, col, cx - s / 2, cy - s, cx - s / 2, cy + s, cx + s / 2, cy); break;
        case E_RIGHT: sx_triangle(c, col, cx + s / 2, cy - s, cx + s / 2, cy + s, cx - s / 2, cy); break;
        default:      sx_triangle(c, col, cx - s, cy + s / 2, cx + s, cy + s / 2, cx, cy - s / 2); break;
        }
    }
    if (k->count > 1) {                 /* a grouped window button: how many windows */
        char num[12];
        snprintf(num, sizeof num, "%d", k->count);
        int nw = sx_text_width(a, a->font_small, num) + sx_pt(a, 4.5), nh = sx_font_height(a->font_small);
        int nx = ix + px - nw / 2, ny = iy - sx_pt(a, 1.5);
        sx_rrect(c, &t->accent, nx, ny, nw, nh, nh / 2);
        sx_text(c, a->font_small, &t->accent_text, nx + sx_pt(a, 2.25), ny, num);
    }
    int xr = x_room(w);
    if (k->text[0]) {
        char fit[200];
        int tx = ix + px + sx_pt(a, 4.5), room = w->x + w->w - tx - sx_pt(a, 4.5) - xr;
        if (room > 0) {
            sx_text_fit(a, bar_font(), k->text, room, fit, sizeof fit);
            sx_text(c, bar_font(), k->minimized || k->ws >= 0 ? &t->dim : &t->fg, tx,
                    w->y + (w->h - sx_font_height(bar_font())) / 2, fit);
        }
    }
    if (xr) {                           /* the ×: closes the window (as its own × would: it may ask first) */
        double cx = w->x + w->w - xr / 2.0, cy = w->y + w->h / 2.0;
        double s = sx_pt(a, 3), lw = sx_stroke(s, 0.35);
        int hot = w->hover && k->hot_x;
        if (hot) {
            XftColor hv;
            sx_color_mix(a, &t->surface, &t->fg, t->hover * 2, &hv);
            sx_rrect(c, &hv, (int) (cx - s - sx_pt(a, 3)), (int) (cy - s - sx_pt(a, 3)), (int) (2 * s) + sx_pt(a, 6),
                     (int) (2 * s) + sx_pt(a, 6), sx_pt(a, 2.25));
        }
        sx_line(c, hot ? &t->fg : &t->dim, cx - s, cy - s, cx + s, cy + s, lw);
        sx_line(c, hot ? &t->fg : &t->dim, cx - s, cy + s, cx + s, cy - s, lw);
    }
}

static void fly_hover(int desk);

static void cell_motion(SxWidget *w, int x, int y)
{
    (void) y;
    Cell *k = (Cell *) w;
    if (k->kind == K_DESK && B.desk_flyout)
        fly_hover(k->index);
    if (k->kind == K_NET || k->kind == K_SND || k->kind == K_CLIP || k->kind == K_BAT || k->kind == K_OSK || k->kind == K_BT ||
        k->kind == K_LOCKS || k->kind == K_TEMP || k->kind == K_QUIET) {
        char tip[400];
        status_tip(k, tip, sizeof tip);
        sx_tip(w, w->x, w->y, w->w, w->h, tip);
        return;
    }
    if (k->kind == K_MUSIC) {
        int b = music_btn_at(w, x);
        if (b != k->hot_x) {
            k->hot_x = b;
            sx_widget_redraw(w);
        }
        if (b) {
            static const char *const TIP[] = { N_("Previous"), N_("Play / pause"), N_("Stop"), N_("Next") };
            int bw = music_btn_w();
            sx_tip(w, w->x + w->w - (MUSIC_BUTTONS - b + 1) * bw, w->y, bw, w->h, _(TIP[b - 1]));
            return;
        }
        int i = music_current();
        const MusicPlayer *p = music_player(i);
        char tip[700];
        if (p && p->title[0])           /* "VLC: Artist – Title" */
            snprintf(tip, sizeof tip, "%s: %s%s%s", p->name, p->artist, p->artist[0] ? " – " : "", p->title);
        else if (music_waiting())
            snprintf(tip, sizeof tip, _("%s isn't running"), music_waiting());
        else
            snprintf(tip, sizeof tip, "%s", p ? p->name : _("No player"));
        sx_tip(w, w->x, w->y, w->w, w->h, tip);
        return;
    }
    if (k->kind == K_KBD) {
        char tip[160];
        snprintf(tip, sizeof tip, _("Keyboard: %s · click: the active layouts"), k->text);
        sx_tip(w, w->x, w->y, w->w, w->h, tip);
        return;
    }
    if (k->kind == K_MORE) {
        char tip[64];
        int n = k->index ? B.n_tasks - B.task_shown : B.n_pins - B.pin_shown;
        snprintf(tip, sizeof tip, k->index ? ngettext("%d more window", "%d more windows", (unsigned long) n)
                                           : ngettext("%d more launcher", "%d more launchers", (unsigned long) n), n);
        sx_tip(w, w->x, w->y, w->w, w->h, tip);
        return;
    }
    int hot = on_x(w, x);
    if (hot != k->hot_x) {
        k->hot_x = hot;
        sx_widget_redraw(w);
    }
}

static void cell_size(SxWidget *w, int *width, int *height)
{
    Cell *k = (Cell *) w;
    int px = cell_px();
    if (k->kind == K_MUSIC && !standing()) {    /* the icon, the title in its room (it doesn't jump) */
        int room = music_title_px();
        *width = (k->text[0] && room ? icon_px() + 3 * sx_pt(B.a, 4.5) + room : px) + MUSIC_BUTTONS * music_btn_w();
        *height = px;
        return;
    }
    if (k->kind == K_KBD && !standing()) {      /* as wide as the longest active name: it doesn't jump */
        int most = 0;
        for (int i = 0; i < B.n_kbd; i++) {
            int tw = sx_text_width(B.a, bar_font(), B.kbd_name[i]);
            if (tw > most)
                most = tw;
        }
        *width = most + 2 * sx_pt(B.a, 6) > px ? most + 2 * sx_pt(B.a, 6) : px;
        *height = px;
        return;
    }
    /* standing: every cell square, across the bar (a window's name shows if the bar is wide enough) */
    *width = standing() || k->kind == K_DESK || !k->text[0] ? px : sx_pt(B.a, 142.5);
    *height = px;
}

static void cell_release(SxWidget *w, int x, int y, int inside);
static void cell_press(SxWidget *w, int x, int y, int button);
static void cell_drag(SxWidget *w, int x, int y);

static const SxClass CELL = { .name = "barcell", .paint = cell_paint, .size = cell_size, .press = cell_press,
                              .release = cell_release, .drag = cell_drag, .motion = cell_motion };

static Cell *cell_new(int kind, int index)
{
    Cell *k = calloc(1, sizeof *k);
    k->base.cls = &CELL;
    k->base.visible = 1;
    k->kind = kind;
    k->index = index;
    k->ws = -1;                         /* this workspace (a window button on another sets it) */
    sx_window_add(B.win, &k->base);
    return k;
}

/* the button and its picture; a tray item keeps its own (tray_free) */
static void cell_free(Cell *k)
{
    if (!k)
        return;
    if (k->kind != K_TRAY)
        sx_image_free(k->img);
    sx_widget_destroy(&k->base);
}

/* ---- the workspaces: _NET_NUMBER_OF_DESKTOPS and _NET_CURRENT_DESKTOP, as slynx-wm keeps them ---- */
static void *prop(Window w, Atom name, Atom type, unsigned long *n);

static long card(Window w, const char *name, long dflt)
{
    unsigned long n;
    long *v = prop(w, atom(name), XA_CARDINAL, &n);
    long r = v && n ? v[0] : dflt;
    if (v)
        XFree(v);
    return r;
}

static void fly_close(void);

static void read_desks(void)
{
    fly_close();                        /* its cells go: a flyout of one of them too */
    for (int i = 0; i < B.n_desks; i++) {
        cell_free(B.desk[i]);
        B.desk[i] = NULL;
    }
    int n = (int) card(B.a->root, "_NET_NUMBER_OF_DESKTOPS", 1);
    B.cur_desk = (int) card(B.a->root, "_NET_CURRENT_DESKTOP", 0);
    B.n_ws = n > 1 ? n : 1;             /* known with the numbers on this bar or not ("Windows of all workspaces") */
    B.n_desks = n > 1 && B.sh_desks ? (n > MAX_DESKS ? MAX_DESKS : n) : 0;    /* one: nothing to show */
    for (int i = 0; i < B.n_desks; i++) {
        B.desk[i] = cell_new(K_DESK, i);
        snprintf(B.desk[i]->text, sizeof B.desk[i]->text, "%d", i + 1);
        B.desk[i]->active = i == B.cur_desk;
    }
    sx_window_relayout(B.win);
}

/* is this window on the workspace shown (or on every one: 0xFFFFFFFF; or says nothing)? */
static int on_this_desk(Window w)
{
    if (B.n_ws < 2)
        return 1;
    long d = card(w, "_NET_WM_DESKTOP", -1);
    return d < 0 || d == 0xFFFFFFFFL || d == B.cur_desk;
}

/* ---- the windows: _NET_CLIENT_LIST, as slynx-wm keeps it ---- */
static void *prop(Window w, Atom name, Atom type, unsigned long *n)
{
    Atom t;
    int f;
    unsigned long after;
    unsigned char *d = NULL;
    if (XGetWindowProperty(B.a->dpy, w, name, 0, 4096, False, type, &t, &f, n, &after, &d) != Success || !d) {
        *n = 0;
        return NULL;
    }
    return d;
}

/* the title, however it was set (UTF-8, or the old WM_NAME, also with ◐ ✳ in it) */
static void title_of(Window w, char *out, size_t n)
{
    sx_title_of(B.a->dpy, w, out, n);
}

/* the program a window belongs to (WM_CLASS's class: "Chromium", "slynxterm"), "" none */
static void class_of(Window w, char *out, size_t n)
{
    XClassHint ch = { 0 };
    out[0] = 0;
    if (!XGetClassHint(B.a->dpy, w, &ch))
        return;
    snprintf(out, n, "%s", ch.res_class ? ch.res_class : ch.res_name ? ch.res_name : "");
    if (ch.res_name)
        XFree(ch.res_name);
    if (ch.res_class)
        XFree(ch.res_class);
}

static int minimized(Window w)
{
    unsigned long n;
    long *st = prop(w, atom("WM_STATE"), atom("WM_STATE"), &n);
    int min = st && n >= 1 && st[0] == IconicState;
    if (st)
        XFree(st);
    return min;
}

/* the program wants no button for it (conky, a widget): _NET_WM_STATE_SKIP_TASKBAR */
static int skips_bar(Window w)
{
    unsigned long n;
    Atom *st = prop(w, atom("_NET_WM_STATE"), XA_ATOM, &n);
    int skip = 0;
    for (unsigned long i = 0; st && i < n; i++)
        skip |= st[i] == atom("_NET_WM_STATE_SKIP_TASKBAR");
    if (st)
        XFree(st);
    return skip;
}

static SxImage *icon_of(Window w, char letter[2], const char *title)
{
    XClassHint ch = { 0 };
    SxImage *img = NULL;
    if (XGetClassHint(B.a->dpy, w, &ch)) {
        char name[128];                 /* the one you chose first ("Change icon…") */
        img = sx_icon_load_chosen(B.a, ch.res_class && *ch.res_class ? ch.res_class : ch.res_name, icon_px());
        snprintf(name, sizeof name, "%s", ch.res_class ? ch.res_class : ch.res_name ? ch.res_name : "");
        for (char *p = name; *p; p++)
            *p = (char) ((*p >= 'A' && *p <= 'Z') ? *p + 32 : *p);
        if (!img && *name)              /* sx_icon_load keeps to ours itself when icons-ours-only is on */
            img = sx_icon_load(B.a, name, icon_px());
        if (!img && ch.res_name) {      /* as the WM: the instance's name too (chromium, steam …) */
            snprintf(name, sizeof name, "%s", ch.res_name);
            for (char *p = name; *p; p++)
                *p = (char) ((*p >= 'A' && *p <= 'Z') ? *p + 32 : *p);
            img = sx_icon_load(B.a, name, icon_px());
        }
        if (ch.res_name)
            XFree(ch.res_name);
        if (ch.res_class)
            XFree(ch.res_class);
    }
    if (!img)
        img = sx_icon_letter(B.a, title, icon_px(), letter);
    return img;
}

/* a program whose windows were grouped for room */
static int auto_grouped(const char *cls)
{
    for (int i = 0; i < B.n_auto; i++)
        if (!strcmp(B.auto_cls[i], cls))
            return 1;
    return 0;
}

/* the programs to group so that the windows need at most fit buttons: the one with the most
 * windows first, then the next; how many (into out). None while they fit, or with the Group switch
 * on (everything grouped anyway) */
static int plan_groups(int fit, char out[][64])
{
    static char cls[MAX_TASKS * 2][64];
    int cnt[MAX_TASKS * 2], taken[MAX_TASKS * 2], nc = 0;
    if (B.grouping || B.n_wins <= fit)
        return 0;
    for (int i = 0; i < B.n_wins; i++) {
        if (!*B.win_cls[i])
            continue;                   /* no program to group by */
        int c = 0;
        while (c < nc && strcmp(cls[c], B.win_cls[i]))
            c++;
        if (c == nc) {
            snprintf(cls[nc], sizeof cls[0], "%s", B.win_cls[i]);
            cnt[nc] = 0;
            taken[nc++] = 0;
        }
        cnt[c]++;
    }
    int units = B.n_wins, n = 0;
    while (units > fit && n < MAX_TASKS) {
        int best = -1;
        for (int c = 0; c < nc; c++)
            if (!taken[c] && cnt[c] > 1 && (best < 0 || cnt[c] > cnt[best]))
                best = c;
        if (best < 0)
            break;                      /* every program is one window: the » takes the rest */
        taken[best] = 1;
        snprintf(out[n++], 64, "%s", cls[best]);
        units -= cnt[best] - 1;
    }
    return n;
}

/* the windows' order on the bar: they stay where they were, new ones at the end (slynx-wm's list
 * goes by last use, so a bar by it would jump at every click); a window button dragged along the
 * bar moves its windows in it. ORDER_CELL: the button each window went on (-1: none, another
 * workspace's; NO_CELL: it wants none) */
#define NO_CELL -2
static Window ORDER[MAX_TASKS * 2];
static int N_ORDER, ORDER_CELL[MAX_TASKS * 2];
/* a window button pressed with the left button: where (in the bar), whether it moved far enough
 * to be a drag; missed: the windows changed meanwhile, read again at the drop; desk: the workspace's
 * number it is over (from 0), -1: none, or the one its windows are on */
static struct { int down, moved, missed, x, y, desk; } DRAG = { .desk = -1 };

/* a window button's text: its title, another workspace's with "W2 · " before it */
static void task_text(Cell *k, Window w)
{
    title_of(w, k->text, sizeof k->text);
    if (k->ws >= 0) {
        char badge[16], t[sizeof k->text];
        snprintf(badge, sizeof badge, _("W%d"), k->ws + 1);
        snprintf(t, sizeof t, "%s · %.140s", badge, k->text);
        snprintf(k->text, sizeof k->text, "%s", t);
    }
}

/* a window has another title: only its button's text (a terminal's title may change several times a
 * second). Its picture stays, unless that is the title's first letter */
static void retitle(Window w)
{
    if (DRAG.moved) {
        DRAG.missed = 1;
        return;
    }
    for (int i = 0; i < N_ORDER; i++) {
        if (ORDER[i] != w)
            continue;
        int c = ORDER_CELL[i];
        if (c < 0 || c >= B.n_tasks || B.task[c]->count > 1)    /* no button, or the program's name on it */
            return;
        Cell *k = B.task[c];
        char was[sizeof k->text];
        memcpy(was, k->text, sizeof was);
        task_text(k, w);
        if (!strcmp(was, k->text))
            return;
        if (k->letter[0] || !k->img) {
            sx_image_free(k->img);
            k->img = icon_of(w, k->letter, k->text);
        }
        if (!was[0] != !k->text[0])     /* with a text it's wider */
            sx_window_relayout(B.win);
        else
            sx_widget_redraw(&k->base);
        return;
    }
}

static void read_tasks(void)
{
    if (DRAG.moved) {                   /* the buttons stay while one is dragged */
        DRAG.missed = 1;
        return;
    }
    for (int i = 0; i < B.n_tasks; i++) {
        cell_free(B.task[i]);
        B.task[i] = NULL;
    }
    B.n_tasks = 0;
    unsigned long n, na;
    Window *got = prop(B.a->root, atom("_NET_CLIENT_LIST"), XA_WINDOW, &n);
    Window *act = prop(B.a->root, atom("_NET_ACTIVE_WINDOW"), XA_WINDOW, &na);
    Window active = act && na ? act[0] : None;
    Window *list = ORDER, keep[MAX_TASKS * 2];
    int k = 0;
    for (int i = 0; i < N_ORDER; i++)
        for (unsigned long j = 0; got && j < n; j++)
            if (got[j] == ORDER[i] && k < MAX_TASKS * 2)
                keep[k++] = ORDER[i];
    memcpy(ORDER, keep, sizeof(Window) * (size_t) k);
    for (unsigned long j = 0; got && j < n; j++) {
        int known = 0;
        for (int i = 0; i < k; i++)
            known |= list[i] == got[j];
        if (!known && k < MAX_TASKS * 2)
            list[k++] = got[j];
    }
    N_ORDER = k;
    int used[MAX_DESKS] = { 0 };
    for (int i = 0; i < k; i++) {
        ORDER_CELL[i] = skips_bar(list[i]) ? NO_CELL : -1;
        XSelectInput(B.a->dpy, list[i], PropertyChangeMask);    /* it may change its mind, or its workspace */
        long d = ORDER_CELL[i] == NO_CELL ? -1 : card(list[i], "_NET_WM_DESKTOP", -1);
        if (d >= 0 && d < MAX_DESKS)    /* one on all of them (0xFFFFFFFF) marks none */
            used[d] = 1;
    }
    for (int i = 0; i < B.n_desks; i++)
        if (B.desk[i] && B.desk[i]->count != used[i]) {
            B.desk[i]->count = used[i];
            sx_widget_redraw(&B.desk[i]->base);
        }
    n = (unsigned long) k;
    if (got)
        XFree(got);
    B.n_wins = 0;
    /* this workspace's windows; with "Windows of all workspaces" (slynxsys → slynxbar, off by
     * default) every workspace's, in a fixed order that a switch doesn't change: those on all of
     * them first, then W1's, W2's …; the other workspaces' dimmed, "W2 · " before the title, a click
     * goes there. Grouped only with their own workspace's. */
    int all = B.all_desks && B.n_ws > 1, passes = all ? 1 + B.n_ws : 1;
    for (int pass = 0; pass < passes; pass++)
    for (unsigned long i = 0; i < n; i++) {
        if (ORDER_CELL[i] == NO_CELL)
            continue;
        long d = card(list[i], "_NET_WM_DESKTOP", -1);
        int sticky = d < 0 || d == 0xFFFFFFFFL;
        int ws = pass ? pass - 1 : -1;
        if (!all ? !on_this_desk(list[i]) : pass == 0 ? !sticky : sticky || d != ws)
            continue;                   /* not this pass's workspace */
        if (ws == B.cur_desk)
            ws = -1;                    /* this workspace's: as always, no "W2 · " and not dimmed */
        XSelectInput(B.a->dpy, list[i], PropertyChangeMask);    /* its title and state */
        char cls[64], badge[16] = "";
        class_of(list[i], cls, sizeof cls);
        if (ws >= 0)
            snprintf(badge, sizeof badge, _("W%d"), ws + 1);
        if (B.n_wins < MAX_TASKS * 2)
            snprintf(B.win_cls[B.n_wins++], sizeof B.win_cls[0], "%s", cls);
        int min = minimized(list[i]), act_here = list[i] == active && !min;
        if ((B.grouping || auto_grouped(cls)) && *cls) {   /* grouped: one more of a program already there */
            int g = -1;
            for (int t = 0; t < B.n_tasks && g < 0; t++)
                if (!strcmp(B.task_class[t], cls) && B.task[t]->ws == ws)
                    g = t;
            if (g >= 0) {
                Cell *k = B.task[g];
                k->count++;
                k->active |= act_here;
                k->minimized &= min;    /* dim only when all of them are */
                if (ws >= 0)            /* several: the program's name */
                    snprintf(k->text, sizeof k->text, "%s · %s", badge, cls);
                else
                    snprintf(k->text, sizeof k->text, "%s", cls);
                ORDER_CELL[i] = g;
                continue;
            }
        }
        if (B.n_tasks == MAX_TASKS)
            continue;
        Cell *k = cell_new(K_TASK, B.n_tasks);
        k->ws = ws;
        task_text(k, list[i]);
        k->minimized = min;
        k->active = act_here;
        k->count = 1;
        k->img = icon_of(list[i], k->letter, k->text);
        B.task_win[B.n_tasks] = list[i];
        ORDER_CELL[i] = B.n_tasks;
        snprintf(B.task_class[B.n_tasks], sizeof B.task_class[0], "%s", cls);
        B.task[B.n_tasks++] = k;
    }
    if (act)
        XFree(act);
    sx_window_relayout(B.win);
}

/* an item's picture on its cell; a letter when it gave none (kept with the item, freed with it) */
static void tray_cell_img(int i)
{
    if (!B.tray_items[i].img)
        B.tray_items[i].img = sx_icon_letter(B.a, tray_label(&B.tray_items[i]), icon_px(), B.tray[i]->letter);
    B.tray[i]->img = B.tray_items[i].img;
}

static void read_tray(void)
{
    for (int i = 0; i < B.n_tray; i++)
        cell_free(B.tray[i]);
    tray_free(B.tray_items, B.n_tray);
    B.n_tray = tray_read(B.a, B.tray_items, MAX_TRAY, icon_px());
    for (int i = 0; i < B.n_tray; i++) {
        B.tray[i] = cell_new(K_TRAY, i);
        tray_cell_img(i);
    }
    sx_window_relayout(B.win);
    tray_drain();                       /* signals that came while we asked */
}

/* ---- the tray told us (tray_watch): an item came or went, or one has a new icon, status, title.
 * A burst (a program sends NewIcon and NewToolTip together) is read once, a moment later; only
 * the item that spoke is asked again. No timer otherwise. ---- */
static int TRAY_LIST, TRAY_PENDING;
static int TRAY_DIRTY[MAX_TRAY];

static void tray_settled(SxApp *a, void *data)
{
    (void) a; (void) data;
    TRAY_PENDING = 0;
    if (TRAY_LIST) {
        TRAY_LIST = 0;
        memset(TRAY_DIRTY, 0, sizeof TRAY_DIRTY);
        read_tray();
        return;
    }
    for (int i = 0; i < B.n_tray; i++)
        if (TRAY_DIRTY[i]) {
            TRAY_DIRTY[i] = 0;
            if (!tray_read_one(B.a, &B.tray_items[i], icon_px())) {
                read_tray();            /* it didn't answer: gone, the list anew */
                return;
            }
            tray_cell_img(i);
            sx_widget_redraw(&B.tray[i]->base);
        }
    tray_drain();
}

static void tray_soon(void)
{
    if (!TRAY_PENDING) {
        TRAY_PENDING = 1;
        sx_after(B.a, 200, tray_settled, NULL);
    }
}

static void on_tray_list(void)
{
    TRAY_LIST = 1;
    tray_soon();
}

static void on_tray_item(const char *owner, const char *path)
{
    for (int i = 0; i < B.n_tray; i++)
        if (!strcmp(B.tray_items[i].owner, owner) && !strcmp(B.tray_items[i].path, path)) {
            TRAY_DIRTY[i] = 1;
            tray_soon();
            return;
        }
    on_tray_list();                     /* one we don't know yet */
}

/* ---- the menus: the VPNs (right click on the network), what was copied (a click on slynxclip) ---- */
static Net VPN_NET;                     /* net.c's picture of it, read when the menu opens */

static SxMenu *menu_new(void)
{
    if (B.menu)                         /* the last one is closed by now: one at a time */
        sx_menu_free(B.menu);
    B.menu = sx_menu_new(B.a);
    return B.menu;
}

/* a popup pw × ph beside the bar at this cell, never over the bar: above a bar at the bottom,
 * under one at the top, beside a standing one; kept on the screen */
static void beside(SxWidget *cell, int pw, int ph, int gap, int *x, int *y)
{
    int cx = B.bx + cell->x, cy = B.by + cell->y;
    switch (B.edge) {
    case E_TOP:    *x = cx;                  *y = B.by + B.bh + gap; break;
    case E_LEFT:   *x = B.bx + B.bw + gap;   *y = cy;                break;
    case E_RIGHT:  *x = B.bx - pw - gap;     *y = cy;                break;
    default:       *x = cx;                  *y = B.by - ph - gap;   break;
    }
    if (*x + pw > B.mx + B.mw)          /* on the bar's monitor */
        *x = B.mx + B.mw - pw;
    if (*y + ph > B.my + B.mh)
        *y = B.my + B.mh - ph;
    if (*x < B.mx)
        *x = B.mx;
    if (*y < B.my)
        *y = B.my;
}

/* the point at the bar's inner edge by this cell (a tray program puts its own menu there) */
static void edge_point(SxWidget *cell, int *x, int *y)
{
    int cx = B.bx + cell->x, cy = B.by + cell->y;
    switch (B.edge) {
    case E_TOP:    *x = cx;          *y = B.by + B.bh; break;
    case E_LEFT:   *x = B.bx + B.bw; *y = cy;          break;
    case E_RIGHT:  *x = B.bx;        *y = cy;          break;
    default:       *x = cx;          *y = B.by;        break;
    }
}

static void menu_show(SxMenu *m, SxWidget *cell)
{
    int mw, mh, x, y;                   /* beside the bar, not over it */
    sx_menu_size(m, &mw, &mh);
    beside(cell, mw, mh, 0, &x, &y);
    sx_menu_popup(m, x, y, 1);
}

static void on_vpn(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int i = (int) (intptr_t) data;
    if (i < 0 || i >= VPN_NET.n_conn)
        return;
    NetConn *c = &VPN_NET.conn[i];
    char err[300] = "";
    int up = c->state != 0;             /* up, or on its way: switched off */
    int ok = up ? net_conn_down(c, err, sizeof err) : net_conn_up(c, err, sizeof err);
    if (!ok)                            /* NetworkManager's own words (not allowed, no password …) */
        status_notify(up ? _("The VPN didn't stop") : _("The VPN didn't start"), *err ? err : c->id);
}

static void on_page(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    char *argv[] = { "slynxsys", "--page", (char *) data, NULL };
    sx_spawn(argv, NULL);
}

static void vpn_menu(SxWidget *cell)
{
    SxMenu *m = menu_new();
    int any = 0;
    if (net_read(&VPN_NET))
        for (int i = 0; i < VPN_NET.n_conn; i++)
            if (VPN_NET.conn[i].vpn) {
                char label[200];
                snprintf(label, sizeof label, "%s (%s)%s", VPN_NET.conn[i].id, VPN_NET.conn[i].kind,
                         VPN_NET.conn[i].state == 1 ? " …" : "");
                sx_menu_add_check(m, label, VPN_NET.conn[i].state != 0, on_vpn, (void *) (intptr_t) i);
                any = 1;
            }
    if (!any) {
        sx_menu_add(m, status_net()->nm ? _("No VPN saved") : _("NetworkManager isn't running"), NULL, NULL);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Network settings …"), on_page, "system/network");
    menu_show(m, cell);
}

static void on_clip_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    status_clip_pick((int) (intptr_t) data);
}

static void clip_menu(SxWidget *cell)
{
    SxMenu *m = menu_new();
    static char hist[10][96];
    int n = sx_setting_bool("clip", "history", 0) ? status_clip_history(hist, 10) : 0;
    for (int i = 0; i < n; i++)
        sx_menu_add(m, hist[i], on_clip_pick, (void *) (intptr_t) i);
    if (!n) {
        sx_menu_add(m, sx_setting_bool("clip", "history", 0) ? _("Nothing copied yet")
                                                             : _("The history is off"), NULL, NULL);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add_separator(m);
    sx_menu_add(m, _("slynxclip settings …"), on_page, "desktop/programs/slynxbar/Widgets");
    menu_show(m, cell);
}

/* ---- the music: the one followed, its buttons; with more players, which one ---- */
static void on_music(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    music_send(data);
}

/* MPD's playlist editor (bar: music-editor): a program's desktop id ("cantata.desktop"),
 * terminal:NAME (in your terminal), or a command line; its name for the menu ("Open Cantata") */
static SxProgram *editor_program(const char *id)
{
    int n = 0;
    SxProgram **all = sx_programs_load(&n), *found = NULL;
    for (int i = 0; i < n && !found; i++)
        if (!strcmp(all[i]->id, id))
            found = sx_program_read(all[i]->file);
    sx_programs_free(all, n);
    return found;
}

static void editor_name(char *out, size_t n)
{
    const char *ed = sx_setting_get("bar", "music-editor");
    out[0] = 0;
    if (!ed || !*ed)
        return;
    if (strstr(ed, ".desktop")) {
        SxProgram *p = editor_program(ed);
        snprintf(out, n, "%s", p && p->name ? p->name : ed);
        if (p)
            sx_program_free(p);
        return;
    }
    if (!strncmp(ed, "terminal:", 9)) {
        snprintf(out, n, "%s", ed + 9);
        return;
    }
    char cmd[256];                      /* a command: the last word that isn't an option */
    snprintf(cmd, sizeof cmd, "%s", ed);
    for (char *tok = strtok(cmd, " \t"); tok; tok = strtok(NULL, " \t"))
        if (tok[0] != '-') {
            const char *base = strrchr(tok, '/');
            snprintf(out, n, "%s", base ? base + 1 : tok);
        }
}

static void editor_run(void)
{
    const char *ed = sx_setting_get("bar", "music-editor");
    if (!ed || !*ed)
        return;
    if (strstr(ed, ".desktop")) {
        SxProgram *p = editor_program(ed);
        if (p) {
            sx_program_run(p, NULL);
            sx_program_free(p);
        }
    } else if (!strncmp(ed, "terminal:", 9)) {
        char *argv[] = { (char *) ed + 9, NULL };
        sx_spawn_terminal(argv, NULL);
    } else {
        sx_spawn_sh(ed, NULL);
    }
}

static void on_music_raise(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    const MusicPlayer *p = music_player(music_current());
    if (p && !strcmp(p->id, "mpd"))
        editor_run();
    else
        music_raise();
}

static void on_music_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    music_follow((int) (intptr_t) data);
}

/* "The last one playing": nobody picked, nobody preferred (as Preferred player in slynxsys says it) */
static void on_music_any(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    music_follow(-1);
    if (!*music_preferred())
        return;
    sx_setting_remove("bar", "music-prefer");
    sx_settings_save(B.a, "bar");       /* every bar reads it again (on_settings) */
    music_prefer(NULL);
}

/* the players to pick from */
static void music_list(SxMenu *m, int cur)
{
    sx_menu_add_check(m, _("The last one playing"), !music_is_chosen(), on_music_any, NULL);
    for (int i = 0; i < music_count(); i++)
        sx_menu_add_check(m, music_player(i)->name, i == cur, on_music_pick, (void *) (intptr_t) i);
}

/* "Always prefer this one": the player followed, saved for all bars (bar 1's file); again: none */
static void on_music_prefer(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    const MusicPlayer *p = music_player(music_current());
    if (!p)
        return;
    if (music_is_preferred(p))
        sx_setting_remove("bar", "music-prefer");
    else
        sx_setting_put("bar", "music-prefer", p->id);
    sx_settings_save(B.a, "bar");       /* every bar reads it again (on_settings) */
    music_prefer(sx_setting_get("bar", "music-prefer"));
}

static void music_menu(SxWidget *cell)
{
    int cur = music_current();
    const MusicPlayer *p = music_player(cur);
    SxMenu *m = menu_new();
    if (!p) {                           /* nothing on the bus that speaks MPRIS, or not the chosen one */
        char gone[160];
        snprintf(gone, sizeof gone, _("%s isn't running"), music_waiting() ? music_waiting() : "");
        sx_menu_add(m, music_waiting() ? gone : _("No player"), NULL, NULL);
        sx_menu_disable(m, 0);
        if (music_waiting()) {
            sx_menu_add_separator(m);
            music_list(m, -1);
        }
        menu_show(m, cell);
        return;
    }
    char line[600];
    if (p->title[0]) {
        snprintf(line, sizeof line, "%s%s%s", p->artist, p->artist[0] ? " – " : "", p->title);
        sx_menu_add(m, line, NULL, NULL);             /* what plays: to read, not to click */
        sx_menu_disable(m, sx_menu_count(m) - 1);
        sx_menu_add_separator(m);
    }
    sx_menu_add(m, p->state == MUSIC_PLAYING ? _("Pause") : _("Play"), on_music, "PlayPause");
    if (!p->can_play && !p->can_pause)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Stop"), on_music, "Stop");
    sx_menu_add(m, _("Next"), on_music, "Next");
    if (!p->can_next)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Previous"), on_music, "Previous");
    if (!p->can_prev)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    if (music_count() > 1 || music_is_chosen()) {
        sx_menu_add_separator(m);
        music_list(m, cur);
        sx_menu_add_separator(m);
        sx_menu_add_check(m, _("Always prefer this one"), music_is_preferred(p), on_music_prefer, NULL);
    }
    if (p->can_raise) {
        sx_menu_add_separator(m);
        if (!strcmp(p->id, "mpd")) {   /* MPD: its playlist editor, "Open Cantata" */
            char word[100];
            editor_name(word, sizeof word);
            snprintf(line, sizeof line, _("Open %s"), word);
        } else {
            snprintf(line, sizeof line, _("Show %s"), p->name);
        }
        sx_menu_add(m, line, on_music_raise, NULL);
    }
    menu_show(m, cell);
}

/* ---- the keyboard: your layouts (System → Input), the one in use ticked. A click runs one line:
 *   setxkbmap -layout NAME ---- */
static void on_kbd_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int i = (int) (intptr_t) data;
    if (i >= 0 && i < B.n_kbd)
        sx_spawn((char *const[]) { "setxkbmap", "-layout", B.kbd_name[i], NULL }, NULL);
}

static void read_kbd(void);

static void kbd_menu(SxWidget *cell)
{
    read_kbd();                         /* the list as Input last kept it */
    SxMenu *m = menu_new();
    for (int i = 0; i < B.n_kbd; i++)
        sx_menu_add_check(m, B.kbd_name[i], i == B.kbd_group, on_kbd_pick, (void *) (intptr_t) i);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Keyboard settings …"), on_page, "system/input");
    menu_show(m, cell);
}

/* your layouts: "layout = my_keyboard,rs(yz)" in ~/.config/slynx/input; the one in use: X's layout
 * name (_XKB_RULES_NAMES, which setxkbmap writes; told by X when it changes, on_other) */
static void read_kbd(void)
{
    char now[256] = "", list[256] = "";
    Atom type;
    int fmt;
    unsigned long n = 0, after;
    unsigned char *p = NULL;
    if (XGetWindowProperty(B.a->dpy, B.a->root, atom("_XKB_RULES_NAMES"), 0, 1024, False, AnyPropertyType,
                           &type, &fmt, &n, &after, &p) == Success && p && fmt == 8) {
        /* rules, model, layout, …: one after the other, each ended by a 0 */
        const char *s = (const char *) p, *end = s + n;
        for (int field = 0; s < end && field < 3; field++) {
            if (field == 2)
                snprintf(now, sizeof now, "%.*s", (int) strcspn(s, ","), s);
            s += strlen(s) + 1;
        }
    }
    if (p)
        XFree(p);
    char path[1024], line[512];
    sx_config_path("slynx/input", path, sizeof path);
    FILE *f = fopen(path, "r");
    while (f && fgets(line, sizeof line, f)) {
        char key[32], val[256];
        if (sscanf(line, " %31[^= ] = %255s", key, val) == 2 && !strcmp(key, "layout"))
            snprintf(list, sizeof list, "%s", val);
    }
    if (f)
        fclose(f);
    if (!*list)
        snprintf(list, sizeof list, "%s", now);
    B.n_kbd = 0;
    B.kbd_group = -1;
    for (char *ls = list; ls && B.n_kbd < 4;) {
        char *lc = strchr(ls, ',');
        if (lc)
            *lc = 0;
        if (*ls) {
            snprintf(B.kbd_name[B.n_kbd], sizeof B.kbd_name[0], "%s", ls);
            if (!strcmp(ls, now))
                B.kbd_group = B.n_kbd;
            B.n_kbd++;
        }
        ls = lc ? lc + 1 : NULL;
    }
    snprintf(B.kbd->text, sizeof B.kbd->text, "%.159s", *now ? now : "?");     /* shown: cut on purpose */
    sx_widget_redraw(&B.kbd->base);
    sx_window_relayout(B.win);          /* another name may be longer */
}

/* ---- the volume, a click on the speaker: the output's name, a slider, mute, and the way to the
 * Sound page; under them every program playing with its own volume, and the microphone: who
 * records from it, and its Mute (Sound settings … has the rest). Outputs, a
 * program's output, the microphone's volume stay on the Sound page. Programs and microphone are
 * followed only while it's open (status_sound_more). Esc or a click outside closes it (a popup
 * does that itself); it follows changes made elsewhere and grows or shrinks as programs come
 * and go. ---- */
static struct {
    SxWindow *win;
    SxWidget *cell;                     /* the speaker it belongs to */
    SxWidget *name, *vol, *mute, *more;
    SxWidget *rule_p, *rule_m, *mic, *mic_mute;
    SxWidget *p_name[BAR_MAX_STREAMS], *p_vol[BAR_MAX_STREAMS];
    uint32_t p_index[BAR_MAX_STREAMS];
    int rows, has_mic;                  /* what it's sized for now */
} SP;

static void sp_paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxTheme *t = &B.a->theme;
    sx_rrect_border(c, &t->bg, &t->border, 0, 0, w->w, w->h, sx_line_px(B.a, t->radius), 1);   /* as a window: the switch shows on it */
}

static int sp_pad(void)
{
    return sx_pt(B.a, 9);
}

static int sp_width(void)
{
    return sx_pt(B.a, 255);
}

static int sp_height(int rows, int mic)
{
    int ch = sx_control_height(B.a), gap = sx_pt(B.a, 6), fh = sx_font_height(B.a->font);
    int h = 2 * sp_pad() + fh + gap + ch + gap + ch;
    if (rows)                           /* a line, then a row per program */
        h += 2 * gap + 1 + rows * ch + (rows - 1) * gap;
    if (mic)                            /* a line, the microphone and its Mute */
        h += 2 * gap + 1 + ch;
    return h;
}

static void sp_layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sp_pad(), gap = sx_pt(B.a, 6), ch = sx_control_height(B.a), fh = sx_font_height(B.a->font);
    int cw, chh, y = pad, inner = w->w - 2 * pad, nw = sx_pt(B.a, 72);
    sx_widget_place(SP.name, pad, y, inner, fh);
    y += fh + gap;
    sx_widget_place(SP.vol, pad, y, inner, ch);
    y += ch + gap;
    sx_widget_size(SP.mute, &cw, &chh);
    sx_widget_place(SP.mute, pad, y, cw, ch);
    sx_widget_size(SP.more, &cw, &chh);
    sx_widget_place(SP.more, w->w - pad - cw, y, cw, ch);
    y += ch;
    if (SP.rows) {
        y += gap;
        sx_widget_place(SP.rule_p, pad, y, inner, 1);
        y += 1 + gap;
    }
    for (int k = 0; k < SP.rows; k++) {
        sx_widget_place(SP.p_name[k], pad, y + (ch - fh) / 2, nw - gap, fh);
        sx_widget_place(SP.p_vol[k], pad + nw, y, inner - nw, ch);
        y += ch + gap;
    }
    if (SP.rows)
        y -= gap;
    if (SP.has_mic) {
        y += gap;
        sx_widget_place(SP.rule_m, pad, y, inner, 1);
        y += 1 + gap;
        sx_widget_size(SP.mic_mute, &cw, &chh);
        sx_widget_place(SP.mic_mute, w->w - pad - cw, y, cw, ch);
        sx_widget_place(SP.mic, pad, y + (ch - fh) / 2, inner - cw - gap, fh);
    }
}

/* where it goes: beside the speaker, lying bars centred on it */
static void sp_place(int pw, int ph, int *x, int *y)
{
    beside(SP.cell, pw, ph, sx_pt(B.a, 3), x, y);
    if (!standing())
        *x += SP.cell->w / 2 - pw / 2;
}

/* a program's name, short enough for its place */
static void sp_short(char *out, size_t n, const char *name)
{
    if (strlen(name) <= 14) {
        snprintf(out, n, "%s", name);
        return;
    }
    snprintf(out, n, "%.13s…", name);
}

/* what the sound server says now, onto the popup (not while a slider is held: it is the one
 * changing it); a program more or less, or the microphone come or gone: its size too */
static void sp_update(void)
{
    if (!SP.win)
        return;
    const BarSound *s = status_sound();
    const BarSoundMore *m = status_sound_more_now();
    sx_label_set(SP.name, s->ok ? s->desc : _("No sound server"));
    if (!SP.vol->pressed)
        sx_slider_set(SP.vol, s->percent > 100 ? 100 : s->percent);
    sx_check_set(SP.mute, s->mute);
    sx_widget_disable(SP.vol, !s->ok);
    sx_widget_disable(SP.mute, !s->ok);
    int rows = s->ok ? m->n : 0, mic = s->ok && m->mic;
    for (int k = 0; k < BAR_MAX_STREAMS; k++) {
        int on = k < rows;
        sx_widget_show(SP.p_name[k], on);
        sx_widget_show(SP.p_vol[k], on);
        if (!on)
            continue;
        char nm[80];
        sp_short(nm, sizeof nm, m->s[k].name);
        sx_label_set(SP.p_name[k], nm);
        if (!SP.p_vol[k]->pressed || SP.p_index[k] != m->s[k].index)
            sx_slider_set(SP.p_vol[k], m->s[k].percent > 100 ? 100 : m->s[k].percent);
        SP.p_index[k] = m->s[k].index;
    }
    sx_widget_show(SP.rule_p, rows > 0);
    sx_widget_show(SP.rule_m, mic);
    sx_widget_show(SP.mic, mic);
    sx_widget_show(SP.mic_mute, mic);
    if (mic) {                          /* "Microphone · in use by Discord", its Mute beside it */
        char line[256];
        if (m->mic_users[0]) {
            char use[160];
            snprintf(use, sizeof use, _("in use by %s"), m->mic_users);
            snprintf(line, sizeof line, "%s · %s", _("Microphone"), use);
        } else {
            snprintf(line, sizeof line, "%s", _("Microphone"));
        }
        sx_label_set(SP.mic, line);
        sx_check_set(SP.mic_mute, m->mic == 2);
    }
    if (rows != SP.rows || mic != SP.has_mic) {
        SP.rows = rows;
        SP.has_mic = mic;
        int pw = sp_width(), ph = sp_height(rows, mic), x, y;
        sp_place(pw, ph, &x, &y);
        sx_window_move(SP.win, x, y, pw, ph);
        SP.win->w = pw, SP.win->h = ph;
        sx_window_relayout(SP.win);
    }
    sx_window_redraw(SP.win);
}

static void sp_on_vol(SxWidget *w, void *data)
{
    (void) data;
    status_volume_set(sx_slider_get(w));
}

static void sp_on_stream(SxWidget *w, void *data)
{
    int k = (int) (intptr_t) data;
    status_stream_volume(SP.p_index[k], sx_slider_get(w));
}

static void sp_on_mute(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w) != status_sound()->mute)
        status_mute_toggle();
}

static void sp_on_mic_mute(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w) != (status_sound_more_now()->mic == 2))
        status_mic_mute(sx_check_get(w));
}

static void sp_on_more(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "slynxsys", "--page", "system/sound", NULL };
    sx_spawn(argv, NULL);
    sx_window_close(SP.win);
}

static void sp_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    SP.win = NULL;                      /* its widgets went with it */
    status_sound_more(0);               /* programs and microphone: no longer followed */
}

static void sound_popup(SxWidget *cell)
{
    if (SP.win) {
        sx_window_close(SP.win);
        return;
    }
    SP.cell = cell;
    SP.rows = SP.has_mic = 0;
    int pw = sp_width(), ph = sp_height(0, 0), x, y;
    sp_place(pw, ph, &x, &y);
    SP.win = sx_popup_new(B.a, x, y, pw, ph, sp_paint, NULL, NULL);
    if (!SP.win)
        return;
    SP.win->on_destroy = sp_gone;
    const BarSound *s = status_sound();
    SP.name = sx_label_new(SP.win, s->ok ? s->desc : _("No sound server"), SX_LABEL_NORMAL);
    SP.vol = sx_slider_new(SP.win, 0, 100, s->percent > 100 ? 100 : s->percent, "%");
    sx_widget_on_change(SP.vol, sp_on_vol, NULL);
    SP.mute = sx_toggle_new(SP.win, _("Mute"), s->mute);
    sx_widget_on_change(SP.mute, sp_on_mute, NULL);
    SP.more = sx_button_new(SP.win, _("Sound settings …"), SX_BUTTON_NORMAL);
    sx_widget_on_change(SP.more, sp_on_more, NULL);
    SP.rule_p = sx_rule_new(SP.win);
    for (int k = 0; k < BAR_MAX_STREAMS; k++) {
        SP.p_name[k] = sx_label_new(SP.win, "", SX_LABEL_NORMAL);
        SP.p_vol[k] = sx_slider_new(SP.win, 0, 100, 0, "%");
        sx_widget_on_change(SP.p_vol[k], sp_on_stream, (void *) (intptr_t) k);
    }
    SP.rule_m = sx_rule_new(SP.win);
    SP.mic = sx_label_new(SP.win, "", SX_LABEL_NORMAL);
    SP.mic_mute = sx_toggle_new(SP.win, _("Mute"), 0);
    sx_widget_on_change(SP.mic_mute, sp_on_mic_mute, NULL);
    SP.win->layout = sp_layout;
    status_sound_more(1);               /* the programs and the microphone, from now on */
    sp_update();
    sx_window_relayout(SP.win);
    sx_window_focus(SP.win, SP.vol);    /* ← → at once */
}

/* ---- the screens' colour temperature, a click on its widget: a slider, warm on or off, the way to the
 * Screen page. By hand only (lib/temperature.c). ---- */
static struct {
    SxWindow *win;
    SxWidget *cell;                     /* the widget it belongs to */
    SxWidget *name, *kelvin, *warm, *more;
} TP;

/* it changed, here or elsewhere: the widget and the open popup show it */
static void temp_changed(void)
{
    int k = sx_temperature();
    sx_widget_redraw(&B.temp->base);
    if (!TP.win)
        return;
    if (!TP.kelvin->pressed)
        sx_slider_set(TP.kelvin, k);
    sx_check_set(TP.warm, k < SX_KELVIN_NEUTRAL);
    sx_window_redraw(TP.win);
}

static void tp_layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sp_pad(), gap = sx_pt(B.a, 6), ch = sx_control_height(B.a), fh = sx_font_height(B.a->font);
    int cw, chh, y = pad, inner = w->w - 2 * pad;
    sx_widget_place(TP.name, pad, y, inner, fh);
    y += fh + gap;
    sx_widget_place(TP.kelvin, pad, y, inner, ch);
    y += ch + gap;
    sx_widget_size(TP.warm, &cw, &chh);
    sx_widget_place(TP.warm, pad, y, cw, ch);
    sx_widget_size(TP.more, &cw, &chh);
    sx_widget_place(TP.more, w->w - pad - cw, y, cw, ch);
}

static void tp_on_kelvin(SxWidget *w, void *data)
{
    (void) data;
    sx_temperature_set(B.a, sx_slider_get(w));
    temp_changed();
}

static void tp_on_warm(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w) != (sx_temperature() < SX_KELVIN_NEUTRAL))
        sx_temperature_toggle(B.a);
    temp_changed();
}

static void tp_on_more(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "slynxsys", "--page", "desktop/appearance/Screen", NULL };
    sx_spawn(argv, NULL);
    sx_window_close(TP.win);
}

static void tp_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    TP.win = NULL;                      /* its widgets went with it */
}

static void temp_popup(SxWidget *cell)
{
    if (TP.win) {
        sx_window_close(TP.win);
        return;
    }
    int k = sx_temperature(), pw = sp_width(), ph = sp_height(0, 0), x, y;
    beside(cell, pw, ph, sx_pt(B.a, 3), &x, &y);
    if (!standing())
        x += cell->w / 2 - pw / 2;
    TP.win = sx_popup_new(B.a, x, y, pw, ph, sp_paint, NULL, NULL);
    if (!TP.win)
        return;
    TP.cell = cell;
    TP.win->on_destroy = tp_gone;
    TP.name = sx_label_new(TP.win, _("Colour temperature"), SX_LABEL_NORMAL);
    TP.kelvin = sx_slider_new(TP.win, SX_KELVIN_WARMEST, SX_KELVIN_NEUTRAL, k, "K");
    sx_slider_step(TP.kelvin, SX_KELVIN_STEP);
    sx_widget_on_change(TP.kelvin, tp_on_kelvin, NULL);
    TP.warm = sx_toggle_new(TP.win, _("Warm"), k < SX_KELVIN_NEUTRAL);
    sx_widget_on_change(TP.warm, tp_on_warm, NULL);
    TP.more = sx_button_new(TP.win, _("Screen settings …"), SX_BUTTON_NORMAL);
    sx_widget_on_change(TP.more, tp_on_more, NULL);
    TP.win->layout = tp_layout;
    sx_window_relayout(TP.win);
    sx_window_focus(TP.win, TP.kelvin);     /* ← → at once */
}

/* ---- Bluetooth: BlueZ followed (bt.c, slynxsys's own code) only while the widget is on this bar.
 * A click: a popup like the volume one (on or off, the paired devices each with its switch,
 * Send a file…, Bluetooth settings…); a right click: the same as a menu, with Search for devices…
 * and Remove from the bar. Pairing stays on slynxsys's Bluetooth tab (its agent answers the codes);
 * sending is slynx-btsend's. What BlueZ says no to comes as a notification. ---- */
#define BTP_MAX 8                       /* paired devices in the popup */
static void status_show(void);
static struct {
    SxWindow *win;
    SxWidget *cell;
    SxWidget *power, *rule_d, *none, *rule_b, *send, *more;
    SxWidget *dev[BTP_MAX];
    char path[BTP_MAX][128];            /* each switch's device */
    int rows;                           /* what it's sized for now */
} BTP;

static char BT_WHO[160];                /* the device being connected or disconnected, for a no */

static int bt_by_name(const void *x, const void *y)
{
    return strcasecmp(B.bt_dev[*(const int *) x].name, B.bt_dev[*(const int *) y].name);
}

/* the paired devices' indexes in B.bt_dev, by name: a device connecting doesn't move under the mouse */
static int bt_paired(int *idx, int max)
{
    int n = 0;
    for (int i = 0; i < B.bt_n && n < max; i++)
        if (B.bt_dev[i].paired)
            idx[n++] = i;
    qsort(idx, (size_t) n, sizeof *idx, bt_by_name);
    return n;
}

static void bt_label(const BtDev *d, char *out, size_t n)   /* "Pixel 7 · 80 %" */
{
    if (d->battery >= 0)
        snprintf(out, n, "%.100s · %d %%", d->name, d->battery);
    else
        snprintf(out, n, "%.100s", d->name);
}

static void bt_changed(void);

static void bt_said(int ok, const char *why)
{
    if (!ok)
        status_notify(*BT_WHO ? BT_WHO : _("Bluetooth"), *why ? why : _("Bluetooth said no."));
    bt_changed();                       /* a no changes nothing at BlueZ: the switches back as they are */
}

static void bt_toggle_power(void)
{
    snprintf(BT_WHO, sizeof BT_WHO, "%s", _("Bluetooth"));
    bt_power(!B.bt_ad.powered, bt_said);
}

static void bt_toggle_dev(const char *path)
{
    for (int i = 0; i < B.bt_n; i++) {
        const BtDev *d = &B.bt_dev[i];
        if (strcmp(d->path, path))
            continue;
        snprintf(BT_WHO, sizeof BT_WHO, d->connected ? _("%.100s didn't disconnect") : _("%.100s didn't connect"), d->name);
        (d->connected ? bt_disconnect : bt_connect)(d->path, bt_said);
        return;
    }
}

static void bt_send_file(void)
{
    char *argv[] = { "slynx-btsend", NULL };
    sx_spawn(argv, NULL);
}

static void btp_paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxTheme *t = &B.a->theme;
    sx_rrect_border(c, &t->bg, &t->border, 0, 0, w->w, w->h, sx_line_px(B.a, t->radius), 1);
}

static int btp_height(int rows)
{
    int pad = sp_pad(), gap = sx_pt(B.a, 6), ch = sx_control_height(B.a);
    return 2 * pad + ch + 2 * gap + 1 + (rows ? rows * ch + (rows - 1) * gap : ch) + 2 * gap + 1 + ch;
}

static void btp_layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = sp_pad(), gap = sx_pt(B.a, 6), ch = sx_control_height(B.a), cw, chh;
    int y = pad, inner = w->w - 2 * pad;
    sx_widget_place(BTP.power, pad, y, inner, ch);
    y += ch + gap;
    sx_widget_place(BTP.rule_d, pad, y, inner, 1);
    y += 1 + gap;
    if (!BTP.rows) {
        sx_widget_place(BTP.none, pad, y, inner, ch);
        y += ch;
    }
    for (int k = 0; k < BTP.rows; k++) {
        sx_widget_place(BTP.dev[k], pad, y, inner, ch);
        y += ch + (k + 1 < BTP.rows ? gap : 0);
    }
    y += gap;
    sx_widget_place(BTP.rule_b, pad, y, inner, 1);
    y += 1 + gap;
    sx_widget_size(BTP.send, &cw, &chh);
    sx_widget_place(BTP.send, pad, y, cw, ch);
    sx_widget_size(BTP.more, &cw, &chh);
    sx_widget_place(BTP.more, w->w - pad - cw, y, cw, ch);
}

static void btp_place(int pw, int ph, int *x, int *y)
{
    beside(BTP.cell, pw, ph, sx_pt(B.a, 3), x, y);
    if (!standing())
        *x += BTP.cell->w / 2 - pw / 2;
}

/* what BlueZ says now, onto the popup; a device more or less: its size too */
static void btp_update(void)
{
    if (!BTP.win)
        return;
    int idx[BTP_MAX], rows = bt_paired(idx, BTP_MAX), on = B.bt_ad.powered;
    sx_check_set(BTP.power, on);
    sx_widget_show(BTP.none, !rows);
    for (int k = 0; k < BTP_MAX; k++) {
        sx_widget_show(BTP.dev[k], k < rows);
        if (k >= rows)
            continue;
        const BtDev *d = &B.bt_dev[idx[k]];
        char label[160];
        bt_label(d, label, sizeof label);
        sx_check_set_text(BTP.dev[k], label);
        sx_check_set(BTP.dev[k], d->connected);
        sx_widget_disable(BTP.dev[k], !on || d->blocked);
        snprintf(BTP.path[k], sizeof BTP.path[k], "%s", d->path);
    }
    sx_widget_disable(BTP.send, !on || !rows);
    if (rows != BTP.rows) {
        BTP.rows = rows;
        int pw = sp_width(), ph = btp_height(rows), x, y;
        btp_place(pw, ph, &x, &y);
        sx_window_move(BTP.win, x, y, pw, ph);
        BTP.win->w = pw, BTP.win->h = ph;
        sx_window_relayout(BTP.win);
    }
    sx_window_redraw(BTP.win);
}

static void btp_on_power(SxWidget *w, void *data)
{
    (void) data;
    if (sx_check_get(w) != B.bt_ad.powered)
        bt_toggle_power();
}

static void btp_on_dev(SxWidget *w, void *data)
{
    int k = (int) (intptr_t) data;
    (void) w;
    if (k >= 0 && k < BTP.rows)
        bt_toggle_dev(BTP.path[k]);
}

static void btp_on_send(SxWidget *w, void *data)
{
    (void) w; (void) data;
    bt_send_file();
    sx_window_close(BTP.win);
}

static void btp_on_more(SxWidget *w, void *data)
{
    (void) w; (void) data;
    char *argv[] = { "slynxsys", "--page", "system/network/Bluetooth", NULL };
    sx_spawn(argv, NULL);
    sx_window_close(BTP.win);
}

static void btp_gone(SxWindow *w, void *data)
{
    (void) w; (void) data;
    BTP.win = NULL;
}

static void bt_popup(SxWidget *cell)
{
    if (BTP.win) {
        sx_window_close(BTP.win);
        return;
    }
    BTP.cell = cell;
    BTP.rows = -1;                      /* btp_update sizes it */
    int pw = sp_width(), ph = btp_height(0), x, y;
    btp_place(pw, ph, &x, &y);
    BTP.win = sx_popup_new(B.a, x, y, pw, ph, btp_paint, NULL, NULL);
    if (!BTP.win)
        return;
    BTP.win->on_destroy = btp_gone;
    BTP.power = sx_toggle_new(BTP.win, _("Bluetooth"), B.bt_ad.powered);
    sx_widget_on_change(BTP.power, btp_on_power, NULL);
    BTP.rule_d = sx_rule_new(BTP.win);
    BTP.none = sx_label_new(BTP.win, _("No paired devices"), SX_LABEL_DIM);
    for (int k = 0; k < BTP_MAX; k++) {
        BTP.dev[k] = sx_toggle_new(BTP.win, "", 0);
        sx_widget_on_change(BTP.dev[k], btp_on_dev, (void *) (intptr_t) k);
    }
    BTP.rule_b = sx_rule_new(BTP.win);
    BTP.send = sx_button_new(BTP.win, _("Send a file …"), SX_BUTTON_NORMAL);
    sx_widget_on_change(BTP.send, btp_on_send, NULL);
    BTP.more = sx_button_new(BTP.win, _("Bluetooth settings …"), SX_BUTTON_NORMAL);
    sx_widget_on_change(BTP.more, btp_on_more, NULL);
    BTP.win->layout = btp_layout;
    btp_update();
    sx_window_relayout(BTP.win);
    sx_window_focus(BTP.win, BTP.power);
}

/* the right click: random_guy's one column, as blueman-applet's */
static void on_bt_menu(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    const char *what = data;
    if (!strcmp(what, "power"))
        bt_toggle_power();
    else if (!strcmp(what, "send"))
        bt_send_file();
}

static char BT_MENU_PATH[BT_MAX][128];  /* the menu's devices (BlueZ may be read again while it is open) */

static void on_bt_dev(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int j = (int) (intptr_t) data;
    if (j >= 0 && j < BT_MAX && *BT_MENU_PATH[j])
        bt_toggle_dev(BT_MENU_PATH[j]);
}

static void on_bt_remove(SxMenu *m, int item, void *data)
{
    (void) m; (void) item; (void) data;
    LayoutEnt e[LAYOUT_MAX];
    int n = layout_read(B.prog, B.n, e, LAYOUT_MAX), k = 0;
    for (int i = 0; i < n; i++)
        if (e[i].kind != L_BT)
            e[k++] = e[i];
    layout_put(B.prog, e, k);
    sx_settings_save(B.a, B.prog);      /* every bar and slynxsys hear of it; ours takes it as they do */
}

static void bt_menu(SxWidget *cell)
{
    SxMenu *m = menu_new();
    int on = B.bt_ad.powered, idx[BT_MAX], n = bt_paired(idx, BT_MAX), any = 0;
    sx_menu_add_check(m, _("Bluetooth on"), on, on_bt_menu, "power");
    sx_menu_add_separator(m);
    for (int j = 0; j < n; j++) {
        int i = idx[j];
        const BtDev *d = &B.bt_dev[i];
        char label[160];
        bt_label(d, label, sizeof label);
        snprintf(BT_MENU_PATH[j], sizeof BT_MENU_PATH[j], "%s", d->path);
        sx_menu_add_check(m, label, d->connected, on_bt_dev, (void *) (intptr_t) j);
        if (!on || d->blocked)
            sx_menu_disable(m, sx_menu_count(m) - 1);
        any = 1;
    }
    if (!any) {
        sx_menu_add(m, _("No paired devices yet"), NULL, NULL);
        sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Search for devices …"), on_page, "system/network/Bluetooth/Search");
    sx_menu_add(m, _("Send a file …"), on_bt_menu, "send");
    if (!on || !any)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Bluetooth settings …"), on_page, "system/network/Bluetooth");
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Remove from the bar"), on_bt_remove, NULL);
    menu_show(m, cell);
}

/* BlueZ said something changed: read again a moment later (once for a burst), without waiting */
static int BT_SOON;

static void bt_got(const BtAdapter *a, const BtDev *dev, int n)
{
    int was = B.bt_ad.present;
    B.bt_ad = *a;
    B.bt_n = n > BT_MAX ? BT_MAX : n;
    if (B.bt_n)
        memcpy(B.bt_dev, dev, sizeof B.bt_dev[0] * (size_t) B.bt_n);
    if (was != a->present)
        status_show();
    sx_widget_redraw(&B.bt->base);
    btp_update();
}

static void bt_read_now(SxApp *a, void *data)
{
    (void) a; (void) data;
    BT_SOON = 0;
    bt_read_async(bt_got);
}

static void bt_changed(void)
{
    if (!BT_SOON)
        BT_SOON = sx_after(B.a, 300, bt_read_now, NULL);
}

static void bt_start(void)
{
    if (B.bt_on || !B.sh_bt)
        return;
    B.bt_on = bt_init(B.a, bt_changed, 0) ? 1 : -1;     /* no agent: pairing is slynxsys's; tried once */
    if (B.bt_on > 0)
        bt_read_async(bt_got);
}

/* ---- clicks ---- */
static void launch(SxProgram *p)
{
    char **argv = p ? sx_program_argv(p, NULL) : NULL;
    if (argv)
        sx_spawn(argv, NULL);
    sx_strv_free(argv);
}


/* a right click on a window's button: the window's menu (slynxnav, as on its title bar), beside the
 * bar; it knows this bar for "Add to a bar…" */
static void task_menu(SxWidget *w)
{
    Cell *k = (Cell *) w;
    if (k->index >= B.n_tasks)
        return;
    static const char *const EDGE_NAME[] = { "bottom", "top", "left", "right" };
    int x, y;
    edge_point(w, &x, &y);
    char id[24], xs[16], ys[16], bar[8];
    snprintf(id, sizeof id, "%lu", (unsigned long) B.task_win[k->index]);
    snprintf(xs, sizeof xs, "%d", x);
    snprintf(ys, sizeof ys, "%d", y);
    snprintf(bar, sizeof bar, "%d", B.n);
    char *argv[] = { "slynxnav", "--window", id, xs, ys, bar, (char *) EDGE_NAME[B.edge], NULL };
    sx_spawn(argv, NULL);
}

static void on_drawer_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    launch(data);
}

/* a drawer's programs into m */
static void drawer_fill(SxMenu *m, const LayoutEnt *e)
{
    for (int a = 0; a < e->n_apps; a++)
        for (int p = 0; p < B.n_apps; p++)
            if (!strcmp(B.apps[p]->id, e->apps[a])) {
                sx_menu_add(m, B.apps[p]->name, on_drawer_pick, B.apps[p]);
                break;
            }
}

/* a drawer's programs, beside the bar at it */
static void drawer_menu(SxWidget *w)
{
    Cell *k = (Cell *) w;
    if (k->index >= B.n_pins)
        return;
    SxMenu *m = menu_new();
    drawer_fill(m, &B.ent[B.pin_ent[k->index]]);
    menu_show(m, w);
}

static void send_wm(Window w, Atom type, long l0)
{
    XEvent ev = { .xclient = { .type = ClientMessage, .window = w, .message_type = type, .format = 32,
                               .data.l = { l0, CurrentTime, 0 } } };
    XSendEvent(B.a->dpy, B.a->root, False, SubstructureRedirectMask | SubstructureNotifyMask, &ev);
    XFlush(B.a->dpy);
}

/* ---- the workspace flyout (desk-flyout, off by default): the mouse resting on a workspace's
 * number shows that workspace small, beside the bar: each window a frame where it is, its icon and
 * its title, the one in front marked; a click on one goes to it (slynx-wm goes to its workspace),
 * elsewhere to the workspace. Only where the windows are: slynx-wm hides other workspaces'
 * windows, so there are no pictures of them, and keeping some would be bloat ---- */
#define FLY_MAX 32
static struct {
    SxWindow *win;
    int desk;                           /* the one shown, -1 none */
    int want;                           /* the number the mouse rests on, -1 none … */
    long long since;                    /* … since when (ms) */
    int ticking;
    int fx, fy, fw, fh;                 /* the flyout on the screen */
    int n;
    Window id[FLY_MAX];
    int x[FLY_MAX], y[FLY_MAX], w[FLY_MAX], h[FLY_MAX];     /* each window's frame on the screen */
    char title[FLY_MAX][96], letter[FLY_MAX][2];
    SxImage *icon[FLY_MAX];
    int active[FLY_MAX];
} FLY = { .desk = -1, .want = -1 };

static void fly_close(void)
{
    if (FLY.win) {
        FLY.win->data = NULL;
        sx_window_close(FLY.win);
    }
    FLY.win = NULL;
    for (int i = 0; i < FLY.n; i++)
        if (FLY.icon[i])
            sx_image_free(FLY.icon[i]);
    FLY.n = 0;
    FLY.desk = -1;
}

/* the screen's rectangle into the flyout's, scaled */
static void fly_scale(const SxWindow *w, int pad, int *x, int *y, int *ww, int *hh)
{
    int sw = DisplayWidth(B.a->dpy, B.a->screen), sh = DisplayHeight(B.a->dpy, B.a->screen);
    int iw = w->w - 2 * pad, ih = w->h - 2 * pad;
    *x = pad + (int) ((long) *x * iw / sw), *y = pad + (int) ((long) *y * ih / sh);
    *ww = (int) ((long) *ww * iw / sw), *hh = (int) ((long) *hh * ih / sh);
}

static void fly_paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxApp *a = B.a;
    SxTheme *t = &a->theme;
    int pad = sx_pt(a, 6);
    sx_rrect_border(c, &t->bg, &t->border, 0, 0, w->w, w->h, sx_line_px(a, t->radius), 1);
    sx_fill(c, &t->sidebar, pad, pad, w->w - 2 * pad, w->h - 2 * pad);     /* the screen */
    if (!FLY.n) {
        const char *e = _("Empty");
        int tw = sx_text_width(a, a->font_small, e);
        sx_text(c, a->font_small, &t->dim, (w->w - tw) / 2, (w->h - sx_font_height(a->font_small)) / 2, e);
        return;
    }
    for (int i = 0; i < FLY.n; i++) {   /* bottom to top, as they lie */
        int x = FLY.x[i], y = FLY.y[i], ww = FLY.w[i], hh = FLY.h[i];
        fly_scale(w, pad, &x, &y, &ww, &hh);
        if (ww < 4 || hh < 4)
            continue;
        sx_fill(c, FLY.active[i] ? &t->accent : &t->border, x, y, ww, hh);
        sx_fill(c, &t->surface, x + 1, y + 1, ww - 2, hh - 2);
        int is = sx_pt(a, 12) < hh - sx_pt(a, 3) ? sx_pt(a, 12) : hh - sx_pt(a, 3), ix = x + sx_pt(a, 2.25), iy = y + sx_pt(a, 2.25);
        if (is >= sx_pt(a, 6) && FLY.icon[i])
            sx_image_draw(c, FLY.icon[i], ix, iy, is, is);
        int tx = ix + (is >= sx_pt(a, 6) ? is + sx_pt(a, 3) : 0), room = x + ww - tx - sx_pt(a, 2.25);
        if (room > sx_pt(a, 15) && hh >= sx_font_height(a->font_small) + sx_pt(a, 3)) {
            char fit[120];
            sx_text_fit(a, a->font_small, FLY.title[i], room, fit, sizeof fit);
            sx_text(c, a->font_small, &t->fg, tx, iy, fit);
        }
    }
}

/* a click: on a window (the topmost there) it goes to it, elsewhere to the workspace */
static void fly_press(SxWidget *wd, int px, int py, int button)
{
    if (button != Button1 || FLY.desk < 0)
        return;
    int pad = sx_pt(B.a, 6);
    Window pick = None;
    for (int i = FLY.n - 1; i >= 0 && !pick; i--) {
        int x = FLY.x[i], y = FLY.y[i], ww = FLY.w[i], hh = FLY.h[i];
        fly_scale(wd->win, pad, &x, &y, &ww, &hh);
        if (px >= x && py >= y && px < x + ww && py < y + hh)
            pick = FLY.id[i];
    }
    if (pick)
        send_wm(pick, atom("_NET_ACTIVE_WINDOW"), 2);
    else
        send_wm(B.a->root, atom("_NET_CURRENT_DESKTOP"), FLY.desk);
    fly_close();
}

static const SxClass FLY_VIEW = { .name = "workspace flyout", .press = fly_press };

static void fly_open(int desk)
{
    fly_close();
    if (desk < 0 || desk >= B.n_desks || !B.desk[desk])
        return;
    /* that workspace's windows, bottom to top; minimised ones aren't there to see */
    unsigned long n = 0, na = 0;
    Window *list = prop(B.a->root, atom("_NET_CLIENT_LIST_STACKING"), XA_WINDOW, &n);
    if (!list)
        list = prop(B.a->root, atom("_NET_CLIENT_LIST"), XA_WINDOW, &n);
    Window *act = prop(B.a->root, atom("_NET_ACTIVE_WINDOW"), XA_WINDOW, &na);
    Window active = act && na ? act[0] : None;
    for (unsigned long i = 0; list && i < n && FLY.n < FLY_MAX; i++) {
        long d = card(list[i], "_NET_WM_DESKTOP", -1);
        if ((d != desk && d != 0xFFFFFFFFL) || minimized(list[i]))
            continue;
        XWindowAttributes wa;
        Window child;
        int rx, ry;
        if (!XGetWindowAttributes(B.a->dpy, list[i], &wa) ||
            !XTranslateCoordinates(B.a->dpy, list[i], B.a->root, 0, 0, &rx, &ry, &child))
            continue;
        unsigned long ne = 0;           /* its frame around it (slynx-wm says how wide) */
        long *ext = (long *) prop(list[i], atom("_NET_FRAME_EXTENTS"), XA_CARDINAL, &ne);
        long l = 0, r = 0, top = 0, bot = 0;
        if (ext && ne == 4)
            l = ext[0], r = ext[1], top = ext[2], bot = ext[3];
        if (ext)
            XFree(ext);
        int k = FLY.n++;
        FLY.id[k] = list[i];
        FLY.x[k] = rx - (int) l, FLY.y[k] = ry - (int) top;
        FLY.w[k] = wa.width + (int) (l + r), FLY.h[k] = wa.height + (int) (top + bot);
        title_of(list[i], FLY.title[k], sizeof FLY.title[0]);
        FLY.icon[k] = icon_of(list[i], FLY.letter[k], FLY.title[k]);
        FLY.active[k] = list[i] == active;
    }
    if (list)
        XFree(list);
    if (act)
        XFree(act);
    int sw = DisplayWidth(B.a->dpy, B.a->screen), sh = DisplayHeight(B.a->dpy, B.a->screen);
    int pw = sx_pt(B.a, 225), ph = pw * sh / sw + 2 * sx_pt(B.a, 6) - 2 * sx_pt(B.a, 6) * sh / sw;
    beside(&B.desk[desk]->base, pw, ph, sx_pt(B.a, 3), &FLY.fx, &FLY.fy);
    FLY.fw = pw, FLY.fh = ph;
    FLY.win = sx_bubble_new(B.a, FLY.fx, FLY.fy, pw, ph, fly_paint, NULL, &FLY);
    if (!FLY.win)
        return;
    SxWidget *view = calloc(1, sizeof *view);
    view->cls = &FLY_VIEW;
    view->visible = 1;
    sx_window_add(FLY.win, view);
    sx_widget_place(view, 0, 0, pw, ph);
    FLY.desk = desk;
}

/* while the mouse is near: on a number long enough (0.4 s), its flyout; on the flyout, it stays;
 * anywhere else, it goes and nothing is watched any more */
static void fly_tick(SxApp *app, void *data)
{
    (void) data;
    Window r, ch;
    int px, py, wx, wy;
    unsigned mask;
    XQueryPointer(app->dpy, app->root, &r, &ch, &px, &py, &wx, &wy, &mask);
    int over = -1;
    for (int i = 0; i < B.n_desks; i++) {
        SxWidget *c = &B.desk[i]->base;
        if (px >= B.bx + c->x && py >= B.by + c->y && px < B.bx + c->x + c->w && py < B.by + c->y + c->h)
            over = i;
    }
    int on_fly = FLY.win && px >= FLY.fx && py >= FLY.fy && px < FLY.fx + FLY.fw && py < FLY.fy + FLY.fh;
    if (over < 0 && !on_fly) {
        fly_close();
        FLY.want = -1;
        FLY.ticking = 0;
        return;
    }
    if (over >= 0 && over != FLY.want) {
        FLY.want = over;
        FLY.since = sx_now_ms();
    }
    if (over >= 0 && over != FLY.desk && sx_now_ms() - FLY.since >= 400)
        fly_open(over);
    sx_after(app, 120, fly_tick, NULL);
}

static void fly_hover(int desk)
{
    if (desk != FLY.want) {
        FLY.want = desk;
        FLY.since = sx_now_ms();
    }
    if (!FLY.ticking) {
        FLY.ticking = 1;
        sx_after(B.a, 120, fly_tick, NULL);
    }
}

static void on_group_pick(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    send_wm((Window) (uintptr_t) data, atom("_NET_ACTIVE_WINDOW"), 2);     /* to the front */
}

/* a program's windows on this workspace into m, to pick one */
static void group_fill(SxMenu *m, const char *cls, int ws)
{
    unsigned long n;
    Window *got = prop(B.a->root, atom("_NET_CLIENT_LIST"), XA_WINDOW, &n);
    for (unsigned long i = 0; got && i < n; i++) {
        char c[64], title[160];
        class_of(got[i], c, sizeof c);
        if (strcmp(c, cls) || skips_bar(got[i]) || (ws < 0 ? !on_this_desk(got[i]) : card(got[i], "_NET_WM_DESKTOP", -1) != ws))
            continue;
        title_of(got[i], title, sizeof title);
        sx_menu_add(m, *title ? title : cls, on_group_pick, (void *) (uintptr_t) got[i]);
        if (minimized(got[i]))          /* minimised: quiet, as its button is (brobr; XFCE does it) */
            sx_menu_dim(m, sx_menu_count(m) - 1);
    }
    if (got)
        XFree(got);
}

/* a grouped button: its program's windows on this workspace, to pick one */
static void group_menu(SxWidget *w)
{
    Cell *k = (Cell *) w;
    if (k->index >= B.n_tasks)
        return;
    SxMenu *m = menu_new();
    group_fill(m, B.task_class[k->index], k->ws);
    menu_show(m, w);
}

/* a »: what didn't fit. The launchers' (index 0): launchers, drawers as submenus; the windows'
 * (1): windows, a grouped program as a submenu of its windows */
static void more_menu(SxWidget *w)
{
    Cell *k = (Cell *) w;
    SxMenu *m = menu_new();
    if (k->index == 0) {
        for (int p = B.pin_shown; p < B.n_pins; p++) {
            const LayoutEnt *e = &B.ent[B.pin_ent[p]];
            if (e->kind == L_DRAWER) {
                SxMenu *sub = sx_menu_new(B.a);
                drawer_fill(sub, e);
                sx_menu_add_sub(m, e->id, sub);
            } else {
                sx_menu_add(m, B.pin_app[p]->name, on_drawer_pick, B.pin_app[p]);
            }
        }
    } else {
        for (int t = B.task_shown; t < B.n_tasks; t++) {
            Cell *c = B.task[t];
            if (c->count > 1) {
                SxMenu *sub = sx_menu_new(B.a);
                group_fill(sub, B.task_class[t], c->ws);
                sx_menu_add_sub(m, c->text, sub);
            } else {
                sx_menu_add(m, *c->text ? c->text : B.task_class[t], on_group_pick,
                            (void *) (uintptr_t) B.task_win[t]);
            }
        }
    }
    menu_show(m, w);
}

/* ---- the bell: do not disturb (lib/quiet.c). A click: until switched off, or off again; the right button: for a time ---- */
static void quiet_show(SxApp *a, void *data)
{
    (void) data;
    if (B.quiet_timer)
        sx_after_cancel(a, B.quiet_timer);
    B.quiet_timer = 0;
    sx_widget_redraw(&B.quiet->base);
    long until = sx_quiet(), left = until > 1 ? until - (long) time(NULL) : 0;
    if (left > 0)                       /* over by itself: the bell shows it (a day at most, then looked at again) */
        B.quiet_timer = sx_after(a, (int) (left < 86400 ? left : 86400) * 1000 + 200, quiet_show, NULL);
}

static void quiet_set(long until)
{
    sx_quiet_set(B.a, until);
    quiet_show(B.a, NULL);
}

/* the next 7:00 */
static time_t morning(int *today)
{
    time_t now = time(NULL);
    struct tm t = *localtime(&now);
    *today = t.tm_hour < 7;
    if (!*today)
        t.tm_mday++;
    t.tm_hour = 7, t.tm_min = t.tm_sec = 0, t.tm_isdst = -1;
    return mktime(&t);
}

enum { QUIET_OFF, QUIET_HOUR, QUIET_MORNING, QUIET_ON };
static void on_quiet(SxMenu *m, int item, void *data)
{
    (void) m; (void) item;
    int today, what = (int) (intptr_t) data;
    quiet_set(what == QUIET_OFF ? 0 : what == QUIET_ON ? 1 : what == QUIET_HOUR ? (long) time(NULL) + 3600 : (long) morning(&today));
}

static void quiet_menu(SxWidget *cell)
{
    SxMenu *m = menu_new();
    int today;
    morning(&today);
    if (sx_quiet()) {
        sx_menu_add(m, _("Notifications again"), on_quiet, (void *) (intptr_t) QUIET_OFF);
        sx_menu_add_separator(m);
    }
    sx_menu_add(m, _("For 1 hour"), on_quiet, (void *) (intptr_t) QUIET_HOUR);
    sx_menu_add(m, today ? _("Until 7:00") : _("Until tomorrow, 7:00"), on_quiet, (void *) (intptr_t) QUIET_MORNING);
    sx_menu_add(m, _("Until I switch it off"), on_quiet, (void *) (intptr_t) QUIET_ON);
    menu_show(m, cell);
}

static void cell_press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    Cell *k = (Cell *) w;
    k->on_x_press = button == Button1 && on_x(w, x);
    k->pressed_button = button;
    if (k->kind == K_DESK && (button == Button4 || button == Button5) && B.n_desks > 1) {
        int to = B.cur_desk + (button == Button4 ? -1 : 1);     /* the wheel: the one before, after */
        if (to >= 0 && to < B.n_desks)
            send_wm(B.a->root, atom("_NET_CURRENT_DESKTOP"), to);
        return;
    }
    if (k->kind == K_SND) {
        if (button == Button4 || button == Button5)
            status_volume_step(button == Button4 ? 5 : -5);     /* the wheel: 5 % a notch */
        else if (button == Button2)
            status_mute_toggle();
        return;
    }
    if (k->kind == K_TEMP) {
        if (button == Button4 || button == Button5)     /* as on its slider: up is cooler */
            sx_temperature_set(B.a, sx_temperature() + (button == Button4 ? SX_KELVIN_STEP : -SX_KELVIN_STEP));
        else if (button == Button2)
            sx_temperature_toggle(B.a);
        else
            return;
        temp_changed();
        char tip[400];                  /* the new value, not only at the next move of the mouse */
        status_tip(k, tip, sizeof tip);
        sx_tip(w, w->x, w->y, w->w, w->h, tip);
        return;
    }
    if (k->kind == K_CLIP && button == Button1) {
        clip_menu(w);
        return;
    }
    if (k->kind == K_OSK && button == Button1) {   /* slynxkbd toggles itself: shown, it closes */
        char *argv[] = { "slynxkbd", NULL };
        sx_spawn(argv, NULL);
        return;
    }
    if (k->kind == K_KBD && button == Button1) {
        kbd_menu(w);
        return;
    }
    if (k->kind == K_MUSIC && button == Button1) {
        int b = music_btn_at(w, x);
        if (b) {                        /* a button: straight to the player (what it can't: nothing) */
            if (music_btn_can(b))
                music_send(MUSIC_DO[b - 1]);
        } else {
            music_menu(w);
        }
        return;
    }
    if (k->kind == K_MUSIC && button == Button3) {     /* its settings */
        char *argv[] = { "slynxsys", "--page", "desktop/programs/slynxbar/Widgets", NULL };
        sx_spawn(argv, NULL);
        return;
    }
    if (k->kind == K_QUIET && button == Button3) {
        quiet_menu(w);
        return;
    }
    if (k->kind == K_NET && button == Button3) {
        vpn_menu(w);
        return;
    }
    if (k->kind == K_BT && button == Button3) {
        bt_menu(w);
        return;
    }
    if (k->kind == K_MORE && (button == Button1 || button == Button3)) {   /* what didn't fit */
        more_menu(w);
        return;
    }
    if (k->kind == K_DRAWER && button == Button3) {     /* a right click: the drawer opens too */
        drawer_menu(w);
        return;
    }
    if (k->kind == K_TASK && button == Button3) {    /* a window's program: Add to a bar… */
        task_menu(w);
        return;
    }
    if (k->kind == K_TASK && button == Button1) {  /* a click on the release; moved: a drag */
        DRAG.down = 1;
        DRAG.moved = 0;
        DRAG.x = w->x + x;
        DRAG.y = w->y + y;
        return;
    }
    if (k->kind == K_TRAY && k->index < B.n_tray) {
        TrayItem *it = &B.tray_items[k->index];
        int rx, ry;                     /* the bar's inner edge by this icon */
        edge_point(w, &rx, &ry);
        if (button == Button3) {
            SxMenu *m = tray_menu(B.a, it, NULL);
            if (m)
                menu_show(m, w);
            else
                tray_context(it, rx, ry);
            tray_drain();               /* the menu's questions: what came meanwhile */
        } else if (button == Button2) {
            tray_secondary(it, rx, ry);
        }
    }
}

/* a window button dragged from 'from' to 'to' (both shown): the buttons in their new order, and
 * its windows in ORDER before the target's (to the left) or after them (to the right) */
static void task_move(int from, int to)
{
    Window keep[MAX_TASKS * 2];
    int cell[MAX_TASKS * 2], k = 0, at = -1, moved = 0;
    for (int i = 0; i < N_ORDER; i++) {     /* the others, in their order */
        if (ORDER_CELL[i] == from) {
            moved++;
            continue;
        }
        if (ORDER_CELL[i] == to && (to > from || at < 0))
            at = to > from ? k + 1 : k;     /* after the target's last, before its first */
        keep[k] = ORDER[i];
        cell[k++] = ORDER_CELL[i];
    }
    if (at < 0)
        at = k;
    memmove(&keep[at + moved], &keep[at], sizeof keep[0] * (size_t) (k - at));
    memmove(&cell[at + moved], &cell[at], sizeof cell[0] * (size_t) (k - at));
    for (int i = 0, j = at; i < N_ORDER; i++)   /* the dragged button's windows, there */
        if (ORDER_CELL[i] == from) {
            keep[j] = ORDER[i];
            cell[j++] = from;
        }
    /* the buttons: 'from' goes to 'to', the ones between move one towards where it was */
    int step = to > from ? 1 : -1;
    Cell *kc = B.task[from];
    Window kw = B.task_win[from];
    char kcls[sizeof B.task_class[0]];
    memcpy(kcls, B.task_class[from], sizeof kcls);
    for (int i = from; i != to; i += step) {
        B.task[i] = B.task[i + step];
        B.task_win[i] = B.task_win[i + step];
        memcpy(B.task_class[i], B.task_class[i + step], sizeof kcls);
    }
    B.task[to] = kc;
    B.task_win[to] = kw;
    memcpy(B.task_class[to], kcls, sizeof kcls);
    for (int i = 0; i < k + moved; i++) {   /* each window's button, numbered anew */
        int c = cell[i];
        if (c == from)
            c = to;
        else if (c >= 0 && step > 0 && c > from && c <= to)
            c--;
        else if (c >= 0 && step < 0 && c >= to && c < from)
            c++;
        ORDER[i] = keep[i];
        ORDER_CELL[i] = c;
    }
    for (int i = 0; i < B.n_tasks; i++)
        B.task[i]->index = i;
    sx_window_relayout(B.win);
}

static int desk_target(int i)
{
    return DRAG.moved && DRAG.desk == i;
}

/* the workspace's number at x, y (in the bar) a button of k's could be dropped on, -1: none */
static int desk_at(const Cell *k, int x, int y)
{
    for (int i = 0; i < B.n_desks; i++) {
        const SxWidget *o = &B.desk[i]->base;
        if (o->visible && x >= o->x && x < o->x + o->w && y >= o->y && y < o->y + o->h)
            return i == (k->ws >= 0 ? k->ws : B.cur_desk) ? -1 : i;
    }
    return -1;
}

static void desk_lit(int desk)
{
    if (desk == DRAG.desk)
        return;
    DRAG.desk = desk;
    for (int i = 0; i < B.n_desks; i++)
        sx_widget_redraw(&B.desk[i]->base);
}

/* the mouse moves with a window button pressed: past a few px it is a drag, and the button takes
 * the place of the one it is over (only its own workspace's, with all workspaces shown). Over a
 * workspace's number, that one is lit: let go there, its windows go to that workspace */
static void cell_drag(SxWidget *w, int x, int y)
{
    Cell *k = (Cell *) w;
    if (k->kind != K_TASK || !DRAG.down || k->index >= B.n_tasks)
        return;
    int px = w->x + x, py = w->y + y;
    if (!DRAG.moved) {
        int dx = px - DRAG.x, dy = py - DRAG.y, far = sx_pt(B.a, 6);
        if (dx * dx + dy * dy < far * far)
            return;
        DRAG.moved = 1;
        k->on_x_press = 0;              /* begun on its ×: closes nothing */
    }
    desk_lit(desk_at(k, px, py));
    if (DRAG.desk >= 0)
        return;
    int along = standing() ? py : px;
    for (int t = 0; t < B.task_shown && t < B.n_tasks; t++) {
        SxWidget *o = &B.task[t]->base;
        int from = standing() ? o->y : o->x, len = standing() ? o->h : o->w;
        if (t != k->index && o->visible && B.task[t]->ws == k->ws && along >= from && along < from + len) {
            task_move(k->index, t);
            return;
        }
    }
}

static void cell_release(SxWidget *w, int x, int y, int inside)
{
    Cell *k = (Cell *) w;
    if (k->kind == K_TASK && k->pressed_button == Button1 && DRAG.down) {
        int moved = DRAG.moved, missed = DRAG.missed, desk = moved ? desk_at(k, w->x + x, w->y + y) : -1;
        desk_lit(-1);
        DRAG.down = DRAG.moved = DRAG.missed = 0;
        if (moved) {                    /* dropped: nothing else happens */
            for (int i = 0; desk >= 0 && i < N_ORDER; i++)     /* on a workspace's number: there (a group: all of it) */
                if (ORDER_CELL[i] == k->index)
                    send_wm(ORDER[i], atom("_NET_WM_DESKTOP"), desk);
            if (missed)
                read_tasks();           /* what changed meanwhile (w goes with it) */
            else
                sx_widget_redraw(w);
            return;
        }
    }
    if (!inside)
        return;
    if (k->kind == K_CLOCK) {           /* a click: slynxcal beside the bar (again: closed); right: its settings */
        if (k->pressed_button == Button1) {
            int rx, ry;
            edge_point(w, &rx, &ry);
            if (B.edge == E_TOP || B.edge == E_BOTTOM)
                rx += w->w / 2;
            else
                ry += w->h / 2;
            static const char *const EDGE_NAME[] = { "bottom", "top", "left", "right" };
            char xs[16], ys[16];
            snprintf(xs, sizeof xs, "%d", rx);
            snprintf(ys, sizeof ys, "%d", ry);
            char *argv[] = { "slynxcal", "--at", xs, ys, "--edge", (char *) EDGE_NAME[B.edge], NULL };
            sx_spawn(argv, NULL);
        } else if (k->pressed_button == Button3) {
            char *argv[] = { "slynxsys", "--page", "desktop/programs/slynxbar/Widgets", NULL };
            sx_spawn(argv, NULL);
        }
        return;
    }
    if (k->kind == K_SND) {
        if (k->pressed_button == Button1)
            sound_popup(w);
    } else if (k->kind == K_TEMP) {
        if (k->pressed_button == Button1)
            temp_popup(w);
    } else if (k->kind == K_QUIET) {
        if (k->pressed_button == Button1) {
            quiet_set(sx_quiet() ? 0 : 1);
            char tip[400];              /* what it is now, not only at the next move of the mouse */
            status_tip(k, tip, sizeof tip);
            sx_tip(w, w->x, w->y, w->w, w->h, tip);
        }
    } else if (k->kind == K_BT) {
        if (k->pressed_button == Button1)
            bt_popup(w);
    } else if (k->kind == K_NET) {
        if (k->pressed_button != Button1)
            return;
        char *argv[] = { "slynxsys", "--page", "system/network", NULL };
        sx_spawn(argv, NULL);
    } else if (k->kind == K_BAT) {      /* the battery: slynxsys → System → Power */
        if (k->pressed_button != Button1)
            return;
        char *argv[] = { "slynxsys", "--page", "system/power", NULL };
        sx_spawn(argv, NULL);
    } else if (k->kind == K_DESK) {
        send_wm(B.a->root, atom("_NET_CURRENT_DESKTOP"), k->index);   /* go there */
    } else if (k->kind == K_S) {
        static const char *const EDGE_NAME[] = { "bottom", "top", "left", "right" };
        int ex, ey;                     /* the menu beside the bar, not over it (slynxnav --at) */
        edge_point(w, &ex, &ey);
        char xs[16], ys[16];
        snprintf(xs, sizeof xs, "%d", ex);
        snprintf(ys, sizeof ys, "%d", ey);
        char *argv[] = { "slynxnav", "--at", xs, ys, (char *) EDGE_NAME[B.edge], NULL };
        sx_spawn(argv, NULL);
    } else if (k->kind == K_DRAWER && k->index < B.n_pins && k->pressed_button == Button1) {
        /* on the triangle's corner: the drawer opens; elsewhere: its face starts */
        int top_corner = B.edge != E_TOP;
        int in_corner = x > w->w * 55 / 100 && (top_corner ? y < w->h * 45 / 100 : y > w->h * 55 / 100);
        if (in_corner)
            drawer_menu(w);
        else
            launch(B.pin_app[k->index]);
    } else if (k->kind == K_PIN && k->index < B.n_pins) {
        launch(B.pin_app[k->index]);
    } else if (k->kind == K_TASK && k->index < B.n_tasks && k->pressed_button == Button1) {
        /* the left button only: a right click's release must not minimise it under its menu */
        if (k->count > 1) {             /* grouped: its windows to pick */
            group_menu(w);
            return;
        }
        Window win = B.task_win[k->index];
        if (k->on_x_press) {            /* pressed and let go on its ×: closed */
            k->on_x_press = 0;
            if (on_x(w, x))
                send_wm(win, atom("_NET_CLOSE_WINDOW"), CurrentTime);
            return;
        }
        if (k->active)
            send_wm(win, atom("WM_CHANGE_STATE"), IconicState);     /* in front: minimised */
        else
            send_wm(win, atom("_NET_ACTIVE_WINDOW"), 2);            /* else: to the front */
    } else if (k->kind == K_TRAY && k->index < B.n_tray && k->pressed_button == Button1) {
        int rx, ry;                     /* the left button only: the others did theirs at the press */
        edge_point(w, &rx, &ry);
        tray_activate(&B.tray_items[k->index], rx, ry);
    }
}

/* ---- "smart": slynx-wm watches our strip for us ----
 * we say how thick it is and at which edge (0: don't watch), it says whether a window lies over it.
 * Bar 1: _SLYNX_BAR_ZONE and _SLYNX_BAR_COVERED; bar 2 … 4: the same with its number after */
static Atom bar_atom(const char *base)
{
    char name[48];
    if (B.n == 1)
        snprintf(name, sizeof name, "%s", base);
    else
        snprintf(name, sizeof name, "%s%d", base, B.n);
    return atom(name);
}

static void publish_zone(void)
{
    long z[2] = { B.show && B.hide == HIDE_SMART ? bar_h() : 0, B.edge };
    XChangeProperty(B.a->dpy, B.a->root, bar_atom("_SLYNX_BAR_ZONE"), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) z, 2);
}

static void read_covered(void)
{
    unsigned long n;
    long *d = prop(B.a->root, bar_atom("_SLYNX_BAR_COVERED"), XA_CARDINAL, &n);
    B.covered = d && n && d[0] == 1;
    if (d)
        XFree(d);
}

/* ---- where everything goes ----
 * One bar to an edge (slynxsys sees to it): the whole length of its edge ("full", bar 1 at first),
 * or as long as its items, centred on its edge, like a dock. No bar depends on another. */
/* the main monitor: the bar's (slynx-wm says when the monitors change: _SLYNX_MONITORS) */
static void main_monitor(void)
{
    sx_main_monitor(B.a, &B.mx, &B.my, &B.mw, &B.mh);
}

/* the old-style tray icons' windows behind their copies here (told only when one is elsewhere) */
static void tell_tray_places(void)
{
    static struct { char owner[64], path[256]; int x, y; } told[MAX_TRAY];
    if (!B.sh_tray)
        return;
    for (int i = 0; i < B.n_tray; i++) {
        TrayItem *it = &B.tray_items[i];
        SxWidget *w = &B.tray[i]->base;
        int x = B.bx + w->x + w->w / 2, y = B.by + w->y + w->h / 2;
        if (told[i].x == x && told[i].y == y && !strcmp(told[i].owner, it->owner) && !strcmp(told[i].path, it->path))
            continue;
        snprintf(told[i].owner, sizeof told[i].owner, "%s", it->owner);
        snprintf(told[i].path, sizeof told[i].path, "%s", it->path);
        told[i].x = x, told[i].y = y;
        tray_place(it, x, y);
    }
}

static void place(void)
{
    int sw = DisplayWidth(B.a->dpy, B.a->screen), sh = DisplayHeight(B.a->dpy, B.a->screen), t = bar_h();
    long strut[12] = { 0 };             /* left, right, top, bottom, then each one's start and end */
    int mx = B.mx, my = B.my, mw = B.mw, mh = B.mh;     /* its edge is the main monitor's */
    int edge_len = standing() ? mh : mw;
    int l = B.full || B.len <= 0 || B.len > edge_len ? edge_len : B.len, s = (edge_len - l) / 2;
    /* the room it keeps counts from the screen's edge (EWMH), along its own monitor only */
    switch (B.edge) {
    case E_TOP:
        B.bx = mx + s, B.by = my, B.bw = l, B.bh = t;
        strut[2] = my + t, strut[8] = mx + s, strut[9] = mx + s + l - 1;
        break;
    case E_LEFT:
        B.bx = mx, B.by = my + s, B.bw = t, B.bh = l;
        strut[0] = mx + t, strut[4] = my + s, strut[5] = my + s + l - 1;
        break;
    case E_RIGHT:
        B.bx = mx + mw - t, B.by = my + s, B.bw = t, B.bh = l;
        strut[1] = sw - (mx + mw) + t, strut[6] = my + s, strut[7] = my + s + l - 1;
        break;
    default:
        B.bx = mx + s, B.by = my + mh - t, B.bw = l, B.bh = t;
        strut[3] = sh - (my + mh) + t, strut[10] = mx + s, strut[11] = mx + s + l - 1;
        break;
    }
    sx_window_move(B.win, B.bx, B.by, B.bw, B.bh);
    if (B.win->w != B.bw || B.win->h != B.bh) {  /* its own idea of its size too: laid out for that */
        B.win->w = B.bw;
        B.win->h = B.bh;
        sx_window_relayout(B.win);
    } else {
        tell_tray_places();             /* moved only: another monitor, another edge */
    }
    if (B.hide != HIDE_NEVER)           /* the room it keeps: none when it hides itself */
        memset(strut, 0, sizeof strut);
    XChangeProperty(B.a->dpy, B.win->win, atom("_NET_WM_STRUT_PARTIAL"), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) strut, 12);
    XChangeProperty(B.a->dpy, B.win->win, atom("_NET_WM_STRUT"), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) strut, 4);
}

/* a widget at pos along the bar, len long, `across` wide across it and centred there; standing,
 * along is down */
static void put(SxWidget *wd, int pos, int len, int across, int thick)
{
    int off = (thick - across) / 2;
    if (standing())
        sx_widget_place(wd, off, pos, across, len);
    else
        sx_widget_place(wd, pos, off, len, across);
}

/* the launcher or drawer cell of layout entry i, NULL: none (its program isn't installed) */
static Cell *ent_cell(int i)
{
    for (int k = 0; k < B.n_pins; k++)
        if (B.pin_ent[k] == i)
            return B.pin[k];
    return NULL;
}

/* a separator: a thin line, half as long as the bar is thick (paint) */
static int sep_px(void)
{
    int px = sx_pt(B.a, 0.75);
    return px > 1 ? px : 1;
}

/* how long entry i is along the bar, 0 when it shows nothing now; the windows take what is left
 * (0 here) */
static int ent_len(int i, int cs, int gap)
{
    int cw, chh;
    switch (B.ent[i].kind) {
    case L_MENU:    return cs;
    case L_APP:
    case L_DRAWER:  return ent_cell(i) ? cs : 0;
    case L_NET:     return B.net->base.visible ? cs : 0;
    case L_SND:     return B.snd->base.visible ? cs : 0;
    case L_CLIP:    return B.clip->base.visible ? cs : 0;
    case L_OSK:     return B.osk->base.visible ? cs : 0;
    case L_TEMP:    return B.temp->base.visible ? cs : 0;
    case L_QUIET:   return B.quiet->base.visible ? cs : 0;
    case L_BAT:     return B.bat->base.visible ? cs : 0;
    case L_BT:      return B.bt->base.visible ? cs : 0;
    case L_SEP:     return sep_px();
    case L_LOCKS:   return B.locks->base.visible ? cs : 0;
    case L_KBD:
        if (!B.kbd->base.visible)
            return 0;
        sx_widget_size(&B.kbd->base, &cw, &chh);
        return standing() ? cs : cw;
    case L_MUSIC:
        if (!B.music->base.visible)
            return 0;
        sx_widget_size(&B.music->base, &cw, &chh);
        return standing() ? cs : cw;
    case L_DESKS:   return B.n_desks ? B.n_desks * cs + (B.n_desks - 1) * gap : 0;
    case L_TRAY:    return B.n_tray ? B.n_tray * cs + (B.n_tray - 1) * gap : 0;
    case L_CLOCK:
        if (!B.clock->visible)
            return 0;
        if (standing()) {               /* the time, the date under it */
            int h = 0;
            sx_widget_size(B.clock, &cw, &chh);
            h += chh;
            if (B.clock2->visible) {
                sx_widget_size(B.clock2, &cw, &chh);
                h += chh;
            }
            return h;
        }
        sx_widget_size(B.clock, &cw, &chh);
        return cw > clock_room() ? cw : clock_room();
    default:        return 0;
    }
}

/* lying: the clock's room, as wide as its widest text can get (the widest digit everywhere, the
 * widest day and month names, AM or PM), so a narrower second or day doesn't move its neighbours */
static int clock_room(void)
{
    static char fmt[64];
    static XftFont *font;
    static int w;
    XftFont *f = bar_font();
    if (f == font && !strcmp(fmt, B.clock_fmt))
        return w;
    w = 0;
    for (int m = 0; m < 12; m++)
        for (int day = 0; day < 7; day++)
            for (int pm = 0; pm < 2; pm++) {
                struct tm t = { .tm_year = 126, .tm_mon = m, .tm_mday = 10, .tm_wday = day, .tm_hour = pm ? 22 : 10 };
                char s[128];
                sx_strftime(s, sizeof s, B.clock_fmt, &t);
                int tw = sx_text_even_width(B.a, f, s);
                if (tw > w)
                    w = tw;
            }
    snprintf(fmt, sizeof fmt, "%s", B.clock_fmt);
    font = f;
    return w;
}

/* the windows in their room: lying, each as wide as it likes, narrower when there are many;
 * standing, square, smaller when there are too many */
static void place_tasks(int pos, int room, int cs, int gap, int thick)
{
    int n = B.task_shown, more = n < B.n_tasks;
    if (more)
        room -= cs + gap;               /* their » at the end */
    int each = standing() ? cs : sx_pt(B.a, 142.5), least = standing() ? sx_pt(B.a, 12) : cs;
    if (n && each * n + gap * (n - 1) > room)
        each = (room - gap * (n - 1)) / n;
    if (each < least)
        each = least;
    for (int i = 0; i < n; i++) {
        put(&B.task[i]->base, pos, each, cs, thick);
        pos += each + gap;
    }
    if (more)
        put(&B.more_tasks->base, pos, cs, cs, thick);
}

/* entry i at pos, len long (the windows: their room) */
static void place_ent(int i, int pos, int len, int cs, int gap, int thick)
{
    int cw, chh;
    switch (B.ent[i].kind) {
    case L_MENU:    put(&B.s->base, pos, cs, cs, thick); break;
    case L_APP:
    case L_DRAWER:  put(&ent_cell(i)->base, pos, cs, cs, thick); break;
    case L_NET:     put(&B.net->base, pos, cs, cs, thick); break;
    case L_SND:     put(&B.snd->base, pos, cs, cs, thick); break;
    case L_CLIP:    put(&B.clip->base, pos, cs, cs, thick); break;
    case L_OSK:     put(&B.osk->base, pos, cs, cs, thick); break;
    case L_TEMP:    put(&B.temp->base, pos, cs, cs, thick); break;
    case L_QUIET:   put(&B.quiet->base, pos, cs, cs, thick); break;
    case L_BAT:     put(&B.bat->base, pos, cs, cs, thick); break;
    case L_BT:      put(&B.bt->base, pos, cs, cs, thick); break;
    case L_LOCKS:   put(&B.locks->base, pos, cs, cs, thick); break;
    case L_KBD:     put(&B.kbd->base, pos, len, cs, thick); break;
    case L_MUSIC:   put(&B.music->base, pos, len, cs, thick); break;
    case L_WINDOWS: place_tasks(pos, len, cs, gap, thick); break;
    case L_SEP:     B.sep[B.n_sep++] = pos; break;
    case L_DESKS:
        for (int k = 0; k < B.n_desks; k++, pos += cs + gap)
            put(&B.desk[k]->base, pos, cs, cs, thick);
        break;
    case L_TRAY:
        for (int k = 0; k < B.n_tray; k++, pos += cs + gap)
            put(&B.tray[k]->base, pos, cs, cs, thick);
        break;
    case L_CLOCK:
        if (standing()) {               /* each line centred */
            int room = thick - sx_pt(B.a, 1.5);
            sx_widget_size(B.clock, &cw, &chh);
            put(B.clock, pos, chh, cw < room ? cw : room, thick);
            if (B.clock2->visible) {
                int h1 = chh;
                sx_widget_size(B.clock2, &cw, &chh);
                put(B.clock2, pos + h1, chh, cw < room ? cw : room, thick);
            }
        } else {                        /* centred in its room */
            sx_widget_size(B.clock, &cw, &chh);
            put(B.clock, pos + (len > cw ? (len - cw) / 2 : 0), cw, cs, thick);
        }
        {                               /* the click area: over the clock and its date */
            SxWidget *a1 = B.clock, *a2 = B.clock2->visible ? B.clock2 : B.clock;
            int x0 = a1->x < a2->x ? a1->x : a2->x, y0 = a1->y < a2->y ? a1->y : a2->y;
            int x1 = a1->x + a1->w > a2->x + a2->w ? a1->x + a1->w : a2->x + a2->w;
            int y1 = a1->y + a1->h > a2->y + a2->h ? a1->y + a1->h : a2->y + a2->h;
            sx_widget_place(&B.clock_hit->base, x0, y0, x1 - x0, y1 - y0);
            sx_widget_raise(&B.clock_hit->base);
        }
        break;
    }
}

/* the separators that show: something is to be seen before each, since the last one, and after it. How long all
 * of them are, with a step each; len: every entry's length, theirs set here; pins: so many launchers are shown */
static int place_seps(int *len, int pins, int tasks, int step)
{
    int seen = 0, waits = -1, more = 0, all = 0;
    for (int i = 0; i < B.n_ent; i++) {
        int kind = B.ent[i].kind, shows = len[i] > 0;
        if (kind == L_SEP) {
            len[i] = 0;
            if (seen)
                waits = i, seen = 0;
            continue;
        }
        if (kind == L_WINDOWS)
            shows = tasks;
        else if (shows && (kind == L_APP || kind == L_DRAWER) && ent_cell(i)->index >= pins)
            shows = !more++;                    /* the first that didn't fit: their » is there */
        if (!shows)
            continue;
        seen = 1;
        if (waits >= 0) {
            len[waits] = sep_px();
            all += len[waits] + step;
            waits = -1;
        }
    }
    return all;
}

/* The bar's entries in their order: the left side (top) from the start, the right side (bottom)
 * ending at the far end. The fixed ones (the menu, the status, the workspaces, the tray, the clock)
 * always get their length, so nothing pushes the clock out. Launchers and drawers come next, in
 * their order as far as there is room (some room stays for the windows); the rest go behind a »
 * where the first of them would be. The windows take the room left over: narrower, down to an
 * icon; then the programs with the most windows grouped; then the rest behind their own ». Without
 * windows the room left lies between the sides. */
static void layout(SxWindow *w, void *data)
{
    (void) data;
    int pad = bar_pad(), gap = sx_pt(B.a, 2.25), step = 3 * gap, cs = cell_px();
    int thick = standing() ? w->w : w->h, full = standing() ? w->h : w->w;
    /* what shows (the rest is hidden: an entry not on this bar, a cell of none) */
    sx_widget_show(&B.s->base, B.sh_s);
    for (int i = 0; i < B.n_tray; i++)
        sx_widget_show(&B.tray[i]->base, B.sh_tray);
    int clock_on = B.sh_clock && strcmp(B.clock_mode, "none") != 0;
    sx_widget_show(B.clock, clock_on);
    sx_widget_show(B.clock2, clock_on && standing() && strcmp(B.clock_mode, "time"));
    sx_widget_show(&B.clock_hit->base, clock_on);
    /* each entry takes its length and a step after it; the fixed ones first */
    int fixed = 0, win = -1, n_l = 0;
    int len[LAYOUT_MAX];
    for (int i = 0; i < B.n_ent; i++) {
        len[i] = B.ent[i].kind == L_WINDOWS ? 0 : ent_len(i, cs, gap);
        if (B.ent[i].kind == L_WINDOWS)
            win = i;
        else if (B.ent[i].kind == L_APP || B.ent[i].kind == L_DRAWER)
            n_l += len[i] > 0;
        else if (len[i] && B.ent[i].kind != L_SEP)
            fixed += len[i] + step;
    }
    int tasks = win >= 0 && B.sh_tasks, seps = place_seps(len, n_l, tasks, step);
    fixed += seps;
    int edge = standing() ? B.mh : B.mw;
    int inner = 2 * pad + sx_pt(B.a, 3);
    int most = (B.full ? full : edge) - inner + step;   /* the most it can be: room for every length and step */
    /* the launchers: as many as fit, leaving the windows room for up to five buttons */
    int least = standing() ? sx_pt(B.a, 12) : cs, wn = B.n_wins < 5 ? B.n_wins : 5;
    int keep = tasks && wn ? wn * least + (wn - 1) * gap : 0;
    int room = most - fixed - (win >= 0 ? step + keep : 0), shown_l = n_l;
    if (n_l * (cs + step) > room) {
        shown_l = (room - (cs + step)) / (cs + step);     /* the » takes one */
        if (shown_l < 0)
            shown_l = 0;
    }
    B.pin_shown = shown_l;
    fixed += place_seps(len, shown_l, tasks, step) - seps;     /* fewer, with launchers behind the » */
    int more_l = shown_l < n_l, l_cost = (shown_l + more_l) * (cs + step);
    for (int k = 0; k < B.n_pins; k++)
        sx_widget_show(&B.pin[k]->base, k < shown_l);
    sx_widget_show(&B.more_pins->base, more_l);
    /* the windows: as many buttons as fit at their least; past that grouped, then their » */
    int wroom = most - fixed - l_cost - (win >= 0 ? step : 0);
    if (wroom < 0)
        wroom = 0;
    B.task_shown = B.n_tasks;
    if (tasks) {
        int fit = (wroom + gap) / (least + gap);
        static char want[MAX_TASKS][64];
        int nw = plan_groups(fit, want), same = nw == B.n_auto;
        for (int i = 0; same && i < nw; i++)
            same = !strcmp(want[i], B.auto_cls[i]);
        if (!same) {                    /* grouped otherwise: the buttons anew, which lays it out again */
            memcpy(B.auto_cls, want, sizeof want[0] * (size_t) nw);
            B.n_auto = nw;
            read_tasks();
            return;
        }
        if (B.n_tasks > fit)
            B.task_shown = fit > 1 ? fit - 1 : 0;
    }
    for (int i = 0; i < B.n_tasks; i++)
        sx_widget_show(&B.task[i]->base, B.sh_tasks && i < B.task_shown);
    sx_widget_show(&B.more_tasks->base, tasks && B.task_shown < B.n_tasks);
    /* not full length: as long as its items (the windows at their own width), centred on its
     * edge; another length than now: placed anew (which lays it out again) */
    if (!B.full) {
        int wl = 0;
        if (tasks && B.n_tasks) {
            int nt = B.task_shown + (B.task_shown < B.n_tasks);
            wl = B.task_shown * (standing() ? cs : sx_pt(B.a, 142.5)) + (nt - B.task_shown) * cs + (nt - 1) * gap;
        }
        int want = inner + fixed + l_cost + (win >= 0 ? wl + step : 0) - step;
        if (want < cs + 2 * pad)
            want = cs + 2 * pad;
        if (want > edge)
            want = edge;
        if (want != B.len) {
            B.len = want;
            int before = full;
            place();
            if ((standing() ? B.win->h : B.win->w) != before)
                return;                 /* laid out again at its new length */
        }
    }
    int left = full - inner + step - fixed - l_cost - (win >= 0 ? step : 0);
    if (left < 0)
        left = 0;
    if (win >= 0)
        len[win] = tasks ? left : 0;
    /* the left side from the start; the right side follows it (the windows on it) or ends at the
     * far end (else). The launchers' » where the first one that didn't fit would be */
    int pos = pad, more_put = 0;
    B.n_sep = 0;
    for (int side = 0; side < 2; side++) {
        if (side == 1 && win < 0)
            pos += left;                /* no windows: the free room between the sides */
        for (int i = 0; i < B.n_ent; i++) {
            if (B.ent[i].side != side || !len[i])
                continue;
            if (B.ent[i].kind == L_APP || B.ent[i].kind == L_DRAWER) {
                Cell *c = ent_cell(i);
                if (c && c->index >= B.pin_shown) {
                    if (!more_put) {
                        put(&B.more_pins->base, pos, cs, cs, thick);
                        pos += cs + step;
                        more_put = 1;
                    }
                    continue;
                }
            }
            place_ent(i, pos, len[i], cs, gap, thick);
            pos += len[i] + step;
        }
    }
    tell_tray_places();
}

/* a colour at the bar's opacity (Render wants it premultiplied by its alpha); as it is at 100 % or
 * on a window that can't be see-through */
static XftColor see_through(SxCanvas *c, const XftColor *col)
{
    if (!c->argb || B.opacity >= 100)
        return *col;
    XRenderColor rc = col->color;
    rc.red = (unsigned short) (rc.red * B.opacity / 100);
    rc.green = (unsigned short) (rc.green * B.opacity / 100);
    rc.blue = (unsigned short) (rc.blue * B.opacity / 100);
    rc.alpha = (unsigned short) (0xffff * B.opacity / 100);
    XftColor out;
    XftColorAllocValue(B.a->dpy, B.a->visual, B.a->cmap, &rc, &out);
    return out;
}

static void paint(SxWindow *w, SxCanvas *c, void *data)
{
    (void) data;
    SxTheme *t = &B.a->theme;
    /* the background and its line: at the bar's opacity; what is on it stays solid */
    XftColor bg = see_through(c, &t->sidebar), line = see_through(c, &t->border);
    sx_fill(c, &bg, 0, 0, w->w, w->h);
    switch (B.edge) {                   /* a line on the side towards the windows */
    case E_TOP:   sx_fill(c, &line, 0, w->h - 1, w->w, 1); break;
    case E_LEFT:  sx_fill(c, &line, w->w - 1, 0, 1, w->h); break;
    case E_RIGHT: sx_fill(c, &line, 0, 0, 1, w->h);        break;
    default:      sx_fill(c, &line, 0, 0, w->w, 1);        break;
    }
    int px = sep_px();                  /* dim, not border: that may be the bar's own colour */
    for (int i = 0; i < B.n_sep; i++)
        if (standing())
            sx_fill(c, &t->dim, w->w / 4, B.sep[i], w->w - w->w / 4 * 2, px);
        else
            sx_fill(c, &t->dim, B.sep[i], w->h / 4, px, w->h - w->h / 4 * 2);
}

/* a launcher's or drawer's picture: its program's icon (ours only, if so set: sx_icon_load sees to
 * it), else its letter; in the theme's colours as they are now */
static void pin_icon(Cell *c, SxProgram *face)
{
    if (c->img)
        sx_image_free(c->img);
    c->img = NULL;
    c->letter[0] = 0;
    const char *icon = sx_program_icon(face);   /* the one you chose for it, else its own */
    if (icon)
        c->img = sx_icon_load(B.a, icon, icon_px());
    if (!c->img)
        c->img = sx_icon_letter(B.a, face->name, icon_px(), c->letter);
}

static void read_pins(void)
{
    for (int i = 0; i < B.n_pins; i++)
        cell_free(B.pin[i]);
    B.n_pins = 0;
    /* each launcher and each drawer of the layout: a drawer's face is its first program that is
     * installed; a program that isn't (any more) is left out */
    for (int i = 0; i < B.n_ent && B.n_pins < MAX_PINS; i++) {
        LayoutEnt *e = &B.ent[i];
        if (e->kind != L_APP && e->kind != L_DRAWER)
            continue;
        SxProgram *face = NULL;
        for (int a = 0; !face && a < (e->kind == L_APP ? 1 : e->n_apps); a++) {
            const char *id = e->kind == L_APP ? e->id : e->apps[a];
            for (int k = 0; k < B.n_apps && !face; k++)
                if (!strcmp(B.apps[k]->id, id))
                    face = B.apps[k];
        }
        if (!face)
            continue;
        Cell *c = cell_new(e->kind == L_APP ? K_PIN : K_DRAWER, B.n_pins);
        pin_icon(c, face);
        B.pin_app[B.n_pins] = face;
        B.pin_ent[B.n_pins] = i;
        B.pin[B.n_pins++] = c;
    }
}

/* the calendar's reminders, once a day: slynxcal looks, tells and ends */
static void remind(SxApp *a, void *data);

static void reminded(SxApp *a, int code, const char *out, void *data)
{
    (void) out; (void) data;
    if (code == 3)                      /* the keyring is locked, the contacts' birthdays wait for it */
        sx_after(a, 600000, remind, NULL);
}

static void remind(SxApp *a, void *data)
{
    (void) data;
    sx_run_async(a, (char *[]) { "slynxcal", "--today", NULL }, NULL, NULL, SX_RUN_QUIET, reminded, NULL);
}

static void clock_tick(SxApp *a, void *data)
{
    (void) data;
    struct timespec ts;
    clock_gettime(CLOCK_REALTIME, &ts);
    time_t now = ts.tv_sec;
    int ms_in = (int) (ts.tv_nsec / 1000000);
    static int day_was = -1;
    int day_now = localtime(&now)->tm_yday;
    if (day_now != day_was)             /* at login a little later: what shows notifications has to be there first */
        sx_after(a, day_was < 0 ? 15000 : 1000, remind, NULL);
    day_was = day_now;
    char s[128];
    int secs = B.clock_secs;
    /* "Fri 27 Nov  14:05", as the locale writes dates (sx_date_format). Standing: the time,
     * and "27.11" under it, both small (a standing bar is narrow) */
    const char *hm = B.hours12 ? (secs ? "%-I:%M:%S %p" : "%-I:%M %p") : (secs ? "%H:%M:%S" : "%H:%M");
    char fmt[64], day[48];
    if (standing()) {
        strftime(s, sizeof s, B.hours12 ? (secs ? "%-I:%M:%S" : "%-I:%M") : hm, localtime(&now));
        sx_label_set(B.clock, s);
        sx_date_format(day, sizeof day, SX_DATE_DIGITS);
        strftime(s, sizeof s, day, localtime(&now));
        sx_label_set(B.clock2, s);
    } else {
        sx_date_format(day, sizeof day, SX_DATE_SHORT);
        snprintf(fmt, sizeof fmt, "%s%s%s", strcmp(B.clock_mode, "time") ? day : "", strcmp(B.clock_mode, "time") ? "  " : "", hm);
        snprintf(B.clock_fmt, sizeof B.clock_fmt, "%s", fmt);
        sx_strftime(s, sizeof s, fmt, localtime(&now));
        sx_label_set(B.clock, s);
    }
    sx_window_relayout(B.win);          /* "Mon" and "Wed" aren't as wide */
    /* the next change: the next second, or the next minute */
    B.clock_timer = sx_after(a, secs ? 1000 - ms_in + 20 : (int) (60 - now % 60) * 1000 - ms_in + 50, clock_tick, NULL);
}

/* another clock setting: at once, with one timer */
static void clock_restart(void)
{
    if (B.clock_timer)
        sx_after_cancel(B.a, B.clock_timer);
    B.clock_timer = 0;
    clock_tick(B.a, NULL);
}

/* ---- showing and hiding ---- */
static void set_up(int up)
{
    if (up == B.up)
        return;
    B.up = up;
    if (up) {
        place();
        XMapRaised(B.a->dpy, B.win->win);
    } else {
        XUnmapWindow(B.a->dpy, B.win->win);
    }
    if (B.n == 1) {                     /* slynxhandle steps aside while bar 1 shows */
        long v = up;
        XChangeProperty(B.a->dpy, B.a->root, atom("_SLYNX_BAR_UP"), XA_CARDINAL, 32, PropModeReplace,
                        (unsigned char *) &v, 1);
    }
    XFlush(B.a->dpy);
}

static int game_in_front(void)
{
    unsigned long n;
    long *d = prop(B.a->root, atom("_SLYNX_DIRECT"), XA_CARDINAL, &n);
    int yes = d && n && d[0] == 1;
    if (d)
        XFree(d);
    return yes;
}

static void poll(SxApp *a, void *data)
{
    (void) data;
    if (B.hide == HIDE_NEVER || (B.hide == HIDE_SMART && !B.covered)) {
        B.left_at = 0;
        set_up(!game_in_front());
    } else {
        Window r, ch;
        int rx, ry, wx, wy;
        unsigned mask;
        XQueryPointer(a->dpy, a->root, &r, &ch, &rx, &ry, &wx, &wy, &mask);
        /* how far the pointer is from our edge (of our monitor; on another one: far) */
        int on = standing() ? ry >= B.my && ry < B.my + B.mh : rx >= B.mx && rx < B.mx + B.mw;
        int d = B.edge == E_TOP ? ry - B.my : B.edge == E_LEFT ? rx - B.mx :
                B.edge == E_RIGHT ? B.mx + B.mw - 1 - rx : B.my + B.mh - 1 - ry;
        if (!on || d < 0)
            d = 1 << 20;
        int near = d <= bar_h() + sx_pt(a, 15);
        if (!B.up) {
            if (d < EDGE && !game_in_front() && !(mask & (Button1Mask | Button3Mask)))
                set_up(1);
        } else if (!near) {
            B.left_at += POLL_MS;
            if (B.left_at >= 700)       /* a moment off it: away */
                set_up(0);
        } else {
            B.left_at = 0;
        }
    }
    sx_after(a, POLL_MS, poll, NULL);
}

/* the windows change: the list again */
static int music_event(XEvent *ev);
static void on_other(SxApp *a, XEvent *ev, void *data)
{
    (void) data;
    if (music_event(ev))
        return;
    if (ev->type == PropertyNotify && ev->xproperty.window == a->root &&
        ev->xproperty.atom == atom("_SLYNX_BAR_SHOW") && ev->xproperty.state == PropertyNewValue) {
        /* slynxhandle's long-press (touch mode): show; it goes as usual once you are elsewhere */
        if (!game_in_front()) {
            B.left_at = 0;
            set_up(1);
        }
        return;
    }
    if (B.xkb_event && ev->type == B.xkb_event) {   /* another layout in use (Win + Space, a click) */
        XkbEvent *x = (XkbEvent *) ev;
        if (x->any.xkb_type == XkbStateNotify && x->state.locked_mods != B.locked) {
            B.locked = x->state.locked_mods;        /* Caps Lock or Num Lock pressed */
            sx_widget_redraw(&B.locks->base);
        }
        if (x->any.xkb_type == XkbStateNotify && x->state.group != B.kbd_group)
            read_kbd();
        return;
    }
    if (status_xevent(a, ev))           /* slynxclip came or went */
        return;
    if (ev->type != PropertyNotify)
        return;
    Atom p = ev->xproperty.atom;
    if (p == atom("_XKB_RULES_NAMES")) {   /* other active layouts (Desktop → Input) */
        read_kbd();
        return;
    }
    if (p == atom("_SLYNX_MONITORS")) {   /* plugged in, out, moved: onto the main one again */
        main_monitor();
        place();
        return;
    }
    if (p == bar_atom("_SLYNX_BAR_COVERED")) {
        read_covered();                 /* poll() shows or hides */
        return;
    }
    if (p == atom("_SLYNX_MISSED")) {
        sx_widget_redraw(&B.quiet->base);
        return;
    }
    if (p == atom("_NET_NUMBER_OF_DESKTOPS") || p == atom("_NET_CURRENT_DESKTOP")) {
        read_desks();                   /* another workspace: its numbers, and its windows */
        read_tasks();
    } else if (p == atom("_NET_WM_NAME") || p == XA_WM_NAME) {
        retitle(ev->xproperty.window);
    } else if (p == atom("_NET_CLIENT_LIST") || p == atom("_NET_ACTIVE_WINDOW") || p == XA_WM_CLASS ||
               p == atom("WM_STATE") || p == atom("_NET_WM_DESKTOP")) {
        read_tasks();
    } else if (p == atom("_NET_WM_STATE")) {    /* maximised, pinned …: nothing to us; a button or none is */
        for (int i = 0; i < N_ORDER; i++)
            if (ORDER[i] == ev->xproperty.window && (ORDER_CELL[i] == NO_CELL) != skips_bar(ORDER[i])) {
                read_tasks();
                break;
            }
    }
}

static void status_show(void);
static void music_changed(void);

/* the widget on a bar: the players listened to; the first such bar also takes _SLYNX_MUSIC, so
 * slynxbar --music and the media keys come to it (only to one bar: else two would toggle) */
static const KeySym MUSIC_KEYS[] = { XF86XK_AudioPlay, XF86XK_AudioPause, XF86XK_AudioNext, XF86XK_AudioPrev };
static void music_on(int on)
{
    if (!on || B.music_win)
        return;
    music_start(B.a, music_changed);
    Atom sel = atom("_SLYNX_MUSIC");
    if (XGetSelectionOwner(B.a->dpy, sel) != None)
        return;
    B.music_win = XCreateSimpleWindow(B.a->dpy, B.a->root, -10, -10, 1, 1, 0, 0, 0);
    XSetSelectionOwner(B.a->dpy, sel, B.music_win, CurrentTime);
    for (size_t i = 0; i < sizeof MUSIC_KEYS / sizeof MUSIC_KEYS[0]; i++) {
        KeyCode kc = XKeysymToKeycode(B.a->dpy, MUSIC_KEYS[i]);
        if (kc)
            XGrabKey(B.a->dpy, kc, AnyModifier, B.a->root, True, GrabModeAsync, GrabModeAsync);
    }
}

/* --music play-pause, next, previous; a media key: to the player followed */
static int music_event(XEvent *ev)
{
    if (!B.music_win)
        return 0;
    if (ev->type == ClientMessage && ev->xclient.window == B.music_win &&
        ev->xclient.message_type == atom("_SLYNX_MUSIC")) {
        static const char *const M[] = { "PlayPause", "Next", "Previous" };
        long i = ev->xclient.data.l[0];
        if (i >= 0 && i < 3)
            music_key(M[i]);
        return 1;
    }
    if (ev->type == KeyPress) {
        KeySym ks = XLookupKeysym(&ev->xkey, 0);
        if (ks == XF86XK_AudioPlay || ks == XF86XK_AudioPause)
            music_key("PlayPause");
        else if (ks == XF86XK_AudioNext)
            music_key("Next");
        else if (ks == XF86XK_AudioPrev)
            music_key("Previous");
        else
            return 0;
        return 1;
    }
    return 0;
}

/* the battery, every 10 seconds (the kernel says nothing by itself without udev): redrawn when it
 * changed; no battery (a desktop): the cell stays away */
static void battery_tick(SxApp *app, void *data)
{
    (void) data;
    Battery b;
    int has = battery_read(&b) && b.present;
    if (has != B.has_battery || b.percent != B.battery.percent || b.plugged != B.battery.plugged ||
        b.charging != B.battery.charging || b.minutes != B.battery.minutes || b.limit != B.battery.limit) {
        B.battery = b;
        B.has_battery = has;
        if (B.bat) {
            status_show();
            sx_widget_redraw(&B.bat->base);
        }
    }
    sx_after(app, 10000, battery_tick, NULL);
}

static void bt_start(void);

/* the status cells: shown as set, slynxclip's only while it runs, Bluetooth's while there's an adapter */
static void status_show(void)
{
    sx_widget_show(&B.net->base, B.sh_net);
    sx_widget_show(&B.snd->base, B.sh_snd);
    sx_widget_show(&B.clip->base, B.sh_clip && status_clip_running());
    sx_widget_show(&B.osk->base, B.sh_osk && sx_setting_bool("osk", "enabled", 0));   /* slynxkbd switched on */
    sx_widget_show(&B.bat->base, B.sh_bat && B.has_battery);
    bt_start();                         /* the widget put on this bar: BlueZ followed from now on */
    sx_widget_show(&B.bt->base, B.sh_bt && B.bt_ad.present);
    sx_widget_show(&B.locks->base, B.sh_locks);
    sx_widget_show(&B.temp->base, B.sh_temp);
    sx_widget_show(&B.quiet->base, B.sh_quiet);
    sx_widget_show(&B.kbd->base, B.sh_kbd);
    music_on(B.sh_music);
    sx_widget_show(&B.music->base, B.sh_music);   /* no player: the note, dim */
    sx_window_relayout(B.win);
}

/* music.c: a player came, went or plays something else */
static void music_changed(void)
{
    const MusicPlayer *p = music_player(music_current());
    char all[700];
    if (p && p->title[0])
        snprintf(all, sizeof all, "%s%s%s", p->artist, p->artist[0] ? " – " : "", p->title);
    else
        snprintf(all, sizeof all, "%s", p ? p->name : music_waiting() ? music_waiting() : "");
    size_t n = strlen(all), room = sizeof B.music->text - 1;
    if (n > room) {                     /* cut whole characters only */
        n = room;
        while (n && ((unsigned char) all[n] & 0xC0) == 0x80)
            n--;
    }
    memcpy(B.music->text, all, n);
    B.music->text[n] = 0;
    B.music->active = p && p->state == MUSIC_PLAYING;
    status_show();
    sx_widget_redraw(&B.music->base);
}

/* status.c: the network, the sound or slynxclip changed */
static void status_changed(void)
{
    status_show();
    sx_widget_redraw(&B.net->base);
    sx_widget_redraw(&B.snd->base);
    sx_widget_redraw(&B.clip->base);
    sp_update();                        /* the volume popup, if open, follows */
}

/* this bar anew, as it was started (--bar N): another edge or size, every icon at its size */
static char **ARGV;
static void restart(void)
{
    sx_close(B.a);                      /* its window and its selection go with the connection */
    execv("/proc/self/exe", ARGV);
    _exit(1);
}

/* slynxsys saved our settings (Programs → slynxbar): take them at once */
static void on_settings(SxApp *a, const char *prog, void *data)
{
    (void) data;
    if (!strcmp(prog, "cal")) {         /* 12 or 24 hours */
        B.hours12 = sx_hours12();
        clock_restart();
        return;
    }
    if (!strcmp(prog, "timezone")) {    /* another zone (slynxsys): the clock at once */
        clock_restart();
        return;
    }
    if (!strcmp(prog, "temperature")) { /* moved here, on another bar or in slynxsys */
        temp_changed();
        return;
    }
    if (!strcmp(prog, "note")) {        /* do not disturb: here, on another bar or in slynxcontrol */
        quiet_show(a, NULL);
        return;
    }
    if (!strcmp(prog, "osk")) {         /* slynxkbd switched on or off: its button with it */
        status_show();
        return;
    }
    if (!strcmp(prog, SX_PROGRAM_ICONS)) {  /* "Change icon…": the launchers', windows' and the tray's */
        for (int i = 0; i < B.n_pins; i++) {
            pin_icon(B.pin[i], B.pin_app[i]);
            sx_widget_redraw(&B.pin[i]->base);
        }
        read_tasks();
        read_tray();
        return;
    }
    if (strcmp(prog, B.prog) && strcmp(prog, "bar"))   /* its own file, or bar 1's: the widgets' for all */
        return;
    int edge = B.edge, size = B.size, full = B.full, opacity = B.opacity;
    conf_read();
    if (B.show && (edge != B.edge || size != B.size || full != B.full || opacity != B.opacity)) {
        restart();                      /* another edge or size: everything at its new size */
        return;
    }
    publish_zone();                     /* switched off or not smart: slynx-wm stops watching */
    if (!B.show) {
        a->quit = 1;                    /* switched off: gone */
        return;
    }
    if (B.up)
        place();                        /* hiding or not: the room it keeps */
    read_pins();                        /* its layout: launchers and drawers anew */
    read_desks();
    read_tasks();
    status_show();
    clock_restart();
}

/* another theme: the icons in its colours */
static void load_menu_icon(void)
{
    if (B.s->img)
        sx_image_free(B.s->img);
    B.s->img = sx_icon_load(B.a, "slynx", icon_px());      /* the menu button: slynx's lynx */
    if (!B.s->img)
        B.s->img = sx_icon_load(B.a, "slynxnav", icon_px());   /* an older icon theme: the menu's own */
    if (!B.s->img)
        B.s->img = sx_icon_letter(B.a, "s", icon_px(), B.s->letter);
}

static unsigned FONTS_SEEN;             /* the fonts_serial the bar was made at (a new scale counts too) */

static void on_theme(SxApp *a, void *data)
{
    (void) data;
    if (FONTS_SEEN != a->fonts_serial) {
        restart();                      /* another font or scale: everything at its new size */
        return;
    }
    status_icons_forget();
    load_menu_icon();
    for (int i = 0; i < B.n_pins; i++)      /* the pinned ones too: they kept the old colours */
        pin_icon(B.pin[i], B.pin_app[i]);
    sx_window_relayout(B.win);
}

int main(int argc, char **argv)
{
    if (sx_help(argc, argv, "slynxbar"))
        return 0;
    signal(SIGCHLD, SIG_IGN);
    B.n = 1;
    for (int i = 1; i < argc; i++)
        if (!strcmp(argv[i], "--bar") && i + 1 < argc)
            B.n = atoi(argv[++i]);
    if (B.n < 1 || B.n > MAX_BARS) {
        fprintf(stderr, "slynxbar: --bar 1 … %d\n", MAX_BARS);
        return 2;
    }
    if (argc == 3 && !strcmp(argv[1], "--music")) {     /* for your own keys (slynxsys → Keys) */
        static const char *const W[] = { "play-pause", "next", "previous" };
        int what = -1;
        for (int i = 0; i < 3; i++)
            if (!strcmp(argv[2], W[i]))
                what = i;
        Display *d = what >= 0 ? XOpenDisplay(NULL) : NULL;
        Window to = d ? XGetSelectionOwner(d, XInternAtom(d, "_SLYNX_MUSIC", False)) : None;
        if (what < 0)
            fprintf(stderr, "slynxbar --music play-pause | next | previous\n");
        else if (to == None)
            fprintf(stderr, "slynxbar: no bar shows the music widget\n");
        else {
            XEvent e = { 0 };
            e.xclient.type = ClientMessage;
            e.xclient.window = to;
            e.xclient.message_type = XInternAtom(d, "_SLYNX_MUSIC", False);
            e.xclient.format = 32;
            e.xclient.data.l[0] = what;
            XSendEvent(d, to, False, NoEventMask, &e);
            XSync(d, False);
        }
        if (d)
            XCloseDisplay(d);
        return what >= 0 && to != None ? 0 : 1;
    }
    ARGV = argv;
    snprintf(B.prog, sizeof B.prog, B.n == 1 ? "bar" : "bar%d", B.n);
    B.a = sx_open();
    if (!B.a)
        return 1;
    B.a->stay = 1;
    conf_read();
    if (!B.show)
        return 0;
    char sel[32];                       /* one of each: this bar's selection */
    snprintf(sel, sizeof sel, "_SLYNXBAR_S%d", B.n);
    Atom mine = atom(sel);
    if (XGetSelectionOwner(B.a->dpy, mine) != None)
        return 0;                       /* it runs already */
    main_monitor();
    int sw = B.mw, sh = B.mh;
    /* a dock before anyone sees it: mapped first and named after, slynx-wm could take it for a
     * window and frame it (it did, at a login). It shows when it should (poll). Made at its own
     * size from the start (standing: its width, the screen's height): never resized after */
    int ww = standing() ? bar_h() : sw, wh = standing() ? sh : bar_h();
    if (B.opacity < 100)                /* see-through: a 32-bit window, blended by the compositor */
        sx_use_argb(B.a);
    B.win = sx_window_new_hidden(B.a, _("slynxbar"), sx_to_pt(B.a, ww), sx_to_pt(B.a, wh), 7.5, 7.5, paint, NULL, NULL);
    Atom dock = atom("_NET_WM_WINDOW_TYPE_DOCK");
    XChangeProperty(B.a->dpy, B.win->win, atom("_NET_WM_WINDOW_TYPE"), XA_ATOM, 32, PropModeReplace,
                    (unsigned char *) &dock, 1);
    XSetSelectionOwner(B.a->dpy, mine, B.win->win, CurrentTime);
    publish_zone();
    read_covered();
    (void) sh;
    B.apps = sx_programs_load(&B.n_apps);
    B.s = cell_new(K_S, 0);
    load_menu_icon();
    read_pins();
    B.clock = sx_label_new(B.win, _("00:00"), standing() || bar_font() != B.a->font ? SX_LABEL_SMALL : SX_LABEL_NORMAL);
    B.clock2 = sx_label_new(B.win, "", SX_LABEL_SMALL);
    sx_label_even_digits(B.clock, 1);
    sx_label_even_digits(B.clock2, 1);
    B.clock_hit = cell_new(K_CLOCK, 0);   /* over the clock, made after it: clicks come to it */
    B.net = cell_new(K_NET, 0);
    B.snd = cell_new(K_SND, 0);
    B.clip = cell_new(K_CLIP, 0);
    B.osk = cell_new(K_OSK, 0);
    B.temp = cell_new(K_TEMP, 0);
    B.quiet = cell_new(K_QUIET, 0);
    quiet_show(B.a, NULL);              /* a time already running */
    B.bat = cell_new(K_BAT, 0);
    B.kbd = cell_new(K_KBD, 0);
    B.music = cell_new(K_MUSIC, 0);
    B.bt = cell_new(K_BT, 0);
    B.locks = cell_new(K_LOCKS, 0);
    int xkb_op, xkb_err, xkb_maj = XkbMajorVersion, xkb_min = XkbMinorVersion;
    if (XkbQueryExtension(B.a->dpy, &xkb_op, &B.xkb_event, &xkb_err, &xkb_maj, &xkb_min)) {
        /* told when the layout changes (the keyboard's name) and when a lock key does (lock-keys) */
        XkbSelectEventDetails(B.a->dpy, XkbUseCoreKbd, XkbStateNotify, XkbGroupStateMask | XkbModifierLockMask,
                              XkbGroupStateMask | XkbModifierLockMask);
        XkbStateRec st;
        if (XkbGetState(B.a->dpy, XkbUseCoreKbd, &st) == Success)
            B.locked = st.locked_mods;
        B.num_mask = XkbKeysymToModifiers(B.a->dpy, XK_Num_Lock);
    } else {
        B.xkb_event = 0;
    }
    battery_tick(B.a, NULL);            /* now, then every 10 s */
    B.more_pins = cell_new(K_MORE, 0);  /* », shown only when something doesn't fit */
    B.more_tasks = cell_new(K_MORE, 1);
    sx_widget_show(&B.more_pins->base, 0);
    sx_widget_show(&B.more_tasks->base, 0);
    read_desks();                       /* before the windows: they are shown by it */
    read_tasks();
    read_tray();
    read_kbd();
    XSelectInput(B.a->dpy, B.a->root, PropertyChangeMask | SubstructureNotifyMask);
    B.a->on_other = on_other;
    B.a->on_settings = on_settings;
    FONTS_SEEN = B.a->fonts_serial;
    B.a->on_theme = on_theme;
    status_start(B.a, status_changed);
    status_show();
    B.win->layout = layout;
    sx_window_relayout(B.win);
    clock_tick(B.a, NULL);
    poll(B.a, NULL);
    tray_watch(B.a, on_tray_list, on_tray_item);    /* told when the tray changes, not asked every few seconds */
    sx_main(B.a);
    return 0;
}
