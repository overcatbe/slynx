/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* The slynx compositor, built into slynx-wm (as xfwm4 has one built in).
 *
 * Without a compositor every program draws straight into the picture on the screen. That tears
 * (half the old picture, half the new one), and laptop panels that save power when "nothing
 * changed" (Panel Self Refresh) may not notice the drawing at all: the screen freezes for minutes.
 *
 * With one, it goes like this, using only X11's own extensions:
 *   Composite  every window on the desktop draws into its own hidden picture (a pixmap) instead
 *              of the screen ("redirection"). X also gives us the "overlay": a window over
 *              everything, where we show our result. Clicks go through it (empty input shape).
 *   Damage     X tells us which part of which window changed.
 *   Render     we put the screen together, every changed pixel once (as xfwm4 does): opaque
 *              windows copied straight top to bottom, each taking its part off what's left, then
 *              the desktop in what's still left, then shadows, round corners and see-through
 *              windows (ARGB) blended bottom to top. Shaped ones are cut to their shape. What
 *              changes under an opaque window isn't drawn at all (on_damage).
 *   Present    the finished frame goes to the screen at the next vertical blank (vsync): no
 *              tearing, whole frames only, and at most one frame per refresh.
 *   XFixes     regions (sets of rectangles) to say what needs redrawing.
 *
 * Two back buffers take turns: while one is on the screen (Present may flip it straight to the
 * display), we draw the other. Each buffer remembers what changed since it was last drawn, so
 * we only redraw that part. Present tells us when a frame is on the screen (CompleteNotify) and
 * when a buffer is free again (IdleNotify); until then we don't touch it.
 *
 * If something goes wrong with Present (an error, or no answer for a second), we say so on stderr
 * and carry on with one buffer copied to the overlay directly: no vsync, but never a frozen screen.
 * Only for a while: every 10 seconds Present is tried again. Copying straight onto the screen is
 * what froze the TUF's panel (its Panel Self Refresh doesn't see it) for minutes, 23 Nov; and the
 * screen switched off (DPMS) answers no Present at all, which isn't an error: on 26 Nov that alone
 * left the compositor copying for good, ten minutes after login.
 *
 * Fullscreen games go straight to the screen ("direct"): when the window on top covers the whole
 * screen and is fullscreen (_NET_WM_STATE_FULLSCREEN) or asks for it (_NET_WM_BYPASS_COMPOSITOR
 * = 1), we give the redirection and the overlay back, so the game draws to the display itself:
 * no extra frame of delay, its own frame rate, variable refresh (FreeSync) where the screen has
 * it. When it's gone or no longer fullscreen, we take them again and draw everything anew. A
 * window that asks never to be (bypass = 2) stays composited; so does every other window, even
 * a maximised one (a still panel freezes without a compositor, see above). The theme variable
 * compositor-fullscreen = composite switches direct mode off.
 *
 * Shadows and fades (theme variables shadows, fades: off unless the theme switches them on, in
 * slynxsys → Appearance → Edit; slynx-wm reads them at start and on every theme change): a framed window (not maximised) gets a soft shadow under it,
 * made once for its size (a blurred copy of its outline, eased off to nothing, A8) and drawn in
 * black, a little lower. While slynxsys tries them out unsaved, its window's note decides (wm.c).
 * A framed window fades in when it's shown, and out when it's minimised or left on another workspace
 * (FADE_MS): for that the compositor keeps its last picture after it was hidden, even destroyed
 * meanwhile (a "ghost"), until the fade is over. Closed, it just goes: by then its program's window
 * is gone and the frame would fade out as an empty grey box.
 * With shadows on, what is redrawn round a window takes in the shadow's margin too. */
#include "comp.h"
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/extensions/Xcomposite.h>
#include <X11/extensions/Xdamage.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xpresent.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/dpms.h>
#include <X11/extensions/shape.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#define NBUF 2

/* ---- a window on the desktop (a child of the root window) ---- */
typedef struct CWin {
    Window id;
    int x, y, w, h, bw;         /* as X has it: w, h without the border */
    int mapped;                 /* shown */
    int input_only;             /* nothing to see (our resize grips, helper windows) */
    int damaged;                /* has drawn something since it was shown */
    int argb;                   /* has an alpha channel: blend it over what's below */
    int shaped;                 /* not a plain rectangle (xeyes, some menus and games) */
    Visual *visual;
    Damage damage;
    Pixmap pixmap;              /* its hidden picture, from Composite */
    Picture picture;
    int round;                  /* the WM says: its corners round (a framed window, not maximised) */
    int ring;                   /* its border's width: drawn round those corners too (0: none) */
    int shape_serial;           /* counts its shape changes (read_shape), for the regions below */
    /* where it is on the screen (its rectangle or shape) and its body (that without the round
     * corners), kept until it moves, changes size or shape: made for k* */
    XserverRegion ext_c, body_c;
    int kx, ky, kw, kh, kr, kshape, koreg;
    /* a see-through (ARGB) program that says which of it is opaque anyway (_NET_WM_OPAQUE_REGION,
     * as xfwm4 reads it): that part, relative to this window; None: all of it may be see-through */
    XserverRegion oreg;
    int oreg_serial;
    XserverRegion opq_c;        /* that part on the screen, inside the body (made with the above) */
    /* a slow program (comp_set_slow): what it drew, held back until its turn comes */
    int slow;
    XserverRegion held;
    struct timespec shown;      /* when its drawing was last let through */
    XserverRegion clip;         /* while a frame is drawn: what of it no opaque window above hides */
    /* a WM frame just shown: hidden until its program has drawn (or WAIT_MS went by) */
    Window client;              /* the program's window in it, while waiting; None otherwise */
    Damage client_damage;
    int first_seen;             /* the frame itself drew meanwhile (its background) */
    struct timespec since;
    struct CWin *below, *above; /* the stacking order */
    /* shadows and fades */
    int framed;                 /* a WM frame (a program's window in it) */
    Picture shadow;             /* its shadow, for shadow_w × shadow_h */
    int shadow_w, shadow_h;
    int fade;                   /* 1 fading in, -1 fading out, 0 still */
    struct timespec fade_since;
    int ghost;                  /* destroyed while fading out: drawn until done, never asked of X */
} CWin;

#define FADE_MS 150
static int SHADOWS, FADES;      /* switched on (comp_set_effects) */
static int SHADOW_R = 24, SHADOW_DY = 6;    /* blur radius, offset down; px */
#define SHADOW_ALPHA 0.42

#define WAIT_MS 300

static Display *D;
static Window ROOT, OVERLAY;
static int ACTIVE;
static int SW, SH, DEPTH;
static XRenderPictFormat *ROOT_FORMAT;
static XRenderColor DESKTOP;
static Picture DESKTOP_PIC;     /* the desktop as slynx-wm painted it (screen size), or None: DESKTOP */
static CWin *BOTTOM, *TOP;
static int DAMAGE_EV, SHAPE_EV, PRESENT_OP;
static Atom CM_ATOM;

static struct {
    Pixmap pixmap;
    Picture picture;
    XserverRegion todo;         /* what changed since this buffer was last drawn */
    int busy;                   /* given to Present and not idle again yet */
} BUF[NBUF];
static int CUR;                 /* the buffer to draw next */
static int NBUF_USED = NBUF;
static int USE_PRESENT;
static int HAS_PRESENT;         /* X has it (USE_PRESENT may be off for a while: present_off) */
static struct timespec PRESENT_OFF_SINCE;
static int WANT_FRAME;          /* something changed since the last frame */
static int PENDING;             /* a frame was handed to Present, not on the screen yet */
static struct timespec PENDING_SINCE;
static unsigned PRESENT_SERIAL;
static Picture OVERLAY_PICTURE; /* only without Present */
/* Without Present nothing waits for the screen: frames are copied at most once per refresh
 * (FRAME_MS, from the fastest screen XRandR knows; 60 Hz if it doesn't say), never more often
 * than the screen can show them. A busy browser would otherwise get hundreds a second. */
static int FRAME_MS = 16;
static struct timespec LAST_COPY;
/* Slow programs (wm: slow = steam): some redraw all of their window 60 times a second doing
 * nothing (the Steam client does). What they draw is shown at most SLOW_MS_FOCUS apart while they
 * have the focus, SLOW_MS_BEHIND apart while they don't; in between it's collected, nothing lost. */
static char SLOW_LIST[512];
/* programs that go straight to the screen whenever they're the top window, windowed too
 * (wm: direct = <WM_CLASS names>): games that want no vsync and no compositing */
static char DIRECT_LIST[512];
static int SLOW_MS_FOCUS = 33, SLOW_MS_BEHIND = 100;
static Window FOCUS_FRAME;
static int DIRECT;              /* a fullscreen game draws to the screen itself: we stand aside */
static int ALLOW_DIRECT = 1;
static Atom NET_STATE, NET_FULLSCREEN, BYPASS, OPAQUE_REGION, NET_HIDDEN, WM_STATE_ATOM;

static void comp_resize(int w, int h);

/* the fastest refresh of the screens that are on, as ms per frame */
static void read_refresh(void)
{
    int ev, err;
    double hz = 0;
    if (XRRQueryExtension(D, &ev, &err)) {
        XRRScreenResources *r = XRRGetScreenResourcesCurrent(D, ROOT);
        for (int i = 0; r && i < r->ncrtc; i++) {
            XRRCrtcInfo *c = XRRGetCrtcInfo(D, r, r->crtcs[i]);
            for (int m = 0; c && c->mode && m < r->nmode; m++) {
                XRRModeInfo *mi = &r->modes[m];
                if (mi->id != c->mode || !mi->hTotal || !mi->vTotal)
                    continue;
                double v = (double) mi->dotClock / ((double) mi->hTotal * mi->vTotal);
                if (mi->modeFlags & RR_DoubleScan)
                    v /= 2;
                if (mi->modeFlags & RR_Interlace)
                    v *= 2;
                if (v > hz)
                    hz = v;
            }
            if (c)
                XRRFreeCrtcInfo(c);
        }
        if (r)
            XRRFreeScreenResources(r);
    }
    if (hz < 20 || hz > 1000)
        hz = 60;
    FRAME_MS = (int) (1000.0 / hz);
    if (FRAME_MS < 1)
        FRAME_MS = 1;
}

