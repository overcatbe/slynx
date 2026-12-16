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
 *   right click        a menu: Normal (the arrow), Razor, Copy, Paste, Fade in / out (black,
 *                      white), Blend into the next, Delete (the chosen clips stay chosen)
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
 * edge is cut off), a double click puts it back; Shift: every clip of that row. Not placed by hand: the camera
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
    SxWidget *b_razor, *b_cut, *b_del, *b_undo, *b_redo, *b_zin, *b_zout;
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
    double pv_ax, pv_ay, pv_bw0, pv_bh0;  /* a resize: the corner that stays, the held one's size then */
    double pv_click, pv_wheel;          /* when last clicked, wheeled (one undo step for a run) */
} E = { .still_timer = -1, .play_timer = -1, .pps = 40, .hov_x = -1, .hov_r = -1, .pv_r = -1, .pv_i = -1, .menu_r = -1, .vol_r = -1 };


static void changed(void);
static void ask_still(void);
static unsigned modifiers(void);
static int clip_box(int r, int i, double *x, double *y, double *w, double *h);
static void save(void);
static int wof(SxWidget *w);

void edit_say(const char *t);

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
static int row_h(int r)
{
    return px(TL.rows[r].kind == ROW_VIDEO ? VROW_H : AROW_H);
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
    *y = wd->y + row_y(r) + px(3);
    *h = row_h(r) - px(6);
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

/* a clip's fades (a corner in black or white) and its blend into the next (a cross over the cut) */
static void draw_fx(SxCanvas *cv, const Row *w, int i, int x, int cy, int ch)
{
    SxTheme *t = &E.a->theme;
    const Clip *c = &w->clips[i];
    XftColor black, white;
    sx_color_mix(E.a, &t->bg, &t->fg, 5, &black);
    sx_color_mix(E.a, &t->bg, &t->fg, 92, &white);
    int len = (int) lround(tl_clip_len(c) * E.pps);
    if (c->fade_in > 0) {
        int f = (int) lround(c->fade_in * E.pps);
        sx_triangle(cv, c->in_white ? &white : &black, x, cy, x + f, cy, x, cy + ch);
    }
    if (c->fade_out > 0) {
        int f = (int) lround(c->fade_out * E.pps), xe = x + len;
        sx_triangle(cv, c->out_white ? &white : &black, xe, cy, xe - f, cy, xe, cy + ch);
    }
}

static void draw_blend(SxCanvas *cv, int r, int i)     /* over both clips: after they're painted */
{
    const Row *w = &TL.rows[r];
    double h = render_blend_half(E.dir, w, i);
    if (h <= 0)
        return;
    int x, cy, cw, ch;
    clip_rect(r, &w->clips[i], &x, &cy, &cw, &ch);
    int xc = x + cw, hw = (int) lround(h * E.pps);
    hw = hw < px(3) ? px(3) : hw;
    sx_line(cv, &E.a->theme.fg, xc - hw, cy, xc + hw, cy + ch, px(2));
    sx_line(cv, &E.a->theme.fg, xc - hw, cy + ch, xc + hw, cy, px(2));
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
        int bx = wd->x + px(8), by = y + (h - px(16)) / 2, bs = px(16);
        sx_rrect_border(cv, w->on ? &t->accent : &t->surface, &t->border, bx, by, bs, bs, px(3), 1);
        if (w->on)
            sx_line(cv, &t->accent_text, bx + bs * 0.25, by + bs * 0.5, bx + bs * 0.45, by + bs * 0.72, px(2)),
            sx_line(cv, &t->accent_text, bx + bs * 0.45, by + bs * 0.72, bx + bs * 0.78, by + bs * 0.3, px(2));
        char name[128];
        sx_text_fit(E.a, E.a->font, w->name, hw - px(40), name, sizeof name);
        sx_text(cv, E.a->font, w->on ? &t->fg : &t->disabled, bx + bs + px(8),
                w->kind == ROW_AUDIO ? y + px(6) : y + (h - sx_font_height(E.a->font)) / 2, name);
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
            draw_fx(cv, w, i, x, cy, ch);
            draw_line(cv, w->kind, c, x, cy, ch);
        }
        for (int i = 0; i < w->n; i++)
            draw_blend(cv, r, i);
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
        }
        else
            tl_menu();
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
    if (hit_clip(x, y, &r, &i) && line_press(wd, r, i, x, y))
        return;                         /* its line: a point added, held, or (twice) away */
    if (hit_clip(x, y, &r, &i)) {
        Clip *c = &TL.rows[r].clips[i];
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
    sx_widget_disable(E.b_del, !tl_selected());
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
    if ((E.drag == 2 || E.drag == 3 || E.drag == 6) && E.moved)
        changed();
    if (E.drag == 5 && E.moved)         /* the volume: saved (the picture doesn't change) */
        save();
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

static void pv_paint(SxWidget *wd, SxCanvas *cv)
{
    SxTheme *t = &E.a->theme;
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
        if (E.pv_r >= 0 && E.pv_r < TL.n_rows && E.pv_i >= 0 && E.pv_i < TL.rows[E.pv_r].n &&
            (E.win->hover == wd || E.pv_drag) && clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh)) {
            int x0 = (int) bx, y0 = (int) by, x1 = (int) (bx + bw), y1 = (int) (by + bh), lw = px(2);
            sx_canvas_clip(cv, wd->x, wd->y, wd->w, wd->h);
            sx_fill(cv, &t->accent, x0, y0, x1 - x0, lw);
            sx_fill(cv, &t->accent, x0, y1 - lw, x1 - x0, lw);
            sx_fill(cv, &t->accent, x0, y0, lw, y1 - y0);
            sx_fill(cv, &t->accent, x1 - lw, y0, lw, y1 - y0);
            int hs = px(HANDLE);        /* the corners: drag one to resize */
            sx_fill(cv, &t->accent, x0, y0, hs, hs);
            sx_fill(cv, &t->accent, x1 - hs, y0, hs, hs);
            sx_fill(cv, &t->accent, x0, y1 - hs, hs, hs);
            sx_fill(cv, &t->accent, x1 - hs, y1 - hs, hs, hs);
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
    const Clip *c = &TL.rows[r].clips[i];
    src_size(c, &sw, &sh);
    tl_place(r, c, sw, sh, fw, fh, x, y, w, h);
    *x += fx, *y += fy;
    return 1;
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
            double bx, by, bw, bh;
            if (clip_box(r, i, &bx, &by, &bw, &bh) && x >= bx && x < bx + bw && y >= by && y < by + bh) {
                *rr = r, *ii = i;
                return 1;
            }
        }
    }
    return 0;
}

