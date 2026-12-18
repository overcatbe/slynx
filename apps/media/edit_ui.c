/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The Edit tab: the project's recordings (Add puts one on the timeline: its tracks on their rows),
 * the preview (the finished picture at the playhead; ▶ plays it with its sound), the timeline.
 *
 *   the ruler          click or drag: the playhead goes there
 *   a row's header     □ on / off (a row switched off isn't seen or heard); a sound row's volume:
 *                      drag its bar (a double click: 100 %) or the mouse wheel over it; drag the
 *                      name: the row up or down among its kind; right click: a new video or sound
 *                      row, or an empty one away. The picture rows first (the top one is on top
 *                      in the picture), a line, then the sound rows
 *   a clip             click: chosen (Shift: one more); drag: moves it along its row or onto
 *                      another row of its kind (it snaps to the playhead and the other clips'
 *                      edges; never onto another clip)
 *   empty space        click: nothing chosen, the playhead there
 *   the wheel          along the timeline (Shift: the rows up and down; a scroll bar at the right
 *                      when they don't fit); Ctrl+wheel zooms around the mouse; − / + (and the
 *                      keys) zoom around the playhead; a double click on the ruler: all of it
 *   the razor (C)      a click cuts a clip right there, only its row (Shift: every row); a line
 *                      shows where (it snaps to the playhead and the other cuts); V: the arrow
 *
 *   S        cut every row at the playhead      Shift+S   only the chosen clip's row
 *   right click        a menu: Normal (the arrow), Razor, Copy, Paste, Blend at the start / end, Delete
 *                      (the chosen clips stay chosen); on a blend: See-through, Black, White, Remove
 *   a blend's end      dragged: shorter or longer (it catches at 0.25, 0.5, 1 and 2 s)
 *   keys               the lane along a chosen picture's foot: a click makes a key with its place, size and
 *                      angle; changed in the preview elsewhere, there's a new one; right click: Edit, Delete
 *   a mask's row       the thin one over a layer with a mask (right click on a clip: Add mask): a click:
 *                      worked on in the preview; once more: a key of its own; right click: its shape, Remove
 *   text               right click: Add text…; a double click on it: its window
 *   a picture's end    (png, jpg, webp) dragged: shown longer or shorter, up to the next clip
 *   a clip's line      its volume (sound) or how much of it shows (picture): a click on it makes a
 *                      point, points drag, a double click takes one away
 *   ↑ / ↓    the chosen sound clips' gain, 1 dB (Shift: 6)
 *   Delete   the chosen clips away, a gap stays
 *   Ctrl+C / Ctrl+V   copy the chosen clips / paste them at the playhead, each on its row, over
 *            what's there
 *   Space    play / stop   Home / End   to the start / end   ← →   a frame (Shift: a second)
 *   Ctrl+Z / Ctrl+Shift+Z (Ctrl+Y)   undo / redo
 *
 * The preview: Format (above it) is the finished picture's shape. Drag a picture in it to move it,
 * the wheel or its corners make it bigger or smaller (bigger than the canvas too: what's past the
 * edge is cut off), just outside a corner the mouse turns it (it catches at 0°, 45°, 90° …; a right
 * click: Turn left, Turn right), a double click puts it back; Shift: every clip of that row. Not placed by hand: the camera
 * rows in the corner the recording had.
 *
 * Every change is saved at once (slynxmedia.edit in the project folder). */
#define _GNU_SOURCE
#include "edit.h"
#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <X11/cursorfont.h>
#include <sys/stat.h>
#include <time.h>
#include <X11/extensions/Xrender.h>
#include <X11/keysym.h>

#define HEAD_W 180                      /* a row's header, at scale 1 */
#define RULER_H 26
#define SB_W 10                         /* the timeline's scroll bar (rows that don't fit) */
#define VROW_H 60
#define AROW_H 50


typedef struct {
    SxWidget base;
} Simple;

static struct {
    SxApp *a;
    SxWindow *win;
    int shown;
    char dir[4096];                     /* the project folder; "" none */
    /* the left */
    SxWidget *lab_rec, *list, *b_add, *b_import, *proj;
    char files[256][256];
    const char *items[256];
    int n_files;
    /* the preview */
    Simple *pv;
    Pixmap pix;
    Picture pic;
    int pw, ph, have;
    int still_timer;
    /* the buttons */
    SxWidget *b_start, *b_play, *b_end, *time;
    SxWidget *b_razor, *b_undo, *b_redo, *b_zin, *b_zout;
    SxWidget *b_export, *lab_fmt, *fmt;
    /* the timeline */
    Simple *tl;
    double playhead, scroll, pps;       /* seconds; seconds at the left edge; pixels a second */
    int fitted;                         /* zoomed to fit once there's something */
    int play_timer;
    /* a press on the timeline */
    int drag;                           /* 0 none, 1 the playhead, 2 clips */
    double press_t, grab_at, grab_len;  /* the grabbed clip, where it was */
    int press_r, drag_dr;               /* its row then; how many rows it's moved now */
    int vscroll, bar_grab;              /* rows scrolled up (px); where the bar's thumb was held */
    int menu_r;                         /* the row a right click on the headers was on; -1 none */
    int vol_r;                          /* the sound row whose volume bar is held */
    double vol_click, vol_wheel, vol_snapped;   /* when its bar was clicked, wheeled, an undo step taken */
    double gain_at;                     /* when ↑ / ↓ changed a clip's gain last */
    int key_r, key_i, key_k;            /* the point of a clip's line held: row, clip, point */
    double key_click;                   /* when a point was pressed last (a double click: away) */
    int moved;
    int razor;                          /* the razor's on: a click cuts */
    int hov_x, hov_r;                   /* the mouse over the timeline (the razor's line); -1 none */
    double ruler_click;                 /* when the ruler was clicked last (a double click fits) */
    /* a picture in the preview: under the mouse, held, wheeled */
    int pv_r, pv_i;                     /* row, clip; -1 none */
    int pv_drag, pv_moved, pv_shift;
    int pv_x0, pv_y0;
    double pv_px0[MAX_CLIPS], pv_py0[MAX_CLIPS], pv_s0[MAX_CLIPS];  /* where the moved ones were, their size */
    double pv_t0[MAX_CLIPS];            /* and their angle */
    double pv_ax, pv_ay, pv_bw0, pv_bh0;  /* a resize: the corner that stays, the held one's size then;
                                         * a turn: the picture's middle */
    double pv_a0;                       /* a turn: the mouse's angle from there when pressed */
    int pv_rim;                         /* the mouse just outside a corner: it turns */
    SxWidget *grip_w, *grip_h;          /* between the recordings and the preview; over the timeline */
    int side_w, pv_part;                /* what they set: SIDE_W, PV_PART as it comes */
    int lay_w, lay_pvh, lay_h;          /* as laid out: the recordings' width, the preview's height, the tab's */
    int grip_from;
    int pointer;                        /* the mouse pointer now: mouse_shape() */
    int bl_hot;                         /* the mouse on (or holding) a blend's end: row, clip, EDGE_*, which end */
    int bl_r, bl_i, bl_e, bl_s;
    int menu_br, menu_bi, menu_be;      /* the blend a right click was on */
    int st_hot, st_r, st_i;             /* the mouse on (or holding) a still picture's end */
    int mv_r, mv_i, mv_k;               /* the key held, or right clicked: row, clip, which */
    double mv_click;                    /* when one was pressed last (twice: away) */
    double clip_click;                  /* when a clip was pressed last, which */
    int clip_r, clip_i;
    /* the mask worked on: row, clip; -1 none. Held: 1 it's moved, else the sides that go along */
    int mk_r, mk_i, mk_held, mk_moved, mk_shift;
    double mk_u0, mk_v0;                /* where the mouse took it (in parts of the picture) */
    MaskAt mk_0;                        /* as it was then */
    int mm_r, mm_i;                     /* the mask a right click was on */
    int menu_pr, menu_pi;               /* the picture a right click in the preview was on */
    double pv_click, pv_wheel;          /* when last clicked, wheeled (one undo step for a run) */
} E = { .still_timer = -1, .play_timer = -1, .pps = 40, .hov_x = -1, .hov_r = -1, .pv_r = -1, .pv_i = -1, .menu_r = -1, .menu_pr = -1, .menu_br = -1, .vol_r = -1, .mk_r = -1, .mm_r = -1 };


static void changed(void);
static void tone_follow(void);
static void text_follow(void);
static void tx_close(SxWidget *w, void *d);
static void text_open(int r, int i, int fresh);
static Clip *mask_clip(void);
static void draw_strip(SxCanvas *cv, int r, int i);
static void ask_still(void);
static unsigned modifiers(void);
static int clip_box(int r, int i, double *x, double *y, double *w, double *h);
static void src_size(const Clip *c, int *sw, int *sh);
static void set_playhead(double t, int still);
static void save(void);
static int wof(SxWidget *w);

void edit_say(const char *t);
static void grip_drag(SxWidget *w, int moved, int phase, void *data);
static void grip_double(SxWidget *w, void *data);

/* ---- small helpers ---- */
static int px(int v)
{
    return sx_px(E.a, v);
}

static void edit_file(char *out, size_t n)
{
    snprintf(out, n, "%s/slynxmedia.edit", E.dir);
}

static void save(void)
{
    if (!*E.dir)
        return;
    char p[4200];
    edit_file(p, sizeof p);
    if (!tl_save(p))
        edit_say(_("The timeline couldn't be saved."));
}

static void time_text(double t, char *out, size_t n)
{
    if (t < 0)
        t = 0;
    int cs = (int) (t * 100 + 0.5);
    snprintf(out, n, "%02d:%02d:%02d.%02d", cs / 360000, cs / 6000 % 60, cs / 100 % 60, cs % 100);
}

static void show_time(void)
{
    char a[32], b[32], t[80];
    time_text(E.playhead, a, sizeof a);
    time_text(tl_end(), b, sizeof b);
    snprintf(t, sizeof t, "%s / %s", a, b);
    sx_label_set(E.time, t);
}

/* ---- the timeline's geometry ---- */
#define MASK_H 22                       /* a thin row over a picture row with a mask in it */

static int strip_h(int r)               /* (0: it has none) */
{
    for (int i = 0; TL.rows[r].kind == ROW_VIDEO && i < TL.rows[r].n; i++)
        if (TL.rows[r].clips[i].mask)
            return px(MASK_H);
    return 0;
}

static int row_h(int r)
{
    return px(TL.rows[r].kind == ROW_VIDEO ? VROW_H : AROW_H) + strip_h(r);
}

static const XftColor *mask_color(void) /* amber: no other thing here has it */
{
    static XftColor col;
    if (!col.color.alpha) {
        XRenderColor v = { 0xf5f5, 0xa6a6, 0x2323, 0xffff };
        XftColorAllocValue(E.a->dpy, E.a->visual, DefaultColormap(E.a->dpy, DefaultScreen(E.a->dpy)), &v, &col);
    }
    return &col;
}

/* the order shown: the picture rows from the top layer down (the last row is drawn on top of the
 * others, so it's shown first), then the sound rows; it's the same both ways */
static int shown(int k)
{
    int nv = 0;
    while (nv < TL.n_rows && TL.rows[nv].kind == ROW_VIDEO)
        nv++;
    return k < nv ? nv - 1 - k : k;
}

static int row_y(int r)                 /* in the widget (r = TL.n_rows: under the last) */
{
    int y = px(RULER_H) - E.vscroll;
    for (int k = 0; k < shown(r); k++)
        y += row_h(shown(k));
    return y;
}

static int head_w(void)
{
    return px(HEAD_W);
}

/* a sound row's volume bar (in the widget): 0 % at the left, 200 % at the right */
static void vol_bar(int r, int *x, int *y, int *w)
{
    *x = px(8) + px(16) + px(8);
    *y = row_y(r) + row_h(r) - px(16);
    *w = head_w() - px(80);
}

static int vol_at(int r, int x)         /* the volume for the mouse at x (near 100: 100) */
{
    int vx, vy, vw;
    vol_bar(r, &vx, &vy, &vw);
    int v = (int) lround((double) (x - vx) / vw * 200);
    v = v < 0 ? 0 : v > 200 ? 200 : v;
    return abs(v - 100) <= 6 ? 100 : v;
}

/* up and down: the rows taller than the timeline scroll (the ruler stays) */
static int vmax(void)
{
    int all = 0;
    for (int r = 0; r < TL.n_rows; r++)
        all += row_h(r);
    int m = all - (E.tl->base.h - px(RULER_H));
    return m > 0 ? m : 0;
}

static void vclamp(void)
{
    int m = vmax();
    if (E.vscroll > m)
        E.vscroll = m;
    if (E.vscroll < 0)
        E.vscroll = 0;
}

/* the scroll bar's thumb (in the widget); 0: everything fits */
static int vbar(int *x, int *y, int *w, int *h)
{
    int m = vmax();
    if (!m)
        return 0;
    int vis = E.tl->base.h - px(RULER_H);
    *h = vis * vis / (vis + m);
    if (*h < px(24))
        *h = px(24);
    *w = px(SB_W) - px(4);
    *x = E.tl->base.w - px(SB_W) + px(2);
    *y = px(RULER_H) + (int) ((double) E.vscroll / m * (vis - *h));
    return 1;
}

static double x_to_t(int x)             /* x in the widget */
{
    return E.scroll + (x - head_w()) / E.pps;
}

static int t_to_x(double t)
{
    return head_w() + (int) lround((t - E.scroll) * E.pps);
}

static void fit(void)
{
    int w = E.tl->base.w - head_w() - px(20);
    double end = tl_end();
    if (w > 50 && end > 0.1) {
        E.pps = w / end;
        E.scroll = 0;
        E.fitted = 1;
    }
}

static void keep_visible(void)          /* the playhead in view */
{
    int w = E.tl->base.w - head_w();
    if (w <= 0)
        return;
    double vis = w / E.pps;
    if (E.playhead < E.scroll)
        E.scroll = E.playhead;
    else if (E.playhead > E.scroll + vis * 0.95)
        E.scroll = E.playhead - vis * 0.1;
    if (E.scroll < 0)
        E.scroll = 0;
}

static double now_s(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return ts.tv_sec + ts.tv_nsec / 1e9;
}

/* where the razor would cut with the mouse at x: snapped to the playhead and the other cuts */
static double razor_t(int x)
{
    return tl_snap_time(x_to_t(x), E.playhead, px(8) / E.pps, 0);
}

/* ---- painting the timeline ---- */
static void clip_rect(int r, const Clip *c, int *x, int *y, int *w, int *h)
{
    SxWidget *wd = &E.tl->base;
    *x = wd->x + t_to_x(c->at);
    *w = (int) lround(tl_clip_len(c) * E.pps);
    if (*w < 2)
        *w = 2;
    *y = wd->y + row_y(r) + strip_h(r) + px(3);
    *h = row_h(r) - strip_h(r) - px(6);
}

/* a clip's line: sound its volume (silent at the bottom, +12 dB at the top, 0 dB at 5/6), a picture
 * how much of it shows (none at the bottom, all at the top); y in its rect cy … cy + ch */
#define LINE_PAD 5

static int level_y(int kind, double v, int cy, int ch)
{
    double f = kind == ROW_VIDEO ? v : (v - GAIN_MIN) / (GAIN_MAX - GAIN_MIN);
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    int top = cy + px(LINE_PAD), bot = cy + ch - px(LINE_PAD);
    return bot - (int) lround(f * (bot - top));
}

static double y_level(int kind, int y, int cy, int ch)
{
    int top = cy + px(LINE_PAD), bot = cy + ch - px(LINE_PAD);
    double f = bot > top ? (double) (bot - y) / (bot - top) : 0;
    f = f < 0 ? 0 : f > 1 ? 1 : f;
    return kind == ROW_VIDEO ? f : GAIN_MIN + f * (GAIN_MAX - GAIN_MIN);
}

/* a blend's place: the cut or edge it's at, and its ends (absolute x); row r, clip i */
static void blend_span(int r, int i, int edge, int *at, int *x0, int *x1)
{
    const Row *w = &TL.rows[r];
    int x, cy, cw, ch;
    clip_rect(r, &w->clips[i], &x, &cy, &cw, &ch);
    double l = tl_blend(w, i, edge);
    if (edge == EDGE_IN)
        *at = *x0 = x, *x1 = x + (int) lround(l * E.pps);
    else if (edge == EDGE_OUT)
        *at = *x1 = x + cw, *x0 = x + cw - (int) lround(l * E.pps);
    else {
        int h = (int) lround(l / 2 * E.pps);
        h = h < px(3) ? px(3) : h;
        *at = x + cw, *x0 = *at - h, *x1 = *at + h;
    }
}

/* the blend at x, y (in the widget): 1 on it; grip: only on an edge that drags it (side: which) */
static int blend_at(int x, int y, int grip, int *rr, int *ii, int *ee, int *side)
{
    int ax = E.tl->base.x + x, near = px(5) + 1;
    if (x < head_w() || y < px(RULER_H))
        return 0;
    for (int r = 0; r < TL.n_rows; r++) {
        if (y < row_y(r) + strip_h(r) || y >= row_y(r) + row_h(r))
            continue;
        int best = 0;
        for (int i = 0; i < TL.rows[r].n; i++)
            for (int e = EDGE_IN; e <= EDGE_CUT; e++) {
                if (tl_blend(&TL.rows[r], i, e) <= 0)
                    continue;
                int at, x0, x1;
                blend_span(r, i, e, &at, &x0, &x1);
                for (int s = 0; s < 2 && grip; s++) {   /* its ends that move: not the clip's own edge */
                    int gx = s ? x1 : x0;
                    if ((e == EDGE_IN && !s) || (e == EDGE_OUT && s) || abs(ax - gx) >= near)
                        continue;
                    near = abs(ax - gx), best = 1;
                    *rr = r, *ii = i, *ee = e, *side = s;
                }
                if (!grip && ax >= x0 - px(4) && ax <= x1 + px(4)) {
                    *rr = r, *ii = i, *ee = e;
                    return 1;
                }
            }
        return best;
    }
    return 0;
}

/* a still picture's end at x, y (in the widget): dragged, it's shown longer or shorter */
static int picture_end_at(int x, int y, int *rr, int *ii)
{
    int near = px(6) + 1;
    if (x < head_w() || y < px(RULER_H))
        return 0;
    for (int r = 0; r < TL.n_rows; r++) {
        const Row *w = &TL.rows[r];
        if (w->kind != ROW_VIDEO || y < row_y(r) + strip_h(r) || y >= row_y(r) + row_h(r))
            continue;
        for (int i = 0; i < w->n; i++) {
            int d = abs(x - t_to_x(w->clips[i].at + tl_clip_len(&w->clips[i])));
            if (media_is_picture(w->clips[i].file) && d < near)
                near = d, *rr = r, *ii = i;
        }
    }
    return near <= px(6);
}

/* ---- a picture's keys: a lane along the clip's foot (the chosen one's, or with keys in it). A click
 * in it: a key there, with the place, size and angle it has ---- */
#define LANE_H 13

static int lane(int r, int i, int *x, int *y, int *w, int *h)      /* absolute; 0: it has none now */
{
    const Clip *c = &TL.rows[r].clips[i];
    if (TL.rows[r].kind != ROW_VIDEO || (!c->sel && !c->n_moves))
        return 0;
    int ch;
    clip_rect(r, c, x, y, w, &ch);
    *h = px(LANE_H), *y += ch - *h;
    return 1;
}

static int key_x(const Clip *c, int k)  /* in the widget */
{
    return t_to_x(c->at + c->moves[k].t);
}

/* the lane (and the key in it, k; -1 beside them) at x, y in the widget */
static int lane_at(int x, int y, int *rr, int *ii, int *kk)
{
    int lx, ly, lw, lh, near = px(6) + 1, hit = 0;
    if (x < head_w() || y < px(RULER_H))
        return 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (!lane(r, i, &lx, &ly, &lw, &lh) || E.tl->base.y + y < ly || E.tl->base.y + y >= ly + lh)
                continue;
            for (int k = 0; k < c->n_moves; k++)
                if (abs(key_x(c, k) - x) < near)
                    near = abs(key_x(c, k) - x), hit = 1, *rr = r, *ii = i, *kk = k;
            if (near > px(6) && E.tl->base.x + x >= lx && E.tl->base.x + x < lx + lw)
                hit = 1, *rr = r, *ii = i, *kk = -1;
        }
    return hit;
}

static void draw_lane(SxCanvas *cv, int r, int i)
{
    SxTheme *t = &E.a->theme;
    const Clip *c = &TL.rows[r].clips[i];
    int x, y, w, h;
    if (!lane(r, i, &x, &y, &w, &h))
        return;
    sx_fill(cv, &t->sidebar, x + 1, y, w - 2, h - 1);
    for (int k = 0; k < c->n_moves; k++) {      /* a key: a diamond; the one at the playhead lit */
        int kx = E.tl->base.x + key_x(c, k), ky = y + h / 2, s = px(5);
        const XftColor *col = fabs(c->at + c->moves[k].t - E.playhead) < PICTURE_T / 2 ? &t->accent : &t->fg;
        sx_triangle(cv, col, kx - s, ky, kx + s, ky, kx, ky - s);
        sx_triangle(cv, col, kx - s, ky, kx + s, ky, kx, ky + s);
    }
}

static void key_menu(void);
static void mkey_menu(void);
static void mask_menu(void);

/* ---- masks: the thin row over a masked layer. A click on a mask there: it's worked on in the
 * preview; then a click beside its keys makes a new one ---- */
enum { SIDE_L = 2, SIDE_R = 4, SIDE_T = 8, SIDE_B = 16 };

static Clip *mask_clip(void)            /* the one worked on */
{
    if (E.mk_r < 0 || E.mk_r >= TL.n_rows || E.mk_i < 0 || E.mk_i >= TL.rows[E.mk_r].n)
        return NULL;
    Clip *c = &TL.rows[E.mk_r].clips[E.mk_i];
    return c->mask ? c : NULL;
}

static Clip *mask_here(void)            /* … and there at the playhead: the preview works on it */
{
    Clip *c = render_playing() ? NULL : mask_clip();
    return c && E.playhead >= c->at && E.playhead < c->at + tl_clip_len(c) ? c : NULL;
}

static void mask_end(void)              /* back to the pictures */
{
    if (E.mk_r < 0)
        return;
    E.mk_r = E.mk_i = -1, E.mk_held = 0;
    sx_widget_redraw(&E.tl->base);
    ask_still();
}

static void mask_edit(int r, int i, double t)   /* t: the playhead there, when it isn't on the clip */
{
    const Clip *c = &TL.rows[r].clips[i];
    E.mk_r = r, E.mk_i = i, E.mk_held = 0, E.pv_r = E.pv_i = -1, E.pv_rim = 0;
    if (E.playhead < c->at || E.playhead >= c->at + tl_clip_len(c) - 1e-6)
        set_playhead(t < c->at ? c->at : t, 1);
    edit_say(_("The mask: drag its sides, or all of it. Esc: done."));
    sx_widget_redraw(&E.tl->base);
    ask_still();
}

static void mask_store(MaskAt m)
{
    Clip *c = mask_clip();
    if (!c)
        return;
    m.t = E.playhead - c->at;
    if (!c->n_mask)
        c->mask_at = m;
    else if (tl_mask_put(c, m) < 0)
        edit_say(_("No room for more keys on this clip."));
    Row *w = &TL.rows[E.mk_r];
    for (int i = 0; i < w->n && E.mk_shift; i++)        /* Shift: the row's other masks as this one */
        if (w->clips[i].mask && !w->clips[i].n_mask)
            w->clips[i].mask_at = m;
}

