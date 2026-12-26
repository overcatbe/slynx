/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* Desktop → Appearance → Screen: your screens, and the scale.
 *
 * The screens as a picture (as XFCE has it): each a rectangle, sized and placed as
 * they are, its name and size in it; a click picks one (its settings under the picture), dragging
 * moves it, let go and it snaps edge to edge with the nearest other one (no gaps, no overlaps).
 * Rotated, its rectangle turns too.
 *
 * Test without the screens (one screen here): SLYNXSYS_FAKE_SCREENS="eDP-1:2560x1600@165+0+0*,
 * HDMI-1:1920x1080@60+2560+0,DP-2:1280x1024@75:off" makes them up (* the main one, :off off);
 * Apply then only says what xrandr would get.
 *
 * What there is comes from XRandR (X.Org's extension for screens): every connected output, its
 * modes (size and refresh rate), which one is the main one. A change goes through xrandr, X.Org's
 * own tool, on Apply. Then "Keep these settings" / "Reverting in 15 s.": unanswered, the old settings
 * come back after 15 seconds: a mode the screen can't show leaves you looking at black. Kept, it goes into
 * ~/.config/slynx/screen, and the session sets it again at login. */
#include "../sys.h"
#include <X11/extensions/Xrandr.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define MAX_OUT 8
#define MAX_MODES 64
#define REVERT_SECONDS 15
#define G_KEEP 31                   /* the "Keep these settings" row: a form group of its own, shown while asking */

typedef struct {
    char name[64];
    int n_modes;
    char modes[MAX_MODES][32];      /* "2560x1600" */
    double rates[MAX_MODES];
    char labels[MAX_MODES][48];     /* "2560 × 1600, 165 Hz" */
    const char *label_ptr[MAX_MODES];
    int cur, want;                  /* the mode now, the mode chosen */
    int on, want_on, primary, want_primary;
    int own;                        /* its own (preferred) mode, as an index */
    int x, y, want_x, want_y;       /* where it is on the desktop (pixels) */
    int rot, want_rot;              /* 0 normal, 1 left, 2 upside down, 3 right */
    SxWidget *dd, *on_w, *primary_w, *rot_w[4];
} Out;

static struct {
    SysForm *form;
    Out out[MAX_OUT];
    int n;
    SxWidget *keep, *keep_text;
    int timer, seconds;
    char undo[1024];                /* the xrandr arguments that bring the old one back */
    int fake;                       /* made-up screens (SLYNXSYS_FAKE_SCREENS): only say what it'd do */
    int sel;                        /* the screen picked in the picture */
    SxWidget *pic, *kelvin;
    char shown[1600];               /* what X said when the page was built (screens_now) */
    int rr_event, look;             /* RandR's first event; the timer that looks again (0: none) */
} S;

#define G_OUT 40                    /* the picked screen's settings: form group G_OUT + its index */
static const char *const ROT_XR[4] = { "normal", "left", "inverted", "right" };

/* a screen's size on the desktop: its mode, turned when it's on its side */
int screen_changed(void);
void timezone_gone(void);           /* timezone.c */
static void out_size(const Out *u, int wanted, int *w, int *h)
{
    int m = wanted ? u->want : u->cur, rot = wanted ? u->want_rot : u->rot;
    unsigned mw = 1920, mh = 1080;
    sscanf(u->modes[m], "%ux%u", &mw, &mh);
    *w = (int) (rot & 1 ? mh : mw);
    *h = (int) (rot & 1 ? mw : mh);
}

/* made-up screens for a test: "name:WxH@Hz+X+Y[*][:off]," */
static int read_fake(void)
{
    const char *spec = getenv("SLYNXSYS_FAKE_SCREENS");
    if (!spec || !*spec)
        return 0;
    char buf[1024];
    snprintf(buf, sizeof buf, "%s", spec);
    S.n = 0;
    for (char *save, *t = strtok_r(buf, ",", &save); t && S.n < MAX_OUT; t = strtok_r(NULL, ",", &save)) {
        Out *u = &S.out[S.n];
        memset(u, 0, sizeof *u);
        unsigned w = 1920, h = 1080;
        double hz = 60;
        int x = 0, y = 0;
        char name[64] = "";
        if (sscanf(t, " %63[^:]:%ux%u@%lf+%d+%d", name, &w, &h, &hz, &x, &y) < 3)
            continue;
        snprintf(u->name, sizeof u->name, "%s", name);
        static const unsigned SIZES[][2] = { { 0, 0 }, { 1920, 1080 }, { 1280, 1024 }, { 1024, 768 } };
        for (int k = 0; k < 4; k++) {   /* its own, and a few smaller ones */
            unsigned mw = k ? SIZES[k][0] : w, mh = k ? SIZES[k][1] : h;
            if (k && mw >= w)
                continue;
            int j = u->n_modes++;
            snprintf(u->modes[j], sizeof u->modes[0], "%ux%u", mw, mh);
            u->rates[j] = k ? 60 : hz;
            snprintf(u->labels[j], sizeof u->labels[0], "%u × %u, %.0f Hz%s", mw, mh, u->rates[j], k ? "" : _("  (its own)"));
            u->label_ptr[j] = u->labels[j];
        }
        u->on = u->want_on = !strstr(t, ":off");
        u->primary = u->want_primary = strchr(t, '*') != NULL;
        u->x = u->want_x = x, u->y = u->want_y = y;
        S.n++;
    }
    return 1;
}

/* ---- what there is ---- */
static double rate_of(const XRRModeInfo *m)
{
    double v = m->vTotal;
    if (m->modeFlags & RR_DoubleScan)
        v *= 2;
    if (m->modeFlags & RR_Interlace)
        v /= 2;
    return m->hTotal && v ? (double) m->dotClock / (m->hTotal * v) : 0;
}

static const XRRModeInfo *mode_info(XRRScreenResources *r, RRMode id)
{
    for (int i = 0; i < r->nmode; i++)
        if (r->modes[i].id == id)
            return &r->modes[i];
    return NULL;
}

static void read_screens(Display *d)
{
    S.n = 0;
    if ((S.fake = read_fake()))
        return;
    XRRScreenResources *r = XRRGetScreenResourcesCurrent(d, DefaultRootWindow(d));
    if (!r)
        return;
    RROutput primary = XRRGetOutputPrimary(d, DefaultRootWindow(d));
    for (int i = 0; i < r->noutput && S.n < MAX_OUT; i++) {
        XRROutputInfo *o = XRRGetOutputInfo(d, r, r->outputs[i]);
        if (!o)
            continue;
        if (o->connection != RR_Connected) {
            XRRFreeOutputInfo(o);
            continue;
        }
        Out *u = &S.out[S.n++];
        memset(u, 0, sizeof *u);
        snprintf(u->name, sizeof u->name, "%s", o->name);
        RRMode cur = 0;
        if (o->crtc) {
            XRRCrtcInfo *c = XRRGetCrtcInfo(d, r, o->crtc);
            if (c) {
                cur = c->mode;
                u->x = u->want_x = c->x;
                u->y = u->want_y = c->y;
                u->rot = u->want_rot = c->rotation & RR_Rotate_90 ? 1 : c->rotation & RR_Rotate_180 ? 2
                                     : c->rotation & RR_Rotate_270 ? 3 : 0;
                XRRFreeCrtcInfo(c);
            }
        }
        u->on = u->want_on = cur != 0;
        u->primary = u->want_primary = r->outputs[i] == primary;
        u->cur = -1;
        for (int k = 0; k < o->nmode && u->n_modes < MAX_MODES; k++) {
            const XRRModeInfo *m = mode_info(r, o->modes[k]);
            if (!m)
                continue;
            double hz = rate_of(m);
            int dup = -1;               /* the same size and rate twice: once */
            for (int j = 0; j < u->n_modes; j++)
                if (!strcmp(u->modes[j], m->name) && fabs(u->rates[j] - hz) < 0.05)
                    dup = j;
            if (dup >= 0) {
                if (m->id == cur)
                    u->cur = dup;
                continue;
            }
            int j = u->n_modes++;
            snprintf(u->modes[j], sizeof u->modes[0], "%ux%u", m->width, m->height);
            u->rates[j] = hz;
            snprintf(u->labels[j], sizeof u->labels[0], "%u × %u, %.0f Hz%s", m->width, m->height, hz,
                     k < o->npreferred ? _("  (its own)") : "");
            u->label_ptr[j] = u->labels[j];
            if (m->id == cur)
                u->cur = j;
            if (k < o->npreferred && !u->own)
                u->own = j;
        }
        if (u->cur < 0)
            u->cur = u->own;
        u->want = u->cur;
        XRRFreeOutputInfo(o);
    }
    XRRFreeScreenResources(r);
}

/* every connected screen, its place, mode and rotation, in one line: to see whether the page is still right */
static void screens_now(Display *d, char *out, size_t n)
{
    size_t l = 0;
    out[0] = 0;
    XRRScreenResources *r = XRRGetScreenResourcesCurrent(d, DefaultRootWindow(d));
    if (!r)
        return;
    l += (size_t) snprintf(out, n, "%lx", XRRGetOutputPrimary(d, DefaultRootWindow(d)));
    for (int i = 0; i < r->noutput && l < n; i++) {
        XRROutputInfo *o = XRRGetOutputInfo(d, r, r->outputs[i]);
        if (o && o->connection == RR_Connected) {
            XRRCrtcInfo *c = o->crtc ? XRRGetCrtcInfo(d, r, o->crtc) : NULL;
            l += (size_t) snprintf(out + l, n - l, " %.60s:%d:%lx:%d,%d:%d", o->name, o->nmode, c ? c->mode : 0,
                                   c ? c->x : 0, c ? c->y : 0, c ? c->rotation : 0);
            if (c)
                XRRFreeCrtcInfo(c);
        }
        if (o)
            XRRFreeOutputInfo(o);
    }
    XRRFreeScreenResources(r);
}

/* A screen plugged in or pulled out while the page is open (slynx-wm switches it on or off, plug.c): the
 * page is built again with what there is now. Not while something isn't applied yet or "Keep these
 * settings" is asked: it looks again every second until that's answered. */
#define LOOK_MS 2000                /* after X's last word: slynx-wm sets a new one 1.5 s after it's plugged */
static void look_again(SxApp *app, void *data)
{
    (void) data;
    char now[sizeof S.shown];
    S.look = 0;
    if (!S.form)
        return;
    screens_now(app->dpy, now, sizeof now);
    if (!strcmp(now, S.shown))
        return;
    if (S.timer || screen_changed() || form_dirty(S.form)) {
        S.look = sx_after(app, 1000, look_again, NULL);
        return;
    }
    sys_again();
}

static void on_randr(SxApp *app, XEvent *ev, void *data)
{
    (void) data;
    if (!S.form || S.fake || (ev->type != S.rr_event + RRScreenChangeNotify && ev->type != S.rr_event + RRNotify))
        return;
    if (S.look)
        sx_after_cancel(app, S.look);
    S.look = sx_after(app, LOOK_MS, look_again, NULL);
}

static void listen_randr(SxApp *app)
{
    int err;
    if (S.rr_event || !XRRQueryExtension(app->dpy, &S.rr_event, &err))
        return;
    XRRSelectInput(app->dpy, app->root, RRScreenChangeNotifyMask | RROutputChangeNotifyMask);
    app->on_other = on_randr;
}

/* one that's off has no place (X keeps it at 0,0, under the main one, where it can't be clicked): in the
 * picture it goes right of those that are on, where it's seen, picked, and switched on */
static int right_edge(const Out *skip)
{
    int right = 0;
    for (int i = 0; i < S.n; i++) {
        const Out *o = &S.out[i];
        unsigned w_px = 0, h_px = 0;
        if (o == skip || !o->want_on || sscanf(o->modes[o->want], "%ux%u", &w_px, &h_px) != 2)
            continue;
        if (o->want_rot & 1)
            w_px = h_px;                /* turned on its side */
        if (o->want_x + (int) w_px > right)
            right = o->want_x + (int) w_px;
    }
    return right;
}

static void place_off(void)
{
    for (int i = 0; i < S.n; i++) {
        Out *u = &S.out[i];
        if (u->on)
            continue;
        u->x = u->want_x = right_edge(u);
        u->y = u->want_y = 0;
        u->cur = u->want = u->own;
    }
}

/* ---- the controls ---- */
static void snap(int i);
static void on_mode(SxWidget *w, void *data)
{
    Out *u = data;
    u->want = sx_dropdown_get(w);
    snap((int) (u - S.out));            /* another size: still edge to edge */
    if (S.pic)
        sx_widget_redraw(S.pic);
    form_show_apply(S.form, 1);     /* the screens changed: Apply / Revert, only now */
    form_changed(S.form);
}

static void on_on(SxWidget *w, void *data)
{
    Out *u = data;
    u->want_on = sx_check_get(w);
    if (u->want_on && !u->on) {         /* one that was off: its own mode, to the right of those that are on */
        u->want = u->own;
        u->want_x = right_edge(u), u->want_y = 0;
        if (u->dd)
            sx_dropdown_set(u->dd, u->want);
    }
    if (S.pic)
        sx_widget_redraw(S.pic);
    form_show_apply(S.form, 1);     /* the screens changed: Apply / Revert, only now */
    form_changed(S.form);
}

/* the main screen: one of them always; switching one on switches the others off */
static void on_primary(SxWidget *w, void *data)
{
    Out *u = data;
    if (!sx_check_get(w)) {
        sx_check_set(w, 1);             /* one stays the main one: pick another instead */
        return;
    }
    for (int i = 0; i < S.n; i++) {
        S.out[i].want_primary = &S.out[i] == u;
        if (S.out[i].primary_w && &S.out[i] != u)
            sx_check_set(S.out[i].primary_w, 0);
    }
    if (S.pic)
        sx_widget_redraw(S.pic);
    form_show_apply(S.form, 1);     /* the screens changed: Apply / Revert, only now */
    form_changed(S.form);
}

/* ---- the picture: the screens as rectangles, dragged into place ---- */
typedef struct {
    SxWidget base;
    double sc;                      /* desktop pixels → picture pixels, kept while dragging */
    int ox, oy, bx, by;             /* the picture's origin, the desktop's corner it shows there */
    int dragging, grab_x, grab_y, from_x, from_y;
} Pic;

static void layout_map(Pic *p)
{
    int minx = 1 << 30, miny = 1 << 30, maxx = -(1 << 30), maxy = -(1 << 30);
    for (int i = 0; i < S.n; i++) {
        int w, h;
        out_size(&S.out[i], 1, &w, &h);
        Out *u = &S.out[i];
        if (u->want_x < minx) minx = u->want_x;
        if (u->want_y < miny) miny = u->want_y;
        if (u->want_x + w > maxx) maxx = u->want_x + w;
        if (u->want_y + h > maxy) maxy = u->want_y + h;
    }
    if (!S.n)
        minx = miny = 0, maxx = maxy = 1;
    int m = sx_pt(p->base.win->app, 12), aw = p->base.w - 2 * m, ah = p->base.h - 2 * m;
    double bw = maxx - minx, bh = maxy - miny;
    p->sc = fmin(aw / bw, ah / bh) * 0.85;
    p->bx = minx, p->by = miny;
    p->ox = p->base.x + (p->base.w - (int) (bw * p->sc)) / 2;
    p->oy = p->base.y + (p->base.h - (int) (bh * p->sc)) / 2;
}

static void pic_paint(SxWidget *w, SxCanvas *c)
{
    Pic *p = (Pic *) w;
    SxApp *a = w->win->app;
    SxTheme *t = &a->theme;
    sx_rrect(c, &t->sidebar, w->x, w->y, w->w, w->h, sx_line_px(a, t->radius));
    if (!p->dragging)
        layout_map(p);
    XftFont *bold = a->font_bold ? a->font_bold : a->font, *small = a->font_small ? a->font_small : a->font;
    for (int k = 0; k <= S.n; k++) {    /* the picked one last: on top */
        int i = k < S.n ? (k == S.sel ? -1 : k) : S.sel;
        if (i < 0 || i >= S.n)
            continue;
        Out *u = &S.out[i];
        int ww, hh;
        out_size(u, 1, &ww, &hh);
        int x = p->ox + (int) ((u->want_x - p->bx) * p->sc), y = p->oy + (int) ((u->want_y - p->by) * p->sc);
        int rw = (int) (ww * p->sc), rh = (int) (hh * p->sc);
        XftColor fill;
        if (i == S.sel)
            sx_color_mix(a, &t->surface, &t->accent, 30, &fill);
        else
            fill = t->surface;
        sx_rrect_border(c, &fill, i == S.sel ? &t->accent : &t->border, x, y, rw, rh, sx_line_px(a, t->radius),
                        sx_pt(a, i == S.sel ? 1.5 : 0.75));
        char size[32];
        snprintf(size, sizeof size, "%d × %d", ww, hh);
        const XftColor *tc = u->want_on ? &t->fg : &t->disabled;
        int lh = sx_font_height(bold), sh = sx_font_height(small), room = rw - sx_pt(a, 4.5);
        int ty = y + (rh - lh - sh) / 2;
        char fit[96];                   /* a narrow one (turned on its side): cut with "…" */
        sx_text_fit(a, bold, u->name, room > 1 ? room : 1, fit, sizeof fit);
        sx_text(c, bold, tc, x + (rw - sx_text_width(a, bold, fit)) / 2, ty, fit);
        sx_text_fit(a, small, u->want_on ? size : _("off"), room > 1 ? room : 1, fit, sizeof fit);
        sx_text(c, small, &t->dim, x + (rw - sx_text_width(a, small, fit)) / 2, ty + lh, fit);
        if (u->want_primary && S.n > 1)
            sx_text(c, small, &t->accent, x + sx_pt(a, 4.5), y + sx_pt(a, 3), _("main"));
    }
}

static void pic_size(SxWidget *w, int *width, int *height)
{
    *width = sx_pt(w->win->app, 300);
    *height = sx_pt(w->win->app, 165);
}

static void show_sel(void)
{
    for (int i = 0; i < S.n; i++)
        form_show_group(S.form, G_OUT + i, i == S.sel);
    if (S.pic)
        sx_window_relayout(S.pic->win);
}

static void pic_press(SxWidget *w, int x, int y, int button)
{
    Pic *p = (Pic *) w;
    if (button != Button1)
        return;
    layout_map(p);
    int mx = x + w->x, my = y + w->y, hit = -1;
    for (int k = 0; k <= S.n; k++) {    /* the topmost under the mouse: the picked one first */
        int i = k == 0 ? S.sel : k - 1;
        if (k && i == S.sel)
            continue;
        if (i < 0 || i >= S.n)
            continue;
        int ww, hh;
        out_size(&S.out[i], 1, &ww, &hh);
        int rx = p->ox + (int) ((S.out[i].want_x - p->bx) * p->sc), ry = p->oy + (int) ((S.out[i].want_y - p->by) * p->sc);
        if (mx >= rx && my >= ry && mx < rx + (int) (ww * p->sc) && my < ry + (int) (hh * p->sc)) {
            hit = i;
            break;
        }
    }
    if (hit < 0)
        return;
    if (hit != S.sel) {
        S.sel = hit;
        show_sel();
    }
    p->dragging = S.n > 1;
    p->grab_x = mx, p->grab_y = my;
    p->from_x = S.out[hit].want_x, p->from_y = S.out[hit].want_y;
    sx_widget_redraw(w);
}

static void pic_drag(SxWidget *w, int x, int y)
{
    Pic *p = (Pic *) w;
    if (!p->dragging)
        return;
    Out *u = &S.out[S.sel];
    u->want_x = p->from_x + (int) ((x + w->x - p->grab_x) / p->sc);
    u->want_y = p->from_y + (int) ((y + w->y - p->grab_y) / p->sc);
    sx_widget_redraw(w);
}

static int overlaps(int i, int x, int y, int w, int h)
{
    for (int j = 0; j < S.n; j++) {
        if (j == i || !S.out[j].want_on)
            continue;
        int ow, oh;
        out_size(&S.out[j], 1, &ow, &oh);
        if (x < S.out[j].want_x + ow && x + w > S.out[j].want_x && y < S.out[j].want_y + oh && y + h > S.out[j].want_y)
            return 1;
    }
    return 0;
}

/* let go: edge to edge with the nearest other screen (no gap, no overlap), lined up when close */
static void snap(int i)
{
    Out *m = &S.out[i];
    int mw, mh;
    out_size(m, 1, &mw, &mh);
    long best = -1;
    int bx = 0, by = 0, thr = (mw > mh ? mw : mh) / 8;
    for (int j = 0; j < S.n; j++) {
        Out *o = &S.out[j];
        if (j == i || !o->want_on)
            continue;
        int ow, oh;
        out_size(o, 1, &ow, &oh);
        int cand[4][2];
        for (int side = 0; side < 4; side++) {
            int x, y;
            if (side < 2) {             /* right of it, left of it */
                x = side == 0 ? o->want_x + ow : o->want_x - mw;
                y = m->want_y < o->want_y - mh + 1 ? o->want_y - mh + 1 : m->want_y > o->want_y + oh - 1 ? o->want_y + oh - 1 : m->want_y;
                if (abs(y - o->want_y) < thr)
                    y = o->want_y;
                else if (abs(y + mh - o->want_y - oh) < thr)
                    y = o->want_y + oh - mh;
            } else {                    /* under it, above it */
                y = side == 2 ? o->want_y + oh : o->want_y - mh;
                x = m->want_x < o->want_x - mw + 1 ? o->want_x - mw + 1 : m->want_x > o->want_x + ow - 1 ? o->want_x + ow - 1 : m->want_x;
                if (abs(x - o->want_x) < thr)
                    x = o->want_x;
                else if (abs(x + mw - o->want_x - ow) < thr)
                    x = o->want_x + ow - mw;
            }
            cand[side][0] = x, cand[side][1] = y;
        }
        for (int side = 0; side < 4; side++) {
            int x = cand[side][0], y = cand[side][1];
            if (overlaps(i, x, y, mw, mh))
                continue;
            long d = (long) (x - m->want_x) * (x - m->want_x) + (long) (y - m->want_y) * (y - m->want_y);
            if (best < 0 || d < best)
                best = d, bx = x, by = y;
        }
    }
    if (best >= 0)                      /* alone (or every place taken): it stays where it was let go */
        m->want_x = bx, m->want_y = by;
    /* the desktop starts at 0, 0 */
    int minx = 1 << 30, miny = 1 << 30;
    for (int j = 0; j < S.n; j++)
        if (S.out[j].want_on) {
            if (S.out[j].want_x < minx) minx = S.out[j].want_x;
            if (S.out[j].want_y < miny) miny = S.out[j].want_y;
        }
    for (int j = 0; minx < (1 << 30) && j < S.n; j++)
        S.out[j].want_x -= minx, S.out[j].want_y -= miny;
}

static void pic_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    Pic *p = (Pic *) w;
    if (!p->dragging)
        return;
    p->dragging = 0;
    snap(S.sel);
    sx_widget_redraw(w);
    form_show_apply(S.form, 1);     /* the screens changed: Apply / Revert, only now */
    form_changed(S.form);
}

