/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxshot: a picture of the screen, the way XFCE's Screenshot does it ("should
 * work like the xfce screenshot app, it's simple enough and OK").
 *
 *   slynxshot            a small window first: Entire screen, Active window or Select a region;
 *                        the mouse pointer in it or not; a delay. Then the picture.
 *   slynxshot --snip     straight to the picture, the part slynxsys says (a region if nothing):
 *                        Super+Shift+S, which is what a laptop's "snip" key sends (TUF: Fn+F6)
 *   slynxshot --print    the same for the Print key (the entire screen if nothing)
 *   slynxshot --screen | --window | --region    that, straight away (for your own keys)
 *
 * A region: the screen stands still, dimmed; drag a frame, or click a window for just it, Enter
 * for all of it, Escape for nothing.
 *
 * Then a window with the picture small: Save (a name in ~/Pictures, changeable; PNG, JPG or WebP,
 * the last one used stays; WebP lossless, JPG at slynxsys's quality), Copy to the
 * clipboard, or Open with a picture program; Back for another. In slynxsys (Programs → slynxshot)
 * that window can be left out: then it's saved and copied at once, and a note says where.
 * ~/.config/slynx/shot: folder, after (ask | save | copy | both), snip, print (screen | window |
 * region), pointer (on/off), delay (seconds), format (png | jpg | webp), jpg-quality (50-100).
 *
 * The clipboard: X has no store of its own, the one who copied hands it over (with slynxclip
 * running, slynxshot ends as soon as slynxclip has its copy). Without it slynxshot stays,
 * without a window, only to hand out the picture (image/png: browsers, GIMP, chat programs) until
 * something else is copied. */
#define _GNU_SOURCE
#include "slynx.h"
#include <X11/Xatom.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#include <X11/extensions/Xfixes.h>
#include <setjmp.h>
#include <jpeglib.h>
#include <webp/encode.h>
#include <png.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <fcntl.h>
#include <unistd.h>

static SxApp *A;
static Display *D;
static int SW, SH;
static uint32_t *PX;                    /* the frozen screen, 0xAARRGGBB, SW × SH */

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

static int grab_screen(void)
{
    XImage *im = XGetImage(D, A->root, 0, 0, (unsigned) SW, (unsigned) SH, AllPlanes, ZPixmap);
    if (!im)
        return 0;
    PX = malloc((size_t) SW * (size_t) SH * 4);
    if (!PX) {
        XDestroyImage(im);
        return 0;
    }
    unsigned long m[3] = { im->red_mask, im->green_mask, im->blue_mask };
    int sh[3], bits[3];
    for (int i = 0; i < 3; i++)
        sh[i] = mask_shift(m[i]), bits[i] = mask_bits(m[i]);
    for (int y = 0; y < SH; y++)
        for (int x = 0; x < SW; x++) {
            unsigned long p = XGetPixel(im, x, y);
            uint32_t c = 0xff000000u;
            for (int i = 0; i < 3; i++) {
                unsigned v = (unsigned) ((p & m[i]) >> sh[i]);
                if (bits[i] < 8)
                    v = bits[i] ? v * 255 / ((1u << bits[i]) - 1) : 0;
                else if (bits[i] > 8)
                    v >>= bits[i] - 8;
                c |= (uint32_t) v << (16 - 8 * i);
            }
            PX[(size_t) y * (size_t) SW + (size_t) x] = c;
        }
    XDestroyImage(im);
    return 1;
}

/* ---- saving ---- */
static int CX0, CY0, CW, CH;             /* the part chosen */
static uint32_t *EB;                    /* that part, as it's edited (crop, pen, marker, blur, box): EW × EH */
static int EW, EH;

/* the part chosen, out of the frozen screen, to edit */
static void make_edit(void)
{
    free(EB);
    EW = CW, EH = CH;
    EB = malloc((size_t) EW * (size_t) EH * 4);
    if (!EB)
        return;
    for (int y = 0; y < EH; y++)
        memcpy(EB + (size_t) y * (size_t) EW, PX + (size_t) (CY0 + y) * (size_t) SW + (size_t) CX0, (size_t) EW * 4);
}

/* the picture as PNG into f (left open) */
static int write_png(FILE *f)
{
    int w = EW, h = EH;
    if (!EB)
        return 0;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, NULL, NULL, NULL);
    png_infop info = png ? png_create_info_struct(png) : NULL;
    unsigned char *volatile row = NULL;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        free(row);
        return 0;
    }
    png_init_io(png, f);
    png_set_IHDR(png, info, (png_uint_32) w, (png_uint_32) h, 8, PNG_COLOR_TYPE_RGB, PNG_INTERLACE_NONE,
                 PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_set_compression_level(png, 6);
    png_write_info(png, info);
    row = malloc((size_t) w * 3);
    if (!row)
        png_error(png, "no memory");
    for (int y = 0; y < h; y++) {
        const uint32_t *src = EB + (size_t) y * (size_t) w;
        for (int x = 0; x < w; x++) {
            row[3 * x] = (unsigned char) (src[x] >> 16);
            row[3 * x + 1] = (unsigned char) (src[x] >> 8);
            row[3 * x + 2] = (unsigned char) src[x];
        }
        png_write_row(png, row);
    }
    png_write_end(png, NULL);
    png_destroy_write_struct(&png, &info);
    free(row);
    return 1;
}

/* the picture as JPG into f, at slynxsys's quality (Programs → slynxshot, 90 if nothing); libjpeg's
 * own error handler would end the program, this one jumps back and says no */
struct jerr {
    struct jpeg_error_mgr mgr;
    jmp_buf back;
};

static void jpeg_fail(j_common_ptr c)
{
    longjmp(((struct jerr *) c->err)->back, 1);
}

static int write_jpg(FILE *f)
{
    int w = EW, h = EH;
    if (!EB)
        return 0;
    struct jpeg_compress_struct c;
    struct jerr err;
    unsigned char *volatile row = NULL;
    c.err = jpeg_std_error(&err.mgr);
    err.mgr.error_exit = jpeg_fail;
    if (setjmp(err.back)) {
        jpeg_destroy_compress(&c);
        free(row);
        return 0;
    }
    jpeg_create_compress(&c);
    jpeg_stdio_dest(&c, f);
    c.image_width = (JDIMENSION) w;
    c.image_height = (JDIMENSION) h;
    c.input_components = 3;
    c.in_color_space = JCS_RGB;
    jpeg_set_defaults(&c);
    jpeg_set_quality(&c, sx_setting_int("shot", "jpg-quality", 90, 50, 100), TRUE);
    jpeg_start_compress(&c, TRUE);
    row = malloc((size_t) w * 3);
    if (!row) {
        jpeg_destroy_compress(&c);
        return 0;
    }
    while (c.next_scanline < c.image_height) {
        const uint32_t *src = EB + (size_t) c.next_scanline * (size_t) w;
        for (int x = 0; x < w; x++) {
            row[3 * x] = (unsigned char) (src[x] >> 16);
            row[3 * x + 1] = (unsigned char) (src[x] >> 8);
            row[3 * x + 2] = (unsigned char) src[x];
        }
        JSAMPROW r = row;
        jpeg_write_scanlines(&c, &r, 1);
    }
    jpeg_finish_compress(&c);
    jpeg_destroy_compress(&c);
    free(row);
    return 1;
}

/* the picture as WebP into f, lossless: as sharp as PNG, smaller */
static int write_webp(FILE *f)
{
    int w = EW, h = EH;
    if (!EB)
        return 0;
    unsigned char *rgb = malloc((size_t) w * (size_t) h * 3), *out = NULL;
    if (!rgb)
        return 0;
    for (size_t i = 0; i < (size_t) w * (size_t) h; i++) {
        rgb[3 * i] = (unsigned char) (EB[i] >> 16);
        rgb[3 * i + 1] = (unsigned char) (EB[i] >> 8);
        rgb[3 * i + 2] = (unsigned char) EB[i];
    }
    size_t n = WebPEncodeLosslessRGB(rgb, w, h, w * 3, &out);   /* 0: too big (16383 px) or no memory */
    free(rgb);
    int ok = n > 0 && fwrite(out, 1, n, f) == n;
    WebPFree(out);
    return ok;
}

