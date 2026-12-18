/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxsaver: slynx's screensaver, in five kinds (--mode, else slynxsys → Programs → slynxsaver's):
 *
 *   clock      the slynx clock: two cards, the hours and the minutes, that flip at every minute (the
 *              old card's top folds down over the new one), in the theme's colours, soft shadows under
 *              them. Its digits are slynx's own (saver/digits, 0.svg … 9.svg in slynx's data: bold
 *              strokes, round ends), as big as the card lets them: not a font (a bitmap font,
 *              Terminus, can't be drawn big). 12 or 24 hours as the bar's clock (cal: 12-hours); in
 *              12 hours AM / PM small in the hours card's corner. No seconds
 *   analog     a round face without numbers: 60 marks (the hours' bold), the hour and the minute hand
 *              reaching a little past the middle, a round cap with a little light on it, soft shadows
 *              under the face and the hands; an SVG made once a minute and drawn by slynx's own
 *              renderer. The same colours as the clock's: --cards the face, --digits marks and hands
 *   logo       the slynx lynx (saver/lynx.svg: the logo's lynx without the word, its shape only) on black, the theme's colours 1, 2
 *              and 3 flowing through it as a gradient, drifting slowly over the screen so nothing
 *              burns in
 *   pictures   the pictures of a folder (--folder, saver: folder; else ~/Pictures), shuffled, one after
 *              another (--every seconds, saver: every; 30), fading into each other, each whole on the
 *              theme's background
 *   fortune    a fortune a minute as slynxsys → slynxlock has them set (lib/fortune.c), in the theme's
 *              font, in the middle; none on the system: the background only
 *
 *   slynxsaver                    full screen on its own; a key, a click or the mouse moved ends it
 *   slynxsaver --command CMD      full screen on its own, but CMD draws in it (sh -c, the window in
 *                                 XSCREENSAVER_WINDOW, as slynx-power runs a command; sx_run_async):
 *                                 input ends it and all it started (the slynxsaver page's Test now)
 *   slynxsaver --window-id ID     draws into that window (as XScreenSaver's hacks do, and
 *                                 XSCREENSAVER_WINDOW the same); whoever gave it the window ends it
 *   --background theme | desktop  the clock's: the theme's background, or the desktop as slynx-wm
 *                                 painted it (else the theme's desktop colour or gradient)
 *   --cards surface | 1 | 2 | 3   the clock's cards: the theme's surface, or one of its three colours
 *   --digits auto | text | background | 1 | 2 | 3
 *                                 the clock's digits; auto: whichever of the theme's colours stands
 *                                 out best on the card
 *   Without these, slynxsys → Programs → slynxsaver's (saver: kind, background, cards, digits, folder,
 *   every); the page's preview and Test now pass them. SLYNXSAVER_DATA: slynx's data somewhere else
 *   (trying it from the source tree: data/).
 *
 * Each clock card is drawn once into a picture of its own when it changes; a flip only puts halves
 * of the two pictures together, the folding one squashed (an XRender transform) and a little darker.
 * It runs on libslynx's main loop (timers, the X events of its window as "other"): the clock sleeps
 * until the next minute, the logo moves ten times a second, pictures change every so often. */
#define _GNU_SOURCE
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/extensions/Xrandr.h>
#include <X11/extensions/Xrender.h>
#include <fontconfig/fontconfig.h>
#include <math.h>
#include <dirent.h>
#include <signal.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define MAX_MON 8
#define FLIP_MS 600                     /* a flip, from the top's fold to the bottom's landing */

typedef struct {
    char text[8];                       /* what it shows */
    long long flip_at;                  /* when its flip began (ms), 0: not flipping */
    SxCanvas face, old;                 /* the card now, and the card before the flip */
    int has_face, has_old;
} Card;

typedef struct {
    int x, y, w, h;                     /* the monitor's part of our window */
    int cw, ch, cx[2], cy;              /* the cards' size and places */
    XftFont *small;                     /* built-in: AM / PM */
    SxImage *digit[10];                 /* the digits, drawn for this size and colour */
    SxImage *shadow;                    /* a card's soft shadow, made for this size */
    int spread;                         /* how far it reaches out of the card */
    Card c[2];                          /* hours, minutes */
    SxImage *logo;                      /* logo: its shape at this size (only its alpha is used) */
    SxImage *pic, *pic_old;             /* pictures: the one now and the one fading out */
    long long pic_at;                   /* when it began fading in */
    XftFont *ffont;                     /* fortune: the theme's font, big */
    SxImage *face, *fshadow;            /* analog: the clock now and its hands' shadow */
    int fmin;                           /* the minute (or second) they were made for, -1 none */
} Mon;

static SxApp *A;
static Window WIN;
static int WW, WH, OWN;                 /* OWN: our own full-screen window (input ends it) */
static SxCanvas FRAME;
static Mon M[MAX_MON];
static int NM;
static int H12;
static XftColor SCREEN;                 /* around the cards (the theme's background) */
static XftColor CARD, DIGIT, SMALL, LINE;   /* the cards, the digits, AM / PM, the line through the middle */
static Picture DESK;                    /* --background desktop: what slynx-wm painted (None: its colours) */
static int DESK_ON;
static char BG_ARG[16], CARDS_ARG[16], DIGITS_ARG[16];
static char CMD[2048];                  /* --command: it draws, we only hold the window */
static pid_t CMD_PID;
enum { MODE_CLOCK, MODE_LOGO, MODE_PICTURES, MODE_FORTUNE, MODE_ANALOG };
static int MODE;
static char MODE_ARG[16], FOLDER_ARG[1024], EVERY_ARG[16];
static XftColor HARM[3];                /* the theme's three colours (the icons') */
static char **PICS;                     /* pictures: the folder's, shuffled */
static int NPICS, PIC_NEXT, EVERY;
static char *FTEXT;                     /* fortune: the one shown, lines broken to fit */
#define FADE_MS 1000

/* slynx's data: installed, or SLYNXSAVER_DATA (trying it from the source tree) */
static void data_path(char *out, size_t n, const char *rel)
{
    const char *d = getenv("SLYNXSAVER_DATA");
    snprintf(out, n, "%s/%s", d && *d ? d : SLYNX_DATADIR, rel);
}

static long long now_ms(void)
{
    struct timespec t;
    clock_gettime(CLOCK_REALTIME, &t);
    return (long long) t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* 12 hours: slynxsys → slynxbar → Widgets → Clock, as the bar reads it */
static int hours12(void)
{
    const char *v = sx_setting_get("cal", "12-hours"), *old = sx_setting_get("cal", "hours");
    if (v)
        return !strcmp(v, "on");
    return old && !strcmp(old, "12");
}

/* ---- the colours, from the theme in use ---- */
static double lum(const XftColor *c)    /* relative luminance (WCAG) */
{
    double v[3] = { c->color.red / 65535.0, c->color.green / 65535.0, c->color.blue / 65535.0 };
    for (int i = 0; i < 3; i++)
        v[i] = v[i] <= 0.03928 ? v[i] / 12.92 : pow((v[i] + 0.055) / 1.055, 2.4);
    return 0.2126 * v[0] + 0.7152 * v[1] + 0.0722 * v[2];
}

static double contrast(const XftColor *a, const XftColor *b)
{
    double x = lum(a), y = lum(b);
    return x > y ? (x + 0.05) / (y + 0.05) : (y + 0.05) / (x + 0.05);
}

static XftColor mix(const XftColor *a, const XftColor *b, double t)    /* a → b, t of the way */
{
    XRenderColor rc = { (unsigned short) (a->color.red + (b->color.red - a->color.red) * t),
                        (unsigned short) (a->color.green + (b->color.green - a->color.green) * t),
                        (unsigned short) (a->color.blue + (b->color.blue - a->color.blue) * t), 0xffff };
    XftColor out;
    XftColorAllocValue(A->dpy, A->visual, A->cmap, &rc, &out);
    return out;
}

static XftColor named(const char *hex, const XftColor *dflt)
{
    XftColor c;
    if (hex && *hex && XftColorAllocName(A->dpy, A->visual, A->cmap, hex, &c))
        return c;
    return *dflt;
}

/* the choice: the argument, else the setting, else dflt */
static const char *choice(const char *arg, const char *key, const char *dflt)
{
    if (*arg)
        return arg;
    const char *v = sx_setting_get("saver", key);
    return v && *v ? v : dflt;
}

static void colors(void)
{
    SxTheme *t = &A->theme;
    char h[3][8];
    sx_theme_harmony(h);
    XftColor harm[3] = { named(h[0], &t->accent), named(h[1], &t->focus), named(h[2], &t->accent) };
    memcpy(HARM, harm, sizeof HARM);
    SCREEN = t->bg;
    DESK_ON = !strcmp(choice(BG_ARG, "background", "theme"), "desktop");
    const char *cv = choice(CARDS_ARG, "cards", "surface");
    CARD = cv[0] >= '1' && cv[0] <= '3' && !cv[1] ? harm[cv[0] - '1'] : t->surface;
    const char *dv = choice(DIGITS_ARG, "digits", "auto");
    if (dv[0] >= '1' && dv[0] <= '3' && !dv[1]) {
        DIGIT = harm[dv[0] - '1'];
    } else if (!strcmp(dv, "text")) {
        DIGIT = t->fg;
    } else if (!strcmp(dv, "background")) {
        DIGIT = t->bg;
    } else {                            /* auto: the one of the theme's that stands out best on the card */
        const XftColor *cand[5] = { &t->fg, &t->bg, &harm[0], &harm[1], &harm[2] };
        double best = -1;
        for (int i = 0; i < 5; i++)
            if (contrast(cand[i], &CARD) > best)
                best = contrast(cand[i], &CARD), DIGIT = *cand[i];
    }
    SMALL = mix(&DIGIT, &CARD, 0.3);

    XftColor black = { 0 };
    black.color.alpha = 0xffff;
    LINE = mix(&CARD, &black, 0.55);    /* the line through the middle: the card, darker */
}

/* --background desktop: the desktop slynx-wm painted (the root window's _XROOTPMAP_ID) */
static void desk_picture(void)
{
    Atom type;
    int format;
    unsigned long n, after;
    unsigned char *data = NULL;
    if (XGetWindowProperty(A->dpy, A->root, XInternAtom(A->dpy, "_XROOTPMAP_ID", False), 0, 1, False, XA_PIXMAP,
                           &type, &format, &n, &after, &data) == Success && data && n == 1) {
        Pixmap pix = *(Pixmap *) data;
        DESK = XRenderCreatePicture(A->dpy, pix, A->format, 0, NULL);
        XRenderSetPictureFilter(A->dpy, DESK, FilterBilinear, NULL, 0);
    }
    if (data)
        XFree(data);
}

/* the desktop behind it all: what slynx-wm painted, the whole screen into our window (a small window,
 * the page's preview: shrunk); without that, the theme's desktop colour or gradient */
static void desktop_paint(void)
{
    if (DESK) {
        int sw = DisplayWidth(A->dpy, A->screen), sh = DisplayHeight(A->dpy, A->screen);
        XTransform tr = { { { XDoubleToFixed((double) sw / WW), 0, 0 }, { 0, XDoubleToFixed((double) sh / WH), 0 },
                            { 0, 0, XDoubleToFixed(1) } } };
        XRenderSetPictureTransform(A->dpy, DESK, &tr);
        XRenderComposite(A->dpy, PictOpSrc, DESK, None, FRAME.pic, 0, 0, 0, 0, 0, 0, (unsigned) WW, (unsigned) WH);
        return;
    }
    XftColor from = named(sx_theme_get("desktop"), &A->theme.bg);
    const char *mode = sx_theme_get("desktop-mode");
    if (mode && !strcmp(mode, "gradient")) {
        XftColor to = named(sx_theme_get("desktop-to"), &A->theme.sidebar);
        const char *mv = sx_theme_get("desktop-mirror");
        Picture g = sx_gradient_new(A->dpy, WW, WH, sx_gradient_angle(sx_theme_get("desktop-direction")),
                                    mv && !strcmp(mv, "on"), from.color, to.color);
        XRenderComposite(A->dpy, PictOpSrc, g, None, FRAME.pic, 0, 0, 0, 0, 0, 0, (unsigned) WW, (unsigned) WH);
        XRenderFreePicture(A->dpy, g);
    } else {
        sx_fill(&FRAME, &from, 0, 0, WW, WH);
    }
}

/* ---- the pieces ---- */
/* a digit from dir, in the colours css gives it */
static SxImage *piece_from(const char *dir, const char *name, int box, const char *css)
{
    char p[1100];
    snprintf(p, sizeof p, "%s/%s.svg", dir, name);
    int w, h;
    uint32_t *px = sx_svg_pixels(p, box, css, &w, &h);
    if (!px)
        return NULL;
    SxImage *im = sx_image_new(A, px, w, h);
    free(px);
    return im;
}

static XftFont *bold_font(int px)
{
    FcChar8 *fam = NULL;
    char spec[400], name[700];
    if (A->font_heading && FcPatternGetString(A->font_heading->pattern, FC_FAMILY, 0, &fam) != FcResultMatch)
        fam = NULL;
    snprintf(spec, sizeof spec, "%s:pixelsize=%d:weight=bold", fam ? (char *) fam : "sans-serif", px);
    sx_font_name(A, spec, name, sizeof name);
    return XftFontOpenName(A->dpy, A->screen, name);
}

static void mon_free(Mon *m)
{
    for (int k = 0; k < 2; k++) {
        if (m->c[k].has_face)
            sx_canvas_free(&m->c[k].face);
        if (m->c[k].has_old)
            sx_canvas_free(&m->c[k].old);
        m->c[k] = (Card) { 0 };
    }
    if (m->small)
        XftFontClose(A->dpy, m->small);
    for (int i = 0; i < 10; i++)
        if (m->digit[i])
            sx_image_free(m->digit[i]);
    if (m->shadow)
        sx_image_free(m->shadow);
    if (m->logo)
        sx_image_free(m->logo);
    if (m->pic)
        sx_image_free(m->pic);
    if (m->pic_old)
        sx_image_free(m->pic_old);
    if (m->ffont)
        XftFontClose(A->dpy, m->ffont);
    if (m->face)
        sx_image_free(m->face);
    if (m->fshadow)
        sx_image_free(m->fshadow);
    *m = (Mon) { 0 };
}

/* where the cards go on monitor m (a little wider than tall), and its digits at that size */
static void mon_layout(Mon *m)
{
    double shape = 1.04;
    int ch = m->h * 55 / 100, gap;
    if ((int) (ch * shape) * 2 > m->w * 84 / 100)       /* a narrow monitor: as wide as fits */
        ch = (int) (m->w * 0.84 / 2 / shape);
    if (ch < 20)
        ch = 20;
    m->ch = ch;
    m->cw = (int) (ch * shape);
    gap = ch * 8 / 100;
    m->cx[0] = m->x + (m->w - 2 * m->cw - gap) / 2;
    m->cx[1] = m->cx[0] + m->cw + gap;
    m->cy = m->y + (m->h - ch) / 2;
    {                                   /* slynx's own digits, in the digits' colour */
        char dir[1024], css[96];
        data_path(dir, sizeof dir, "saver/digits");
        snprintf(css, sizeof css, ".slynx-digit { color: #%02x%02x%02x }", DIGIT.color.red >> 8,
                 DIGIT.color.green >> 8, DIGIT.color.blue >> 8);
        for (int i = 0; i < 10; i++) {
            char nm[4];
            snprintf(nm, sizeof nm, "%d", i);
            m->digit[i] = piece_from(dir, nm, ch * 68 / 100, css);
        }
        m->small = bold_font(ch * 65 / 1000 > 8 ? ch * 65 / 1000 : 8);
    }
}

/* the monitors our window covers, each its part of it; none known: the whole window */
static void monitors(void)
{
    for (int i = 0; i < NM; i++)
        mon_free(&M[i]);
    NM = 0;
    int wx = 0, wy = 0, ev, er, n = 0;
    Window child;
    XTranslateCoordinates(A->dpy, WIN, A->root, 0, 0, &wx, &wy, &child);
    XRRMonitorInfo *mi = XRRQueryExtension(A->dpy, &ev, &er) ? XRRGetMonitors(A->dpy, A->root, True, &n) : NULL;
    for (int i = 0; mi && i < n && NM < MAX_MON; i++) {
        int x0 = mi[i].x > wx ? mi[i].x : wx, y0 = mi[i].y > wy ? mi[i].y : wy;
        int x1 = mi[i].x + mi[i].width < wx + WW ? mi[i].x + mi[i].width : wx + WW;
        int y1 = mi[i].y + mi[i].height < wy + WH ? mi[i].y + mi[i].height : wy + WH;
        if (x1 - x0 < 40 || y1 - y0 < 40)
            continue;
        M[NM++] = (Mon) { .x = x0 - wx, .y = y0 - wy, .w = x1 - x0, .h = y1 - y0 };
    }
    if (mi)
        XRRFreeMonitors(mi);
    if (!NM)
        M[NM++] = (Mon) { .x = 0, .y = 0, .w = WW, .h = WH };
    for (int i = 0; i < NM; i++)
        mon_layout(&M[i]);
}

/* ---- a card's face: drawn once into its own picture ---- */
/* the digits (slynx's own pictures), side by side in the middle of the card */
static void face_digits(Mon *m, SxCanvas *c, const char *text)
{
    int n = (int) strlen(text), tw = 0, gap = m->ch * 3 / 100;
    SxImage *d[4] = { 0 };
    for (int i = 0; i < n && i < 4; i++) {
        d[i] = text[i] >= '0' && text[i] <= '9' ? m->digit[text[i] - '0'] : NULL;
        tw += (d[i] ? d[i]->w : m->ch * 35 / 100) + (i ? gap : 0);
    }
    int x = (m->cw - tw) / 2;
    for (int i = 0; i < n && i < 4; i++) {
        int w = d[i] ? d[i]->w : m->ch * 35 / 100;
        if (d[i])
            sx_image_draw(c, d[i], x, (m->ch - d[i]->h) / 2, d[i]->w, d[i]->h);
        x += w + gap;
    }
}

/* a card's own picture: 32 bits, see-through around its rounded corners (the desktop shows there) */
static void face_canvas(SxCanvas *c, int w, int h)
{
    c->argb = 1;
    sx_canvas_resize(c, A, WIN, w, h);
    XRenderColor clear = { 0, 0, 0, 0 };
    XRenderFillRectangle(A->dpy, PictOpSrc, c->pic, &clear, 0, 0, (unsigned) w, (unsigned) h);
    XRenderSetPictureFilter(A->dpy, c->pic, FilterBilinear, NULL, 0);     /* smooth when squashed */
}

/* am: 0 none, 1 AM, 2 PM (12 hours, on the hours card) */
static void face_draw(Mon *m, SxCanvas *c, const char *text, int am)
{
    face_canvas(c, m->cw, m->ch);
    sx_rrect(c, &CARD, 0, 0, m->cw, m->ch, m->ch * 35 / 1000);
    face_digits(m, c, text);
    if (am && m->small) {
        char ap[16];
        time_t t = time(NULL);
        struct tm tm;
        localtime_r(&t, &tm);
        strftime(ap, sizeof ap, "%p", &tm);
        sx_text(c, m->small, &SMALL, m->ch * 5 / 100, m->ch * 45 / 1000, ap);
    }
}

/* ---- the time onto the cards: a card whose text changed flips (not at the start) ---- */
static int update(int first)
{
    time_t t = time(NULL);
    struct tm tm;
    localtime_r(&t, &tm);
    char hm[2][8];
    int am = 0;
    if (H12) {
        int h = tm.tm_hour % 12;
        snprintf(hm[0], 8, "%d", h ? h : 12);
        am = tm.tm_hour < 12 ? 1 : 2;
    } else {
        snprintf(hm[0], 8, "%02d", tm.tm_hour);
    }
    snprintf(hm[1], 8, "%02d", tm.tm_min);
    int changed = 0;
    for (int i = 0; i < NM; i++)
        for (int k = 0; k < 2; k++) {
            Card *c = &M[i].c[k];
            if (c->has_face && !strcmp(c->text, hm[k]))
                continue;
            if (c->has_face && !first) {        /* the face it had becomes the old one */
                if (c->has_old)
                    sx_canvas_free(&c->old);
                c->old = c->face;
                c->has_old = 1;
                c->face = (SxCanvas) { 0 };
                c->flip_at = now_ms();
            } else if (c->has_face) {
                sx_canvas_free(&c->face);
            }
            face_draw(&M[i], &c->face, hm[k], k == 0 ? am : 0);
            c->has_face = 1;
            snprintf(c->text, sizeof c->text, "%s", hm[k]);
            changed = 1;
        }
    return changed;
}

/* ---- putting it together ---- */
static void scale_y(Picture p, double s)    /* source pixels for a dest squashed to s of its height */
{
    XTransform tr = { { { XDoubleToFixed(1), 0, 0 }, { 0, XDoubleToFixed(1 / s), 0 }, { 0, 0, XDoubleToFixed(1) } } };
    XRenderSetPictureTransform(A->dpy, p, &tr);
}

static void shade(int x, int y, int w, int h, double amount)  /* the folding half, a little darker */
{
    XRenderColor k = { 0, 0, 0, (unsigned short) (0xffff * amount) };
    XRenderFillRectangle(A->dpy, PictOpOver, FRAME.pic, &k, x, y, (unsigned) w, (unsigned) h);
}

static void card_paint(Mon *m, int k, long long now)
{
    Card *c = &m->c[k];
    int x = m->cx[k], y = m->cy, w = m->cw, h = m->ch, h2 = h / 2;
    if (!c->has_face)
        return;
    double t = c->flip_at && c->has_old ? (double) (now - c->flip_at) / FLIP_MS : 1;
    if (t >= 1) {
        c->flip_at = 0;
        XRenderComposite(A->dpy, PictOpOver, c->face.pic, None, FRAME.pic, 0, 0, 0, 0, x, y, (unsigned) w, (unsigned) h);
        return;
    }
    /* the new top already there, the old bottom still there */
    XRenderComposite(A->dpy, PictOpOver, c->face.pic, None, FRAME.pic, 0, 0, 0, 0, x, y, (unsigned) w, (unsigned) h2);
    XRenderComposite(A->dpy, PictOpOver, c->old.pic, None, FRAME.pic, 0, h2, 0, 0, x, y + h2, (unsigned) w,
                     (unsigned) (h - h2));
    if (t < 0.5) {                      /* the old top folds down to the line */
        double s = 1 - 2 * t;
        int hs = (int) (h2 * s);
        if (hs > 0) {
            scale_y(c->old.pic, s);
            XRenderComposite(A->dpy, PictOpOver, c->old.pic, None, FRAME.pic, 0, 0, 0, 0, x, y + h2 - hs,
                             (unsigned) w, (unsigned) hs);
            scale_y(c->old.pic, 1);
            shade(x, y + h2 - hs, w, hs, 0.35 * (1 - s));
        }
    } else {                            /* the new bottom comes down from the line */
        double s = 2 * t - 1;
        int hs = (int) ((h - h2) * s);
        if (hs > 0) {
            scale_y(c->face.pic, s);
            XRenderComposite(A->dpy, PictOpOver, c->face.pic, None, FRAME.pic, 0, (int) (h2 * s), 0, 0, x, y + h2,
                             (unsigned) w, (unsigned) hs);
            scale_y(c->face.pic, 1);
            shade(x, y + h2, w, hs, 0.35 * (1 - s));
        }
    }
}

static int flipping(void)
{
    for (int i = 0; i < NM; i++)
        for (int k = 0; k < 2; k++)
            if (M[i].c[k].flip_at)
                return 1;
    return 0;
}

/* a card's soft shadow: black, fading out over `spread` pixels from the card's rounded outline */
static SxImage *shadow_make(int cw, int ch, int r, int spread)
{
    int w = cw + 2 * spread, h = ch + 2 * spread;
    uint32_t *px = malloc((size_t) w * h * sizeof *px);
    if (!px)
        return NULL;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            /* how far outside the rounded card this pixel is (0 inside) */
            double qx = fabs(x + 0.5 - w / 2.0) - (cw / 2.0 - r), qy = fabs(y + 0.5 - h / 2.0) - (ch / 2.0 - r);
            double ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
            double d = sqrt(ox * ox + oy * oy) - r;
            double t = d <= 0 ? 1 : d >= spread ? 0 : 1 - d / spread;
            unsigned a = (unsigned) (0.45 * 255 * t * t);
            px[y * w + x] = (uint32_t) a << 24;
        }
    SxImage *im = sx_image_new(A, px, w, h);
    free(px);
    return im;
}

static void card_shadow(Mon *m, int k)
{
    if (!m->shadow) {
        m->spread = m->ch * 6 / 100 > 4 ? m->ch * 6 / 100 : 4;
        m->shadow = shadow_make(m->cw, m->ch, m->ch * 35 / 1000, m->spread);
    }
    if (!m->shadow)
        return;
    int drop = m->ch * 3 / 100 + 1;     /* a little below the card */
    XRenderComposite(A->dpy, PictOpOver, m->shadow->pic, None, FRAME.pic, 0, 0, 0, 0, m->cx[k] - m->spread,
                     m->cy - m->spread + drop, (unsigned) m->shadow->w, (unsigned) m->shadow->h);
}

static void clock_paint(void)
{
    if (DESK_ON)
        desktop_paint();
    else
        sx_fill(&FRAME, &SCREEN, 0, 0, WW, WH);
    long long now = now_ms();
    for (int i = 0; i < NM; i++) {
        Mon *m = &M[i];
        for (int k = 0; k < 2; k++) {
            card_shadow(m, k);
            card_paint(m, k, now);
        }
        int lh = m->ch / 150 > 2 ? m->ch / 150 : 2;     /* the line through the middle of both */
        for (int k = 0; k < 2; k++)
            sx_fill(&FRAME, &LINE, m->cx[k], m->cy + m->ch / 2 - lh / 2, m->cw, lh);
    }
}

/* ---- analog: a face without numbers, an SVG made once a minute, drawn by slynx's renderer ---- */
static void hex_of(const XftColor *c, char out[8])
{
    snprintf(out, 8, "#%02x%02x%02x", c->color.red >> 8, c->color.green >> 8, c->color.blue >> 8);
}

/* the clock at this time as an SVG (viewBox -100 … 100), its colours the clock's: the face the cards',
 * marks, hands and cap the digits'; shadow: only the hands and the cap, in black */
static char *analog_svg(const struct tm *tm, int shadow)
{
    char hands[8], face[8];
    hex_of(&DIGIT, hands);
    hex_of(&CARD, face);
    char *out = NULL;
    size_t len = 0;
    FILE *f = open_memstream(&out, &len);
    if (!f)
        return NULL;
    fprintf(f, "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"-100 -100 200 200\" width=\"200\" "
               "height=\"200\">\n");
    const char *ink = shadow ? "#000000" : hands;
    if (!shadow)                        /* the face, then 60 marks, the hours' longer and bolder */
        fprintf(f, "<circle cx=\"0\" cy=\"0\" r=\"100\" fill=\"%s\"/>\n", face);
    if (!shadow)
        for (int i = 0; i < 60; i++) {
            int hour = i % 5 == 0;
            double w = hour ? 3.4 : 1.3, l = hour ? 10.5 : 5.0;
            fprintf(f, "<rect x=\"%.2f\" y=\"-93\" width=\"%.2f\" height=\"%.2f\" fill=\"%s\" "
                       "transform=\"rotate(%d)\"/>\n", -w / 2, w, l, hands, i * 6);
        }
    double ha = (tm->tm_hour % 12 + tm->tm_min / 60.0) * 30, ma = tm->tm_min * 6;
    fprintf(f, "<rect x=\"-2.6\" y=\"-50\" width=\"5.2\" height=\"62\" fill=\"%s\" transform=\"rotate(%.2f)\"/>\n",
            ink, ha);
    fprintf(f, "<rect x=\"-1.7\" y=\"-84\" width=\"3.4\" height=\"98\" fill=\"%s\" transform=\"rotate(%.2f)\"/>\n",
            ink, ma);
    fprintf(f, "<circle cx=\"0\" cy=\"0\" r=\"7\" fill=\"%s\"/>\n", shadow ? "#000000" : hands);
    if (!shadow)                        /* a little light on the cap */
        fprintf(f, "<circle cx=\"-1.6\" cy=\"-1.8\" r=\"3.2\" fill=\"#ffffff\" fill-opacity=\"0.35\"/>\n");
    fputs("</svg>\n", f);
    fclose(f);
    return out;
}

/* svg drawn box pixels big (through a file of ours: slynx's renderer reads files) */
static uint32_t *svg_draw(const char *svg, int box, int *w, int *h)
{
    char p[512];
    const char *run = getenv("XDG_RUNTIME_DIR");
    snprintf(p, sizeof p, "%s/slynxsaver-%d.svg", run && *run ? run : "/tmp", (int) getpid());
    FILE *f = fopen(p, "we");
    if (!f)
        return NULL;
    fputs(svg, f);
    fclose(f);
    uint32_t *px = sx_svg_pixels(p, box, NULL, w, h);
    unlink(p);
    return px;
}

/* a soft shadow: the alpha blurred (three box passes), a little see-through */
static void soften(uint32_t *px, int w, int h, int r)
{
    unsigned char *a = malloc((size_t) w * h), *b = malloc((size_t) w * h);
    if (!a || !b) {
        free(a);
        free(b);
        return;
    }
    for (int i = 0; i < w * h; i++)
        a[i] = (unsigned char) (px[i] >> 24);
    for (int pass = 0; pass < 3; pass++) {
        for (int y = 0; y < h; y++)     /* across */
            for (int x = 0; x < w; x++) {
                int s = 0, n = 0;
                for (int k = -r; k <= r; k++)
                    if (x + k >= 0 && x + k < w)
                        s += a[y * w + x + k], n++;
                b[y * w + x] = (unsigned char) (s / n);
            }
        for (int y = 0; y < h; y++)     /* down */
            for (int x = 0; x < w; x++) {
                int s = 0, n = 0;
                for (int k = -r; k <= r; k++)
                    if (y + k >= 0 && y + k < h)
                        s += b[(y + k) * w + x], n++;
                a[y * w + x] = (unsigned char) (s / n);
            }
    }
    for (int i = 0; i < w * h; i++)
        px[i] = (uint32_t) (a[i] * 45 / 100) << 24;     /* black, 45 % at the darkest */
    free(a);
    free(b);
}

/* the monitor's clock for now (made again when the minute changes) */
static void analog_update(Mon *m)
{
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    int key = tm.tm_hour * 60 + tm.tm_min;
    if (m->face && m->fmin == key)
        return;
    int box = (m->w < m->h ? m->w : m->h) * 78 / 100;
    if (box < 32)
        return;
    for (int s = 0; s < 2; s++) {
        char *svg = analog_svg(&tm, s);
        int w, h;
        uint32_t *px = svg ? svg_draw(svg, box, &w, &h) : NULL;
        free(svg);
        if (!px)
            continue;
        if (s)
            soften(px, w, h, box / 160 > 1 ? box / 160 : 1);
        SxImage *im = sx_image_new(A, px, w, h);
        free(px);
        SxImage **slot = s ? &m->fshadow : &m->face;
        if (*slot)
            sx_image_free(*slot);
        *slot = im;
    }
    m->fmin = key;
}

static void analog_paint(void)
{
    if (DESK_ON)
        desktop_paint();
    else
        sx_fill(&FRAME, &SCREEN, 0, 0, WW, WH);
    for (int i = 0; i < NM; i++) {
        Mon *m = &M[i];
        analog_update(m);
        if (!m->face)
            continue;
        int x = m->x + (m->w - m->face->w) / 2, y = m->y + (m->h - m->face->h) / 2;
        if (!m->shadow) {               /* under the face: the cards' soft shadow, round */
            m->spread = m->face->w * 6 / 100 > 4 ? m->face->w * 6 / 100 : 4;
            m->shadow = shadow_make(m->face->w, m->face->h, m->face->w / 2, m->spread);
        }
        if (m->shadow)
            XRenderComposite(A->dpy, PictOpOver, m->shadow->pic, None, FRAME.pic, 0, 0, 0, 0, x - m->spread,
                             y - m->spread + m->face->h * 3 / 100 + 1, (unsigned) m->shadow->w,
                             (unsigned) m->shadow->h);
        int drop = m->face->w / 90 + 1; /* the hands' shadow a little to the right and below */
        if (m->fshadow)
            XRenderComposite(A->dpy, PictOpOver, m->fshadow->pic, None, FRAME.pic, 0, 0, 0, 0, x + drop,
                             y + drop * 3 / 2, (unsigned) m->fshadow->w, (unsigned) m->fshadow->h);
        XRenderComposite(A->dpy, PictOpOver, m->face->pic, None, FRAME.pic, 0, 0, 0, 0, x, y, (unsigned) m->face->w,
                         (unsigned) m->face->h);
    }
}

/* ---- the slynx logo: its shape, the theme's colours flowing through it, drifting ---- */
static XRenderColor flow(double p)     /* p along 1 → 2 → 3 → 1 (0 … 3) */
{
    int i = (int) p % 3, j = (i + 1) % 3;
    double f = p - (int) p;
    XftColor c = mix(&HARM[i], &HARM[j], f);
    return c.color;
}

static void logo_paint(void)
{
    XRenderColor black = { 0, 0, 0, 0xffff };
    XRenderFillRectangle(A->dpy, PictOpSrc, FRAME.pic, &black, 0, 0, (unsigned) WW, (unsigned) WH);
    double t = now_ms() / 1000.0;
    for (int i = 0; i < NM; i++) {
        Mon *m = &M[i];
        if (!m->logo) {
            char path[1100];
            data_path(path, sizeof path, "saver/lynx.svg");
            int w, h, box = (m->w < m->h ? m->w : m->h) * 40 / 100;
            uint32_t *px = sx_svg_pixels(path, box, NULL, &w, &h);
            if (px) {
                m->logo = sx_image_new(A, px, w, h);
                free(px);
            }
            if (!m->logo)
                continue;
        }
        int lw = m->logo->w, lh = m->logo->h;
        double fx = sin(t / 23.0 + i), fy = sin(t / 31.0 + 1 + i);   /* slow, never quite the same way */
        int x = m->x + (m->w - lw) / 2 + (int) ((m->w - lw) / 2 * 0.8 * fx);
        int y = m->y + (m->h - lh) / 2 + (int) ((m->h - lh) / 2 * 0.8 * fy);
        double p = fmod(t / 8.0, 3);   /* a colour to the next in 8 s */
        Picture g = sx_gradient_new(A->dpy, lw, lh, fmod(t * 6, 360), 0, flow(p), flow(fmod(p + 1, 3)));
        XRenderComposite(A->dpy, PictOpOver, g, m->logo->pic, FRAME.pic, 0, 0, 0, 0, x, y, (unsigned) lw,
                         (unsigned) lh);
        XRenderFreePicture(A->dpy, g);
    }
}

/* ---- pictures: a folder's, shuffled, fading into each other ---- */
static void pics_read(void)
{
    char dir[1200];
    const char *v = *FOLDER_ARG ? FOLDER_ARG : sx_setting_get("saver", "folder");
    const char *home = getenv("HOME") ? getenv("HOME") : "";
    if (!v || !*v)
        snprintf(dir, sizeof dir, "%s/Pictures", home);
    else if (v[0] == '~' && (v[1] == '/' || !v[1]))
        snprintf(dir, sizeof dir, "%s%s", home, v + 1);
    else
        snprintf(dir, sizeof dir, "%s", v);
    DIR *d = opendir(dir);
    if (!d)
        return;
    struct dirent *e;
    int cap = 0;
    while ((e = readdir(d))) {
        if (e->d_name[0] == '.')
            continue;
        char path[2400];
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        struct stat st;
        if (stat(path, &st) || !S_ISREG(st.st_mode) || !sx_pic_is_picture(path))
            continue;
        if (NPICS == cap) {
            cap = cap ? cap * 2 : 64;
            char **more = realloc(PICS, (size_t) cap * sizeof *PICS);
            if (!more)
                break;
            PICS = more;
        }
        PICS[NPICS++] = strdup(path);
    }
    closedir(d);
    for (int i = NPICS - 1; i > 0; i--) {      /* shuffled */
        int j = rand() % (i + 1);
        char *t = PICS[i];
        PICS[i] = PICS[j], PICS[j] = t;
    }
}

/* the next picture onto monitor m (one that can't be read: the one after it) */
static void pic_next(Mon *m)
{
    for (int tries = 0; tries < NPICS; tries++) {
        const char *path = PICS[PIC_NEXT++ % NPICS];
        int w, h;
        uint32_t *px = sx_pic_pixels(path, m->w > m->h ? m->w : m->h, &w, &h);
        if (!px)
            continue;
        SxImage *im = sx_image_new(A, px, w, h);
        free(px);
        if (!im)
            continue;
        if (m->pic_old)
            sx_image_free(m->pic_old);
        m->pic_old = m->pic;
        m->pic = im;
        m->pic_at = now_ms();
        return;
    }
}

static int fading(void)
{
    long long now = now_ms();
    for (int i = 0; i < NM; i++)
        if (M[i].pic_old && now - M[i].pic_at < FADE_MS)
            return 1;
    return 0;
}

static void pictures_paint(void)
{
    sx_fill(&FRAME, &SCREEN, 0, 0, WW, WH);
    long long now = now_ms();
    for (int i = 0; i < NM; i++) {
        Mon *m = &M[i];
        double f = m->pic_old ? (double) (now - m->pic_at) / FADE_MS : 1;
        if (f < 1 && m->pic_old)
            sx_image_draw_faded(&FRAME, m->pic_old, m->x, m->y, m->w, m->h, (int) (100 * (1 - f)));
        if (m->pic)
            sx_image_draw_faded(&FRAME, m->pic, m->x, m->y, m->w, m->h, f < 1 ? (int) (100 * f) : 100);
    }
}

/* ---- fortunes: one a minute, the theme's font, in the middle ---- */
static XftFont *big_font(int px)
{
    FcChar8 *fam = NULL;
    char spec[400], name[700];
    if (A->font && FcPatternGetString(A->font->pattern, FC_FAMILY, 0, &fam) != FcResultMatch)
        fam = NULL;
    snprintf(spec, sizeof spec, "%s:pixelsize=%d", fam ? (char *) fam : "sans-serif", px);
    sx_font_name(A, spec, name, sizeof name);
    return XftFontOpenName(A->dpy, A->screen, name);
}

/* the text with tabs as spaces and lines broken at a space to fit width; NULL when it's taller than
 * room */
static char *wrap(XftFont *f, const char *in, int width, int room)
{
    size_t cap = strlen(in) * 18 + 2, k = 0;
    char *t = malloc(cap);
    if (!t)
        return NULL;
    int lines = 0;
    for (const char *l = in; *l;) {
        int n = (int) strcspn(l, "\n");
        char line[1024];
        int m = 0;
        for (int i = 0; i < n && m < (int) sizeof line - 9; i++) {
            if (l[i] == '\t')
                do
                    line[m++] = ' ';
                while (m % 8);
            else if (l[i] != '\r')
                line[m++] = l[i];
        }
        line[m] = 0;
        const char *p = line;
        if (!*p) {
            t[k++] = '\n';
            lines++;
        }
        while (*p) {
            int fit = (int) strlen(p);
            while (fit > 0 && sx_text_width_n(A, f, p, fit) > width) {
                int sp = fit - 1;
                while (sp > 0 && p[sp] != ' ')
                    sp--;
                fit = sp > 0 ? sp : fit - 1;
            }
            if (fit <= 0)
                fit = 1;
            memcpy(t + k, p, (size_t) fit);
            k += (size_t) fit;
            t[k++] = '\n';
            lines++;
            p += fit;
            while (*p == ' ')
                p++;
        }
        l += n + (l[n] == '\n');
    }
    while (k && t[k - 1] == '\n')
        k--, lines--;
    t[k] = 0;
    if (!k || (lines + 1) * sx_font_height(f) > room) {
        free(t);
        return NULL;
    }
    return t;
}

static void paint(void);

static int fortune_take(const char *text, void *data)
{
    (void) data;
    Mon *m = &M[0];                     /* the first monitor's room counts */
    if (!m->ffont)
        m->ffont = big_font(m->h / 26 > 12 ? m->h / 26 : 12);
    char *t = m->ffont ? wrap(m->ffont, text, m->w * 60 / 100, m->h * 70 / 100) : NULL;
    if (!t)
        return 0;
    free(FTEXT);
    FTEXT = t;
    paint();
    return 1;
}

static void fortune_paint(void)
{
    sx_fill(&FRAME, &SCREEN, 0, 0, WW, WH);
    if (!FTEXT)
        return;
    for (int i = 0; i < NM; i++) {
        Mon *m = &M[i];
        if (!m->ffont)
            m->ffont = big_font(m->h / 26 > 12 ? m->h / 26 : 12);
        if (!m->ffont)
            continue;
        int lh = sx_font_height(m->ffont), lines = 1, widest = 0;
        for (const char *l = FTEXT; *l;) {
            int n = (int) strcspn(l, "\n"), w = sx_text_width_n(A, m->ffont, l, n);
            widest = w > widest ? w : widest;
            l += n;
            if (*l)
                l++, lines++;
        }
        int x = m->x + (m->w - widest) / 2, y = m->y + (m->h - lines * lh) / 2;
        for (const char *l = FTEXT; *l; y += lh) {
            int n = (int) strcspn(l, "\n");
            sx_text_n(&FRAME, m->ffont, &A->theme.fg, x, y, l, n);
            l += n;
            if (*l)
                l++;
        }
    }
}

static void paint(void)
{
    sx_canvas_resize(&FRAME, A, WIN, WW, WH);
    switch (MODE) {
    case MODE_LOGO: logo_paint(); break;
    case MODE_PICTURES: pictures_paint(); break;
    case MODE_FORTUNE: fortune_paint(); break;
    case MODE_ANALOG: analog_paint(); break;
    default: clock_paint(); break;
    }
    sx_canvas_show(&FRAME, WIN);
    XFlush(A->dpy);
}

/* ---- our own window: full screen, no pointer shown; input ends it ---- */
static void own_window(void)
{
    WW = DisplayWidth(A->dpy, A->screen);
    WH = DisplayHeight(A->dpy, A->screen);
    XSetWindowAttributes at = { .override_redirect = True, .background_pixel = BlackPixel(A->dpy, A->screen),
                                .event_mask = ExposureMask | KeyPressMask | ButtonPressMask | PointerMotionMask |
                                              StructureNotifyMask };
    WIN = XCreateWindow(A->dpy, A->root, 0, 0, (unsigned) WW, (unsigned) WH, 0, CopyFromParent, InputOutput,
                        CopyFromParent, CWOverrideRedirect | CWBackPixel | CWEventMask, &at);
    static char none[8];
    XColor black = { 0 };
    Pixmap blank = XCreateBitmapFromData(A->dpy, WIN, none, 8, 8);
    Cursor hidden = XCreatePixmapCursor(A->dpy, blank, blank, &black, &black, 0, 0);
    XDefineCursor(A->dpy, WIN, hidden);
    XMapRaised(A->dpy, WIN);
    XGrabKeyboard(A->dpy, WIN, True, GrabModeAsync, GrabModeAsync, CurrentTime);
    XGrabPointer(A->dpy, WIN, True, ButtonPressMask | PointerMotionMask, GrabModeAsync, GrabModeAsync, WIN, hidden,
                 CurrentTime);
    OWN = 1;
}

/* ---- the end: the command too, and all it started ---- */
static void finish(void)
{
    if (CMD_PID > 0)
        kill(-CMD_PID, SIGTERM);
    A->quit = 1;
}

/* ---- the timers: each kind its own pace ---- */
static void tick(SxApp *app, void *data)
{
    (void) data;
    int wait = 1000;
    switch (MODE) {
    case MODE_LOGO:
        paint();
        wait = 100;                     /* ten times a second: slow enough to be calm */
        break;
    case MODE_PICTURES:
        if (fading())
            paint(), wait = 33;
        else
            wait = 250;
        break;
    case MODE_FORTUNE:
        return;                         /* fortune_tick asks; the answer paints */
    case MODE_ANALOG:                   /* just past the minute */
        paint();
        wait = (int) (60000 - now_ms() % 60000) + 5;
        break;
    default:
        if (update(0) || flipping())
            paint();
        wait = flipping() ? 16 : (int) (60000 - now_ms() % 60000) + 5;   /* a flip, or just past the minute */
        break;
    }
    sx_after(app, wait, tick, NULL);
}

static void pictures_tick(SxApp *app, void *data)
{
    (void) data;
    for (int i = 0; i < NM && NPICS; i++)
        pic_next(&M[i]);
    paint();
    sx_after(app, EVERY * 1000, pictures_tick, NULL);
}

static void fortune_tick(SxApp *app, void *data)
{
    (void) data;
    sx_fortune_ask(app, fortune_take, NULL);
    sx_after(app, 60000, fortune_tick, NULL);
}

/* ---- the X events of our window (it's no toolkit window: they come as "other") ---- */
static int SX0 = -1, SY0 = -1;          /* where the pointer was first: a little shake isn't a move */

static void on_x(SxApp *app, XEvent *e, void *data)
{
    (void) app; (void) data;
    if (e->type == Expose && e->xexpose.window == WIN && e->xexpose.count == 0) {
        paint();
    } else if (e->type == ConfigureNotify && e->xconfigure.window == WIN &&
               (e->xconfigure.width != WW || e->xconfigure.height != WH)) {
        WW = e->xconfigure.width, WH = e->xconfigure.height;
        monitors();
        if (MODE == MODE_CLOCK)
            update(1);
        for (int i = 0; i < NM && MODE == MODE_PICTURES && NPICS; i++)
            pic_next(&M[i]);
        paint();
    } else if (OWN && (e->type == KeyPress || e->type == ButtonPress)) {
        finish();
    } else if (OWN && e->type == MotionNotify) {
        if (SX0 < 0)
            SX0 = e->xmotion.x_root, SY0 = e->xmotion.y_root;
        else if (abs(e->xmotion.x_root - SX0) > 4 || abs(e->xmotion.y_root - SY0) > 4)
            finish();
    } else if (e->type == DestroyNotify && e->xdestroywindow.window == WIN) {
        finish();                       /* the window we were given went */
    }
}

static void on_term(int sig)
{
    (void) sig;
    if (CMD_PID > 0)
        kill(-CMD_PID, SIGTERM);
    _exit(0);
}

int main(int argc, char **argv)
{
    Window given = 0;
    const char *env = getenv("XSCREENSAVER_WINDOW");
    if (env && *env)
        given = (Window) strtoul(env, NULL, 0);
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--window-id") && i + 1 < argc)
            given = (Window) strtoul(argv[++i], NULL, 0);
        else if (!strcmp(argv[i], "--background") && i + 1 < argc)
            snprintf(BG_ARG, sizeof BG_ARG, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--cards") && i + 1 < argc)
            snprintf(CARDS_ARG, sizeof CARDS_ARG, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--digits") && i + 1 < argc)
            snprintf(DIGITS_ARG, sizeof DIGITS_ARG, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--command") && i + 1 < argc)
            snprintf(CMD, sizeof CMD, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--mode") && i + 1 < argc)
            snprintf(MODE_ARG, sizeof MODE_ARG, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--folder") && i + 1 < argc)
            snprintf(FOLDER_ARG, sizeof FOLDER_ARG, "%s", argv[++i]);
        else if (!strcmp(argv[i], "--every") && i + 1 < argc)
            snprintf(EVERY_ARG, sizeof EVERY_ARG, "%s", argv[++i]);
        else {
            fprintf(stderr, "usage: slynxsaver [--window-id ID | --command CMD] [--mode clock|analog|logo|pictures|fortune]\n"
                            "                  [--background theme|desktop] [--cards surface|1|2|3]\n"
                            "                  [--digits auto|text|background|1|2|3] [--folder DIR] [--every SECONDS]\n");
            return 2;
        }
    }
    signal(SIGTERM, on_term);           /* ended by whoever started us: a command with us */
    srand((unsigned) time(NULL) ^ (unsigned) getpid());
    A = sx_open();
    if (!A)
        return 1;
    A->stay = 1;                        /* no toolkit window: the loop runs on anyway */
    A->on_other = on_x;
    const char *mode = *MODE_ARG ? MODE_ARG : sx_setting_get("saver", "kind");
    MODE = !mode ? MODE_CLOCK : !strcmp(mode, "logo") ? MODE_LOGO : !strcmp(mode, "pictures") ? MODE_PICTURES
         : !strcmp(mode, "fortune") ? MODE_FORTUNE : !strcmp(mode, "analog") ? MODE_ANALOG : MODE_CLOCK;

    const char *ev = *EVERY_ARG ? EVERY_ARG : sx_setting_get("saver", "every");
    EVERY = ev ? atoi(ev) : 30;
    if (EVERY < 5)
        EVERY = 30;
    H12 = hours12();
    colors();
    if (DESK_ON && (MODE == MODE_CLOCK || MODE == MODE_ANALOG))
        desk_picture();
    if (given) {
        WIN = given;
        XWindowAttributes wa;
        if (!XGetWindowAttributes(A->dpy, WIN, &wa))
            return 1;
        WW = wa.width, WH = wa.height;
        XSelectInput(A->dpy, WIN, ExposureMask | StructureNotifyMask);
    } else {
        own_window();
    }
    if (*CMD && OWN) {                  /* the command draws; we only end it */
        char envw[64];
        snprintf(envw, sizeof envw, "XSCREENSAVER_WINDOW=0x%lx", (unsigned long) WIN);
        char *cargv[] = { "env", envw, "/bin/sh", "-c", CMD, NULL };
        pid_t pid = sx_run_async(A, cargv, NULL, NULL, SX_RUN_QUIET, NULL, NULL);
        CMD_PID = pid > 0 ? pid : 0;
        sx_main(A);
        return 0;
    }
    monitors();
    switch (MODE) {
    case MODE_PICTURES:
        pics_read();
        for (int i = 0; i < NM && NPICS; i++)
            pic_next(&M[i]);
        sx_after(A, EVERY * 1000, pictures_tick, NULL);
        break;
    case MODE_FORTUNE:
        fortune_tick(A, NULL);
        break;
    case MODE_CLOCK:
        update(1);
        break;
    default:
        break;
    }
    paint();
    sx_after(A, 50, tick, NULL);
    sx_main(A);
    return 0;
}