/* ---- X errors while we set up ---- */
static int TRAPPED;
static int trap(Display *d, XErrorEvent *e)
{
    (void) d; (void) e;
    TRAPPED = 1;
    return 0;
}

static long ms_since(const struct timespec *t)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (now.tv_sec - t->tv_sec) * 1000 + (now.tv_nsec - t->tv_nsec) / 1000000;
}

/* ---- damage: what has to be drawn again ---- */
static XserverRegion SCREEN_REGION;   /* the whole screen: what's outside it is never drawn */

static void add_damage(XserverRegion r)
{
    if (SCREEN_REGION)
        XFixesIntersectRegion(D, r, r, SCREEN_REGION);
    for (int i = 0; i < NBUF_USED; i++)
        XFixesUnionRegion(D, BUF[i].todo, BUF[i].todo, r);
    XFixesDestroyRegion(D, r);
    WANT_FRAME = 1;
}

static void damage_screen(void)
{
    XRectangle all = { 0, 0, (unsigned short) SW, (unsigned short) SH };
    add_damage(XFixesCreateRegion(D, &all, 1));
}

/* the part of the screen a window covers: its rectangle with border, or its shape */
static XserverRegion extents(CWin *w)
{
    if (w->shaped) {
        XserverRegion r = XFixesCreateRegionFromWindow(D, w->id, WindowRegionBounding);
        XFixesTranslateRegion(D, r, w->x + w->bw, w->y + w->bw);
        return r;
    }
    XRectangle rc = { (short) w->x, (short) w->y, (unsigned short) (w->w + 2 * w->bw),
                      (unsigned short) (w->h + 2 * w->bw) };
    return XFixesCreateRegion(D, &rc, 1);
}

/* what to redraw for a window: its extents, and with shadows on the shadow's margin round them */
static XserverRegion area(CWin *w)
{
    XserverRegion r = extents(w);
    if (SHADOWS && w->framed) {
        XRectangle m = { (short) (w->x - SHADOW_R), (short) (w->y - SHADOW_R + SHADOW_DY),
                         (unsigned short) (w->w + 2 * w->bw + 2 * SHADOW_R),
                         (unsigned short) (w->h + 2 * w->bw + 2 * SHADOW_R) };
        XserverRegion s2 = XFixesCreateRegion(D, &m, 1);
        XFixesUnionRegion(D, r, r, s2);
        XFixesDestroyRegion(D, s2);
    }
    return r;
}

/* ---- the list of windows, bottom to top ---- */
static CWin *find(Window id)
{
    for (CWin *w = BOTTOM; w; w = w->above)
        if (w->id == id && !w->ghost)
            return w;
    return NULL;
}

static void unlink_win(CWin *w)
{
    if (w->below)
        w->below->above = w->above;
    else
        BOTTOM = w->above;
    if (w->above)
        w->above->below = w->below;
    else
        TOP = w->below;
    w->below = w->above = NULL;
}

/* put w right above `sibling` (None: at the very bottom) */
static void link_above(CWin *w, Window sibling)
{
    CWin *s = sibling ? find(sibling) : NULL;
    if (sibling && !s)
        s = TOP;                /* a sibling we don't know: then it's on top */
    w->below = s;
    w->above = s ? s->above : BOTTOM;
    if (w->above)
        w->above->below = w;
    else
        TOP = w;
    if (s)
        s->above = w;
    else
        BOTTOM = w;
}

static int RADIUS;              /* the theme's corners, in pixels (0: square) */
static Picture BORDER_FILL;     /* the theme's border colour, for the corners' curve */

void comp_set_border_color(XRenderColor c)
{
    if (BORDER_FILL)
        XRenderFreePicture(D, BORDER_FILL);
    BORDER_FILL = XRenderCreateSolidFill(D, &c);
    damage_screen();
}

/* Round corners, cheap: a window's body (all of it but the four corner squares) is copied
 * straight, like any square window; only the corner squares are blended, through one small
 * picture shared by every window: a disc 2r × 2r (opaque inside the circle, clear outside, its edge
 * smooth), each quarter of it one corner. The border's curve round the corners comes from a ring of
 * the same size. Made once per radius and border width. */
static struct {
    int r, ring;
    Picture disc, ring_pic;
} DISC[4];
static int DISC_NEXT;

static void free_discs(void)
{
    for (int i = 0; i < 4; i++) {
        if (DISC[i].disc)
            XRenderFreePicture(D, DISC[i].disc);
        if (DISC[i].ring_pic)
            XRenderFreePicture(D, DISC[i].ring_pic);
        DISC[i].disc = DISC[i].ring_pic = None;
        DISC[i].r = 0;
    }
}

static Picture disc_of(int r, int ring, Picture *ring_pic)
{
    if (ring > r)
        ring = r;
    for (int i = 0; i < 4; i++)
        if (DISC[i].disc && DISC[i].r == r && DISC[i].ring == ring) {
            *ring_pic = DISC[i].ring_pic;
            return DISC[i].disc;
        }
    int i = DISC_NEXT;
    DISC_NEXT = (DISC_NEXT + 1) % 4;
    if (DISC[i].disc)
        XRenderFreePicture(D, DISC[i].disc);
    if (DISC[i].ring_pic)
        XRenderFreePicture(D, DISC[i].ring_pic);
    DISC[i].disc = DISC[i].ring_pic = None;
    *ring_pic = None;
    int n = 2 * r;
    char *px = malloc((size_t) n * (size_t) n), *rpx = malloc((size_t) n * (size_t) n);
    if (!px || !rpx) {
        free(px);
        free(rpx);
        return None;
    }
    for (int y = 0; y < n; y++)
        for (int x = 0; x < n; x++) {
            /* the pixel's centre against the circle's (r, r) */
            double cx = x + 0.5 - r, cy = y + 0.5 - r;
            double d = __builtin_sqrt(cx * cx + cy * cy), a = r - d + 0.5, b = (r - ring) - d + 0.5;
            a = a <= 0 ? 0 : a >= 1 ? 1 : a;
            b = b <= 0 ? 0 : b >= 1 ? 1 : b;
            px[y * n + x] = (char) (int) (a * 255);
            rpx[y * n + x] = (char) (int) ((a - b) * 255);
        }
    XRenderPictFormat *a8 = XRenderFindStandardFormat(D, PictStandardA8);
    Visual *vis = DefaultVisual(D, DefaultScreen(D));
    Picture made[2] = { None, None };
    char *src[2] = { px, rpx };
    for (int k = 0; k < (ring > 0 ? 2 : 1); k++) {
        Pixmap pm = XCreatePixmap(D, ROOT, (unsigned) n, (unsigned) n, 8);
        GC gc = XCreateGC(D, pm, 0, NULL);
        XImage *im = XCreateImage(D, vis, 8, ZPixmap, 0, src[k], (unsigned) n, (unsigned) n, 8, n);
        if (im) {
            XPutImage(D, pm, gc, im, 0, 0, 0, 0, (unsigned) n, (unsigned) n);
            im->data = NULL;            /* ours, freed below */
            XDestroyImage(im);
            made[k] = XRenderCreatePicture(D, pm, a8, 0, NULL);
        }
        XFreeGC(D, gc);
        XFreePixmap(D, pm);             /* the picture keeps it */
    }
    free(px);
    free(rpx);
    DISC[i].r = r, DISC[i].ring = ring;
    DISC[i].disc = made[0];
    DISC[i].ring_pic = made[1];
    *ring_pic = made[1];
    return made[0];
}

/* its corners' radius in pixels: 0 for square ones */
static int corner_r(CWin *w)
{
    if (!w->round || RADIUS <= 0)
        return 0;
    int ww = w->w + 2 * w->bw, hh = w->h + 2 * w->bw, r = RADIUS;
    if (r > ww / 2)
        r = ww / 2;
    if (r > hh / 2)
        r = hh / 2;
    return r < 1 ? 0 : r;
}

static XserverRegion extents(CWin *w);

/* its place on the screen and its body, made again only when one of them changed */
static void regions(CWin *w)
{
    int ww = w->w + 2 * w->bw, hh = w->h + 2 * w->bw, r = corner_r(w);
    if (w->ext_c && w->kx == w->x && w->ky == w->y && w->kw == ww && w->kh == hh && w->kr == r &&
        w->kshape == w->shape_serial && w->koreg == w->oreg_serial)
        return;
    if (w->ext_c)
        XFixesDestroyRegion(D, w->ext_c);
    if (w->body_c)
        XFixesDestroyRegion(D, w->body_c);
    if (w->opq_c)
        XFixesDestroyRegion(D, w->opq_c);
    w->opq_c = None;
    w->ext_c = extents(w);
    w->body_c = XFixesCreateRegion(D, NULL, 0);
    XFixesCopyRegion(D, w->body_c, w->ext_c);
    if (r) {
        XRectangle c[4] = {
            { (short) w->x, (short) w->y, (unsigned short) r, (unsigned short) r },
            { (short) (w->x + ww - r), (short) w->y, (unsigned short) r, (unsigned short) r },
            { (short) w->x, (short) (w->y + hh - r), (unsigned short) r, (unsigned short) r },
            { (short) (w->x + ww - r), (short) (w->y + hh - r), (unsigned short) r, (unsigned short) r },
        };
        XserverRegion cr = XFixesCreateRegion(D, c, 4);
        XFixesSubtractRegion(D, w->body_c, w->body_c, cr);
        XFixesDestroyRegion(D, cr);
    }
    if (w->oreg) {              /* the part it says is opaque, on the screen, never past its body */
        w->opq_c = XFixesCreateRegion(D, NULL, 0);
        XFixesCopyRegion(D, w->opq_c, w->oreg);
        XFixesTranslateRegion(D, w->opq_c, w->x + w->bw, w->y + w->bw);
        XFixesIntersectRegion(D, w->opq_c, w->opq_c, w->body_c);
    }
    w->kx = w->x, w->ky = w->y, w->kw = ww, w->kh = hh, w->kr = r, w->kshape = w->shape_serial;
    w->koreg = w->oreg_serial;
}