/* the formats Save offers; the name's ending says which (none: the one chosen) */
enum { FMT_PNG, FMT_JPG, FMT_WEBP, N_FMT };
static const char *const FMT_EXT[N_FMT] = { ".png", ".jpg", ".webp" };
static const char *const FMT_KEY[N_FMT] = { "png", "jpg", "webp" };
static const char *const FMT_NAME[N_FMT] = { "PNG", "JPG", "WebP" };
static int FORMAT = FMT_PNG;            /* the last one saved (~/.config/slynx/shot: format) */

static int ends_with(const char *s, const char *end)
{
    size_t n = strlen(s), e = strlen(end);
    return n >= e && !strcasecmp(s + n - e, end);
}

static int format_of(const char *path)
{
    if (ends_with(path, ".png"))
        return FMT_PNG;
    if (ends_with(path, ".jpg") || ends_with(path, ".jpeg"))
        return FMT_JPG;
    if (ends_with(path, ".webp"))
        return FMT_WEBP;
    return -1;
}

/* saved in the format its name says (PNG if it says none) */
static int save_picture(const char *path)
{
    sx_mkdirs_for(path, 0755);
    /* yours alone (0600: a screenshot shows what was on your screen; fopen gave 0644), and never
     * through a link someone put at that name */
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC, 0600);
    FILE *f = fd >= 0 ? fdopen(fd, "wb") : NULL;
    if (!f) {
        if (fd >= 0)
            close(fd);
        return 0;
    }
    int fmt = format_of(path);
    int ok = fmt == FMT_JPG ? write_jpg(f) : fmt == FMT_WEBP ? write_webp(f) : write_png(f);
    ok = fclose(f) == 0 && ok;
    if (!ok)
        unlink(path);
    return ok;
}

/* the format saved stays for next time */
static void remember_format(const char *path)
{
    int fmt = format_of(path);
    if (fmt < 0 || fmt == FORMAT)
        return;
    FORMAT = fmt;
    sx_setting_put("shot", "format", FMT_KEY[fmt]);
    sx_settings_save(A, "shot");
}

/* ~/Pictures (or what user-dirs.dirs says), made if it isn't there */
static void pictures_dir(char *out, size_t n)
{
    const char *home = getenv("HOME"), *own = sx_setting_get("shot", "folder");
    if (!home)
        home = "/tmp";
    if (own && *own) {                  /* slynxsys → Programs → slynxshot */
        if (own[0] == '~')
            snprintf(out, n, "%s%s", home, own + 1);
        else
            snprintf(out, n, "%s", own);
        return;
    }
    snprintf(out, n, "%s/Pictures", home);
    char cfg[1024], line[1024];
    sx_config_path("user-dirs.dirs", cfg, sizeof cfg);
    FILE *f = fopen(cfg, "r");
    while (f && fgets(line, sizeof line, f)) {
        if (strncmp(line, "XDG_PICTURES_DIR=\"", 18))
            continue;
        char *v = line + 18, *e = strchr(v, '"');
        if (!e)
            break;
        *e = 0;
        if (!strncmp(v, "$HOME", 5)) {
            if (!sx_fitsn(out, n, "%s%s", home, v + 5))     /* a cut path is another folder */
                *out = 0;
        } else if (*v == '/') {
            if (!sx_fitsn(out, n, "%s", v))
                *out = 0;
        }
        break;
    }
    if (f)
        fclose(f);
}

/* a free name for now: <folder>/Screenshot_2026-11-25_14-03-22.png (.jpg, .webp: the format) */
static void new_path(char *path, size_t n)
{
    char dir[900], when[64];
    pictures_dir(dir, sizeof dir);
    time_t now = time(NULL);
    strftime(when, sizeof when, "%Y-%m-%d_%H-%M-%S", localtime(&now));
    snprintf(path, n, "%s/Screenshot_%s%s", dir, when, FMT_EXT[FORMAT]);
    for (int i = 2; access(path, F_OK) == 0 && i < 100; i++)
        snprintf(path, n, "%s/Screenshot_%s (%d)%s", dir, when, i, FMT_EXT[FORMAT]);
}

/* ~/Pictures/x.png → "~/Pictures/x.png" */
static const char *short_path(const char *path, char *out, size_t n)
{
    const char *home = getenv("HOME");
    size_t hl = home ? strlen(home) : 0;
    if (hl && !strncmp(path, home, hl) && path[hl] == '/')
        snprintf(out, n, "~%s", path + hl);
    else
        snprintf(out, n, "%s", path);
    return out;
}

/* the mouse pointer, drawn into the picture where it is (XFixes knows its look) */
static void add_pointer(void)
{
    int ev, err;
    if (!XFixesQueryExtension(D, &ev, &err))
        return;
    XFixesCursorImage *ci = XFixesGetCursorImage(D);
    if (!ci)
        return;
    for (int y = 0; y < ci->height; y++)
        for (int x = 0; x < ci->width; x++) {
            int sx = ci->x - ci->xhot + x, sy = ci->y - ci->yhot + y;
            if (sx < 0 || sy < 0 || sx >= SW || sy >= SH)
                continue;
            uint32_t c = (uint32_t) ci->pixels[y * ci->width + x];     /* premultiplied */
            unsigned a = c >> 24;
            if (!a)
                continue;
            uint32_t *d = &PX[(size_t) sy * (size_t) SW + (size_t) sx];
            uint32_t o = 0xff000000u;
            for (int k = 0; k < 3; k++) {
                unsigned s = (c >> (8 * k)) & 0xff, b = (*d >> (8 * k)) & 0xff;
                unsigned v = s + b * (255 - a) / 255;
                o |= (uint32_t) (v > 255 ? 255 : v) << (8 * k);
            }
            *d = o;
        }
    XFree(ci);
}

/* the active window's frame (the window manager's, with its title): its box on the screen */
static int active_window(int *x, int *y, int *w, int *h)
{
    Atom type;
    int format;
    unsigned long len, after;
    unsigned char *data = NULL;
    Window act = None;
    if (XGetWindowProperty(D, A->root, XInternAtom(D, "_NET_ACTIVE_WINDOW", False), 0, 1, False, XA_WINDOW, &type,
                           &format, &len, &after, &data) == Success && data && len)
        act = *(Window *) data;
    if (data)
        XFree(data);
    if (!act)
        return 0;
    for (;;) {                          /* up to the one right under the root */
        Window r, p, *kids;
        unsigned n;
        if (!XQueryTree(D, act, &r, &p, &kids, &n))
            return 0;
        if (kids)
            XFree(kids);
        if (p == A->root || p == None)
            break;
        act = p;
    }
    XWindowAttributes wa;
    if (!XGetWindowAttributes(D, act, &wa) || wa.map_state != IsViewable)
        return 0;
    *x = wa.x, *y = wa.y, *w = wa.width + 2 * wa.border_width, *h = wa.height + 2 * wa.border_width;
    if (*x < 0)
        *w += *x, *x = 0;
    if (*y < 0)
        *h += *y, *y = 0;
    if (*x + *w > SW)
        *w = SW - *x;
    if (*y + *h > SH)
        *h = SH - *y;
    return *w > 0 && *h > 0;
}

static void note(const char *summary, const char *body)
{
    sx_notify("slynxshot", "slynxshot", summary, body, 5000);
}

/* ---- choosing ---- */
static Window WIN;
static Pixmap BRIGHT, DIM, BACK;
static GC G;
static int DOWN, DX, DY, CX, CY;        /* the drag: from, to */
static SxCanvas HINT;
static int HINT_W, HINT_H;

static Pixmap to_pixmap(double light)
{
    XImage *im = XCreateImage(D, A->visual, (unsigned) A->depth, ZPixmap, 0, NULL, (unsigned) SW, (unsigned) SH, 32, 0);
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
            uint32_t c = PX[(size_t) y * (size_t) SW + (size_t) x];
            unsigned long p = 0;
            for (int i = 0; i < 3; i++) {
                unsigned v = (unsigned) (((c >> (16 - 8 * i)) & 0xff) * light);
                p |= ((unsigned long) (bits[i] >= 8 ? v << (bits[i] - 8) : v >> (8 - bits[i])) << sh[i]) & m[i];
            }
            XPutPixel(im, x, y, p);
        }
    Pixmap pm = XCreatePixmap(D, A->root, (unsigned) SW, (unsigned) SH, (unsigned) A->depth);
    XPutImage(D, pm, G, im, 0, 0, 0, 0, (unsigned) SW, (unsigned) SH);
    XDestroyImage(im);
    return pm;
}