static int strip_bar(int r, int i, int *x, int *y, int *w, int *h)
{
    const Clip *c = &TL.rows[r].clips[i];
    if (!c->mask)
        return 0;
    clip_rect(r, c, x, y, w, h);
    *y = E.tl->base.y + row_y(r) + px(3), *h = strip_h(r) - px(4);
    return 1;
}

static int mkey_x(const Clip *c, int k) /* in the widget */
{
    return t_to_x(c->at + c->mask_keys[k].t);
}

static int strip_at(int x, int y, int *rr, int *ii, int *kk)    /* as lane_at */
{
    int bx, by, bw, bh, near = px(6) + 1, hit = 0;
    if (x < head_w() || y < px(RULER_H))
        return 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (!strip_bar(r, i, &bx, &by, &bw, &bh) || E.tl->base.y + y < by || E.tl->base.y + y >= by + bh)
                continue;
            for (int k = 0; k < c->n_mask; k++)
                if (abs(mkey_x(c, k) - x) < near)
                    near = abs(mkey_x(c, k) - x), hit = 1, *rr = r, *ii = i, *kk = k;
            if (near > px(6) && E.tl->base.x + x >= bx && E.tl->base.x + x < bx + bw)
                hit = 1, *rr = r, *ii = i, *kk = -1;
        }
    return hit;
}

static void draw_strip(SxCanvas *cv, int r, int i)
{
    SxTheme *t = &E.a->theme;
    const Clip *c = &TL.rows[r].clips[i];
    int x, y, w, h, lit = E.mk_r == r && E.mk_i == i;
    if (!strip_bar(r, i, &x, &y, &w, &h))
        return;
    XftColor fill;
    sx_color_mix(E.a, &t->surface, mask_color(), lit ? 60 : 30, &fill);
    sx_rrect_border(cv, &fill, lit ? &t->fg : mask_color(), x, y, w, h, px(3), lit ? px(2) : 1);
    for (int k = 0; k < c->n_mask; k++) {
        int kx = E.tl->base.x + mkey_x(c, k), ky = y + h / 2, s = px(5);
        const XftColor *col = fabs(c->at + c->mask_keys[k].t - E.playhead) < PICTURE_T / 2 ? &t->accent : &t->fg;
        sx_triangle(cv, col, kx - s, ky, kx + s, ky, kx, ky - s);
        sx_triangle(cv, col, kx - s, ky, kx + s, ky, kx, ky + s);
    }
}

static void strip_press(int r, int i, int k, int x)
{
    Clip *c = &TL.rows[r].clips[i];
    double now = now_s(), last = tl_clip_len(c) - PICTURE_T;
    int was = E.mk_r == r && E.mk_i == i;
    if (!was)
        mask_edit(r, i, x_to_t(x));
    if (k >= 0 && now - E.mv_click < 0.4 && E.mv_r == r && E.mv_i == i && E.mv_k == k) {
        E.mv_click = 0;
        tl_snap();
        tl_mask_remove(c, k);
        changed();
        return;
    }
    E.moved = 0;
    if (k < 0) {
        if (!was)
            return;                     /* the first click: it's the one worked on */
        double t = x_to_t(x) - c->at;
        if (abs(t_to_x(E.playhead) - x) <= px(6))
            t = E.playhead - c->at;
        t = t > last ? last : t;
        t = t < 0 || t * E.pps < px(5) ? 0 : t;
        if (c->n_mask >= MAX_MOVES) {
            edit_say(_("No room for more keys on this clip."));
            return;
        }
        tl_snap();
        k = tl_mask_put(c, tl_mask_at(c, t));
        E.moved = 1;
    }
    E.mv_click = now;
    E.mv_r = r, E.mv_i = i, E.mv_k = k, E.drag = 10;
    set_playhead(c->at + c->mask_keys[k].t, 0);
}

/* a press in a lane: on a key it's held (the playhead there; twice: away), beside them a new one */
static void lane_press(int r, int i, int k, int x)
{
    Clip *c = &TL.rows[r].clips[i];
    double now = now_s(), last = tl_clip_len(c) - PICTURE_T;
    if (k >= 0 && now - E.mv_click < 0.4 && E.mv_r == r && E.mv_i == i && E.mv_k == k) {
        E.mv_click = 0;
        tl_snap();
        tl_move_remove(c, k);
        changed();
        return;
    }
    E.moved = 0;
    if (k < 0) {
        double t = x_to_t(x) - c->at;
        if (abs(t_to_x(E.playhead) - x) <= px(6))
            t = E.playhead - c->at;     /* at the playhead, when that's near */
        t = t > last ? last : t;
        t = t < 0 || t * E.pps < px(5) ? 0 : t;
        if (c->n_moves >= MAX_MOVES) {
            edit_say(_("No room for more keys on this clip."));
            return;
        }
        tl_snap();
        if (!c->n_moves) {              /* its first: as it lies */
            int cw, ch, sw, sh;
            src_size(c, &sw, &sh);
            if (render_canvas(E.dir, &cw, &ch))
                tl_fix_place(r, c, sw, sh, cw, ch);
        }
        Move m = tl_move_at(c, t);
        k = tl_move_put(c, m);
        E.moved = 1;
    }
    E.mv_click = now;
    E.mv_r = r, E.mv_i = i, E.mv_k = k, E.drag = 9;
    set_playhead(c->at + c->moves[k].t, 0);
}

/* so many seconds, in a little box over the middle of x0 … x1 */
static void draw_seconds(SxCanvas *cv, double l, int x0, int x1, int y)
{
    SxTheme *t = &E.a->theme;
    char s[32];
    snprintf(s, sizeof s, fabs(l * 10 - lround(l * 10)) > 1e-3 ? "%.2f s" : "%.1f s", l);
    int tw = sx_text_width(E.a, E.a->font_small, s), th = sx_font_height(E.a->font_small);
    int tx = (x0 + x1) / 2 - tw / 2, lo = E.tl->base.x + head_w() + px(6);
    tx = tx < lo ? lo : tx;
    sx_rrect(cv, &t->sidebar, tx - px(5), y - px(1), tw + px(10), th + px(2), px(3));
    sx_text(cv, E.a->font_small, &t->fg, tx, y, s);
}

/* a blend drawn: see-through a slope (across a cut: a cross), black or white a corner of it; its
 * ends that can be dragged with a grip */
static void draw_one_blend(SxCanvas *cv, int r, int i, int edge)
{
    SxTheme *t = &E.a->theme;
    Row *w = &TL.rows[r];
    if (tl_blend(w, i, edge) <= 0)
        return;
    int at, x0, x1, x, cy, cw, ch;
    blend_span(r, i, edge, &at, &x0, &x1);
    clip_rect(r, &w->clips[i], &x, &cy, &cw, &ch);
    int how = w->kind == ROW_VIDEO ? *tl_blend_how(w, i, edge) : HOW_CLEAR;
    if (how == HOW_CLEAR) {
        if (edge != EDGE_OUT)
            sx_line(cv, &t->fg, x0, cy + ch, x1, cy, px(2));
        if (edge != EDGE_IN)
            sx_line(cv, &t->fg, x0, cy, x1, cy + ch, px(2));
    } else {
        XftColor col;
        sx_color_mix(E.a, &t->bg, &t->fg, how == HOW_WHITE ? 92 : 5, &col);
        if (edge != EDGE_OUT)
            sx_triangle(cv, &col, at, cy, x1, cy, at, cy + ch);
        if (edge != EDGE_IN)
            sx_triangle(cv, &col, at, cy, x0, cy, at, cy + ch);
    }
    for (int s = 0; s < 2; s++) {
        if ((edge == EDGE_IN && !s) || (edge == EDGE_OUT && s))
            continue;
        int gx = s ? x1 : x0, hot = E.bl_hot && E.bl_r == r && E.bl_i == i && E.bl_e == edge && E.bl_s == s;
        int gw = hot ? px(5) : px(3), gh = px(14);
        sx_fill(cv, &t->fg, gx - gw / 2, cy + (ch - gh) / 2, gw, gh);
    }
}

static void draw_blends(SxCanvas *cv, int r)    /* over the clips: after they're painted */
{
    for (int i = 0; i < TL.rows[r].n; i++)
        for (int e = EDGE_IN; e <= EDGE_CUT; e++)
            draw_one_blend(cv, r, i, e);
}

/* the mouse pointer: 1 it turns (the preview), 2 it drags an end (the timeline); each sets its own
 * and takes only its own away */
static void mouse_shape(int mine, int want)
{
    static Cursor cur[3];
    if (!want && E.pointer != mine)
        return;
    if (want) {
        if (!cur[mine])
            cur[mine] = XCreateFontCursor(E.a->dpy, mine == 1 ? XC_exchange : XC_sb_h_double_arrow);
        XDefineCursor(E.a->dpy, E.win->win, cur[mine]);
    } else if (E.win->hover != E.grip_w && E.win->hover != E.grip_h) {     /* (a grip has its own) */
        XUndefineCursor(E.a->dpy, E.win->win);
    }
    E.pointer = want ? mine : 0;
}

static void draw_line(SxCanvas *cv, int kind, const Clip *c, int x, int cy, int ch)
{
    SxTheme *t = &E.a->theme;
    XftColor col;
    sx_color_mix(E.a, &t->surface, &t->fg, c->n_keys || (kind == ROW_AUDIO && c->gain != 0) ? 100 : 80, &col);
    double len = tl_clip_len(c);
    /* through the clip's start, its points and its end */
    double ts[MAX_KEYS + 2];
    int n = 0;
    ts[n++] = 0;
    for (int k = 0; k < c->n_keys; k++)
        if (c->keys[k].t > 0 && c->keys[k].t < len)
            ts[n++] = c->keys[k].t;
    ts[n++] = len;
    for (int k = 0; k + 1 < n; k++) {
        int x0 = x + (int) lround(ts[k] * E.pps), x1 = x + (int) lround(ts[k + 1] * E.pps);
        int y0 = level_y(kind, tl_clip_level(kind, c, ts[k]), cy, ch);
        int y1 = level_y(kind, tl_clip_level(kind, c, ts[k + 1]), cy, ch);
        sx_line(cv, &col, x0, y0, x1, y1, c->n_keys ? px(2) : 1);
    }
    for (int k = 0; k < c->n_keys; k++) {   /* its points */
        int kx = x + (int) lround(c->keys[k].t * E.pps);
        int ky = level_y(kind, tl_clip_level(kind, c, c->keys[k].t), cy, ch), s = px(7);
        sx_fill(cv, &t->fg, kx - s / 2, ky - s / 2, s, s);
    }
    if (kind == ROW_AUDIO && c->gain != 0) {    /* its gain, written */
        char g[24];
        snprintf(g, sizeof g, c->gain <= GAIN_MIN + 0.01 ? "−∞ dB" : "%+.0f dB", c->gain);
        sx_text(cv, E.a->font_small, &t->fg, x + px(6), cy + px(2), g);
    }
}

static void draw_thumbs(SxCanvas *cv, const Row *w, const Clip *c, int x, int y, int cw, int ch)
{
    if (tl_is_text(c)) {                /* its words, the first line */
        char first[TEXT_LEN], fit[TEXT_LEN];
        snprintf(first, sizeof first, "%.*s", (int) strcspn(c->text, "\n"), c->text);
        sx_text_fit(E.a, E.a->font, first, cw - px(16), fit, sizeof fit);
        sx_text(cv, E.a->font, w->on ? &E.a->theme.fg : &E.a->theme.disabled, x + px(8), y + px(10), fit);
        return;
    }
    char path[4400];
    snprintf(path, sizeof path, "%s/%s", E.dir, c->file);
    int n = 0;
    const uint32_t *th = media_thumbs(E.a, path, c->stream, &n);
    if (!th || n <= 0)
        return;
    double s = (double) (ch - px(4)) / THUMB_H;
    int tw = (int) (THUMB_W * s), tht = (int) (THUMB_H * s);
    if (tw < 4)
        return;
    sx_canvas_clip(cv, x + 1, y + 1, cw - 2, ch - 2);
    /* one picture each tw pixels, the one for that moment */
    for (int xx = 0; xx < cw; xx += tw) {
        double src = c->in + xx / E.pps;
        int k = (int) (src / THUMB_EVERY);
        if (k >= n)
            k = n - 1;
        if (k < 0)
            k = 0;
        SxImage *im = sx_image_new(E.a, th + (size_t) k * THUMB_W * THUMB_H, THUMB_W, THUMB_H);
        if (im) {
            if (w->on)
                sx_image_draw(cv, im, x + xx, y + px(2), tw, tht);
            else                        /* a row switched off: faded, as its name */
                sx_image_draw_faded(cv, im, x + xx, y + px(2), tw, tht, 30);
            sx_image_free(im);
        }
    }
    sx_canvas_unclip(cv);
}

static void draw_wave(SxCanvas *cv, const Clip *c, int x, int y, int cw, int ch, const XftColor *col)
{
    char path[4400];
    snprintf(path, sizeof path, "%s/%s", E.dir, c->file);
    int n = 0;
    const unsigned char *pk = media_peaks(E.a, path, c->stream, &n);
    if (!pk || n <= 0)
        return;
    int mid = y + ch / 2, half = ch / 2 - px(3);
    SxWidget *wd = &E.tl->base;
    int x0 = x < wd->x + head_w() ? wd->x + head_w() : x, x1 = x + cw > wd->x + wd->w ? wd->x + wd->w : x + cw;
    for (int xx = x0; xx < x1; xx++) {
        double a = c->in + (xx - x) / E.pps, b = c->in + (xx + 1 - x) / E.pps;
        int ia = (int) (a * 100), ib = (int) (b * 100);
        if (ib <= ia)
            ib = ia + 1;
        int m = 0;
        for (int i = ia; i < ib && i < n; i++)
            if (i >= 0 && pk[i] > m)
                m = pk[i];
        double db = tl_clip_level(ROW_AUDIO, c, (xx - x) / E.pps);
        int hh = db <= GAIN_MIN + 0.01 ? 0 : (int) (half * m / 255 * pow(10, db / 20));
        if (hh > half)
            hh = half;
        if (hh > 0)
            sx_fill(cv, col, xx, mid - hh, 1, 2 * hh);
    }
}

static void tl_paint(SxWidget *wd, SxCanvas *cv)
{
    SxTheme *t = &E.a->theme;
    sx_fill(cv, &t->bg, wd->x, wd->y, wd->w, wd->h);
    int hw = head_w();
    vclamp();
    mouse_shape(2, E.drag == 7 || E.drag == 8 || (E.win->hover == wd && (E.bl_hot || E.st_hot) && !E.drag));
    /* the rows */
    for (int k = 0; k < TL.n_rows; k++) {
        int r = shown(k);
        const Row *w = &TL.rows[r];
        int y = wd->y + row_y(r), h = row_h(r);
        if (y > wd->y + wd->h)
            break;
        if (y + h <= wd->y + px(RULER_H))
            continue;                   /* scrolled up under the ruler */
        int top = wd->y + px(RULER_H);  /* nothing of it above the ruler's bottom */
        sx_canvas_clip(cv, wd->x, top, wd->w, wd->y + wd->h - top);
        XftColor ground;
        sx_color_mix(E.a, &t->bg, &t->surface, k % 2 ? 40 : 15, &ground);
        sx_fill(cv, &ground, wd->x, y, wd->w, h);
        XftColor line;
        sx_rule_color(E.a, &line);
        sx_fill(cv, &line, wd->x, y + h - 1, wd->w, 1);
        if (k > 0 && w->kind == ROW_AUDIO && TL.rows[shown(k - 1)].kind == ROW_VIDEO)
            sx_fill(cv, &t->border, wd->x, y - 1, wd->w, px(2));     /* pictures above, sound below */
        /* the header: □ on/off, the name, a sound row's volume */
        sx_fill(cv, &t->surface, wd->x, y, hw, h - 1);
        int sh = strip_h(r);            /* (its mask's row over it) */
        if (sh) {
            sx_fill(cv, &t->sidebar, wd->x + hw, y, wd->w - hw, sh);
            sx_text(cv, E.a->font_small, mask_color(), wd->x + px(32), y + (sh - sx_font_height(E.a->font_small)) / 2,
                    _("Mask"));
        }
        int bx = wd->x + px(8), by = y + sh + (h - sh - px(16)) / 2, bs = px(16);
        sx_rrect_border(cv, w->on ? &t->accent : &t->surface, &t->border, bx, by, bs, bs, px(3), 1);
        if (w->on)
            sx_line(cv, &t->accent_text, bx + bs * 0.25, by + bs * 0.5, bx + bs * 0.45, by + bs * 0.72, px(2)),
            sx_line(cv, &t->accent_text, bx + bs * 0.45, by + bs * 0.72, bx + bs * 0.78, by + bs * 0.3, px(2));
        char name[128];
        sx_text_fit(E.a, E.a->font, w->name, hw - px(40), name, sizeof name);
        sx_text(cv, E.a->font, w->on ? &t->fg : &t->disabled, bx + bs + px(8),
                w->kind == ROW_AUDIO ? y + px(6) : y + sh + (h - sh - sx_font_height(E.a->font)) / 2, name);
        if (w->kind == ROW_AUDIO) {     /* the volume: a bar and its number */
            int vx, vy, vw;
            vol_bar(r, &vx, &vy, &vw);
            vx += wd->x, vy += wd->y;
            sx_rrect(cv, &t->bg, vx, vy, vw, px(6), px(3));
            int f = vw * (w->vol > 200 ? 200 : w->vol) / 200;
            sx_rrect(cv, w->on ? &t->ok : &t->disabled, vx, vy, f, px(6), px(3));
            sx_rrect(cv, w->on ? &t->fg : &t->disabled, vx + f - px(5), vy - px(2), px(10), px(10), px(5));
            char v[16];
            snprintf(v, sizeof v, "%d %%", w->vol);
            sx_text(cv, E.a->font_small, &t->dim, vx + vw + px(6), vy - px(5), v);
        }
        /* its clips */
        int cy0 = y > top ? y : top;
        sx_canvas_clip(cv, wd->x + hw, cy0, wd->w - hw, y + h - cy0);
        for (int i = 0; i < w->n; i++) {
            const Clip *c = &w->clips[i];
            int x, cy, cw, ch;
            clip_rect(r, c, &x, &cy, &cw, &ch);
            if (x > wd->x + wd->w || x + cw < wd->x + hw)
                continue;
            const XftColor *base = w->kind == ROW_VIDEO ? &t->accent : &t->ok;
            XftColor fill, edge;
            sx_color_mix(E.a, &t->surface, base, w->on ? (c->sel ? 55 : 30) : 10, &fill);
            sx_color_mix(E.a, &t->surface, base, w->on ? 90 : 30, &edge);
            sx_rrect_border(cv, &fill, c->sel ? &t->fg : &edge, x, cy, cw, ch, px(4), c->sel ? px(2) : 1);
            if (w->kind == ROW_VIDEO)
                draw_thumbs(cv, w, c, x, cy, cw, ch);
            else
                draw_wave(cv, c, x, cy, cw, ch, w->on ? &edge : &t->disabled);
            draw_line(cv, w->kind, c, x, cy, ch);
        }
        for (int i = 0; i < w->n; i++) {
            draw_lane(cv, r, i);
            draw_strip(cv, r, i);
        }
        draw_blends(cv, r);
        for (int i = 0; i < w->n; i++)  /* a still picture's end: a grip, it can be dragged */
            if (media_is_picture(w->clips[i].file)) {
                int x, cy, cw, ch, hot = E.st_hot && E.st_r == r && E.st_i == i;
                clip_rect(r, &w->clips[i], &x, &cy, &cw, &ch);
                sx_fill(cv, &t->fg, x + cw - px(hot ? 5 : 3), cy + px(4), px(hot ? 5 : 3), ch - px(8));
            }
        if (E.drag == 7 && E.bl_r == r) {       /* how long, while its end is dragged */
            int at, x0, x1;
            blend_span(r, E.bl_i, E.bl_e, &at, &x0, &x1);
            draw_seconds(cv, tl_blend(w, E.bl_i, E.bl_e), x0, x1, y + px(5));
        }
        if (E.drag == 8 && E.st_r == r) {
            int x, cy, cw, ch;
            clip_rect(r, &w->clips[E.st_i], &x, &cy, &cw, &ch);
            draw_seconds(cv, tl_clip_len(&w->clips[E.st_i]), x, x + cw, y + px(5));
        }
        sx_canvas_unclip(cv);
        sx_canvas_unclip(cv);           /* the row's too */
    }
    if (!TL.n_rows) {
        const char *s = *E.dir ? _("Add a recording: it lands here, each of its tracks on a row.")
                               : _("Record something first, or open a project.");
        sx_text(cv, E.a->font, &t->dim, wd->x + hw + px(16), wd->y + px(RULER_H) + px(20), s);
    }
    /* the ruler: over the rows scrolled up under it */
    sx_fill(cv, &t->surface, wd->x, wd->y, wd->w, px(RULER_H));
    static const double STEPS[] = { 0.1, 0.2, 0.5, 1, 2, 5, 10, 15, 30, 60, 120, 300, 600, 1800, 3600 };
    double step = 3600;
    for (size_t i = 0; i < sizeof STEPS / sizeof STEPS[0]; i++)
        if (STEPS[i] * E.pps >= px(80)) {
            step = STEPS[i];
            break;
        }
    sx_canvas_clip(cv, wd->x + hw, wd->y, wd->w - hw, wd->h);
    for (double s = floor(E.scroll / step) * step; ; s += step) {
        int x = wd->x + t_to_x(s);
        if (x > wd->x + wd->w)
            break;
        sx_fill(cv, &t->dim, x, wd->y + px(RULER_H) - px(8), 1, px(8));
        char lab[32];
        int sec = (int) s;
        if (step < 1)
            snprintf(lab, sizeof lab, "%d:%02d.%d", sec / 60, sec % 60, (int) ((s - sec) * 10 + 0.5) % 10);
        else
            snprintf(lab, sizeof lab, "%d:%02d", sec / 60, sec % 60);
        sx_text(cv, E.a->font_small, &t->dim, x + px(3), wd->y + px(2), lab);
    }
    sx_canvas_unclip(cv);
    /* the scroll bar: rows that don't fit */
    int sx, sy, sw, sh;
    if (vbar(&sx, &sy, &sw, &sh)) {
        sx_fill(cv, &t->surface, wd->x + wd->w - px(SB_W), wd->y + px(RULER_H), px(SB_W), wd->h - px(RULER_H));
        sx_rrect(cv, &t->dim, wd->x + sx, wd->y + sy, sw, sh, px(3));
    }
    /* the razor's line: where a click cuts (every row with Shift) */
    if (E.razor && E.hov_r >= 0 && E.win->hover == wd && E.hov_x >= hw) {
        int rx = wd->x + t_to_x(razor_t(E.hov_x)), all = (modifiers() & ShiftMask) != 0;
        int y0 = wd->y + (all || row_y(E.hov_r) < px(RULER_H) ? px(RULER_H) : row_y(E.hov_r));
        int y1 = all ? wd->y + row_y(TL.n_rows) : y0 + row_h(E.hov_r);
        sx_fill(cv, &t->fg, rx, y0, px(2), y1 - y0);
        sx_triangle(cv, &t->fg, rx - px(5), y0, rx + px(6), y0, rx + 1, y0 + px(7));
    }
    /* the playhead */
    int x = wd->x + t_to_x(E.playhead);
    if (x >= wd->x + hw && x < wd->x + wd->w) {
        sx_fill(cv, &t->danger, x, wd->y, px(2), wd->h);
        sx_triangle(cv, &t->danger, x - px(6), wd->y, x + px(7), wd->y, x + 1, wd->y + px(9));
    }
}