/* the clips a move or the wheel works on: that one, or (Shift) its whole row */
static int pv_takes(int i)
{
    return E.pv_shift || i == E.pv_i;
}

static void pv_fix(void)                /* those placed where they're shown now */
{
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
static int pv_corner(int x, int y)
{
    double bx, by, bw, bh;
    if (E.pv_r < 0 || E.pv_r >= TL.n_rows || E.pv_i < 0 || E.pv_i >= TL.rows[E.pv_r].n ||
        !clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh))
        return -1;
    int hs = px(HANDLE) + px(4);        /* a little more than it looks */
    for (int k = 0; k < 4; k++) {
        double cx = k & 1 ? bx + bw : bx, cy = k & 2 ? by + bh : by;
        if (fabs(x - cx) <= hs && fabs(y - cy) <= hs)
            return k;
    }
    return -1;
}

static void pv_press(SxWidget *wd, int x, int y, int button)
{
    if (button != 1 || render_playing())
        return;
    int r, i;
    E.pv_drag = 0;
    int k = pv_corner(wd->x + x, wd->y + y);
    if (k >= 0) {                       /* a corner: resize, the opposite corner stays */
        double bx, by, bw, bh;
        clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh);
        E.pv_ax = k & 1 ? bx : bx + bw, E.pv_ay = k & 2 ? by : by + bh;
        E.pv_bw0 = bw, E.pv_bh0 = bh;
        E.pv_shift = (modifiers() & ShiftMask) != 0;
        E.pv_drag = 2, E.pv_moved = 0, E.pv_x0 = x, E.pv_y0 = y;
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
                TL.rows[r].clips[k].placed = 0;
        changed();
        return;
    }
    E.pv_drag = 1, E.pv_moved = 0, E.pv_x0 = x, E.pv_y0 = y;
}