static const SxClass PIC = { .name = "screens", .paint = pic_paint, .size = pic_size, .press = pic_press,
                             .drag = pic_drag, .release = pic_release };

static SxWidget *pic_new(SxWindow *win)
{
    Pic *p = calloc(1, sizeof *p);
    p->base.cls = &PIC;
    p->base.visible = 1;
    sx_window_add(win, &p->base);
    return &p->base;
}

static void on_rot(SxWidget *w, void *data)
{
    if (!sx_check_get(w))
        return;
    Out *u = &S.out[S.sel];
    u->want_rot = (int) (intptr_t) data;
    snap(S.sel);                        /* turned, it may touch another now */
    sx_widget_redraw(S.pic);
    form_show_apply(S.form, 1);     /* the screens changed: Apply / Revert, only now */
    form_changed(S.form);
}

/* only names xrandr can take on a command line without quoting surprises */
static int safe(const char *s)
{
    for (; *s; s++)
        if (!isalnum((unsigned char) *s) && !strchr("-_.x", *s))
            return 0;
    return 1;
}

static void args(char *out, size_t n, int wanted)
{
    size_t len = 0;
    out[0] = 0;
    for (int i = 0; i < S.n && len < n; i++) {
        Out *u = &S.out[i];
        int on = wanted ? u->want_on : u->on, m = wanted ? u->want : u->cur, pr = wanted ? u->want_primary : u->primary;
        if (!safe(u->name) || !safe(u->modes[m]))
            continue;
        int x = wanted ? u->want_x : u->x, y = wanted ? u->want_y : u->y, rot = wanted ? u->want_rot : u->rot;
        char rate[32] = "";
        if (u->rates[m] > 1)            /* none known (a virtual screen): xrandr picks */
            snprintf(rate, sizeof rate, " --rate %.2f", u->rates[m]);
        size_t was = len;
        if (!on)
            len += (size_t) snprintf(out + len, n - len, " --output %s --off", u->name);
        else
            len += (size_t) snprintf(out + len, n - len, " --output %s --mode %s%s --pos %dx%d --rotate %s%s", u->name,
                                     u->modes[m], rate, x, y, ROT_XR[rot & 3], pr ? " --primary" : "");
        if (len >= n)                   /* never half a monitor: the line is run */
            out[was] = 0;
    }
}