/* ---- the timeline's mouse ---- */
static void set_playhead(double t, int still)
{
    double end = tl_end();
    if (t < 0)
        t = 0;
    if (t > end)
        t = end;
    E.playhead = t;
    show_time();
    sx_widget_redraw(&E.tl->base);
    if (still)
        ask_still();
}

static int hit_clip(int x, int y, int *rr, int *ii)     /* x, y in the widget */
{
    for (int k = 0; k < TL.n_rows; k++) {
        int r = shown(k), ry = row_y(r);
        if (y < ry || y >= ry + row_h(r))
            continue;
        if (x < head_w())
            return 0;
        double t = x_to_t(x);
        for (int i = 0; i < TL.rows[r].n; i++) {
            const Clip *c = &TL.rows[r].clips[i];
            if (t >= c->at && t < c->at + tl_clip_len(c)) {
                *rr = r, *ii = i;
                return 1;
            }
        }
        *rr = r, *ii = -1;
        return 0;
    }
    *rr = -1, *ii = -1;
    return 0;
}

static unsigned modifiers(void)         /* Shift, Ctrl … held right now */
{
    Window r, c;
    int rx, ry, wx, wy;
    unsigned m = 0;
    XQueryPointer(E.a->dpy, E.win->win, &r, &c, &rx, &ry, &wx, &wy, &m);
    return m;
}

static void restore(void)               /* every clip back where the drag began */
{
    for (int r = 0; r < TL.n_rows; r++)
        for (int k = 0; k < TL.rows[r].n; k++)
            TL.rows[r].clips[k].at = TL.rows[r].clips[k].drag0;
}

static void tl_menu(void);
static void blend_menu(void);
static void rows_menu(void);

/* a press on a clip's line (x, y in the widget): on a point it's held (a double click: away), else
 * a point is made there and held; 0: not on the line */
static int line_press(SxWidget *wd, int r, int i, int x, int y)
{
    Clip *c = &TL.rows[r].clips[i];
    int kind = TL.rows[r].kind, cx, cy, cw, ch, ax = wd->x + x, ay = wd->y + y;
    clip_rect(r, c, &cx, &cy, &cw, &ch);
    double lt = (ax - cx) / E.pps, len = tl_clip_len(c);
    if (lt < 0 || lt > len || abs(ay - level_y(kind, tl_clip_level(kind, c, lt), cy, ch)) > px(5))
        return 0;
    int k = -1;
    for (int j = 0; j < c->n_keys; j++)
        if (abs(cx + (int) lround(c->keys[j].t * E.pps) - ax) <= px(6))
            k = j;
    double now = now_s();
    if (k >= 0 && now - E.key_click < 0.4 && E.key_r == r && E.key_i == i && E.key_k == k) {
        tl_snap();                      /* a double click on a point: away */
        memmove(&c->keys[k], &c->keys[k + 1], sizeof c->keys[0] * (size_t) (c->n_keys - k - 1));
        c->n_keys--;
        E.key_click = 0;
        changed();
        return 1;
    }
    E.key_click = now;
    E.moved = 0;
    if (k < 0) {                        /* a new point, on the line as it is */
        if (c->n_keys >= MAX_KEYS)
            return 1;
        tl_snap();
        E.moved = 1;
        double v = kind == ROW_VIDEO && !c->n_keys ? 1 : tl_key_line(c, lt);
        for (k = 0; k < c->n_keys && c->keys[k].t < lt; k++)
            ;
        memmove(&c->keys[k + 1], &c->keys[k], sizeof c->keys[0] * (size_t) (c->n_keys - k));
        c->keys[k] = (Key) { lt, v };
        c->n_keys++;
        sx_widget_redraw(&E.tl->base);
    }
    E.key_r = r, E.key_i = i, E.key_k = k, E.drag = 6;
    return 1;
}
static void tl_drag(SxWidget *wd, int x, int y);

