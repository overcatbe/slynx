/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia: the part of the screen to record, chosen by hand. The screen stands still, dimmed;
 * drag a frame, or click a window for just it, Enter for all of it, Esc or the right button for
 * nothing. A copy of slynxshot's (apps/shot/shot.c), so both work the same; slynxshot keeps its own. */
#include "media.h"
#include <X11/Xutil.h>
#include <stdlib.h>
#include <unistd.h>

/* ---- the screen as it is now ---- */
static int mask_shift(unsigned long m)
{
    int s = 0;
    while (m && !(m & 1))
        m >>= 1, s++;
    return s;
}

static int mask_bits(unsigned long m)
{
    int b = 0;
    for (; m; m >>= 1)
        b += (int) (m & 1);
    return b;
}

uint32_t *pick_screen_grab(SxApp *app, int *sw, int *sh)
{
    Display *D = app->dpy;
    int SW = DisplayWidth(D, app->screen), SH = DisplayHeight(D, app->screen);
    XImage *im = XGetImage(D, app->root, 0, 0, (unsigned) SW, (unsigned) SH, AllPlanes, ZPixmap);
    if (!im)
        return NULL;
    uint32_t *PX = malloc((size_t) SW * (size_t) SH * 4);
    if (!PX) {
        XDestroyImage(im);
        return NULL;
    }
    unsigned long m[3] = { im->red_mask, im->green_mask, im->blue_mask };
    int shf[3], bits[3];
    for (int i = 0; i < 3; i++)
        shf[i] = mask_shift(m[i]), bits[i] = mask_bits(m[i]);
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            unsigned long p = XGetPixel(im, x, y);
            uint32_t c = 0xff000000u;
            for (int i = 0; i < 3; i++) {
                unsigned v = (unsigned) ((p & m[i]) >> shf[i]);
                if (bits[i] < 8)
                    v = bits[i] ? v * 255 / ((1u << bits[i]) - 1) : 0;
                else if (bits[i] > 8)
                    v >>= bits[i] - 8;
                c |= (uint32_t) v << (16 - 8 * i);
            }
            PX[(size_t) y * (size_t) SW + (size_t) x] = c;
        }
    XDestroyImage(im);
    *sw = SW, *sh = SH;
    return PX;
}

/* ---- choosing ---- */
typedef struct {
    SxApp *A;
    Display *D;
    const uint32_t *PX;
    int SW, SH;
    Window WIN;
    Pixmap BRIGHT, DIM, BACK;
    GC G;
    int DOWN, DX, DY, CX, CY;           /* the drag: from, to */
    SxCanvas HINT;
    int HINT_W, HINT_H;
} Pick;

static Pixmap to_pixmap(Pick *k, double light)
{
    Display *D = k->D;
    int SW = k->SW, SH = k->SH;
    XImage *im = XCreateImage(D, k->A->visual, (unsigned) k->A->depth, ZPixmap, 0, NULL, (unsigned) SW, (unsigned) SH,
                              32, 0);
    if (!im)
        return None;
    im->data = malloc((size_t) im->bytes_per_line * (size_t) SH);
    if (!im->data) {
        XDestroyImage(im);
        return None;
    }
    unsigned long m[3] = { im->red_mask, im->green_mask, im->blue_mask };
    int sh[3], bits[3];
    for (int i = 0; i < 3; i++)
        sh[i] = mask_shift(m[i]), bits[i] = mask_bits(m[i]);
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            uint32_t c = k->PX[(size_t) y * (size_t) SW + (size_t) x];
            unsigned long p = 0;
            for (int i = 0; i < 3; i++) {
                unsigned v = (unsigned) (((c >> (16 - 8 * i)) & 0xff) * light);
                p |= ((unsigned long) (bits[i] >= 8 ? v << (bits[i] - 8) : v >> (8 - bits[i])) << sh[i]) & m[i];
            }
            XPutPixel(im, x, y, p);
        }
    Pixmap pm = XCreatePixmap(D, k->A->root, (unsigned) SW, (unsigned) SH, (unsigned) k->A->depth);
    XPutImage(D, pm, k->G, im, 0, 0, 0, 0, (unsigned) SW, (unsigned) SH);
    XDestroyImage(im);
    return pm;
}