static void sel_rect(int *x, int *y, int *w, int *h)
{
    *x = DX < CX ? DX : CX;
    *y = DY < CY ? DY : CY;
    *w = abs(CX - DX) + 1;
    *h = abs(CY - DY) + 1;
}

static void paint(void)
{
    XCopyArea(D, DIM, BACK, G, 0, 0, (unsigned) SW, (unsigned) SH, 0, 0);
    if (DOWN) {
        int x, y, w, h;
        sel_rect(&x, &y, &w, &h);
        XCopyArea(D, BRIGHT, BACK, G, x, y, (unsigned) w, (unsigned) h, x, y);
        XSetForeground(D, G, A->theme.accent.pixel);
        XSetLineAttributes(D, G, (unsigned) (sx_px(A, 2) > 0 ? sx_px(A, 2) : 1), LineSolid, CapButt, JoinMiter);
        XDrawRectangle(D, BACK, G, x, y, (unsigned) (w > 1 ? w - 1 : 1), (unsigned) (h > 1 ? h - 1 : 1));
    } else {                            /* what to do, at the top, until the drag begins */
        XCopyArea(D, HINT.pix, BACK, G, 0, 0, (unsigned) HINT_W, (unsigned) HINT_H, (SW - HINT_W) / 2, sx_px(A, 24));
    }
    XCopyArea(D, BACK, WIN, G, 0, 0, (unsigned) SW, (unsigned) SH, 0, 0);
}

static void make_hint(void)
{
    const char *s = _("Esc: cancel");   /* only that: what to do was chosen before (SCerovec took the
                                         * list of ways for buttons) */
    int pad = sx_px(A, 12);
    HINT_W = sx_text_width(A, A->font, s) + 2 * pad;
    HINT_H = sx_font_height(A->font) + 2 * pad;
    sx_canvas_resize(&HINT, A, A->root, HINT_W, HINT_H);
    sx_fill(&HINT, &A->theme.border, 0, 0, HINT_W, HINT_H);
    sx_fill(&HINT, &A->theme.surface, 1, 1, HINT_W - 2, HINT_H - 2);
    sx_text(&HINT, A->font, &A->theme.fg, pad, pad, s);
}

/* the top window (a frame, with its title) under x, y: its box; 0 if only the desktop is there */
static int window_at(int px, int py, int *x, int *y, int *w, int *h)
{
    Window r, p, *kids;
    unsigned n;
    if (!XQueryTree(D, A->root, &r, &p, &kids, &n))
        return 0;
    int found = 0;
    for (int i = (int) n - 1; i >= 0 && !found; i--) {
        XWindowAttributes wa;
        if (kids[i] == WIN || !XGetWindowAttributes(D, kids[i], &wa) || wa.map_state != IsViewable ||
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
    if (*x + *w > SW)
        *w = SW - *x;
    if (*y + *h > SH)
        *h = SH - *y;
    return *w > 0 && *h > 0;
}

/* 1 with the part chosen in x, y, w, h; 0: cancelled */
static int choose(int *x, int *y, int *w, int *h)
{
    XSetWindowAttributes wa = { .override_redirect = True, .background_pixmap = None,
                                .event_mask = ButtonPressMask | ButtonReleaseMask | PointerMotionMask |
                                              KeyPressMask | ExposureMask };
    WIN = XCreateWindow(D, A->root, 0, 0, (unsigned) SW, (unsigned) SH, 0, CopyFromParent, InputOutput,
                        CopyFromParent, CWOverrideRedirect | CWBackPixmap | CWEventMask, &wa);
    XStoreName(D, WIN, "slynxshot");
    G = XCreateGC(D, WIN, 0, NULL);
    BRIGHT = to_pixmap(1.0);
    DIM = to_pixmap(0.55);
    BACK = XCreatePixmap(D, A->root, (unsigned) SW, (unsigned) SH, (unsigned) A->depth);
    if (!BRIGHT || !DIM)
        return 0;
    make_hint();
    XDefineCursor(D, WIN, XCreateFontCursor(D, 34 /* XC_crosshair */));
    XMapRaised(D, WIN);
    /* the keyboard and the mouse are ours; the window manager may still hold the keyboard for a
     * moment (Super is down when it started us): try again, up to five seconds */
    int kb = GrabNotViewable, ms = 0;
    for (; ms < 5000; ms += 20) {
        if (kb != GrabSuccess)
            kb = XGrabKeyboard(D, WIN, True, GrabModeAsync, GrabModeAsync, CurrentTime);
        int pt = XGrabPointer(D, WIN, False, ButtonPressMask | ButtonReleaseMask | PointerMotionMask, GrabModeAsync,
                              GrabModeAsync, None, None, CurrentTime);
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
                paint();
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
            DOWN = 1;
            DX = CX = ev.xbutton.x_root;
            DY = CY = ev.xbutton.y_root;
            paint();
            break;
        case MotionNotify:
            if (!DOWN)
                break;
            while (XCheckTypedEvent(D, MotionNotify, &ev))
                ;                       /* only the newest place */
            CX = ev.xmotion.x_root;
            CY = ev.xmotion.y_root;
            paint();
            break;
        case ButtonRelease:
            if (ev.xbutton.button != 1 || !DOWN)
                break;
            CX = ev.xbutton.x_root;
            CY = ev.xbutton.y_root;
            sel_rect(x, y, w, h);
            if (*w >= 4 && *h >= 4)
                return 1;
            DOWN = 0;                   /* a click: the window there (or all, on the desktop) */
            if (!window_at(CX, CY, x, y, w, h))
                *x = 0, *y = 0, *w = SW, *h = SH;
            return 1;
        }
    }
}

/* ---- the clipboard: the picture as image/png, until something else is copied ---- */
/* 0 when it couldn't (too big to hand over in one piece) */
static int serve(void)
{
    char *png = NULL;
    size_t size = 0;
    FILE *f = open_memstream(&png, &size);
    if (!f)
        return 0;
    int ok = write_png(f);
    fclose(f);
    long max = (XExtendedMaxRequestSize(D) ? XExtendedMaxRequestSize(D) : XMaxRequestSize(D)) * 4 - 1024;
    if (!ok || !size || (long) size > max) {
        free(png);
        return 0;
    }
    Atom CLIP = XInternAtom(D, "CLIPBOARD", False), TARGETS = XInternAtom(D, "TARGETS", False),
         PNG = XInternAtom(D, "image/png", False);
    Window own = XCreateSimpleWindow(D, A->root, -1, -1, 1, 1, 0, 0, 0);
    XSetSelectionOwner(D, CLIP, own, CurrentTime);
    if (XGetSelectionOwner(D, CLIP) != own) {
        free(png);
        return 0;
    }
    XFlush(D);
    if (fork() > 0)                     /* the one who started us is done; we stay, in the background */
        _exit(0);
    setsid();
    /* a clipboard manager (slynxclip) takes a copy at once: once it has it, we needn't stay */
    Window manager = XGetSelectionOwner(D, XInternAtom(D, "CLIPBOARD_MANAGER", False));
    for (;;) {
        XEvent ev;
        XNextEvent(D, &ev);
        if (ev.type == SelectionClear)
            break;                      /* something else was copied: done */
        if (ev.type != SelectionRequest)
            continue;
        XSelectionRequestEvent *rq = &ev.xselectionrequest;
        XSelectionEvent re = { .type = SelectionNotify, .display = D, .requestor = rq->requestor,
                               .selection = rq->selection, .target = rq->target, .property = None,
                               .time = rq->time };
        Atom prop = rq->property ? rq->property : rq->target;
        if (rq->target == TARGETS) {
            Atom t[2] = { TARGETS, PNG };
            XChangeProperty(D, rq->requestor, prop, XA_ATOM, 32, PropModeReplace, (unsigned char *) t, 2);
            re.property = prop;
        } else if (rq->target == PNG) {
            XChangeProperty(D, rq->requestor, prop, PNG, 8, PropModeReplace, (unsigned char *) png, (int) size);
            re.property = prop;
        }
        XSendEvent(D, rq->requestor, False, 0, (XEvent *) &re);
        XFlush(D);
        if (manager && rq->requestor == manager && rq->target == PNG)
            break;                      /* slynxclip has the picture: it hands it out from now on */
    }
    free(png);
    _exit(0);
}

static int choose_region(int *x, int *y, int *w, int *h)
{
    int ok = choose(x, y, w, h);
    XUngrabPointer(D, CurrentTime);
    XUngrabKeyboard(D, CurrentTime);
    if (WIN)
        XDestroyWindow(D, WIN);
    if (BRIGHT)
        XFreePixmap(D, BRIGHT);
    if (DIM)
        XFreePixmap(D, DIM);
    if (BACK)
        XFreePixmap(D, BACK);
    WIN = BRIGHT = DIM = BACK = None;
    DOWN = 0;
    XSync(D, False);
    return ok;
}

/* ---- the two windows, as XFCE's ---- */
enum { M_SCREEN, M_WINDOW, M_REGION, N_MODES };   /* in the order the first window shows them */
enum { DO_NOTHING, DO_SAVE, DO_COPY, DO_OPEN, DO_BOTH };
static int MODE = M_SCREEN, POINTER, DELAY;
static int PICKED;                      /* a region with a delay: chosen first, then the wait, then the picture */
static int ACTION = DO_NOTHING, ASKED;          /* ASKED: the second window was shown */
static char SAVE_PATH[PATH_MAX];
static SxProgram **ALL, **IMG, *OPEN_PROG;
static int NALL, NIMG;

static void first_open(void);
static void second_open(void);

static int mode_of(const char *s, int dflt)
{
    return !s ? dflt : !strcmp(s, "screen") ? M_SCREEN : !strcmp(s, "window") ? M_WINDOW
         : !strcmp(s, "region") ? M_REGION : dflt;
}

/* places w at x, *y, as tall as it likes; *y goes below it */
static void row(SxWidget *w, int x, int *y, int width)
{
    int ww, hh;
    sx_widget_size(w, &ww, &hh);
    sx_widget_place(w, x, *y, width > 0 ? width : ww, hh);
    *y += hh + sx_px(A, 6);
}

/* the buttons at the bottom right, the last one rightmost */
static void buttons(SxWindow *win, SxWidget **b, int n)
{
    int pad = sx_px(A, 16), x = win->w - pad, h = sx_control_height(A);
    for (int i = n - 1; i >= 0; i--) {
        int bw, bh;
        sx_widget_size(b[i], &bw, &bh);
        x -= bw;
        sx_widget_place(b[i], x, win->h - pad - h, bw, h);
        x -= sx_px(A, 8);
    }
}

static int GOING_ON;                    /* a window closes because the next one comes: don't quit */

static void closed(SxWindow *w, void *data)
{
    (void) w; (void) data;
    if (!GOING_ON)
        A->quit = 1;
}

/* -- the first: what, and how -- */
static struct {
    SxWindow *win;
    SxWidget *area, *r[N_MODES], *opts, *ptr, *dl, *delay, *du, *b[2];
} F;

static void first_layout(SxWindow *w, void *data)
{
    (void) data;
    if (!F.b[1])
        return;
    int pad = sx_px(A, 16), y = pad, x = pad + sx_px(A, 8);
    row(F.area, pad, &y, 0);
    for (int i = 0; i < N_MODES; i++)
        row(F.r[i], x, &y, 0);
    y += sx_px(A, 8);
    row(F.opts, pad, &y, 0);
    row(F.ptr, x, &y, 0);
    int lw, lh, ch = sx_control_height(A);
    sx_widget_size(F.dl, &lw, &lh);
    sx_widget_place(F.dl, x, y + (ch - lh) / 2, lw, lh);
    int ex = x + lw + sx_px(A, 8), ew, eh;
    sx_widget_size(F.delay, &ew, &eh);
    sx_widget_place(F.delay, ex, y, ew, ch);
    sx_widget_size(F.du, &lw, &lh);
    sx_widget_place(F.du, ex + ew + sx_px(A, 8), y + (ch - lh) / 2, lw, lh);
    buttons(w, F.b, 2);
}

static void take(SxApp *app, void *data);
static void pick_first(SxApp *app, void *data);

static void first_ok(SxWidget *w, void *data)
{
    (void) w; (void) data;
    for (int i = 0; i < N_MODES; i++)
        if (sx_check_get(F.r[i]))
            MODE = i;
    POINTER = sx_check_get(F.ptr);
    DELAY = atoi(sx_entry_get(F.delay));
    if (DELAY < 0 || DELAY > 60)
        DELAY = 0;
    GOING_ON = 1;
    sx_window_close(F.win);
    F.win = NULL;
    /* its window must be off the screen first: a moment more than nothing. A region with a delay:
     * the region first, then the wait (for a menu or a tooltip to open in it), then the picture */
    if (MODE == M_REGION && DELAY > 0)
        sx_after(A, 300, pick_first, NULL);
    else
        sx_after(A, DELAY * 1000 + 300, take, NULL);
}

static void first_cancel(SxWidget *w, void *data)
{
    (void) w; (void) data;
    A->quit = 1;
}

static int first_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) state; (void) data;
    if (ks == XK_Escape) {
        A->quit = 1;
        return 1;
    }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        first_ok(NULL, NULL);
        return 1;
    }
    return 0;
}