static int run_xrandr(const char *a)
{
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "xrandr%s 2>/dev/null", a);
    return system(cmd) == 0;
}

static void save(void)
{
    char path[1100];
    sx_config_path("slynx/screen", path, sizeof path);
    sx_mkdirs_for(path, 0755);
    FILE *f = fopen(path, "w");
    if (!f)
        return;
    char a[1024];
    args(a, sizeof a, 1);
    fprintf(f, "# slynx: the screens, as xrandr takes them (slynxsys → Appearance → Screen writes this;\n"
               "# the session sets them at login)\nxrandr%s\n", a);
    fclose(f);
}

/* ---- keep it, or back it goes ---- */
static void show_keep(int on)
{
    form_show_group(S.form, G_KEEP, on);
}

static void tick(SxApp *app, void *data)
{
    (void) data;
    if (--S.seconds <= 0) {
        S.timer = 0;
        run_xrandr(S.undo);
        form_hold_apply(S.form, 0);
        show_keep(0);
        sys_status(_("The screen went back to how it was."));
        sys_go("desktop/appearance");
        return;
    }
    char t[96];
    snprintf(t, sizeof t, ngettext("Reverting in %d s.", "Reverting in %d s.", (unsigned long) S.seconds), S.seconds);
    sx_label_set(S.keep_text, t);
    S.timer = sx_after(app, 1000, tick, NULL);
}