static void sel_rect(Pick *k, int *x, int *y, int *w, int *h)
{
    *x = k->DX < k->CX ? k->DX : k->CX;
    *y = k->DY < k->CY ? k->DY : k->CY;
    *w = abs(k->CX - k->DX) + 1;
    *h = abs(k->CY - k->DY) + 1;
}

static void paint(Pick *k)
{
    Display *D = k->D;
    XCopyArea(D, k->DIM, k->BACK, k->G, 0, 0, (unsigned) k->SW, (unsigned) k->SH, 0, 0);
    if (k->DOWN) {
        int x, y, w, h;
        sel_rect(k, &x, &y, &w, &h);
        XCopyArea(D, k->BRIGHT, k->BACK, k->G, x, y, (unsigned) w, (unsigned) h, x, y);
        XSetForeground(D, k->G, k->A->theme.accent.pixel);
        XSetLineAttributes(D, k->G, (unsigned) (sx_px(k->A, 2) > 0 ? sx_px(k->A, 2) : 1), LineSolid, CapButt,
                           JoinMiter);
        XDrawRectangle(D, k->BACK, k->G, x, y, (unsigned) (w > 1 ? w - 1 : 1), (unsigned) (h > 1 ? h - 1 : 1));
    } else if (k->HINT_W) {             /* what to do, at the top, until the drag begins */
        XCopyArea(D, k->HINT.pix, k->BACK, k->G, 0, 0, (unsigned) k->HINT_W, (unsigned) k->HINT_H,
                  (k->SW - k->HINT_W) / 2, sx_px(k->A, 24));
    }
    XCopyArea(D, k->BACK, k->WIN, k->G, 0, 0, (unsigned) k->SW, (unsigned) k->SH, 0, 0);
}

static void make_hint(Pick *k, const char *s)
{
    if (!s || !*s)
        return;
    SxApp *A = k->A;
    int pad = sx_px(A, 12);
    k->HINT_W = sx_text_width(A, A->font, s) + 2 * pad;
    k->HINT_H = sx_font_height(A->font) + 2 * pad;
    sx_canvas_resize(&k->HINT, A, A->root, k->HINT_W, k->HINT_H);
    sx_fill(&k->HINT, &A->theme.border, 0, 0, k->HINT_W, k->HINT_H);
    sx_fill(&k->HINT, &A->theme.surface, 1, 1, k->HINT_W - 2, k->HINT_H - 2);
    sx_text(&k->HINT, A->font, &A->theme.fg, pad, pad, s);
}

/* the top window (a frame, with its title) under x, y: its box; 0 if only the desktop is there */
static int window_at(Pick *k, int px, int py, int *x, int *y, int *w, int *h)
{
    Display *D = k->D;
    Window r, p, *kids;
    unsigned n;
    if (!XQueryTree(D, k->A->root, &r, &p, &kids, &n))
        return 0;
    int found = 0;
    for (int i = (int) n - 1; i >= 0 && !found; i--) {
        XWindowAttributes wa;
        if (kids[i] == k->WIN || !XGetWindowAttributes(D, kids[i], &wa) || wa.map_state != IsViewable ||
            wa.class != InputOutput || wa.override_redirect)
            continue;
        int bw = wa.border_width;
        if (px >= wa.x && py >= wa.y && px < wa.x + wa.width + 2 * bw && py < wa.y + wa.height + 2 * bw) {
            *x = wa.x, *y = wa.y, *w = wa.width + 2 * bw, *h = wa.height + 2 * bw;
            found = 1;
        }
    }
    XFree(kids);
    if (!found)
        return 0;
    /* on the screen only */
    if (*x < 0)
        *w += *x, *x = 0;
    if (*y < 0)
        *h += *y, *y = 0;
    if (*x + *w > k->SW)
        *w = k->SW - *x;
    if (*y + *h > k->SH)
        *h = k->SH - *y;
    return *w > 0 && *h > 0;
}