static void first_open(void)
{
    GOING_ON = 0;
    memset(&F, 0, sizeof F);
    F.win = sx_window_new(A, _("Screenshot"), 340, 330, 300, 300, NULL, first_layout, NULL);
    F.area = sx_label_new(F.win, _("Area to capture"), SX_LABEL_BOLD);
    static const char *const AREAS[N_MODES] = { N_("Entire screen"), N_("Active window"), N_("Select a region") };
    for (int i = 0; i < N_MODES; i++)
        F.r[i] = sx_radio_new(F.win, _(AREAS[i]), 1, i == MODE);
    F.opts = sx_label_new(F.win, _("Options"), SX_LABEL_BOLD);
    F.ptr = sx_check_new(F.win, _("Capture the mouse pointer"), POINTER);
    F.dl = sx_label_new(F.win, _("Delay"), SX_LABEL_NORMAL);
    char d[16];
    snprintf(d, sizeof d, "%d", DELAY);
    F.delay = sx_entry_new(F.win, d, "");
    sx_entry_digits(F.delay, 1);
    sx_entry_spin(F.delay, 0, 60);
    sx_entry_chars(F.delay, 3);
    F.du = sx_label_new(F.win, _("seconds"), SX_LABEL_DIM);
    F.b[0] = sx_button_new(F.win, _("Cancel"), SX_BUTTON_NORMAL);
    F.b[1] = sx_button_new(F.win, _("OK"), SX_BUTTON_ACCENT);
    sx_widget_on_change(F.b[0], first_cancel, NULL);
    sx_widget_on_change(F.b[1], first_ok, NULL);
    F.win->on_key = first_key;
    F.win->on_destroy = closed;
    sx_window_relayout(F.win);
    sx_window_focus(F.win, F.b[1]);
}

/* -- taking it -- */
static void take(SxApp *app, void *data)
{
    (void) app; (void) data;
    free(PX);
    PX = NULL;
    if (!grab_screen()) {
        note(_("No screenshot"), _("The screen couldn't be read."));
        A->quit = 1;
        return;
    }
    if (POINTER)
        add_pointer();
    if (!PICKED) {                      /* else: chosen before the wait (pick_first), taken as it is now */
        CX0 = 0, CY0 = 0, CW = SW, CH = SH;
        if (MODE == M_REGION) {
            if (!choose_region(&CX0, &CY0, &CW, &CH)) {
                A->quit = 1;
                return;
            }
        } else if (MODE == M_WINDOW) {
            if (!active_window(&CX0, &CY0, &CW, &CH))
                CX0 = 0, CY0 = 0, CW = SW, CH = SH;
        }
    }
    make_edit();
    const char *after = sx_setting_get("shot", "after");
    if (ASKED || !after || !strcmp(after, "ask")) {
        second_open();
        return;
    }
    ACTION = !strcmp(after, "save") ? DO_SAVE : !strcmp(after, "copy") ? DO_COPY : DO_BOTH;
    new_path(SAVE_PATH, sizeof SAVE_PATH);
    A->quit = 1;
}

