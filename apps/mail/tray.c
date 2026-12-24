/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* slynxmail in the tray (lib/tray.c), while it runs: its logo, the unread mails (every mailbox's inbox) as
 * a number on it. A click brings slynxmail to the front. The window is never hidden: minimised, it
 * stays in the bar like every window; closed, slynxmail ends and its tray icon goes with it. */
#include "mail.h"
#include "slynx.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static long UNREAD;

/* ---- the picture: the logo, the number in a bubble at its top right (as the bar's grouped
 * windows show how many) ---- */
static uint8_t *picture(SxApp *a, int size)
{
    long n = UNREAD;
    SxCanvas c = { .argb = 1 };
    sx_canvas_resize(&c, a, a->root, size, size);
    if (!c.argb) {                      /* no 32-bit visual: no see-through picture to send */
        sx_canvas_free(&c);
        return NULL;
    }
    XRenderColor clear = { 0, 0, 0, 0 };
    XRenderFillRectangle(a->dpy, PictOpSrc, c.pic, &clear, 0, 0, (unsigned) size, (unsigned) size);
    SxImage *logo = sx_icon_load(a, "slynxmail", size);
    if (!logo)
        logo = sx_icon_load(a, "mail-unread", size);
    if (logo) {
        sx_image_draw(&c, logo, 0, 0, size, size);
        sx_image_free(logo);
    }
    if (n > 0) {
        char num[8];
        snprintf(num, sizeof num, n > 99 ? "99+" : "%ld", n);
        XftFont *f = a->font_small;
        int nh = sx_font_height(f), nw = sx_text_width(a, f, num) + sx_pt(a, 4.5);
        if (nw < nh)
            nw = nh;
        if (nw > size)
            nw = size;
        int nx = size - nw, ny = 0;
        sx_rrect(&c, &a->theme.accent, nx, ny, nw, nh, nh / 2);
        sx_text(&c, f, &a->theme.accent_text, nx + (nw - sx_text_width(a, f, num)) / 2, ny, num);
    }
    XImage *im = XGetImage(a->dpy, c.pix, 0, 0, (unsigned) size, (unsigned) size, AllPlanes, ZPixmap);
    uint8_t *out = im ? malloc((size_t) size * (size_t) size * 4) : NULL;
    for (int y = 0; out && y < size; y++)
        for (int x = 0; x < size; x++) {
            unsigned long p = XGetPixel(im, x, y);      /* premultiplied: made plain again */
            unsigned al = (unsigned) (p >> 24) & 0xff, r = (unsigned) (p >> 16) & 0xff, g = (unsigned) (p >> 8) & 0xff,
                     b = (unsigned) p & 0xff;
            if (al && al < 255)
                r = r * 255 / al, g = g * 255 / al, b = b * 255 / al;
            uint8_t *o = out + ((size_t) y * (size_t) size + (size_t) x) * 4;
            o[0] = (uint8_t) al, o[1] = (uint8_t) (r > 255 ? 255 : r), o[2] = (uint8_t) (g > 255 ? 255 : g),
            o[3] = (uint8_t) (b > 255 ? 255 : b);
        }
    if (im)
        XDestroyImage(im);
    sx_canvas_free(&c);
    return out;
}

static const char *title(void)
{
    static char t[128];
    if (UNREAD > 0)
        snprintf(t, sizeof t, ngettext("slynxmail: %ld unread", "slynxmail: %ld unread", (unsigned long) UNREAD), UNREAD);
    else
        snprintf(t, sizeof t, "slynxmail");
    return t;
}

static const char *text(void)
{
    static char t[96];
    *t = 0;
    if (UNREAD > 0)
        snprintf(t, sizeof t, ngettext("%ld unread", "%ld unread", (unsigned long) UNREAD), UNREAD);
    return t;
}

static void click(void)
{
    SxWindow *w = mail_window();
    if (w)
        sx_window_present(w);           /* to the front, from minimised too */
}

void mail_tray_start(SxApp *app)
{
    sx_tray_start(app, &(SxTrayItem) { .id = "slynxmail", .category = "Communications", .title = title, .head = "slynxmail",
                                       .text = text, .draw = picture, .click = click, .window = mail_window });
    sx_tray_show(1);
}

void mail_tray_unread(SxApp *app, long n)
{
    (void) app;
    if (n == UNREAD)
        return;
    UNREAD = n;
    sx_tray_changed();
}