static void free_regions(CWin *w)
{
    if (w->ext_c)
        XFixesDestroyRegion(D, w->ext_c);
    if (w->body_c)
        XFixesDestroyRegion(D, w->body_c);
    if (w->opq_c)
        XFixesDestroyRegion(D, w->opq_c);
    if (w->oreg)
        XFixesDestroyRegion(D, w->oreg);
    w->ext_c = w->body_c = w->opq_c = w->oreg = None;
}

/* what of it hides everything below, when it's shown, has drawn and isn't fading: its body, or for
 * a see-through kind (ARGB) the part it says is opaque; else None */
static XserverRegion opaque_of(CWin *w)
{
    if (!w->mapped || !w->damaged || w->input_only || w->fade || w->ghost)
        return None;
    if (w->argb && !w->oreg)
        return None;
    regions(w);
    return w->argb ? w->opq_c : w->body_c;
}

static Window (*CLIENT_Q)(Window frame);   /* set by comp_client_query, below */
static void read_slow(struct CWin *w);
static void drop_held(struct CWin *w);

/* _NET_WM_OPAQUE_REGION: on the program's window in a frame (where it is in the frame counted
 * in), on the window itself otherwise. Only see-through windows need it. */
static void read_opaque(CWin *w)
{
    if (w->oreg)
        XFixesDestroyRegion(D, w->oreg);
    w->oreg = None;
    w->oreg_serial++;
    if (!w->argb || w->input_only || w->ghost)
        return;
    Window src = w->framed && CLIENT_Q ? CLIENT_Q(w->id) : w->id;
    if (!src)
        return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);     /* the program may be gone */
    TRAPPED = 0;
    Atom type;
    int fmt;
    unsigned long n = 0, after;
    unsigned char *data = NULL;
    int ox = 0, oy = 0;
    if (src != w->id) {
        XWindowAttributes wa;
        if (XGetWindowAttributes(D, src, &wa))
            ox = wa.x + wa.border_width, oy = wa.y + wa.border_width;
    }
    if (XGetWindowProperty(D, src, OPAQUE_REGION, 0, 4 * 256, False, XA_CARDINAL, &type, &fmt, &n, &after,
                           &data) == Success && data && fmt == 32 && n >= 4 && !TRAPPED) {
        long *v = (long *) data;
        int nr = (int) (n / 4);
        XRectangle *rc = calloc((size_t) nr, sizeof *rc);
        for (int i = 0; rc && i < nr; i++) {
            rc[i].x = (short) (v[4 * i] + ox);
            rc[i].y = (short) (v[4 * i + 1] + oy);
            rc[i].width = (unsigned short) (v[4 * i + 2] > 0 ? v[4 * i + 2] : 0);
            rc[i].height = (unsigned short) (v[4 * i + 3] > 0 ? v[4 * i + 3] : 0);
        }
        if (rc)
            w->oreg = XFixesCreateRegion(D, rc, nr);
        free(rc);
    }
    if (data)
        XFree(data);
    XSetErrorHandler(old);
}

/* a window's shadow: its outline (round corners too) blurred, as alpha, SHADOW_R larger all round;
 * made again only when its size changes */
static void free_shadow(CWin *w)
{
    if (w->shadow)
        XRenderFreePicture(D, w->shadow);
    w->shadow = None;
}

static void blur_line(unsigned char *p, int n, int stride, int r, unsigned char *tmp)
{
    /* a box blur, radius r, along one row or column (three of them come close to a gaussian) */
    int sum = 0, win = 2 * r + 1;
    for (int i = -r; i <= r; i++)
        sum += i >= 0 && i < n ? p[i * stride] : 0;
    for (int i = 0; i < n; i++) {
        tmp[i] = (unsigned char) (sum / win);
        int out = i - r, in = i + r + 1;
        sum -= out >= 0 ? p[out * stride] : 0;
        sum += in < n ? p[in * stride] : 0;
    }
    for (int i = 0; i < n; i++)
        p[i * stride] = tmp[i];
}

static Picture shadow_of(CWin *w)
{
    int ww = w->w + 2 * w->bw, hh = w->h + 2 * w->bw, R = SHADOW_R;
    int W = ww + 2 * R, H = hh + 2 * R;
    if (w->shadow && w->shadow_w == W && w->shadow_h == H)
        return w->shadow;
    free_shadow(w);
    if (ww < 1 || hh < 1 || W > 16384 || H > 16384)
        return None;
    unsigned char *a = calloc((size_t) W * (size_t) H, 1), *tmp = malloc((size_t) (W > H ? W : H));
    if (!a || !tmp) {
        free(a);
        free(tmp);
        return None;
    }
    int rad = RADIUS < ww / 2 && RADIUS < hh / 2 ? RADIUS : 0;
    for (int y = 0; y < hh; y++)        /* the outline: the window, its corners round */
        for (int x = 0; x < ww; x++) {
            int cx = x < rad ? rad - x : x >= ww - rad ? x - (ww - rad - 1) : 0;
            int cy = y < rad ? rad - y : y >= hh - rad ? y - (hh - rad - 1) : 0;
            if (cx && cy && cx * cx + cy * cy > rad * rad)
                continue;
            a[(size_t) (y + R) * (size_t) W + (size_t) (x + R)] = 255;
        }
    int br = R / 3 > 1 ? R / 3 : 1;
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < H; y++)
            blur_line(a + (size_t) y * (size_t) W, W, 1, br, tmp);
        for (int x = 0; x < W; x++)
            blur_line(a + x, H, W, br, tmp);
    }
    free(tmp);
    /* eased: as dark as before right at the window, but the far end thins out gently to nothing
     * instead of stopping (smoothstep, 3t² − 2t³) */
    static unsigned char EASE[256];
    if (!EASE[255])
        for (int i = 0; i < 256; i++) {
            double t = i / 255.0;
            EASE[i] = (unsigned char) (255 * t * t * (3 - 2 * t) + 0.5);
        }
    for (size_t i = 0; i < (size_t) W * (size_t) H; i++)
        a[i] = EASE[a[i]];
    Pixmap pm = XCreatePixmap(D, ROOT, (unsigned) W, (unsigned) H, 8);
    GC gc = XCreateGC(D, pm, 0, NULL);
    XImage *im = XCreateImage(D, DefaultVisual(D, DefaultScreen(D)), 8, ZPixmap, 0, (char *) a, (unsigned) W,
                              (unsigned) H, 8, W);
    if (im) {
        XPutImage(D, pm, gc, im, 0, 0, 0, 0, (unsigned) W, (unsigned) H);
        XDestroyImage(im);              /* frees a */
    } else {
        free(a);
    }
    XFreeGC(D, gc);
    w->shadow = XRenderCreatePicture(D, pm, XRenderFindStandardFormat(D, PictStandardA8), 0, NULL);
    XFreePixmap(D, pm);
    w->shadow_w = W, w->shadow_h = H;
    return w->shadow;
}

/* how far in it is (0 … 1): fading, by the time since it began */
static double fade_level(CWin *w)
{
    if (!w->fade)
        return 1;
    long ms = ms_since(&w->fade_since);
    double t = ms >= FADE_MS ? 1 : (double) ms / FADE_MS;
    return w->fade > 0 ? t : 1 - t;
}

static void fade_start(CWin *w, int dir)
{
    if (!FADES || !w->framed)
        return;
    w->fade = dir;
    clock_gettime(CLOCK_MONOTONIC, &w->fade_since);
}

void comp_set_radius(int px)
{
    if (px == RADIUS)
        return;
    RADIUS = px < 0 ? 0 : px;
    damage_screen();
}

static int (*ROUND_Q)(Window id, int *ring);
static Window (*CLIENT_Q)(Window frame);
static int WAITING;             /* frames waiting for their program's first drawing */
struct CWin;
static void wait_stop(struct CWin *w);
static int comp_timeout_inner(void);

void comp_client_query(Window (*q)(Window frame))
{
    CLIENT_Q = q;
    for (CWin *w = BOTTOM; w; w = w->above)      /* the windows there before it was told */
        if (!w->input_only && !w->ghost) {
            w->framed = CLIENT_Q && CLIENT_Q(w->id) != None;
            read_opaque(w);                     /* now its program's window can be found */
            read_slow(w);
        }
}

void comp_round_query(int (*q)(Window id, int *ring))
{
    ROUND_Q = q;
}

void comp_set_round(Window id, int on, int ring)
{
    CWin *w = find(id);
    if (!w || (w->round == on && w->ring == ring))
        return;
    w->round = on;
    w->ring = ring;
    if (w->mapped)
        add_damage(area(w));
}

static void free_picture(CWin *w)
{
    if (w->picture)
        XRenderFreePicture(D, w->picture);
    if (w->pixmap)
        XFreePixmap(D, w->pixmap);
    w->picture = None;
    w->pixmap = None;
}

static void read_shape(CWin *w)
{
    int bs = 0, cs = 0, xb, yb, xc, yc;
    unsigned wb, hb, wc, hc;
    w->shaped = 0;
    w->shape_serial++;
    if (SHAPE_EV && !w->input_only && XShapeQueryExtents(D, w->id, &bs, &xb, &yb, &wb, &hb, &cs, &xc, &yc, &wc, &hc))
        w->shaped = bs;
}