/* 1 with the part chosen in x, y, w, h; 0: cancelled */
static int choose(Pick *k, const char *title, int *x, int *y, int *w, int *h)
{
    Display *D = k->D;
    SxApp *A = k->A;
    int SW = k->SW, SH = k->SH;
    XSetWindowAttributes wa = { .override_redirect = True, .background_pixmap = None,
                                .event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                                              KeyPressMask | ExposureMask };
    k->WIN = XCreateWindow(D, A->root, 0, 0, (unsigned) SW, (unsigned) SH, 0, CopyFromParent, InputOutput,
                           CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, &wa);
    XStoreName(D, k->WIN, title);
    k->G = XCreateGC(D, k->WIN, 0, NULL);
    k->BRIGHT = to_pixmap(k, 1.0);
    k->DIM = to_pixmap(k, 0.55);
    k->BACK = XCreatePixmap(D, A->root, (unsigned) SW, (unsigned) SH, (unsigned) A->depth);
    if (!k->BRIGHT || !k->DIM)
        return 0;
    XDefineCursor(D, k->WIN, XCreateFontCursor(D, 34 /* XC_crosshair */));
    XMapRaised(D, k->WIN);
    /* the keyboard and the mouse are ours; the window manager may still hold the keyboard for a
     * moment (Super is down when it started us): try again, up to five seconds */
    int kb = GrabNotViewable, ms = 0;
    for (; ms < 5000; ms += 20) {
        if (kb != GrabSuccess)
            kb = XGrabKeyboard(D, k->WIN, True, GrabModeAsync, GrabModeAsync, CurrentTime);
        int pt = XGrabPointer(D, k->WIN, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask,
                              GrabModeAsync, GrabModeAsync, None, None, CurrentTime);
        if (kb == GrabSuccess && pt == GrabSuccess)
            break;
        usleep(20000);
    }
    if (ms >= 5000)
        return 0;                       /* someone holds them: nothing (better than a frozen screen) */
    for (;;) {
        XEvent ev;
        XNextEvent(D, &ev);
        switch (ev.type) {
        case Expose:
            if (ev.xexpose.count == 0)
                paint(k);
            break;
        case KeyPress: {
            KeySym ks = XLookupKeysym(&ev.xkey, 0);
            if (ks == XK_Escape)
                return 0;
            if (ks == XK_Return || ks == XK_KP_Enter || ks == XK_space) {
                *x = 0, *y = 0, *w = SW, *h = SH;
                return 1;
            }
            break;
        }
        case ButtonPress:
            if (ev.xbutton.button == 3)
                return 0;               /* the right button: never mind */
            if (ev.xbutton.button != 1)
                break;
            k->DOWN = 1;
            k->DX = k->CX = ev.xbutton.x_root;
            k->DY = k->CY = ev.xbutton.y_root;
            paint(k);
            break;
        case MotionNotify:
            if (!k->DOWN)
                break;
            while (XCheckTypedEvent(D, MotionNotify, &ev))
                ;                       /* only the newest place */
            k->CX = ev.xmotion.x_root;
            k->CY = ev.xmotion.y_root;
            paint(k);
            break;
        case ButtonRelease:
            if (ev.xbutton.button != 1 || !k->DOWN)
                break;
            k->CX = ev.xbutton.x_root;
            k->CY = ev.xbutton.y_root;
            sel_rect(k, x, y, w, h);
            if (*w >= 4 && *h >= 4)
                return 1;
            k->DOWN = 0;                /* a click: the window there (or all, on the desktop) */
            if (!window_at(k, k->CX, k->CY, x, y, w, h))
                *x = 0, *y = 0, *w = SW, *h = SH;
            return 1;
        }
    }
}

int pick_area(SxApp *app, const uint32_t *px, int sw, int sh, const char *title, const char *hint, int *x, int *y,
                 int *w, int *h)
{
    Pick k = { .A = app, .D = app->dpy, .PX = px, .SW = sw, .SH = sh };
    make_hint(&k, hint);
    int ok = choose(&k, title, x, y, w, h);
    XUngrabPointer(k.D, CurrentTime);
    XUngrabKeyboard(k.D, CurrentTime);
    if (k.WIN)
        XDestroyWindow(k.D, k.WIN);
    if (k.BRIGHT)
        XFreePixmap(k.D, k.BRIGHT);
    if (k.DIM)
        XFreePixmap(k.D, k.DIM);
    if (k.BACK)
        XFreePixmap(k.D, k.BACK);
    if (k.G)
        XFreeGC(k.D, k.G);
    if (k.HINT_W)
        sx_canvas_free(&k.HINT);
    XSync(k.D, False);
    return ok;
}
