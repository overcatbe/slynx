/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmedia's text: a title's words drawn as a picture with see-through round them, which then goes
 * through everything a still picture does (edit_render.c).
 *
 *   text_size     how big the words are with letters 100 pixels high (its "own" size: the shape of it)
 *   text_file     the picture, so many times that, drawn anew at that size: sharp however big it's shown.
 *                 A PNG in ~/.cache/slynx/media-text, named after this program's number; the newest few
 *                 are kept, all of them go when the program ends (and those of one that crashed, next time)
 *
 * Its own drawing, not sx_text: that keeps a stand-in font (for a letter the font hasn't got) at the size
 * it was first wanted in, right for a program's window, far too small in a title. */
#define _GNU_SOURCE
#include "edit.h"
#include <X11/extensions/Xrender.h>
#include <dirent.h>
#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define KEPT 48                         /* pictures */
#define MAX_SIDE 6000                   /* pixels */

static SxApp *A;
static Visual *V32;                     /* 32 bits: with see-through */
static Colormap CM;
static pid_t OWNER;
static char DIR_[3800], MADE[KEPT][4200];
static int N_MADE;

static void text_done(void)
{
    if (getpid() != OWNER)              /* (a child of ours that ended) */
        return;
    for (int i = 0; i < KEPT; i++)
        if (*MADE[i])
            unlink(MADE[i]);
}

void text_init(SxApp *app)
{
    A = app;
    XVisualInfo vi;
    if (XMatchVisualInfo(A->dpy, DefaultScreen(A->dpy), 32, TrueColor, &vi)) {
        V32 = vi.visual;
        CM = XCreateColormap(A->dpy, A->root, V32, AllocNone);
    }
    const char *x = getenv("XDG_CACHE_HOME"), *h = getenv("HOME");
    if (x && *x == '/')
        snprintf(DIR_, sizeof DIR_, "%s/slynx/media-text", x);
    else
        snprintf(DIR_, sizeof DIR_, "%s/.cache/slynx/media-text", h ? h : "/tmp");
    DIR *d = opendir(DIR_);             /* left by one that isn't running any more */
    struct dirent *e;
    while (d && (e = readdir(d))) {
        int pid;
        char p[4200], rest[64];
        if (sscanf(e->d_name, "%d-%63s", &pid, rest) == 2 && pid > 1 && kill(pid, 0) != 0 && errno == ESRCH) {
            snprintf(p, sizeof p, "%s/%.300s", DIR_, e->d_name);
            unlink(p);
        }
    }
    if (d)
        closedir(d);
    OWNER = getpid();
    atexit(text_done);
}

/* ---- fonts, at one size, for one drawing ---- */
typedef struct {
    double px;
    XftFont *f[10];                     /* the one asked for, then stand-ins for letters it hasn't got */
    int n;
} Faces;

static XftFont *face(const char *spec, double px, uint32_t ch)
{
    FcPattern *p = spec ? FcNameParse((const FcChar8 *) spec) : FcPatternCreate();
    if (!p)
        return NULL;
    FcPatternDel(p, FC_SIZE), FcPatternDel(p, FC_PIXEL_SIZE);
    FcPatternAddDouble(p, FC_PIXEL_SIZE, px);
    FcCharSet *cs = NULL;
    if (ch) {
        cs = FcCharSetCreate();
        FcCharSetAddChar(cs, ch);
        FcPatternAddCharSet(p, FC_CHARSET, cs);
    }
    FcConfigSubstitute(NULL, p, FcMatchPattern);
    FcDefaultSubstitute(p);
    FcResult r;
    FcPattern *m = FcFontMatch(NULL, p, &r);
    FcPatternDestroy(p);
    if (cs)
        FcCharSetDestroy(cs);
    if (!m)
        return NULL;
    FcCharSet *has = NULL;
    if (ch && (FcPatternGetCharSet(m, FC_CHARSET, 0, &has) != FcResultMatch || !FcCharSetHasChar(has, ch))) {
        FcPatternDestroy(m);
        return NULL;                    /* nobody has it */
    }
    /* smooth grey edges, the letters' true shapes: no colours at the edges, nothing fitted to a screen */
    FcPatternDel(m, FC_ANTIALIAS), FcPatternAddBool(m, FC_ANTIALIAS, FcTrue);
    FcPatternDel(m, FC_HINTING), FcPatternAddBool(m, FC_HINTING, FcFalse);
    FcPatternDel(m, FC_RGBA), FcPatternAddInteger(m, FC_RGBA, FC_RGBA_NONE);
    XftFont *f = XftFontOpenPattern(A->dpy, m);
    if (!f)
        FcPatternDestroy(m);
    return f;
}

static int faces_open(Faces *s, const char *spec, double px)
{
    memset(s, 0, sizeof *s);
    s->px = px < 2 ? 2 : px;
    s->f[0] = face(spec, s->px, 0);
    s->n = s->f[0] != NULL;
    return s->n;
}

static void faces_close(Faces *s)
{
    for (int i = 0; i < s->n; i++)
        XftFontClose(A->dpy, s->f[i]);
    s->n = 0;
}

static XftFont *face_for(Faces *s, uint32_t ch)
{
    for (int i = 0; i < s->n; i++)
        if (XftCharExists(A->dpy, s->f[i], ch))
            return s->f[i];
    XftFont *f = ch >= 0x20 && s->n < 10 ? face(NULL, s->px, ch) : NULL;
    if (f)
        s->f[s->n++] = f;
    return f ? f : s->f[0];
}

/* a line's width in letters of own's size. With xd: drawn too, with s's letters, k times as big, the line
 * starting at x on the baseline y. Every letter goes where own's widths put it: Xft has whole pixels only,
 * so small letters would come out further apart or closer than big ones */
static double line_of(Faces *own, const char *t, int len, XftDraw *xd, Faces *s, const XftColor *col, double k, double x,
                      double y)
{
    double at = 0;
    while (len > 0) {
        FcChar32 ch;
        int n = FcUtf8ToUcs4((const FcChar8 *) t, &ch, len);
        if (n <= 0)
            n = 1, ch = '?';
        if (ch != 0xFE0F && ch != 0x200D) {     /* (those two only say how an emoji is drawn) */
            if (xd)
                XftDrawString32(xd, col, face_for(s, ch), (int) lround(x + at * k), (int) lround(y), &ch, 1);
            XGlyphInfo e;
            XftTextExtents32(A->dpy, face_for(own, ch), &ch, 1, &e);
            at += e.xOff;
        }
        t += n, len -= n;
    }
    return at;
}

/* ---- its own size ---- */
#define OWN 100.0                       /* letters so many pixels high */

typedef struct {
    char text[TEXT_LEN], font[TEXT_FONT];
    int box, w, h, n;                   /* n: lines */
    double pad, up, line;               /* round it at the top; the first baseline; from line to line */
} Shape;

static const Shape *shape_of(const Clip *c)
{
    static Shape SEEN[16];
    static int next;
    for (int i = 0; i < 16; i++)
        if (SEEN[i].w && SEEN[i].box == c->text_box && !strcmp(SEEN[i].text, c->text) && !strcmp(SEEN[i].font, c->text_font))
            return &SEEN[i];
    Faces s;
    if (!A || !faces_open(&s, c->text_font, OWN))
        return NULL;
    Shape *o = &SEEN[next];
    next = (next + 1) % 16;
    memset(o, 0, sizeof *o);
    snprintf(o->text, sizeof o->text, "%s", c->text);
    snprintf(o->font, sizeof o->font, "%s", c->text_font);
    o->box = c->text_box;
    double widest = 20;
    for (const char *p = c->text;; p++) {
        int len = (int) strcspn(p, "\n");
        double w = line_of(&s, p, len, NULL, NULL, NULL, 1, 0, 0);
        widest = w > widest ? w : widest;
        o->n++;
        p += len;
        if (!*p)
            break;
    }
    o->line = s.f[0]->ascent + s.f[0]->descent;
    o->pad = c->text_box ? 14 : 8;
    o->up = o->pad + s.f[0]->ascent;
    o->w = (int) ceil(widest + 2 * (c->text_box ? 36 : 8));
    o->h = (int) ceil(o->n * o->line + 2 * o->pad);
    faces_close(&s);
    return o;
}

int text_size(const Clip *c, int *w, int *h)
{
    const Shape *o = shape_of(c);
    *w = o ? o->w : 0, *h = o ? o->h : 0;
    return o != NULL;
}

/* ---- the picture ---- */
static unsigned long long named(const Clip *c, int w, int h)
{
    unsigned long long n = 1469598103934665603ULL;
    char tail[64];
    snprintf(tail, sizeof tail, "|%06x|%d|%dx%d", c->text_color, c->text_box, w, h);
    const char *const PART[] = { c->text, "|", c->text_font, tail };
    for (int i = 0; i < 4; i++)
        for (const char *p = PART[i]; *p; p++)
            n = (n ^ (unsigned char) *p) * 1099511628211ULL;
    return n;
}

static int draw(const Clip *c, const Shape *o, double k, int w, int h, const char *path)
{
    Display *d = A->dpy;
    Faces s, own;
    if (!V32 || !faces_open(&own, c->text_font, OWN))
        return 0;
    if (!faces_open(&s, c->text_font, OWN * k)) {
        faces_close(&own);
        return 0;
    }
    Pixmap pm = XCreatePixmap(d, A->root, (unsigned) w, (unsigned) h, 32);
    Picture pic = XRenderCreatePicture(d, pm, XRenderFindStandardFormat(d, PictStandardARGB32), 0, NULL);
    XRenderColor clear = { 0, 0, 0, c->text_box ? 0x9999 : 0 };     /* the box: black, 60 % */
    XRenderFillRectangle(d, PictOpSrc, pic, &clear, 0, 0, (unsigned) w, (unsigned) h);
    XftDraw *xd = XftDrawCreate(d, pm, V32, CM);
    XftColor col = { .color = { (unsigned short) ((c->text_color >> 16 & 255) * 257), (unsigned short) ((c->text_color >> 8 & 255) * 257),
                                (unsigned short) ((c->text_color & 255) * 257), 0xffff } };
    double y = o->up * k;
    for (const char *p = c->text; xd; p++, y += o->line * k) {
        int len = (int) strcspn(p, "\n");
        line_of(&own, p, len, xd, &s, &col, k, (w - k * line_of(&own, p, len, NULL, NULL, NULL, 1, 0, 0)) / 2, y);
        p += len;
        if (!*p)
            break;
    }
    XSync(d, False);
    XImage *im = xd ? XGetImage(d, pm, 0, 0, (unsigned) w, (unsigned) h, AllPlanes, ZPixmap) : NULL;
    uint32_t *px = im ? malloc((size_t) w * (size_t) h * 4) : NULL;
    int ok = px != NULL;
    for (int yy = 0; yy < h && ok; yy++)
        for (int x = 0; x < w; x++) {   /* X has the colours weighed by how much they show; a PNG not */
            uint32_t v = (uint32_t) XGetPixel(im, x, yy), a = v >> 24, r = v >> 16 & 255, g = v >> 8 & 255, b = v & 255;
            if (a && a < 255) {
                r = (r * 255 + a / 2) / a, g = (g * 255 + a / 2) / a, b = (b * 255 + a / 2) / a;
                r = r > 255 ? 255 : r, g = g > 255 ? 255 : g, b = b > 255 ? 255 : b;
            } else if (!a) {            /* nothing there: in the letters' colour, so that no dark gets into their */
                r = c->text_color >> 16 & 255, g = c->text_color >> 8 & 255, b = c->text_color & 255;   /* edges */
            }
            px[(size_t) yy * (size_t) w + (size_t) x] = a << 24 | r << 16 | g << 8 | b;
        }
    if (im)
        XDestroyImage(im);
    if (xd)
        XftDrawDestroy(xd);
    XRenderFreePicture(d, pic);
    XFreePixmap(d, pm);
    faces_close(&s), faces_close(&own);
    ok = ok && sx_pic_save_png(path, px, w, h, NULL, NULL, 0);
    free(px);
    return ok;
}

int text_file(const Clip *c, double k, char *path, size_t n, int *w, int *h)
{
    const Shape *o = shape_of(c);
    if (!o)
        return 0;
    double most = fmin((double) MAX_SIDE / o->w, (double) MAX_SIDE / o->h);
    k = k > most ? most : k < 0.04 ? 0.04 : k;
    *w = 2 * (int) ceil(o->w * k / 2 - 1e-6), *h = 2 * (int) ceil(o->h * k / 2 - 1e-6);    /* even: what video wants */
    snprintf(path, n, "%s/%d-%016llx.png", DIR_, (int) getpid(), named(c, *w, *h));
    for (int i = 0; i < KEPT; i++)
        if (!strcmp(MADE[i], path))
            return 1;
    sx_mkdirs(DIR_, 0700);
    if (!draw(c, o, k, *w, *h, path)) {
        unlink(path);
        return 0;
    }
    if (*MADE[N_MADE])
        unlink(MADE[N_MADE]);           /* the oldest */
    snprintf(MADE[N_MADE], sizeof MADE[0], "%s", path);
    N_MADE = (N_MADE + 1) % KEPT;
    return 1;
}