static void add_win(Window id, Window sibling, int on_top)
{
    if (id == OVERLAY || find(id))
        return;
    XWindowAttributes wa;
    if (!XGetWindowAttributes(D, id, &wa))
        return;
    CWin *w = calloc(1, sizeof *w);
    w->id = id;
    w->x = wa.x, w->y = wa.y, w->w = wa.width, w->h = wa.height, w->bw = wa.border_width;
    w->input_only = wa.class == InputOnly;
    w->visual = wa.visual;
    w->round = ROUND_Q && !w->input_only ? ROUND_Q(id, &w->ring) : 0;
    w->framed = CLIENT_Q && !w->input_only && CLIENT_Q(id) != None;
    if (!w->input_only) {
        XRenderPictFormat *f = XRenderFindVisualFormat(D, wa.visual);
        w->argb = f && f->type == PictTypeDirect && f->direct.alphaMask;
        w->damage = XDamageCreate(D, id, XDamageReportNonEmpty);
        if (SHAPE_EV)
            XShapeSelectInput(D, id, ShapeNotifyMask);
        read_shape(w);
    }
    if (on_top)
        link_above(w, TOP ? TOP->id : None);
    else
        link_above(w, sibling);
    if (wa.map_state == IsViewable) {
        w->mapped = 1;
        read_opaque(w);
        read_slow(w);
        w->damaged = 1;         /* windows that were there before us: show what they have */
        if (!w->input_only)
            add_damage(area(w));
    }
}

static void remove_win(CWin *w, int destroyed)
{
    wait_stop(w);
    if (w->fade < 0 && w->picture && !w->ghost) {  /* closing while it fades out: a ghost till done */
        if (w->damage && !destroyed)
            XDamageDestroy(D, w->damage);
        w->damage = None;
        w->ghost = 1;
        return;
    }
    if (w->mapped && !w->input_only)
        add_damage(area(w));
    if (w->damage && !destroyed)
        XDamageDestroy(D, w->damage);   /* a destroyed window takes its Damage with it */
    free_picture(w);
    free_regions(w);
    drop_held(w);
    free_shadow(w);
    unlink_win(w);
    free(w);
}

/* ---- slow programs ---- */
static int class_in(const char *list, const char *cls)
{
    if (!cls || !*cls)
        return 0;
    const char *p = list;
    size_t n = strlen(cls);
    while (*p) {
        while (*p == ',' || *p == ' ')
            p++;
        size_t k = strcspn(p, ", ");
        if (k == n && !strncasecmp(p, cls, n))
            return 1;
        p += k;
    }
    return 0;
}

/* its program's class (WM_CLASS, either half) in the list? */
static void read_slow(CWin *w)
{
    w->slow = 0;
    if (!*SLOW_LIST || w->input_only || w->ghost)
        return;
    Window src = w->framed && CLIENT_Q ? CLIENT_Q(w->id) : w->id;
    if (!src)
        return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    XClassHint ch = { NULL, NULL };
    if (XGetClassHint(D, src, &ch)) {
        w->slow = class_in(SLOW_LIST, ch.res_class) || class_in(SLOW_LIST, ch.res_name);
        XFree(ch.res_name);
        XFree(ch.res_class);
    }
    XSetErrorHandler(old);
}

static void drop_held(CWin *w)
{
    if (w->held)
        XFixesDestroyRegion(D, w->held);
    w->held = None;
}

/* held drawing whose turn has come goes to the screen; ms until the next one is due, or -1 */
static int slow_due(void)
{
    int next = -1;
    for (CWin *w = BOTTOM; w; w = w->above) {
        if (!w->held)
            continue;
        int every = w->id == FOCUS_FRAME ? SLOW_MS_FOCUS : SLOW_MS_BEHIND;
        long ms = ms_since(&w->shown);
        if (ms >= every) {
            add_damage(w->held);        /* takes the region */
            w->held = None;
            clock_gettime(CLOCK_MONOTONIC, &w->shown);
            continue;
        }
        int left = (int) (every - ms);
        if (next < 0 || left < next)
            next = left;
    }
    return next;
}

void comp_set_slow(const char *classes, int fps_focus, int fps_behind)
{
    snprintf(SLOW_LIST, sizeof SLOW_LIST, "%s", classes ? classes : "");
    SLOW_MS_FOCUS = 1000 / (fps_focus > 0 ? fps_focus : 30);
    SLOW_MS_BEHIND = 1000 / (fps_behind > 0 ? fps_behind : 10);
    for (CWin *w = BOTTOM; w; w = w->above) {
        read_slow(w);
        if (!w->slow && w->held) {
            add_damage(w->held);
            w->held = None;
        }
    }
}

void comp_set_focus(Window frame)
{
    FOCUS_FRAME = frame;
}

/* ---- a new frame waits for its program ---- */
static void wait_stop(CWin *w)
{
    if (!w->client)
        return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);     /* the program may be gone */
    XDamageDestroy(D, w->client_damage);
    XSync(D, False);
    XSetErrorHandler(old);
    w->client = None;
    w->client_damage = None;
    WAITING--;
}

/* waited enough (its program drew, or WAIT_MS): shown, if the frame has drawn too */
static void wait_done(CWin *w)
{
    wait_stop(w);
    if (w->mapped && w->first_seen && !w->damaged) {
        w->damaged = 1;
        fade_start(w, 1);
        add_damage(area(w));
    }
}

static void wait_start(CWin *w)
{
    Window client = CLIENT_Q && !w->input_only ? CLIENT_Q(w->id) : None;
    if (!client)
        return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    TRAPPED = 0;
    Damage d = XDamageCreate(D, client, XDamageReportNonEmpty);
    XSync(D, False);
    XSetErrorHandler(old);
    if (TRAPPED)
        return;
    w->client = client;
    w->client_damage = d;
    w->first_seen = 0;
    clock_gettime(CLOCK_MONOTONIC, &w->since);
    WAITING++;
}

/* ---- events ---- */
static void on_map(Window id)
{
    CWin *w = find(id);
    if (!w)
        return;
    w->mapped = 1;
    w->damaged = 0;             /* drawn once it has painted something: no garbage on the screen */
    if (ROUND_Q && !w->input_only)
        w->round = ROUND_Q(id, &w->ring);   /* a frame the WM made meanwhile, a menu marked so */
    w->framed = CLIENT_Q && !w->input_only && CLIENT_Q(id) != None;
    w->fade = 0;                /* shown again while fading out: from the start */
    free_picture(w);
    read_shape(w);
    read_opaque(w);
    read_slow(w);
    drop_held(w);
    wait_stop(w);
    wait_start(w);              /* a WM frame: until its program has drawn too */
}

static void on_unmap(Window id)
{
    CWin *w = find(id);
    if (!w || !w->mapped)
        return;
    wait_stop(w);
    w->mapped = 0;
    drop_held(w);               /* its whole area is drawn anew below anyway */
    if (!w->input_only && w->damaged)
        add_damage(area(w));
    /* it fades out from its last picture, kept until then: only while its program is still in
     * it (minimised, another workspace). Closed, the program's window is gone already and the frame
     * shows only its own grey: that would fade out as an empty box, so it just goes. */
    if (FADES && w->framed && w->damaged && w->picture && CLIENT_Q && CLIENT_Q(w->id) != None) {
        fade_start(w, -1);
        return;
    }
    free_picture(w);            /* Composite drops the hidden picture of a hidden window */
}

static void on_configure(XConfigureEvent *e)
{
    if (e->window == ROOT) {    /* the screen changed size (xrandr) */
        comp_resize(e->width, e->height);
        return;
    }
    CWin *w = find(e->window);
    if (!w)
        return;
    int visible = w->mapped && w->damaged && !w->input_only;
    if (visible)
        add_damage(area(w));                 /* where it was */
    if (w->w != e->width || w->h != e->height || w->bw != e->border_width)
        free_picture(w);                        /* a new size means a new hidden picture */
    w->x = e->x, w->y = e->y, w->w = e->width, w->h = e->height, w->bw = e->border_width;
    unlink_win(w);
    link_above(w, e->above);
    if (visible)
        add_damage(area(w));                 /* where it is now */
}

static void on_damage(XDamageNotifyEvent *e)
{
    CWin *w = find(e->drawable);
    if (!w) {                   /* a waiting frame's program drew: the frame is shown now */
        for (CWin *x = BOTTOM; x && WAITING; x = x->above)
            if (x->client && x->client == e->drawable) {
                XDamageSubtract(D, x->client_damage, None, None);
                wait_done(x);
                return;
            }
        return;
    }
    if (!w->mapped) {
        XDamageSubtract(D, w->damage, None, None);
        return;
    }
    if (w->client) {            /* waiting for its program: noted, not shown yet */
        XDamageSubtract(D, w->damage, None, None);
        w->first_seen = 1;
        return;
    }
    XserverRegion parts;
    if (!w->damaged) {          /* its first drawing since it was shown: all of it */
        w->damaged = 1;
        XDamageSubtract(D, w->damage, None, None);
        parts = area(w);
    } else {
        parts = XFixesCreateRegion(D, NULL, 0);
        XDamageSubtract(D, w->damage, None, parts);     /* what changed, and start counting afresh */
        XFixesTranslateRegion(D, parts, w->x + w->bw, w->y + w->bw);
    }
    /* what opaque windows above it hide, nobody sees: not drawn (a browser or Steam drawing away
     * under another window costs nothing). Its picture stays up to date, so whatever uncovers it
     * later (moving, closing, minimising the one on top) draws it from that. */
    for (CWin *x = w->above; x; x = x->above) {
        XserverRegion o = opaque_of(x);
        if (o)
            XFixesSubtractRegion(D, parts, parts, o);
    }
    if (w->slow) {              /* a slow program: kept until its turn (slow_due) */
        if (w->held) {
            XFixesUnionRegion(D, w->held, w->held, parts);
            XFixesDestroyRegion(D, parts);
        } else {
            w->held = parts;
        }
        slow_due();
        return;
    }
    add_damage(parts);
}