static void tl_press(SxWidget *wd, int x, int y, int button)
{
    if (button == 3) {                  /* a right click: new rows (the headers); the tools and what
                                         * to do with the chosen (the rest) */
        if (x < head_w() && y >= px(RULER_H)) {
            int i;
            hit_clip(head_w(), y, &E.menu_r, &i);
            rows_menu();
        } else if (!render_playing() && strip_at(x, y, &E.mv_r, &E.mv_i, &E.mv_k)) {
            E.mm_r = E.mv_r, E.mm_i = E.mv_i;
            if (E.mv_k >= 0)
                mkey_menu();
            else
                mask_menu();
        } else if (!render_playing() && lane_at(x, y, &E.mv_r, &E.mv_i, &E.mv_k) && E.mv_k >= 0) {
            key_menu();
        } else if (!render_playing() && blend_at(x, y, 0, &E.menu_br, &E.menu_bi, &E.menu_be, NULL)) {
            blend_menu();
        } else {
            tl_menu();
        }
        return;
    }
    if (button != 1 || render_playing())
        return;
    E.drag = 0, E.moved = 0;
    if (y < px(RULER_H)) {              /* the ruler: the playhead; a double click: all of it in view */
        if (x >= head_w()) {
            double now = now_s();
            if (now - E.ruler_click < 0.4) {
                E.ruler_click = 0;
                E.vscroll = 0;
                fit();
                sx_widget_redraw(&E.tl->base);
                return;
            }
            E.ruler_click = now;
            E.drag = 1;
            set_playhead(x_to_t(x), 0);
        }
        return;
    }
    int r, i, bx, by, bw, bh;
    if (x >= wd->w - px(SB_W) && vbar(&bx, &by, &bw, &bh)) {  /* the scroll bar: held, or jumps there */
        if (y < by || y >= by + bh)
            by = y - bh / 2;
        E.bar_grab = y - by;
        E.drag = 4;
        tl_drag(wd, x, y);
        return;
    }
    if (E.razor && x >= head_w()) {     /* the razor: in two right there */
        hit_clip(x, y, &r, &i);
        double t = razor_t(x);
        if (r >= 0 && ((modifiers() & ShiftMask) ? tl_split_all(t) : tl_split_row(r, t)))
            changed();
        return;
    }
    if (x < head_w()) {                 /* a header: on / off; dragged: the row up or down */
        hit_clip(head_w(), y, &r, &i);
        int vx, vy, vw;
        if (r >= 0)
            vol_bar(r, &vx, &vy, &vw);
        if (r >= 0 && x < px(8 + 16 + 8)) {
            tl_snap();
            TL.rows[r].on = !TL.rows[r].on;
            changed();
        } else if (r >= 0 && TL.rows[r].kind == ROW_AUDIO && x >= vx - px(6) && x <= vx + vw + px(6) &&
                   y >= vy - px(8) && y <= vy + px(12)) {      /* the volume bar: dragged; twice: 100 % */
            double now = now_s();
            int twice = now - E.vol_click < 0.4 && r == E.vol_r;
            E.vol_click = twice ? 0 : now;
            E.vol_r = r, E.drag = 5, E.moved = 0;
            int v = twice ? 100 : vol_at(r, x);
            if (v != TL.rows[r].vol) {
                if (!(twice && now - E.vol_snapped < 0.5))  /* a double click: one undo step */
                    tl_snap();
                E.vol_snapped = now;
                E.moved = 1;
                TL.rows[r].vol = v;
                sx_widget_redraw(&E.tl->base);
            }
        } else if (r >= 0) {
            E.drag = 3, E.press_r = r;
        }
        return;
    }
    int lr, li, lk;
    if (strip_at(x, y, &lr, &li, &lk)) {    /* a mask's row */
        strip_press(lr, li, lk, x);
        return;
    }
    if (lane_at(x, y, &lr, &li, &lk) && lk >= 0) {  /* a key */
        lane_press(lr, li, lk, x);
        return;
    }
    if (blend_at(x, y, 1, &E.bl_r, &E.bl_i, &E.bl_e, &E.bl_s)) {    /* a blend's end: dragged */
        E.bl_hot = 1, E.drag = 7;
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (picture_end_at(x, y, &E.st_r, &E.st_i)) {   /* a still picture's end: the same */
        tl_select_none();
        TL.rows[E.st_r].clips[E.st_i].sel = 1;
        E.st_hot = 1, E.drag = 8;
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (hit_clip(x, y, &r, &i) && line_press(wd, r, i, x, y))
        return;                         /* its line: a point added, held, or (twice) away */
    if (lane_at(x, y, &lr, &li, &lk)) { /* the lane: a key there */
        lane_press(lr, li, -1, x);
        return;
    }
    if (hit_clip(x, y, &r, &i)) {
        Clip *c = &TL.rows[r].clips[i];
        double now = now_s();
        int twice = now - E.clip_click < 0.4 && E.clip_r == r && E.clip_i == i;
        E.clip_click = twice ? 0 : now, E.clip_r = r, E.clip_i = i;
        if (twice && tl_is_text(c)) {   /* a title, twice: its window */
            if (E.playhead < c->at || E.playhead >= c->at + tl_clip_len(c))
                set_playhead(c->at, 1);
            text_open(r, i, 0);
            return;
        }
        if (modifiers() & ShiftMask) {
            c->sel = !c->sel;
        } else if (!c->sel) {
            tl_select_none();
            c->sel = 1;
        }
        if (c->sel) {                   /* the drag starts from where they are now */
            E.drag = 2;
            E.press_t = x_to_t(x);
            E.press_r = r, E.drag_dr = 0;
            E.grab_at = c->at, E.grab_len = tl_clip_len(c);
            for (int rr = 0; rr < TL.n_rows; rr++)
                for (int k = 0; k < TL.rows[rr].n; k++)
                    TL.rows[rr].clips[k].drag0 = TL.rows[rr].clips[k].at;
        }
    } else {                            /* empty: nothing chosen, the playhead there */
        tl_select_none();
        E.drag = 1;
        set_playhead(x_to_t(x), 0);
    }
    sx_widget_redraw(&E.tl->base);
}

static void tl_drag(SxWidget *wd, int x, int y)
{
    (void) wd;
    if (E.drag == 1) {
        set_playhead(x_to_t(x), 0);
        return;
    }
    if (E.drag == 6) {                  /* a point of a clip's line: along it and up or down */
        if (E.key_r < 0 || E.key_r >= TL.n_rows || E.key_i >= TL.rows[E.key_r].n)
            return;
        Clip *c = &TL.rows[E.key_r].clips[E.key_i];
        int kind = TL.rows[E.key_r].kind, k = E.key_k, cx, cy, cw, ch;
        if (k < 0 || k >= c->n_keys)
            return;
        clip_rect(E.key_r, c, &cx, &cy, &cw, &ch);
        double lo = k > 0 ? c->keys[k - 1].t + 0.01 : 0, hi = k + 1 < c->n_keys ? c->keys[k + 1].t - 0.01
                                                                                 : tl_clip_len(c);
        double nt = (wd->x + x - cx) / E.pps, v = y_level(kind, wd->y + y, cy, ch);
        nt = nt < lo ? lo : nt > hi ? hi : nt;
        if (kind == ROW_VIDEO) {        /* all or nothing snap */
            v = v > 0.96 ? 1 : v < 0.04 ? 0 : v;
        } else {
            v = fabs(v) < 0.75 ? 0 : v; /* 0 dB snaps; the point keeps the line on top of the gain */
            v = v <= GAIN_MIN + 0.5 ? GAIN_MIN - c->gain : v - c->gain;
        }
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        c->keys[k] = (Key) { nt, v };
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (E.drag == 7) {                  /* a blend's end: longer or shorter, caught at 0.25, 0.5, 1, 2 s */
        Row *w = &TL.rows[E.bl_r];
        const Clip *c = &w->clips[E.bl_i];
        double end = c->at + tl_clip_len(c), t = x_to_t(x), per = E.bl_e == EDGE_CUT ? 2 : 1;
        double l = E.bl_e == EDGE_IN ? t - c->at : E.bl_e == EDGE_OUT ? end - t : 2 * (E.bl_s ? t - end : end - t);
        static const double CATCH[] = { 0.25, 0.5, 1, 2 };
        for (int k = 0; k < 4; k++)
            if (fabs(l - CATCH[k]) * E.pps / per < px(5))
                l = CATCH[k];
        l = l < BLEND_MIN ? BLEND_MIN : l;
        if (fabs(l - tl_blend(w, E.bl_i, E.bl_e)) < 1e-4)
            return;
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        tl_blend_set(w, E.bl_i, E.bl_e, l);
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (E.drag == 10) {                 /* a mask's key: the same */
        Clip *c = &TL.rows[E.mv_r].clips[E.mv_i];
        int k = E.mv_k;
        if (k < 0 || k >= c->n_mask)
            return;
        double lo = k > 0 ? c->mask_keys[k - 1].t + PICTURE_T : 0;
        double hi = k + 1 < c->n_mask ? c->mask_keys[k + 1].t - PICTURE_T : tl_clip_len(c) - PICTURE_T;
        double nt = tl_snap_time(x_to_t(x), -1e9, px(8) / E.pps, 0) - c->at;
        nt = nt > hi ? hi : nt < lo ? lo : nt;
        if (!E.moved && fabs(nt - c->mask_keys[k].t) * E.pps < 3)
            return;
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        c->mask_keys[k].t = nt;
        set_playhead(c->at + nt, 0);
        return;
    }
    if (E.drag == 9) {                  /* a key along its clip: sooner or later, never past the next */
        Clip *c = &TL.rows[E.mv_r].clips[E.mv_i];
        int k = E.mv_k;
        if (k < 0 || k >= c->n_moves)
            return;
        double lo = k > 0 ? c->moves[k - 1].t + PICTURE_T : 0;
        double hi = k + 1 < c->n_moves ? c->moves[k + 1].t - PICTURE_T : tl_clip_len(c) - PICTURE_T;
        double nt = tl_snap_time(x_to_t(x), -1e9, px(8) / E.pps, 0) - c->at;
        nt = nt > hi ? hi : nt < lo ? lo : nt;
        if (!E.moved && fabs(nt - c->moves[k].t) * E.pps < 3)
            return;
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        c->moves[k].t = nt;
        set_playhead(c->at + nt, 0);
        return;
    }
    if (E.drag == 8) {                  /* a still picture's end: shown as long as that */
        Row *w = &TL.rows[E.st_r];
        Clip *c = &w->clips[E.st_i];
        double l = tl_snap_time(x_to_t(x), E.playhead, px(8) / E.pps, 1) - c->at, was = tl_clip_len(c);
        if (!E.moved && fabs(l - was) * E.pps < 2)
            return;
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        tl_stretch(w, E.st_i, l);
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (E.drag == 5) {                  /* a sound row's volume bar */
        if (E.vol_r < 0 || E.vol_r >= TL.n_rows)
            return;
        int v = vol_at(E.vol_r, x);
        if (v == TL.rows[E.vol_r].vol)
            return;
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        TL.rows[E.vol_r].vol = v;
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (E.drag == 4) {                  /* the scroll bar */
        int bx, by, bw, bh, m = vmax(), vis = E.tl->base.h - px(RULER_H);
        if (!vbar(&bx, &by, &bw, &bh) || vis <= bh)
            return;
        E.vscroll = (int) ((double) (y - E.bar_grab - px(RULER_H)) / (vis - bh) * m);
        vclamp();
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (E.drag == 3) {                  /* a row by its header: among the rows of its kind */
        int hr, hi;
        hit_clip(head_w(), y, &hr, &hi);
        if (y < px(RULER_H) || hr < 0 || hr == E.press_r || TL.rows[hr].kind != TL.rows[E.press_r].kind)
            return;
        if (!E.moved) {
            tl_snap();
            E.moved = 1;
        }
        tl_move_row(E.press_r, hr);
        E.press_r = hr;
        E.pv_r = E.pv_i = -1;
        sx_widget_redraw(&E.tl->base);
        return;
    }
    if (E.drag != 2)
        return;
    /* back where they were, then moved by the snapped distance (its start or its end snaps) */
    restore();
    int want = E.drag_dr, hr, hi;       /* up or down: the row under the mouse */
    hit_clip(head_w(), y, &hr, &hi);
    if (hr >= 0 && y >= px(RULER_H))
        want = hr - E.press_r;
    double dt = x_to_t(x) - E.press_t, tol = px(8) / E.pps;
    double s = tl_snap_time(E.grab_at + dt, E.playhead, tol, 1),
           e = tl_snap_time(E.grab_at + E.grab_len + dt, E.playhead, tol, 1);
    if (s != E.grab_at + dt)
        dt = s - E.grab_at;
    else if (e != E.grab_at + E.grab_len + dt)
        dt = e - E.grab_at - E.grab_len;
    if (fabs(dt) * E.pps < 2 && want == E.drag_dr && !E.moved)
        return;                         /* a click, not a drag */
    if (!E.moved) {                     /* the undo point: where they were */
        tl_snap();
        E.moved = 1;
    }
    if (want != E.drag_dr && tl_move_selected_rows(want - E.drag_dr))
        E.drag_dr = want;               /* another row of its kind, with room there */
    if (!tl_move_selected(dt)) {        /* onto another clip: as close as it goes */
        double lo = 0, hi = dt;
        for (int it = 0; it < 20; it++) {
            double mid = (lo + hi) / 2;
            restore();
            if (tl_move_selected(mid))
                lo = mid;
            else
                hi = mid;
        }
        restore();
        tl_move_selected(lo);
    }
    sx_widget_redraw(&E.tl->base);
}

static void tl_release(SxWidget *wd, int x, int y, int inside)
{
    (void) wd, (void) x, (void) y, (void) inside;
    if (E.drag == 1)
        ask_still();
    if (E.drag == 9 || E.drag == 10) {
        if (E.moved)
            changed();
        else
            ask_still();
    }
    if (E.drag == 8 && E.moved)
        tl_stretched(&TL.rows[E.st_r].clips[E.st_i]);
    if ((E.drag == 2 || E.drag == 3 || E.drag == 6 || E.drag == 7 || E.drag == 8) && E.moved)
        changed();
    if (E.drag == 5 && E.moved)         /* the volume: saved (the picture doesn't change) */
        save();
    if (E.drag == 7 || E.drag == 8)
        sx_widget_redraw(&E.tl->base);
    E.drag = 0;
}

static void tl_motion(SxWidget *wd, int x, int y)
{
    (void) wd;
    int r = -1, i;
    if (y >= px(RULER_H))
        hit_clip(head_w(), y, &r, &i);
    if (x == E.hov_x && r == E.hov_r)
        return;
    int br = -1, bi = -1, be = 0, bs = 0;       /* on a blend's end: it can be dragged */
    int hot = !E.razor && !render_playing() && blend_at(x, y, 1, &br, &bi, &be, &bs);
    if (hot != E.bl_hot || (hot && (br != E.bl_r || bi != E.bl_i || be != E.bl_e || bs != E.bl_s))) {
        E.bl_hot = hot, E.bl_r = br, E.bl_i = bi, E.bl_e = be, E.bl_s = bs;
        sx_widget_redraw(&E.tl->base);
    }
    int sr = -1, si = -1, end = !hot && !E.razor && !render_playing() && picture_end_at(x, y, &sr, &si);
    if (end != E.st_hot || (end && (sr != E.st_r || si != E.st_i))) {
        E.st_hot = end, E.st_r = sr, E.st_i = si;
        sx_widget_redraw(&E.tl->base);
    }
    E.hov_x = x, E.hov_r = r;
    if (E.razor)
        sx_widget_redraw(&E.tl->base);
}

static void zoom_at(double f, int x);

static int tl_scroll(SxWidget *wd, int x, int y, int dir)
{
    (void) wd;
    int r, i;
    if (modifiers() & ControlMask) {    /* zoom, around the mouse */
        zoom_at(dir < 0 ? 1.25 : 1 / 1.25, x < head_w() ? head_w() : x);
        return 1;
    }
    if (modifiers() & ShiftMask) {      /* the rows up and down */
        E.vscroll += dir * px(40);
        vclamp();
        sx_widget_redraw(&E.tl->base);
        return 1;
    }
    if (x < head_w() && y >= px(RULER_H)) {     /* a sound row's volume */
        hit_clip(head_w(), y, &r, &i);
        if (r >= 0 && TL.rows[r].kind == ROW_AUDIO) {
            double now = now_s();
            if (now - E.vol_wheel > 1.0)    /* a run of the wheel: one undo step */
                tl_snap();
            E.vol_wheel = now;
            int v = TL.rows[r].vol - dir * 5;
            TL.rows[r].vol = v < 0 ? 0 : v > 200 ? 200 : v;
            save();
            sx_widget_redraw(&E.tl->base);
            return 1;
        }
        return 0;
    }
    double vis = (E.tl->base.w - head_w()) / E.pps;
    E.scroll += dir * vis * 0.1;
    if (E.scroll < 0)
        E.scroll = 0;
    sx_widget_redraw(&E.tl->base);
    return 1;
}

static const SxClass TIMELINE = { .name = "media-timeline", .paint = tl_paint, .press = tl_press,
                                  .drag = tl_drag, .release = tl_release, .motion = tl_motion,
                                  .scroll = tl_scroll, .wheel = 1 };

/* ---- the preview ---- */
#define HANDLE 10                       /* a picture's corner handle */

static int clip_corners(int r, int i, double *X, double *Y);
static void pv_mask_paint(SxWidget *wd, SxCanvas *cv);

/* a clip as it lies at the playhead (its keys) */
static Clip now_clip(int r, int i)
{
    const Clip *c = &TL.rows[r].clips[i];
    return tl_clip_at(c, E.playhead - c->at);
}

static void place_picture(Clip *c, int w, int h);

static void pv_paint(SxWidget *wd, SxCanvas *cv)
{
    SxTheme *t = &E.a->theme;
    int turn = E.pv_drag == 3 || (E.win->hover == wd && E.pv_rim && !E.pv_drag);
    mouse_shape(1, turn);                   /* it shows that it turns here */
    sx_fill(cv, &t->surface, wd->x, wd->y, wd->w, wd->h);   /* not black: the canvas' edges seen */
    if (E.have && E.pic && E.pw > 0) {
        double s = (double) wd->w / E.pw < (double) wd->h / E.ph ? (double) wd->w / E.pw : (double) wd->h / E.ph;
        int w = (int) (E.pw * s), h = (int) (E.ph * s);
        XTransform tr = { { { XDoubleToFixed(1 / s), 0, 0 }, { 0, XDoubleToFixed(1 / s), 0 }, { 0, 0, XDoubleToFixed(1) } } };
        XRenderSetPictureTransform(E.a->dpy, E.pic, &tr);
        XRenderSetPictureFilter(E.a->dpy, E.pic, FilterBilinear, NULL, 0);
        XRenderComposite(E.a->dpy, PictOpSrc, E.pic, None, cv->pic, 0, 0, 0, 0, wd->x + (wd->w - w) / 2,
                         wd->y + (wd->h - h) / 2, (unsigned) w, (unsigned) h);
        /* the picture under the mouse or held: its frame, where it goes (the still follows) */
        double bx, by, bw, bh;
        if (mask_here())
            pv_mask_paint(wd, cv);
        else if (E.pv_r >= 0 && E.pv_r < TL.n_rows && E.pv_i >= 0 && E.pv_i < TL.rows[E.pv_r].n &&
            (E.win->hover == wd || E.pv_drag) && clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh)) {
            int x0 = (int) bx, y0 = (int) by, x1 = (int) (bx + bw), y1 = (int) (by + bh), lw = px(2);
            const Clip here = now_clip(E.pv_r, E.pv_i), *c = &here;
            int hs = px(HANDLE);        /* the corners: drag one to resize */
            sx_canvas_clip(cv, wd->x, wd->y, wd->w, wd->h);
            if (c->placed && c->angle != 0) {   /* turned: its frame with it */
                static const int ROUND[] = { 0, 1, 3, 2, 0 };
                double X[4], Y[4];
                clip_corners(E.pv_r, E.pv_i, X, Y);
                for (int k = 0; k < 4; k++)
                    sx_line(cv, &t->accent, X[ROUND[k]], Y[ROUND[k]], X[ROUND[k + 1]], Y[ROUND[k + 1]], lw);
                for (int k = 0; k < 4; k++)
                    sx_fill(cv, &t->accent, (int) X[k] - hs / 2, (int) Y[k] - hs / 2, hs, hs);
            } else {
                sx_fill(cv, &t->accent, x0, y0, x1 - x0, lw);
                sx_fill(cv, &t->accent, x0, y1 - lw, x1 - x0, lw);
                sx_fill(cv, &t->accent, x0, y0, lw, y1 - y0);
                sx_fill(cv, &t->accent, x1 - lw, y0, lw, y1 - y0);
                sx_fill(cv, &t->accent, x0, y0, hs, hs);
                sx_fill(cv, &t->accent, x1 - hs, y0, hs, hs);
                sx_fill(cv, &t->accent, x0, y1 - hs, hs, hs);
                sx_fill(cv, &t->accent, x1 - hs, y1 - hs, hs, hs);
            }
            if (E.pv_drag == 3 && E.pv_moved) {     /* how far it's turned, in its middle */
                char deg[32];
                snprintf(deg, sizeof deg, "%.1f°", c->angle);
                int tw = sx_text_width(E.a, E.a->font, deg), th = sx_font_height(E.a->font);
                int tx = (int) (bx + bw / 2) - tw / 2, ty = (int) (by + bh / 2) - th / 2;
                sx_rrect(cv, &t->sidebar, tx - px(8), ty - px(4), tw + px(16), th + px(8), px(t->radius));
                sx_text(cv, E.a->font, &t->fg, tx, ty, deg);
            }
            sx_canvas_unclip(cv);
        }
    } else {
        const char *s = !TL.n_rows ? "" : _("Nothing to see here");
        int tw = sx_text_width(E.a, E.a->font, s);
        sx_text(cv, E.a->font, &t->dim, wd->x + (wd->w - tw) / 2, wd->y + wd->h / 2 - px(8), s);
    }
}

/* where the picture lies in the preview (absolute); 0 none */
static int frame_rect(int *x, int *y, int *w, int *h)
{
    SxWidget *wd = &E.pv->base;
    if (!E.have || E.pw <= 0 || E.ph <= 0)
        return 0;
    double s = (double) wd->w / E.pw < (double) wd->h / E.ph ? (double) wd->w / E.pw : (double) wd->h / E.ph;
    *w = (int) (E.pw * s), *h = (int) (E.ph * s);
    *x = wd->x + (wd->w - *w) / 2, *y = wd->y + (wd->h - *h) / 2;
    return 1;
}

static void src_size(const Clip *c, int *sw, int *sh)
{
    if (tl_is_text(c)) {
        text_size(c, sw, sh);
        return;
    }
    char path[4400];
    snprintf(path, sizeof path, "%s/%s", E.dir, c->file);
    if (!media_size(path, c->stream, sw, sh))
        *sw = *sh = 0;
}

/* row r's clip i in the preview (absolute) */
static int clip_box(int r, int i, double *x, double *y, double *w, double *h)
{
    int fx, fy, fw, fh, sw, sh;
    if (!frame_rect(&fx, &fy, &fw, &fh))
        return 0;
    Clip c = now_clip(r, i);
    src_size(&c, &sw, &sh);
    tl_place(r, &c, sw, sh, fw, fh, x, y, w, h);
    *x += fx, *y += fy;
    return 1;
}

/* how a clip is turned: its angle's cosine and sine */
static void clip_turn(const Clip *c, double *co, double *si)
{
    double a = c->placed ? c->angle * M_PI / 180 : 0;
    *co = cos(a), *si = sin(a);
}

/* its corners in the preview (absolute), turned as it is: top left, top right, bottom left, bottom right */
static int clip_corners(int r, int i, double *X, double *Y)
{
    double bx, by, bw, bh, co, si;
    if (!clip_box(r, i, &bx, &by, &bw, &bh))
        return 0;
    Clip c = now_clip(r, i);
    clip_turn(&c, &co, &si);
    for (int k = 0; k < 4; k++) {
        double u = k & 1 ? bw / 2 : -bw / 2, v = k & 2 ? bh / 2 : -bh / 2;
        X[k] = bx + bw / 2 + u * co - v * si, Y[k] = by + bh / 2 + u * si + v * co;
    }
    return 1;
}

/* is x, y (absolute) on it, turned as it is? */
static int clip_on(int r, int i, double x, double y)
{
    double bx, by, bw, bh, co, si;
    if (!clip_box(r, i, &bx, &by, &bw, &bh))
        return 0;
    Clip c = now_clip(r, i);
    clip_turn(&c, &co, &si);
    double dx = x - bx - bw / 2, dy = y - by - bh / 2;
    double u = (dx * co + dy * si) / bw + 0.5, v = (-dx * si + dy * co) / bh + 0.5;
    if (u < 0 || u > 1 || v < 0 || v > 1)
        return 0;
    const Clip *own = &TL.rows[r].clips[i];
    if (!own->mask)
        return 1;
    MaskAt m = tl_mask_at(own, E.playhead - own->at);   /* masked: only what shows */
    u = (u - m.x) / (m.w / 2), v = (v - m.y) / (m.h / 2);
    return own->mask == MASK_ELLIPSE ? u * u + v * v <= 1 : fabs(u) <= 1 && fabs(v) <= 1;
}

/* ---- the mask in the preview ---- */
/* a place in clip i's picture (0 … 1 across and down) on the screen, and back */
static int pic_point(int r, int i, double u, double v, double *X, double *Y)
{
    double bx, by, bw, bh, co, si;
    if (!clip_box(r, i, &bx, &by, &bw, &bh))
        return 0;
    Clip c = now_clip(r, i);
    clip_turn(&c, &co, &si);
    u = (u - 0.5) * bw, v = (v - 0.5) * bh;
    *X = bx + bw / 2 + u * co - v * si, *Y = by + bh / 2 + u * si + v * co;
    return 1;
}

static int pic_part(int r, int i, double x, double y, double *u, double *v, double *w, double *h)
{
    double bx, by, co, si;
    if (!clip_box(r, i, &bx, &by, w, h))
        return 0;
    Clip c = now_clip(r, i);
    clip_turn(&c, &co, &si);
    double dx = x - bx - *w / 2, dy = y - by - *h / 2;
    *u = (dx * co + dy * si) / *w + 0.5, *v = (-dx * si + dy * co) / *h + 0.5;
    return 1;
}

static void pv_mask_paint(SxWidget *wd, SxCanvas *cv)
{
    const Clip *c = mask_here();
    MaskAt m = tl_mask_at(c, E.playhead - c->at);
    double X[4], Y[4], x0, y0, x1, y1;
    static const int ROUND[] = { 0, 1, 3, 2, 0 };
    int hs = px(9), el = c->mask == MASK_ELLIPSE;
    sx_canvas_clip(cv, wd->x, wd->y, wd->w, wd->h);
    for (int k = 0; k < 4; k++)
        pic_point(E.mk_r, E.mk_i, m.x + (k & 1 ? 0.5 : -0.5) * m.w, m.y + (k & 2 ? 0.5 : -0.5) * m.h, &X[k], &Y[k]);
    for (int k = 0; k < 4; k++)
        sx_line(cv, mask_color(), X[ROUND[k]], Y[ROUND[k]], X[ROUND[k + 1]], Y[ROUND[k + 1]], el ? 1 : px(2));
    for (int k = 0; k < 72 && el; k++) {
        double a = k * M_PI / 36, b = (k + 1) * M_PI / 36;
        pic_point(E.mk_r, E.mk_i, m.x + cos(a) * m.w / 2, m.y + sin(a) * m.h / 2, &x0, &y0);
        pic_point(E.mk_r, E.mk_i, m.x + cos(b) * m.w / 2, m.y + sin(b) * m.h / 2, &x1, &y1);
        sx_line(cv, mask_color(), x0, y0, x1, y1, px(2));
    }
    for (int k = 0; k < 4; k++) {       /* its corners, and the middle of each side */
        double mx = (X[ROUND[k]] + X[ROUND[k + 1]]) / 2, my = (Y[ROUND[k]] + Y[ROUND[k + 1]]) / 2;
        sx_fill(cv, mask_color(), (int) X[k] - hs / 2, (int) Y[k] - hs / 2, hs, hs);
        sx_fill(cv, mask_color(), (int) mx - hs / 2, (int) my - hs / 2, hs, hs);
    }
    sx_canvas_unclip(cv);
}

static void pv_mask_press(int ax, int ay)
{
    const Clip *c = mask_here();
    double u, v, w, h;
    if (!pic_part(E.mk_r, E.mk_i, ax, ay, &u, &v, &w, &h))
        return;
    MaskAt m = tl_mask_at(c, E.playhead - c->at);
    double tu = px(9) / w, tv = px(9) / h, l = m.x - m.w / 2, r = m.x + m.w / 2, t = m.y - m.h / 2, b = m.y + m.h / 2;
    int held = 0;
    if (v > t - tv && v < b + tv)
        held |= fabs(u - r) < tu ? SIDE_R : fabs(u - l) < tu ? SIDE_L : 0;
    if (u > l - tu && u < r + tu)
        held |= fabs(v - b) < tv ? SIDE_B : fabs(v - t) < tv ? SIDE_T : 0;
    if (!held && u > l && u < r && v > t && v < b)
        held = 1;
    if (!held) {                        /* beside it: done */
        mask_end();
        return;
    }
    E.mk_held = held, E.mk_moved = 0, E.mk_u0 = u, E.mk_v0 = v, E.mk_0 = m;
    E.mk_shift = (modifiers() & ShiftMask) != 0;
}

static double caught(double v, double at, double near)
{
    return fabs(v - at) < near ? at : v;
}

static void pv_mask_drag(int ax, int ay)
{
    Clip *c = mask_here();
    double u, v, w, h;
    if (!c || !E.mk_held || !pic_part(E.mk_r, E.mk_i, ax, ay, &u, &v, &w, &h))
        return;
    double du = u - E.mk_u0, dv = v - E.mk_v0, nu = px(6) / w, nv = px(6) / h;
    if (!E.mk_moved) {
        if (fabs(du) * w + fabs(dv) * h < px(3))
            return;
        tl_snap();
        E.mk_moved = 1;
    }
    MaskAt m = E.mk_0;
    if (E.mk_held == 1) {               /* all of it: its middle or its sides catch at the picture's */
        double x = m.x + du, y = m.y + dv;
        m.x = fabs(x - 0.5) < nu ? 0.5 : fabs(x - m.w / 2) < nu ? m.w / 2 : fabs(x + m.w / 2 - 1) < nu ? 1 - m.w / 2 : x;
        m.y = fabs(y - 0.5) < nv ? 0.5 : fabs(y - m.h / 2) < nv ? m.h / 2 : fabs(y + m.h / 2 - 1) < nv ? 1 - m.h / 2 : y;
        m.x = m.x < -0.5 ? -0.5 : m.x > 1.5 ? 1.5 : m.x, m.y = m.y < -0.5 ? -0.5 : m.y > 1.5 ? 1.5 : m.y;
    } else {                            /* its sides: caught at the picture's edges and middle */
        double l = m.x - m.w / 2, r = m.x + m.w / 2, t = m.y - m.h / 2, b = m.y + m.h / 2, su = px(8) / w, sv = px(8) / h;
        if (E.mk_held & SIDE_L)
            l = caught(caught(caught(l + du, 0, nu), 0.5, nu), 1, nu), l = l > r - su ? r - su : l;
        if (E.mk_held & SIDE_R)
            r = caught(caught(caught(r + du, 0, nu), 0.5, nu), 1, nu), r = r < l + su ? l + su : r;
        if (E.mk_held & SIDE_T)
            t = caught(caught(caught(t + dv, 0, nv), 0.5, nv), 1, nv), t = t > b - sv ? b - sv : t;
        if (E.mk_held & SIDE_B)
            b = caught(caught(caught(b + dv, 0, nv), 0.5, nv), 1, nv), b = b < t + sv ? t + sv : b;
        if (c->mask == MASK_ELLIPSE && fabs((r - l) * w - (b - t) * h) < px(7)) {       /* a circle */
            if (E.mk_held & SIDE_L)
                l = r - (b - t) * h / w;
            else if (E.mk_held & SIDE_R)
                r = l + (b - t) * h / w;
            else if (E.mk_held & SIDE_T)
                t = b - (r - l) * w / h;
            else
                b = t + (r - l) * w / h;
        }
        m.x = (l + r) / 2, m.w = r - l, m.y = (t + b) / 2, m.h = b - t;
    }
    mask_store(m);
    sx_widget_redraw(&E.pv->base);
}

/* the picture under x, y (absolute) at the playhead: the uppermost; 0 none */
static int pv_hit(int x, int y, int *rr, int *ii)
{
    for (int r = TL.n_rows - 1; r >= 0; r--) {
        const Row *w = &TL.rows[r];
        if (w->kind != ROW_VIDEO || !w->on)
            continue;
        for (int i = 0; i < w->n; i++) {
            const Clip *c = &w->clips[i];
            if (E.playhead < c->at || E.playhead >= c->at + tl_clip_len(c))
                continue;
            if (clip_on(r, i, x, y)) {
                *rr = r, *ii = i;
                return 1;
            }
        }
    }
    return 0;
}

/* the clips a move or the wheel works on: that one, or (Shift) its whole row */
static int pv_takes(int i)              /* (of the others in the row only those without keys of their own) */
{
    return i == E.pv_i || (E.pv_shift && !TL.rows[E.pv_r].clips[i].n_moves);
}

/* it has keys: what was just changed (its own place, size, angle) is the key at the playhead */
static void pv_store(void)
{
    Clip *c = &TL.rows[E.pv_r].clips[E.pv_i];
    if (c->n_moves && tl_move_put(c, (Move) { E.playhead - c->at, c->px, c->py, c->scale, c->angle }) < 0)
        edit_say(_("No room for more keys on this clip."));
}

static void pv_fix(void)                /* those placed where they're shown now */
{
    Clip *held = &TL.rows[E.pv_r].clips[E.pv_i];
    if (held->n_moves) {
        Move m = tl_move_at(held, E.playhead - held->at);
        held->placed = 1, held->px = m.px, held->py = m.py, held->scale = m.scale, held->angle = m.angle;
    }
    int fx, fy, fw, fh;
    if (!frame_rect(&fx, &fy, &fw, &fh))
        return;
    Row *w = &TL.rows[E.pv_r];
    for (int i = 0; i < w->n; i++)
        if (pv_takes(i)) {
            int sw, sh;
            src_size(&w->clips[i], &sw, &sh);
            tl_fix_place(E.pv_r, &w->clips[i], sw, sh, fw, fh);
        }
}

/* a corner of the picture with the frame (absolute x, y): 0 … 3 (top left, top right, bottom left,
 * bottom right); -1 none */
static int pv_near(int x, int y, int far)
{
    double X[4], Y[4];
    if (E.pv_r < 0 || E.pv_r >= TL.n_rows || E.pv_i < 0 || E.pv_i >= TL.rows[E.pv_r].n ||
        !clip_corners(E.pv_r, E.pv_i, X, Y))
        return -1;
    for (int k = 0; k < 4; k++)
        if (fabs(x - X[k]) <= far && fabs(y - Y[k]) <= far)
            return k;
    return -1;
}

static int pv_corner(int x, int y)
{
    return pv_near(x, y, px(HANDLE) + px(4));   /* a little more than it looks */
}

/* just outside a corner of it (past where it resizes): there the mouse turns it */
static int pv_turns(int x, int y)
{
    return pv_corner(x, y) < 0 && pv_near(x, y, px(HANDLE) + px(26)) >= 0 && !clip_on(E.pv_r, E.pv_i, x, y);
}

static void menu_act(SxMenu *m, int item, void *d);
static void menu_done(SxMenu *m, void *d);

/* a right click on a picture: quarter turns */
static void pv_menu(void)
{
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add(m, _("Turn left"), menu_act, "turn-left");
    sx_menu_add(m, _("Turn right"), menu_act, "turn-right");
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void pv_quarter(double deg)
{
    int fx, fy, fw, fh, sw, sh;
    if (E.menu_pr < 0 || E.menu_pr >= TL.n_rows || E.menu_pi < 0 || E.menu_pi >= TL.rows[E.menu_pr].n ||
        !frame_rect(&fx, &fy, &fw, &fh))
        return;
    Clip *c = &TL.rows[E.menu_pr].clips[E.menu_pi];
    tl_snap();
    E.pv_r = E.menu_pr, E.pv_i = E.menu_pi, E.pv_shift = 0;
    pv_fix();
    src_size(c, &sw, &sh);
    tl_turn(c, sw, sh, fw, fh, deg);
    pv_store();
    changed();
}

static void pv_press(SxWidget *wd, int x, int y, int button)
{
    if (render_playing())
        return;
    if (mask_here()) {                  /* a mask is worked on: the mouse is its */
        if (button == 3 && !E.mk_held) {
            E.mm_r = E.mk_r, E.mm_i = E.mk_i;
            mask_menu();
        } else if (button == 1) {
            pv_mask_press(wd->x + x, wd->y + y);
        }
        return;
    }
    if (button == 3 && !E.pv_drag && pv_hit(wd->x + x, wd->y + y, &E.menu_pr, &E.menu_pi))
        pv_menu();
    if (button != 1)
        return;
    int r, i;
    E.pv_drag = 0;
    int k = pv_corner(wd->x + x, wd->y + y);
    if (k >= 0) {                       /* a corner: resize, the opposite corner stays */
        double bx, by, bw, bh, X[4], Y[4];
        clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh);
        clip_corners(E.pv_r, E.pv_i, X, Y);
        E.pv_ax = X[3 - k], E.pv_ay = Y[3 - k];
        E.pv_bw0 = bw, E.pv_bh0 = bh;
        E.pv_shift = (modifiers() & ShiftMask) != 0;
        E.pv_drag = 2, E.pv_moved = 0, E.pv_x0 = x, E.pv_y0 = y;
        return;
    }
    if (pv_turns(wd->x + x, wd->y + y)) {   /* just outside a corner: turn it about its middle */
        double bx, by, bw, bh;
        clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh);
        E.pv_ax = bx + bw / 2, E.pv_ay = by + bh / 2;
        E.pv_a0 = atan2(wd->y + y - E.pv_ay, wd->x + x - E.pv_ax) * 180 / M_PI;
        E.pv_shift = (modifiers() & ShiftMask) != 0;
        E.pv_drag = 3, E.pv_moved = 0, E.pv_x0 = x, E.pv_y0 = y;
        return;
    }
    if (!pv_hit(wd->x + x, wd->y + y, &r, &i))
        return;
    double now = now_s();
    int twice = now - E.pv_click < 0.4 && r == E.pv_r && i == E.pv_i;
    E.pv_click = twice ? 0 : now;
    E.pv_r = r, E.pv_i = i, E.pv_shift = (modifiers() & ShiftMask) != 0;
    if (twice) {                        /* back where it was at first */
        tl_snap();
        for (int k = 0; k < TL.rows[r].n; k++)
            if (pv_takes(k))
            {
                Clip *o = &TL.rows[r].clips[k];
                int sw, sh;
                src_size(o, &sw, &sh);
                o->placed = 0, o->angle = 0;
                if (media_is_picture(o->file))
                    place_picture(o, sw, sh);
                int fx, fy, fw, fh;
                if (o->n_moves && frame_rect(&fx, &fy, &fw, &fh)) {     /* at this key only */
                    tl_fix_place(r, o, sw, sh, fw, fh);
                    pv_store();
                }
            }
        changed();
        return;
    }
    E.pv_drag = 1, E.pv_moved = 0, E.pv_x0 = x, E.pv_y0 = y;
}

static void pv_drag(SxWidget *wd, int x, int y)
{
    int fx, fy, fw, fh;
    if (E.mk_held) {
        pv_mask_drag(wd->x + x, wd->y + y);
        return;
    }
    if (!E.pv_drag || E.pv_r < 0 || !frame_rect(&fx, &fy, &fw, &fh))
        return;
    if (!E.pv_moved) {
        if (abs(x - E.pv_x0) + abs(y - E.pv_y0) < px(3))
            return;                     /* a click, not a drag */
        tl_snap();
        pv_fix();
        Row *w = &TL.rows[E.pv_r];
        for (int i = 0; i < w->n; i++)
            E.pv_px0[i] = w->clips[i].px, E.pv_py0[i] = w->clips[i].py, E.pv_s0[i] = w->clips[i].scale,
            E.pv_t0[i] = w->clips[i].angle;
        E.pv_moved = 1;
    }
    Row *w = &TL.rows[E.pv_r];
    if (E.pv_drag == 3) {               /* turn: as far as the mouse went round, caught at 0, 45, 90 … */
        double to = E.pv_t0[E.pv_i] + atan2(wd->y + y - E.pv_ay, wd->x + x - E.pv_ax) * 180 / M_PI - E.pv_a0;
        double at = lround(to / 45) * 45.0;
        if (fabs(to - at) < 3)
            to = at;
        for (int i = 0; i < w->n; i++)
            if (pv_takes(i))
                w->clips[i].angle = tl_angle(E.pv_t0[i] + to - E.pv_t0[E.pv_i]);
        pv_store();
        sx_widget_redraw(&E.pv->base);
        return;
    }
    if (E.pv_drag == 2) {               /* resize: everything grows from the corner that stays */
        double co, si, dx = wd->x + x - E.pv_ax, dy = wd->y + y - E.pv_ay;
        Clip at = now_clip(E.pv_r, E.pv_i);
        clip_turn(&at, &co, &si);       /* the mouse along its own sides, turned or not */
        double f = fabs(dx * co + dy * si) / E.pv_bw0, g = fabs(-dx * si + dy * co) / E.pv_bh0;
        if (g > f)
            f = g;
        double s0 = E.pv_s0[E.pv_i];
        if (s0 * f < 0.05)
            f = 0.05 / s0;
        if (s0 * f > 20)
            f = 20 / s0;
        double axf = (E.pv_ax - fx) / fw, ayf = (E.pv_ay - fy) / fh;   /* that corner in the canvas */
        for (int i = 0; i < w->n; i++)
            if (pv_takes(i)) {
                Clip *o = &w->clips[i];
                o->scale = E.pv_s0[i] * f;
                o->px = axf + (E.pv_px0[i] - axf) * f;
                o->py = ayf + (E.pv_py0[i] - ayf) * f;
            }
        pv_store();
        sx_widget_redraw(&E.pv->base);
        return;
    }
    Clip *c = &w->clips[E.pv_i];
    double dx = (double) (x - E.pv_x0) / fw, dy = (double) (y - E.pv_y0) / fh;
    /* the one held snaps: its middle to the canvas' middle, its edges to the canvas' edges */
    double bx, by, bw, bh, X[4], Y[4];
    c->px = E.pv_px0[E.pv_i] + dx, c->py = E.pv_py0[E.pv_i] + dy;
    pv_store();
    clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh);
    if (c->angle != 0 && clip_corners(E.pv_r, E.pv_i, X, Y)) {     /* turned: its outermost points */
        bx = fmin(fmin(X[0], X[1]), fmin(X[2], X[3])), by = fmin(fmin(Y[0], Y[1]), fmin(Y[2], Y[3]));
        bw = fmax(fmax(X[0], X[1]), fmax(X[2], X[3])) - bx, bh = fmax(fmax(Y[0], Y[1]), fmax(Y[2], Y[3])) - by;
    }
    int masked = c->mask;
    if (masked) {                       /* what shows of it, not all of it */
        MaskAt m = tl_mask_at(c, E.playhead - c->at);
        for (int k = 0; k < 4; k++)
            pic_point(E.pv_r, E.pv_i, m.x + (k & 1 ? 0.5 : -0.5) * m.w, m.y + (k & 2 ? 0.5 : -0.5) * m.h, &X[k], &Y[k]);
        bx = fmin(fmin(X[0], X[1]), fmin(X[2], X[3])), by = fmin(fmin(Y[0], Y[1]), fmin(Y[2], Y[3]));
        bw = fmax(fmax(X[0], X[1]), fmax(X[2], X[3])) - bx, bh = fmax(fmax(Y[0], Y[1]), fmax(Y[2], Y[3])) - by;
    }
    double tx = (double) px(8) / fw, ty = (double) px(8) / fh;
    double l = (bx - fx) / fw, rt = (bx + bw - fx) / fw, t = (by - fy) / fh, b = (by + bh - fy) / fh;
    double mx = (l + rt) / 2, my = (t + b) / 2;
    if (fabs(mx - 0.5) < tx)
        dx += 0.5 - mx;
    else if (fabs(l) < tx)
        dx -= l;
    else if (fabs(rt - 1) < tx)
        dx += 1 - rt;
    else if (masked && fabs(l - 0.5) < tx)      /* half and half: side by side in the middle */
        dx += 0.5 - l;
    else if (masked && fabs(rt - 0.5) < tx)
        dx += 0.5 - rt;
    if (fabs(my - 0.5) < ty)
        dy += 0.5 - my;
    else if (fabs(t) < ty)
        dy -= t;
    else if (fabs(b - 1) < ty)
        dy += 1 - b;
    else if (masked && fabs(t - 0.5) < ty)
        dy += 0.5 - t;
    else if (masked && fabs(b - 0.5) < ty)
        dy += 0.5 - b;
    for (int i = 0; i < w->n; i++)
        if (pv_takes(i))
            w->clips[i].px = E.pv_px0[i] + dx, w->clips[i].py = E.pv_py0[i] + dy;
    pv_store();
    sx_widget_redraw(&E.pv->base);
}

static void pv_release(SxWidget *wd, int x, int y, int inside)
{
    (void) wd, (void) x, (void) y, (void) inside;
    if ((E.pv_drag && E.pv_moved) || (E.mk_held && E.mk_moved))
        changed();
    E.pv_drag = E.pv_moved = E.mk_held = E.mk_moved = 0;
}

static void pv_motion(SxWidget *wd, int x, int y)
{
    if (mask_here())
        return;
    int rim = !render_playing() && pv_turns(wd->x + x, wd->y + y);
    if (rim != E.pv_rim) {
        E.pv_rim = rim;
        sx_widget_redraw(&E.pv->base);
    }
    if (rim || pv_corner(wd->x + x, wd->y + y) >= 0)
        return;                         /* on its corner (a bit outside it too): still that one */
    int r = -1, i = -1;
    if (!pv_hit(wd->x + x, wd->y + y, &r, &i))
        r = i = -1;
    if (r != E.pv_r || i != E.pv_i) {
        E.pv_r = r, E.pv_i = i;
        sx_widget_redraw(&E.pv->base);
    }
}

static int pv_scroll(SxWidget *wd, int x, int y, int dir)
{
    int r, i;
    if (mask_here()) {                  /* the mask, about its middle */
        MaskAt m = tl_mask_at(mask_clip(), E.playhead - mask_clip()->at);
        double f = dir < 0 ? 1.1 : 1 / 1.1, now = now_s();
        if (m.w * f < 0.02 || m.h * f < 0.02 || m.w * f > 4 || m.h * f > 4)
            return 1;
        if (now - E.pv_wheel > 1.0)
            tl_snap();
        E.pv_wheel = now;
        E.mk_shift = (modifiers() & ShiftMask) != 0;
        m.w *= f, m.h *= f;
        mask_store(m);
        save();
        sx_widget_redraw(&E.pv->base);
        return 1;
    }
    if (render_playing() || !pv_hit(wd->x + x, wd->y + y, &r, &i))
        return 0;
    double now = now_s();
    if (now - E.pv_wheel > 1.0)         /* a run of the wheel: one undo step */
        tl_snap();
    E.pv_wheel = now;
    E.pv_r = r, E.pv_i = i, E.pv_shift = (modifiers() & ShiftMask) != 0;
    pv_fix();
    double f = dir < 0 ? 1.1 : 1 / 1.1;
    for (int k = 0; k < TL.rows[r].n; k++)
        if (pv_takes(k)) {
            Clip *c = &TL.rows[r].clips[k];
            c->scale *= f;
            if (c->scale < 0.05)
                c->scale = 0.05;
            if (c->scale > 20)
                c->scale = 20;
        }
    pv_store();
    save();
    sx_widget_redraw(&E.pv->base);
    ask_still();
    return 1;
}

static const SxClass PREVIEW = { .name = "media-edit-preview", .paint = pv_paint, .press = pv_press,
                                 .drag = pv_drag, .release = pv_release, .motion = pv_motion,
                                 .scroll = pv_scroll, .wheel = 1 };

static void got_frame(const uint32_t *pxl, int w, int h, void *data)
{
    (void) data;
    Display *d = E.a->dpy;
    if (!pxl) {                         /* nothing there at that time */
        E.have = 0;
        sx_widget_redraw(&E.pv->base);
        return;
    }
    if (!E.pix || E.pw != w || E.ph != h) {
        if (E.pic)
            XRenderFreePicture(d, E.pic);
        if (E.pix)
            XFreePixmap(d, E.pix);
        E.pix = XCreatePixmap(d, E.a->root, (unsigned) w, (unsigned) h, (unsigned) E.a->depth);
        E.pic = XRenderCreatePicture(d, E.pix, E.a->format, 0, NULL);
        E.pw = w, E.ph = h;
    }
    XImage *im = XCreateImage(d, E.a->visual, (unsigned) E.a->depth, ZPixmap, 0, (char *) pxl, (unsigned) w,
                              (unsigned) h, 32, 0);
    if (!im)
        return;
    GC gc = XCreateGC(d, E.pix, 0, NULL);
    XPutImage(d, E.pix, gc, im, 0, 0, 0, 0, (unsigned) w, (unsigned) h);
    XFreeGC(d, gc);
    im->data = NULL;
    XDestroyImage(im);
    E.have = 1;
    sx_widget_redraw(&E.pv->base);
}

static void still_now(SxApp *a, void *d)
{
    (void) d;
    E.still_timer = -1;
    if (!*E.dir || render_playing() || !E.shown)
        return;
    if (!TL.n_rows) {
        E.have = 0;
        sx_widget_redraw(&E.pv->base);
        return;
    }
    int whole = mask_here() != NULL;    /* its mask is worked on: all of that clip is seen */
    render_unmasked(whole ? E.mk_r : -1, whole ? E.mk_i : -1);
    render_still(a, E.dir, E.playhead, E.pv->base.w, E.pv->base.h, got_frame, NULL);
}

static void ask_still(void)             /* after the clicks settle */
{
    if (E.still_timer >= 0)
        sx_after_cancel(E.a, E.still_timer);
    E.still_timer = sx_after(E.a, 120, still_now, NULL);
}

/* ---- playing ---- */
static void play_ui(void)
{
    int p = render_playing();
    sx_button_set_text(E.b_play, p ? _("■ Stop") : _("▶ Play"));
    SxWidget *busy[] = { E.b_undo, E.b_redo, E.b_add, E.b_export };
    /* (while playing: nothing changes under it) */
    for (size_t i = 0; i < sizeof busy / sizeof busy[0]; i++)
        sx_widget_disable(busy[i], p);
    if (!p) {
        sx_widget_disable(E.b_add, !E.n_files);
        int ex = TL.n_rows || render_exporting();     /* exporting: Stop export */
        sx_widget_disable(E.b_export, !ex);
        sx_button_set_kind(E.b_export, ex ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    }
}

static void play_tick(SxApp *a, void *d)
{
    (void) d;
    E.play_timer = -1;
    if (!render_playing())
        return;
    E.playhead = render_position();
    keep_visible();
    show_time();
    sx_widget_redraw(&E.tl->base);
    E.play_timer = sx_after(a, 50, play_tick, NULL);
}

static void play_ended(void *data)
{
    (void) data;
    if (E.play_timer >= 0)
        sx_after_cancel(E.a, E.play_timer), E.play_timer = -1;
    play_ui();
    show_time();
    sx_widget_redraw(&E.tl->base);
}

static void play_toggle(void)
{
    if (render_playing()) {
        double at = render_position();
        render_stop();
        set_playhead(at, 1);
        return;
    }
    if (!TL.n_rows)
        return;
    if (E.playhead >= tl_end() - 0.05)
        E.playhead = 0;                 /* at the end: from the start again */
    if (render_play(E.a, E.dir, E.playhead, E.pv->base.w, E.pv->base.h, got_frame, play_ended, NULL)) {
        play_ui();
        E.play_timer = sx_after(E.a, 50, play_tick, NULL);
    }
}

/* ---- the changes ---- */
static void changed(void)               /* the timeline changed: saved, shown, a new still */
{
    if (sx_dropdown_get(E.fmt) != TL.format)
        sx_dropdown_set(E.fmt, TL.format);
    save();
    if (E.playhead > tl_end())
        E.playhead = tl_end();
    if (!E.fitted)
        fit();
    show_time();
    play_ui();
    tone_follow();
    text_follow();
    if (E.mk_r >= 0 && !mask_clip())    /* its mask went (Remove, Undo) */
        E.mk_r = E.mk_i = -1, E.mk_held = 0;
    sx_widget_redraw(&E.tl->base);
    sx_window_relayout(E.win);
    ask_still();
}

static void do_cut(int one_row)
{
    int n = 0;
    if (one_row) {
        for (int r = 0; r < TL.n_rows && !n; r++)
            for (int i = 0; i < TL.rows[r].n; i++)
                if (TL.rows[r].clips[i].sel) {
                    n = tl_split_row(r, E.playhead);
                    break;
                }
    } else {
        n = tl_split_all(E.playhead);
    }
    if (n)
        changed();
}

static void do_delete(void)
{
    if (tl_delete_selected())
        changed();
}

static void do_copy(void)
{
    int n = tl_copy();
    if (n)
        edit_say(_("Copied"));
}

static void do_paste(void)
{
    if (tl_paste(E.playhead))
        changed();
}

/* the right click's menu: it changes nothing chosen */
static void menu_act(SxMenu *m, int item, void *d)
{
    (void) m, (void) item;
    edit_command(d);
}

static void menu_done(SxMenu *m, void *d)
{
    (void) d;
    sx_menu_free(m);
}

static int maskable(void);

static void tl_menu(void)
{
    if (render_playing())
        return;
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add_check(m, _("Normal\tV"), !E.razor, menu_act, "normal");
    sx_menu_add_check(m, _("Razor\tC"), E.razor, menu_act, "razor-on");
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Copy\tCtrl+C"), menu_act, "copy");
    if (!tl_selected())
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Paste\tCtrl+V"), menu_act, "paste");
    if (!tl_copied())
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add_separator(m);
    /* a blend on the chosen clips, half a second; then its end is dragged, a right click on it has the rest */
    sx_menu_add(m, _("Blend at the start"), menu_act, "blend-start");
    if (!tl_blend_selected(0, 0))
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Blend at the end"), menu_act, "blend-end");
    if (!tl_blend_selected(1, 0))
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Add mask"), menu_act, "mask-add");
    if (!maskable())
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Add text…"), menu_act, "text-add");
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Delete\tDelete"), menu_act, "delete");
    if (!tl_selected())
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* a right click on a mask's key; on a mask */
static void mkey_menu(void)
{
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add(m, _("Edit"), menu_act, "mkey-edit");
    sx_menu_add(m, _("Delete"), menu_act, "mkey-delete");
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void mask_menu(void)
{
    int shape = TL.rows[E.mm_r].clips[E.mm_i].mask;
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add_check(m, _("Rectangle"), shape == MASK_RECT, menu_act, "mask-rect");
    sx_menu_add_check(m, _("Ellipse"), shape == MASK_ELLIPSE, menu_act, "mask-ellipse");
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Remove mask"), menu_act, "mask-remove");
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* chosen pictures without a mask */
static int maskable(void)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; TL.rows[r].kind == ROW_VIDEO && i < TL.rows[r].n; i++)
            n += TL.rows[r].clips[i].sel && !TL.rows[r].clips[i].mask;
    return n;
}

/* a right click on a key */
static void key_menu(void)
{
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add(m, _("Edit"), menu_act, "key-edit");
    sx_menu_add(m, _("Delete"), menu_act, "key-delete");
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* a right click on a blend */
static void blend_menu(void)
{
    Row *w = &TL.rows[E.menu_br];
    int how = *tl_blend_how(w, E.menu_bi, E.menu_be);
    SxMenu *m = sx_menu_new(E.a);
    if (w->kind == ROW_VIDEO) {
        sx_menu_add_check(m, _("See-through"), how == HOW_CLEAR, menu_act, "blend:c");
        sx_menu_add_check(m, _("Black"), how == HOW_BLACK, menu_act, "blend:b");
        sx_menu_add_check(m, _("White"), how == HOW_WHITE, menu_act, "blend:w");
        sx_menu_add_separator(m);
    }
    sx_menu_add(m, _("Remove"), menu_act, "blend:x");
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void new_row(int kind)
{
    if (TL.n_rows >= MAX_ROWS) {
        edit_say(_("No room for more rows."));
        return;
    }
    const char *base = kind == ROW_VIDEO ? _("Video") : _("Sound");
    char name[96];
    for (int n = 2;; n++) {                      /* a name no row of its kind has */
        snprintf(name, sizeof name, "%s %d", base, n);
        int used = 0;
        for (int r = 0; r < TL.n_rows; r++)
            used |= TL.rows[r].kind == kind && !strcmp(TL.rows[r].name, name);
        if (!used)
            break;
    }
    tl_snap();
    tl_row(kind, name);
    changed();
}

/* ---- a sound row's cleaning: hum, noise, level; Listen plays that row alone ---- */
static struct {
    SxWindow *w;
    int row;
    SxWidget *title, *chk[3], *b_listen, *b_close;
    int listening, measuring;
    double t0, started;                 /* where Listen started, when */
} CL;

static const int CLEAN_BIT[3] = { CLEAN_HUM, CLEAN_NOISE, CLEAN_LEVEL };

static void cl_ended(void *d)
{
    (void) d;
    CL.listening = 0;
    if (CL.w)
        sx_button_set_text(CL.b_listen, _("▶ Listen"));
}

static void cl_play(double from)
{
    if (E.play_timer >= 0 || (render_playing() && !CL.listening))
        play_toggle();                  /* the timeline's Play stops */
    render_stop();
    CL.listening = 0;
    if (from >= tl_end() - 0.05)
        from = 0;
    if (render_play_solo(E.a, E.dir, from, CL.row, cl_ended, NULL)) {
        CL.listening = 1, CL.t0 = from, CL.started = now_s();
        sx_button_set_text(CL.b_listen, _("■ Stop"));
    }
}

static void cl_title(void)
{
    if (!CL.w || CL.row < 0 || CL.row >= TL.n_rows)
        return;
    const Row *w = &TL.rows[CL.row];
    char t[200];
    if (CL.measuring)
        snprintf(t, sizeof t, _("%.100s (measuring its noise…)"), w->name);
    else if (w->floor < 0)
        snprintf(t, sizeof t, _("%.100s (noise at %.0f dB)"), w->name, w->floor);
    else
        snprintf(t, sizeof t, "%.100s", w->name);
    sx_label_set(CL.title, t);
    sx_window_relayout(CL.w);
}

/* the noise floor of a sound row: its longest clip measured once, as recorded, hum away (Noise
 * works from it) */
typedef struct {
    int kind;
    char name[96];
} FloorAsk;

static void floor_done(SxApp *a, int code, const char *out, void *d)
{
    (void) a;
    FloorAsk *q = d;
    CL.measuring = 0;
    const char *p = out ? strstr(out, "Noise floor dB: ") : NULL;
    double v = p ? atof(p + 16) : 0;
    for (int r = 0; r < TL.n_rows && code == 0 && v < -20 && v > -100; r++)
        if (TL.rows[r].kind == q->kind && !strcmp(TL.rows[r].name, q->name)) {
            TL.rows[r].floor = v;
            save();
            if (CL.listening && r == CL.row)
                cl_play(CL.t0 + now_s() - CL.started);
        }
    free(q);
    cl_title();
}

static void floor_measure(int r)
{
    const Row *w = &TL.rows[r];
    const Clip *c = NULL;
    for (int i = 0; i < w->n; i++)
        if (!c || tl_clip_len(&w->clips[i]) > tl_clip_len(c))
            c = &w->clips[i];
    FloorAsk *q = c ? calloc(1, sizeof *q) : NULL;
    if (!q)
        return;
    q->kind = w->kind;
    snprintf(q->name, sizeof q->name, "%s", w->name);
    char path[4400], ss[32], tt[32], map[32];
    snprintf(path, sizeof path, "%s/%s", E.dir, c->file);
    snprintf(ss, sizeof ss, "%.3f", c->in);
    snprintf(tt, sizeof tt, "%.3f", tl_clip_len(c));
    snprintf(map, sizeof map, "0:a:%d", c->stream);
    char *argv[] = { "ffmpeg", "-nostdin", "-hide_banner", "-ss", ss, "-t", tt, "-i", path, "-map", map, "-af",
                     CLEAN_HUM_FILTER ",astats=measure_overall=Noise_floor:measure_perchannel=none", "-f", "null",
                     "-", NULL };
    if (sx_run_async(E.a, argv, NULL, NULL, SX_RUN_STDERR, floor_done, q) < 0) {
        free(q);
        return;
    }
    CL.measuring = 1;
    cl_title();
}

static void cl_listen(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (CL.listening) {
        render_stop();
        cl_ended(NULL);
        return;
    }
    cl_play(E.playhead);
}

static void cl_toggle(SxWidget *w, void *d)
{
    int b = CLEAN_BIT[(int) (intptr_t) d];
    if (CL.row < 0 || CL.row >= TL.n_rows)
        return;
    tl_snap();
    if (sx_check_get(w))
        TL.rows[CL.row].clean |= b;
    else
        TL.rows[CL.row].clean &= ~b;
    save();
    if (b == CLEAN_NOISE && sx_check_get(w) && !TL.rows[CL.row].floor && !CL.measuring)
        floor_measure(CL.row);
    sx_widget_redraw(&E.tl->base);
    if (CL.listening)                   /* heard at once: on from where it is */
        cl_play(CL.t0 + now_s() - CL.started);
}

static void cl_close(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (CL.w)
        sx_window_close(CL.w);
}

static void cl_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    if (CL.listening) {
        render_stop();
        CL.listening = 0;
    }
    CL.w = NULL;
}

static void cl_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void cl_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!CL.b_close)
        return;
    int pad = px(12), gap = pad / 2, ch = sx_control_height(E.a), bw, bh, y = pad;
    sx_widget_size(CL.title, &bw, &bh);
    sx_widget_place(CL.title, pad, y, w->w - 2 * pad, bh);
    y += bh + pad;
    for (int i = 0; i < 3; i++) {
        sx_widget_size(CL.chk[i], &bw, &bh);
        sx_widget_place(CL.chk[i], pad, y, w->w - 2 * pad, bh);
        y += bh + gap;
    }
    int by = w->h - pad - ch, lw = wof(CL.b_listen), cw = wof(CL.b_close);
    sx_widget_place(CL.b_listen, pad, by, lw, ch);
    sx_widget_place(CL.b_close, w->w - pad - cw, by, cw, ch);
}

static void tn_close(SxWidget *w, void *d);

static void clean_open(int r)
{
    if (r < 0 || r >= TL.n_rows || TL.rows[r].kind != ROW_AUDIO)
        return;
    tn_close(NULL, NULL);               /* one at a time: both play the row */
    if (CL.w)
        sx_window_close(CL.w);
    CL.row = r, CL.listening = 0, CL.b_close = NULL;
    char t[200];
    snprintf(t, sizeof t, _("Clean the sound: %.100s"), TL.rows[r].name);
    CL.w = sx_window_new(E.a, t, 460, 250, 380, 230, cl_paint, NULL, NULL);
    if (!CL.w)
        return;
    CL.w->on_destroy = cl_gone;
    snprintf(t, sizeof t, "%.100s", TL.rows[r].name);
    CL.title = sx_label_new(CL.w, t, SX_LABEL_BOLD);
    static const char *const TXT[3] = { N_("Hum: rumble and mains hum (50 Hz)"), N_("Noise: steady hiss, fans"),
                                        N_("Level: loud and quiet speech evened out") };
    for (int i = 0; i < 3; i++) {
        CL.chk[i] = sx_check_new(CL.w, _(TXT[i]), (TL.rows[r].clean & CLEAN_BIT[i]) != 0);
        sx_widget_on_change(CL.chk[i], cl_toggle, (void *) (intptr_t) i);
    }
    CL.b_listen = sx_button_new(CL.w, _("▶ Listen"), SX_BUTTON_NORMAL);
    sx_widget_tip(CL.b_listen, _("Only this track, from the playhead, cleaned as ticked"));
    sx_widget_on_change(CL.b_listen, cl_listen, NULL);
    CL.b_close = sx_button_new(CL.w, _("Close"), SX_BUTTON_ACCENT);
    sx_widget_on_change(CL.b_close, cl_close, NULL);
    CL.w->layout = cl_layout;
    cl_title();
    if ((TL.rows[r].clean & CLEAN_NOISE) && !TL.rows[r].floor && !CL.measuring)
        floor_measure(r);
}

/* ---- a sound row's tone: what's in it from low to high, and a line over it to make parts of that
 * quieter or louder; its two ends pulled in cut the lows and the highs ---- */
typedef struct {
    SxWidget base;
} Plot;

static struct {
    SxWindow *w;
    int row;
    char name[96];
    SxWidget *title, *hint, *b_listen, *b_close;
    Plot *plot;
    float spec[SPEC_N];
    int have, looking;                  /* the picture's there; being worked out */
    int ask;                            /* counts the asks: an old answer isn't ours */
    int held, k, moved;                 /* 0 nothing, 1 point k, 2 the low end, 3 the high end */
    double click;                       /* when a point was pressed last (twice: away) */
    int click_k;
    int listening;
    double t0, started;
} TN;

#define SPEC_DEPTH 72.0                 /* the picture: so many dB from its top to its foot */

static Row *tn_row(void)                /* still there? */
{
    Row *w = TN.w && TN.row >= 0 && TN.row < TL.n_rows ? &TL.rows[TN.row] : NULL;
    return w && w->kind == ROW_AUDIO && !strcmp(w->name, TN.name) ? w : NULL;
}

static void tn_area(int *x, int *y, int *w, int *h)
{
    SxWidget *wd = &TN.plot->base;
    *x = wd->x + px(36), *y = wd->y + px(8), *w = wd->w - px(52), *h = wd->h - px(32);
}

static double tn_x(double hz)
{
    int x, y, w, h;
    tn_area(&x, &y, &w, &h);
    return x + w * log(hz / TONE_LO) / log(TONE_HI / TONE_LO);
}

static double tn_hz(double ax)
{
    int x, y, w, h;
    tn_area(&x, &y, &w, &h);
    double f = w > 0 ? (ax - x) / w : 0;
    return TONE_LO * pow(TONE_HI / TONE_LO, f < 0 ? 0 : f > 1 ? 1 : f);
}

static double tn_y(double db)
{
    int x, y, w, h;
    tn_area(&x, &y, &w, &h);
    db = db > TONE_UP ? TONE_UP : db < TONE_DOWN ? TONE_DOWN : db;
    return y + h * (TONE_UP - db) / (TONE_UP - TONE_DOWN);
}

static double tn_db(double ay)
{
    int x, y, w, h;
    tn_area(&x, &y, &w, &h);
    double v = TONE_UP - (h > 0 ? (ay - y) / h : 0) * (TONE_UP - TONE_DOWN);
    if (fabs(tn_y(0) - ay) < px(4))
        v = 0;                          /* caught at flat */
    return v > TONE_UP ? TONE_UP : v < TONE_DOWN ? TONE_DOWN : v;
}

static void hz_text(double hz, char *out, size_t n)
{
    if (hz < 1000)
        snprintf(out, n, "%.0f Hz", hz);
    else
        snprintf(out, n, hz < 10000 ? "%.1f kHz" : "%.0f kHz", hz / 1000);
}

static void tn_paint(SxWidget *wd, SxCanvas *cv)
{
    (void) wd;
    SxTheme *t = &E.a->theme;
    const Row *w = tn_row();
    int x, y, pw, ph;
    tn_area(&x, &y, &pw, &ph);
    sx_fill(cv, &t->surface, x, y, pw, ph);
    if (!w)
        return;
    XftColor was, now, grid;
    sx_color_mix(E.a, &t->surface, &t->ok, 25, &was);
    sx_color_mix(E.a, &t->surface, &t->ok, 70, &now);
    sx_rule_color(E.a, &grid);
    for (int i = 0; i < pw && TN.have; i++) {   /* the sound: as it is, and over it as the line makes it */
        double hz = tn_hz(x + i + 0.5), b = log(hz / TONE_LO) / log(TONE_HI / TONE_LO) * (SPEC_N - 1);
        int k = (int) b;
        double v = k + 1 < SPEC_N ? TN.spec[k] + (TN.spec[k + 1] - TN.spec[k]) * (b - k) : TN.spec[SPEC_N - 1];
        double full = SPEC_DEPTH + TONE_UP, to = v + tl_tone_all(w, hz);
        int h0 = (int) (ph * (SPEC_DEPTH + v) / full), h1 = (int) (ph * (SPEC_DEPTH + to) / full);
        if (h0 > 0)
            sx_fill(cv, &was, x + i, y + ph - h0, 1, h0);
        if (h1 > 0)
            sx_fill(cv, &now, x + i, y + ph - (h1 < ph ? h1 : ph), 1, h1 < ph ? h1 : ph);
    }
    static const int HZ[] = { 50, 100, 200, 500, 1000, 2000, 5000, 10000 };
    for (size_t i = 0; i < sizeof HZ / sizeof HZ[0]; i++) {
        char s[16];
        int gx = (int) tn_x(HZ[i]);
        snprintf(s, sizeof s, HZ[i] < 1000 ? "%d" : "%dk", HZ[i] < 1000 ? HZ[i] : HZ[i] / 1000);
        sx_fill(cv, &grid, gx, y, 1, ph);
        sx_text(cv, E.a->font_small, &t->dim, gx - sx_text_width(E.a, E.a->font_small, s) / 2, y + ph + px(4), s);
    }
    for (int d = 12; d >= -36; d -= 12) {
        char s[16];
        int gy = (int) tn_y(d);
        snprintf(s, sizeof s, d > 0 ? "+%d" : "%d", d);
        sx_fill(cv, d ? &grid : &t->border, x, gy, pw, 1);
        sx_text(cv, E.a->font_small, &t->dim, x - px(6) - sx_text_width(E.a, E.a->font_small, s),
                gy - sx_font_height(E.a->font_small) / 2, s);
    }
    if (!TN.have) {
        const char *s = TN.looking ? _("Looking at the sound …") : _("Nothing to see here");
        sx_text(cv, E.a->font, &t->dim, x + (pw - sx_text_width(E.a, E.a->font, s)) / 2, y + ph - px(40), s);
    }
    /* the line, its points, its two ends */
    sx_canvas_clip(cv, x - px(5), y - px(5), pw + px(10), ph + px(10));
    for (int i = 0; i < pw; i += 2) {
        int to = i + 2 < pw ? i + 2 : pw;
        sx_line(cv, &t->fg, x + i, tn_y(tl_tone_all(w, tn_hz(x + i))), x + to, tn_y(tl_tone_all(w, tn_hz(x + to))), px(2));
    }
    for (int i = 0; i < w->n_tone; i++) {
        int s = px(TN.held == 1 && TN.k == i ? 11 : 9);
        sx_fill(cv, &t->fg, (int) tn_x(w->tone[i].t) - s / 2, (int) tn_y(tl_tone_all(w, w->tone[i].t)) - s / 2, s, s);
    }
    double ends[2] = { w->cut_lo > 0 ? w->cut_lo : TONE_LO, w->cut_hi > 0 ? w->cut_hi : TONE_HI };
    for (int i = 0; i < 2; i++) {
        int ex = (int) tn_x(ends[i]), hot = TN.held == 2 + i;
        sx_fill(cv, &t->accent, ex - px(1), y, px(2), ph);
        sx_rrect(cv, &t->accent, ex - px(hot ? 5 : 4), y + ph / 2 - px(14), px(hot ? 10 : 8), px(28), px(3));
    }
    sx_canvas_unclip(cv);
    if (TN.held) {                      /* what's held, in words */
        char s[64], hz[24];
        double at = TN.held == 1 ? w->tone[TN.k].t : ends[TN.held - 2];
        hz_text(at, hz, sizeof hz);
        if (TN.held == 1)
            snprintf(s, sizeof s, "%s   %+.1f dB", hz, w->tone[TN.k].v);
        else
            snprintf(s, sizeof s, "%s", hz);
        int tw = sx_text_width(E.a, E.a->font, s), th = sx_font_height(E.a->font), tx = (int) tn_x(at) + px(12);
        if (tx + tw + px(8) > x + pw)
            tx = (int) tn_x(at) - px(12) - tw;
        sx_rrect(cv, &t->sidebar, tx - px(6), y + px(4), tw + px(12), th + px(6), px(3));
        sx_text(cv, E.a->font, &t->fg, tx, y + px(7), s);
    }
}

static void tn_ended(void *d)
{
    (void) d;
    TN.listening = 0;
    if (TN.w)
        sx_button_set_text(TN.b_listen, _("▶ Listen"));
}

static void tn_play(double from)
{
    if (E.play_timer >= 0 || (render_playing() && !TN.listening))
        play_toggle();                  /* the timeline's Play stops */
    render_stop();
    TN.listening = 0;
    if (from >= tl_end() - 0.05)
        from = 0;
    if (render_play_solo(E.a, E.dir, from, TN.row, tn_ended, NULL)) {
        TN.listening = 1, TN.t0 = from, TN.started = now_s();
        sx_button_set_text(TN.b_listen, _("■ Stop"));
    }
}

static void tn_listen(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (TN.listening) {
        render_stop();
        tn_ended(NULL);
    } else if (tn_row()) {
        tn_play(E.playhead);
    }
}

static void tn_changed(void)            /* saved, and heard at once: on from where it is */
{
    save();
    sx_widget_redraw(&TN.plot->base);
    if (TN.listening)
        tn_play(TN.t0 + now_s() - TN.started);
}

static void tn_press(SxWidget *wd, int x, int y, int button)
{
    Row *w = tn_row();
    if (button != 1 || !w)
        return;
    int ax = wd->x + x, ay = wd->y + y, k = -1;
    TN.held = TN.moved = 0;
    for (int i = 0; i < w->n_tone; i++)
        if (fabs(tn_x(w->tone[i].t) - ax) <= px(8) && fabs(tn_y(tl_tone_all(w, w->tone[i].t)) - ay) <= px(8))
            k = i;
    double now = now_s(), hz = tn_hz(ax);
    if (k >= 0 && now - TN.click < 0.4 && TN.click_k == k) {    /* twice: away */
        TN.click = 0;
        tl_snap();
        memmove(&w->tone[k], &w->tone[k + 1], sizeof w->tone[0] * (size_t) (w->n_tone - k - 1));
        w->n_tone--;
        tn_changed();
        return;
    }
    TN.click = now, TN.click_k = k;
    if (k < 0 && fabs(tn_x(w->cut_lo > 0 ? w->cut_lo : TONE_LO) - ax) <= px(8)) {
        TN.held = 2;
    } else if (k < 0 && fabs(tn_x(w->cut_hi > 0 ? w->cut_hi : TONE_HI) - ax) <= px(8)) {
        TN.held = 3;
    } else if (k >= 0) {
        TN.held = 1, TN.k = k;
    } else if (fabs(tn_y(tl_tone_all(w, hz)) - ay) <= px(9) && w->n_tone < TONE_MAX) {  /* on the line: a new point */
        double v = tl_tone(w, hz);
        tl_snap();
        for (k = 0; k < w->n_tone && w->tone[k].t < hz; k++)
            ;
        memmove(&w->tone[k + 1], &w->tone[k], sizeof w->tone[0] * (size_t) (w->n_tone - k));
        w->tone[k] = (Key) { hz, v };
        w->n_tone++;
        TN.held = 1, TN.k = TN.click_k = k, TN.moved = 1;
    }
    sx_widget_redraw(wd);
}

static void tn_drag(SxWidget *wd, int x, int y)
{
    Row *w = tn_row();
    if (!TN.held || !w || (TN.held == 1 && TN.k >= w->n_tone))
        return;
    int ax = wd->x + x, ay = wd->y + y, px0, py0, pw, ph;
    tn_area(&px0, &py0, &pw, &ph);
    double hz = tn_hz(ax);
    if (!TN.moved) {
        double at = TN.held == 1 ? w->tone[TN.k].t : TN.held == 2 ? (w->cut_lo > 0 ? w->cut_lo : TONE_LO)
                                                                  : (w->cut_hi > 0 ? w->cut_hi : TONE_HI);
        if (fabs(tn_x(at) - ax) < px(2) && (TN.held != 1 || fabs(tn_y(tl_tone_all(w, at)) - ay) < px(2)))
            return;                     /* a click, not a drag */
        tl_snap();
        TN.moved = 1;
    }
    if (TN.held == 2) {                 /* the lows cut; back at the edge: not */
        double most = (w->cut_hi > 0 ? w->cut_hi : TONE_HI) / 2;
        w->cut_lo = ax <= px0 + px(4) ? 0 : hz < most ? hz : most;
    } else if (TN.held == 3) {
        double least = (w->cut_lo > 0 ? w->cut_lo : TONE_LO) * 2;
        w->cut_hi = ax >= px0 + pw - px(4) ? 0 : hz > least ? hz : least;
    } else {                            /* a point: never past its neighbours */
        int k = TN.k;
        double lo = k > 0 ? w->tone[k - 1].t * 1.03 : TONE_LO, hi = k + 1 < w->n_tone ? w->tone[k + 1].t / 1.03 : TONE_HI;
        hz = hz < lo ? lo : hz > hi ? hi : hz;
        w->tone[k].t = hz;
        w->tone[k].v = 0;               /* (the mouse is on the whole line: the cuts' part taken off) */
        double v = tn_db(ay) - (tl_tone_all(w, hz) - tl_tone(w, hz));
        w->tone[k].v = v > TONE_UP ? TONE_UP : v < TONE_DOWN ? TONE_DOWN : v;
    }
    sx_widget_redraw(wd);
}

static void tn_release(SxWidget *wd, int x, int y, int inside)
{
    (void) x, (void) y, (void) inside;
    int moved = TN.held && TN.moved;
    TN.held = TN.moved = 0;
    sx_widget_redraw(wd);
    if (moved && tn_row())
        tn_changed();
}

static const SxClass TONE_PLOT = { .name = "media-tone", .paint = tn_paint, .press = tn_press, .drag = tn_drag,
                                   .release = tn_release };

static void tn_seen(const float *db, void *data)
{
    if (!TN.w || (int) (intptr_t) data != TN.ask)
        return;                         /* closed, or another row's by now */
    TN.looking = 0, TN.have = db != NULL;
    if (db)
        memcpy(TN.spec, db, sizeof TN.spec);
    sx_widget_redraw(&TN.plot->base);
}

static void tn_look(void)               /* its longest clip, cleaned as ticked */
{
    const Row *w = tn_row();
    const Clip *c = NULL;
    for (int i = 0; w && i < w->n; i++)
        if (!c || tl_clip_len(&w->clips[i]) > tl_clip_len(c))
            c = &w->clips[i];
    TN.have = 0, TN.looking = c != NULL, TN.ask++;
    if (!c)
        return;
    char path[4400], af[600];
    snprintf(path, sizeof path, "%s/%s", E.dir, c->file);
    render_clean_text(w, af, sizeof af);
    media_spectrum(E.a, path, c->stream, c->in, tl_clip_len(c), af, tn_seen, (void *) (intptr_t) TN.ask);
}

static int tn_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w, (void) d;
    if ((ks != XK_z && ks != XK_Z) || !(state & ControlMask))
        return 0;
    if (!TN.held && ((state & ShiftMask) ? tl_redo() : tl_undo())) {
        changed();                      /* (draws this one too: tone_follow) */
        if (TN.listening && tn_row())
            tn_play(TN.t0 + now_s() - TN.started);
    }
    return 1;
}

static void tn_close(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (TN.w)
        sx_window_close(TN.w);
}

static void tn_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    if (TN.listening) {
        render_stop();
        TN.listening = 0;
    }
    TN.w = NULL, TN.plot = NULL, TN.held = 0;
}

static void tone_follow(void)           /* the timeline changed: its line may have; its row may be gone */
{
    if (!TN.w || !TN.plot)
        return;
    if (tn_row())
        sx_widget_redraw(&TN.plot->base);
    else
        sx_window_close(TN.w);
}

static void tn_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!TN.b_close)
        return;
    int pad = px(12), ch = sx_control_height(E.a), bw, bh, hh;
    sx_widget_size(TN.title, &bw, &bh);
    sx_widget_place(TN.title, pad, pad, w->w - 2 * pad, bh);
    int by = w->h - pad - ch, lw = wof(TN.b_listen), cw = wof(TN.b_close), y = pad + bh + pad / 2;
    sx_widget_place(TN.b_listen, pad, by, lw, ch);
    sx_widget_place(TN.b_close, w->w - pad - cw, by, cw, ch);
    sx_widget_size(TN.hint, &bw, &hh);
    sx_widget_place(TN.hint, pad + lw + pad, by + (ch - hh) / 2, w->w - 4 * pad - lw - cw, hh);
    sx_widget_place(&TN.plot->base, pad, y, w->w - 2 * pad, by - pad / 2 - y);
}

static void tone_open(int r)
{
    if (r < 0 || r >= TL.n_rows || TL.rows[r].kind != ROW_AUDIO)
        return;
    if (CL.w)                           /* one at a time: both play the row */
        sx_window_close(CL.w);
    if (TN.w && tn_row() && TN.row == r)
        return;
    if (TN.w) {                         /* on this row from now on */
        if (TN.listening)
            render_stop(), tn_ended(NULL);
    } else {
        TN.b_close = NULL, TN.plot = NULL, TN.held = 0;
        TN.w = sx_window_new(E.a, _("Tone"), 820, 460, 560, 320, cl_paint, NULL, NULL);
        if (!TN.w)
            return;
        TN.w->on_destroy = tn_gone;
        TN.w->on_key = tn_key;
        TN.title = sx_label_new(TN.w, "", SX_LABEL_BOLD);
        TN.plot = calloc(1, sizeof *TN.plot);
        TN.plot->base.cls = &TONE_PLOT;
        sx_window_add(TN.w, &TN.plot->base);
        sx_widget_show(&TN.plot->base, 1);
        TN.b_listen = sx_button_new(TN.w, _("▶ Listen"), SX_BUTTON_NORMAL);
        sx_widget_tip(TN.b_listen, _("Only this track, from the playhead, with this line"));
        sx_widget_on_change(TN.b_listen, tn_listen, NULL);
        TN.hint = sx_label_new(TN.w, _("Click the line and pull. Double click: the point away. Its ends cut the lows "
                                       "and the highs."), SX_LABEL_DIM);
        TN.b_close = sx_button_new(TN.w, _("Close"), SX_BUTTON_ACCENT);
        sx_widget_on_change(TN.b_close, tn_close, NULL);
        TN.w->layout = tn_layout;
    }
    TN.row = r;
    snprintf(TN.name, sizeof TN.name, "%s", TL.rows[r].name);
    sx_label_set(TN.title, TN.name);
    tn_look();
    sx_window_relayout(TN.w);
}

static void rows_menu(void)
{
    if (render_playing())
        return;
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add(m, _("New video track"), menu_act, "new-video");
    sx_menu_add(m, _("New sound track"), menu_act, "new-sound");
    if (TL.n_rows >= MAX_ROWS)
        sx_menu_disable(m, 0), sx_menu_disable(m, 1);
    if (E.menu_r >= 0 && E.menu_r < TL.n_rows && TL.rows[E.menu_r].kind == ROW_AUDIO) {
        sx_menu_add_separator(m);
        sx_menu_add(m, _("Clean the sound…"), menu_act, "clean");
        sx_menu_add(m, _("Tone…"), menu_act, "tone");
    }
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Remove track"), menu_act, "remove-row");    /* only an empty one */
    if (E.menu_r < 0 || E.menu_r >= TL.n_rows || TL.rows[E.menu_r].n)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

/* the chosen sound clips louder / quieter (a run of presses: one undo step) */
static void gain_step(double db)
{
    int n = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            n += TL.rows[r].kind == ROW_AUDIO && TL.rows[r].clips[i].sel;
    if (!n) {
        edit_say(_("Choose a sound clip first (a click on it)."));
        return;
    }
    double now = now_s();
    if (now - E.gain_at > 1.0)
        tl_snap();
    E.gain_at = now;
    tl_gain_selected(db);
    save();
    sx_widget_redraw(&E.tl->base);
}

static void on_import(SxWidget *w, void *d)
{
    (void) w, (void) d;
    main_import();
}

/* a file of the project chosen in the list (just imported) */
void edit_pick(const char *name)
{
    for (int i = 0; i < E.n_files; i++)
        if (!strcmp(E.files[i], name))
            sx_list_set(E.list, i);
}

static void undone(void)                /* the text's window would show what was: closed */
{
    tx_close(NULL, NULL);
    changed();
}

static void on_undo(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (tl_undo())
        undone();
}

static void on_redo(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (tl_redo())
        undone();
}

static void zoom_at(double f, int cx)   /* the time at cx (in the widget) stays where it is */
{
    double c = x_to_t(cx);
    E.pps *= f;
    if (E.pps < 0.5)
        E.pps = 0.5;
    if (E.pps > 2000)
        E.pps = 2000;
    E.scroll = c - (cx - head_w()) / E.pps;
    if (E.scroll < 0)
        E.scroll = 0;
    sx_widget_redraw(&E.tl->base);
}

static void zoom(double f)              /* the playhead stays where it is on the screen */
{
    int cx = t_to_x(E.playhead), w = E.tl->base.w;
    zoom_at(f, cx < head_w() || cx > w ? head_w() + (w - head_w()) / 2 : cx);
}

static void razor(int on)
{
    E.razor = on;
    sx_button_set_kind(E.b_razor, on ? SX_BUTTON_ACCENT : SX_BUTTON_NORMAL);
    sx_widget_redraw(&E.tl->base);
}

static void on_razor(SxWidget *w, void *d)
{
    (void) w, (void) d;
    razor(!E.razor);
}

static void on_zin(SxWidget *w, void *d)
{
    (void) w, (void) d;
    zoom(1.5);
}

static void on_zout(SxWidget *w, void *d)
{
    (void) w, (void) d;
    zoom(1 / 1.5);
}

static void on_play(SxWidget *w, void *d)
{
    (void) w, (void) d;
    play_toggle();
}

static void on_start(SxWidget *w, void *d)
{
    (void) w, (void) d;
    render_stop();
    E.scroll = 0;
    set_playhead(0, 1);
}

static void on_end(SxWidget *w, void *d)
{
    (void) w, (void) d;
    render_stop();
    set_playhead(tl_end(), 1);
    keep_visible();
}

static void on_format(SxWidget *w, void *d)
{
    (void) d;
    int f = sx_dropdown_get(w);
    if (f == TL.format || f < 0 || f >= N_FMT)
        return;
    tl_snap();
    TL.format = f;
    changed();
}

/* ---- the recordings ---- */
static int is_media(const char *n)
{
    return *n != '.' && strncmp(n, _("Export"), strlen(_("Export"))) && media_is_file(n) && !strstr(n, " (part ");
}

static int by_name(const void *a, const void *b)
{
    return strverscmp(a, b);            /* Recording 2 before Recording 10 */
}

static void list_files(void)
{
    E.n_files = 0;
    DIR *d = *E.dir ? opendir(E.dir) : NULL;
    struct dirent *e;
    while (d && (e = readdir(d)) && E.n_files < 256)
        if (is_media(e->d_name))
            snprintf(E.files[E.n_files++], sizeof E.files[0], "%s", e->d_name);
    if (d)
        closedir(d);
    qsort(E.files, (size_t) E.n_files, sizeof E.files[0], by_name);
    for (int i = 0; i < E.n_files; i++)
        E.items[i] = E.files[i];
    sx_list_set_items(E.list, E.items, E.n_files, E.n_files ? 0 : -1);
    sx_widget_disable(E.b_add, !E.n_files);
}

typedef struct {
    char file[256];
} AddAsk;

/* a still picture in the middle: as big as it is, a big one as big as fits */
static void place_picture(Clip *c, int w, int h)
{
    int cw, ch;
    c->placed = 1, c->px = c->py = 0.5, c->scale = 1, c->angle = 0;
    if (w > 0 && h > 0 && render_canvas(E.dir, &cw, &ch)) {
        double fit = fmin((double) cw / w, (double) ch / h);
        if (fit > 1)
            c->scale = fmax(1 / fit, 0.05);
    }
}

/* a new still clip on the row of that name over the others, at the playhead (or after what's there) */
static Clip *new_still(const char *row, const char *file, double len)
{
    Row *w = tl_row(ROW_VIDEO, row);
    if (!w || w->n >= MAX_CLIPS) {
        edit_say(_("No room for more rows."));
        return NULL;
    }
    double at = E.playhead;
    int i = 0;
    for (; i < w->n && w->clips[i].at < at + len - 1e-3; i++)
        if (w->clips[i].at + tl_clip_len(&w->clips[i]) > at + 1e-3)
            at = w->clips[i].at + tl_clip_len(&w->clips[i]);
    tl_select_none();
    memmove(&w->clips[i + 1], &w->clips[i], sizeof w->clips[0] * (size_t) (w->n - i));
    w->n++;
    Clip *c = &w->clips[i];
    memset(c, 0, sizeof *c);
    snprintf(c->file, sizeof c->file, "%s", file);
    c->out = len, c->at = at, c->sel = 1;
    return c;
}

static void add_picture(const char *file, const Track *t)
{
    Clip *c = new_still(_("Pictures"), file, t->dur);
    if (c)
        place_picture(c, t->w, t->h);
}

/* ---- text: a title's window: its words, font, size, colour, the box behind. What's changed is seen in
 * the preview at once ---- */
static struct {
    SxWindow *w;
    int r, i, fresh, snapped, filling;  /* fresh: just added; filling: the window sets its own fields */
    char was[TEXT_LEN];                 /* its words as this window left them: still the same clip? */
    SxWidget *words, *lab_font, *lab_size, *size, *lab_color, *box, *b_close;
    SxFontChooser *fc;
    SxColorField *cf;
} TX;

static Clip *tx_clip(void)
{
    if (!TX.w || TX.r < 0 || TX.r >= TL.n_rows || TX.i < 0 || TX.i >= TL.rows[TX.r].n)
        return NULL;
    Clip *c = &TL.rows[TX.r].clips[TX.i];
    return tl_is_text(c) && !strcmp(c->text, TX.was) ? c : NULL;
}

/* how high its letters are in the finished picture's pixels, at size (Clip's scale) 1 */
static double tx_letters(const Clip *c)
{
    int w, h, cw, ch;
    if (!text_size(c, &w, &h) || !render_canvas(E.dir, &cw, &ch))
        return 100;
    return 100 * fmin((double) cw / w, (double) ch / h);
}

static void tx_scaled(Clip *c, double f)        /* it, and all its keys */
{
    c->scale = fmin(fmax(c->scale * f, 0.02), 50);
    for (int k = 0; k < c->n_moves; k++)
        c->moves[k].scale = fmin(fmax(c->moves[k].scale * f, 0.02), 50);
}

static void tx_changed(Clip *c)
{
    snprintf(TX.was, sizeof TX.was, "%s", c->text);
    changed();
}

static Clip *tx_begin(void)             /* a change: one undo step for all that's done in this window */
{
    Clip *c = TX.filling ? NULL : tx_clip();
    if (c && !TX.snapped) {
        if (!TX.fresh)
            tl_snap();
        TX.snapped = 1;
    }
    return c;
}

static void tx_on_look(SxWidget *w, void *d)    /* its words or the box: the letters stay as high as they were */
{
    (void) w, (void) d;
    Clip *c = tx_begin();
    if (!c)
        return;
    double was = tx_letters(c);
    const char *t = sx_textbox_get(TX.words);
    size_t n = strlen(t);
    if (n >= TEXT_LEN)                  /* too long: cut between two letters */
        for (n = TEXT_LEN - 1; n && ((unsigned char) t[n] & 0xC0) == 0x80; n--)
            ;
    memcpy(c->text, t, n);
    c->text[n] = 0;
    for (char *p = c->text; *p; p++)
        if ((unsigned char) *p < 0x20 && *p != '\n')
            *p = ' ';
    c->text_box = sx_check_get(TX.box);
    tx_scaled(c, was / tx_letters(c));
    tx_changed(c);
}

static void tx_on_font(SxFontChooser *fc, void *d)
{
    (void) d;
    Clip *c = tx_begin();
    if (!c)
        return;
    double was = tx_letters(c);
    char s[600];                        /* its size is ours: that part out */
    snprintf(s, sizeof s, "%s", sx_font_chooser_get(fc));
    char *p = strstr(s, ":size=");
    if (!p)
        p = strstr(s, ":pixelsize=");
    if (p)
        memmove(p, p + 1 + strcspn(p + 1, ":"), strlen(p + 1 + strcspn(p + 1, ":")) + 1);
    size_t n = strlen(s);
    if (n >= TEXT_FONT)
        return;
    memcpy(c->text_font, s, n + 1);
    tx_scaled(c, was / tx_letters(c));
    tx_changed(c);
}

static void tx_on_size(SxWidget *w, void *d)
{
    (void) d;
    Clip *c = tx_begin();
    if (!c)
        return;
    Move m = tl_move_at(c, E.playhead - c->at);
    tx_scaled(c, sx_slider_get(w) / (tx_letters(c) * m.scale));
    tx_changed(c);
}

static void tx_on_color(SxColorField *cf, void *d)
{
    (void) d;
    unsigned v;
    Clip *c = sscanf(sx_color_field_get(cf), "#%6x", &v) == 1 ? tx_begin() : NULL;
    if (!c)
        return;
    c->text_color = v;
    tx_changed(c);
}

static void tx_close(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (TX.w)
        sx_window_close(TX.w);
}

static void tx_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    Clip *c = tx_clip();
    int empty = c && !c->text[strspn(c->text, " \n")];
    sx_font_chooser_free(TX.fc), sx_color_field_free(TX.cf);
    TX.fc = NULL, TX.cf = NULL, TX.w = NULL;
    if (empty) {                        /* no words: no clip */
        Row *row = &TL.rows[TX.r];
        memmove(&row->clips[TX.i], &row->clips[TX.i + 1], sizeof row->clips[0] * (size_t) (row->n - TX.i - 1));
        row->n--;
        if (!row->n && TX.fresh)
            tl_remove_row(TX.r);
        E.pv_r = E.pv_i = -1;
        changed();
    }
}

static void text_follow(void)           /* the timeline changed under it (Undo, Delete): its clip is gone */
{
    if (TX.w && !tx_clip())
        sx_window_close(TX.w);
}

static void tx_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!TX.b_close)
        return;
    int pad = px(12), gap = pad / 2, ch = sx_control_height(E.a), bw, bh, lw = 0;
    SxWidget *labs[] = { TX.lab_font, TX.lab_size, TX.lab_color }, **f, **c;
    for (int i = 0; i < 3; i++)
        lw = wof(labs[i]) > lw ? wof(labs[i]) : lw;
    int x0 = pad + lw + pad, y = w->h - pad - ch, cw = wof(TX.b_close);
    sx_widget_place(TX.b_close, w->w - pad - cw, y, cw, ch);
    sx_widget_size(TX.box, &bw, &bh);
    sx_widget_place(TX.box, pad, y + (ch - bh) / 2, bw, bh);
    y -= pad + 3 * ch + 2 * gap;
    int top = y;
    for (int i = 0; i < 3; i++) {
        sx_widget_size(labs[i], &bw, &bh);
        sx_widget_place(labs[i], pad, y + i * (ch + gap) + (ch - bh) / 2, bw, bh);
    }
    sx_font_chooser_widgets(TX.fc, &f, NULL);   /* of its line: the name, …, Bold */
    int b1 = wof(f[1]), b5 = wof(f[5]), nw = w->w - x0 - pad - b1 - b5 - 2 * gap - pad;
    sx_widget_place(f[0], x0, y, nw, ch);
    sx_widget_place(f[1], x0 + nw + gap, y, b1, ch);
    sx_widget_size(f[5], &bw, &bh);
    sx_widget_place(f[5], w->w - pad - b5, y + (ch - bh) / 2, b5, bh);
    y += ch + gap;
    sx_widget_place(TX.size, x0, y, w->w - x0 - pad, ch);
    y += ch + gap;
    sx_color_field_widgets(TX.cf, &c);
    int c0 = wof(c[0]), c1 = wof(c[1]);
    sx_widget_place(c[0], x0, y, c0, ch);
    sx_widget_place(c[1], x0 + c0 + gap, y, c1, ch);
    sx_widget_place(TX.words, pad, pad, w->w - 2 * pad, top - 2 * pad);
}