static void on_keep(SxWidget *w, void *data)
{
    (void) data;
    if (S.timer)
        sx_after_cancel(w->win->app, S.timer);
    S.timer = 0;
    save();
    form_hold_apply(S.form, 0);
    show_keep(0);
    sys_status(_("Kept, and set again at every login."));
    sys_go("desktop/appearance");
}

int screen_changed(void)
{
    for (int i = 0; i < S.n; i++) {
        Out *u = &S.out[i];
        if (u->want != u->cur || u->want_on != u->on || u->want_primary != u->primary || u->want_x != u->x ||
            u->want_y != u->y || u->want_rot != u->rot)
            return 1;
    }
    return 0;
}

/* Revert: what was picked goes, the page is built again with the screens as they are */
void screen_revert(SxApp *app)
{
    if (S.timer || !screen_changed())
        return;
    for (int i = 0; i < S.n; i++) {
        Out *u = &S.out[i];
        u->want = u->cur, u->want_on = u->on, u->want_primary = u->primary;
        u->want_x = u->x, u->want_y = u->y, u->want_rot = u->rot;
    }
    if (S.look)
        sx_after_cancel(app, S.look);
    S.shown[0] = 0;
    S.look = sx_after(app, 1, look_again, NULL);    /* once the click is through: the page's own button */
}