static void pv_drag(SxWidget *wd, int x, int y)
{
    int fx, fy, fw, fh;
    if (!E.pv_drag || E.pv_r < 0 || !frame_rect(&fx, &fy, &fw, &fh))
        return;
    if (!E.pv_moved) {
        if (abs(x - E.pv_x0) + abs(y - E.pv_y0) < px(3))
            return;                     /* a click, not a drag */
        tl_snap();
        pv_fix();
        Row *w = &TL.rows[E.pv_r];
        for (int i = 0; i < w->n; i++)
            E.pv_px0[i] = w->clips[i].px, E.pv_py0[i] = w->clips[i].py, E.pv_s0[i] = w->clips[i].scale;
        E.pv_moved = 1;
    }
    Row *w = &TL.rows[E.pv_r];
    if (E.pv_drag == 2) {               /* resize: everything grows from the corner that stays */
        int ax = wd->x + x, ay = wd->y + y;
        double f = fabs(ax - E.pv_ax) / E.pv_bw0, g = fabs(ay - E.pv_ay) / E.pv_bh0;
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
        sx_widget_redraw(&E.pv->base);
        return;
    }
    Clip *c = &w->clips[E.pv_i];
    double dx = (double) (x - E.pv_x0) / fw, dy = (double) (y - E.pv_y0) / fh;
    /* the one held snaps: its middle to the canvas' middle, its edges to the canvas' edges */
    double bx, by, bw, bh;
    c->px = E.pv_px0[E.pv_i] + dx, c->py = E.pv_py0[E.pv_i] + dy;
    clip_box(E.pv_r, E.pv_i, &bx, &by, &bw, &bh);
    double tx = (double) px(8) / fw, ty = (double) px(8) / fh;
    double l = (bx - fx) / fw, rt = (bx + bw - fx) / fw, t = (by - fy) / fh, b = (by + bh - fy) / fh;
    double mx = (l + rt) / 2, my = (t + b) / 2;
    if (fabs(mx - 0.5) < tx)
        dx += 0.5 - mx;
    else if (fabs(l) < tx)
        dx -= l;
    else if (fabs(rt - 1) < tx)
        dx += 1 - rt;
    if (fabs(my - 0.5) < ty)
        dy += 0.5 - my;
    else if (fabs(t) < ty)
        dy -= t;
    else if (fabs(b - 1) < ty)
        dy += 1 - b;
    for (int i = 0; i < w->n; i++)
        if (pv_takes(i))
            w->clips[i].px = E.pv_px0[i] + dx, w->clips[i].py = E.pv_py0[i] + dy;
    sx_widget_redraw(&E.pv->base);
}

static void pv_release(SxWidget *wd, int x, int y, int inside)
{
    (void) wd, (void) x, (void) y, (void) inside;
    if (E.pv_drag && E.pv_moved)
        changed();
    E.pv_drag = E.pv_moved = 0;
}