static void text_open(int r, int i, int fresh)
{
    Clip *c = &TL.rows[r].clips[i];
    if (TX.w && tx_clip() == c)
        return;
    if (TX.w) {                         /* another one's: that first (it ends at once, not after us) */
        edit_say(_("Close the other text's window first."));
        return;
    }
    TX.b_close = NULL, TX.filling = 1;
    TX.w = sx_window_new(E.a, _("Text"), 540, 360, 440, 300, cl_paint, NULL, NULL);
    if (!TX.w)
        return;
    TX.r = r, TX.i = i, TX.fresh = fresh, TX.snapped = 0;
    snprintf(TX.was, sizeof TX.was, "%s", c->text);
    TX.w->on_destroy = tx_gone;
    TX.words = sx_textbox_new(TX.w, c->text, 4);
    sx_textbox_wrap(TX.words, 1);
    sx_widget_on_change(TX.words, tx_on_look, NULL);
    TX.lab_font = sx_label_new(TX.w, _("Font"), SX_LABEL_NORMAL);
    TX.fc = sx_font_chooser_new(TX.w, sx_suggest_fonts(TX.w), tx_on_font, NULL);
    char spec[TEXT_FONT + 16];          /* (it wants a size: that stays our own) */
    int fam = 0;
    while (c->text_font[fam] && (c->text_font[fam] != ':' || (fam && c->text_font[fam - 1] == '\\')))
        fam++;
    snprintf(spec, sizeof spec, "%.*s:size=11%s", fam, c->text_font, c->text_font + fam);
    sx_font_chooser_set(TX.fc, spec);
    SxWidget **f, *sample;
    sx_font_chooser_widgets(TX.fc, &f, &sample);
    for (int k = 2; k < 5; k++)         /* its size, pt, px, sample: not here */
        sx_widget_show(f[k], 0);
    sx_widget_show(sample, 0);
    TX.lab_size = sx_label_new(TX.w, _("Size"), SX_LABEL_NORMAL);
    Move m = tl_move_at(c, E.playhead - c->at);
    TX.size = sx_slider_new(TX.w, 10, 400, (int) lround(fmin(fmax(tx_letters(c) * m.scale, 10), 400)), "px");
    sx_widget_tip(TX.size, _("How high the letters are in the finished picture"));
    sx_widget_on_change(TX.size, tx_on_size, NULL);
    TX.lab_color = sx_label_new(TX.w, _("Colour"), SX_LABEL_NORMAL);
    TX.cf = sx_color_field_new(TX.w, tx_on_color, NULL);
    char hex[16];
    snprintf(hex, sizeof hex, "#%06x", c->text_color);
    sx_color_field_set(TX.cf, hex);
    TX.box = sx_check_new(TX.w, _("Dark box behind"), c->text_box);
    sx_widget_on_change(TX.box, tx_on_look, NULL);
    TX.b_close = sx_button_new(TX.w, _("Close"), SX_BUTTON_ACCENT);
    sx_widget_on_change(TX.b_close, tx_close, NULL);
    TX.w->layout = tx_layout;
    sx_window_relayout(TX.w);
    Window ch;                          /* not over the preview: below it, at our window's right */
    int x, y, ax, ay, aw, ah, pv = E.pv->base.y + E.pv->base.h;
    XTranslateCoordinates(E.a->dpy, E.win->win, E.a->root, 0, 0, &x, &y, &ch);
    sx_screen_area(E.a, x + E.win->w / 2, y + E.win->h / 2, &ax, &ay, &aw, &ah);
    x += E.win->w - TX.w->w - px(24), y += pv + px(12);
    x = x + TX.w->w > ax + aw ? ax + aw - TX.w->w : x, y = y + TX.w->h + px(40) > ay + ah ? ay + ah - TX.w->h - px(40) : y;
    sx_window_move(TX.w, x < ax ? ax : x, y < ay ? ay : y, TX.w->w, TX.w->h);
    if (fresh)
        sx_textbox_select_bytes(TX.words, 0, strlen(c->text));
    sx_window_focus(TX.w, TX.words);
    TX.filling = 0;
}