/* Apply on the Screen tab: the new one now, and 15 seconds to say yes */
int screen_apply(SxApp *app, char *msg, int len)
{
    int any = 0;
    for (int i = 0; i < S.n; i++)
        any |= S.out[i].want_on;
    if (!any) {
        snprintf(msg, (size_t) len, "%s", _("At least one screen stays on."));
        return 0;
    }
    char a[1024];
    args(S.undo, sizeof S.undo, 0);
    args(a, sizeof a, 1);
    if (S.fake) {                       /* made-up screens: only say it, take it as done */
        fprintf(stderr, "slynxsys (test screens): xrandr%s\n", a);
        for (int i = 0; i < S.n; i++) {
            Out *u = &S.out[i];
            u->cur = u->want, u->on = u->want_on, u->primary = u->want_primary;
            u->x = u->want_x, u->y = u->want_y, u->rot = u->want_rot;
        }
        snprintf(msg, (size_t) len, "Test screens: xrandr%.200s", a);
        return 1;
    }
    if (!run_xrandr(a)) {
        snprintf(msg, (size_t) len, "%s", _("xrandr couldn't set it; nothing changed."));
        return 0;
    }
    S.seconds = REVERT_SECONDS + 1;
    tick(app, NULL);
    show_keep(1);
    form_hold_apply(S.form, 1);         /* one question at a time: no second Apply until it's answered */
    snprintf(msg, (size_t) len, "%s", _("The screen changed. Keep it, or it goes back by itself."));
    return 1;
}