static void present_off(const char *why)
{
    char when[32];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
    fprintf(stderr, "slynx-wm %s: compositor: %s; going on without vsync\n", when, why);
    USE_PRESENT = 0;
    clock_gettime(CLOCK_MONOTONIC, &PRESENT_OFF_SINCE);
    PENDING = 0;
    NBUF_USED = 1;
    CUR = 0;
    BUF[0].busy = 0;
    if (OVERLAY_PICTURE)
        XRenderFreePicture(D, OVERLAY_PICTURE);
    OVERLAY_PICTURE = XRenderCreatePicture(D, OVERLAY, ROOT_FORMAT, 0, NULL);
    damage_screen();
}

static void on_present(XGenericEventCookie *ck)
{
    if (!XGetEventData(D, ck))
        return;
    if (ck->evtype == PresentCompleteNotify) {
        PENDING = 0;
        /* how the frames reach the screen: a flip can't tear, a copy can (it races the display).
         * Said in the session log whenever it changes */
        static int last_mode = -1;
        XPresentCompleteNotifyEvent *ce = ck->data;
        if (ce->kind == PresentCompleteKindPixmap && (int) ce->mode != last_mode) {
            last_mode = (int) ce->mode;
            fprintf(stderr, "slynx-wm: compositor: frames reach the screen by %s\n",
                    ce->mode == PresentCompleteModeFlip ? "flipping (no tearing)"
                    : ce->mode == PresentCompleteModeCopy ? "copying (can tear)"
                    : ce->mode == PresentCompleteModeSuboptimalCopy ? "a suboptimal copy (can tear)"
                    : "skipping");
        }
    } else if (ck->evtype == PresentIdleNotify) {
        XPresentIdleNotifyEvent *ie = ck->data;
        for (int i = 0; i < NBUF_USED; i++)
            if (BUF[i].pixmap == ie->pixmap)
                BUF[i].busy = 0;
    }
    XFreeEventData(D, ck);
}

static void comp_event_inner(XEvent *ev)
{
    switch (ev->type) {
    case Expose:
        /* the overlay lost its picture (some drivers do, coming back from a text console: Ctrl+Alt+F1
         * and back): all of it once more, after the last of the burst; nothing while a game has it */
        if (ev->xexpose.window == OVERLAY && ev->xexpose.count == 0 && !DIRECT)
            damage_screen();
        return;
    case CreateNotify:
        if (ev->xcreatewindow.parent == ROOT)
            add_win(ev->xcreatewindow.window, None, 1);     /* new windows start on top */
        return;
    case DestroyNotify: {
        CWin *w = ev->xdestroywindow.event == ROOT ? find(ev->xdestroywindow.window) : NULL;
        if (w)
            remove_win(w, 1);
        return;
    }
    case MapNotify:
        if (ev->xmap.event == ROOT)
            on_map(ev->xmap.window);
        return;
    case UnmapNotify:
        if (ev->xunmap.event == ROOT)
            on_unmap(ev->xunmap.window);
        return;
    case ReparentNotify:
        if (ev->xreparent.event != ROOT)
            return;
        if (ev->xreparent.parent == ROOT) {
            add_win(ev->xreparent.window, None, 1);
        } else {
            CWin *w = find(ev->xreparent.window);       /* the WM put it into a frame */
            if (w)
                remove_win(w, 0);
        }
        return;
    case ConfigureNotify:
        if (ev->xconfigure.event == ROOT)
            on_configure(&ev->xconfigure);
        return;
    case CirculateNotify: {
        CWin *w = ev->xcirculate.event == ROOT ? find(ev->xcirculate.window) : NULL;
        if (!w)
            return;
        unlink_win(w);
        link_above(w, ev->xcirculate.place == PlaceOnTop ? (TOP ? TOP->id : None) : None);
        if (w->mapped && w->damaged && !w->input_only)
            add_damage(area(w));
        return;
    }
    case GenericEvent:
        if (ev->xcookie.extension == PRESENT_OP)
            on_present(&ev->xcookie);
        return;
    }
    if (ev->type == DAMAGE_EV + XDamageNotify) {
        on_damage((XDamageNotifyEvent *) ev);
    } else if (SHAPE_EV && ev->type == SHAPE_EV + ShapeNotify) {
        XShapeEvent *se = (XShapeEvent *) ev;
        CWin *w = find(se->window);
        if (w && se->kind == ShapeBounding) {
            int visible = w->mapped && w->damaged;
            if (visible)
                add_damage(area(w));         /* the old shape */
            read_shape(w);
            if (visible)
                add_damage(area(w));         /* the new one */
        }
    }
}

/* ---- direct mode: a fullscreen game draws to the screen itself ---- */
static long card_prop(Window w, Atom name)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    long v = -1;
    if (XGetWindowProperty(D, w, name, 0, 1, False, XA_CARDINAL, &type, &format, &n, &after, &data) == Success &&
        data && n == 1 && format == 32)
        v = *(long *) data;
    if (data)
        XFree(data);
    return v;
}

static int is_fullscreen(Window w)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    int yes = 0;
    if (XGetWindowProperty(D, w, NET_STATE, 0, 32, False, XA_ATOM, &type, &format, &n, &after, &data) == Success &&
        data && format == 32)
        for (unsigned long i = 0; i < n; i++)
            yes |= ((Atom *) data)[i] == NET_FULLSCREEN;
    if (data)
        XFree(data);
    return yes;
}

/* 1 direct, 0 composite, -1 nothing said: the window itself, else the program's window inside
 * (slynx-wm's frame holds it) */
static int wants_direct(Window top)
{
    Window ws[2] = { top, None }, r, p, *kids = NULL;
    unsigned n = 0;
    if (XQueryTree(D, top, &r, &p, &kids, &n) && n)
        ws[1] = kids[0];
    if (kids)
        XFree(kids);
    int said = -1;
    for (int i = 0; i < 2 && ws[i]; i++) {
        long b = card_prop(ws[i], BYPASS);
        if (b == 2)
            return 0;
        if (b == 1)
            said = 1;
        if (said < 0 && is_fullscreen(ws[i]))
            said = 1;
    }
    return said;
}

/* minimised: WM_STATE Iconic or _NET_WM_STATE_HIDDEN on the program's window. Wine maps its
 * windows again and says fullscreen again by itself while minimised (Dune, WoW): such a window
 * never gets the screen. */
static int is_minimised(Window w)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    int yes = 0;
    if (XGetWindowProperty(D, w, WM_STATE_ATOM, 0, 2, False, WM_STATE_ATOM, &type, &format, &n, &after, &data) ==
            Success && data && format == 32 && n >= 1)
        yes = ((long *) data)[0] == IconicState;
    if (data)
        XFree(data);
    data = NULL;
    if (!yes && XGetWindowProperty(D, w, NET_STATE, 0, 32, False, XA_ATOM, &type, &format, &n, &after, &data) ==
                    Success && data && format == 32)
        for (unsigned long i = 0; i < n; i++)
            yes |= ((Atom *) data)[i] == NET_HIDDEN;
    if (data)
        XFree(data);
    return yes;
}

/* the program's window: inside slynx-wm's frame, or the window itself */
static Window program_of(CWin *w)
{
    Window c = w->framed && CLIENT_Q ? CLIENT_Q(w->id) : None;
    return c ? c : w->id;
}

static int in_direct_list(Window w)
{
    if (!*DIRECT_LIST)
        return 0;
    XClassHint ch = { NULL, NULL };
    int yes = 0;
    if (XGetClassHint(D, w, &ch)) {
        yes = class_in(DIRECT_LIST, ch.res_class) || class_in(DIRECT_LIST, ch.res_name);
        XFree(ch.res_name);
        XFree(ch.res_class);
    }
    return yes;
}

int comp_is_direct(Window program)
{
    return in_direct_list(program);
}

/* into the session log: when a game went straight to the screen and when the desktop came back
 * (with the window, so a screen that stayed dark can be told apart from one that never switched) */
static Window DIRECT_WIN;

static void log_direct(int on)
{
    char when[32], name[128] = "";
    time_t now = time(NULL);
    strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
    if (on && DIRECT_WIN) {
        Window r, p, *kids = NULL;
        unsigned nk = 0;
        Window w = DIRECT_WIN;
        if (XQueryTree(D, DIRECT_WIN, &r, &p, &kids, &nk) && nk)
            w = kids[0];                /* the program's window inside the frame */
        if (kids)
            XFree(kids);
        char t[110];
        sx_title_of(D, w, t, sizeof t);
        if (*t)
            snprintf(name, sizeof name, " (%s)", t);
    }
    fprintf(stderr, "slynx-wm %s: compositor: %s%s; %s\n", when,
            on ? "fullscreen window goes straight to the screen" : "back to compositing", name,
            USE_PRESENT ? "with vsync" : "without vsync");
}

/* ---- the safety net: what we draw with went bad ---- */
static int BROKEN;              /* set everything up anew: 1 drawing failed (an X error), 2 asked (SIGUSR1),
                                 * 3 Present tried again after present_off */

void comp_x_error(const XErrorEvent *e)
{
    if (!ACTIVE || !e->resourceid)
        return;
    XID id = e->resourceid;
    if (id == OVERLAY || (OVERLAY_PICTURE && id == OVERLAY_PICTURE))
        BROKEN = 1;
    for (int i = 0; i < NBUF; i++)
        if (id == BUF[i].pixmap || id == BUF[i].picture)
            BROKEN = 1;
    for (int i = 0; i < 4; i++)
        if (DISC[i].disc && (id == DISC[i].disc || id == DISC[i].ring_pic))
            BROKEN = 1;
    for (CWin *w = BOTTOM; w; w = w->above)
        if (w->picture && (id == w->picture || id == w->pixmap)) {
            w->picture = w->pixmap = None;  /* already gone at the server: made anew when drawn */
            w->damaged = w->mapped;
            WANT_FRAME = 1;
        }
}