static void text_add(void)
{
    if (TX.w) {
        edit_say(_("Close the other text's window first."));
        return;
    }
    tl_snap();
    Clip *c = new_still(_("Text"), TEXT_FILE, PICTURE_LEN);
    if (!c)
        return;
    int cw = 1280, ch = 720, w, h;
    snprintf(c->text, sizeof c->text, "%s", _("Text"));
    snprintf(c->text_font, sizeof c->text_font, "sans-serif:weight=bold");
    c->text_color = 0xffffff;
    render_canvas(E.dir, &cw, &ch);
    text_size(c, &w, &h);
    place_picture(c, w, h);
    c->scale = 0.1 * ch / tx_letters(c);        /* letters a tenth of the picture high */
    if (c->at > E.playhead)
        set_playhead(c->at, 0);         /* (after another one: seen while it's written) */
    E.fitted = 0;
    changed();
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            if (&TL.rows[r].clips[i] == c)
                text_open(r, i, 1);
}

static void added(int ok, const Track *t, int n, const char *cam, void *data)
{
    AddAsk *q = data;
    if (!ok) {
        char m[400];
        snprintf(m, sizeof m, _("%s couldn't be read."), q->file);
        edit_say(m);
        free(q);
        return;
    }
    tl_snap();
    if (media_is_picture(q->file)) {
        double end = tl_end();
        add_picture(q->file, &t[0]);
        free(q);
        if (tl_end() > end)
            E.fitted = 0;
        changed();
        return;
    }
    int had_camera = 0;
    for (int r = 0; r < TL.n_rows; r++)
        had_camera |= TL.rows[r].kind == ROW_VIDEO && r > 0;
    double at = tl_end();               /* after what's there: a recording after the other */
    for (int i = 0; i < n; i++) {
        Row *w = tl_row(t[i].kind, t[i].title);
        if (!w || w->n >= MAX_CLIPS || t[i].dur <= 0.01)
            continue;
        Clip *c = &w->clips[w->n++];
        memset(c, 0, sizeof *c);
        snprintf(c->file, sizeof c->file, "%s", q->file);
        c->stream = t[i].nth;
        c->in = 0, c->out = t[i].dur, c->at = at;
        if (t[i].kind == ROW_VIDEO && !(cam && *cam))   /* not one of ours (imported): in the middle, */
            c->placed = 1, c->px = c->py = 0.5, c->scale = 1;   /* as big as fits, not in the corner */
    }
    if (!had_camera && cam && *cam) {   /* where the recording window put the camera */
        static const char *const C[] = { "top-left", "top-right", "bottom-left", "bottom-right" };
        char cn[32];
        int pct;
        if (sscanf(cam, "%31s %d", cn, &pct) == 2) {
            for (int i = 0; i < N_CORNERS; i++)
                if (!strcmp(cn, C[i]))
                    TL.corner = i;
            TL.cam_pct = pct > 5 && pct < 100 ? pct : 25;
        }
    }
    free(q);
    E.fitted = 0;
    changed();
}