/* a region with a delay: chosen on the screen as it is now (dimmed, as always), then the wait, then
 * take() reads the screen again and keeps that region (SCerovec: the delay is for opening a menu
 * or a tooltip inside it, so it can't come before choosing) */
static void pick_first(SxApp *app, void *data)
{
    (void) app; (void) data;
    free(PX);
    PX = NULL;
    if (!grab_screen()) {
        note(_("No screenshot"), _("The screen couldn't be read."));
        A->quit = 1;
        return;
    }
    if (!choose_region(&CX0, &CY0, &CW, &CH)) {
        A->quit = 1;
        return;
    }
    PICKED = 1;
    sx_after(A, DELAY * 1000 + 300, take, NULL);    /* the dimmed screen gone first, then the wait */
}

/* -- the second: the picture, a few edits, and what to do with it --
 * Over the picture, the tools ("simple edits like crop, highlight and a pen, so I
 * can hide personal data"): Crop (drag the part to keep), Pen (draw), Marker (a see-through
 * frame over what matters), Blur (a frame made unreadable), Box (a solid one: the surest, as
 * blurred text can sometimes be guessed back when it was only blurred a little); six colours;
 * Undo (Ctrl+Z). */
enum { T_CROP, T_PEN, T_MARK, T_BLUR, T_BOX, N_TOOLS };
static const char *const TOOL_NAMES[N_TOOLS] = { N_("Crop"), N_("Pen"), N_("Marker"), N_("Blur"), N_("Box") };
static const uint32_t COLORS[] = { 0xffe53935, 0xfffdd835, 0xff43a047, 0xff1e88e5, 0xff000000, 0xffffffff };
#define N_COLORS 6
static int TOOL = T_PEN, COLOR;

typedef struct {
    uint32_t *px;
    int w, h;
} Step;
#define MAX_UNDO 30
static Step UNDO[MAX_UNDO];
static int N_UNDO;

static struct {
    SxWindow *win;
    SxImage *pic;                       /* EB on the X server, drawn fitted */
    SxWidget *tools, *view, *r[3], *path, *prog, *b[3];
    SxWidget *saveas;                   /* Save as…: millerSX's save dialog */
    SxWidget *fmt;                      /* PNG / JPG / WebP: the name's ending follows it */
    int picking;                        /* it's open */
} S;

/* -- the picture on the server: all of it again, or just a part that changed -- */
static void upload_all(void)
{
    if (S.pic)
        sx_image_free(S.pic);
    S.pic = EB ? sx_image_new(A, EB, EW, EH) : NULL;
}

static void upload_part(int x, int y, int w, int h)
{
    if (!S.pic)
        return;
    if (x < 0)
        w += x, x = 0;
    if (y < 0)
        h += y, y = 0;
    if (x + w > EW)
        w = EW - x;
    if (y + h > EH)
        h = EH - y;
    if (w <= 0 || h <= 0)
        return;
    uint32_t *part = malloc((size_t) w * (size_t) h * 4);  /* opaque: nothing to premultiply */
    if (!part)
        return;
    for (int r = 0; r < h; r++)
        memcpy(part + (size_t) r * (size_t) w, EB + (size_t) (y + r) * (size_t) EW + (size_t) x, (size_t) w * 4);
    XImage *xi = XCreateImage(D, DefaultVisual(D, A->screen), 32, ZPixmap, 0, (char *) part, (unsigned) w,
                              (unsigned) h, 32, w * 4);
    if (!xi) {
        free(part);
        return;
    }
    GC gc = XCreateGC(D, S.pic->pix, 0, NULL);
    XPutImage(D, S.pic->pix, gc, xi, 0, 0, x, y, (unsigned) w, (unsigned) h);
    XFreeGC(D, gc);
    XDestroyImage(xi);                  /* frees part */
}

static void push_undo(void)
{
    if (N_UNDO == MAX_UNDO) {
        free(UNDO[0].px);
        memmove(UNDO, UNDO + 1, sizeof UNDO[0] * (MAX_UNDO - 1));
        N_UNDO--;
    }
    uint32_t *c = malloc((size_t) EW * (size_t) EH * 4);
    if (!c)
        return;
    memcpy(c, EB, (size_t) EW * (size_t) EH * 4);
    UNDO[N_UNDO++] = (Step) { c, EW, EH };
}

static void undo(void)
{
    if (!N_UNDO)
        return;
    Step st = UNDO[--N_UNDO];
    free(EB);
    EB = st.px, EW = st.w, EH = st.h;
    upload_all();
    sx_window_redraw(S.win);
}

/* -- drawing into the picture -- */
static void blend(int x, int y, uint32_t col, unsigned alpha)
{
    if (x < 0 || y < 0 || x >= EW || y >= EH)
        return;
    uint32_t *d = &EB[(size_t) y * (size_t) EW + (size_t) x], o = 0xff000000u;
    for (int k = 0; k < 3; k++) {
        unsigned s = (col >> (8 * k)) & 0xff, b = (*d >> (8 * k)) & 0xff;
        o |= (uint32_t) ((s * alpha + b * (255 - alpha)) / 255) << (8 * k);
    }
    *d = o;
}

static void dot(double cx, double cy, double r, uint32_t col)
{
    for (int y = (int) (cy - r - 1); y <= (int) (cy + r + 1); y++)
        for (int x = (int) (cx - r - 1); x <= (int) (cx + r + 1); x++) {
            double dx = x + 0.5 - cx, dy = y + 0.5 - cy, d = dx * dx + dy * dy;
            if (d <= r * r)
                blend(x, y, col, 255);
            else if (d <= (r + 1) * (r + 1))    /* a soft edge */
                blend(x, y, col, (unsigned) (255 * (r + 1 - __builtin_sqrt(d))));
        }
}

static double pen_r(void)
{
    double r = (EW > EH ? EW : EH) / 250.0;  /* thick enough to strike text out; more on a big picture */
    return r < 2.5 ? 2.5 : r > 8 ? 8 : r;
}

static void line_to(double x0, double y0, double x1, double y1)
{
    double r = pen_r(), dx = x1 - x0, dy = y1 - y0, len = __builtin_sqrt(dx * dx + dy * dy);
    int steps = (int) (len / (r / 2)) + 1;
    for (int i = 0; i <= steps; i++)
        dot(x0 + dx * i / steps, y0 + dy * i / steps, r, COLORS[COLOR]);
    int ax = (int) (x0 < x1 ? x0 : x1), ay = (int) (y0 < y1 ? y0 : y1);
    upload_part(ax - (int) r - 2, ay - (int) r - 2, (int) __builtin_fabs(dx) + 2 * (int) r + 5,
                (int) __builtin_fabs(dy) + 2 * (int) r + 5);
}

static void fill_rect(int x, int y, int w, int h, unsigned alpha)
{
    for (int r = y; r < y + h; r++)
        for (int c = x; c < x + w; c++)
            blend(c, r, COLORS[COLOR], alpha);
    upload_part(x, y, w, h);
}

/* a strong blur inside the frame: a box blur, three times each way (as good as a Gaussian), wide
 * enough that letters become smudges; what's outside stays sharp */