static void pv_motion(SxWidget *wd, int x, int y)
{
    if (pv_corner(wd->x + x, wd->y + y) >= 0)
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
    SxWidget *busy[] = { E.b_cut, E.b_del, E.b_undo, E.b_redo, E.b_add, E.b_export };
    /* (while playing: nothing changes under it) */
    for (size_t i = 0; i < sizeof busy / sizeof busy[0]; i++)
        sx_widget_disable(busy[i], p);
    if (!p) {
        sx_widget_disable(E.b_del, !tl_selected());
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

static void on_cut(SxWidget *w, void *d)
{
    (void) w, (void) d;
    do_cut(0);
}

static void on_del(SxWidget *w, void *d)
{
    (void) w, (void) d;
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
    /* fades and blends, on the chosen clips */
    static const char *const FI[] = { "fi:b:0.5", "fi:b:1", "fi:b:2", "", "fi:w:0.5", "fi:w:1", "fi:w:2", "",
                                      "fi:n:0" },
                             *const FO[] = { "fo:b:0.5", "fo:b:1", "fo:b:2", "", "fo:w:0.5", "fo:w:1", "fo:w:2", "",
                                             "fo:n:0" },
                             *const FL[] = { N_("Black 0.5 s"), N_("Black 1 s"), N_("Black 2 s"), "",
                                             N_("White 0.5 s"), N_("White 1 s"), N_("White 2 s"), "", N_("None") };
    static const char *const BL[] = { "bl:0.5", "bl:1", "bl:2", "", "bl:0" },
                             *const BLL[] = { N_("0.5 s"), N_("1 s"), N_("2 s"), "", N_("None") };
    int chosen = tl_selected(), touches = 0;
    for (int r = 0; r < TL.n_rows; r++)
        for (int i = 0; i < TL.rows[r].n; i++)
            touches |= TL.rows[r].clips[i].sel && tl_touches_next(&TL.rows[r], i);
    for (int io = 0; io < 2; io++) {
        SxMenu *sm = sx_menu_new(E.a);
        for (int i = 0; i < 9; i++) {
            if (!*FL[i])
                sx_menu_add_separator(sm);
            else
                sx_menu_add(sm, _(FL[i]), menu_act, (void *) (io ? FO[i] : FI[i]));
        }
        sx_menu_add_sub(m, io ? _("Fade out") : _("Fade in"), sm);
        if (!chosen)
            sx_menu_disable(m, sx_menu_count(m) - 1);
    }
    SxMenu *bm = sx_menu_new(E.a);
    for (int i = 0; i < 5; i++) {
        if (!*BLL[i])
            sx_menu_add_separator(bm);
        else
            sx_menu_add(bm, _(BLL[i]), menu_act, (void *) BL[i]);
    }
    sx_menu_add_sub(m, _("Blend into the next"), bm);
    if (!touches)
        sx_menu_disable(m, sx_menu_count(m) - 1);
    sx_menu_add_separator(m);
    sx_menu_add(m, _("Delete\tDelete"), menu_act, "delete");
    if (!tl_selected())
        sx_menu_disable(m, sx_menu_count(m) - 1);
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

static void clean_open(int r)
{
    if (r < 0 || r >= TL.n_rows || TL.rows[r].kind != ROW_AUDIO)
        return;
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

static void on_undo(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (tl_undo())
        changed();
}

static void on_redo(SxWidget *w, void *d)
{
    (void) w, (void) d;
    if (tl_redo())
        changed();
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
        if (tl_delete_selected())
            changed();
        return 1;
    case XK_z:
    case XK_Z:
        if (!ctrl)
            return 0;
        if (shift ? tl_redo() : tl_undo())
            changed();
        return 1;
    case XK_y:
        if (!ctrl)
            return 0;
        if (tl_redo())
            changed();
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
    E.lab_rec = keep(sx_label_new(win, _("Recordings"), SX_LABEL_HEADING));
    E.list = keep(sx_list_new(win, NULL, 0, -1));
    sx_list_on_activate(E.list, on_activate, NULL);
    E.b_add = button(_("Add"), on_add, NULL, _("At the end of the timeline, each track on its row"));
    E.b_import = button(_("Import…"), on_import, NULL, _("A video or sound file from disk, copied into the project"));
    E.proj = keep(sx_label_new(win, "", SX_LABEL_BOLD));
    E.pv = calloc(1, sizeof *E.pv);
    E.pv->base.cls = &PREVIEW;
    sx_window_add(win, &E.pv->base);
    keep(&E.pv->base);
    E.b_start = button("⏮", on_start, NULL, _("To the start (Home)"));
    E.b_play = button(_("■ Stop"), on_play, NULL, _("Play from the playhead (Space)"));
    E.b_end = button("⏭", on_end, NULL, _("To the end (End)"));
    E.time = keep(sx_label_new(win, "00:00:00.00 / 00:00:00.00", SX_LABEL_NORMAL));
    E.b_razor = button(_("Razor"), on_razor, NULL,
                       _("Click a clip to cut it there, only its row; Shift: every row (C; V: back)"));
    E.b_cut = button(_("Cut"), on_cut, NULL, _("Every row in two at the playhead (S; Shift+S: only the chosen clip's row)"));
    E.b_del = button(_("Delete"), on_del, NULL, _("The chosen clips away, the gap stays (Delete)"));
    E.b_undo = button(_("Undo"), on_undo, NULL, "Ctrl+Z");
    E.b_redo = button(_("Redo"), on_redo, NULL, "Ctrl+Shift+Z");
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

void edit_layout(int x, int y, int w, int h)
{
    int pad = px(12), gap = pad / 2, ch = sx_control_height(E.a), bw, bh;
    /* the left: the recordings */
    int lw = px(240), bottom = y + h, pvh = h * 45 / 100;
    sx_widget_size(E.lab_rec, &bw, &bh);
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
    /* the tools: razor, cut, delete, undo, zoom */
    int cy = py + ch + gap;
    bx = x;
    SxWidget *ed[] = { E.b_razor, E.b_cut, E.b_del, E.b_undo, E.b_redo, E.b_zout, E.b_zin };
    for (int i = 0; i < 7; i++) {
        int b = wof(ed[i]);
        sx_widget_place(ed[i], bx, cy, b, ch);
        bx += b + (i == 2 || i == 4 ? pad : gap / 2);
    }
    /* the timeline: the rest */
    int ty = cy + ch + pad;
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
    else if (!strcmp(what, "razor"))
        razor(!E.razor);
    else if (!strcmp(what, "cut"))
        do_cut(0);
    else if (!strcmp(what, "cut-row"))
        do_cut(1);
    else if (!strcmp(what, "delete"))
        on_del(NULL, NULL);
    else if (!strcmp(what, "copy"))
        do_copy();
    else if (!strcmp(what, "paste"))
        do_paste();
    else if ((!strncmp(what, "fi:", 3) || !strncmp(what, "fo:", 3)) && tl_selected()) {
        tl_snap();
        tl_fade_selected(what[1] == 'o', what[3] == 'n' ? 0 : atof(what + 5), what[3] == 'w');
        changed();
    } else if (!strncmp(what, "bl:", 3) && tl_selected()) {
        tl_snap();
        tl_blend_selected(atof(what + 3));
        changed();
    } else if (!strcmp(what, "clean"))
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
    else if (!strcmp(what, "fit")) {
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