static void add_file(const char *name)
{
    AddAsk *q = calloc(1, sizeof *q);
    if (!q)
        return;
    snprintf(q->file, sizeof q->file, "%s", name);
    char path[4400];
    snprintf(path, sizeof path, "%s/%s", E.dir, name);
    media_probe(E.a, path, added, q);
}

static void on_add(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int i = sx_list_get(E.list);
    if (i >= 0 && i < E.n_files)
        add_file(E.files[i]);
}

/* a right click in the recordings: Add (the one under the mouse), Import… */
static void on_list_menu(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    SxMenu *m = sx_menu_new(E.a);
    sx_menu_add(m, _("Add"), menu_act, "add");
    if (row < 0 || row >= E.n_files || render_playing())
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add(m, _("Import…"), menu_act, "import");
    sx_menu_on_done(m, menu_done, NULL);
    sx_menu_popup_at_pointer(m, 1);
}

static void on_activate(SxWidget *w, int row, void *d)
{
    (void) w, (void) d;
    if (row >= 0 && row < E.n_files)
        add_file(E.files[row]);
}

static void sizes_known(int ok, const Track *t, int n, const char *cam, void *data)
{
    (void) ok, (void) t, (void) n, (void) cam, (void) data;
    ask_still();                        /* the canvas' size may be known now */
}

void edit_project(const char *dir)
{
    if (!strcmp(dir, E.dir)) {
        list_files();
        return;
    }
    render_stop();
    save();
    tn_close(NULL, NULL);               /* its picture is the other project's */
    E.mk_r = E.mk_i = -1, E.mk_held = 0;
    tx_close(NULL, NULL);
    snprintf(E.dir, sizeof E.dir, "%s", dir);
    media_forget();
    tl_undo_clear();
    char p[4200];
    edit_file(p, sizeof p);
    if (!*E.dir || !tl_load(p))
        tl_clear();
    /* the sizes of what's on the timeline (for the canvas) */
    char seen[64][256];
    int ns = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++) {
            int known = 0;
            for (int k = 0; k < ns && !known; k++)
                known = !strcmp(seen[k], TL.rows[r].clips[i].file);
            if (known || ns >= 64)
                continue;
            snprintf(seen[ns++], sizeof seen[0], "%s", TL.rows[r].clips[i].file);
            char path[4400];
            snprintf(path, sizeof path, "%s/%s", E.dir, TL.rows[r].clips[i].file);
            if (!tl_is_text(&TL.rows[r].clips[i]))
                media_probe(E.a, path, sizes_known, NULL);
        }
    E.playhead = 0, E.scroll = 0, E.fitted = 0, E.have = 0;
    const char *slash = strrchr(E.dir, '/');
    sx_label_set(E.proj, *E.dir ? (slash ? slash + 1 : E.dir) : _("none yet"));
    list_files();
    changed();
}

/* ---- the export ---- */
static char EXPORT_OUT[4400];

static void export_progress(double part, void *d)
{
    (void) d;
    char t[96];
    snprintf(t, sizeof t, _("Exporting… %d %%"), (int) (part * 100));
    edit_say(t);
}

static void export_done(int ok, const char *why, void *d)
{
    (void) d;
    char t[4600];
    const char *slash = strrchr(EXPORT_OUT, '/');
    if (ok)
        snprintf(t, sizeof t, _("Exported: %s"), slash ? slash + 1 : EXPORT_OUT);
    else
        snprintf(t, sizeof t, _("Not exported: %s"), why);
    edit_say(t);
    sx_button_set_text(E.b_export, _("Export"));
    play_ui();
    list_files();
}

/* the export's window: every export asks its format, size and name (the last ones chosen first) */
static struct {
    SxWindow *w;
    SxWidget *lab_f, *fmt, *lab_s, *size, *lab_n, *name, *loud, *status, *b_cancel, *b_go;
    int fmts[N_EX], nf;
    const char *items[N_EX];
} X;

static const int HEIGHTS[3] = { 0, 1080, 720 };

static int has_picture(void)
{
    for (int r = 0; r < TL.n_rows; r++)
        if (TL.rows[r].kind == ROW_VIDEO && TL.rows[r].on && TL.rows[r].n)
            return 1;
    return 0;
}

static int x_fmt(void)
{
    int i = sx_dropdown_get(X.fmt);
    return i >= 0 && i < X.nf ? X.fmts[i] : -1;
}

static void x_close(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (X.w)
        sx_window_close(X.w);
}

static void x_go(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int f = x_fmt();
    char name[256];
    snprintf(name, sizeof name, "%s", sx_entry_get(X.name));
    sx_trim(name);
    if (f < 0)
        return;
    if (!*name || *name == '.' || strchr(name, '/')) {
        sx_label_set(X.status, _("A name, without / and not starting with a dot."));
        sx_window_relayout(X.w);
        return;
    }
    snprintf(EXPORT_OUT, sizeof EXPORT_OUT, "%s/%s.%s", E.dir, name, export_ext(f));
    struct stat st;
    if (stat(EXPORT_OUT, &st) == 0) {
        sx_label_set(X.status, _("There's a file of that name already."));
        sx_window_relayout(X.w);
        return;
    }
    ExportOpts o = { .fmt = f, .height = export_is_video(f) ? HEIGHTS[sx_dropdown_get(X.size)] : 0,
                     .loud = sx_check_get(X.loud) };
    sx_setting_put("media", "export-loud", o.loud ? "1" : "0");
    /* chosen first next time: the video's and the sound's apart */
    sx_setting_put("media", export_is_video(f) ? "export-video" : "export-sound", export_key(f));
    if (export_is_video(f)) {
        char h[16];
        snprintf(h, sizeof h, "%d", o.height);
        sx_setting_put("media", "export-height", h);
    }
    sx_settings_save(E.a, "media");
    if (!render_export(E.a, E.dir, EXPORT_OUT, &o, export_progress, export_done, NULL)) {
        sx_label_set(X.status, _("The export didn't start."));
        sx_window_relayout(X.w);
        return;
    }
    sx_window_close(X.w);
    sx_button_set_text(E.b_export, _("Stop export"));
    export_progress(0, NULL);
}

static void x_fmt_changed(SxWidget *w, void *d)
{
    (void) w, (void) d;
    int v = x_fmt() >= 0 && export_is_video(x_fmt());
    sx_widget_show(X.lab_s, v);
    sx_widget_show(X.size, v);
    sx_window_relayout(X.w);
}

static void x_paint(SxWindow *w, SxCanvas *c, void *d)
{
    (void) d;
    sx_fill(c, &w->app->theme.bg, 0, 0, w->w, w->h);
}

static void x_layout(SxWindow *w, void *d)
{
    (void) d;
    if (!X.b_go)
        return;
    int pad = px(12), gap = pad / 2, ch = sx_control_height(E.a), bw, bh, lw = 0;
    SxWidget *labs[] = { X.lab_f, X.lab_s, X.lab_n };
    for (int i = 0; i < 3; i++)
        lw = wof(labs[i]) > lw ? wof(labs[i]) : lw;
    int fx = pad + lw + pad, fw = w->w - fx - pad, y = pad;
    SxWidget *rows[3][2] = { { X.lab_f, X.fmt }, { X.lab_s, X.size }, { X.lab_n, X.name } };
    for (int i = 0; i < 3; i++) {
        if (!rows[i][1]->visible)
            continue;
        sx_widget_size(rows[i][0], &bw, &bh);
        sx_widget_place(rows[i][0], pad, y + (ch - bh) / 2, bw, bh);
        sx_widget_place(rows[i][1], fx, y, fw, ch);
        y += ch + gap;
    }
    sx_widget_size(X.loud, &bw, &bh);
    sx_widget_place(X.loud, fx, y + (ch - bh) / 2, fw, bh);
    y += ch + gap;
    sx_widget_size(X.status, &bw, &bh);
    sx_widget_place(X.status, fx, y, fw, bh);
    int by = w->h - pad - ch, gw = wof(X.b_go), cw = wof(X.b_cancel);
    sx_widget_place(X.b_go, w->w - pad - gw, by, gw, ch);
    sx_widget_place(X.b_cancel, w->w - pad - gw - gap - cw, by, cw, ch);
}

static void x_gone(SxWindow *w, void *d)
{
    (void) w, (void) d;
    memset(&X, 0, sizeof X);            /* its widgets went with it */
}

static int x_key(SxWindow *w, KeySym ks, unsigned state, void *d)
{
    (void) w, (void) state, (void) d;
    if (ks == XK_Escape) {
        x_close(NULL, NULL);
        return 1;
    }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        x_go(NULL, NULL);
        return 1;
    }
    return 0;
}

