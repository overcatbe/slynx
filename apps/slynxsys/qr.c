/* SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (C) 2026 overcatbe */
/* A QR code as a widget, drawn from memory: a secret in it is never in a file (the SSH phone code, Pair phone…) */
#define _GNU_SOURCE
#include "sys.h"
#include <qrencode.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    SxWidget base;                  /* first: the window frees it as an SxWidget */
    int n;                          /* modules per side */
    unsigned char *dark;
    SxImage *img;
    int cell;
} Qr;

static void qr_size(SxWidget *w, int *width, int *height)
{
    Qr *q = (Qr *) w;
    *width = *height = (q->n + 8) * sx_pt(w->win->app, 3.75);
}

static void qr_paint(SxWidget *w, SxCanvas *c)
{
    Qr *q = (Qr *) w;
    int total = q->n + 8;           /* 4 modules of quiet white all round */
    int cell = (w->w < w->h ? w->w : w->h) / total;
    if (cell < 1)
        return;
    if (!q->img || q->cell != cell) {
        if (q->img)
            sx_image_free(q->img);
        int side = total * cell;
        uint32_t *px = malloc((size_t) side * (size_t) side * 4);
        if (!px)
            return;
        for (int y = 0; y < side; y++)
            for (int x = 0; x < side; x++) {
                int mx = x / cell - 4, my = y / cell - 4;
                int on = mx >= 0 && my >= 0 && mx < q->n && my < q->n && q->dark[my * q->n + mx];
                px[(size_t) y * (size_t) side + (size_t) x] = on ? 0xff000000u : 0xffffffffu;
            }
        q->img = sx_image_new(w->win->app, px, side, side);
        explicit_bzero(px, (size_t) side * (size_t) side * 4);
        free(px);
        q->cell = cell;
    }
    int side = total * cell;
    if (q->img)
        sx_image_draw(c, q->img, w->x + (w->w - side) / 2, w->y, side, side);
}

static void qr_destroy(SxWidget *w)
{
    Qr *q = (Qr *) w;
    if (q->dark) {
        explicit_bzero(q->dark, (size_t) q->n * (size_t) q->n);
        free(q->dark);
    }
    if (q->img)
        sx_image_free(q->img);
}

static const SxClass QR = { .name = "qr", .paint = qr_paint, .size = qr_size, .destroy = qr_destroy };

SxWidget *sys_qr_new(SxWindow *win, const char *text)
{
    QRcode *code = QRcode_encodeString(text, 0, QR_ECLEVEL_M, QR_MODE_8, 1);
    if (!code)
        return NULL;
    Qr *q = calloc(1, sizeof *q);
    q->n = code->width;
    q->dark = malloc((size_t) q->n * (size_t) q->n);
    for (int i = 0; i < q->n * q->n; i++)
        q->dark[i] = code->data[i] & 1;
    explicit_bzero(code->data, (size_t) code->width * (size_t) code->width);
    QRcode_free(code);
    q->base.cls = &QR;
    q->base.visible = 1;
    sx_window_add(win, &q->base);
    return &q->base;
}