static void blur_rect(int x, int y, int w, int h)
{
    int r = (w < h ? w : h) / 3;
    r = r < 6 ? 6 : r > 24 ? 24 : r;
    int n = w > h ? w : h;
    uint32_t *line = malloc((size_t) n * 4), *out = malloc((size_t) n * 4);
    if (!line || !out) {
        free(line);
        free(out);
        return;
    }
    for (int pass = 0; pass < 6; pass++) {
        int across = pass % 2 == 0, len = across ? w : h, count = across ? h : w;
        for (int k = 0; k < count; k++) {
            for (int i = 0; i < len; i++)
                line[i] = across ? EB[(size_t) (y + k) * (size_t) EW + (size_t) (x + i)]
                                 : EB[(size_t) (y + i) * (size_t) EW + (size_t) (x + k)];
            unsigned sum[3] = { 0, 0, 0 };
            for (int i = -r; i <= r; i++) {     /* the edges repeat their last pixel */
                uint32_t p = line[i < 0 ? 0 : i >= len ? len - 1 : i];
                for (int c = 0; c < 3; c++)
                    sum[c] += (p >> (8 * c)) & 0xff;
            }
            for (int i = 0; i < len; i++) {
                uint32_t o = 0xff000000u;
                for (int c = 0; c < 3; c++)
                    o |= (uint32_t) (sum[c] / (unsigned) (2 * r + 1)) << (8 * c);
                out[i] = o;
                uint32_t gone = line[i - r < 0 ? 0 : i - r], come = line[i + r + 1 >= len ? len - 1 : i + r + 1];
                for (int c = 0; c < 3; c++)
                    sum[c] += ((come >> (8 * c)) & 0xff) - ((gone >> (8 * c)) & 0xff);
            }
            for (int i = 0; i < len; i++) {
                if (across)
                    EB[(size_t) (y + k) * (size_t) EW + (size_t) (x + i)] = out[i];
                else
                    EB[(size_t) (y + i) * (size_t) EW + (size_t) (x + k)] = out[i];
            }
        }
    }
    free(line);
    free(out);
    upload_part(x, y, w, h);
}

static void crop_to(int x, int y, int w, int h)
{
    uint32_t *n = malloc((size_t) w * (size_t) h * 4);
    if (!n)
        return;
    for (int r = 0; r < h; r++)
        memcpy(n + (size_t) r * (size_t) w, EB + (size_t) (y + r) * (size_t) EW + (size_t) x, (size_t) w * 4);
    free(EB);
    EB = n, EW = w, EH = h;
    upload_all();
}

/* -- the toolbar: Crop Pen Marker Box · six colours · Undo -- */
typedef struct {
    SxWidget base;
    int tx[N_TOOLS + 1], cx[N_COLORS + 1], ux, uw;      /* where each begins (and the end) */
} Tools;

static void tools_size(SxWidget *w, int *width, int *height)
{
    (void) w;
    *width = sx_px(A, 400);
    *height = sx_control_height(A);
}

static void tools_paint(SxWidget *w, SxCanvas *c)
{
    Tools *t = (Tools *) w;
    SxTheme *th = &A->theme;
    int h = w->h, pad = sx_px(A, 12), x = w->x, r = sx_px(A, th->radius);
    for (int i = 0; i < N_TOOLS; i++) {
        int tw = sx_text_width(A, A->font, _(TOOL_NAMES[i])) + 2 * pad;
        t->tx[i] = x;
        int on = i == TOOL;
        sx_rrect_border(c, on ? &th->accent : &th->surface, &th->border, x, w->y, tw, h, r, sx_px(A, th->border_width));
        sx_text(c, A->font, on ? &th->accent_text : &th->fg, x + pad, w->y + (h - sx_font_height(A->font)) / 2,
                _(TOOL_NAMES[i]));
        x += tw + sx_px(A, 4);
    }
    t->tx[N_TOOLS] = x;
    x += sx_px(A, 12);
    int d = h - sx_px(A, 12);
    for (int i = 0; i < N_COLORS; i++) {
        t->cx[i] = x;
        XftColor col;
        XRenderColor rc = { (unsigned short) (((COLORS[i] >> 16) & 0xff) * 257),
                            (unsigned short) (((COLORS[i] >> 8) & 0xff) * 257),
                            (unsigned short) ((COLORS[i] & 0xff) * 257), 0xffff };
        XftColorAllocValue(D, A->visual, A->cmap, &rc, &col);
        if (i == COLOR)                 /* the one in use: a ring round it */
            sx_circle(c, &th->fg, x + d / 2.0 + 3, w->y + h / 2.0, d / 2.0 + 3);
        sx_circle(c, &th->bg, x + d / 2.0 + 3, w->y + h / 2.0, d / 2.0 + 1);
        sx_circle(c, &col, x + d / 2.0 + 3, w->y + h / 2.0, d / 2.0);
        XftColorFree(D, A->visual, A->cmap, &col);
        x += d + sx_px(A, 8);
    }
    t->cx[N_COLORS] = x;
    const char *u = _("Undo");
    t->uw = sx_text_width(A, A->font, u) + 2 * pad;
    t->ux = w->x + w->w - t->uw;
    sx_rrect_border(c, &th->surface, &th->border, t->ux, w->y, t->uw, h, r, sx_px(A, th->border_width));
    sx_text(c, A->font, N_UNDO ? &th->fg : &th->disabled, t->ux + pad, w->y + (h - sx_font_height(A->font)) / 2, u);
}

static void tools_press(SxWidget *w, int x, int y, int button)
{
    (void) y;
    Tools *t = (Tools *) w;
    if (button != 1)
        return;
    x += w->x;
    for (int i = 0; i < N_TOOLS; i++)
        if (x >= t->tx[i] && x < t->tx[i + 1] - sx_px(A, 4))
            TOOL = i;
    for (int i = 0; i < N_COLORS; i++)
        if (x >= t->cx[i] && x < t->cx[i + 1] - sx_px(A, 4))
            COLOR = i;
    if (x >= t->ux && x < t->ux + t->uw)
        undo();
    sx_window_redraw(w->win);
}

static const SxClass TOOLS_CLASS = { .name = "shot-tools", .paint = tools_paint, .size = tools_size,
                                     .press = tools_press };

/* -- the picture: fitted, never larger than it is; the tools work on it -- */
typedef struct {
    SxWidget base;
    int down, ax, ay, bx, by;           /* a drag, in the picture's pixels */
    double lx, ly;                      /* the pen's last point */
} View;

static void fit(SxWidget *w, double *s, int *ox, int *oy)
{
    double sx = (double) w->w / EW, sy = (double) w->h / EH;
    *s = sx < sy ? sx : sy;
    if (*s > 1)
        *s = 1;
    *ox = w->x + (w->w - (int) (EW * *s + 0.5)) / 2;
    *oy = w->y + (w->h - (int) (EH * *s + 0.5)) / 2;
}

static void view_size(SxWidget *w, int *width, int *height)
{
    (void) w;
    *width = sx_px(A, 300);
    *height = sx_px(A, 200);
}

static void view_paint(SxWidget *w, SxCanvas *c)
{
    View *v = (View *) w;
    SxTheme *th = &A->theme;
    sx_fill(c, &th->sidebar, w->x, w->y, w->w, w->h);
    if (!S.pic)
        return;
    double s;
    int ox, oy;
    fit(w, &s, &ox, &oy);
    int tw = (int) (EW * s + 0.5), th2 = (int) (EH * s + 0.5);
    XTransform t = { { { XDoubleToFixed(1 / s), 0, 0 }, { 0, XDoubleToFixed(1 / s), 0 }, { 0, 0, XDoubleToFixed(1) } } };
    XRenderSetPictureTransform(D, S.pic->pic, &t);
    XRenderComposite(D, PictOpOver, S.pic->pic, None, c->pic, 0, 0, 0, 0, ox, oy, (unsigned) tw, (unsigned) th2);
    if (v->down && TOOL != T_PEN) {     /* the frame being dragged */
        int x0 = v->ax < v->bx ? v->ax : v->bx, y0 = v->ay < v->by ? v->ay : v->by;
        int x1 = v->ax < v->bx ? v->bx : v->ax, y1 = v->ay < v->by ? v->by : v->ay;
        int rx = ox + (int) (x0 * s), ry = oy + (int) (y0 * s), rw = (int) ((x1 - x0) * s) + 1, rh = (int) ((y1 - y0) * s) + 1;
        const XftColor *col = TOOL == T_CROP ? &th->accent : &th->fg;
        sx_fill(c, col, rx, ry, rw, 2);
        sx_fill(c, col, rx, ry + rh - 2, rw, 2);
        sx_fill(c, col, rx, ry, 2, rh);
        sx_fill(c, col, rx + rw - 2, ry, 2, rh);
    }
}

static void to_pic(SxWidget *w, int x, int y, double *px, double *py)
{
    double s;
    int ox, oy;
    fit(w, &s, &ox, &oy);
    *px = (x + w->x - ox) / s;
    *py = (y + w->y - oy) / s;
}