static void on_export(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (render_exporting()) {
        render_export_stop();
        return;
    }
    if (!*E.dir || !TL.n_rows)
        return;
    if (X.w) {
        sx_window_present(X.w);
        return;
    }
    /* the formats: a video's first (when a picture row is on), then the sound's; only what this
     * ffmpeg can make */
    int pic = has_picture();
    const char *want = sx_setting_get("media", pic ? "export-video" : "export-sound");
    char keep[32] = "";
    if (want)
        snprintf(keep, sizeof keep, "%s", want);
    X.nf = 0;
    int sel = 0;
    for (int f = 0; f < N_EX; f++) {
        if ((export_is_video(f) && !pic) || !export_works(f))
            continue;
        if (!strcmp(keep, export_key(f)))
            sel = X.nf;
        X.fmts[X.nf] = f;
        X.items[X.nf++] = export_name(f);
    }
    if (!X.nf) {
        edit_say(_("This ffmpeg can't make any of the export's formats."));
        return;
    }
    X.w = sx_window_new(E.a, _("Export"), 560, 300, 440, 260, x_paint, NULL, NULL);   /* layout: once its widgets are */
    if (!X.w)
        return;
    X.w->on_destroy = x_gone;
    X.w->on_key = x_key;
    X.lab_f = sx_label_new(X.w, _("Format"), SX_LABEL_NORMAL);
    X.fmt = sx_dropdown_new(X.w, X.items, X.nf, sel);
    sx_widget_on_change(X.fmt, x_fmt_changed, NULL);
    X.lab_s = sx_label_new(X.w, _("Size"), SX_LABEL_NORMAL);
    static const char *sizes[3];
    static char full[64];
    int cw = 0, chh = 0;
    render_canvas(E.dir, &cw, &chh);
    if (TL.format == FMT_AS_RECORDED)
        snprintf(full, sizeof full, _("As recorded (%d × %d)"), cw, chh);
    else
        snprintf(full, sizeof full, "%d × %d", cw, chh);
    sizes[0] = full, sizes[1] = "1080p", sizes[2] = "720p";
    int h = sx_setting_int("media", "export-height", 0, 0, 10000), si = h == 1080 ? 1 : h == 720 ? 2 : 0;
    X.size = sx_dropdown_new(X.w, sizes, 3, si);
    X.lab_n = sx_label_new(X.w, _("Name"), SX_LABEL_NORMAL);
    /* the next free "Export N", whatever its kind */
    char name[64] = "";
    struct stat st;
    for (int i = 1; i < 100000 && !*name; i++) {
        int taken = 0;
        for (int f = 0; f < N_EX && !taken; f++) {
            char p[4400];
            snprintf(p, sizeof p, "%s/%s %d.%s", E.dir, _("Export"), i, export_ext(f));
            taken = stat(p, &st) == 0;
        }
        if (!taken)
            snprintf(name, sizeof name, "%s %d", _("Export"), i);
    }
    X.name = sx_entry_new(X.w, name, NULL);
    X.loud = sx_check_new(X.w, _("Even loudness (-14 LUFS, like YouTube)"),
                          sx_setting_int("media", "export-loud", 0, 0, 1));
    X.status = sx_label_new(X.w, "", SX_LABEL_DIM);
    X.b_cancel = sx_button_new(X.w, _("Cancel"), SX_BUTTON_NORMAL);
    sx_widget_on_change(X.b_cancel, x_close, NULL);
    X.b_go = sx_button_new(X.w, _("Export"), SX_BUTTON_ACCENT);
    sx_widget_on_change(X.b_go, x_go, NULL);
    X.w->layout = x_layout;
    x_fmt_changed(NULL, NULL);
}

/* ---- keys ---- */
int edit_key(KeySym ks, unsigned state)
{
    if (!E.shown)
        return 0;
    int ctrl = state & ControlMask, shift = state & ShiftMask;
    if (render_playing() && ks != XK_space && ks != XK_Escape)
        return 0;
    switch (ks) {
    case XK_space:
        play_toggle();
        return 1;
    case XK_Escape:
        if (render_playing())
            play_toggle();
        else if (E.mk_r >= 0)
            mask_end();
        else if (E.razor)
            razor(0);
        return 1;
    case XK_c:
    case XK_C:
        if (ctrl)
            do_copy();
        else
            razor(1);
        return 1;
    case XK_v:
    case XK_V:
        if (ctrl)
            do_paste();
        else
            razor(0);
        return 1;
    case XK_Shift_L:
    case XK_Shift_R:                    /* the razor's line over every row, or back */
        if (E.razor)
            sx_widget_redraw(&E.tl->base);
        return 0;
    case XK_Up:
    case XK_Down:
        if (ctrl)
            return 0;
        gain_step(ks == XK_Up ? (shift ? 6 : 1) : (shift ? -6 : -1));
        return 1;
    case XK_s:
    case XK_S:
        if (ctrl)
            return 0;
        do_cut(shift);
        return 1;
    case XK_Delete:
    case XK_KP_Delete:
        do_delete();
        return 1;
    case XK_z:
    case XK_Z:
        if (!ctrl)
            return 0;
        if (shift ? tl_redo() : tl_undo())
            undone();
        return 1;
    case XK_y:
        if (!ctrl)
            return 0;
        if (tl_redo())
            undone();
        return 1;
    case XK_Home:
        on_start(NULL, NULL);
        return 1;
    case XK_End:
        on_end(NULL, NULL);
        return 1;
    case XK_Left:
    case XK_Right:
        set_playhead(E.playhead + (ks == XK_Left ? -1 : 1) * (shift ? 1.0 : 1.0 / 30), 1);
        keep_visible();
        return 1;
    case XK_plus:
    case XK_KP_Add:
    case XK_equal:
        zoom(1.5);
        return 1;
    case XK_minus:
    case XK_KP_Subtract:
        zoom(1 / 1.5);
        return 1;
    }
    return 0;
}

/* ---- the tab ---- */
static SxWidget **ALL;
static int N_ALL;

static SxWidget *keep(SxWidget *w)
{
    SxWidget **n = realloc(ALL, sizeof *n * (size_t) (N_ALL + 1));
    if (n) {
        ALL = n;
        ALL[N_ALL++] = w;
    }
    return w;
}

static SxWidget *button(const char *text, SxCallback cb, void *data, const char *tip)
{
    SxWidget *b = keep(sx_button_new(E.win, text, SX_BUTTON_NORMAL));
    sx_widget_on_change(b, cb, data);
    if (tip)
        sx_widget_tip(b, tip);
    return b;
}

static void media_came(void *data)
{
    (void) data;
    if (E.shown)
        sx_widget_redraw(&E.tl->base);  /* a waveform or pictures are there now */
}

void edit_init(SxApp *app, SxWindow *win)
{
    E.a = app, E.win = win;
    tl_clear();
    text_init(app);
    E.lab_rec = keep(sx_label_new(win, _("Recordings"), SX_LABEL_HEADING));
    E.list = keep(sx_list_new(win, NULL, 0, -1));
    sx_list_on_activate(E.list, on_activate, NULL);
    sx_list_on_menu(E.list, on_list_menu, NULL);
    E.b_add = button(_("Add"), on_add, NULL, _("At the end of the timeline, each track on its row"));
    E.b_import = button(_("Import…"), on_import, NULL, _("A video, sound or picture from disk, copied into the project"));
    E.proj = keep(sx_label_new(win, "", SX_LABEL_BOLD));
    if (!E.side_w)
        edit_set_sizes(0, 0);
    E.grip_w = keep(sx_grip_new(win, 1));   /* (before the preview and the timeline: their pointers last) */
    sx_grip_on_drag(E.grip_w, grip_drag, NULL);
    sx_grip_on_double(E.grip_w, grip_double, NULL);
    sx_widget_tip(E.grip_w, _("Drag: wider or narrower. Double click: as it was"));
    E.grip_h = keep(sx_grip_new(win, 0));
    sx_grip_on_drag(E.grip_h, grip_drag, &E);
    sx_grip_on_double(E.grip_h, grip_double, &E);
    sx_widget_tip(E.grip_h, _("Drag: more room for the preview or the timeline. Double click: as it was"));
    E.pv = calloc(1, sizeof *E.pv);
    E.pv->base.cls = &PREVIEW;
    sx_window_add(win, &E.pv->base);
    keep(&E.pv->base);
    E.b_start = button("⏮", on_start, NULL, _("To the start (Home)"));
    E.b_play = button(_("■ Stop"), on_play, NULL, _("Play from the playhead (Space)"));
    E.b_end = button("⏭", on_end, NULL, _("To the end (End)"));
    E.time = keep(sx_label_new(win, "00:00:00.00 / 00:00:00.00", SX_LABEL_NORMAL));
    /* icons only; cutting at the playhead and Delete have their keys, the Edit menu and the right click */
    E.b_razor = button(_("Razor"), on_razor, NULL, NULL);
    sx_button_set_icon(E.b_razor, "slynx-razor",
                       _("Razor: click a clip to cut it there, only its row; Shift: every row (C; V: back)"));
    E.b_undo = button(_("Undo"), on_undo, NULL, NULL);
    sx_button_set_icon(E.b_undo, "edit-undo", _("Undo (Ctrl+Z)"));
    E.b_redo = button(_("Redo"), on_redo, NULL, NULL);
    sx_button_set_icon(E.b_redo, "edit-redo", _("Redo (Ctrl+Shift+Z)"));
    E.b_zout = button("−", on_zout, NULL, _("Zoom out (−)"));
    E.b_zin = button("+", on_zin, NULL, _("Zoom in (+)"));
    E.lab_fmt = keep(sx_label_new(win, _("Format"), SX_LABEL_NORMAL));
    static const char *fmts[N_FMT];
    for (int i = 0; i < N_FMT; i++)
        fmts[i] = tl_format_name(i);
    E.fmt = keep(sx_dropdown_new(win, fmts, N_FMT, 0));
    sx_widget_on_change(E.fmt, on_format, NULL);
    sx_widget_tip(E.fmt, _("The finished picture's shape; place each picture in the preview: drag it, the wheel "
                           "makes it bigger or smaller, a double click puts it back (Shift: its whole row)"));
    E.b_export = keep(sx_button_new(win, _("Stop export"), SX_BUTTON_ACCENT));   /* its widest */
    sx_widget_on_change(E.b_export, on_export, NULL);
    sx_widget_tip(E.b_export, _("The finished video or sound into the project: its format, size and name first"));
    E.tl = calloc(1, sizeof *E.tl);
    E.tl->base.cls = &TIMELINE;
    sx_window_add(win, &E.tl->base);
    keep(&E.tl->base);
    media_on_changed(media_came, NULL);
    sx_button_set_text(E.b_play, _("▶ Play"));
    sx_button_set_text(E.b_export, _("Export"));
    edit_show(0);
}

void edit_show(int on)
{
    E.shown = on;
    for (int i = 0; i < N_ALL; i++)
        sx_widget_show(ALL[i], on);
    if (!on)
        render_stop();
    if (on) {
        play_ui();
        ask_still();
    }
}

static int wof(SxWidget *w)
{
    int bw, bh;
    sx_widget_size(w, &bw, &bh);
    return bw;
}

/* ---- the sizes dragged ---- */
void edit_sizes(int *side, int *part)
{
    *side = E.side_w, *part = E.pv_part;
}

void edit_set_sizes(int side, int part)
{
    E.side_w = side > 0 && side < 10000 ? side : SIDE_W;
    E.pv_part = part > 0 && part < 1000 ? part : PV_PART;
}

static int between(int v, int lo, int hi)
{
    return v > hi ? hi : v < lo ? lo : v;
}

static void sized(void)                 /* dragged, or put back: the picture at its new size, kept */
{
    sx_window_relayout(E.win);
    ask_still();
    main_state_save();
}

/* a grip dragged: data NULL the recordings' width, else the preview's height */
static void grip_drag(SxWidget *w, int moved, int phase, void *data)
{
    (void) w;
    if (phase == SX_GRIP_START) {
        E.grip_from = data ? E.lay_pvh : E.lay_w;
        return;
    }
    if (phase == SX_GRIP_DONE) {        /* as far as it went (not as far as the mouse) */
        if (data)
            E.pv_part = between((int) lround(1000.0 * E.lay_pvh / E.lay_h), 1, 999);
        else
            E.side_w = (int) lround(E.lay_w / E.a->scale);
        sized();
        return;
    }
    int to = E.grip_from + moved;
    if (data)
        E.pv_part = between((int) lround(1000.0 * to / E.lay_h), 1, 999);
    else
        E.side_w = (int) lround((to > 1 ? to : 1) / E.a->scale);
    sx_window_relayout(E.win);
}

static void grip_double(SxWidget *w, void *data)    /* as it comes */
{
    (void) w;
    if (data)
        E.pv_part = PV_PART;
    else
        E.side_w = SIDE_W;
    sized();
}

void edit_layout(int x, int y, int w, int h)
{
    int pad = px(12), gap = pad / 2, ch = sx_control_height(E.a), bw, bh;
    /* the recordings' width: both buttons under them fit, and the row under the preview */
    int bottom = y + h, half = wof(E.b_add) > wof(E.b_import) ? wof(E.b_add) : wof(E.b_import);
    int row = wof(E.b_start) + wof(E.b_play) + wof(E.b_end) + wof(E.time) + wof(E.lab_fmt) + px(190) + wof(E.b_export) +
              4 * pad;
    int lo = 2 * half + gap, hi = w - pad - row;
    int lw = between(px(E.side_w), lo < px(SIDE_W) ? lo : px(SIDE_W), hi > px(SIDE_W) ? hi : px(SIDE_W));
    sx_widget_size(E.lab_rec, &bw, &bh);
    /* the preview's height: two rows of the list beside it, two of the timeline under it */
    int dflt = h * PV_PART / 1000;
    lo = bh + gap + 2 * ch + gap + ch, hi = h - (2 * gap + 2 * ch + pad) - px(RULER_H + VROW_H + AROW_H);
    int pvh = between(h * E.pv_part / 1000, lo < dflt ? lo : dflt, hi > dflt ? hi : dflt);
    E.lay_w = lw, E.lay_pvh = pvh, E.lay_h = h > 0 ? h : 1;
    int thick = px(8);
    sx_widget_place(E.grip_w, x + lw + (pad - thick) / 2, y, thick, pvh);
    /* the left: the recordings */
    sx_widget_place(E.lab_rec, x, y, lw, bh);
    int ly = y + bh + gap, list_h = y + pvh - ch - gap - ly;     /* the list, Add under it */
    sx_widget_place(E.list, x, ly, lw, list_h > ch ? list_h : ch);
    sx_widget_place(E.b_add, x, y + pvh - ch, (lw - gap) / 2, ch);
    sx_widget_place(E.b_import, x + (lw - gap) / 2 + gap, y + pvh - ch, lw - (lw - gap) / 2 - gap, ch);
    /* the preview: right of the list, 45 % of the height */
    int rx = x + lw + pad, rw = w - lw - pad;
    sx_widget_place(&E.pv->base, rx, y, rw, pvh);
    /* the project, under the Add button */
    int py = y + pvh + gap;
    sx_widget_size(E.proj, &bw, &bh);
    sx_widget_place(E.proj, x, py + (ch - bh) / 2, lw, bh);
    /* under the preview: ⏮ ▶ ⏭, the time; Export at the right */
    int bx = rx;
    SxWidget *left[] = { E.b_start, E.b_play, E.b_end };
    for (int i = 0; i < 3; i++) {
        int b = wof(left[i]);
        sx_widget_place(left[i], bx, py, b, ch);
        bx += b + gap / 2;
    }
    bx += gap;
    sx_widget_size(E.time, &bw, &bh);
    sx_widget_place(E.time, bx, py + (ch - bh) / 2, bw, bh);
    int exw = wof(E.b_export);
    sx_widget_place(E.b_export, x + w - exw, py, exw, ch);
    int fw = px(190);
    sx_widget_place(E.fmt, x + w - exw - pad - fw, py, fw, ch);
    sx_widget_size(E.lab_fmt, &bw, &bh);
    sx_widget_place(E.lab_fmt, x + w - exw - pad - fw - gap - bw, py + (ch - bh) / 2, bw, bh);
    /* the tools: the razor, undo, redo, zoom */
    int cy = py + ch + gap;
    bx = x;
    SxWidget *ed[] = { E.b_razor, E.b_undo, E.b_redo, E.b_zout, E.b_zin };
    for (int i = 0; i < 5; i++) {
        int b = wof(ed[i]);
        sx_widget_place(ed[i], bx, cy, b, ch);
        bx += b + (i == 0 || i == 2 ? pad : gap / 2);
    }
    /* the timeline: the rest */
    int ty = cy + ch + pad;
    sx_widget_place(E.grip_h, x, ty - (pad + thick) / 2, w, thick);
    sx_widget_place(&E.tl->base, x, ty, w, bottom - ty > px(80) ? bottom - ty : px(80));
    if (!E.fitted)
        fit();
}

/* the menu's commands (main.c): what the buttons and keys do */
void edit_command(const char *what)
{
    if (!E.shown || (render_playing() && strcmp(what, "play")))
        return;
    if (!strcmp(what, "undo"))
        on_undo(NULL, NULL);
    else if (!strcmp(what, "redo"))
        on_redo(NULL, NULL);
    else if (!strcmp(what, "add"))
        on_add(NULL, NULL);
    else if (!strcmp(what, "import"))
        main_import();
    else if (!strcmp(what, "razor"))
        razor(!E.razor);
    else if (!strcmp(what, "cut"))
        do_cut(0);
    else if (!strcmp(what, "cut-row"))
        do_cut(1);
    else if (!strcmp(what, "delete"))
        do_delete();
    else if (!strcmp(what, "copy"))
        do_copy();
    else if (!strcmp(what, "paste"))
        do_paste();
    else if (!strcmp(what, "blend-start") || !strcmp(what, "blend-end")) {
        if (tl_blend_selected(what[6] == 'e', 0)) {
            tl_snap();
            tl_blend_selected(what[6] == 'e', 1);
            changed();
        }
    } else if (!strncmp(what, "blend:", 6)) {   /* the one clicked: what it goes through, or away */
        if (E.menu_br >= 0 && E.menu_br < TL.n_rows && E.menu_bi < TL.rows[E.menu_br].n) {
            Row *w = &TL.rows[E.menu_br];
            tl_snap();
            if (what[6] == 'x')
                tl_blend_set(w, E.menu_bi, E.menu_be, 0), *tl_blend_how(w, E.menu_bi, E.menu_be) = HOW_CLEAR;
            else
                *tl_blend_how(w, E.menu_bi, E.menu_be) = what[6] == 'b' ? HOW_BLACK : what[6] == 'w' ? HOW_WHITE
                                                                                                    : HOW_CLEAR;
            E.bl_hot = 0;
            changed();
        }
    } else if (!strcmp(what, "turn-left") || !strcmp(what, "turn-right"))
        pv_quarter(what[5] == 'l' ? -90 : 90);
    else if (!strcmp(what, "text-add"))
        text_add();
    else if (!strcmp(what, "mask-add") && maskable()) {
        int fr = -1, fi = -1;
        tl_snap();
        for (int r = 0; r < TL.n_rows; r++)
            for (int i = 0; TL.rows[r].kind == ROW_VIDEO && i < TL.rows[r].n; i++) {
                Clip *c = &TL.rows[r].clips[i];
                if (!c->sel || c->mask)
                    continue;
                c->mask = MASK_RECT, c->n_mask = 0, c->mask_at = (MaskAt) { 0, 0.5, 0.5, 0.5, 0.5 };
                if (fr < 0)
                    fr = r, fi = i;
            }
        mask_edit(fr, fi, TL.rows[fr].clips[fi].at);
        changed();
    } else if (!strncmp(what, "mask-", 5) || !strncmp(what, "mkey-", 5)) {
        if (E.mm_r < 0 || E.mm_r >= TL.n_rows || E.mm_i >= TL.rows[E.mm_r].n || !TL.rows[E.mm_r].clips[E.mm_i].mask)
            return;
        Clip *c = &TL.rows[E.mm_r].clips[E.mm_i];
        if (!strcmp(what, "mkey-edit") && E.mv_k < c->n_mask) {
            mask_edit(E.mm_r, E.mm_i, c->at);
            set_playhead(c->at + c->mask_keys[E.mv_k].t, 1);
        } else if (strcmp(what, "mkey-edit")) {
            tl_snap();
            if (!strcmp(what, "mkey-delete"))
                tl_mask_remove(c, E.mv_k);
            else if (!strcmp(what, "mask-remove"))
                c->mask = MASK_NONE, c->n_mask = 0;
            else
                c->mask = !strcmp(what, "mask-ellipse") ? MASK_ELLIPSE : MASK_RECT;
            changed();
        }
    } else if (!strcmp(what, "key-edit") || !strcmp(what, "key-delete")) {
        if (E.mv_r >= 0 && E.mv_r < TL.n_rows && E.mv_i < TL.rows[E.mv_r].n && E.mv_k < TL.rows[E.mv_r].clips[E.mv_i].n_moves) {
            Clip *c = &TL.rows[E.mv_r].clips[E.mv_i];
            if (what[4] == 'd') {
                tl_snap();
                tl_move_remove(c, E.mv_k);
                changed();
            } else {                    /* the playhead there: what's changed in the preview is this key */
                tl_select_none();
                c->sel = 1;
                set_playhead(c->at + c->moves[E.mv_k].t, 1);
                edit_say(_("Move, size or turn it in the preview: this key keeps it."));
            }
        }
    } else if (!strcmp(what, "tone"))
        tone_open(E.menu_r);
    else if (!strcmp(what, "clean"))
        clean_open(E.menu_r);
    else if (!strcmp(what, "louder"))
        gain_step(1);
    else if (!strcmp(what, "quieter"))
        gain_step(-1);
    else if (!strcmp(what, "new-video"))
        new_row(ROW_VIDEO);
    else if (!strcmp(what, "new-sound"))
        new_row(ROW_AUDIO);
    else if (!strcmp(what, "remove-row")) {
        if (E.menu_r >= 0 && E.menu_r < TL.n_rows && !TL.rows[E.menu_r].n) {
            tl_snap();
            tl_remove_row(E.menu_r);
            E.menu_r = E.pv_r = E.pv_i = E.hov_r = -1;
            changed();
        }
    }
    else if (!strcmp(what, "normal"))
        razor(0);
    else if (!strcmp(what, "razor-on"))
        razor(1);
    else if (!strcmp(what, "zoom-in"))
        zoom(1.5);
    else if (!strcmp(what, "zoom-out"))
        zoom(1 / 1.5);
    else if (!strcmp(what, "reset-view")) {     /* all of the timeline from its start, the sizes as they come */
        E.vscroll = 0;
        edit_set_sizes(0, 0);
        sized();
        fit();
        sx_widget_redraw(&E.tl->base);
    } else if (!strcmp(what, "export"))
        on_export(NULL, NULL);
    else if (!strcmp(what, "play"))
        play_toggle();
}

int edit_razor_on(void)
{
    return E.razor;
}

/* the project's folder was renamed: the same project, under its new name */
void edit_moved(const char *dir)
{
    if (!*E.dir)
        return;
    snprintf(E.dir, sizeof E.dir, "%s", dir);
    const char *slash = strrchr(E.dir, '/');
    sx_label_set(E.proj, slash ? slash + 1 : E.dir);
    sx_widget_redraw(&E.tl->base);
}