static void make_buffers(void);

void comp_redraw_all(void)
{
    if (ACTIVE && !DIRECT)
        BROKEN = 2;
}

static void rebuild(void)
{
    char when[32];
    time_t now = time(NULL);
    strftime(when, sizeof when, "%H:%M:%S", localtime(&now));
    fprintf(stderr, "slynx-wm %s: compositor: %s; setting it up again\n", when,
            BROKEN == 3 ? "trying Present (vsync) again" : BROKEN == 2 ? "asked to draw everything anew"
                                                                   : "drawing failed");
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);     /* freeing what's gone */
    XGrabServer(D);
    if (OVERLAY_PICTURE)
        XRenderFreePicture(D, OVERLAY_PICTURE);
    OVERLAY_PICTURE = None;
    for (CWin *w = BOTTOM; w; w = w->above) {
        free_picture(w);
        if (w->mapped)
            w->damaged = 1;
    }
    free_discs();
    XCompositeReleaseOverlayWindow(D, ROOT);        /* ours only once: a game must still get it */
    OVERLAY = XCompositeGetOverlayWindow(D, ROOT);
    XserverRegion none = XFixesCreateRegion(D, NULL, 0);
    XFixesSetWindowShapeRegion(D, OVERLAY, ShapeInput, 0, 0, none);
    XFixesDestroyRegion(D, none);
    XSelectInput(D, OVERLAY, ExposureMask);    /* X threw the picture away (back from a text console) */
    if (USE_PRESENT)
        XPresentSelectInput(D, OVERLAY, PresentCompleteNotifyMask | PresentIdleNotifyMask);
    else
        OVERLAY_PICTURE = XRenderCreatePicture(D, OVERLAY, ROOT_FORMAT, 0, NULL);
    make_buffers();                     /* frees the old buffers and makes new ones, all drawn anew */
    XUngrabServer(D);
    XSync(D, False);
    XSetErrorHandler(old);
    BROKEN = 0;
}

static void go_direct(int on)
{
    if (on == DIRECT)
        return;
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    XGrabServer(D);
    if (on) {
        for (CWin *w = BOTTOM; w; w = w->above)
            free_picture(w);            /* their hidden pictures go with the redirection */
        if (OVERLAY_PICTURE) {          /* drawn on the overlay, which we give back now */
            XRenderFreePicture(D, OVERLAY_PICTURE);
            OVERLAY_PICTURE = None;
        }
        XCompositeUnredirectSubwindows(D, ROOT, CompositeRedirectManual);
        XCompositeReleaseOverlayWindow(D, ROOT);
    } else {
        XCompositeRedirectSubwindows(D, ROOT, CompositeRedirectManual);
        OVERLAY = XCompositeGetOverlayWindow(D, ROOT);
        XserverRegion none = XFixesCreateRegion(D, NULL, 0);
        XFixesSetWindowShapeRegion(D, OVERLAY, ShapeInput, 0, 0, none);
        XFixesDestroyRegion(D, none);
        XSelectInput(D, OVERLAY, ExposureMask);
        /* the overlay is a new window now (X made it again): what we draw on must be made anew
         * too, or every frame goes into the one given back and the screen stays as the game left it */
        if (USE_PRESENT)
            XPresentSelectInput(D, OVERLAY, PresentCompleteNotifyMask | PresentIdleNotifyMask);
        else
            OVERLAY_PICTURE = XRenderCreatePicture(D, OVERLAY, ROOT_FORMAT, 0, NULL);
        for (CWin *w = BOTTOM; w; w = w->above)
            if (w->mapped)
                w->damaged = 1;         /* what they have now; they redraw as they get exposed */
        for (int i = 0; i < NBUF; i++)
            BUF[i].busy = 0;
        PENDING = 0;
        damage_screen();
    }
    XUngrabServer(D);
    XSync(D, False);
    XSetErrorHandler(old);
    DIRECT = on;
    log_direct(on);
    /* a sign on the root window, for anyone who wants to know (and for tests): 1 while direct */
    long v = on;
    XChangeProperty(D, ROOT, XInternAtom(D, "_SLYNX_DIRECT", False), XA_CARDINAL, 32, PropModeReplace,
                    (unsigned char *) &v, 1);
    XFlush(D);                          /* switched from the timer, right before the main loop waits */
}

#define DIRECT_DELAY_MS 500
static Window DIRECT_CAND;      /* would go straight to the screen: since DIRECT_CAND_SINCE */
static struct timespec DIRECT_CAND_SINCE;

/* after anything that could change it: the top window, its size, its state */
static void check_direct(void)
{
    CWin *top = NULL;
    for (CWin *w = TOP; w; w = w->below)
        if (w->mapped && !w->input_only && w->x < SW && w->y < SH && w->x + w->w + 2 * w->bw > 0 &&
            w->y + w->h + 2 * w->bw > 0) {
            top = w;
            break;
        }
    int direct = 0;
    if (ALLOW_DIRECT && top && !top->argb && !top->shaped) {
        int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);     /* the program may be gone */
        Window prog = program_of(top);
        if (!is_minimised(prog)) {
            if (top->x <= 0 && top->y <= 0 && top->x + top->w + 2 * top->bw >= SW &&
                top->y + top->h + 2 * top->bw >= SH)
                direct = wants_direct(top->id) == 1;
            if (!direct && in_direct_list(prog) && wants_direct(top->id) != 0)
                direct = 1;     /* wm: direct = …, windowed too (unless it asks never to be) */
        }
        XSetErrorHandler(old);
    }
    if (!direct) {              /* back to compositing: at once */
        DIRECT_CAND = None;
        go_direct(0);
        return;
    }
    if (DIRECT)
        return;
    /* to the screen only once it has stayed so for DIRECT_DELAY_MS (as picom's
     * unredir-if-possible-delay): a game flipping its fullscreen on and off, or Wine mapping a
     * minimised window again, doesn't make the screen switch back and forth */
    if (DIRECT_CAND != top->id) {
        DIRECT_CAND = top->id;
        clock_gettime(CLOCK_MONOTONIC, &DIRECT_CAND_SINCE);
        return;
    }
    if (ms_since(&DIRECT_CAND_SINCE) < DIRECT_DELAY_MS)
        return;
    DIRECT_CAND = None;
    DIRECT_WIN = top->id;
    go_direct(1);
}

void comp_set_direct_list(const char *classes)
{
    snprintf(DIRECT_LIST, sizeof DIRECT_LIST, "%s", classes ? classes : "");
    if (ACTIVE)
        check_direct();
}

void comp_allow_direct(int allow)
{
    ALLOW_DIRECT = allow;
    if (ACTIVE)
        check_direct();
}

int comp_direct(void)
{
    return DIRECT;
}

void comp_event(XEvent *ev)
{
    if (!ACTIVE)
        return;
    comp_event_inner(ev);
    switch (ev->type) {             /* what may make a fullscreen game the top, or not any more */
    case MapNotify: case UnmapNotify: case ConfigureNotify: case CirculateNotify: case DestroyNotify:
    case ReparentNotify:
        check_direct();
        break;
    case PropertyNotify:
        if (ev->xproperty.atom == NET_STATE || ev->xproperty.atom == BYPASS)
            check_direct();
        if (ev->xproperty.atom == OPAQUE_REGION)
            for (CWin *w = BOTTOM; w; w = w->above)
                if (w->argb && !w->input_only && !w->ghost &&
                    (w->id == ev->xproperty.window || (w->framed && CLIENT_Q && CLIENT_Q(w->id) == ev->xproperty.window))) {
                    read_opaque(w);
                    if (w->mapped && w->damaged)
                        add_damage(area(w));
                    break;
                }
        break;
    }
}

/* ---- drawing a frame ---- */
static Picture window_picture(CWin *w)
{
    if (w->picture)
        return w->picture;
    w->pixmap = XCompositeNameWindowPixmap(D, w->id);
    XRenderPictFormat *f = XRenderFindVisualFormat(D, w->visual);
    if (!f)
        f = ROOT_FORMAT;
    XRenderPictureAttributes pa = { .subwindow_mode = IncludeInferiors };
    w->picture = XRenderCreatePicture(D, w->pixmap, f, CPSubwindowMode, &pa);
    return w->picture;
}

/* Alt+Tab's previews (wm.c): the picture it already keeps, scaled down once, into another picture */
int comp_thumbnail(Window id, Picture dst, int x, int y, int bw, int bh)
{
    CWin *w = find(id);
    if (!w || !w->mapped || !w->damaged || w->input_only || w->w < 1 || w->h < 1)
        return 0;
    Picture src = window_picture(w);
    if (!src)
        return 0;
    double sc = (double) bw / w->w < (double) bh / w->h ? (double) bw / w->w : (double) bh / w->h;
    int tw = (int) (w->w * sc), th = (int) (w->h * sc);
    XTransform t = { { { XDoubleToFixed(1 / sc), 0, 0 }, { 0, XDoubleToFixed(1 / sc), 0 },
                       { 0, 0, XDoubleToFixed(1) } } };
    XRenderSetPictureTransform(D, src, &t);
    XRenderSetPictureFilter(D, src, FilterBilinear, NULL, 0);
    XRenderComposite(D, w->argb ? PictOpOver : PictOpSrc, src, None, dst, 0, 0, 0, 0, x + (bw - tw) / 2,
                     y + (bh - th) / 2, (unsigned) tw, (unsigned) th);
    XTransform id1 = { { { XDoubleToFixed(1), 0, 0 }, { 0, XDoubleToFixed(1), 0 }, { 0, 0, XDoubleToFixed(1) } } };
    XRenderSetPictureTransform(D, src, &id1);           /* back as the compositor needs it */
    XRenderSetPictureFilter(D, src, FilterNearest, NULL, 0);
    return 1;
}

/* fades going on: their windows redrawn every frame; a finished one ends (a ghost goes for good);
 * 1 while any is still going */