static void view_press(SxWidget *w, int x, int y, int button)
{
    View *v = (View *) w;
    if (button != 1 || !EB)
        return;
    double px, py;
    to_pic(w, x, y, &px, &py);
    push_undo();
    v->down = 1;
    v->ax = v->bx = (int) px, v->ay = v->by = (int) py;
    v->lx = px, v->ly = py;
    if (TOOL == T_PEN)
        line_to(px, py, px, py);
    sx_window_redraw(w->win);
}

static void view_drag(SxWidget *w, int x, int y)
{
    View *v = (View *) w;
    if (!v->down)
        return;
    double px, py;
    to_pic(w, x, y, &px, &py);
    if (TOOL == T_PEN) {
        line_to(v->lx, v->ly, px, py);
        v->lx = px, v->ly = py;
    }
    v->bx = (int) (px < 0 ? 0 : px >= EW ? EW - 1 : px);
    v->by = (int) (py < 0 ? 0 : py >= EH ? EH - 1 : py);
    sx_window_redraw(w->win);
}

static void view_release(SxWidget *w, int x, int y, int inside)
{
    (void) x; (void) y; (void) inside;
    View *v = (View *) w;
    if (!v->down)
        return;
    v->down = 0;
    int ax = v->ax < 0 ? 0 : v->ax >= EW ? EW - 1 : v->ax, ay = v->ay < 0 ? 0 : v->ay >= EH ? EH - 1 : v->ay;
    int x0 = ax < v->bx ? ax : v->bx, y0 = ay < v->by ? ay : v->by;
    int rw = abs(v->bx - ax) + 1, rh = abs(v->by - ay) + 1;
    if (TOOL != T_PEN) {
        if (rw < 3 || rh < 3) {         /* a click, not a frame: nothing done */
            Step st = UNDO[--N_UNDO];
            free(st.px);
        } else if (TOOL == T_CROP)
            crop_to(x0, y0, rw, rh);
        else if (TOOL == T_BLUR)
            blur_rect(x0, y0, rw, rh);
        else
            fill_rect(x0, y0, rw, rh, TOOL == T_MARK ? 90 : 255);
    }
    sx_window_redraw(w->win);
}

static const SxClass VIEW_CLASS = { .name = "shot-view", .paint = view_paint, .size = view_size,
                                    .press = view_press, .drag = view_drag, .release = view_release };

static SxWidget *custom(const SxClass *cls, size_t size)
{
    SxWidget *w = calloc(1, size);
    w->cls = cls;
    w->visible = 1;
    sx_window_add(S.win, w);
    return w;
}

static void second_layout(SxWindow *w, void *data)
{
    (void) data;
    if (!S.b[2])
        return;
    int pad = sx_px(A, 16), ch = sx_control_height(A), gap = sx_px(A, 8);
    sx_widget_place(S.tools, pad, pad, w->w - 2 * pad, ch);
    int below = 3 * (ch + gap) + pad + ch + pad;
    int vy = pad + ch + gap, vh = w->h - below - vy - gap;
    sx_widget_place(S.view, pad, vy, w->w - 2 * pad, vh > sx_px(A, 60) ? vh : sx_px(A, 60));
    int y = w->h - below + gap, lw = 0;
    for (int i = 0; i < 3; i += 2) {    /* the fields right after the wider of Save, Open with */
        int ww, hh;
        sx_widget_size(S.r[i], &ww, &hh);
        if (ww > lw)
            lw = ww;
    }
    int fx = pad + lw + sx_px(A, 12), fw = w->w - pad - fx;
    for (int i = 0; i < 3; i++) {
        int ww, hh;
        sx_widget_size(S.r[i], &ww, &hh);
        sx_widget_place(S.r[i], pad, y + i * (ch + gap) + (ch - hh) / 2, ww, hh);
    }
    int bw, bh, mw, mh;                 /* the format, then Save as…, right of the name */
    sx_widget_size(S.saveas, &bw, &bh);
    sx_widget_size(S.fmt, &mw, &mh);
    sx_widget_place(S.path, fx, y, fw - bw - mw - 2 * gap, ch);
    sx_widget_place(S.fmt, fx + fw - bw - gap - mw, y, mw, ch);
    sx_widget_place(S.saveas, fx + fw - bw, y, bw, ch);
    sx_widget_place(S.prog, fx, y + 2 * (ch + gap), fw, ch);
    buttons(w, S.b, 3);
}

static void second_done(int action)
{
    ACTION = action;
    if (action == DO_SAVE || action == DO_OPEN) {
        const char *t = sx_entry_get(S.path);
        const char *home = getenv("HOME");
        if (t[0] == '~' && home)
            snprintf(SAVE_PATH, sizeof SAVE_PATH, "%s%s", home, t + 1);
        else if (t[0] != '/') {
            char dir[900];
            pictures_dir(dir, sizeof dir);
            snprintf(SAVE_PATH, sizeof SAVE_PATH, "%s/%s", dir, t);
        } else
            snprintf(SAVE_PATH, sizeof SAVE_PATH, "%s", t);
        /* a name ending in .png, .jpg, .jpeg or .webp says the format; any other gets the one chosen */
        if (format_of(SAVE_PATH) < 0) {
            size_t n = strlen(SAVE_PATH);
            snprintf(SAVE_PATH + n, sizeof SAVE_PATH - n, "%s", FMT_EXT[sx_dropdown_get(S.fmt)]);
        }
    }
    if (action == DO_OPEN)
        OPEN_PROG = NIMG ? IMG[sx_dropdown_get(S.prog)] : NULL;
    A->quit = 1;
}

static void second_ok(SxWidget *w, void *data)
{
    (void) w; (void) data;
    second_done(sx_check_get(S.r[0]) ? DO_SAVE : sx_check_get(S.r[1]) ? DO_COPY : DO_OPEN);
}

static void second_cancel(SxWidget *w, void *data)
{
    (void) w; (void) data;
    A->quit = 1;
}

static void forget_edits(void)
{
    while (N_UNDO)
        free(UNDO[--N_UNDO].px);
}

static void second_back(SxWidget *w, void *data)
{
    (void) w; (void) data;
    forget_edits();
    GOING_ON = 1;
    sx_window_close(S.win);
    first_open();
}

static void second_gone(SxWindow *w, void *data)
{
    if (S.pic)
        sx_image_free(S.pic);
    S.pic = NULL;
    closed(w, data);
}

static int second_key(SxWindow *w, KeySym ks, unsigned state, void *data)
{
    (void) w; (void) data;
    if (ks == XK_Escape) {
        A->quit = 1;
        return 1;
    }
    if ((state & ControlMask) && (ks == XK_z || ks == XK_Z)) {
        undo();
        return 1;
    }
    if (ks == XK_Return || ks == XK_KP_Enter) {
        second_ok(NULL, NULL);
        return 1;
    }
    return 0;
}

/* Save as…: millerSX's save dialog (slynx's chooser, as slynxedit's), in the pictures folder with
 * the name from the field; what it gives is saved at once (never over another file: " (2)") */
static void saveas_picked(SxApp *a, int code, const char *out, void *data)
{
    (void) a; (void) code; (void) data;
    S.picking = 0;
    char buf[PATH_MAX + 2];
    snprintf(buf, sizeof buf, "%.*s", (int) strcspn(out ? out : "", "\n"), out ? out : "");
    if (!*buf || !S.win)                /* nothing: cancelled */
        return;
    sx_entry_set(S.path, buf);
    second_done(DO_SAVE);
}

static void on_saveas(SxWidget *w, void *data)
{
    (void) w; (void) data;
    if (S.picking)
        return;
    char dir[900], name[NAME_MAX + 1];
    pictures_dir(dir, sizeof dir);
    const char *t = sx_entry_get(S.path), *b = strrchr(t, '/');
    snprintf(name, sizeof name, "%s", b ? b + 1 : t);
    char *argv[] = { "millersx", "--choose", "save", name, dir, NULL };
    if (sx_run_async(A, argv, NULL, NULL, 0, saveas_picked, NULL) >= 0)
        S.picking = 1;
    else
        note(_("Save as"), _("millerSX isn't there to choose a folder."));
}