/* the page goes while asking (another page, slynxsys closed, the page built anew): no answer, so the
 * screen goes back, as after 15 s */
static void screen_gone(SysForm *f, void *data)
{
    (void) data;
    if (S.timer) {
        sx_after_cancel(form_window(f)->app, S.timer);
        S.timer = 0;
        run_xrandr(S.undo);
        sys_status(_("The screen went back to how it was."));
    }
    S.form = NULL;
    S.keep = S.keep_text = S.kelvin = NULL;
    timezone_gone();                    /* the Language tab, on the same page */
    form_window(f)->app->on_settings = NULL;
}

static void on_kelvin(SxWidget *w, void *data)
{
    (void) data;
    sx_temperature_set(w->win->app, sx_slider_get(w));
}

/* moved on slynxbar meanwhile */
static void on_heard(SxApp *app, const char *prog, void *data)
{
    (void) app; (void) data;
    if (S.form && S.kelvin && !S.kelvin->pressed && !strcmp(prog, "temperature"))
        sx_slider_set(S.kelvin, sx_temperature());
}

void screen_build(SysForm *f)
{
    SxWindow *win = form_window(f);
    if (S.timer)                    /* still asking (the old page not gone yet): no answer, back it goes */
        screen_gone(f, NULL);
    S.form = f;
    form_on_free(f, screen_gone, NULL);
    listen_randr(win->app);
    screens_now(win->app->dpy, S.shown, sizeof S.shown);
    read_screens(win->app->dpy);
    place_off();
    S.sel = 0;
    for (int i = 0; i < S.n; i++)
        if (S.out[i].primary)
            S.sel = i;
    form_heading(f, S.n > 1 ? N_("Screens") : N_("Screen"));
    form_until_logout(f);

    S.pic = pic_new(win);
    form_tall(f, S.pic, 165);
    for (int i = 0; i < S.n; i++) {     /* the picked one's settings under the picture */
        Out *u = &S.out[i];
        form_group(f, G_OUT + i);
        SxWidget *name = sx_label_new(win, u->name, SX_LABEL_BOLD);
        form_line_left(f, &name, 1);
        if (S.n > 1) {
            u->on_w = sx_toggle_new(win, _("On"), u->on);
            u->primary_w = sx_toggle_new(win, _("Main screen"), u->primary);
            sx_widget_on_change(u->on_w, on_on, u);
            sx_widget_on_change(u->primary_w, on_primary, u);
            SxWidget *line[2] = { u->on_w, u->primary_w };
            form_line_left(f, line, 2);
        }
        u->dd = sx_dropdown_new(win, u->label_ptr, u->n_modes, u->cur);
        sx_widget_on_change(u->dd, on_mode, u);
        form_row(f, N_("Mode"), u->dd);
        static const char *const ROT_NAMES[4] = { N_("Normal"), N_("Left"), N_("Upside down"), N_("Right") };
        for (int k = 0; k < 4; k++) {
            u->rot_w[k] = sx_radio_new(win, ROT_NAMES[k], 50 + i, k == u->rot);
            sx_widget_on_change(u->rot_w[k], on_rot, (void *) (intptr_t) k);
        }
        form_line(f, N_("Rotation"), u->rot_w, 4);
    }
    form_group(f, 0);
    if (!S.n)
        form_text(f, N_("XRandR shows no connected screen here."));
    S.keep_text = sx_label_new(win, "", SX_LABEL_NORMAL);
    S.keep = sx_button_new(win, _("Keep these settings"), SX_BUTTON_ACCENT);
    sx_widget_on_change(S.keep, on_keep, NULL);
    SxWidget *kl[2] = { S.keep, S.keep_text };
    form_group(f, G_KEEP);
    form_line(f, NULL, kl, 2);
    form_group(f, 0);
    show_keep(0);
    show_sel();

    form_heading(f, N_("Size"));
    /* √2: the A-paper ratio, for those who like it (lib/theme.c reads any factor) */
    static const char *const SCALES[] = { "auto", "0.5", "0.75", "1", "1.25", "1.41421", "1.5", "1.75", "2" },
                             *const SCALE_NAMES[] = { N_("Auto"), N_("0.5×"), N_("0.75×"), N_("1×"), N_("1.25×"), N_("√2×"), N_("1.5×"), N_("1.75×"), N_("2×") };
    form_setting_dropdown(f, N_("Scale"), "display", "scale", SCALES, SCALE_NAMES, 9, "auto");   /* the screen's, not the theme's */
    form_text(f, N_("Auto: by the monitor's DPI (96 = 1×)."));
    static const char *const OTHER[] = { "off", "same", "0.5", "0.75", "1", "1.25", "1.41421", "1.5", "1.75", "2" },
                             *const OTHER_NAMES[] = { N_("Off"), N_("Same as slynx"), N_("0.5×"), N_("0.75×"), N_("1×"), N_("1.25×"), N_("√2×"), N_("1.5×"), N_("1.75×"), N_("2×") };
    form_setting_dropdown(f, N_("Other programs"), "display", "other-scale", OTHER, OTHER_NAMES, 10, "off");
    form_text(f, N_("Xft/DPI for GTK, Qt & browsers. Off sends none."));

    form_heading(f, N_("Colour temperature"));      /* saved at once: also on slynxbar, as a widget */
    S.kelvin = sx_slider_new(win, SX_KELVIN_WARMEST, SX_KELVIN_NEUTRAL, sx_temperature(), "K");
    sx_slider_step(S.kelvin, SX_KELVIN_STEP);
    sx_widget_on_change(S.kelvin, on_kelvin, NULL);
    form_row(f, N_("Colours"), S.kelvin);
    form_slynx_only(f);
    form_text(f, N_("Left warmer, right neutral. Also as a widget for slynxbar."));
    win->app->on_settings = on_heard;
}