static int fades_tick(void)
{
    int going = 0;
    for (CWin *w = BOTTOM, *next; w; w = next) {
        next = w->above;
        if (!w->fade)
            continue;
        add_damage(area(w));
        if (ms_since(&w->fade_since) < FADE_MS) {
            going = 1;
            continue;
        }
        int out = w->fade < 0;
        w->fade = 0;
        if (out && w->ghost) {
            w->fade = 0;
            w->ghost = 0;
            remove_win(w, 1);           /* its window is long gone: nothing of it asked of X */
        } else if (out) {
            free_picture(w);            /* as a hidden window's, now that it has faded */
        }
    }
    return going;
}

void comp_set_effects(int shadows, int fades)
{
    if (shadows == SHADOWS && fades == FADES)
        return;
    if (SHADOWS && !shadows)
        damage_screen();                /* the shadows' margins too, before they stop counting */
    SHADOWS = shadows;
    FADES = fades;
    if (!SHADOWS)
        for (CWin *w = BOTTOM; w; w = w->above)
            free_shadow(w);
    damage_screen();
}

int comp_fading(void)
{
    for (CWin *w = BOTTOM; w; w = w->above)
        if (w->fade)
            return 1;
    return 0;
}

void comp_paint(void)
{
    if (!ACTIVE || DIRECT)
        return;
    if (BROKEN)
        rebuild();
    if (comp_fading())
        fades_tick();
    slow_due();
    if (!WANT_FRAME)
        return;
    if (!USE_PRESENT && ms_since(&LAST_COPY) < FRAME_MS)
        return;                 /* no vsync: not more often than the screen shows (comp_timeout_ms) */
    if (USE_PRESENT && (PENDING || BUF[CUR].busy))
        return;                 /* the screen isn't ready for the next frame yet */
    Picture back = BUF[CUR].picture;
    XserverRegion todo = BUF[CUR].todo;

    /* As xfwm4 does it: every pixel that changed is drawn once, by whoever is on top there.
     * 1. Top to bottom: each opaque window's body is copied straight (no blending) into what is
     *    still left to draw, and taken off it: nothing below draws there any more.
     * 2. The desktop, only where no opaque window was.
     * 3. Bottom to top, each in what no opaque window above it hides: shadows, the round corners
     *    (blended, four small squares), see-through windows and fading ones (blended). */
    XserverRegion left = XFixesCreateRegion(D, NULL, 0), part = XFixesCreateRegion(D, NULL, 0);
    XFixesCopyRegion(D, left, todo);
    for (CWin *w = TOP; w; w = w->below) {
        w->clip = None;
        if ((!w->mapped && w->fade >= 0) || !w->damaged || w->input_only)
            continue;           /* hidden (but one fading out is drawn till it's gone) */
        if (w->x >= SW || w->y >= SH || w->x + w->w + 2 * w->bw <= 0 || w->y + w->h + 2 * w->bw <= 0)
            continue;           /* off the screen */
        if (w->ghost && !w->picture)
            continue;
        w->clip = XFixesCreateRegion(D, NULL, 0);
        XFixesCopyRegion(D, w->clip, left);
        XserverRegion body = opaque_of(w);
        if (body) {
            XFixesIntersectRegion(D, part, left, body);
            XFixesSetPictureClipRegion(D, back, 0, 0, part);
            XRenderComposite(D, PictOpSrc, window_picture(w), None, back, 0, 0, 0, 0, w->x, w->y,
                             (unsigned) (w->w + 2 * w->bw), (unsigned) (w->h + 2 * w->bw));
            XFixesSubtractRegion(D, left, left, body);
        }
    }
    XFixesSetPictureClipRegion(D, back, 0, 0, left);
    if (DESKTOP_PIC)
        XRenderComposite(D, PictOpSrc, DESKTOP_PIC, None, back, 0, 0, 0, 0, 0, 0, (unsigned) SW, (unsigned) SH);
    else
        XRenderFillRectangle(D, PictOpSrc, back, &DESKTOP, 0, 0, (unsigned) SW, (unsigned) SH);
    for (CWin *w = BOTTOM; w; w = w->above) {
        if (!w->clip)
            continue;
        XserverRegion body = opaque_of(w);
        regions(w);
        double level = fade_level(w);
        int r = corner_r(w);
        if (SHADOWS && w->framed && w->round) {     /* its shadow first, under it (not under its body) */
            Picture sp = shadow_of(w);
            if (sp) {
                XFixesCopyRegion(D, part, w->clip);
                if (body)
                    XFixesSubtractRegion(D, part, part, body);
                XFixesSetPictureClipRegion(D, back, 0, 0, part);
                XRenderColor k = { 0, 0, 0, (unsigned short) (0xffff * SHADOW_ALPHA * level) };
                Picture ink = XRenderCreateSolidFill(D, &k);
                XRenderComposite(D, PictOpOver, ink, sp, back, 0, 0, 0, 0, w->x - SHADOW_R,
                                 w->y - SHADOW_R + SHADOW_DY, (unsigned) w->shadow_w, (unsigned) w->shadow_h);
                XRenderFreePicture(D, ink);
            }
        }
        Picture p = window_picture(w);
        Picture alpha = None;
        if (level < 1) {
            XRenderColor k = { 0, 0, 0, (unsigned short) (0xffff * level) };
            alpha = XRenderCreateSolidFill(D, &k);
        }
        if (body != w->body_c) {    /* see-through or fading: its body blended over what's below,
                                     * but for the part it says is opaque (copied in step 1) */
            XFixesIntersectRegion(D, part, w->clip, w->body_c);
            if (body)
                XFixesSubtractRegion(D, part, part, body);
            XFixesSetPictureClipRegion(D, back, 0, 0, part);
            XRenderComposite(D, PictOpOver, p, alpha, back, 0, 0, 0, 0, w->x, w->y,
                             (unsigned) (w->w + 2 * w->bw), (unsigned) (w->h + 2 * w->bw));
        }
        if (r) {                /* the corners: its own pixels inside the curve, blended */
            XFixesIntersectRegion(D, part, w->clip, w->ext_c);
            XFixesSubtractRegion(D, part, part, w->body_c);
            XFixesSetPictureClipRegion(D, back, 0, 0, part);
            Picture ring_pic, disc = disc_of(r, w->ring, &ring_pic);
            int ww = w->w + 2 * w->bw, hh = w->h + 2 * w->bw;
            Pixmap tp = None;
            Picture tmp = None;
            if (disc && alpha) {    /* fading: the corner cut out first, then made see-through */
                tp = XCreatePixmap(D, ROOT, (unsigned) r, (unsigned) r, 32);
                tmp = XRenderCreatePicture(D, tp, XRenderFindStandardFormat(D, PictStandardARGB32), 0, NULL);
            }
            for (int c = 0; disc && c < 4; c++) {
                int right = c & 1, bottom = c >> 1;
                int sx = right ? ww - r : 0, sy = bottom ? hh - r : 0, mx = right ? r : 0, my = bottom ? r : 0;
                if (tmp) {
                    XRenderColor clear = { 0, 0, 0, 0 };
                    XRenderFillRectangle(D, PictOpSrc, tmp, &clear, 0, 0, (unsigned) r, (unsigned) r);
                    XRenderComposite(D, PictOpOver, p, disc, tmp, sx, sy, mx, my, 0, 0, (unsigned) r, (unsigned) r);
                    XRenderComposite(D, PictOpOver, tmp, alpha, back, 0, 0, 0, 0, w->x + sx, w->y + sy,
                                     (unsigned) r, (unsigned) r);
                    continue;
                }
                XRenderComposite(D, PictOpOver, p, disc, back, sx, sy, mx, my, w->x + sx, w->y + sy,
                                 (unsigned) r, (unsigned) r);
                if (ring_pic && BORDER_FILL)    /* the border round the corner too */
                    XRenderComposite(D, PictOpOver, BORDER_FILL, ring_pic, back, 0, 0, mx, my, w->x + sx,
                                     w->y + sy, (unsigned) r, (unsigned) r);
            }
            if (tmp) {
                XRenderFreePicture(D, tmp);
                XFreePixmap(D, tp);
            }
        }
        if (alpha)
            XRenderFreePicture(D, alpha);
        XFixesDestroyRegion(D, w->clip);
        w->clip = None;
    }
    XFixesDestroyRegion(D, left);
    XFixesDestroyRegion(D, part);
    XFixesSetPictureClipRegion(D, back, 0, 0, None);

    if (USE_PRESENT) {
        /* show it at the next vertical blank (target 0, divisor 1: the very next one) */
        XserverRegion update = XFixesCreateRegion(D, NULL, 0);
        XFixesCopyRegion(D, update, todo);
        XPresentPixmap(D, OVERLAY, BUF[CUR].pixmap, ++PRESENT_SERIAL, None, update, 0, 0, None, None, None,
                       PresentOptionNone, 0, 1, 0, NULL, 0);
        XFixesDestroyRegion(D, update);
        BUF[CUR].busy = 1;
        PENDING = 1;
        clock_gettime(CLOCK_MONOTONIC, &PENDING_SINCE);
    } else {
        XFixesSetPictureClipRegion(D, OVERLAY_PICTURE, 0, 0, todo);
        XRenderComposite(D, PictOpSrc, back, None, OVERLAY_PICTURE, 0, 0, 0, 0, 0, 0, (unsigned) SW, (unsigned) SH);
        clock_gettime(CLOCK_MONOTONIC, &LAST_COPY);
    }
    XFixesSetRegion(D, todo, NULL, 0);
    WANT_FRAME = 0;
    CUR = (CUR + 1) % NBUF_USED;
}

/* the screen switched off (DPMS): no vertical blanks, so Present doesn't answer until it's on again */
static int screen_off(void)
{
    int ev, err;
    CARD16 level;
    BOOL on;
    return DPMSQueryExtension(D, &ev, &err) && DPMSInfo(D, &level, &on) && on && level != DPMSModeOn;
}