/* another format: the name's ending follows (a name without a known ending gets it at OK) */
static void on_format(SxWidget *w, void *data)
{
    (void) w; (void) data;
    int f = sx_dropdown_get(S.fmt);
    char buf[PATH_MAX];
    snprintf(buf, sizeof buf, "%s", sx_entry_get(S.path));
    int old = format_of(buf);
    if (old >= 0) {
        size_t n = strlen(buf);
        buf[n - (ends_with(buf, ".jpeg") ? 5 : strlen(FMT_EXT[old]))] = 0;
        size_t m = strlen(buf);
        snprintf(buf + m, sizeof buf - m, "%s", FMT_EXT[f]);
        sx_entry_set(S.path, buf);
    }
    sx_check_set(S.r[0], 1);
}

/* typing a name or choosing a program picks its row */
static void pick_save(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sx_check_set(S.r[0], 1);
}

static void pick_open(SxWidget *w, void *data)
{
    (void) w; (void) data;
    sx_check_set(S.r[2], 1);
}

static void second_open(void)
{
    GOING_ON = 0;
    ASKED = 1;
    memset(&S, 0, sizeof S);
    /* big enough to draw on: the picture up to its size, at most about 2/3 of the screen */
    double sc = A->scale > 0 ? A->scale : 1;
    int maxw = (int) (SW * 0.66 / sc), maxh = (int) (SH * 0.5 / sc);
    int pw = (int) (EW / sc), ph = (int) (EH / sc);
    if (pw > maxw)
        ph = ph * maxw / pw, pw = maxw;
    if (ph > maxh)
        pw = pw * maxh / ph, ph = maxh;
    if (pw < 520)
        pw = 520;
    if (ph < 160)
        ph = 160;
    int below = 3 * (36 + 8) + 16 + 36 + 16;
    S.win = sx_window_new(A, _("Screenshot"), pw + 32, 16 + 36 + 8 + ph + 8 + below, 520, 400, NULL, second_layout,
                          NULL);
    S.tools = custom(&TOOLS_CLASS, sizeof(Tools));
    S.view = custom(&VIEW_CLASS, sizeof(View));
    upload_all();
    S.r[0] = sx_radio_new(S.win, _("Save"), 2, 1);
    S.r[1] = sx_radio_new(S.win, _("Copy to the clipboard"), 2, 0);
    S.r[2] = sx_radio_new(S.win, _("Open with"), 2, 0);
    char path[PATH_MAX], shown[PATH_MAX];
    new_path(path, sizeof path);
    S.path = sx_entry_new(S.win, short_path(path, shown, sizeof shown), "");
    sx_widget_on_change(S.path, pick_save, NULL);
    sx_entry_paths(S.path, 0);
    S.fmt = sx_dropdown_new(S.win, FMT_NAME, N_FMT, FORMAT);
    sx_widget_on_change(S.fmt, on_format, NULL);
    S.saveas = sx_button_new(S.win, _("Save as…"), SX_BUTTON_NORMAL);
    sx_widget_on_change(S.saveas, on_saveas, NULL);
    if (!ALL) {
        ALL = sx_programs_load(&NALL);
        NIMG = sx_programs_for(ALL, NALL, "image/png", &IMG);
    }
    const char **names = calloc((size_t) (NIMG ? NIMG : 1), sizeof *names);
    char def[256];
    sx_default_program("image/png", def, sizeof def);
    int sel = 0;
    for (int i = 0; i < NIMG; i++) {
        names[i] = IMG[i]->name;
        if (*def && !strcmp(IMG[i]->id, def))
            sel = i;
    }
    if (!NIMG)
        names[0] = N_("no picture program found");
    S.prog = sx_dropdown_new(S.win, names, NIMG ? NIMG : 1, sel);
    free(names);
    if (!NIMG) {
        sx_widget_disable(S.r[2], 1);
        sx_widget_disable(S.prog, 1);
    }
    sx_widget_on_change(S.prog, pick_open, NULL);
    S.b[0] = sx_button_new(S.win, _("Back"), SX_BUTTON_NORMAL);
    S.b[1] = sx_button_new(S.win, _("Cancel"), SX_BUTTON_NORMAL);
    S.b[2] = sx_button_new(S.win, _("OK"), SX_BUTTON_ACCENT);
    sx_widget_on_change(S.b[0], second_back, NULL);
    sx_widget_on_change(S.b[1], second_cancel, NULL);
    sx_widget_on_change(S.b[2], second_ok, NULL);
    S.win->on_key = second_key;
    S.win->on_destroy = second_gone;
    sx_window_relayout(S.win);
    sx_window_focus(S.win, S.b[2]);
}

int main(int argc, char **argv)
{
    const char *how = argc > 1 ? argv[1] : NULL;
    int direct = 0;
    MODE = mode_of(sx_setting_get("shot", "area"), M_SCREEN);
    POINTER = sx_setting_bool("shot", "pointer", 0);
    DELAY = sx_setting_int("shot", "delay", 0, 0, 60);
    {
        const char *fk = sx_setting_get("shot", "format");
        for (int i = 0; fk && i < N_FMT; i++)
            if (!strcmp(fk, FMT_KEY[i]))
                FORMAT = i;
    }
    if (how) {
        direct = 1;
        if (!strcmp(how, "--snip"))
            MODE = mode_of(sx_setting_get("shot", "snip"), M_REGION);
        else if (!strcmp(how, "--print"))
            MODE = mode_of(sx_setting_get("shot", "print"), M_SCREEN);
        else if (!strcmp(how, "--screen") || !strcmp(how, "--window") || !strcmp(how, "--region"))
            MODE = mode_of(how + 2, M_SCREEN);
        else {
            fprintf(stderr, "usage: slynxshot [--snip | --print | --screen | --window | --region]\n"
                            "  no option: a window asks what to take (as XFCE's Screenshot)\n");
            return 2;
        }
    }
    A = sx_open();
    if (!A)
        return 1;
    D = A->dpy;
    SW = DisplayWidth(D, A->screen);
    SH = DisplayHeight(D, A->screen);
    A->stay = 1;                        /* between the windows there's a moment with none */
    if (direct)
        sx_after(A, 0, take, NULL);
    else
        first_open();
    sx_main(A);

    char shown[PATH_MAX], body[PATH_MAX + 64];
    switch (ACTION) {
    case DO_SAVE:
    case DO_OPEN:
        for (int i = 2; access(SAVE_PATH, F_OK) == 0 && i < 100; i++) {    /* never over another */
            static char base[PATH_MAX - 32], ext[16];
            if (i == 2) {
                char *dot = strrchr(SAVE_PATH, '.');
                if (!dot || strchr(dot, '/'))
                    dot = SAVE_PATH + strlen(SAVE_PATH);
                snprintf(ext, sizeof ext, "%s", dot);
                snprintf(base, sizeof base, "%.*s", (int) (dot - SAVE_PATH), SAVE_PATH);
            }
            snprintf(SAVE_PATH, sizeof SAVE_PATH, "%s (%d)%s", base, i, ext);
        }
        if (!save_picture(SAVE_PATH)) {
            note(_("Screenshot not saved"), _("It couldn't be written there."));
            return 1;
        }
        remember_format(SAVE_PATH);
        if (ACTION == DO_OPEN && OPEN_PROG)
            sx_program_run(OPEN_PROG, SAVE_PATH);
        else if (!ASKED) {
            snprintf(body, sizeof body, "%s", short_path(SAVE_PATH, shown, sizeof shown));
            note(_("Screenshot saved"), body);
        }
        return 0;
    case DO_COPY:
        if (!ASKED)
            note(_("Screenshot copied"), _("It's on the clipboard."));
        if (!serve())
            note(_("Screenshot not copied"), _("Too big for the clipboard: save it instead."));
        return 0;
    case DO_BOTH:
        if (!save_picture(SAVE_PATH)) {
            note(_("Screenshot not saved"), _("It couldn't be written there."));
            return 1;
        }
        snprintf(body, sizeof body, _("%s\nand on the clipboard."), short_path(SAVE_PATH, shown, sizeof shown));
        note(_("Screenshot saved"), body);
        serve();
        return 0;
    }
    return 0;
}