/* frames that waited WAIT_MS for their program: shown anyway; ms until the next one is due, or -1 */
static int waits_due(void)
{
    int next = -1;
    for (CWin *w = BOTTOM; w && WAITING; w = w->above) {
        if (!w->client)
            continue;
        long ms = ms_since(&w->since);
        if (ms >= WAIT_MS) {
            wait_done(w);
            continue;
        }
        int left = (int) (WAIT_MS - ms);
        if (next < 0 || left < next)
            next = left;
    }
    return next;
}

int comp_timeout_ms(void)
{
    if (!ACTIVE || DIRECT)
        return -1;
    int cand = -1;
    if (DIRECT_CAND) {          /* a window waiting to go straight to the screen */
        long left = DIRECT_DELAY_MS - ms_since(&DIRECT_CAND_SINCE);
        if (left <= 0) {
            check_direct();
            if (DIRECT)
                return -1;
        }
        if (DIRECT_CAND) {
            left = DIRECT_DELAY_MS - ms_since(&DIRECT_CAND_SINCE);
            cand = (int) (left > 0 ? left : 1);
        }
    }
    int wait = WAITING ? waits_due() : -1;
    int t = comp_timeout_inner();
    t = wait >= 0 && (t < 0 || wait < t) ? wait : t;
    int slow = slow_due();
    t = slow >= 0 && (t < 0 || slow < t) ? slow : t;
    return cand >= 0 && (t < 0 || cand < t) ? cand : t;
}

static int comp_timeout_inner(void)
{
    if (!USE_PRESENT) {                         /* copying since present_off: try Present again */
        int next = -1;                          /* a frame waiting for its turn (FRAME_MS) */
        if (WANT_FRAME || comp_fading()) {      /* a fade needs its next step too, nothing else wakes us */
            long left = FRAME_MS - ms_since(&LAST_COPY);
            next = left > 0 ? (int) left : 0;
        }
        if (!HAS_PRESENT || getenv("SLYNX_NO_PRESENT"))
            return next;
        if (ms_since(&PRESENT_OFF_SINCE) < 10000 || screen_off())
            return next >= 0 && next < 1000 ? next : 1000;
        USE_PRESENT = 1;
        NBUF_USED = NBUF;
        BROKEN = 3;                             /* comp_paint sets it up with Present again */
        WANT_FRAME = 1;
        return 0;
    }
    if (comp_fading())                          /* a fade goes on: a frame every 16 ms */
        return 16;
    if (!PENDING)
        return -1;
    if (ms_since(&PENDING_SINCE) > 1000) {      /* a frame that never arrived: never freeze */
        if (screen_off()) {                     /* not an error: it answers once the screen is on */
            clock_gettime(CLOCK_MONOTONIC, &PENDING_SINCE);
            return 1000;
        }
        present_off("the screen stopped answering Present");
        return 0;
    }
    return 100;
}

void comp_set_desktop(XRenderColor desktop)
{
    DESKTOP = desktop;
    DESKTOP.alpha = 0xffff;
    if (ACTIVE)
        damage_screen();
}

void comp_set_desktop_picture(Picture pic)
{
    DESKTOP_PIC = pic;
    if (ACTIVE)
        damage_screen();
}

int comp_active(void)
{
    return ACTIVE;
}

/* ---- the back buffers, for the screen's size ---- */
static void make_buffers(void)
{
    for (int i = 0; i < NBUF; i++) {
        if (BUF[i].picture)
            XRenderFreePicture(D, BUF[i].picture);
        if (BUF[i].pixmap)
            XFreePixmap(D, BUF[i].pixmap);
        BUF[i].pixmap = XCreatePixmap(D, ROOT, (unsigned) SW, (unsigned) SH, (unsigned) DEPTH);
        BUF[i].picture = XRenderCreatePicture(D, BUF[i].pixmap, ROOT_FORMAT, 0, NULL);
        if (!BUF[i].todo)
            BUF[i].todo = XFixesCreateRegion(D, NULL, 0);
        BUF[i].busy = 0;
    }
    XRectangle all = { 0, 0, (unsigned short) SW, (unsigned short) SH };
    if (SCREEN_REGION)
        XFixesSetRegion(D, SCREEN_REGION, &all, 1);
    else
        SCREEN_REGION = XFixesCreateRegion(D, &all, 1);
    CUR = 0;
    PENDING = 0;
    damage_screen();
}

static void comp_resize(int w, int h)
{
    if (w == SW && h == SH)
        return;
    SW = w, SH = h;
    read_refresh();     /* another screen or mode may have come with it */
    make_buffers();     /* the overlay follows the root window's size by itself */
}

/* ---- starting ---- */
int comp_start(Display *dpy, int screen, XRenderColor desktop)
{
    D = dpy;
    ROOT = RootWindow(D, screen);
    DESKTOP = desktop;
    DESKTOP.alpha = 0xffff;
    SW = DisplayWidth(D, screen);
    SH = DisplayHeight(D, screen);
    DEPTH = DefaultDepth(D, screen);
    ROOT_FORMAT = XRenderFindVisualFormat(D, DefaultVisual(D, screen));
    read_refresh();

    int ev, err, maj = 0, min = 0;
    if (!XCompositeQueryExtension(D, &ev, &err) || (XCompositeQueryVersion(D, &maj, &min), maj == 0 && min < 3)) {
        fprintf(stderr, "slynx-wm: compositor: X has no Composite 0.3; not compositing\n");
        return 0;
    }
    if (!XDamageQueryExtension(D, &DAMAGE_EV, &err) || !XFixesQueryExtension(D, &ev, &err) || !ROOT_FORMAT) {
        fprintf(stderr, "slynx-wm: compositor: X has no Damage, XFixes or Render; not compositing\n");
        return 0;
    }
    maj = 2, min = 0;
    if (!XFixesQueryVersion(D, &maj, &min) || maj < 2) {
        fprintf(stderr, "slynx-wm: compositor: X has no XFixes 2; not compositing\n");
        return 0;
    }
    if (!XShapeQueryExtension(D, &SHAPE_EV, &err))
        SHAPE_EV = 0;
    USE_PRESENT = HAS_PRESENT = XPresentQueryExtension(D, &PRESENT_OP, &ev, &err);
    if (getenv("SLYNX_NO_PRESENT"))     /* for tests: the way without vsync, as after present_off */
        USE_PRESENT = 0;
    NET_STATE = XInternAtom(D, "_NET_WM_STATE", False);
    NET_FULLSCREEN = XInternAtom(D, "_NET_WM_STATE_FULLSCREEN", False);
    BYPASS = XInternAtom(D, "_NET_WM_BYPASS_COMPOSITOR", False);
    OPAQUE_REGION = XInternAtom(D, "_NET_WM_OPAQUE_REGION", False);
    NET_HIDDEN = XInternAtom(D, "_NET_WM_STATE_HIDDEN", False);
    WM_STATE_ATOM = XInternAtom(D, "WM_STATE", False);

    /* only one compositor per screen: whoever owns _NET_WM_CM_S<n> is it */
    char name[32];
    snprintf(name, sizeof name, "_NET_WM_CM_S%d", screen);
    CM_ATOM = XInternAtom(D, name, False);
    if (XGetSelectionOwner(D, CM_ATOM) != None) {
        fprintf(stderr, "slynx-wm: compositor: another compositor runs on this screen; not compositing\n");
        return 0;
    }
    Window owner = XCreateSimpleWindow(D, ROOT, -1, -1, 1, 1, 0, 0, 0);
    XChangeProperty(D, owner, XInternAtom(D, "_NET_WM_NAME", False), XInternAtom(D, "UTF8_STRING", False), 8,
                    PropModeReplace, (unsigned char *) "slynx", 5);
    XSetSelectionOwner(D, CM_ATOM, owner, CurrentTime);

    /* every window on the desktop now draws into its own hidden picture */
    int (*old)(Display *, XErrorEvent *) = XSetErrorHandler(trap);
    TRAPPED = 0;
    XGrabServer(D);
    XCompositeRedirectSubwindows(D, ROOT, CompositeRedirectManual);
    XSync(D, False);
    if (TRAPPED) {
        XUngrabServer(D);
        XSetErrorHandler(old);
        XSetSelectionOwner(D, CM_ATOM, None, CurrentTime);
        XDestroyWindow(D, owner);
        fprintf(stderr, "slynx-wm: compositor: another program already redirects the windows; not compositing\n");
        return 0;
    }
    XSetErrorHandler(old);

    /* the overlay: over everything, we draw there; clicks go straight through it */
    OVERLAY = XCompositeGetOverlayWindow(D, ROOT);
    XserverRegion none = XFixesCreateRegion(D, NULL, 0);
    XFixesSetWindowShapeRegion(D, OVERLAY, ShapeInput, 0, 0, none);
    XFixesDestroyRegion(D, none);
    XSelectInput(D, OVERLAY, ExposureMask);    /* X threw the picture away (back from a text console) */

    if (USE_PRESENT)
        XPresentSelectInput(D, OVERLAY, PresentCompleteNotifyMask | PresentIdleNotifyMask);
    else
        OVERLAY_PICTURE = XRenderCreatePicture(D, OVERLAY, ROOT_FORMAT, 0, NULL);
    NBUF_USED = USE_PRESENT ? NBUF : 1;
    ACTIVE = 1;
    make_buffers();

    /* the windows already there, bottom to top */
    Window r, p, *kids;
    unsigned n;
    if (XQueryTree(D, ROOT, &r, &p, &kids, &n)) {
        for (unsigned i = 0; i < n; i++)
            add_win(kids[i], None, 1);
        XFree(kids);
    }
    XUngrabServer(D);
    if (!USE_PRESENT)
        fprintf(stderr, "slynx-wm: compositor: X has no Present; going on without vsync\n");
    return 1;
}
